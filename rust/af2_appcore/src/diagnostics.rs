// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.
// From AudiForm 2's app/src/diagnostics.rs (the scan and the fixes),
// © The Audiform2 contributors, GPL-3.0-or-later.

//! Diagnostics: scan the file (or its selection) for long pauses, clicks,
//! clipped peaks or the parts with sound, then fix what was found: delete
//! or turn down the pauses (keeping a short gap so speech does not run
//! together), redraw clicks and clipped peaks, or drop range markers.
//! Every fix is one undoable edit. The finders are the ones the Click
//! Repair and Clip Repair effects use (`af2_dsp::repair`).

use af2_core::{AudioBuffer, Marker};
use af2_dsp::repair::{self, SilenceRule, Span};

use crate::Doc;

const WINDOW_MS: f32 = 10.0;

#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub enum Kind {
    Silence,
    Clicks,
    Clipping,
    Audio,
}

impl Kind {
    pub const ALL: [Kind; 4] = [Kind::Silence, Kind::Clicks, Kind::Clipping, Kind::Audio];

    pub fn name(self) -> &'static str {
        match self {
            Kind::Silence => "Pauses and Dead Air",
            Kind::Clicks => "Clicks and Mouth Noise",
            Kind::Clipping => "Clipped Peaks",
            Kind::Audio => "Mark Sound",
        }
    }

    pub fn noun(self) -> &'static str {
        match self {
            Kind::Silence => "Pause",
            Kind::Clicks => "Click",
            Kind::Clipping => "Clip",
            Kind::Audio => "Sound",
        }
    }
}

/// What fixing a pause does.
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub enum PauseFix {
    /// Cut it out, leaving `keep_ms` of it.
    Delete,
    /// Lower it by `turn_down_db`, nothing moves.
    TurnDown,
    /// Drop a range marker over it.
    Mark,
}

impl PauseFix {
    pub const ALL: [PauseFix; 3] = [PauseFix::Delete, PauseFix::TurnDown, PauseFix::Mark];
    pub fn name(self) -> &'static str {
        match self {
            PauseFix::Delete => "Delete (keep a short gap)",
            PauseFix::TurnDown => "Turn down",
            PauseFix::Mark => "Mark",
        }
    }
}

#[derive(Debug, Clone, Copy, PartialEq)]
pub struct Settings {
    pub quiet_db: f32,
    pub quiet_ms: f32,
    pub sound_db: f32,
    pub sound_ms: f32,
    pub keep_ms: f32,
    pub turn_down_db: f32,
    pub pause_fix: PauseFix,
    pub sensitivity: f32,
    pub click_ms: f32,
    pub clip_db: f32,
    pub clip_ms: f32,
}

impl Default for Settings {
    fn default() -> Self {
        Self {
            quiet_db: -50.0,
            quiet_ms: 700.0,
            sound_db: -40.0,
            sound_ms: 250.0,
            keep_ms: 250.0,
            turn_down_db: -15.0,
            pause_fix: PauseFix::Delete,
            sensitivity: 50.0,
            click_ms: 1.0,
            clip_db: -0.3,
            clip_ms: 3.0,
        }
    }
}

/// Starting points for the pause scan: (name, quiet dB, quiet ms, sound
/// dB, sound ms, keep ms, fix).
pub const PAUSE_PRESETS: [(&str, f32, f32, f32, f32, f32, PauseFix); 4] = [
    (
        "Trim long pauses",
        -50.0,
        1200.0,
        -40.0,
        250.0,
        400.0,
        PauseFix::Delete,
    ),
    (
        "Tighten a conversation",
        -48.0,
        600.0,
        -40.0,
        300.0,
        180.0,
        PauseFix::Delete,
    ),
    (
        "Strip dead air",
        -60.0,
        2000.0,
        -50.0,
        200.0,
        500.0,
        PauseFix::Delete,
    ),
    (
        "Turn down pauses and breaths",
        -38.0,
        250.0,
        -30.0,
        150.0,
        0.0,
        PauseFix::TurnDown,
    ),
];

/// One thing found, in seconds from the start of the file.
#[derive(Debug, Clone, Copy, PartialEq)]
pub struct Finding {
    pub start: f64,
    pub len: f64,
    pub fixed: bool,
    pub picked: bool,
}

impl Finding {
    pub fn end(&self) -> f64 {
        self.start + self.len
    }
}

// ------------------------------------------------------------- logic

fn rule(set: &Settings, rate: u32) -> SilenceRule {
    let win = |ms: f32| (ms / WINDOW_MS).round().max(1.0) as usize;
    let _ = rate;
    SilenceRule {
        quiet_db: set.quiet_db,
        min_quiet: win(set.quiet_ms),
        sound_db: set.sound_db,
        min_sound: win(set.sound_ms),
    }
}

fn window(rate: u32) -> usize {
    ((WINDOW_MS / 1000.0) * rate as f32).round().max(1.0) as usize
}

/// Merges spans found on several channels into one list.
fn merge(mut spans: Vec<Span>) -> Vec<Span> {
    spans.sort_by_key(|s| s.start);
    let mut out: Vec<Span> = Vec::new();
    for s in spans {
        match out.last_mut() {
            Some(l) if s.start <= l.end() => {
                let end = l.end().max(s.end());
                l.len = end - l.start;
            }
            _ => out.push(s),
        }
    }
    out
}

/// Scans frames `from..to` of `buf`.
pub fn scan(buf: &AudioBuffer, from: usize, to: usize, kind: Kind, set: &Settings) -> Vec<Finding> {
    let to = to.min(buf.frames());
    if from >= to {
        return Vec::new();
    }
    let rate = buf.rate;
    let chans: Vec<&[f32]> = buf.channels.iter().map(|c| &c[from..to]).collect();
    let (spans, unit) = match kind {
        Kind::Silence | Kind::Audio => {
            let w = window(rate);
            let levels = repair::window_levels(&chans, w);
            let r = rule(set, rate);
            let s = if kind == Kind::Silence {
                repair::find_silences(&levels, r)
            } else {
                repair::find_sound(&levels, r)
            };
            (s, w)
        }
        Kind::Clicks => (
            merge(
                chans
                    .iter()
                    .flat_map(|c| repair::find_clicks(c, rate, set.sensitivity, set.click_ms))
                    .collect(),
            ),
            1,
        ),
        Kind::Clipping => (
            merge(
                chans
                    .iter()
                    .flat_map(|c| repair::find_clipped(c, rate, set.clip_db, set.clip_ms))
                    .collect(),
            ),
            1,
        ),
    };
    let len = to - from;
    spans
        .into_iter()
        .map(|s| {
            let a = (s.start * unit).min(len);
            let b = (s.end() * unit).min(len);
            Finding {
                start: (from + a) as f64 / rate as f64,
                len: (b - a) as f64 / rate as f64,
                fixed: false,
                picked: false,
            }
        })
        .filter(|f| f.len > 0.0)
        .collect()
}

/// Suggested quiet and sound levels for the pause scan, from the audio.
pub fn suggest(buf: &AudioBuffer, from: usize, to: usize) -> Option<(f32, f32)> {
    let to = to.min(buf.frames());
    if from >= to {
        return None;
    }
    let chans: Vec<&[f32]> = buf.channels.iter().map(|c| &c[from..to]).collect();
    repair::suggest_levels(&repair::window_levels(&chans, window(buf.rate)))
}

/// What a fix did.
#[derive(Debug, Default)]
pub struct Outcome {
    /// The new audio (None when only markers changed).
    pub buf: Option<AudioBuffer>,
    pub markers: Vec<Marker>,
    /// Audio taken out: (where, in the old timing, and how long).
    pub removed: Vec<(f64, f64)>,
}

/// Fixes `items` (start, length in seconds) found by a scan of `kind`.
pub fn fix(
    buf: &AudioBuffer,
    kind: Kind,
    set: &Settings,
    items: &[(f64, f64)],
    first_no: usize,
) -> Outcome {
    let rate = buf.rate as f64;
    let fr = |t: f64| ((t * rate).round().max(0.0) as usize).min(buf.frames());
    let mut items: Vec<(f64, f64)> = items.to_vec();
    items.sort_by(|a, b| a.0.total_cmp(&b.0));
    let mark = |items: &[(f64, f64)]| -> Vec<Marker> {
        items
            .iter()
            .enumerate()
            .map(|(i, (a, l))| Marker {
                name: format!("{} {:02}", kind.noun(), first_no + i),
                time: *a,
                length: *l,
                ext_id: None,
                kind: af2_core::session::MarkerKind::Range,
            })
            .collect()
    };
    match kind {
        Kind::Audio => Outcome {
            markers: mark(&items),
            ..Default::default()
        },
        Kind::Silence if set.pause_fix == PauseFix::Mark => Outcome {
            markers: mark(&items),
            ..Default::default()
        },
        Kind::Clicks | Kind::Clipping => {
            let mut b = buf.clone();
            for (a, l) in &items {
                let (s, e) = (fr(*a), fr(a + l));
                if e > s {
                    for ch in &mut b.channels {
                        repair::fill(
                            ch,
                            Span {
                                start: s,
                                len: e - s,
                            },
                        );
                    }
                }
            }
            Outcome {
                buf: Some(b),
                ..Default::default()
            }
        }
        Kind::Silence if set.pause_fix == PauseFix::TurnDown => {
            let mut b = buf.clone();
            let g = 10f32.powf(set.turn_down_db / 20.0);
            let ramp = (0.01 * rate) as usize;
            for (a, l) in &items {
                let (s, e) = (fr(*a), fr(a + l));
                let n = e.saturating_sub(s);
                let r = ramp.min(n / 2).max(1);
                for ch in &mut b.channels {
                    for (k, v) in ch[s..e].iter_mut().enumerate() {
                        let edge = k.min(n - 1 - k);
                        let t = (edge as f32 / r as f32).min(1.0);
                        *v *= 1.0 + (g - 1.0) * t;
                    }
                }
            }
            Outcome {
                buf: Some(b),
                ..Default::default()
            }
        }
        Kind::Silence => {
            // Delete, last first so earlier positions hold; a short
            // crossfade where the two sides meet.
            let mut b = buf.clone();
            let mut removed = Vec::new();
            let keep = set.keep_ms as f64 / 1000.0;
            let xf = (0.005 * rate) as usize;
            for (a, l) in items.iter().rev() {
                let k = keep.min(*l);
                let cut_a = a + k / 2.0;
                let cut_b = a + l - k / 2.0;
                let (s, e) = (fr(cut_a), fr(cut_b));
                if e <= s {
                    continue;
                }
                let x = xf.min(s).min(b.frames() - e);
                for ch in &mut b.channels {
                    for i in 0..x {
                        let t = (i as f32 + 0.5) / x as f32;
                        let out_side = ch[s - x + i];
                        let in_side = ch[e - x + i];
                        ch[s - x + i] = out_side * (1.0 - t) + in_side * t;
                    }
                }
                b.cut(af2_core::Range::new(s, e));
                removed.push((cut_a, (e - s) as f64 / rate));
            }
            removed.reverse();
            Outcome {
                buf: Some(b),
                removed,
                ..Default::default()
            }
        }
    }
}

/// Moves times after the audio `removed` earlier.
pub fn shift(t: f64, removed: &[(f64, f64)]) -> f64 {
    let mut out = t;
    for (at, len) in removed {
        if t >= at + len {
            out -= len;
        } else if t > *at {
            out -= t - at;
        }
    }
    out
}

// ---------------------------------------------------------------- UI


impl Doc {
    /// Fixes `items` (start, length in seconds) found by a scan of `kind`
    /// as one undo step: the audio, the markers it adds, and the markers
    /// after audio taken out moving earlier. What was taken out.
    pub fn apply_diagnostic(&mut self, kind: Kind, set: &Settings, items: &[(f64, f64)]) -> Vec<(f64, f64)> {
        if items.is_empty() {
            return Vec::new();
        }
        let first_no = self.markers.len() + 1;
        let out = fix(self.buf(), kind, set, items, first_no);
        let n = items.len();
        let verb = match kind {
            Kind::Audio => "Mark",
            Kind::Silence => match set.pause_fix {
                PauseFix::Delete => "Delete",
                PauseFix::TurnDown => "Turn down",
                PauseFix::Mark => "Mark",
            },
            Kind::Clicks | Kind::Clipping => "Repair",
        };
        let label = format!("{verb} {} ({n})", kind.noun().to_lowercase());
        match out.buf {
            Some(b) => {
                self.set_buffer(&label, b);
                // In the same step: the snapshot holds the markers as they were.
                if !out.removed.is_empty() {
                    for m in &mut self.markers {
                        m.time = shift(m.time, &out.removed);
                    }
                    self.sel = None;
                }
                if !out.markers.is_empty() {
                    self.markers.extend(out.markers);
                    self.markers.sort_by(|a, b| a.time.total_cmp(&b.time));
                }
            }
            None => {
                self.edit_markers(&label, |ms| {
                    ms.extend(out.markers);
                    ms.sort_by(|a, b| a.time.total_cmp(&b.time));
                });
            }
        }
        out.removed
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    /// 0.5 s of tone, 1.5 s of silence, 0.5 s of tone at 8 kHz.
    fn speech() -> AudioBuffer {
        let rate = 8000;
        let mut b = AudioBuffer::new(rate, 1, rate as usize * 5 / 2);
        for (i, v) in b.channels[0].iter_mut().enumerate() {
            let t = i as f32 / rate as f32;
            if !(0.5..2.0).contains(&t) {
                *v = (t * 440.0 * std::f32::consts::TAU).sin() * 0.5;
            }
        }
        b
    }

    #[test]
    fn pauses_are_found_and_deleted_keeping_a_gap_as_one_step() {
        let mut d = Doc::new(None, speech());
        let set = Settings::default();
        let found = scan(d.buf(), 0, d.frames(), Kind::Silence, &set);
        assert_eq!(found.len(), 1);
        assert!((found[0].start - 0.5).abs() < 0.05 && (found[0].len - 1.5).abs() < 0.05, "{found:?}");
        d.edit_markers("Add marker", |m| {
            m.push(Marker { name: "End".into(), time: 2.2, length: 0.0, ext_id: None, kind: af2_core::session::MarkerKind::Cue })
        });
        let items: Vec<(f64, f64)> = found.iter().map(|f| (f.start, f.len)).collect();
        let removed = d.apply_diagnostic(Kind::Silence, &set, &items);
        assert_eq!(removed.len(), 1);
        assert!((d.duration() - (2.5 - 1.5 + 0.25)).abs() < 0.02, "{}", d.duration());
        assert!((d.markers[0].time - (2.2 - removed[0].1)).abs() < 1e-9, "the marker moves with the audio");
        assert_eq!(d.undo_label(), Some("Delete pause (1)"));
        d.undo();
        assert!((d.duration() - 2.5).abs() < 1e-6);
        assert!((d.markers[0].time - 2.2).abs() < 1e-9);
    }

    #[test]
    fn sound_is_marked_and_clicks_repaired() {
        let mut d = Doc::new(None, speech());
        let set = Settings::default();
        let found = scan(d.buf(), 0, d.frames(), Kind::Audio, &set);
        assert_eq!(found.len(), 2);
        let items: Vec<(f64, f64)> = found.iter().map(|f| (f.start, f.len)).collect();
        d.apply_diagnostic(Kind::Audio, &set, &items);
        assert_eq!(d.markers.len(), 2);
        assert_eq!(d.markers[0].name, "Sound 01");
        // A click in the silence.
        let mut b = speech();
        b.channels[0][12_000] = 0.9;
        let mut d = Doc::new(None, b);
        let clicks = scan(d.buf(), 0, d.frames(), Kind::Clicks, &set);
        assert!(!clicks.is_empty());
        let items: Vec<(f64, f64)> = clicks.iter().map(|f| (f.start, f.len)).collect();
        d.apply_diagnostic(Kind::Clicks, &set, &items);
        assert!(d.buf().channels[0][12_000].abs() < 0.5);
        let _ = suggest(d.buf(), 0, d.frames()); // None for digital silence and a pure tone
        assert_eq!(shift(3.0, &[(1.0, 0.5)]), 2.5);
    }
}
