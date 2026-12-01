// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.
// From AudiForm 2's app/src/podcast_tools.rs (the logic) and
// app/src/chapters.rs, © The Audiform2 contributors, GPL-3.0-or-later.

//! Multitrack tools for spoken word: Auto Duck writes volume automation
//! on music tracks so they dip under the talking; Speaker Balance evens
//! the voices' loudness with clip gain; Strip Silence cuts the quiet out
//! of clips. Each is one undo step. And chapter and ad lists from markers.

use std::sync::Arc;

use af2_core::automation::{Lane, LanePoint, LaneTarget};
use af2_core::{AudioBuffer, MediaId, Session, Track, TrackId, TrackKind};
use af2_dsp::loudness::LiveLoudness;


/// Window the voice is listened to in.
const WIN: f64 = 0.01;

// ------------------------------------------------------------- logic

/// The track's clips as recorded (clip gain and fades, no effects or
/// fader), at `rate`, from `from` to `to` seconds, handed out in chunks
/// of stereo frames. Each media file is read at its own rate (nearest
/// sample): good enough to measure, never played.
pub fn each_dry_chunk(
    track: &Track,
    media: &dyn Fn(MediaId) -> Option<Arc<AudioBuffer>>,
    rate: u32,
    from: f64,
    to: f64,
    mut each: impl FnMut(&[[f32; 2]]),
) {
    const CHUNK: usize = 8192;
    let total = ((to - from).max(0.0) * rate as f64).round() as usize;
    let bufs: Vec<Option<Arc<AudioBuffer>>> = track.clips.iter().map(|c| media(c.media)).collect();
    let mut out = vec![[0.0f32; 2]; CHUNK];
    let mut done = 0;
    while done < total {
        let n = (total - done).min(CHUNK);
        let frame = &mut out[..n];
        frame.fill([0.0; 2]);
        let t0 = from + done as f64 / rate as f64;
        let t1 = t0 + n as f64 / rate as f64;
        for (clip, buf) in track.clips.iter().zip(&bufs) {
            let Some(buf) = buf else { continue };
            if clip.muted || clip.end() <= t0 || clip.start >= t1 || buf.frames() == 0 {
                continue;
            }
            let ch = buf.num_channels();
            let mr = buf.rate as f64;
            let a = (((clip.start - t0) * rate as f64).ceil().max(0.0)) as usize;
            let b = (((clip.end() - t0) * rate as f64).floor().max(0.0) as usize).min(n);
            for (i, f) in frame.iter_mut().enumerate().take(b).skip(a) {
                let t = t0 + i as f64 / rate as f64;
                let src = (clip.timeline_to_source(t) * mr).round();
                if src < 0.0 || src as usize >= buf.frames() {
                    continue;
                }
                let s = src as usize;
                let g = clip.gain_at(t);
                let l = buf.channels[0][s];
                let r = if ch > 1 { buf.channels[1][s] } else { l };
                f[0] += l * g;
                f[1] += r * g;
            }
        }
        each(frame);
        done += n;
    }
}

/// The track's level in 10 ms windows (dBFS RMS), from `from` to `to`.
pub fn dry_levels(
    track: &Track,
    media: &dyn Fn(MediaId) -> Option<Arc<AudioBuffer>>,
    rate: u32,
    from: f64,
    to: f64,
) -> Vec<f32> {
    let win = ((WIN * rate as f64).round() as usize).max(1);
    let mut out = Vec::new();
    let (mut acc, mut k) = (0.0f64, 0usize);
    each_dry_chunk(track, media, rate, from, to, |frames| {
        for f in frames {
            acc += (f[0] as f64 * f[0] as f64 + f[1] as f64 * f[1] as f64) * 0.5;
            k += 1;
            if k == win {
                out.push((10.0 * (acc / win as f64).max(1e-20).log10()) as f32);
                acc = 0.0;
                k = 0;
            }
        }
    });
    out
}

/// Integrated loudness of the track's clips as recorded.
pub fn dry_loudness(
    track: &Track,
    media: &dyn Fn(MediaId) -> Option<Arc<AudioBuffer>>,
    rate: u32,
    from: f64,
    to: f64,
) -> Option<f64> {
    let mut m = LiveLoudness::new(rate);
    each_dry_chunk(track, media, rate, from, to, |f| m.feed(f));
    m.integrated()
}

#[derive(Debug, Clone, Copy, PartialEq)]
pub struct DuckSettings {
    /// The voice counts as talking above this (dBFS RMS).
    pub threshold_db: f32,
    /// How far the bed goes down.
    pub reduce_db: f32,
    /// Fade down, ending as the voice starts.
    pub fade_down: f64,
    /// Fade back up, starting as the voice stops.
    pub fade_up: f64,
    /// Gaps in the talking shorter than this stay ducked.
    pub bridge: f64,
}

impl Default for DuckSettings {
    fn default() -> Self {
        Self {
            threshold_db: -40.0,
            reduce_db: -15.0,
            fade_down: 0.3,
            fade_up: 0.8,
            bridge: 1.0,
        }
    }
}

/// Where the talking is, in seconds, from window levels starting at
/// `from` (several voices: the loudest at each moment).
pub fn talking(levels: &[f32], from: f64, s: &DuckSettings) -> Vec<(f64, f64)> {
    let mut runs: Vec<(f64, f64)> = Vec::new();
    let mut i = 0;
    while i < levels.len() {
        if levels[i] > s.threshold_db {
            let mut j = i;
            while j < levels.len() && levels[j] > s.threshold_db {
                j += 1;
            }
            let (a, b) = (from + i as f64 * WIN, from + j as f64 * WIN);
            // A blip under 50 ms is a click, not talking.
            if b - a >= 0.05 {
                match runs.last_mut() {
                    Some(l) if a - l.1 < s.bridge => l.1 = b,
                    _ => runs.push((a, b)),
                }
            }
            i = j;
        } else {
            i += 1;
        }
    }
    runs
}

/// The dip, as (time, dB) points: 0 dB away from the talking.
pub fn duck_curve(runs: &[(f64, f64)], s: &DuckSettings, from: f64, to: f64) -> Vec<(f64, f64)> {
    let r = s.reduce_db as f64;
    let mut pts: Vec<(f64, f64)> = Vec::new();
    // Join runs whose fades would meet.
    let mut joined: Vec<(f64, f64)> = Vec::new();
    for &(a, b) in runs {
        match joined.last_mut() {
            Some(l) if a - s.fade_down <= l.1 + s.fade_up => l.1 = b,
            _ => joined.push((a, b)),
        }
    }
    for (a, b) in joined {
        let down = (a - s.fade_down).max(from);
        let up = (b + s.fade_up).min(to);
        if down > from || a > from {
            pts.push((down, 0.0));
        }
        pts.push((a.max(from), r));
        pts.push((b.min(to), r));
        if up > b {
            pts.push((up, 0.0));
        }
    }
    pts
}

/// Value of a piecewise-linear curve (holding at its ends; 0 if empty).
fn curve_at(pts: &[(f64, f64)], t: f64) -> f64 {
    match pts.iter().position(|p| p.0 > t) {
        None => pts.last().map_or(0.0, |p| p.1),
        Some(0) => pts[0].1,
        Some(i) => {
            let (a, b) = (pts[i - 1], pts[i]);
            let k = if b.0 > a.0 {
                (t - a.0) / (b.0 - a.0)
            } else {
                1.0
            };
            a.1 + (b.1 - a.1) * k
        }
    }
}

/// Writes the dip into the track's volume lane, on top of what is there,
/// between `from` and `to`.
pub fn write_duck(track: &mut Track, dip: &[(f64, f64)], from: f64, to: f64) {
    if dip.is_empty() {
        return;
    }
    let idx = match track
        .lanes
        .iter()
        .position(|l| l.target == LaneTarget::Volume)
    {
        Some(i) => i,
        None => {
            track.lanes.push(Lane::new(LaneTarget::Volume));
            track.lanes.len() - 1
        }
    };
    let lane = &mut track.lanes[idx];
    let had: Vec<LanePoint> = lane.points.clone();
    let base = |t: f64| af2_core::automation::value_at(&had, t).unwrap_or(0.0);
    let mut times: Vec<f64> = dip.iter().map(|p| p.0).collect();
    times.extend(
        had.iter()
            .map(|p| p.time)
            .filter(|t| (from..=to).contains(t)),
    );
    times.push(from);
    times.push(to);
    times.sort_by(f64::total_cmp);
    times.dedup_by(|a, b| (*a - *b).abs() < 1e-6);
    let pts: Vec<LanePoint> = times
        .into_iter()
        .map(|t| LanePoint {
            time: t,
            value: (base(t) + curve_at(dip, t)).max(af2_core::automation::SILENT_DB - 0.1),
            curve: Default::default(),
        })
        .collect();
    lane.replace_span(from, to, &pts);
    lane.enabled = true;
    track.show_lanes = true;
}

/// The clip gain change for each track to reach `target` (None: the
/// quietest of them). Changes under 0.5 LU are left out.
pub fn balance(loud: &[(TrackId, f64)], target: Option<f64>) -> Vec<(TrackId, f32)> {
    let Some(goal) = target.or_else(|| loud.iter().map(|l| l.1).min_by(f64::total_cmp)) else {
        return Vec::new();
    };
    loud.iter()
        .map(|(id, l)| (*id, (goal - l) as f32))
        .filter(|(_, d)| d.abs() >= 0.5)
        .collect()
}

/// A guess from the name: music, beds, themes and effects tracks are
/// what gets ducked; the rest are voices.
pub fn sounds_like_music(name: &str) -> bool {
    let n = name.to_lowercase();
    [
        "music", "bed", "theme", "intro", "outro", "jingle", "sfx", "effect", "ambien", "song",
        "stinger",
    ]
    .iter()
    .any(|w| n.contains(w))
}

/// Strip Silence settings.
#[derive(Debug, Clone, Copy, PartialEq)]
pub struct StripSettings {
    pub quiet_db: f32,
    pub min_quiet: f64,
    pub sound_db: f32,
    pub min_sound: f64,
    /// Silence left around each cut, in total.
    pub keep: f64,
    /// Take the silent pieces out (otherwise only split there).
    pub remove: bool,
}

impl Default for StripSettings {
    fn default() -> Self {
        Self {
            quiet_db: -50.0,
            min_quiet: 1.0,
            sound_db: -40.0,
            min_sound: 0.2,
            keep: 0.3,
            remove: true,
        }
    }
}

/// Splits the clips of the tracks `ids` at their silences (and takes
/// the silent pieces out when asked). Returns how many silences.
pub fn strip_silence(
    session: &mut Session,
    ids: &[TrackId],
    media: &dyn Fn(MediaId) -> Option<Arc<AudioBuffer>>,
    set: &StripSettings,
) -> usize {
    let rate = session.rate;
    let rule = af2_dsp::repair::SilenceRule {
        quiet_db: set.quiet_db,
        min_quiet: (set.min_quiet / WIN).round().max(1.0) as usize,
        sound_db: set.sound_db,
        min_sound: (set.min_sound / WIN).round().max(1.0) as usize,
    };
    let mut count = 0;
    for &tid in ids {
        let Some(track) = session.track_mut(tid).map(|t| t.clone()) else {
            continue;
        };
        for clip in track.clips.iter().filter(|c| !c.props.locked) {
            let mut one = track.clone();
            one.clips = vec![clip.clone()];
            let lv = dry_levels(&one, media, rate, clip.start, clip.end());
            let gaps = af2_dsp::repair::find_silences(&lv, rule);
            // Right to left, so the clip keeps its id on the left.
            for g in gaps.iter().rev() {
                let a = clip.start + g.start as f64 * WIN;
                let b = (clip.start + g.end() as f64 * WIN).min(clip.end());
                let k = set.keep.min(b - a) / 2.0;
                let (cut_a, cut_b) = (a + k, b - k);
                if cut_b - cut_a < 0.02 {
                    continue;
                }
                let at_end = cut_b >= clip.end() - 1e-6;
                let at_start = cut_a <= clip.start + 1e-6;
                if !at_end {
                    session.split_clip(clip.id, cut_b);
                }
                let mid = if at_start {
                    Some(clip.id)
                } else {
                    session.split_clip(clip.id, cut_a)
                };
                if set.remove {
                    if let Some(m) = mid {
                        session.remove_clip(m);
                    }
                }
                count += 1;
            }
        }
    }
    count
}



// --- As project operations (one undo step each) ------------------------------------

/// Tracks whose names say voice (not music), with clips: the voices; the
/// others with clips: what gets ducked.
pub fn guess_voices(s: &Session) -> (Vec<TrackId>, Vec<TrackId>) {
    let audio: Vec<&Track> = s.tracks.iter().filter(|t| t.kind == TrackKind::Audio && !t.clips.is_empty()).collect();
    (
        audio.iter().filter(|t| !sounds_like_music(&t.name)).map(|t| t.id).collect(),
        audio.iter().filter(|t| sounds_like_music(&t.name)).map(|t| t.id).collect(),
    )
}

impl crate::Project {
    fn span_of(&self) -> (f64, f64) {
        match self.selection() {
            Some((a, b)) if b - a > 1e-3 => (a, b),
            _ => (0.0, self.session.duration()),
        }
    }

    /// Auto Duck: how many stretches of talking were ducked under.
    pub fn auto_duck(
        &mut self,
        voices: &[TrackId],
        ducked: &[TrackId],
        set: &DuckSettings,
        media: &dyn Fn(MediaId) -> Option<Arc<AudioBuffer>>,
    ) -> usize {
        let (from, to) = self.span_of();
        let rate = self.session.rate;
        let mut levels: Vec<f32> = Vec::new();
        for t in self.session.tracks.iter().filter(|t| voices.contains(&t.id)) {
            let lv = dry_levels(t, media, rate, from, to);
            if levels.len() < lv.len() {
                levels.resize(lv.len(), -200.0);
            }
            for (a, b) in levels.iter_mut().zip(lv) {
                *a = a.max(b);
            }
        }
        let runs = talking(&levels, from, set);
        if runs.is_empty() {
            return 0;
        }
        let dip = duck_curve(&runs, set, from, to);
        let before = self.session.clone();
        for t in self.session.tracks.iter_mut().filter(|t| ducked.contains(&t.id)) {
            write_duck(t, &dip, from, to);
        }
        self.commit("Auto Duck", before);
        runs.len()
    }

    /// Speaker Balance: how many tracks' clip gain changed.
    pub fn speaker_balance(
        &mut self,
        tracks: &[TrackId],
        target: Option<f64>,
        media: &dyn Fn(MediaId) -> Option<Arc<AudioBuffer>>,
    ) -> usize {
        let (from, to) = self.span_of();
        let rate = self.session.rate;
        let loud: Vec<(TrackId, f64)> = self
            .session
            .tracks
            .iter()
            .filter(|t| tracks.contains(&t.id))
            .filter_map(|t| dry_loudness(t, media, rate, from, to).map(|l| (t.id, l)))
            .collect();
        let changes = balance(&loud, target);
        if changes.is_empty() {
            return 0;
        }
        let before = self.session.clone();
        for (id, delta) in &changes {
            if let Some(t) = self.session.track_mut(*id) {
                for c in &mut t.clips {
                    c.gain_db += delta;
                }
            }
        }
        self.commit("Speaker Balance", before);
        changes.len()
    }

    /// Strip Silence on `tracks`: how many silences were cut.
    pub fn strip_silence_on(
        &mut self,
        tracks: &[TrackId],
        set: &StripSettings,
        media: &dyn Fn(MediaId) -> Option<Arc<AudioBuffer>>,
    ) -> usize {
        let before = self.session.clone();
        let mut s = before.clone();
        let n = strip_silence(&mut s, tracks, media, set);
        if n > 0 {
            self.session = s;
            self.commit("Strip Silence", before);
        }
        n
    }

    /// Two voices with a clean-up chain, a music bed and a sound effects
    /// track, named so Auto Duck picks them up.
    pub fn add_podcast_tracks(&mut self) {
        let before = self.session.clone();
        for (name, voice) in [("Host", true), ("Guest", true), ("Music Bed", false), ("Sound Effects", false)] {
            let id = self.session.add_track_of(TrackKind::Audio);
            if let Some(t) = self.session.track_mut(id) {
                t.name = name.to_string();
                if voice {
                    t.chain = crate::rack_presets::spoken_voice();
                }
            }
        }
        self.commit("Add Podcast Tracks", before);
    }
}
