// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.

//! The C++ side's view of the AudiForm 2 core.
//!
//! `Editor` runs on the Qt UI thread: it holds the audio engine, the open
//! documents (af2_appcore's `Doc`), the clipboard and the background jobs
//! (spectral edits, the spectral audition). The engine hands audio to its
//! own real-time thread; position and meters come back through atomics,
//! so polling them here is cheap.
//!
//! Every per-file call works on the current document; with none open
//! they do nothing and report empty values.

use std::path::{Path, PathBuf};
use std::sync::Arc;
use std::time::Instant;

use af2_appcore::{spectral, Doc};
use af2_core::AudioBuffer;
use af2_engine::Engine;

mod extras;
mod spec;

use extras::{
    generator_noise_names, generator_wave_names, marker_kind_names, noise_psd_db, wave_at,
};
use spec::{hz_to_u, u_to_hz, SpecState};

#[cxx::bridge(namespace = "af2")]
#[allow(clippy::too_many_arguments)]
mod ffi {
    /// What was loaded, for the UI.
    struct FileSummary {
        rate: u32,
        channels: u32,
        frames: u64,
        duration: f64,
        /// Decoding notes ("3 damaged packets were skipped"); empty if clean.
        notice: String,
        /// The file was open already: it came to the front instead.
        already_open: bool,
    }

    /// What a save wrote.
    struct SaveReport {
        bytes: u64,
        /// Samples over full scale (clipped in integer formats).
        clipped: u64,
        peak_db: f64,
    }

    /// Output peaks since the last call, linear.
    struct Peaks {
        left: f32,
        right: f32,
    }

    /// The spectral selection's outline: seconds, and the internal
    /// frequency axis (see `hz_to_u`).
    struct SpecBounds {
        valid: bool,
        t0: f64,
        t1: f64,
        u0: f64,
        u1: f64,
    }

    /// The spectral selection drawn for one band of the display.
    struct SpecPicture {
        /// `cols * rows` cells, row 0 at the top: 1 inside.
        mask: Vec<u8>,
        /// Outline segments (x0, y0, x1, y1), 0..1 across and down.
        lines: Vec<f32>,
    }

    /// What finished in the background since the last poll.
    struct JobEvent {
        /// A spectral edit landed: the audio changed.
        applied: bool,
        /// Playback started (a play that waited for the audition).
        started: bool,
        /// Something to tell the user ("" for nothing).
        message: String,
    }

    /// One marker of the current file.
    struct MarkerInfo {
        name: String,
        time: f64,
        /// 0 for a point.
        length: f64,
        /// Index into `marker_kind_names()`; past its end: a kind from
        /// another program, kept as it is.
        kind: u8,
    }

    /// Generate Noise's settings (upstream's NoiseUi).
    struct NoiseParams {
        /// White, Pink, Brown, Grey, Blue, Violet.
        color: u8,
        /// Spatial stereo, Independent, Mono, Inverse.
        style: u8,
        delay_ms: f64,
        /// RMS level, dBFS.
        intensity: f64,
        dc: f64,
    }

    /// One end of Generate Tones' settings.
    struct ToneSetParams {
        base: f64,
        mod_depth: f64,
        mod_rate: f64,
        volume: f64,
        /// Five components each: on (0/1), level dB, multiple of the base.
        comp_on: Vec<u8>,
        comp_db: Vec<f64>,
        comp_mult: Vec<f64>,
    }

    /// Generate Tones' settings (upstream's ToneUi).
    struct ToneParams {
        start: ToneSetParams,
        end: ToneSetParams,
        sweep: bool,
        wave: u8,
        /// 1..99, 50 plain.
        shape: f64,
        dc: f64,
        phase: f64,
        channel_phase: f64,
    }

    extern "Rust" {
        type Editor;

        /// Opens the default output device. Never fails: without a device
        /// the editor still loads, draws and edits files, and
        /// `engine_error` says why it cannot play.
        fn new_editor() -> Box<Editor>;

        // --- Output device ---
        fn has_engine(&self) -> bool;
        fn engine_error(&self) -> String;
        fn device_name(&self) -> String;
        fn device_rate(&self) -> u32;
        /// Opens the default device again (after it was lost).
        fn reopen(&mut self) -> bool;

        // --- Open documents ---
        /// Decodes a whole file and opens it in front (a file open
        /// already just comes to the front).
        fn load(&mut self, path: &str) -> Result<FileSummary>;
        /// A new empty file in front, "Untitled n".
        fn new_document(&mut self, rate: u32, channels: u32);
        fn doc_count(&self) -> u32;
        /// The document in front, or -1.
        fn current_doc(&self) -> i32;
        fn set_current_doc(&mut self, index: u32) -> bool;
        fn close_doc(&mut self, index: u32) -> bool;
        fn doc_name(&self, index: u32) -> String;
        fn doc_path(&self, index: u32) -> String;
        fn doc_dirty(&self, index: u32) -> bool;
        /// Unique for the run; -1 past the end.
        fn doc_id(&self, index: u32) -> i64;

        // --- The document in front ---
        /// Writes the audio and markers to `path`; the container comes
        /// from the extension (wav, flac, mp3). `bits`: 16, 24 or 32 (float).
        fn save_as(&mut self, path: &str, bits: u32) -> Result<SaveReport>;
        fn is_loaded(&self) -> bool;
        fn name(&self) -> String;
        fn path(&self) -> String;
        fn is_dirty(&self) -> bool;
        /// Bumps on every change of the audio or markers.
        fn version(&self) -> u64;
        fn duration(&self) -> f64;
        fn channels(&self) -> u32;
        fn frames(&self) -> u64;
        fn rate(&self) -> u32;

        /// `columns` (min, max) pairs for one channel, column `c` covering
        /// frames `start + c * per_column .. start + (c + 1) * per_column`,
        /// flattened. For drawing zoomed out (per_column >= 1).
        fn overview(&self, channel: u32, start: f64, per_column: f64, columns: u32) -> Vec<f32>;
        /// Raw samples of one channel, for drawing zoomed in.
        fn samples(&self, channel: u32, start: u64, count: u32) -> Vec<f32>;

        // --- Cursor and selection (seconds) ---
        fn cursor(&self) -> f64;
        fn set_cursor(&mut self, t: f64);
        fn has_selection(&self) -> bool;
        fn selection_start(&self) -> f64;
        fn selection_end(&self) -> f64;
        fn set_selection(&mut self, a: f64, b: f64);
        fn clear_selection(&mut self);
        fn select_all(&mut self);

        // --- Edits (each one undo step; false when nothing happened) ---
        fn copy(&mut self) -> bool;
        fn cut(&mut self) -> bool;
        fn paste(&mut self) -> bool;
        fn has_clipboard(&self) -> bool;
        fn delete_selection(&mut self) -> bool;
        fn crop(&mut self) -> bool;
        fn silence(&mut self) -> bool;
        fn insert_silence(&mut self, secs: f64) -> bool;
        fn undo(&mut self) -> bool;
        fn redo(&mut self) -> bool;
        fn can_undo(&self) -> bool;
        fn can_redo(&self) -> bool;
        fn undo_label(&self) -> String;
        fn redo_label(&self) -> String;
        /// Undo steps, oldest first.
        fn history_labels(&self) -> Vec<String>;
        /// Redo steps, next first.
        fn redo_labels(&self) -> Vec<String>;

        // --- Channels switched on (heard and edited) ---
        fn channel_on(&self, k: u32) -> bool;
        /// Click: off, or on again (never all off).
        fn toggle_channel(&mut self, k: u32);
        /// Ctrl+click: this one alone, or every one again.
        fn solo_channel(&mut self, k: u32);
        /// "L", "R", "C", "LFE"...
        fn channel_name(&self, k: u32) -> String;
        /// "Left", "Right", "Centre"...
        fn channel_long_name(&self, k: u32) -> String;

        // --- Markers ---
        fn markers(&self) -> Vec<MarkerInfo>;
        /// A marker at `t` of kind `kind`, named after its kind and number.
        fn add_marker(&mut self, t: f64, kind: u8) -> bool;
        fn update_marker(&mut self, index: u32, m: MarkerInfo) -> bool;
        fn remove_marker(&mut self, index: u32) -> bool;
        fn marker_kind_names() -> Vec<String>;

        // --- Spectral selection ---
        /// The analysis size spectral edits and the audition use (the
        /// display's; kept within 512..8192).
        fn set_spectral_fft(&mut self, fft: u32);
        fn spec_is_empty(&self) -> bool;
        /// Changes whenever the selection does.
        fn spec_version(&self) -> u64;
        fn spec_bounds(&self) -> SpecBounds;
        /// Starts a shape (`tool`: 0 Box, 1 Lasso, 2 Brush) at `t`, `u`;
        /// a brush's radius is `rt` seconds by `ru` axis units. Without
        /// `add` it replaces the selection. The time selection clears.
        fn spec_begin(&mut self, tool: u8, t: f64, u: f64, rt: f64, ru: f64, add: bool, harmonics: u64);
        /// The pointer moved on: a box's corner follows, a lasso or
        /// stroke gets another point.
        fn spec_extend(&mut self, t: f64, u: f64);
        /// Done drawing; true when anything is selected.
        fn spec_end(&mut self) -> bool;
        fn spec_clear(&mut self);
        /// Every drawn shape takes the harmonics in `set` again.
        fn spec_set_harmonics(&mut self, set: u64);
        /// Stretching the selection by its outline's edges (log_step:
        /// the display's frequency scale).
        fn spec_stretch_begin(&mut self, l: bool, r: bool, t: bool, b: bool, log_step: u8) -> bool;
        /// The dragged edges to time `tt` and display height `ft`.
        fn spec_stretch(&mut self, tt: f64, ft: f64, min_t: f64);
        fn spec_stretch_end(&mut self);
        fn spec_picture(&self, start: f64, len: f64, cols: u32, rows: u32, log_step: u8) -> SpecPicture;
        /// Starts an edit of the selection in the background: 0 Reduce
        /// 12 dB, 1 Reduce 24 dB, 2 Remove, 3 Repair. Returns why it
        /// could not start, or "".
        fn spec_run(&mut self, action: u8, label: &str, clear_after: bool) -> String;
        /// How far the running spectral edit is, 0..1; negative for none.
        fn spec_progress(&self) -> f32;
        /// Picks up finished background work. Call every tick.
        fn poll_jobs(&mut self) -> JobEvent;
        /// The internal frequency axis spectral selections are kept on.
        fn hz_to_u(hz: f64) -> f64;
        fn u_to_hz(u: f64) -> f64;

        // --- Generate ---
        /// Generates into the file in front (a new one if none is open):
        /// `place` 0 Replace, 1 Insert, 2 Overlap; `keep[k]` 0 leaves
        /// channel k alone.
        fn generate_noise(&mut self, p: &NoiseParams, secs: f64, place: u8, keep: &[u8]) -> bool;
        fn generate_tones(&mut self, p: &ToneParams, secs: f64, place: u8, keep: &[u8]) -> bool;
        /// Plays what would be generated, without touching the file.
        fn preview_noise(&mut self, p: &NoiseParams, secs: f64);
        fn preview_tones(&mut self, p: &ToneParams, secs: f64);
        fn generator_noise_names() -> Vec<String>;
        fn generator_wave_names() -> Vec<String>;
        /// A noise colour's level at `hz`, dB per hertz against 1 kHz.
        fn noise_psd_db(color: u8, hz: f64) -> f64;
        /// One waveform's value at phase `ph` (0..1), shape 0..1.
        fn wave_at(wave: u8, ph: f64, shape: f64) -> f64;

        // --- Transport ---
        /// Plays `from..to` (to <= from: to the end), looping when asked.
        /// With a spectral selection only its sounds play (once they are
        /// rendered: `poll_jobs` then reports the start).
        fn play_range(&mut self, from: f64, to: f64, looping: bool);
        fn stop(&mut self);
        fn is_playing(&self) -> bool;
        /// Seconds into the file.
        fn position(&self) -> f64;
        fn take_peaks(&self) -> Peaks;

        /// Call regularly from the UI (every timer tick): frees finished
        /// programs and returns why the device needs reopening, or "".
        fn tick(&mut self) -> String;

        /// A snapshot of the audio as it is now, for the spectral display
        /// to render on a worker thread (shares the samples, no copy).
        fn spectrum_job(&self) -> Box<SpectrumJob>;
    }

    // --- Spectral display ---
    extern "Rust" {
        type SpectrumJob;
        /// Frames `start..end` of every channel (up to 16) stacked, each
        /// `cols` x `rows_per_channel`, pixels 0xFFRRGGBB row by row.
        /// Safe to call from any thread.
        fn render(
            &self,
            start: u64,
            end: u64,
            cols: u32,
            rows_per_channel: u32,
            fft: u32,
            log_step: u8,
        ) -> Vec<u32>;
        fn job_channels(&self) -> u32;
        /// The frequency scale: Hz at height `pos` (0 bottom, 1 top), and back.
        fn spectral_freq_at(pos: f64, nyquist: f64, log_step: u8) -> f64;
        fn spectral_pos(hz: f64, nyquist: f64, log_step: u8) -> f64;
    }
}

use ffi::{FileSummary, Peaks, SaveReport};

/// What the engine was last given, so it is only sent again on a change.
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
enum ProgramKey {
    /// The document's audio, with these channels on.
    File { doc: u64, version: u64, on: u64 },
    /// The spectral selection's sounds alone.
    Audition { doc: u64, version: u64, sel: u64, on: u64, fft: usize },
    /// Nothing open: silence.
    Empty,
}

pub struct Editor {
    engine: Option<Engine>,
    engine_error: String,
    docs: Vec<Doc>,
    current: Option<usize>,
    clipboard: Option<AudioBuffer>,
    /// The next "Untitled n".
    untitled: usize,
    /// Last program sent (None: something else is playing, a preview).
    program: Option<ProgramKey>,
    spec: SpecState,
}

fn new_editor() -> Box<Editor> {
    let (engine, engine_error) = match Engine::new() {
        Ok(e) => (Some(e), String::new()),
        Err(e) => (None, e),
    };
    Box::new(Editor {
        engine,
        engine_error,
        docs: Vec::new(),
        current: None,
        clipboard: None,
        untitled: 1,
        program: None,
        spec: SpecState::default(),
    })
}

impl Editor {
    pub(crate) fn doc(&self) -> Option<&Doc> {
        self.docs.get(self.current?)
    }

    pub(crate) fn doc_mut(&mut self) -> Option<&mut Doc> {
        self.docs.get_mut(self.current?)
    }

    // --- Output device ---------------------------------------------------

    fn has_engine(&self) -> bool {
        self.engine.is_some()
    }

    fn engine_error(&self) -> String {
        self.engine_error.clone()
    }

    fn device_name(&self) -> String {
        self.engine.as_ref().map(|e| e.device.clone()).unwrap_or_default()
    }

    fn device_rate(&self) -> u32 {
        self.engine.as_ref().map_or(0, |e| e.rate)
    }

    fn reopen(&mut self) -> bool {
        // Drop the old stream before opening the device again.
        self.engine = None;
        match Engine::new() {
            Ok(e) => {
                self.engine = Some(e);
                self.engine_error.clear();
                self.program = None;
                self.refresh_program();
                true
            }
            Err(err) => {
                self.engine_error = err;
                false
            }
        }
    }

    // --- The program -------------------------------------------------------

    /// What the engine should be playing now. With a spectral selection
    /// that is its sounds alone, rendered in the background: until the
    /// render is there, None (keep what is playing).
    pub(crate) fn wanted_program(&self) -> ProgramKey {
        let Some(d) = self.doc() else {
            return ProgramKey::Empty;
        };
        let on = d.chans.on_mask();
        if d.spec_sel.is_empty() {
            ProgramKey::File {
                doc: d.id,
                version: d.version(),
                on,
            }
        } else {
            ProgramKey::Audition {
                doc: d.id,
                version: d.version(),
                sel: d.spec_sel.version,
                on,
                fft: self.spec.fft(),
            }
        }
    }

    /// Sends the engine the program the editor's state calls for, when it
    /// changed. Returns false while an audition is still rendering.
    pub(crate) fn refresh_program(&mut self) -> bool {
        let want = self.wanted_program();
        if self.program == Some(want) {
            return true;
        }
        let program = match want {
            ProgramKey::Empty => Arc::new(AudioBuffer::new(48_000, 2, 0)),
            ProgramKey::File { .. } => self.doc().map(|d| d.audible()).unwrap(),
            ProgramKey::Audition { .. } => match self.spec.audition_for(want) {
                Some(b) => b,
                None => {
                    self.start_audition(want);
                    return false;
                }
            },
        };
        if let Some(e) = &mut self.engine {
            e.set_program(af2_engine::buffer_program(program));
        }
        self.program = Some(want);
        true
    }

    /// After an edit: playback stops (the audio under it changed) and the
    /// engine gets the new audio.
    pub(crate) fn edited(&mut self, changed: bool) -> bool {
        if changed {
            self.stop();
            self.refresh_program();
        }
        changed
    }

    /// Something other than the file plays (a generator preview): the
    /// next play sends the file again.
    pub(crate) fn play_buffer(&mut self, buf: AudioBuffer) {
        let len = buf.duration_secs();
        if let Some(e) = &mut self.engine {
            e.set_program(af2_engine::buffer_program(Arc::new(buf)));
            e.play(0.0, None, false, len);
        }
        self.program = None;
        self.spec.pending_play = None;
    }

    // --- Open documents ----------------------------------------------------

    fn load(&mut self, path: &str) -> Result<FileSummary, String> {
        let p = PathBuf::from(path);
        if let Some(i) = self.docs.iter().position(|d| d.path.as_deref() == Some(&p)) {
            self.switch_to(i);
            let d = &self.docs[i];
            return Ok(summary(d, String::new(), true));
        }
        let opened = af2_io::open_file(&p)?;
        let notice = opened.notice().unwrap_or_default();
        let rate = opened.buf.rate;
        let mut doc = Doc::new(Some(p.clone()), opened.buf);
        doc.set_file_markers(extras::file_markers(&p, rate, doc.duration()));
        let s = summary(&doc, notice, false);
        self.docs.push(doc);
        self.switch_to(self.docs.len() - 1);
        Ok(s)
    }

    fn new_document(&mut self, rate: u32, channels: u32) {
        let mut d = Doc::new(None, AudioBuffer::new(rate.max(1), channels.clamp(1, 64) as usize, 0));
        d.name = format!("Untitled {}", self.untitled);
        self.untitled += 1;
        self.docs.push(d);
        self.switch_to(self.docs.len() - 1);
    }

    /// Brings document `i` to the front: playback stops and the engine
    /// gets its audio.
    fn switch_to(&mut self, i: usize) {
        if self.current != Some(i) {
            self.stop();
        }
        self.current = Some(i);
        self.refresh_program();
    }

    fn doc_count(&self) -> u32 {
        self.docs.len() as u32
    }

    fn current_doc(&self) -> i32 {
        self.current.map_or(-1, |i| i as i32)
    }

    fn set_current_doc(&mut self, index: u32) -> bool {
        let i = index as usize;
        if i >= self.docs.len() {
            return false;
        }
        self.switch_to(i);
        true
    }

    fn close_doc(&mut self, index: u32) -> bool {
        let i = index as usize;
        if i >= self.docs.len() {
            return false;
        }
        if self.current == Some(i) {
            self.stop();
        }
        let id = self.docs[i].id;
        self.docs.remove(i);
        self.spec.forget(id);
        self.current = match self.current {
            _ if self.docs.is_empty() => None,
            Some(c) if c > i => Some(c - 1),
            Some(c) if c == i => Some(i.min(self.docs.len() - 1)),
            c => c,
        };
        self.refresh_program();
        true
    }

    fn doc_name(&self, index: u32) -> String {
        self.docs.get(index as usize).map(|d| d.name.clone()).unwrap_or_default()
    }

    fn doc_path(&self, index: u32) -> String {
        self.docs
            .get(index as usize)
            .and_then(|d| d.path.as_ref())
            .map(|p| p.to_string_lossy().into_owned())
            .unwrap_or_default()
    }

    fn doc_dirty(&self, index: u32) -> bool {
        self.docs.get(index as usize).is_some_and(|d| d.dirty)
    }

    fn doc_id(&self, index: u32) -> i64 {
        self.docs.get(index as usize).map_or(-1, |d| d.id as i64)
    }

    // --- The document in front -----------------------------------------------

    fn save_as(&mut self, path: &str, bits: u32) -> Result<SaveReport, String> {
        use af2_io::export::{self, Container, Options, SampleFormat};
        let doc = self.doc_mut().ok_or("No file is open.")?;
        let p = Path::new(path);
        let container = Container::from_path(p)
            .ok_or("Save as .wav, .flac or .mp3 (other formats are read-only).")?;
        let format = match bits {
            16 => SampleFormat::I16,
            32 => SampleFormat::F32,
            _ => SampleFormat::I24,
        };
        let opts = Options {
            container,
            format,
            ..Options::default()
        };
        let meta = extras::file_meta(doc);
        let rep = export::export_buffer(p, doc.buf(), &opts, &meta)?;
        doc.mark_saved(p.to_path_buf());
        Ok(SaveReport {
            bytes: rep.bytes,
            clipped: rep.clipped,
            peak_db: rep.peak_db,
        })
    }

    fn is_loaded(&self) -> bool {
        self.doc().is_some()
    }

    fn name(&self) -> String {
        self.doc().map(|d| d.name.clone()).unwrap_or_default()
    }

    fn path(&self) -> String {
        self.doc()
            .and_then(|d| d.path.as_ref())
            .map(|p| p.to_string_lossy().into_owned())
            .unwrap_or_default()
    }

    fn is_dirty(&self) -> bool {
        self.doc().is_some_and(|d| d.dirty)
    }

    fn version(&self) -> u64 {
        self.doc().map_or(0, |d| d.version())
    }

    fn duration(&self) -> f64 {
        self.doc().map_or(0.0, |d| d.duration())
    }

    fn channels(&self) -> u32 {
        self.doc().map_or(0, |d| d.channels() as u32)
    }

    fn frames(&self) -> u64 {
        self.doc().map_or(0, |d| d.frames() as u64)
    }

    fn rate(&self) -> u32 {
        self.doc().map_or(0, |d| d.rate())
    }

    fn overview(&self, channel: u32, start: f64, per_column: f64, columns: u32) -> Vec<f32> {
        let Some(d) = self.doc() else {
            return Vec::new();
        };
        overview(d, channel as usize, start, per_column, columns as usize)
    }

    fn samples(&self, channel: u32, start: u64, count: u32) -> Vec<f32> {
        let Some(data) = self.doc().and_then(|d| d.buf().channels.get(channel as usize)) else {
            return Vec::new();
        };
        let a = (start as usize).min(data.len());
        let b = a.saturating_add(count as usize).min(data.len());
        data[a..b].to_vec()
    }

    // --- Cursor and selection ---------------------------------------------

    fn cursor(&self) -> f64 {
        self.doc().map_or(0.0, |d| d.cursor())
    }

    fn set_cursor(&mut self, t: f64) {
        if let Some(d) = self.doc_mut() {
            d.set_cursor(t);
        }
    }

    fn has_selection(&self) -> bool {
        self.doc().is_some_and(|d| d.selection().is_some())
    }

    fn selection_start(&self) -> f64 {
        self.doc().and_then(|d| d.selection()).map_or(0.0, |s| s.0)
    }

    fn selection_end(&self) -> f64 {
        self.doc().and_then(|d| d.selection()).map_or(0.0, |s| s.1)
    }

    fn set_selection(&mut self, a: f64, b: f64) {
        if let Some(d) = self.doc_mut() {
            d.set_selection(a, b);
        }
    }

    fn clear_selection(&mut self) {
        if let Some(d) = self.doc_mut() {
            d.clear_selection();
        }
    }

    fn select_all(&mut self) {
        if let Some(d) = self.doc_mut() {
            d.select_all();
        }
    }

    // --- Edits -------------------------------------------------------------

    fn copy(&mut self) -> bool {
        match self.doc() {
            Some(d) if d.selection().is_some() => {
                self.clipboard = Some(d.copy());
                true
            }
            _ => false,
        }
    }

    fn cut(&mut self) -> bool {
        let clip = self.doc_mut().and_then(|d| d.cut());
        let changed = clip.is_some();
        if clip.is_some() {
            self.clipboard = clip;
        }
        self.edited(changed)
    }

    fn paste(&mut self) -> bool {
        let Some(c) = self.clipboard.clone() else {
            return false;
        };
        let changed = self.doc_mut().is_some_and(|d| d.paste(&c));
        self.edited(changed)
    }

    fn has_clipboard(&self) -> bool {
        self.clipboard.is_some()
    }

    fn delete_selection(&mut self) -> bool {
        let changed = self.doc_mut().is_some_and(|d| d.delete("Delete"));
        self.edited(changed)
    }

    fn crop(&mut self) -> bool {
        let changed = self.doc_mut().is_some_and(|d| d.crop());
        self.edited(changed)
    }

    fn silence(&mut self) -> bool {
        let changed = self.doc_mut().is_some_and(|d| d.silence());
        self.edited(changed)
    }

    fn insert_silence(&mut self, secs: f64) -> bool {
        let changed = self.doc_mut().is_some_and(|d| d.insert_silence(secs));
        self.edited(changed)
    }

    fn undo(&mut self) -> bool {
        let changed = self.doc_mut().is_some_and(|d| d.undo());
        self.edited(changed)
    }

    fn redo(&mut self) -> bool {
        let changed = self.doc_mut().is_some_and(|d| d.redo());
        self.edited(changed)
    }

    fn can_undo(&self) -> bool {
        self.doc().is_some_and(|d| d.can_undo())
    }

    fn can_redo(&self) -> bool {
        self.doc().is_some_and(|d| d.can_redo())
    }

    fn undo_label(&self) -> String {
        self.doc().and_then(|d| d.undo_label()).unwrap_or_default().to_owned()
    }

    fn redo_label(&self) -> String {
        self.doc().and_then(|d| d.redo_label()).unwrap_or_default().to_owned()
    }

    fn history_labels(&self) -> Vec<String> {
        self.doc().map(|d| d.history_labels()).unwrap_or_default()
    }

    fn redo_labels(&self) -> Vec<String> {
        self.doc().map(|d| d.redo_labels()).unwrap_or_default()
    }

    // --- Transport -----------------------------------------------------------

    fn play_range(&mut self, from: f64, to: f64, looping: bool) {
        let len = self.duration();
        if self.engine.is_none() || self.doc().is_none() {
            return;
        }
        let from = from.clamp(0.0, len);
        let to = (to > from).then_some(to.min(len));
        if !self.refresh_program() {
            // The audition is rendering: play when it is ready.
            self.spec.pending_play = Some((from, to, looping));
            return;
        }
        self.spec.pending_play = None;
        if let Some(e) = &mut self.engine {
            e.play(from, to, looping, len);
        }
    }

    fn stop(&mut self) {
        self.spec.pending_play = None;
        if let Some(e) = &mut self.engine {
            e.stop();
        }
    }

    fn is_playing(&self) -> bool {
        self.spec.pending_play.is_some() || self.engine.as_ref().is_some_and(|e| e.is_playing())
    }

    fn position(&self) -> f64 {
        match self.spec.pending_play {
            Some((from, _, _)) => from,
            None => self.engine.as_ref().map_or(0.0, |e| e.position()),
        }
    }

    fn take_peaks(&self) -> Peaks {
        let (left, right) = self.engine.as_ref().map_or((0.0, 0.0), |e| e.take_peaks());
        Peaks { left, right }
    }

    fn tick(&mut self) -> String {
        let Some(e) = &mut self.engine else {
            return String::new();
        };
        e.collect();
        e.check(Instant::now()).unwrap_or_default()
    }
}

/// An editor without an output device, for tests.
#[cfg(test)]
pub(crate) fn new_editor_for_tests() -> Editor {
    Editor {
        engine: None,
        engine_error: String::new(),
        docs: Vec::new(),
        current: None,
        clipboard: None,
        untitled: 1,
        program: None,
        spec: SpecState::default(),
    }
}

fn summary(d: &Doc, notice: String, already_open: bool) -> FileSummary {
    FileSummary {
        rate: d.rate(),
        channels: d.channels() as u32,
        frames: d.frames() as u64,
        duration: d.duration(),
        notice,
        already_open,
    }
}

// --- Spectral display ---------------------------------------------------------

/// The most channels the spectral display stacks (upstream's limit).
const SPEC_MAX_CH: usize = 16;

pub struct SpectrumJob {
    buf: Option<Arc<AudioBuffer>>,
}

impl Editor {
    fn spectrum_job(&self) -> Box<SpectrumJob> {
        Box::new(SpectrumJob {
            buf: self.doc().map(|d| Arc::clone(d.buf())),
        })
    }
}

impl SpectrumJob {
    fn render(&self, start: u64, end: u64, cols: u32, rows: u32, fft: u32, log_step: u8) -> Vec<u32> {
        let Some(buf) = &self.buf else {
            return Vec::new();
        };
        spectral::render(
            buf,
            start as usize,
            end as usize,
            cols as usize,
            rows as usize,
            fft as usize,
            spectral::FreqScale { log_step },
            SPEC_MAX_CH,
        )
    }

    fn job_channels(&self) -> u32 {
        self.buf.as_ref().map_or(0, |b| b.num_channels().min(SPEC_MAX_CH) as u32)
    }
}

fn spectral_freq_at(pos: f64, nyquist: f64, log_step: u8) -> f64 {
    spectral::FreqScale { log_step }.freq_at(pos, nyquist)
}

fn spectral_pos(hz: f64, nyquist: f64, log_step: u8) -> f64 {
    spectral::FreqScale { log_step }.pos(hz, nyquist)
}

/// (min, max) per column, flattened. Each column spans `per_column`
/// frames (at least one) from `start`; columns past the end are empty
/// (NaN) so the caller can stop drawing there.
fn overview(d: &Doc, ch: usize, start: f64, per_column: f64, columns: usize) -> Vec<f32> {
    let frames = d.frames();
    let per = per_column.max(1.0);
    let mut out = Vec::with_capacity(columns * 2);
    for c in 0..columns {
        let a = (start + c as f64 * per).floor();
        let b = (start + (c + 1) as f64 * per).floor().max(a + 1.0);
        if a < 0.0 || a as usize >= frames {
            out.extend([f32::NAN, f32::NAN]);
            continue;
        }
        let (lo, hi) = d.min_max(ch, a as usize, (b as usize).min(frames));
        out.extend([lo, hi]);
    }
    out
}

#[cfg(test)]
mod tests {
    use super::*;

    fn doc(samples: &[f32]) -> Doc {
        Doc::new(None, AudioBuffer::from_interleaved(10, 1, samples))
    }

    #[test]
    fn overview_min_max_per_column() {
        let d = doc(&[0.0, 1.0, -1.0, 0.5, 0.25, -0.5]);
        assert_eq!(overview(&d, 0, 0.0, 3.0, 2), vec![-1.0, 1.0, -0.5, 0.5]);
    }

    #[test]
    fn overview_marks_columns_outside_the_file() {
        let d = doc(&[0.5, -0.5]);
        let o = overview(&d, 0, -1.0, 1.0, 4);
        assert!(o[0].is_nan() && o[1].is_nan());
        assert_eq!(&o[2..6], &[0.5, 0.5, -0.5, -0.5]);
        assert!(o[6].is_nan());
    }

    #[test]
    fn overview_fractional_columns_cover_every_frame() {
        let d = doc(&[0.0, 0.9, 0.0, 0.0, -0.9]);
        // 2.5 frames per column: [0, 2) and [2, 5).
        assert_eq!(overview(&d, 0, 0.0, 2.5, 2), vec![0.0, 0.9, -0.9, 0.0]);
    }

    fn editor() -> Editor {
        new_editor_for_tests()
    }

    #[test]
    fn documents_open_switch_and_close() {
        let mut e = editor();
        assert_eq!(e.current_doc(), -1);
        e.new_document(48_000, 2);
        e.new_document(44_100, 1);
        assert_eq!(e.doc_count(), 2);
        assert_eq!(e.current_doc(), 1);
        assert_eq!(e.name(), "Untitled 2");
        assert_eq!(e.rate(), 44_100);
        e.set_current_doc(0);
        assert_eq!(e.channels(), 2);
        // Closing the one in front brings the next one forward.
        e.close_doc(0);
        assert_eq!(e.current_doc(), 0);
        assert_eq!(e.name(), "Untitled 2");
        e.close_doc(0);
        assert_eq!(e.current_doc(), -1);
        assert!(!e.is_loaded());
    }

    #[test]
    fn closing_a_document_behind_keeps_the_front_one() {
        let mut e = editor();
        for _ in 0..3 {
            e.new_document(48_000, 2);
        }
        e.set_current_doc(2);
        let front = e.doc_id(2);
        e.close_doc(0);
        assert_eq!(e.current_doc(), 1);
        assert_eq!(e.doc_id(1), front);
    }
}
