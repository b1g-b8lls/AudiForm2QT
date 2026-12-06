// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.
// Adapted from AudiForm 2's app/src/prerender.rs (renders, fingerprints,
// the cache folder, the session playback hears) and app/src/track_views.rs
// (the button's states and words), © The Audiform2 contributors,
// GPL-3.0-or-later.

//! Pre-render: a track's clips through its effects, rendered ahead.
//!
//! With Pre-render on, a track's clips (or its MIDI notes through its
//! instrument) and its effect rack are rendered in the background. Once
//! the render is ready, playback plays it in place of the clips and
//! effects, so heavy plug-ins rest. What comes after the effects stays
//! live: the fader, pan, mono, polarity, sends, output and the 3D spot.
//!
//! Each render is named after a fingerprint of everything that shapes the
//! track's sound before its fader. Any change gives a new fingerprint: the
//! live track plays again while the new render is made and takes over
//! when it is ready. Going back to an earlier state reuses its render from
//! the cache folder, where renders are kept as chunked 24-bit FLAC and
//! streamed from disk.

use std::borrow::Cow;
use std::collections::hash_map::DefaultHasher;
use std::collections::HashMap;
use std::hash::{Hash, Hasher};
use std::path::{Path, PathBuf};
use std::sync::Arc;

use af2_core::{AudioBuffer, Clip, ClipId, MediaId, MediaItem, Session, TrackId, TrackKind};

use crate::jobs::{self, Class, Ctx, Handle};
use crate::Editor;

/// Seconds of effect tail the progress counts on past the track's last
/// sound (the render goes on until the tail has died away).
const TAIL: f64 = 6.0;
/// How many renders the cache folder keeps at least, newest first...
const KEEP: usize = 24;
/// ...and beyond that, as many more as fit in this many bytes.
const KEEP_BYTES: u64 = 3_000_000_000;
/// Frames per chunk in a render's cache file.
const CHUNK: usize = 65_536;

/// A finished render: played from disk through `stream`, standing in the
/// mix as `stand_in` (an empty buffer the engine knows it by).
#[derive(Clone)]
pub struct Ready {
    pub frames: usize,
    pub stand_in: Arc<AudioBuffer>,
    pub stream: Arc<af2_engine::disk::DiskStream>,
}

/// Opens a render's cache file for streaming.
fn open_render(path: &Path) -> Result<Ready, String> {
    let c = af2_io::chunked::Chunked::open(path)?;
    let (rate, channels, frames, chunk) = (c.rate, c.channels, c.frames, c.chunk);
    let mut file: Option<std::fs::File> = None;
    let load = Box::new(move |k: usize| {
        if file.is_none() {
            file = std::fs::File::open(&c.path).ok();
        }
        c.read(file.as_mut()?, k).ok()
    });
    let stream = af2_engine::disk::DiskStream::open(rate, channels, frames, chunk, load)?;
    Ok(Ready { frames, stand_in: af2_engine::disk::stand_in(&stream), stream })
}

/// Where one pre-rendered track stands.
#[derive(Default)]
struct Entry {
    /// The fingerprint being rendered now, and its task.
    rendering: Option<(u64, Handle<Ready>)>,
    /// A finished render and its fingerprint.
    ready: Option<(u64, Ready)>,
    /// A fingerprint whose render failed (not tried again until pre-render
    /// is switched off and on).
    failed: Option<u64>,
    /// The fingerprint of the track as it is now (None: it cannot be
    /// rendered alone, or its audio is missing).
    now: Option<u64>,
}

impl Entry {
    fn rendering_key(&self) -> Option<u64> {
        self.rendering.as_ref().map(|r| r.0)
    }

    /// Stops the render running, if any (its result is no longer wanted).
    fn stop_rendering(&mut self) {
        if let Some((_, h)) = self.rendering.take() {
            h.cancel();
        }
    }
}

impl Drop for Entry {
    fn drop(&mut self) {
        self.stop_rendering();
    }
}

/// A render to start: the track, its fingerprint, the cache file, the
/// track alone and the audio it plays.
type Job = (TrackId, u64, PathBuf, Session, HashMap<MediaId, Arc<AudioBuffer>>);

/// Every pre-rendered track's state (kept in the Multitrack's state).
#[derive(Default)]
pub struct Prerender {
    entries: HashMap<TrackId, Entry>,
    /// What the fingerprints were worked out from (session, version, files).
    checked: Option<(u64, u64, u64)>,
    /// Bumped whenever what plays changes (a render came or went).
    pub version: u64,
    /// The cache folder (set by the app; else the data folder's).
    pub dir: Option<PathBuf>,
}

impl Prerender {
    fn cache_dir(&self) -> PathBuf {
        self.dir.clone().unwrap_or_else(|| af2_separation::app_dir().join("prerender"))
    }
}

/// Where a pre-rendered track stands, for the interface.
#[derive(Clone, Copy, PartialEq, Eq, Debug)]
pub enum Status {
    /// Its render plays.
    Ready,
    /// Being rendered; the live track plays meanwhile.
    Rendering,
    /// On, but nothing to play yet (it cannot be rendered alone, or its
    /// audio is missing).
    Waiting,
    /// Its render failed; the live track plays.
    Failed,
}

impl Status {
    /// The bridge's code: 1 ready, 2 rendering, 3 waiting, 4 failed (0
    /// is off).
    pub fn code(self) -> u8 {
        match self {
            Status::Ready => 1,
            Status::Rendering => 2,
            Status::Waiting => 3,
            Status::Failed => 4,
        }
    }
}

/// The id a track's render goes by as a media item (never a real one's).
fn render_media(id: TrackId) -> MediaId {
    (1 << 62) | id
}

/// The track alone as its render hears it: clips, notes, instrument and
/// effects (with their automation), through nothing after the effects.
fn alone(s: &Session, id: TrackId) -> Session {
    let mut out = s.clone();
    out.tracks.retain(|t| t.id == id);
    for t in &mut out.tracks {
        t.mute = false;
        t.solo = false;
        t.volume_db = 0.0;
        t.pan = 0.0;
        t.mono = false;
        t.polarity = false;
        t.prerender = false;
        t.monitor = false;
        t.armed = false;
        t.output = None;
        t.sends.clear();
        t.lanes.retain(|l| l.target.in_rack());
    }
    out.master_db = 0.0;
    out.master_pan = 0.0;
    out.master_mono = false;
    out.master_invert = false;
    out.master_chain.clear();
    out.master_rack = Default::default();
    out.master_lanes.clear();
    // Rendered as plain stereo; the room spot is applied live after it.
    out.space = None;
    out
}

/// The fingerprint of what shapes the track's sound before its fader, or
/// None when it cannot be rendered alone (a bus, an effect keyed by
/// another track) or `file` has no audio for one of its clips.
fn fingerprint(s: &Session, id: TrackId, file: &dyn Fn(MediaId) -> Option<(u64, usize)>) -> Option<u64> {
    let t = s.tracks.iter().find(|t| t.id == id)?;
    if t.kind == TrackKind::Bus || t.chain.iter().any(|c| c.sidechain.is_some()) {
        return None;
    }
    let mut used: Vec<(&MediaItem, (u64, usize))> = Vec::new();
    for m in s.media.iter().filter(|m| t.clips.iter().any(|c| c.media == m.id)) {
        used.push((m, file(m.id)?));
    }
    let lanes: Vec<_> = t.lanes.iter().filter(|l| l.target.in_rack()).collect();
    let text = serde_json::to_string(&(
        &t.kind,
        &t.clips,
        &t.midi,
        &t.instrument,
        &t.soundfont,
        &t.chain,
        &t.rack,
        &lanes,
        &t.automation,
        used.iter().map(|(m, f)| (&m.path, m.duration, m.rate, m.channels, f)).collect::<Vec<_>>(),
        s.rate,
        &s.tempo,
    ))
    .ok()?;
    let mut h = DefaultHasher::new();
    text.hash(&mut h);
    Some(h.finish())
}

/// `session` as playback hears it: every pre-rendered track whose render
/// is current plays that render in place of its clips and effects.
fn heard<'a>(s: &'a Session, pr: &Prerender) -> Cow<'a, Session> {
    let ready: Vec<(TrackId, usize)> = s
        .tracks
        .iter()
        .filter(|t| t.prerender)
        .filter_map(|t| {
            let e = pr.entries.get(&t.id)?;
            let (key, r) = e.ready.as_ref()?;
            (e.now == Some(*key)).then_some((t.id, r.frames))
        })
        .collect();
    if ready.is_empty() {
        return Cow::Borrowed(s);
    }
    let mut out = s.clone();
    for (id, frames) in ready {
        let media = render_media(id);
        let len = frames as f64 / s.rate as f64;
        let Some(t) = out.tracks.iter_mut().find(|t| t.id == id) else {
            continue;
        };
        let name = format!("{} (pre-rendered)", t.name);
        t.clips = vec![Clip {
            id: (1 << 62) | id as ClipId,
            media,
            name: name.clone(),
            start: 0.0,
            offset: 0.0,
            length: len,
            gain_db: 0.0,
            fade_in: 0.0,
            fade_out: 0.0,
            muted: false,
            props: Default::default(),
            ext_id: None,
        }];
        t.midi.clear();
        t.kind = TrackKind::Audio;
        t.chain.clear();
        t.rack = Default::default();
        t.lanes.retain(|l| !l.target.in_rack());
        out.media.push(MediaItem { id: media, name, path: None, duration: len, rate: s.rate, channels: 2, ext_id: None });
    }
    Cow::Owned(out)
}

impl Editor {
    fn prerender_track(&self, id: TrackId) -> Option<&af2_core::session::Track> {
        self.multi.project.as_ref()?.session.tracks.iter().find(|t| t.id == id)
    }

    /// Where a pre-rendered track stands (None: pre-render is off).
    pub(crate) fn prerender_status(&self, id: TrackId) -> Option<Status> {
        if !self.prerender_track(id)?.prerender {
            return None;
        }
        Some(match self.multi.prerender.entries.get(&id) {
            Some(e) if e.now.is_some() && e.ready.as_ref().map(|r| r.0) == e.now => Status::Ready,
            Some(e) if e.rendering.is_some() => Status::Rendering,
            Some(e) if e.now.is_some() && e.failed == e.now => Status::Failed,
            _ => Status::Waiting,
        })
    }

    /// How far a pre-rendered track's render is (0 to 1), while it renders.
    pub(crate) fn prerender_progress(&self, id: TrackId) -> Option<f32> {
        self.prerender_track(id).filter(|t| t.prerender)?;
        let e = self.multi.prerender.entries.get(&id)?;
        let (_, h) = e.rendering.as_ref()?;
        Some(h.fraction().clamp(0.0, 0.999))
    }

    /// The session as playback hears it (see [`heard`]).
    pub(crate) fn heard_session(&self) -> Cow<'_, Session> {
        let s = match self.multi.project.as_ref() {
            Some(p) => heard(&p.session, &self.multi.prerender),
            None => return Cow::Owned(Session::default()),
        };
        // While recording, what is being recorded over is not heard.
        match self.recording_cut() {
            Some((tracks, at)) => Cow::Owned(af2_appcore::record::silence_under_recording(&s, &tracks, at)),
            None => s,
        }
    }

    /// While recording onto tracks: the tracks recorded onto (the armed
    /// audio tracks, and the ones the take was planned for) and where the
    /// recording began (upstream's state.rs recording_cut).
    pub(crate) fn recording_cut(&self) -> Option<(Vec<TrackId>, f64)> {
        let at = self.recording_onto_tracks()?;
        let p = self.multi.project.as_ref()?;
        let mut tracks: Vec<TrackId> = p
            .session
            .tracks
            .iter()
            .filter(|t| t.armed && t.kind == af2_core::TrackKind::Audio)
            .map(|t| t.id)
            .collect();
        for i in 0..self.take_count() {
            for (t, _, to) in self.spans_of_take(i) {
                if to.is_none() && !tracks.contains(&t) {
                    tracks.push(t);
                }
            }
        }
        Some((tracks, at))
    }

    /// The audio playback uses for media `m`: a track's render, or the file.
    pub(crate) fn heard_media(&self, m: MediaId) -> Option<Arc<AudioBuffer>> {
        if m >> 62 == 1 {
            let id = m & !(1 << 62);
            return self.multi.prerender.entries.get(&id).and_then(|e| e.ready.as_ref().map(|r| r.1.stand_in.clone()));
        }
        self.media_buffer(m)
    }

    /// Pre-render on or off for a track, as one undo step.
    pub(crate) fn mt_set_prerender(&mut self, track: u64, on: bool) -> bool {
        let ok = self.multi.project.as_mut().is_some_and(|p| p.edit_track(track, "Pre-render", |t| t.prerender = on));
        self.mt_edited(ok)
    }

    pub(crate) fn mt_set_prerender_dir(&mut self, dir: &str) {
        self.multi.prerender.dir = (!dir.is_empty()).then(|| PathBuf::from(dir));
    }

    /// Picks up finished renders and starts one for each pre-rendered track
    /// whose sound changed. Cheap when nothing changed. True when what
    /// playback hears changed (a render came or went).
    pub(crate) fn prerender_poll(&mut self) -> bool {
        self.prerender_hint();
        let mut moved = false;
        let pr = &mut self.multi.prerender;
        for e in pr.entries.values_mut() {
            let Some((key, h)) = e.rendering.as_mut() else { continue };
            let Some(done) = h.try_take() else { continue };
            let key = *key;
            e.rendering = None;
            match done {
                Ok(r) => {
                    e.ready = Some((key, r));
                    e.failed = None;
                    moved = true;
                }
                Err(err) if err == jobs::CANCELLED => {}
                // A failed render (a panic included) shows as failed
                // rather than rendering for ever.
                Err(err) => {
                    eprintln!("pre-render failed: {err}");
                    e.failed = Some(key);
                }
            }
        }
        let Some(p) = self.multi.project.as_ref() else {
            let had = !self.multi.prerender.entries.is_empty();
            self.multi.prerender.entries.clear();
            self.multi.prerender.checked = None;
            if had || moved {
                self.multi.prerender.version += 1;
            }
            return had || moved;
        };
        let any = p.session.tracks.iter().any(|t| t.prerender);
        if !any && self.multi.prerender.entries.is_empty() {
            if moved {
                self.multi.prerender.version += 1;
            }
            return moved;
        }
        let files = {
            let mut h = DefaultHasher::new();
            for d in &self.docs {
                (d.id, d.version()).hash(&mut h);
            }
            let mut m: Vec<_> = self.multi.media_docs.iter().collect();
            m.sort();
            m.hash(&mut h);
            h.finish()
        };
        let check = (p.key, p.version(), files);
        if self.multi.prerender.checked == Some(check) {
            if moved {
                self.multi.prerender.version += 1;
            }
            return moved;
        }
        self.multi.prerender.checked = Some(check);
        let snapshot = |pr: &Prerender| {
            let mut v: Vec<(TrackId, Option<u64>, bool)> =
                pr.entries.iter().map(|(id, e)| (*id, e.now, e.ready.is_some())).collect();
            v.sort();
            v
        };
        let before = snapshot(&self.multi.prerender);
        // What each pre-rendered track sounds like now.
        let session = &p.session;
        let file = |m: MediaId| {
            let d = self.multi.media_docs.get(&m)?;
            let doc = self.docs.iter().find(|x| x.id == *d)?;
            Some((doc.version(), doc.frames()))
        };
        let keys: Vec<(TrackId, Option<u64>)> =
            session.tracks.iter().filter(|t| t.prerender).map(|t| (t.id, fingerprint(session, t.id, &file))).collect();
        let dir = self.multi.prerender.cache_dir();
        let rate = session.rate;
        let mut jobs: Vec<Job> = Vec::new();
        let mut found: Vec<(TrackId, u64, Ready)> = Vec::new();
        for &(id, key) in &keys {
            let Some(key) = key else { continue };
            if let Some(e) = self.multi.prerender.entries.get(&id) {
                if e.ready.as_ref().is_some_and(|r| r.0 == key)
                    || e.rendering_key() == Some(key)
                    || e.failed == Some(key)
                {
                    continue;
                }
            }
            let path = dir.join(format!("{key:016x}.afr"));
            if let Ok(r) = open_render(&path) {
                if r.stream.rate == rate {
                    // Used again: it counts as new, so tidying keeps it.
                    touch(&path);
                    found.push((id, key, r));
                    continue;
                }
            }
            let job = alone(session, id);
            let media = job.media.iter().filter_map(|m| self.media_buffer(m.id).map(|b| (m.id, b))).collect();
            jobs.push((id, key, path, job, media));
        }
        let pr = &mut self.multi.prerender;
        pr.entries.retain(|id, _| keys.iter().any(|k| k.0 == *id));
        for (id, key) in &keys {
            let e = pr.entries.entry(*id).or_default();
            e.now = *key;
            // A render of what the track no longer sounds like is stopped.
            if e.rendering.is_some() && e.rendering_key() != *key {
                e.stop_rendering();
            }
        }
        for (id, key, r) in found {
            if let Some(e) = pr.entries.get_mut(&id) {
                e.ready = Some((key, r));
                moved = true;
            }
        }
        for (id, key, path, job, media) in jobs {
            let Some(e) = pr.entries.get_mut(&id) else { continue };
            let name = job.tracks.first().map(|t| t.name.clone()).unwrap_or_default();
            let dir = dir.clone();
            // A heavy task: a few at a time, so a session opening with
            // every track pre-rendered doesn't render them all at once.
            let h = jobs::spawn(format!("Pre-rendering {name}"), Class::Heavy, move |ctx| {
                af2_engine::pool::background_priority();
                af2_engine::denormal::flush_to_zero();
                let done = render(&job, &media, &path, ctx);
                prune(&dir);
                done
            });
            e.stop_rendering();
            e.rendering = Some((key, h));
        }
        let after = snapshot(pr);
        if moved || before != after {
            pr.version += 1;
            return true;
        }
        false
    }

    /// Tells each playing render where playback will go next, so its audio
    /// is loaded before then: the cursor while stopped.
    fn prerender_hint(&self) {
        if self.multi.prerender.entries.is_empty() {
            return;
        }
        let Some(p) = self.multi.project.as_ref() else { return };
        let playing = self.engine.as_ref().is_some_and(|e| e.is_playing());
        let frame = (!playing).then(|| (p.cursor().max(0.0) * p.session.rate as f64) as usize);
        for e in self.multi.prerender.entries.values() {
            if let Some((_, r)) = &e.ready {
                r.stream.hint(frame);
            }
        }
    }

    /// A fingerprint of every pre-rendered track's state as the headers
    /// show it (status, and progress in steps of 2%).
    pub(crate) fn prerender_shown(&self) -> u64 {
        let Some(p) = self.multi.project.as_ref() else { return 0 };
        let mut h = DefaultHasher::new();
        for t in p.session.tracks.iter().filter(|t| t.prerender) {
            t.id.hash(&mut h);
            self.prerender_status(t.id).map(Status::code).hash(&mut h);
            self.prerender_progress(t.id).map(|f| (f * 50.0) as u32).hash(&mut h);
        }
        h.finish()
    }
}

/// Renders one track alone (stereo at the session rate from the start),
/// saves it to the cache folder and opens it to stream from there.
fn render(job: &Session, media: &HashMap<MediaId, Arc<AudioBuffer>>, path: &Path, ctx: &Ctx) -> Result<Ready, String> {
    let rate = job.rate;
    let program = af2_engine::mix_program(job, &|m| media.get(&m).cloned(), rate);
    let end = job.duration();
    let total = (((end + TAIL) * rate as f64).round() as usize).max(1);
    let mut inter = Vec::with_capacity(total * 2);
    // Effect tails ring on until they fall under about -90 dBFS (at most
    // 30 s), as in a mixdown: a long reverb is never cut short.
    let tail = Some(af2_engine::Tail::MIXDOWN);
    ctx.set_fraction(0.0);
    af2_engine::render_each_tail(program, rate, 0.0, end, false, tail, |b| {
        inter.extend_from_slice(b);
        ctx.set_fraction(((inter.len() / 2) as f64 / total as f64).min(0.999) as f32);
        #[cfg(test)]
        tests::hook(job);
        // A render no longer wanted (the track changed) stops here.
        !ctx.cancelled()
    });
    ctx.check()?;
    if let Some(d) = path.parent() {
        std::fs::create_dir_all(d).map_err(|e| format!("{}: {e}", d.display()))?;
    }
    // Written beside it and renamed: a render cut short never leaves a
    // broken file that a later start would take for a finished one.
    jobs::write_atomically(path, |tmp| af2_io::chunked::write_interleaved(tmp, rate, 2, &inter, CHUNK))?;
    drop(inter);
    open_render(path)
}

/// Marks a render file as just used.
fn touch(path: &Path) {
    if let Ok(f) = std::fs::OpenOptions::new().write(true).open(path) {
        let _ = f.set_modified(std::time::SystemTime::now());
    }
}

/// Removes old renders: the newest [`KEEP`] stay, and more while they fit
/// in [`KEEP_BYTES`].
fn prune(dir: &Path) {
    let Ok(read) = std::fs::read_dir(dir) else { return };
    let mut files: Vec<(std::time::SystemTime, PathBuf, u64)> = Vec::new();
    for e in read.flatten() {
        let p = e.path();
        if p.extension().and_then(|x| x.to_str()) == Some("afr") {
            if let Ok(m) = e.metadata() {
                if let Ok(t) = m.modified() {
                    files.push((t, p, m.len()));
                }
            }
        }
    }
    files.sort_by_key(|a| std::cmp::Reverse(a.0));
    let mut total = 0u64;
    for (k, (_, path, len)) in files.into_iter().enumerate() {
        total += len;
        if k >= KEEP && total > KEEP_BYTES {
            let _ = std::fs::remove_file(path);
        }
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    use af2_core::automation::LaneTarget;

    fn session() -> (Session, TrackId) {
        let mut s = Session::new("s", 48_000, 0);
        let id = s.add_track_of(TrackKind::Audio);
        let t = s.track_mut(id).unwrap();
        t.prerender = true;
        t.volume_db = -6.0;
        t.pan = 0.5;
        (s, id)
    }

    fn amplify() -> af2_core::session::EffectSlot {
        af2_appcore::fx::register();
        af2_appcore::fx::new_slot("amplify")
    }

    /// Test renders of a track by a magic name misbehave: "panics" panics
    /// as it renders, "slow" takes its time over each block.
    pub(super) fn hook(job: &Session) {
        match job.tracks.first().map(|t| t.name.as_str()) {
            Some("panics") => panic!("a test render panics"),
            Some("slow") => std::thread::sleep(std::time::Duration::from_millis(20)),
            _ => {}
        }
    }

    /// A scratch cache folder of the test's own.
    fn scratch(name: &str) -> PathBuf {
        let d = std::env::temp_dir().join(format!("af2qt-prerender-{name}-{}", std::process::id()));
        let _ = std::fs::remove_dir_all(&d);
        std::fs::create_dir_all(&d).unwrap();
        d
    }

    #[test]
    fn the_fingerprint_follows_the_sound_not_the_fader() {
        let (mut s, id) = session();
        let none = |_: MediaId| None;
        let a = fingerprint(&s, id, &none).unwrap();
        let t = s.track_mut(id).unwrap();
        t.volume_db = 3.0;
        t.pan = -1.0;
        t.mute = true;
        t.monitor = true;
        t.height = 200.0;
        assert_eq!(fingerprint(&s, id, &none), Some(a));
        s.track_mut(id).unwrap().chain.push(amplify());
        assert_ne!(fingerprint(&s, id, &none), Some(a));
    }

    #[test]
    fn rack_lanes_go_into_the_render_and_fader_lanes_stay_live() {
        let (mut s, id) = session();
        let t = s.track_mut(id).unwrap();
        t.lanes.push(af2_core::automation::Lane::new(LaneTarget::Rack(af2_core::automation::RackParam::Output)));
        t.lanes.push(af2_core::automation::Lane::new(LaneTarget::Volume));
        let solo = alone(&s, id);
        assert_eq!(solo.tracks[0].lanes.len(), 1);
        assert!(solo.tracks[0].lanes[0].target.in_rack());
        assert_eq!((solo.tracks[0].volume_db, solo.tracks[0].pan), (0.0, 0.0));
    }

    #[test]
    fn a_keyed_effect_or_a_bus_is_not_rendered_alone() {
        let (mut s, id) = session();
        let mut slot = amplify();
        slot.sidechain = Some(id);
        s.track_mut(id).unwrap().chain.push(slot);
        assert_eq!(fingerprint(&s, id, &|_| None), None);
        let bus = s.add_track_of(TrackKind::Bus);
        assert_eq!(fingerprint(&s, bus, &|_| None), None);
    }

    /// An editor with a session of one audio track playing a 0.5 s tone
    /// (from an open file), its cache in a scratch folder.
    fn editor_with_tone(name: &str) -> (Editor, TrackId, PathBuf) {
        let mut ed = crate::new_editor_for_tests();
        ed.mt_new_session(48_000);
        let dir = scratch(name);
        ed.multi.prerender.dir = Some(dir.clone());
        let mut b = AudioBuffer::new(48_000, 1, 24_000);
        for (i, x) in b.channels[0].iter_mut().enumerate() {
            *x = (i as f32 * 0.05).sin() * 0.3;
        }
        let doc = af2_appcore::Doc::new(None, b);
        let doc_id = doc.id;
        ed.docs.push(doc);
        ed.current = Some(ed.docs.len() - 1);
        let id = ed.multi.project.as_ref().unwrap().session.tracks[0].id;
        assert!(ed.mt_add_doc_clip((ed.docs.len() - 1) as u32, 0, 0.25));
        assert!(ed.multi.media_docs.values().any(|d| *d == doc_id));
        (ed, id, dir)
    }

    fn wait_ready(ed: &mut Editor, id: TrackId) {
        for _ in 0..2000 {
            ed.prerender_poll();
            if ed.prerender_status(id) == Some(Status::Ready) {
                return;
            }
            std::thread::sleep(std::time::Duration::from_millis(5));
        }
        panic!("never rendered");
    }

    fn name_track(ed: &mut Editor, id: TrackId, name: &str) {
        ed.multi.project.as_mut().unwrap().session.track_mut(id).unwrap().name = name.into();
    }

    #[test]
    fn a_render_that_panics_shows_as_failed_not_rendering() {
        let (mut ed, id, dir) = editor_with_tone("panic");
        name_track(&mut ed, id, "panics");
        assert!(ed.mt_set_prerender(id, true));
        let mut status = None;
        for _ in 0..2000 {
            ed.prerender_poll();
            status = ed.prerender_status(id);
            if status != Some(Status::Rendering) {
                break;
            }
            std::thread::sleep(std::time::Duration::from_millis(5));
        }
        assert_eq!(status, Some(Status::Failed));
        assert_eq!(Status::Failed.code(), 4);
        assert_eq!(ed.prerender_progress(id), None);
        assert!(matches!(ed.heard_session(), Cow::Borrowed(_)), "the live track plays");
        // Not tried again over and over...
        ed.multi.prerender.checked = None;
        ed.prerender_poll();
        assert_eq!(ed.prerender_status(id), Some(Status::Failed));
        // ...but switching pre-render off and on tries again.
        assert!(ed.mt_set_prerender(id, false));
        ed.prerender_poll();
        name_track(&mut ed, id, "fine");
        assert!(ed.mt_set_prerender(id, true));
        wait_ready(&mut ed, id);
        let _ = std::fs::remove_dir_all(dir);
    }

    #[test]
    fn a_render_of_what_the_track_no_longer_sounds_like_is_cancelled() {
        let (mut ed, id, dir) = editor_with_tone("superseded");
        name_track(&mut ed, id, "slow");
        assert!(ed.mt_set_prerender(id, true));
        ed.prerender_poll();
        let first = ed.multi.prerender.entries[&id].rendering.as_ref().map(|r| r.1.id()).expect("rendering");
        assert!(jobs::list().iter().any(|j| j.id == first), "listed as a task");
        let slot = amplify();
        ed.multi.project.as_mut().unwrap().edit_track(id, "Add effect", |t| t.chain.push(slot));
        ed.prerender_poll();
        let second = ed.multi.prerender.entries[&id].rendering.as_ref().map(|r| r.1.id()).expect("rendering again");
        assert_ne!(first, second);
        assert!(jobs::list().iter().find(|j| j.id == first).is_none_or(|j| j.cancelled), "the first is cancelled");
        let mut gone = false;
        for _ in 0..400 {
            if jobs::list().iter().all(|j| j.id != first) {
                gone = true;
                break;
            }
            std::thread::sleep(std::time::Duration::from_millis(5));
        }
        assert!(gone, "and stops soon");
        assert_eq!(ed.prerender_status(id), Some(Status::Rendering));
        // Switching off stops the second too.
        assert!(ed.mt_set_prerender(id, false));
        ed.prerender_poll();
        assert!(jobs::list().iter().find(|j| j.id == second).is_none_or(|j| j.cancelled));
        let _ = std::fs::remove_dir_all(dir);
    }

    #[test]
    fn a_render_shows_progress_then_rendered_until_the_track_changes() {
        let (mut ed, id, dir) = editor_with_tone("progress");
        assert_eq!(ed.prerender_status(id), None);
        assert!(ed.mt_set_prerender(id, true));
        assert_eq!(ed.mt_undo_label(), "Pre-render");
        ed.prerender_poll();
        let s = ed.prerender_status(id);
        assert!(matches!(s, Some(Status::Rendering) | Some(Status::Ready)), "{s:?}");
        if s == Some(Status::Rendering) {
            let f = ed.prerender_progress(id).expect("progress while rendering");
            assert!((0.0..=1.0).contains(&f));
        }
        wait_ready(&mut ed, id);
        assert_eq!(ed.prerender_progress(id), None, "no progress once rendered");
        assert!(std::fs::read_dir(&dir).unwrap().flatten().any(|e| e.path().extension().is_some_and(|x| x == "afr")));
        // The fader is no part of it: still rendered.
        ed.mt_set_mute(id, true);
        ed.prerender_poll();
        assert_eq!(ed.prerender_status(id), Some(Status::Ready));
        // A change to what the track sounds like takes "rendered" away.
        let slot = amplify();
        ed.multi.project.as_mut().unwrap().edit_track(id, "Add effect", |t| t.chain.push(slot));
        ed.prerender_poll();
        assert_ne!(ed.prerender_status(id), Some(Status::Ready));
        assert!(matches!(ed.heard_session(), Cow::Borrowed(_)), "the live track plays meanwhile");
        wait_ready(&mut ed, id);
        // Undo goes back to the first render, found in the cache at once.
        assert!(ed.mt_undo());
        ed.prerender_poll();
        assert_eq!(ed.prerender_status(id), Some(Status::Ready));
        // Off: no state at all, and the live track plays.
        assert!(ed.mt_set_prerender(id, false));
        ed.prerender_poll();
        assert_eq!(ed.prerender_status(id), None);
        assert_eq!(ed.prerender_progress(id), None);
        assert!(matches!(ed.heard_session(), Cow::Borrowed(_)));
        let _ = std::fs::remove_dir_all(dir);
    }

    #[test]
    fn playback_plays_the_render_in_place_of_the_clips_and_effects() {
        let (mut ed, id, dir) = editor_with_tone("playback");
        let slot = amplify();
        ed.multi.project.as_mut().unwrap().edit_track(id, "Add effect", |t| {
            t.chain.push(slot);
            t.volume_db = -6.0;
            t.pan = 0.5;
        });
        let live_key = ed.mix_key();
        ed.mt_set_prerender(id, true);
        wait_ready(&mut ed, id);
        let h = ed.heard_session().into_owned();
        let t = h.tracks.iter().find(|t| t.id == id).unwrap();
        assert_eq!(t.clips.len(), 1);
        assert!(t.chain.is_empty(), "the effects rest");
        // What comes after the effects stays.
        assert_eq!((t.volume_db, t.pan), (-6.0, 0.5));
        // The mix gets a stand-in for the stream that plays it from disk.
        let m = t.clips[0].media;
        assert!(h.media.iter().any(|x| x.id == m));
        let stand_in = ed.heard_media(m).unwrap();
        let stream = af2_engine::disk::stream_for(&stand_in).expect("streamed");
        assert!(stream.frames >= 36_000, "the tone from 0.25 s: {}", stream.frames);
        // The program playback gets is a new one, built from the render.
        assert_ne!(ed.mix_key(), live_key);
        // And it sounds like the live track: render both mixes and compare.
        let rate = 48_000;
        let live_s = ed.multi.project.as_ref().unwrap().session.clone();
        let live = af2_engine::render(af2_engine::mix_program(&live_s, &|m| ed.media_buffer(m), rate), rate, 0.0, 0.75);
        let pre = af2_engine::render(af2_engine::mix_program(&h, &|m| ed.heard_media(m), rate), rate, 0.0, 0.75);
        let (mut diff, mut energy) = (0f64, 0f64);
        for (a, b) in live.channels.iter().zip(&pre.channels) {
            for (x, y) in a.iter().zip(b) {
                diff += ((x - y) as f64).powi(2);
                energy += (*x as f64).powi(2);
            }
        }
        assert!(energy > 1.0, "the live mix sounds: {energy}");
        assert!(10.0 * (energy / diff.max(1e-30)).log10() > 40.0, "{energy} {diff}");
        let _ = std::fs::remove_dir_all(dir);
    }
}
