// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.
// Adapted from AudiForm 2's app/src/spectral_select.rs (run, poll,
// audition), © The Audiform2 contributors, GPL-3.0-or-later.

//! The spectral selection through the bridge: drawing and stretching
//! shapes, edits in a background thread (one at a time, landing as one
//! undo step), and the audition: playing with a spectral selection plays
//! only its sounds, rendered in the background.

use std::sync::Arc;

use af2_appcore::spec_sel::{self, Drawing, Edges, Move, Resize, SPoint, Tool};
// (FreqScale: the frequency zoom gives it, crate::spec_zoom::scale; chrome)
use af2_core::AudioBuffer;
use af2_dsp::spectral_edit::Action;

use crate::ffi::{JobEvent, SpecBounds, SpecPicture};
use crate::jobs::{self, Class, Handle};
use crate::{Editor, ProgramKey};

/// A spectral edit running in the background.
struct SpecJob {
    doc: u64,
    /// The document's version when the edit started.
    version: u64,
    label: String,
    clear_after: bool,
    job: Handle<Option<AudioBuffer>>,
}

/// The audition render: the selected sounds alone, for one program key.
struct Audition {
    key: ProgramKey,
    rx: Option<Handle<AudioBuffer>>,
    buf: Option<Arc<AudioBuffer>>,
}

pub struct SpecState {
    fft: usize,
    drawing: Option<Drawing>,
    resize: Option<Resize>,
    /// The selection being moved by a drag from inside it.
    moving: Option<Move>,
    job: Option<SpecJob>,
    audition: Option<Audition>,
    /// A play waiting for the audition: (from, to, looping).
    pub pending_play: Option<(f64, Option<f64>, bool)>,
}

impl Default for SpecState {
    fn default() -> Self {
        SpecState {
            fft: 2048,
            drawing: None,
            resize: None,
            moving: None,
            job: None,
            audition: None,
            pending_play: None,
        }
    }
}

impl SpecState {
    pub fn fft(&self) -> usize {
        self.fft
    }

    /// The rendered audition for `key`, if it is ready.
    pub fn audition_for(&self, key: ProgramKey) -> Option<Arc<AudioBuffer>> {
        self.audition
            .as_ref()
            .filter(|a| a.key == key)
            .and_then(|a| a.buf.clone())
    }

    /// A document closed: drop what belongs to it.
    pub fn forget(&mut self, doc: u64) {
        if self.job.as_ref().is_some_and(|j| j.doc == doc) {
            self.job = None;
        }
        self.drawing = None;
        self.resize = None;
        self.moving = None;
    }
}

pub fn hz_to_u(hz: f64) -> f64 {
    spec_sel::hz_to_u(hz)
}

pub fn u_to_hz(u: f64) -> f64 {
    spec_sel::u_to_hz(u)
}

/// Upstream's actions: Reduce 12 dB, Reduce 24 dB, Remove, Repair.
fn action(code: u8) -> Option<Action> {
    Some(match code {
        0 => Action::Gain(0.251_188_643_150_958),
        1 => Action::Gain(0.063_095_734_448_019_3),
        2 => Action::Gain(0.0),
        3 => Action::Repair,
        _ => return None,
    })
}

impl Editor {
    fn nyquist(&self) -> f64 {
        self.doc().map_or(24_000.0, |d| d.rate() as f64 / 2.0)
    }

    pub(crate) fn set_spectral_fft(&mut self, fft: u32) {
        self.spec.fft = (fft as usize).clamp(512, 8192);
        // Effects kept to a spectral selection use it too.
        let f = self.spec.fft;
        self.docs.iter_mut().for_each(|d| d.edit_fft = f);
    }

    /// The spectral display shown or hidden: a spectral selection keeps
    /// effects to its sounds only while it shows (upstream's Doc::spectral).
    pub(crate) fn set_spectral_shown(&mut self, on: bool) {
        self.docs.iter_mut().for_each(|d| d.spectral = on);
    }

    /// Whether `t`, `u` lies in the spectral selection (not erased).
    pub(crate) fn spec_covers(&self, t: f64, u: f64) -> bool {
        self.doc().is_some_and(|d| d.spec_sel.covers(SPoint { t, u }))
    }

    /// Starts moving the selection by a drag from `t`, `u` inside it;
    /// false (nothing starts) when the point is outside it.
    pub(crate) fn spec_move_begin(&mut self, t: f64, u: f64) -> bool {
        self.spec.moving = self.doc().and_then(|d| Move::begin(&d.spec_sel, SPoint { t, u }));
        self.spec.moving.is_some()
    }

    /// The grabbed point to `t`, `u`: the selection moves with it, its
    /// size in Hz kept, inside the file and below the top of the spectrum.
    pub(crate) fn spec_move(&mut self, t: f64, u: f64) {
        let ny = self.nyquist();
        let Some(mv) = &self.spec.moving else { return };
        let Some(dur) = self.doc().map(|d| d.duration()) else { return };
        let regions = mv.moved(SPoint { t, u }, dur, ny);
        if let Some(d) = self.doc_mut() {
            d.spec_sel.regions = regions;
            d.spec_sel.bump();
        }
    }

    pub(crate) fn spec_move_end(&mut self) {
        self.spec.moving = None;
    }

    /// The selection's low and high edges in Hz; empty without one.
    pub(crate) fn spec_freq_edges(&self) -> Vec<f64> {
        self.doc()
            .and_then(|d| d.spec_sel.freq_edges())
            .map_or_else(Vec::new, |(lo, hi)| vec![lo, hi])
    }

    /// The selection's low and high edges typed in: its shapes stretched
    /// along frequency to fit between them.
    pub(crate) fn spec_set_freq_edges(&mut self, lo: f64, hi: f64) {
        if let Some(d) = self.doc_mut() {
            d.spec_sel.set_freq_edges(lo, hi);
        }
    }

    pub(crate) fn spec_is_empty(&self) -> bool {
        self.doc().is_none_or(|d| d.spec_sel.is_empty())
    }

    pub(crate) fn spec_version(&self) -> u64 {
        self.doc().map_or(0, |d| d.spec_sel.version)
    }

    pub(crate) fn spec_bounds(&self) -> SpecBounds {
        match self.doc().and_then(|d| d.spec_sel.bounds()) {
            Some((t0, t1, u0, u1)) => SpecBounds {
                valid: true,
                t0,
                t1,
                u0,
                u1,
            },
            None => SpecBounds {
                valid: false,
                t0: 0.0,
                t1: 0.0,
                u0: 0.0,
                u1: 0.0,
            },
        }
    }

    #[allow(clippy::too_many_arguments)]
    pub(crate) fn spec_begin(&mut self, tool: u8, t: f64, u: f64, rt: f64, ru: f64, add: bool, harmonics: u64) {
        let tool = match tool {
            0 => Tool::Box,
            1 => Tool::Lasso,
            3 => Tool::Erase,
            _ => Tool::Brush,
        };
        let Some(d) = self.doc_mut() else { return };
        let t = t.clamp(0.0, d.duration());
        let drawing = d.spec_sel.begin(tool, SPoint { t, u }, rt, ru, add, harmonics);
        d.clear_selection();
        self.spec.drawing = Some(drawing);
    }

    pub(crate) fn spec_extend(&mut self, t: f64, u: f64) {
        let ny = self.nyquist();
        let Some(g) = self.spec.drawing else { return };
        if let Some(d) = self.doc_mut() {
            let t = t.clamp(0.0, d.duration());
            d.spec_sel.extend(&g, SPoint { t, u }, ny);
        }
    }

    pub(crate) fn spec_end(&mut self) -> bool {
        let Some(g) = self.spec.drawing.take() else {
            return !self.spec_is_empty();
        };
        self.doc_mut().is_some_and(|d| d.spec_sel.end(&g))
    }

    pub(crate) fn spec_clear(&mut self) {
        self.spec.drawing = None;
        self.spec.resize = None;
        self.spec.moving = None;
        if let Some(d) = self.doc_mut() {
            d.spec_sel.clear();
        }
    }

    pub(crate) fn spec_set_harmonics(&mut self, set: u64) {
        let ny = self.nyquist();
        if let Some(d) = self.doc_mut() {
            d.spec_sel.set_harmonics(set, ny);
        }
    }

    pub(crate) fn spec_stretch_begin(&mut self, l: bool, r: bool, t: bool, b: bool, log_step: u8) -> bool {
        let ny = self.nyquist();
        let edges = Edges { l, r, t, b };
        self.spec.resize = self
            .doc()
            .and_then(|d| Resize::begin(&d.spec_sel, edges, crate::spec_zoom::scale(log_step), ny)); // --- chrome: zoomed
        self.spec.resize.is_some()
    }

    pub(crate) fn spec_stretch(&mut self, tt: f64, ft: f64, min_t: f64) {
        let Some(rz) = &self.spec.resize else { return };
        let regions = rz.apply(tt, ft, min_t);
        if let Some(d) = self.doc_mut() {
            d.spec_sel.regions = regions;
            d.spec_sel.bump();
        }
    }

    pub(crate) fn spec_stretch_end(&mut self) {
        self.spec.resize = None;
    }

    pub(crate) fn spec_picture(&self, start: f64, len: f64, cols: u32, rows: u32, log_step: u8) -> SpecPicture {
        let (cols, rows) = (cols.clamp(1, 4096) as usize, rows.clamp(1, 4096) as usize);
        let Some(d) = self.doc().filter(|d| !d.spec_sel.is_empty()) else {
            return SpecPicture {
                mask: Vec::new(),
                lines: Vec::new(),
            };
        };
        let (mask, lines) = spec_sel::picture(
            &d.spec_sel.regions,
            start,
            len,
            cols,
            rows,
            crate::spec_zoom::scale(log_step), // --- chrome: zoomed
            d.rate() as f64 / 2.0,
        );
        SpecPicture {
            mask: mask.iter().map(|&v| u8::from(v > 0.0)).collect(),
            lines: lines.iter().flat_map(|[a, b]| [a.0, a.1, b.0, b.1]).collect(),
        }
    }

    pub(crate) fn spec_run(&mut self, code: u8, label: &str, clear_after: bool) -> String {
        if self.spec.job.is_some() {
            return "A spectral edit is already running.".into();
        }
        let Some(act) = action(code) else {
            return "Unknown spectral edit.".into();
        };
        let fft = self.spec.fft;
        let Some(d) = self.doc() else {
            return "Open a file first.".into();
        };
        if d.spec_sel.is_empty() {
            return "Make a spectral selection first (Box, Lasso or Brush Select).".into();
        }
        let regions = d.spec_sel.regions.clone();
        let buf = d.buf().clone();
        // Only the channels switched on (soloed) are edited.
        let on = d.chans.on();
        let job = jobs::spawn(format!("Spectral edit: {label}"), Class::Heavy, move |ctx| {
            ctx.set_fraction(0.0);
            let r = spec_sel::process_on(&buf, &regions, fft, act, &on, &mut |f| ctx.set_fraction(f));
            // The edit can't stop part way; cancelled, it isn't applied.
            ctx.check()?;
            Ok(r)
        });
        self.spec.job = Some(SpecJob {
            doc: d.id,
            version: d.version(),
            label: label.to_owned(),
            clear_after,
            job,
        });
        String::new()
    }

    pub(crate) fn spec_progress(&self) -> f32 {
        self.spec
            .job
            .as_ref()
            .map_or(-1.0, |j| j.job.fraction().max(0.0))
    }

    /// Starts rendering the audition for `key` unless one is running (a
    /// newer selection waits for it; the poll starts it after).
    pub(crate) fn start_audition(&mut self, key: ProgramKey) {
        if self.spec.audition.as_ref().is_some_and(|a| a.rx.is_some() || a.key == key) {
            return;
        }
        let Some(d) = self.doc() else { return };
        let (buf, regions, on, fft) = (d.buf().clone(), d.spec_sel.regions.clone(), d.chans.on(), self.spec.fft);
        let rx = jobs::spawn("Spectral audition", Class::Light, move |_| Ok(spec_sel::isolate(&buf, &regions, fft, &on)));
        self.spec.audition = Some(Audition {
            key,
            rx: Some(rx),
            buf: None,
        });
    }

    pub(crate) fn poll_jobs(&mut self) -> JobEvent {
        let mut ev = JobEvent {
            applied: false,
            started: false,
            message: String::new(),
            session_changed: false,
            exported: false,
            separated: false,
        };
        self.poll_edit(&mut ev);
        self.poll_audition(&mut ev);
        // While the file plays (not a preview), what is heard follows the
        // spectral selection as it is drawn or cleared (upstream syncs the
        // program every frame).
        if !self.multitrack && self.program.is_some() && self.is_playing() {
            self.refresh_program();
        }
        self.auto_tick();
        self.autosave_tick();
        let midi_note = self.midi_tick();
        if !midi_note.is_empty() {
            ev.message = midi_note;
        }
        ev.session_changed = std::mem::take(&mut self.multi.writing.landed);
        let (saved, problem) = self.poll_takes();
        ev.exported |= saved;
        if !problem.is_empty() {
            ev.message = problem;
        }
        self.sep_poll(&mut ev);
        if let Some((changed, text)) = self.poll_export() {
            ev.exported |= changed;
            if !text.is_empty() {
                ev.message = if ev.message.is_empty() { text } else { format!("{}\n{text}", ev.message) };
            }
        }
        ev
    }

    fn poll_edit(&mut self, ev: &mut JobEvent) {
        let Some(job) = &mut self.spec.job else { return };
        let Some(result) = job.job.try_take() else { return };
        let job = self.spec.job.take().unwrap();
        let result = match result {
            Ok(r) => r,
            Err(e) if e == jobs::CANCELLED => {
                ev.message = "Spectral edit cancelled.".into();
                return;
            }
            Err(e) => {
                ev.message = format!("The spectral edit stopped unexpectedly: {e}");
                return;
            }
        };
        let Some(buf) = result else {
            ev.message = "Nothing in the spectral selection to change.".into();
            return;
        };
        let Some(i) = self.docs.iter().position(|d| d.id == job.doc) else {
            return;
        };
        let d = &mut self.docs[i];
        if d.version() != job.version {
            ev.message = "The file changed during the spectral edit, so it was not applied.".into();
            return;
        }
        d.set_buffer_on(&job.label, buf);
        if job.clear_after {
            d.spec_sel.clear();
        }
        ev.applied = self.current == Some(i);
        if ev.applied {
            self.edited(true);
        }
    }

    fn poll_audition(&mut self, ev: &mut JobEvent) {
        if let Some(a) = &mut self.spec.audition {
            if let Some(rx) = &mut a.rx {
                match rx.try_take() {
                    Some(Ok(b)) => {
                        a.buf = Some(Arc::new(b));
                        a.rx = None;
                    }
                    None => return,
                    Some(Err(e)) => {
                        eprintln!("spectral audition: {e}");
                        a.rx = None;
                    }
                }
            }
        }
        let Some((from, to, looping)) = self.spec.pending_play else {
            return;
        };
        // Ready (or a newer selection to render, which starts here).
        if self.refresh_program() {
            self.play_range(from, to.unwrap_or(0.0), looping);
            ev.started = true;
        }
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    fn editor_with_tone() -> Editor {
        let mut e = crate::new_editor_for_tests();
        let rate = 8_000u32;
        let ch: Vec<f32> = (0..rate as usize * 2)
            .map(|i| (0.5 * (std::f64::consts::TAU * 1000.0 * i as f64 / rate as f64).sin()) as f32)
            .collect();
        e.docs.push(af2_appcore::Doc::new(None, AudioBuffer { rate, channels: vec![ch] }));
        e.current = Some(0);
        e
    }

    fn wait(e: &mut Editor) -> JobEvent {
        for _ in 0..500 {
            let ev = e.poll_jobs();
            if ev.applied || !ev.message.is_empty() {
                return ev;
            }
            std::thread::sleep(std::time::Duration::from_millis(5));
        }
        panic!("the job never finished");
    }

    #[test]
    fn a_box_removes_its_sound_as_one_undo_step() {
        let mut e = editor_with_tone();
        e.spec_begin(0, 0.5, hz_to_u(700.0), 0.0, 0.0, false, 1 << 1);
        e.spec_extend(1.5, hz_to_u(1400.0));
        assert!(e.spec_end());
        assert!(!e.spec_bounds().t0.is_nan());
        assert_eq!(e.spec_run(2, "Remove Selected Area", false), "");
        assert!(e.spec_progress() >= 0.0);
        assert!(e.spec_run(2, "again", false).contains("already"));
        let ev = wait(&mut e);
        assert!(ev.applied, "{}", ev.message);
        assert_eq!(e.undo_label(), "Remove Selected Area");
        let mid = &e.doc().unwrap().buf().channels[0][7_000..9_000];
        assert!(mid.iter().all(|v| v.abs() < 0.02), "the tone is gone mid-box");
        assert!(e.spec_progress() < 0.0);
    }

    #[test]
    fn an_edit_on_a_file_that_changed_meanwhile_is_dropped() {
        let mut e = editor_with_tone();
        e.spec_begin(0, 0.5, hz_to_u(700.0), 0.0, 0.0, false, 1 << 1);
        e.spec_extend(1.5, hz_to_u(1400.0));
        e.spec_end();
        e.spec_run(3, "Repair", true);
        e.select_all();
        e.silence();
        let ev = wait(&mut e);
        assert!(!ev.applied && ev.message.contains("changed"));
        assert_eq!(e.undo_label(), "Silence");
    }

    #[test]
    fn a_click_without_shift_clears_and_stretching_moves_edges() {
        let mut e = editor_with_tone();
        e.spec_begin(0, 0.2, hz_to_u(500.0), 0.0, 0.0, false, 1 << 1);
        e.spec_extend(0.6, hz_to_u(2000.0));
        e.spec_end();
        let v = e.spec_version();
        assert!(e.spec_stretch_begin(false, true, false, false, 1));
        e.spec_stretch(1.0, 0.5, 0.01);
        e.spec_stretch_end();
        assert!(e.spec_version() != v);
        assert!((e.spec_bounds().t1 - 1.0).abs() < 1e-9);
        e.spec_begin(1, 0.3, hz_to_u(800.0), 0.0, 0.0, false, 1 << 1);
        assert!(!e.spec_end());
        assert!(e.spec_is_empty());
    }

    #[test]
    fn a_selection_moves_from_inside_and_takes_typed_edges() {
        let mut e = editor_with_tone();
        e.spec_begin(0, 0.2, hz_to_u(500.0), 0.0, 0.0, false, 1 << 1);
        e.spec_extend(0.6, hz_to_u(1500.0));
        e.spec_end();
        assert!(!e.spec_move_begin(1.0, hz_to_u(1000.0)), "outside");
        assert!(e.spec_covers(0.4, hz_to_u(1000.0)));
        assert!(e.spec_move_begin(0.4, hz_to_u(1000.0)));
        e.spec_move(0.9, hz_to_u(2000.0));
        e.spec_move_end();
        let b = e.spec_bounds();
        assert!((b.t0 - 0.7).abs() < 1e-9 && (b.t1 - 1.1).abs() < 1e-9);
        let edges = e.spec_freq_edges();
        assert!((edges[0] - 1500.0).abs() < 1e-6 && (edges[1] - 2500.0).abs() < 1e-6, "{edges:?}");
        e.spec_set_freq_edges(100.0, 3000.0);
        let edges = e.spec_freq_edges();
        assert!((edges[0] - 100.0).abs() < 1e-6 && (edges[1] - 3000.0).abs() < 1e-6);
    }

    #[test]
    fn an_alt_brush_stroke_takes_away_and_a_lone_one_selects_nothing() {
        let mut e = editor_with_tone();
        e.spec_begin(3, 0.5, hz_to_u(1000.0), 0.05, 0.3, false, 1 << 1);
        e.spec_extend(0.7, hz_to_u(1000.0));
        assert!(!e.spec_end());
        assert!(e.spec_is_empty());
        e.spec_begin(0, 0.2, hz_to_u(500.0), 0.0, 0.0, false, 1 << 1);
        e.spec_extend(1.0, hz_to_u(2000.0));
        e.spec_end();
        e.spec_begin(3, 0.6, hz_to_u(1000.0), 0.05, 0.3, false, 1 << 1);
        e.spec_extend(0.62, hz_to_u(1000.0));
        assert!(e.spec_end(), "the box stays");
        assert!(!e.spec_covers(0.61, hz_to_u(1000.0)) && e.spec_covers(0.3, hz_to_u(1000.0)));
    }
}
