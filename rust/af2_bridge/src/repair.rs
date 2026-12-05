// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.

//! Repair and spoken word through the bridge: Diagnostics on the open
//! file, noise reduction from a captured noise print (after upstream's
//! noise_print.rs), the Multitrack's Auto Duck, Speaker Balance, Strip
//! Silence and podcast tracks, and chapter lists from markers.

use std::sync::Arc;

use af2_appcore::chapters;
use af2_appcore::diagnostics::{self, Kind, PauseFix, Settings};
use af2_appcore::spoken::{self, DuckSettings, StripSettings};
use af2_core::session::MarkerKind;
use af2_core::{AudioBuffer, MediaId};
use af2_dsp::noise::{self, NoisePrint};

use crate::ffi::{ChapterExport, DiagSettings, DuckParams, StripParams};
use crate::Editor;

/// The shortest stretch a noise print is learned from.
const MIN_PRINT_SECS: f64 = 0.25;

/// A captured noise print: one per channel, its rate and length.
#[derive(Default)]
pub struct NoisePrints(Option<(Vec<NoisePrint>, u32, f64)>);

fn kind(k: u8) -> Kind {
    *Kind::ALL.get(k as usize).unwrap_or(&Kind::Silence)
}

fn settings(s: &DiagSettings) -> Settings {
    Settings {
        quiet_db: s.quiet_db,
        quiet_ms: s.quiet_ms,
        sound_db: s.sound_db,
        sound_ms: s.sound_ms,
        keep_ms: s.keep_ms,
        turn_down_db: s.turn_down_db,
        pause_fix: *PauseFix::ALL.get(s.pause_fix as usize).unwrap_or(&PauseFix::Delete),
        sensitivity: s.sensitivity,
        click_ms: s.click_ms,
        clip_db: s.clip_db,
        clip_ms: s.clip_ms,
    }
}

/// Diagnostics' defaults (upstream's).
pub fn diag_defaults() -> DiagSettings {
    let d = Settings::default();
    DiagSettings {
        quiet_db: d.quiet_db,
        quiet_ms: d.quiet_ms,
        sound_db: d.sound_db,
        sound_ms: d.sound_ms,
        keep_ms: d.keep_ms,
        turn_down_db: d.turn_down_db,
        pause_fix: 0,
        sensitivity: d.sensitivity,
        click_ms: d.click_ms,
        clip_db: d.clip_db,
        clip_ms: d.clip_ms,
    }
}

/// Upstream's pause presets: name, then [quiet dB, quiet ms, sound dB,
/// sound ms, keep ms, fix] each.
pub fn diag_pause_presets() -> Vec<String> {
    diagnostics::PAUSE_PRESETS
        .iter()
        .map(|(n, q, qm, s, sm, k, f)| {
            let fi = PauseFix::ALL.iter().position(|x| x == f).unwrap_or(0);
            format!("{n}\t{q}\t{qm}\t{s}\t{sm}\t{k}\t{fi}")
        })
        .collect()
}

pub fn duck_defaults() -> DuckParams {
    let d = DuckSettings::default();
    DuckParams { threshold_db: d.threshold_db, reduce_db: d.reduce_db, fade_down: d.fade_down, fade_up: d.fade_up, bridge: d.bridge }
}

pub fn strip_defaults() -> StripParams {
    let d = StripSettings::default();
    StripParams {
        quiet_db: d.quiet_db,
        min_quiet: d.min_quiet,
        sound_db: d.sound_db,
        min_sound: d.min_sound,
        keep: d.keep,
        remove: d.remove,
    }
}

impl Editor {
    // --- Diagnostics ---

    /// Scans the selection (or the file) for `kind` (0 pauses, 1 clicks,
    /// 2 clipped peaks, 3 sound): [start, length, ...] in seconds.
    pub(crate) fn diag_scan(&self, k: u8, s: &DiagSettings) -> Vec<f64> {
        let Some(d) = self.doc() else { return Vec::new() };
        let r = d.target();
        diagnostics::scan(d.buf(), r.start, r.end, kind(k), &settings(s))
            .into_iter()
            .flat_map(|f| [f.start, f.len])
            .collect()
    }

    /// Fixes `items` ([start, length, ...]) as one undo step; what audio
    /// was taken out ([at, length, ...]) for the list to follow.
    pub(crate) fn diag_fix(&mut self, k: u8, s: &DiagSettings, items: &[f64]) -> Vec<f64> {
        let pairs: Vec<(f64, f64)> = items.as_chunks::<2>().0.iter().map(|c| (c[0], c[1])).collect();
        let Some(i) = self.current else { return Vec::new() };
        let removed = self.docs[i].apply_diagnostic(kind(k), &settings(s), &pairs);
        self.edited(true);
        removed.into_iter().flat_map(|(a, l)| [a, l]).collect()
    }

    /// Quiet and sound levels suggested for the pause scan ([] for none).
    pub(crate) fn diag_suggest(&self) -> Vec<f32> {
        let Some(d) = self.doc() else { return Vec::new() };
        let r = d.target();
        diagnostics::suggest(d.buf(), r.start, r.end).map_or_else(Vec::new, |(q, s)| vec![q, s])
    }

    // --- Noise print ---

    /// Learns a print from the selection: what to tell the user.
    pub(crate) fn noise_capture(&mut self) -> Result<String, String> {
        let d = self.doc().ok_or("Open a file in the Waveform editor first.")?;
        let (a, b) = d
            .selection()
            .filter(|s| s.1 - s.0 >= MIN_PRINT_SECS)
            .ok_or("Select at least a quarter of a second of only background noise first.")?;
        let seg = d.buf().slice(d.frames_of((a, b)));
        let prints: Vec<NoisePrint> = seg.channels.iter().map(|c| noise::learn(c)).collect();
        self.noise_prints.0 = Some((prints, d.rate(), b - a));
        Ok(format!("Noise print captured from {:.2} s", b - a))
    }

    /// "" for no print, else what it was learned from.
    pub(crate) fn noise_print_info(&self) -> String {
        self.noise_prints.0.as_ref().map_or_else(String::new, |(_, rate, secs)| format!("{secs:.2} s at {rate} Hz"))
    }

    /// Reduces the noise in the selection (or the file) with the print,
    /// on the channels switched on, as one undo step.
    pub(crate) fn noise_reduce(&mut self, reduction_db: f32, sensitivity: f32) -> Result<(), String> {
        let (prints, rate, _) = self.noise_prints.0.clone().ok_or("Capture a noise print first.")?;
        let i = self.current.ok_or("Open a file first.")?;
        let d = &mut self.docs[i];
        if d.rate() != rate {
            return Err("The print was captured at another sample rate: capture one from this file.".into());
        }
        // (With a spectral selection, only the sounds it covers: upstream
        // noise_print.rs 2.4.0, area wave.)
        let r = d.fx_target();
        if r.is_empty() {
            return Err("Nothing to reduce.".into());
        }
        let mut seg = d.buf().slice(r);
        for (k, ch) in seg.channels.iter_mut().enumerate() {
            if let Some(p) = prints.get(k).or(prints.first()) {
                noise::reduce(ch, p, reduction_db as f64, sensitivity as f64);
            }
        }
        if !d.land_fx("Noise Reduction (print)", r, seg) {
            return Err("Nothing to reduce.".into());
        }
        self.edited(true);
        Ok(())
    }

    // --- Spoken word (Multitrack) ---

    fn media_fn(&self) -> impl Fn(MediaId) -> Option<Arc<AudioBuffer>> + '_ {
        move |m| self.media_buffer(m)
    }

    /// The tracks Auto Duck starts with: voices, then -1, then music.
    pub(crate) fn mt_guess_voices(&self) -> Vec<i64> {
        let Some(p) = self.multi.project.as_ref() else { return Vec::new() };
        let (v, m) = spoken::guess_voices(&p.session);
        v.into_iter().map(|x| x as i64).chain([-1]).chain(m.into_iter().map(|x| x as i64)).collect()
    }

    pub(crate) fn mt_auto_duck(&mut self, voices: &[u64], ducked: &[u64], d: &DuckParams) -> u32 {
        let set = DuckSettings { threshold_db: d.threshold_db, reduce_db: d.reduce_db, fade_down: d.fade_down, fade_up: d.fade_up, bridge: d.bridge };
        let Some(mut p) = self.multi.project.take() else { return 0 };
        let n = p.auto_duck(voices, ducked, &set, &self.media_fn());
        self.multi.project = Some(p);
        self.mt_edited(n > 0);
        n as u32
    }

    /// Speaker Balance (`target` NaN: the quietest voice).
    pub(crate) fn mt_speaker_balance(&mut self, tracks: &[u64], target: f64) -> u32 {
        let Some(mut p) = self.multi.project.take() else { return 0 };
        let n = p.speaker_balance(tracks, target.is_finite().then_some(target), &self.media_fn());
        self.multi.project = Some(p);
        self.mt_edited(n > 0);
        n as u32
    }

    pub(crate) fn mt_strip_silence(&mut self, tracks: &[u64], s: &StripParams) -> u32 {
        let set = StripSettings { quiet_db: s.quiet_db, min_quiet: s.min_quiet, sound_db: s.sound_db, min_sound: s.min_sound, keep: s.keep, remove: s.remove };
        let Some(mut p) = self.multi.project.take() else { return 0 };
        let n = p.strip_silence_on(tracks, &set, &self.media_fn());
        self.multi.project = Some(p);
        self.mt_edited(n > 0);
        n as u32
    }

    pub(crate) fn mt_add_podcast_tracks(&mut self) {
        if let Some(p) = self.multi.project.as_mut() {
            p.add_podcast_tracks();
        }
        self.mt_edited(true);
    }

    // --- Chapters ---

    /// The chapter (`ads` false) or ad-slot list of the markers in front
    /// (the session's in the Multitrack, else the file's), in `format`
    /// (0 timestamps, 1 CSV, 2 podcast JSON), with what players may reject.
    pub(crate) fn chapters_export(&self, ads: bool, format: u8) -> ChapterExport {
        let (markers, duration) = if self.multitrack {
            match self.multi.project.as_ref() {
                Some(p) => (p.session.markers.clone(), p.duration()),
                None => (Vec::new(), 0.0),
            }
        } else {
            match self.doc() {
                Some(d) => (d.markers().to_vec(), d.duration()),
                None => (Vec::new(), 0.0),
            }
        };
        let k = if ads { MarkerKind::AdSlot } else { MarkerKind::Chapter };
        let list = chapters::of_kind(&markers, &k);
        let f = *chapters::Format::ALL.get(format as usize).unwrap_or(&chapters::Format::Timestamps);
        ChapterExport {
            text: chapters::render(&list, f),
            count: list.len() as u32,
            warnings: if ads { Vec::new() } else { chapters::warnings(&list, duration) },
        }
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn diagnostics_noise_print_and_chapters_through_the_bridge() {
        let mut e = crate::new_editor_for_tests();
        let rate = 8000;
        let mut b = AudioBuffer::new(rate, 1, rate as usize * 3);
        for (i, v) in b.channels[0].iter_mut().enumerate() {
            let t = i as f32 / rate as f32;
            *v = if (1.0..2.0).contains(&t) { 0.001 * ((i * 7919) % 13) as f32 / 13.0 } else { (t * 440.0 * std::f32::consts::TAU).sin() * 0.5 };
        }
        e.docs.push(af2_appcore::Doc::new(None, b));
        e.current = Some(0);
        let set = diag_defaults();
        let found = e.diag_scan(0, &set);
        assert_eq!(found.len(), 2, "{found:?}");
        let removed = e.diag_fix(0, &set, &found);
        assert_eq!(removed.len(), 2);
        assert!(e.duration() < 2.5);
        assert!(e.undo_label().starts_with("Delete pause"));
        e.undo();
        assert!(diag_pause_presets().len() == 4);
        // Noise print: a selection of only background.
        assert!(e.noise_capture().is_err(), "nothing selected");
        e.set_selection(1.1, 1.9);
        assert!(e.noise_capture().unwrap().contains("0.80"));
        assert!(!e.noise_print_info().is_empty());
        e.set_selection(0.0, 3.0);
        e.noise_reduce(18.0, 1.5).unwrap();
        assert_eq!(e.undo_label(), "Noise Reduction (print)");
        // Chapters from the file's markers.
        let none = e.chapters_export(false, 0);
        assert_eq!(none.count, 0);
        assert!(!none.warnings.is_empty());
    }

    #[test]
    fn spoken_word_tools_in_a_session() {
        let mut e = crate::new_editor_for_tests();
        e.set_multitrack(true);
        e.mt_add_podcast_tracks();
        let names: Vec<String> = e.mt_tracks().iter().map(|t| t.name.clone()).collect();
        assert!(names.contains(&"Music Bed".to_string()));
        assert_eq!(e.mt_undo_label(), "Add Podcast Tracks");
        // No clips: nothing to duck or balance.
        let ids: Vec<u64> = e.mt_tracks().iter().map(|t| t.id).collect();
        assert_eq!(e.mt_auto_duck(&ids[..1], &ids[1..], &duck_defaults()), 0);
        assert_eq!(e.mt_speaker_balance(&ids, f64::NAN), 0);
        assert_eq!(e.mt_strip_silence(&ids, &strip_defaults()), 0);
        assert!(e.mt_guess_voices().is_empty() || e.mt_guess_voices().contains(&-1));
    }
}
