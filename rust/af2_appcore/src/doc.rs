// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.
// Adapted from AudiForm 2's app/src/state.rs, app/src/generate_ui.rs
// (place_generated) and app/src/spectral_select.rs (effects kept to a
// spectral selection), © The Audiform2 contributors, GPL-3.0-or-later.

//! One audio file open in the Waveform editor.

use std::path::PathBuf;
use std::sync::atomic::{AtomicU64, Ordering};
use std::sync::Arc;

use af2_core::{AudioBuffer, History, Marker, Range};
use crate::peaks::Peaks;

use af2_dsp::spectral_edit::{edit_channel, Action};
use af2_upstream_app::undo_audio::Before;

use crate::channels::ChannelSet;
use crate::spec_sel::{edit_grid, Region, SpecSel};

/// What an undo step brings back (upstream's state.rs): the audio (only
/// the part an edit changed, when that is small: upstream's
/// undo_audio.rs, used in place), the markers and the speaker layout as
/// they were (markers and layout are saved in the file, so they undo
/// with it).
#[derive(Clone)]
pub struct Snapshot {
    pub audio: Before,
    pub markers: Vec<Marker>,
    pub mask: Option<u32>,
}

/// How much audio the undo history may hold before its oldest steps go
/// (upstream's memstat::undo_budget: a quarter of the memory, at least
/// 1 GB; upstream reads the memory on Windows only and takes 2 GB
/// elsewhere, as this does).
pub const UNDO_BUDGET: usize = 2048 << 20;

/// Selections shorter than this are a click, not a selection.
const MIN_SELECTION_SECS: f64 = 1e-6;

static NEXT_ID: AtomicU64 = AtomicU64::new(1);

/// How generated audio meets the file (Generate Tones / Noise).
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub enum Place {
    /// In place of the selection (inserted at the cursor without one).
    Replace,
    /// In at the cursor or the selection's start, the rest moving later.
    Insert,
    /// Mixed into what is there from the cursor or the selection's start.
    Overlap,
}

pub struct Doc {
    /// Unique among the documents of this run.
    pub id: u64,
    /// What the Files list and the title bar call it.
    pub name: String,
    pub path: Option<PathBuf>,
    buf: Arc<AudioBuffer>,
    peaks: Arc<Peaks>,
    history: History<Snapshot>,
    /// The redo steps' labels, next redo last (History keeps only the
    /// top one visible).
    redo_labels: Vec<String>,
    /// Changed since it was opened or last saved.
    pub dirty: bool,
    /// Bumps on every change of the audio or the markers, for caches.
    version: u64,
    /// Time selection in seconds, start < end.
    pub(crate) sel: Option<(f64, f64)>,
    cursor: f64,
    pub(crate) markers: Vec<Marker>,
    /// Which channels are switched on (heard and edited). A view
    /// setting, never saved into the file.
    pub chans: ChannelSet,
    /// The spectral selection (time x frequency shapes).
    pub spec_sel: SpecSel,
    /// A surround file's WAV speaker mask (set by Spatialize to Surround,
    /// or by giving a channel another speaker), written with it when saved.
    pub channel_mask: Option<u32>,
    /// The spectral display is open: a spectral selection then keeps
    /// effects to its sounds (upstream's Doc::spectral).
    pub spectral: bool,
    /// The analysis size spectral edits, and effects kept to a spectral
    /// selection, use (upstream's spectral_select::edit_fft).
    pub edit_fft: usize,
}

impl Doc {
    pub fn new(path: Option<PathBuf>, buf: AudioBuffer) -> Doc {
        let name = path
            .as_ref()
            .and_then(|p| p.file_name())
            .map(|n| n.to_string_lossy().into_owned())
            .unwrap_or_else(|| "Untitled".to_owned());
        let peaks = Arc::new(Peaks::build(&buf));
        Doc {
            id: NEXT_ID.fetch_add(1, Ordering::Relaxed),
            name,
            path,
            chans: ChannelSet::all(buf.num_channels()),
            buf: Arc::new(buf),
            peaks,
            history: History::new(100),
            redo_labels: Vec::new(),
            dirty: false,
            version: 1,
            sel: None,
            cursor: 0.0,
            markers: Vec::new(),
            spec_sel: SpecSel::default(),
            channel_mask: None,
            spectral: true,
            edit_fft: 2048,
        }
    }

    // --- The audio --------------------------------------------------------

    pub fn buf(&self) -> &Arc<AudioBuffer> {
        &self.buf
    }

    pub fn version(&self) -> u64 {
        self.version
    }

    pub fn duration(&self) -> f64 {
        self.buf.duration_secs()
    }

    pub fn rate(&self) -> u32 {
        self.buf.rate
    }

    pub fn frames(&self) -> usize {
        self.buf.frames()
    }

    pub fn channels(&self) -> usize {
        self.buf.num_channels()
    }

    /// (min, max) of channel `ch` over frames `start..end`, from the peak
    /// pyramid for long spans.
    pub fn min_max(&self, ch: usize, start: usize, end: usize) -> (f32, f32) {
        match self.buf.channels.get(ch) {
            Some(data) => self.peaks.range(data, ch, start, end),
            None => (0.0, 0.0),
        }
    }

    /// What playback hears: the channels switched off are silent.
    pub fn audible(&self) -> Arc<AudioBuffer> {
        self.chans
            .audible(&self.buf)
            .map_or_else(|| self.buf.clone(), Arc::new)
    }

    // --- Cursor and selection --------------------------------------------

    pub fn cursor(&self) -> f64 {
        self.cursor
    }

    pub fn set_cursor(&mut self, t: f64) {
        self.cursor = t.clamp(0.0, self.duration());
    }

    pub fn selection(&self) -> Option<(f64, f64)> {
        self.sel
    }

    /// Selects `a..b` (either order), kept inside the file; a span too
    /// short to hold anything clears the selection.
    pub fn set_selection(&mut self, a: f64, b: f64) {
        let d = self.duration();
        let (a, b) = (a.min(b).clamp(0.0, d), a.max(b).clamp(0.0, d));
        self.sel = (b - a >= MIN_SELECTION_SECS).then_some((a, b));
    }

    pub fn clear_selection(&mut self) {
        self.sel = None;
    }

    pub fn select_all(&mut self) {
        self.set_selection(0.0, self.duration());
    }

    fn frame_at(&self, t: f64) -> usize {
        ((t * self.buf.rate as f64).round().max(0.0) as usize).min(self.frames())
    }

    pub fn frames_of(&self, (a, b): (f64, f64)) -> Range {
        Range::new(self.frame_at(a), self.frame_at(b))
    }

    /// The selection, or the whole file when nothing is selected.
    pub fn target(&self) -> Range {
        match self.sel {
            Some(s) => self.frames_of(s),
            None => Range::new(0, self.frames()),
        }
    }

    fn secs(&self, frame: usize) -> f64 {
        frame as f64 / self.buf.rate.max(1) as f64
    }

    // --- Markers ----------------------------------------------------------

    pub fn markers(&self) -> &[Marker] {
        &self.markers
    }

    /// The markers found in the file when it was opened (no undo step).
    pub fn set_file_markers(&mut self, mut markers: Vec<Marker>) {
        markers.sort_by(|a, b| a.time.total_cmp(&b.time));
        self.markers = markers;
    }

    /// Changes the markers as one undo step (they are saved in the file,
    /// so the file then has unsaved changes). False when nothing changed.
    pub fn edit_markers(&mut self, label: &str, f: impl FnOnce(&mut Vec<Marker>)) -> bool {
        let before = self.markers.clone();
        f(&mut self.markers);
        if self.markers == before {
            return false;
        }
        self.history.push(
            label,
            Snapshot {
                audio: Before::Same,
                markers: before,
                mask: self.channel_mask,
            },
        );
        self.redo_labels.clear();
        self.dirty = true;
        self.version += 1;
        true
    }

    /// The markers after an edit that put `new_len` frames in place of the
    /// frames `r` (at the rate the file has before it): those after it
    /// move with the audio, those inside stay with it (squeezed or
    /// stretched), and cues in a part taken out go with it.
    fn markers_follow(&mut self, r: Range, new_len: usize) {
        let rate = f64::from(self.buf.rate.max(1));
        let (a, b) = (r.start as f64 / rate, r.end as f64 / rate);
        let n = new_len as f64 / rate;
        if (n - (b - a)).abs() < 1e-12 {
            return;
        }
        let map = |t: f64| {
            if t < a {
                t
            } else if t >= b {
                t + n - (b - a)
            } else {
                a + (t - a) * n / (b - a)
            }
        };
        self.markers.retain_mut(|m| {
            let gone = n == 0.0 && m.time >= a && m.time < b;
            let end = map(m.time + m.length);
            m.time = map(m.time);
            m.length = (end - m.time).max(0.0);
            // A range keeps what is left of it.
            !(gone && m.length <= 1e-9)
        });
    }

    // --- Edits ------------------------------------------------------------

    /// Replaces the audio as one undo step named `label`.
    pub fn set_buffer(&mut self, label: &str, buf: AudioBuffer) {
        let buf = Arc::new(buf);
        let audio = Before::of(&self.buf, &buf);
        // What the undo step found changed, when the length stays: only
        // that part of the waveform's pyramid is made again.
        let n = buf.frames();
        let changed = match &audio {
            Before::Same => Some(Range::new(0, 0)),
            Before::Span { at, tail, part }
                if self.buf.frames() == n && at + part.frames() + tail == n && self.buf.num_channels() == buf.num_channels() =>
            {
                Some(Range::new(*at, n - tail))
            }
            _ => None,
        };
        let before = Snapshot { audio, markers: self.markers.clone(), mask: self.channel_mask };
        self.history.push(label, before);
        self.trim_history_to(UNDO_BUDGET);
        self.redo_labels.clear();
        self.buf = buf;
        self.after_change_in(changed);
    }

    /// Forgets the oldest undo steps while the history holds more audio
    /// than `budget` bytes (the newest is always kept).
    pub fn trim_history_to(&mut self, budget: usize) {
        let weigh = |h: &History<Snapshot>| h.states().map(|s| s.audio.bytes()).sum::<usize>();
        while self.history.undo_len() > 1 && weigh(&self.history) > budget {
            self.history.drop_oldest();
        }
    }

    /// The bytes of audio the undo history keeps.
    pub fn history_bytes(&self) -> usize {
        self.history.states().map(|s| s.audio.bytes()).sum()
    }

    /// [`Doc::set_buffer`] for an edit that put `new_len` frames in place
    /// of the frames `r`: the markers move with the audio, and undo
    /// brings them back with it.
    pub fn set_buffer_moving(&mut self, label: &str, buf: AudioBuffer, r: Range, new_len: usize) {
        let before = self.markers.clone();
        self.markers_follow(r, new_len);
        let moved = std::mem::replace(&mut self.markers, before);
        self.set_buffer(label, buf);
        self.markers = moved;
    }

    /// [`Doc::set_buffer`] for an edit of the channels that are on: the
    /// channels switched off keep their audio, and the history names the
    /// channels edited.
    pub fn set_buffer_on(&mut self, label: &str, buf: AudioBuffer) {
        let buf = self.chans.merge(&self.buf, buf);
        let label = format!("{label}{}", self.chans.edit_suffix());
        self.set_buffer(&label, buf);
    }

    /// The speaker layout, when the file names one for each of its
    /// channels (upstream's Doc::speaker_mask).
    pub fn speaker_mask(&self) -> Option<u32> {
        let n = self.buf.num_channels();
        self.channel_mask.filter(|m| n > 2 && m.count_ones() as usize == n)
    }

    /// After the audio changed; when only frames `changed` differ (the
    /// length the same), only their part of the waveform's pyramid is made
    /// again.
    fn after_change_in(&mut self, changed: Option<Range>) {
        self.chans = self.chans.fit(self.buf.num_channels());
        match changed {
            Some(r) => Arc::make_mut(&mut self.peaks).update(&self.buf, r),
            None => self.peaks = Arc::new(Peaks::build(&self.buf)),
        }
        self.dirty = true;
        self.version += 1;
        let d = self.duration();
        self.cursor = self.cursor.min(d);
        if let Some((a, b)) = self.sel {
            self.set_selection(a, b);
        }
    }

    /// Frames `r` to read: the audio itself when `r` is all of it (a
    /// long file isn't copied to be read), else a copy of them.
    pub fn segment(&self, r: Range) -> std::borrow::Cow<'_, AudioBuffer> {
        if r.start == 0 && r.end >= self.buf.frames() {
            std::borrow::Cow::Borrowed(&*self.buf)
        } else {
            std::borrow::Cow::Owned(self.buf.slice(r))
        }
    }

    /// A copy of the selection (the whole file without one), of the
    /// channels switched on.
    pub fn copy(&self) -> AudioBuffer {
        self.chans.pick(&self.buf.slice(self.target()))
    }

    /// Removes the selection; the cursor lands where it was. With some
    /// channels off the length stays and the channels on fall silent
    /// there instead. Nothing happens without a selection.
    pub fn delete(&mut self, label: &str) -> bool {
        if self.sel.is_none() {
            return false;
        }
        let r = self.target();
        let mut b = (*self.buf).clone();
        if self.chans.some_off() {
            self.chans.silence(&mut b, r);
            self.set_buffer_on(label, b);
            return true;
        }
        b.cut(r);
        self.set_buffer_moving(label, b, r, 0);
        self.cursor = self.secs(r.start);
        self.sel = None;
        true
    }

    /// Copy, then Delete. None without a selection.
    pub fn cut(&mut self) -> Option<AudioBuffer> {
        self.sel?;
        let clip = self.copy();
        self.delete("Cut");
        Some(clip)
    }

    /// Puts `clip` in place of the selection, or in at the cursor, matched
    /// to this file's rate and channels; the pasted audio is selected.
    /// With some channels off it is written over the channels on, from
    /// the selection's start or the cursor.
    pub fn paste(&mut self, clip: &AudioBuffer) -> bool {
        if clip.frames() == 0 {
            return false;
        }
        let mut c = af2_dsp::resample::resample(clip, self.buf.rate);
        let at = match self.sel {
            Some(_) => self.target().start,
            None => self.frame_at(self.cursor),
        };
        if self.chans.some_off() {
            let on = self.chans.on().len();
            if c.num_channels() != 1 {
                c = af2_dsp::resample::remix(&c, on);
            }
            let mut b = (*self.buf).clone();
            self.chans.overwrite(&mut b, at, &c);
            let n = c.frames();
            self.set_buffer_on("Paste", b);
            self.set_selection(self.secs(at), self.secs(at + n));
            return true;
        }
        let c = af2_dsp::resample::remix(&c, self.channels());
        let mut b = (*self.buf).clone();
        let over = match self.sel {
            Some(_) => {
                let r = self.target();
                b.cut(r);
                r
            }
            None => Range::new(at, at),
        };
        b.insert(at, &c);
        let n = c.frames();
        self.set_buffer_moving("Paste", b, over, n);
        self.set_selection(self.secs(at), self.secs(at + n));
        self.cursor = self.secs(at);
        true
    }

    /// Keeps only the selection (with some channels off: silences the
    /// channels on around it, the length staying).
    pub fn crop(&mut self) -> bool {
        if self.sel.is_none() {
            return false;
        }
        let r = self.target();
        if self.chans.some_off() {
            let mut b = (*self.buf).clone();
            self.chans.silence_outside(&mut b, r);
            self.set_buffer_on("Crop", b);
            return true;
        }
        let b = self.buf.slice(r);
        let before = self.markers.clone();
        self.markers_follow(Range::new(r.end, self.frames()), 0);
        self.markers_follow(Range::new(0, r.start), 0);
        let moved = std::mem::replace(&mut self.markers, before);
        self.set_buffer("Crop", b);
        self.markers = moved;
        self.sel = None;
        self.cursor = 0.0;
        true
    }

    /// Silences the selection in place (the length stays), on the
    /// channels switched on.
    pub fn silence(&mut self) -> bool {
        if self.sel.is_none() {
            return false;
        }
        let r = self.target();
        let mut b = (*self.buf).clone();
        for c in &mut b.channels {
            c[r.start..r.end].fill(0.0);
        }
        self.set_buffer_on("Silence", b);
        true
    }

    /// Inserts `secs` of silence at the selection's start (or the cursor),
    /// and selects it. Every channel grows, so every channel gets it.
    pub fn insert_silence(&mut self, secs: f64) -> bool {
        let n = (secs.max(0.0) * self.buf.rate as f64).round() as usize;
        if n == 0 {
            return false;
        }
        let at = match self.sel {
            Some((a, _)) => self.frame_at(a),
            None => self.frame_at(self.cursor),
        };
        let mut b = (*self.buf).clone();
        b.insert(at, &AudioBuffer::new(self.buf.rate, self.channels(), n));
        self.set_buffer_moving("Insert Silence", b, Range::new(at, at), n);
        self.set_selection(self.secs(at), self.secs(at + n));
        true
    }

    /// Puts generated audio into the file: replacing the selection,
    /// inserted, or mixed over what is there, on the channels `keep`
    /// says (missing ones count as on). One undo step; the generated
    /// audio is selected.
    pub fn place_generated(&mut self, label: &str, buf: &AudioBuffer, place: Place, keep: &[bool]) -> bool {
        if buf.frames() == 0 {
            return false;
        }
        let mut g = af2_dsp::resample::remix(
            &af2_dsp::resample::resample(buf, self.buf.rate),
            self.channels(),
        );
        let mut b = (*self.buf).clone();
        let sel = self.sel.map(|_| self.target());
        let at = sel.map_or(self.frame_at(self.cursor), |r| r.start).min(b.frames());
        let len = g.frames();
        let keep = |k: usize| keep.get(k).copied().unwrap_or(true);
        let (over, new_len) = match place {
            Place::Overlap => {
                if at + len > b.frames() {
                    let extra = AudioBuffer::new(b.rate, b.num_channels(), at + len - b.frames());
                    let end = b.frames();
                    b.insert(end, &extra);
                }
                for (k, ch) in b.channels.iter_mut().enumerate() {
                    if keep(k) {
                        for (o, v) in ch[at..at + len].iter_mut().zip(&g.channels[k]) {
                            *o = (*o + v).clamp(-1.0, 1.0);
                        }
                    }
                }
                // Mixed in: what was there stays where it was.
                (Range::new(at, at), 0)
            }
            _ => {
                let cut = if place == Place::Replace { sel } else { None };
                let old = cut.map(|r| b.cut(r));
                // Channels left alone keep what was there (the replaced
                // audio, or silence when inserting).
                for (k, ch) in g.channels.iter_mut().enumerate() {
                    if !keep(k) {
                        for (i, v) in ch.iter_mut().enumerate() {
                            *v = old
                                .as_ref()
                                .and_then(|o| o.channels.get(k)?.get(i).copied())
                                .unwrap_or(0.0);
                        }
                    }
                }
                b.insert(at, &g);
                (cut.unwrap_or(Range::new(at, at)), len)
            }
        };
        self.set_buffer_moving(label, b, over, new_len);
        self.set_selection(self.secs(at), self.secs(at + len));
        true
    }

    /// Puts `out` (the selection, or the whole file, processed) in its
    /// place as one undo step named `label`: the channels switched off
    /// keep their audio (and the length), markers move with a change of
    /// length, and the processed audio stays selected. With a spectral
    /// selection only the sounds its shapes cover change (see
    /// [`Doc::land_fx`]); false then when the effect changed the length.
    pub fn replace_target(&mut self, label: &str, out: AudioBuffer) -> bool {
        let r = self.target();
        if r.is_empty() {
            return false;
        }
        self.land_fx(label, r, out)
    }

    /// Puts `out`, the frames `r` processed, in their place (upstream's
    /// Doc::land_effect): the channels switched off keep their audio,
    /// markers move with a change of length, and a selection follows.
    fn land_effect(&mut self, label: &str, r: Range, out: AudioBuffer) -> bool {
        let out = self.chans.fit_len(out, r.len());
        let new_len = out.frames();
        if new_len == r.len() && !r.is_empty() && out.num_channels() == self.buf.num_channels() && out.rate == self.buf.rate {
            self.land_same_length(label, r, out);
            if self.sel.is_some() {
                self.set_selection(self.secs(r.start), self.secs(r.end));
            }
            return true;
        }
        let mut b = (*self.buf).clone();
        b.replace(r, &out);
        let before = self.markers.clone();
        self.markers_follow(r, new_len);
        let moved = std::mem::replace(&mut self.markers, before);
        self.set_buffer_on(label, b);
        self.markers = moved;
        if self.sel.is_some() {
            self.set_selection(self.secs(r.start), self.secs(r.start + new_len));
        }
        true
    }

    /// [`Doc::land_effect`] for a result as long as the frames it replaces
    /// (most effects): on a long file, nothing is compared, cut or
    /// inserted. The whole file takes `out` as it is (the old audio kept
    /// for undo, shared); a part of it is copied in over a copy of the
    /// file, the undo step keeps only that part, and only its part of the
    /// waveform's pyramid is made again. The channels switched off keep
    /// their audio, as [`Doc::set_buffer_on`].
    fn land_same_length(&mut self, label: &str, r: Range, out: AudioBuffer) {
        let n = self.buf.frames();
        let label = format!("{label}{}", self.chans.edit_suffix());
        let (audio, new, changed) = if r.start == 0 && r.end == n {
            (Before::Whole(self.buf.clone()), self.chans.merge(&self.buf, out), None)
        } else {
            let mut b = copy_buffer(&self.buf);
            for (k, (ch, o)) in b.channels.iter_mut().zip(&out.channels).enumerate() {
                if self.chans.is_on(k) {
                    ch[r.start..r.end].copy_from_slice(o);
                }
            }
            let part = Arc::new(self.buf.slice(r));
            (Before::Span { at: r.start, tail: n - r.end, part }, b, Some(r))
        };
        self.history.push(&label, Snapshot { audio, markers: self.markers.clone(), mask: self.channel_mask });
        self.trim_history_to(UNDO_BUDGET);
        self.redo_labels.clear();
        self.buf = Arc::new(new);
        self.after_change_in(changed);
    }

    // --- Effects and a spectral selection (upstream's spectral_select.rs) --


    /// The spectral selection effects keep to: its shapes, while the
    /// spectral display is open and the selection selects something.
    pub fn spectral_area(&self) -> Option<&[Region]> {
        (self.spectral && self.spec_sel.adds_anything()).then_some(&self.spec_sel.regions[..])
    }

    /// Where an effect works: with a spectral selection, its stretch of
    /// time with a frame to spare either side (for the shapes' soft edges
    /// and the effect's own tails); otherwise the time selection, or the
    /// whole file.
    pub fn fx_target(&self) -> Range {
        let fft = self.edit_fft;
        let span = self.spectral_area().and(self.spec_sel.bounds());
        let Some((t0, t1, _, _)) = span else {
            return self.target();
        };
        let rate = self.buf.rate as f64;
        let len = self.buf.frames() as i64;
        let a = ((t0 * rate).floor() as i64 - fft as i64).clamp(0, len) as usize;
        let b = ((t1 * rate).ceil() as i64 + fft as i64).clamp(0, len) as usize;
        Range::new(a.min(b), b)
    }

    /// The file with `out`, an effect's result for `r`, put in. With a
    /// spectral selection only what its shapes cover comes from `out`
    /// (soft-edged as the spectral edits are, on the channels switched
    /// on); the rest stays the original exactly. None when, with a
    /// spectral selection, the effect changed the length or channels.
    pub fn fx_merge(&self, r: Range, out: &AudioBuffer) -> Option<AudioBuffer> {
        let mut b = (*self.buf).clone();
        let Some(regions) = self.spectral_area() else {
            b.replace(r, out);
            return Some(b);
        };
        if out.frames() != r.len() || out.num_channels() != b.num_channels() {
            return None;
        }
        let Some(grid) = edit_grid(regions, b.rate as f64, b.frames(), self.edit_fft) else {
            return Some(b);
        };
        let mut proc = b.clone();
        proc.replace(r, out);
        for ch in self.chans.on() {
            let (Some(orig), Some(wet)) = (self.buf.channels.get(ch), proc.channels.get(ch)) else {
                continue;
            };
            // Each without the area: the original keeps that, and the
            // effect's result gives back only the area.
            let none = &mut |_| {};
            let ro = edit_channel(orig, &grid, Action::Gain(0.0), none);
            let rw = edit_channel(wet, &grid, Action::Gain(0.0), none);
            let (Some((first, ro)), Some((_, rw))) = (ro, rw) else {
                continue;
            };
            let dst = &mut b.channels[ch];
            for (i, (o, w)) in ro.iter().zip(&rw).enumerate() {
                dst[first + i] = o + wet[first + i] - w;
            }
        }
        Some(b)
    }

    /// Puts `out`, an effect's result for `r` (from [`Doc::fx_target`] or
    /// [`Doc::target`]), into the file as one undo step named `label`,
    /// kept to the spectral selection when there is one. False when it
    /// can't keep to it (the effect changed the length).
    pub fn land_fx(&mut self, label: &str, r: Range, out: AudioBuffer) -> bool {
        if self.spectral_area().is_none() {
            return self.land_effect(label, r, out);
        }
        let out = self.chans.fit_len(out, r.len());
        match self.fx_merge(r, &out) {
            Some(b) => {
                self.set_buffer_on(label, b);
                true
            }
            None => false,
        }
    }

    // --- Undo -------------------------------------------------------------

    pub fn undo(&mut self) -> bool {
        let label = self.history.undo_label().map(str::to_owned);
        if !self.step(true) {
            return false;
        }
        self.redo_labels.extend(label);
        true
    }

    pub fn redo(&mut self) -> bool {
        if !self.step(false) {
            return false;
        }
        self.redo_labels.pop();
        true
    }

    /// One step back (`undo`) or forward: the audio rebuilt from what the
    /// step kept, the step keeping what it takes to go the other way.
    fn step(&mut self, undo: bool) -> bool {
        let (now, marks, mask) = (self.buf.clone(), self.markers.clone(), self.channel_mask);
        let f = |s: Snapshot| {
            // A step that kept a part of the same length: only that part
            // of the waveform's pyramid changes.
            let n = now.frames();
            let (b, keep, changed) = match s.audio {
                // The same length: the file copied (side by side) and the
                // part put back over it; only that part's pyramid changes.
                Before::Span { at, tail, part }
                    if at + part.frames() + tail == n && part.num_channels() == now.num_channels() =>
                {
                    let r = Range::new(at, n - tail);
                    let keep = Before::Span { at, tail, part: Arc::new(now.slice(r)) };
                    let mut b = copy_buffer(&now);
                    for (ch, p) in b.channels.iter_mut().zip(&part.channels) {
                        ch[r.start..r.end].copy_from_slice(p);
                    }
                    (Arc::new(b), keep, Some(r))
                }
                other => {
                    let (b, keep) = other.restore(&now);
                    (b, keep, None)
                }
            };
            (Snapshot { audio: keep, markers: marks, mask }, (b, s.markers, s.mask, changed))
        };
        let step = if undo { self.history.undo_with(f) } else { self.history.redo_with(f) };
        let Some((b, m, k, changed)) = step else {
            return false;
        };
        let changed = changed.filter(|_| b.frames() == self.buf.frames() && b.num_channels() == self.buf.num_channels());
        self.buf = b;
        self.markers = m;
        self.channel_mask = k;
        self.after_change_in(changed);
        true
    }

    pub fn can_undo(&self) -> bool {
        self.history.can_undo()
    }

    pub fn can_redo(&self) -> bool {
        self.history.can_redo()
    }

    pub fn undo_label(&self) -> Option<&str> {
        self.history.undo_label()
    }

    pub fn redo_label(&self) -> Option<&str> {
        self.history.redo_label()
    }

    /// The undo steps, oldest first.
    pub fn history_labels(&self) -> Vec<String> {
        self.history.labels().map(str::to_owned).collect()
    }

    /// The redo steps, next one first.
    pub fn redo_labels(&self) -> Vec<String> {
        self.redo_labels.iter().rev().cloned().collect()
    }

    /// After a save: the file on disk matches.
    pub fn mark_saved(&mut self, path: PathBuf) {
        if let Some(n) = path.file_name() {
            self.name = n.to_string_lossy().into_owned();
        }
        self.path = Some(path);
        self.dirty = false;
    }
}

/// A copy of `b`, made side by side on a long file: copying a file of an
/// hour takes most of an edit's time otherwise (the new memory is the
/// slow part, and threads touch it in parallel).
fn copy_buffer(b: &AudioBuffer) -> AudioBuffer {
    const PARALLEL: usize = 4 << 20;
    if b.frames() < PARALLEL {
        return b.clone();
    }
    let threads = std::thread::available_parallelism().map_or(4, |n| n.get()).clamp(2, 8);
    let channels = b
        .channels
        .iter()
        .map(|src| {
            let mut v = vec![0.0f32; src.len()];
            let chunk = src.len().div_ceil(threads);
            std::thread::scope(|sc| {
                for (d, s) in v.chunks_mut(chunk).zip(src.chunks(chunk)) {
                    sc.spawn(move || d.copy_from_slice(s));
                }
            });
            v
        })
        .collect();
    AudioBuffer { rate: b.rate, channels }
}

#[cfg(test)]
mod tests {
    use super::*;

    /// 10 frames at 10 Hz (1 s), stereo, sample i = i (L) and -i (R).
    fn ramp() -> Doc {
        let mut b = AudioBuffer::new(10, 2, 10);
        for i in 0..10 {
            b.channels[0][i] = i as f32;
            b.channels[1][i] = -(i as f32);
        }
        Doc::new(None, b)
    }

    fn left(d: &Doc) -> Vec<f32> {
        d.buf().channels[0].clone()
    }

    #[test]
    fn selection_is_ordered_clamped_and_cleared_when_empty() {
        let mut d = ramp();
        d.set_selection(0.8, 0.2);
        assert_eq!(d.selection(), Some((0.2, 0.8)));
        d.set_selection(-1.0, 5.0);
        assert_eq!(d.selection(), Some((0.0, 1.0)));
        d.set_selection(0.5, 0.5);
        assert_eq!(d.selection(), None);
        assert_eq!(d.target(), Range::new(0, 10));
    }

    #[test]
    fn cut_removes_and_undo_redo_round_trip() {
        let mut d = ramp();
        d.set_selection(0.2, 0.5);
        let clip = d.cut().unwrap();
        assert_eq!(clip.channels[0], vec![2.0, 3.0, 4.0]);
        assert_eq!(left(&d), vec![0.0, 1.0, 5.0, 6.0, 7.0, 8.0, 9.0]);
        assert!((d.cursor() - 0.2).abs() < 1e-9);
        assert_eq!(d.selection(), None);
        assert!(d.dirty);
        assert_eq!(d.undo_label(), Some("Cut"));

        assert!(d.undo());
        assert_eq!(left(&d), (0..10).map(|i| i as f32).collect::<Vec<_>>());
        assert!(d.redo());
        assert_eq!(d.frames(), 7);
        assert!(!d.redo());
    }

    #[test]
    fn delete_needs_a_selection() {
        let mut d = ramp();
        assert!(!d.delete("Delete"));
        assert!(d.cut().is_none());
        assert!(!d.can_undo());
    }

    #[test]
    fn paste_inserts_at_cursor_and_selects_it() {
        let mut d = ramp();
        let mut clip = AudioBuffer::new(10, 2, 2);
        clip.channels[0].fill(42.0);
        d.set_cursor(0.3);
        assert!(d.paste(&clip));
        assert_eq!(&left(&d)[..6], &[0.0, 1.0, 2.0, 42.0, 42.0, 3.0]);
        assert_eq!(d.selection(), Some((0.3, 0.5)));
    }

    #[test]
    fn paste_replaces_the_selection() {
        let mut d = ramp();
        let clip = AudioBuffer::new(10, 2, 1);
        d.set_selection(0.0, 0.5);
        d.paste(&clip);
        assert_eq!(left(&d), vec![0.0, 5.0, 6.0, 7.0, 8.0, 9.0]);
    }

    #[test]
    fn paste_matches_channels_and_rate() {
        let mut d = ramp();
        // Mono at twice the rate: 4 frames -> about 2 frames, both channels.
        let clip = AudioBuffer::from_interleaved(20, 1, &[0.5; 4]);
        d.paste(&clip);
        assert_eq!(d.channels(), 2);
        assert_eq!(d.frames(), 12);
    }

    #[test]
    fn crop_keeps_the_selection() {
        let mut d = ramp();
        d.set_selection(0.3, 0.6);
        assert!(d.crop());
        assert_eq!(left(&d), vec![3.0, 4.0, 5.0]);
        assert_eq!(d.selection(), None);
        assert_eq!(d.cursor(), 0.0);
    }

    #[test]
    fn silence_keeps_the_length() {
        let mut d = ramp();
        d.set_selection(0.1, 0.3);
        d.silence();
        assert_eq!(&left(&d)[..4], &[0.0, 0.0, 0.0, 3.0]);
        assert_eq!(d.frames(), 10);
        assert_eq!(d.selection(), Some((0.1, 0.3)));
    }

    #[test]
    fn insert_silence_at_cursor() {
        let mut d = ramp();
        d.set_cursor(0.5);
        assert!(d.insert_silence(0.3));
        assert_eq!(d.frames(), 13);
        assert_eq!(&left(&d)[4..9], &[4.0, 0.0, 0.0, 0.0, 5.0]);
        assert_eq!(d.selection(), Some((0.5, 0.8)));
    }

    #[test]
    fn edits_clamp_cursor_and_selection_and_bump_version() {
        let mut d = ramp();
        let v = d.version();
        d.set_cursor(0.9);
        d.set_selection(0.0, 0.8);
        d.crop();
        assert!(d.cursor() <= d.duration());
        assert!(d.version() > v);
        d.undo();
        d.set_cursor(1.0);
        d.set_selection(0.6, 1.0);
        d.undo(); // nothing left; state unchanged
        assert_eq!(d.selection(), Some((0.6, 1.0)));
    }

    #[test]
    fn min_max_reads_the_pyramid() {
        let d = ramp();
        assert_eq!(d.min_max(0, 0, 10), (0.0, 9.0));
        assert_eq!(d.min_max(1, 2, 4), (-3.0, -2.0));
        assert_eq!(d.min_max(5, 0, 10), (0.0, 0.0));
    }

    #[test]
    fn history_labels_in_order() {
        let mut d = ramp();
        d.set_selection(0.0, 0.1);
        d.silence();
        d.insert_silence(0.1);
        assert_eq!(d.history_labels(), vec!["Silence", "Insert Silence"]);
        d.undo();
        d.undo();
        assert_eq!(d.redo_labels(), vec!["Silence", "Insert Silence"]);
        d.redo();
        assert_eq!(d.history_labels(), vec!["Silence"]);
        assert_eq!(d.redo_labels(), vec!["Insert Silence"]);
        d.set_selection(0.0, 0.1);
        d.silence();
        assert!(d.redo_labels().is_empty());
        d.mark_saved("x.wav".into());
        assert!(!d.dirty);
    }

    fn marker(name: &str, time: f64, length: f64) -> Marker {
        Marker {
            name: name.into(),
            time,
            length,
            kind: Default::default(),
            ext_id: None,
        }
    }

    #[test]
    fn markers_move_with_the_audio_and_come_back_on_undo() {
        let mut d = ramp();
        d.set_file_markers(vec![marker("b", 0.8, 0.0), marker("a", 0.1, 0.0), marker("in", 0.3, 0.0)]);
        assert_eq!(d.markers()[0].name, "a");
        d.set_selection(0.2, 0.5);
        d.delete("Delete");
        let names: Vec<_> = d.markers().iter().map(|m| (m.name.as_str(), m.time)).collect();
        assert_eq!(names.len(), 2, "the one inside went: {names:?}");
        assert!((d.markers()[1].time - 0.5).abs() < 1e-9);
        d.undo();
        assert_eq!(d.markers().len(), 3);
        // Inserting before a marker pushes it later.
        d.set_cursor(0.0);
        d.insert_silence(0.2);
        assert!((d.markers()[0].time - 0.3).abs() < 1e-9);
    }

    #[test]
    fn editing_markers_is_an_undoable_unsaved_change() {
        let mut d = ramp();
        assert!(!d.edit_markers("Nothing", |_| {}));
        assert!(d.edit_markers("Add marker", |ms| ms.push(marker("m", 0.4, 0.0))));
        assert!(d.dirty);
        assert_eq!(d.undo_label(), Some("Add marker"));
        d.undo();
        assert!(d.markers().is_empty());
        d.redo();
        assert_eq!(d.markers().len(), 1);
    }

    #[test]
    fn crop_keeps_the_markers_inside_from_the_new_start() {
        let mut d = ramp();
        d.set_file_markers(vec![marker("x", 0.1, 0.0), marker("y", 0.5, 0.0)]);
        d.set_selection(0.3, 0.8);
        d.crop();
        assert_eq!(d.markers().len(), 1);
        assert!((d.markers()[0].time - 0.2).abs() < 1e-9);
    }

    #[test]
    fn edits_pass_by_channels_switched_off() {
        let mut d = ramp();
        d.chans = d.chans.toggle(1); // right off
        d.set_selection(0.2, 0.5);
        let clip = d.copy();
        assert_eq!(clip.num_channels(), 1);
        d.delete("Delete");
        assert_eq!(d.frames(), 10, "the length stays");
        assert_eq!(&left(&d)[1..6], &[1.0, 0.0, 0.0, 0.0, 5.0]);
        assert_eq!(d.buf().channels[1][3], -3.0);
        assert_eq!(d.undo_label(), Some("Delete (L)"));
        // Paste over the left only.
        d.set_cursor(0.0);
        d.clear_selection();
        d.paste(&clip);
        assert_eq!(&left(&d)[..3], &[2.0, 3.0, 4.0]);
        assert_eq!(d.buf().channels[1][0], 0.0);
        // Playback hears the right channel silent.
        assert!(d.audible().channels[1].iter().all(|v| *v == 0.0));
        assert_eq!(d.buf().channels[1][1], -1.0);
    }

    #[test]
    fn processed_audio_replaces_the_selection() {
        let mut d = ramp();
        d.set_file_markers(vec![marker("after", 0.8, 0.0)]);
        d.set_selection(0.2, 0.5);
        // Three frames become two (as a speed-up would make them).
        let out = AudioBuffer::new(10, 2, 2);
        assert!(d.replace_target("Speed", out));
        assert_eq!(d.frames(), 9);
        let (a, b) = d.selection().unwrap();
        assert!((a - 0.2).abs() < 1e-9 && (b - 0.4).abs() < 1e-9);
        assert!((d.markers()[0].time - 0.7).abs() < 1e-9);
        assert_eq!(d.undo_label(), Some("Speed"));
    }

    #[test]
    fn generated_audio_replaces_inserts_or_overlaps() {
        let tone = AudioBuffer::from_interleaved(10, 1, &[0.5; 3]);
        let mut d = ramp();
        d.set_cursor(0.2);
        assert!(d.place_generated("Generate", &tone, Place::Insert, &[]));
        assert_eq!(d.frames(), 13);
        assert_eq!(&left(&d)[1..6], &[1.0, 0.5, 0.5, 0.5, 2.0]);
        assert_eq!(d.selection(), Some((0.2, 0.5)));
        // Replace the selection, right channel left alone.
        let mut d = ramp();
        d.set_selection(0.0, 0.5);
        d.place_generated("Generate", &tone, Place::Replace, &[true, false]);
        assert_eq!(d.frames(), 8);
        assert_eq!(&left(&d)[..4], &[0.5, 0.5, 0.5, 5.0]);
        assert_eq!(&d.buf().channels[1][..4], &[0.0, -1.0, -2.0, -5.0]);
        // Overlap mixes in (clamped) and grows past the end.
        let mut d = ramp();
        d.set_cursor(0.9);
        d.place_generated("Generate", &tone, Place::Overlap, &[]);
        assert_eq!(d.frames(), 12);
        assert_eq!(left(&d)[9], 1.0, "9.5 clamped to full scale");
        assert_eq!(left(&d)[11], 0.5);
    }

    #[test]
    fn a_same_length_effect_lands_in_part_and_steps_back_exactly() {
        // Long enough for the parallel copy and the partial pyramid.
        let n = 5_000_000;
        let mut b = AudioBuffer::new(48_000, 2, n);
        for (k, c) in b.channels.iter_mut().enumerate() {
            for (i, v) in c.iter_mut().enumerate() {
                *v = ((i * (7 + k)) % 1000) as f32 / 2000.0;
            }
        }
        let mut d = Doc::new(None, b);
        let orig = d.buf().clone();
        let peaks_of = |d: &Doc| -> Vec<(f32, f32)> {
            (0..2).flat_map(|ch| [(0, n), (1_000_000, 1_200_000), (1_099_000, 1_101_000)].map(|(a, b)| d.min_max(ch, a, b))).collect()
        };
        // An effect over a part, the right channel switched off.
        d.chans = d.chans.toggle(1);
        let r = Range::new(1_050_000, 1_100_000);
        let mut out = d.buf().slice(r);
        for c in &mut out.channels {
            for v in c.iter_mut() {
                *v = 0.9;
            }
        }
        assert!(d.land_fx("Test", r, out));
        assert!(d.undo_label().unwrap().starts_with("Test"));
        assert!(d.buf().channels[0][r.start..r.end].iter().all(|v| *v == 0.9));
        assert_eq!(d.buf().channels[1], orig.channels[1], "the channel switched off kept its audio");
        assert_eq!(d.buf().channels[0][..r.start], orig.channels[0][..r.start]);
        assert!(d.history_bytes() < 2 * 4 * 60_000, "only the part kept: {}", d.history_bytes());
        // The pyramid, updated in part, reads as a fresh one would.
        assert_eq!(peaks_of(&d), peaks_of(&Doc::new(None, (**d.buf()).clone())));
        let edited = d.buf().clone();
        d.undo();
        assert_eq!(d.buf().channels, orig.channels);
        assert_eq!(peaks_of(&d), peaks_of(&Doc::new(None, (*orig).clone())));
        d.redo();
        assert_eq!(d.buf().channels, edited.channels);
        // The whole file: the old audio kept whole for undo.
        d.chans = d.chans.toggle(1);
        let all = Range::new(0, n);
        let mut out = d.buf().slice(all);
        out.channels[0][7] = -1.0;
        assert!(d.land_fx("All", all, out));
        assert_eq!(d.buf().channels[0][7], -1.0);
        d.undo();
        assert_eq!(d.buf().channels, edited.channels);
    }

    #[test]
    fn undo_keeps_only_the_part_an_edit_changed() {
        // A long stereo file (over the size kept whole) with a short edit.
        let n = 1_000_000;
        let mut b = AudioBuffer::new(48_000, 2, n);
        for (i, v) in b.channels[0].iter_mut().enumerate() {
            *v = (i % 100) as f32 / 100.0;
        }
        let mut d = Doc::new(None, b);
        let orig = d.buf().clone();
        d.set_selection(1.0, 1.1);
        assert!(d.silence());
        assert!(d.history_bytes() < 2 * 4 * 10_000, "{}", d.history_bytes());
        d.undo();
        assert_eq!(d.buf().channels, orig.channels);
        d.redo();
        assert!(d.buf().channels[0][50_000..52_000].iter().all(|v| *v == 0.0));
        // Over the budget the oldest steps go, the newest stays.
        d.select_all();
        d.silence();
        d.trim_history_to(1);
        assert!(d.can_undo());
        d.undo();
        assert!(!d.can_undo());
    }

    #[test]
    fn an_effect_on_a_spectral_selection_reaches_only_inside_it() {
        use crate::spec_sel::{hz_to_u, SPoint};
        let rate = 48_000u32;
        let n = 96_000;
        let mut buf = AudioBuffer::new(rate, 2, n);
        for ch in &mut buf.channels {
            for (i, v) in ch.iter_mut().enumerate() {
                let t = i as f64 / rate as f64;
                *v = (0.3 * (std::f64::consts::TAU * 1000.0 * t).sin()
                    + 0.3 * (std::f64::consts::TAU * 7000.0 * t).sin()) as f32;
            }
        }
        let level = |x: &[f32], hz: f64| {
            let (mut s, mut c) = (0.0, 0.0);
            for (i, &v) in x.iter().enumerate().take(50_000).skip(46_000) {
                let ph = std::f64::consts::TAU * hz * i as f64 / 48_000.0;
                s += v as f64 * ph.sin();
                c += v as f64 * ph.cos();
            }
            2.0 * f64::hypot(s, c) / 4000.0
        };
        let mut d = Doc::new(None, buf);
        d.spec_sel.push(Region::Box {
            a: SPoint { t: 0.8, u: hz_to_u(700.0) },
            b: SPoint { t: 1.2, u: hz_to_u(1400.0) },
        });
        let fft = d.edit_fft;
        let r = d.fx_target();
        assert_eq!((r.start, r.end), (38_400 - fft, 57_600 + fft));
        let before = d.buf().clone();
        // An "effect" that silences everything it is given.
        assert!(d.land_fx("Silence", r, AudioBuffer::new(rate, 2, r.len())));
        for (x, b) in d.buf().channels.iter().zip(&before.channels) {
            assert!(level(x, 1000.0) < 0.003);
            assert!((level(x, 7000.0) - 0.3).abs() < 0.003);
            assert_eq!(&x[..30_000], &b[..30_000]);
        }
        // Through replace_target too (the whole file processed).
        d.undo();
        let mut half = (**d.buf()).clone();
        half.channels.iter_mut().flatten().for_each(|v| *v *= 0.5);
        assert!(d.replace_target("Amplify", half));
        assert!((level(&d.buf().channels[0], 1000.0) - 0.15).abs() < 0.003);
        assert!((level(&d.buf().channels[0], 7000.0) - 0.3).abs() < 0.003);
        // One that changes the length can't keep to the shapes.
        assert!(!d.land_fx("Longer", r, AudioBuffer::new(rate, 2, r.len() + 10)));
        // A hidden spectrum: the usual target.
        d.spectral = false;
        assert_eq!(d.fx_target(), d.target());
    }
}
