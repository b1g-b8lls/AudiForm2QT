// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.
// Adapted from AudiForm 2's app/src/multitrack.rs (clip drags, trims,
// fades, gain, snapping), app/src/clip_ops.rs (the clip selection, copy,
// cut, paste, duplicate, group moves) and app/src/state.rs (session undo,
// split at playhead, tracks), © The Audiform2 contributors,
// GPL-3.0-or-later.

//! The Multitrack's document: a session (af2_core's tracks of clips on a
//! timeline), its undo history, the time selection and cursor, the clip
//! selection, and the pointer gestures that edit it. No UI: the frontend
//! turns pointer positions into seconds and track rows and calls in.
//!
//! Every edit is one undo step holding the whole session as it was
//! (sessions are small: audio lives in the media files). Mixer moves are
//! "live": the caller sends them to the playing mix itself and the step
//! is recorded when the gesture ends.

use std::path::PathBuf;

use af2_core::session::{MediaItem, Send};
use af2_core::{Clip, ClipId, History, Marker, MediaId, Session, TrackId, TrackKind};

use crate::overlap;

/// Clips copied with Copy or Cut: each with its track's place below the
/// topmost copied track, and its start after the earliest.
#[derive(Clone, Debug, Default, PartialEq)]
pub struct ClipBoard {
    pub items: Vec<(usize, f64, Clip)>,
    /// MIDI clips copied with them, the same way (start in seconds).
    pub midi: Vec<(usize, f64, af2_core::midi::MidiClip)>,
}

#[derive(Debug, Clone)]
pub(crate) enum DragKind {
    Move { clip: ClipId, grab: f64 },
    /// `others`: the rest of the selection, trimmed at the same edge by
    /// the same amount.
    Trim { clip: ClipId, left: bool, others: Vec<ClipId> },
    Fade { clip: ClipId, fade_in: bool, skew0: f32, partner: Option<ClipId> },
    Gain { clip: ClipId, db0: f32 },
    /// Several clips together: each (id, track index, start) as the drag
    /// began; `grab` from the first one's start.
    Group { grab: f64, orig: Vec<(ClipId, usize, f64)>, copies: bool },
    /// Mixer controls, track heights: changes the caller makes directly.
    Live,
    /// A MIDI clip: grabbed this many beats after its start.
    MidiMove { clip: ClipId, grab: f64 },
    /// A MIDI clip's end.
    MidiTrim { clip: ClipId, left: bool },
    /// Notes of a MIDI clip, from how they were when the gesture began.
    Notes { clip: ClipId, orig: Vec<af2_core::midi::MidiNote> },
}

#[derive(Debug, Clone)]
pub(crate) struct Drag {
    pub(crate) kind: DragKind,
    pub(crate) before: Session,
    pub(crate) tucked: Vec<ClipId>,
    pub(crate) snap: Option<f64>,
}

/// Where snapping looks: within `tol` seconds of an edge (clips, the
/// cursor, markers; with `objects`, upstream's Snap to Clips, Markers and
/// Playhead), else (with `ruler_step`) the nearest ruler mark within `tol`.
#[derive(Debug, Clone, Copy, Default)]
pub struct Snap {
    pub tol: f64,
    pub ruler_step: Option<f64>,
    pub objects: bool,
}

/// A number no other session open in any run is likely to have.
fn new_key() -> u64 {
    use std::sync::atomic::{AtomicU64, Ordering};
    static N: AtomicU64 = AtomicU64::new(0);
    let t = std::time::SystemTime::now()
        .duration_since(std::time::UNIX_EPOCH)
        .map_or(0, |d| d.as_nanos() as u64);
    t ^ (std::process::id() as u64) << 40 ^ N.fetch_add(1, Ordering::Relaxed)
}

pub struct Project {
    pub session: Session,
    /// The `.audfrm` document as read, for lossless saving back.
    pub base: Option<serde_json::Value>,
    pub path: Option<PathBuf>,
    /// This session's own number while open (its recovery copy's name).
    pub key: u64,
    history: History<Session>,
    redo_labels: Vec<String>,
    pub dirty: bool,
    version: u64,
    sel: Option<(f64, f64)>,
    cursor: f64,
    /// The selected clips, the one clicked last first.
    selected: Vec<ClipId>,
    pub selected_track: Option<TrackId>,
    pub(crate) drag: Option<Drag>,
    /// Tracks unfolded into their layers (a view setting).
    pub layers: crate::layers::LayersUi,
    /// The layer band under the pointer in a drag over an unfolded track
    /// (set by [`Project::drag_move_layer`]).
    drag_layer: Option<usize>,
    /// A partial overlap made by a move or trim becomes a crossfade.
    pub auto_crossfade: bool,
    /// The two halves of a crossfade bend together.
    pub link_crossfades: bool,
}

impl Project {
    pub fn new(session: Session) -> Project {
        Project {
            session,
            base: None,
            path: None,
            key: new_key(),
            history: History::new(200),
            redo_labels: Vec::new(),
            dirty: false,
            version: 1,
            sel: None,
            cursor: 0.0,
            selected: Vec::new(),
            selected_track: None,
            drag: None,
            layers: Default::default(),
            drag_layer: None,
            auto_crossfade: true,
            link_crossfades: true,
        }
    }

    /// Bumps on every change of the session (for caches and the mix).
    pub fn version(&self) -> u64 {
        self.version
    }

    pub fn duration(&self) -> f64 {
        self.session.duration()
    }

    /// Records `before` as one undo step named `label`.
    pub fn commit(&mut self, label: &str, before: Session) {
        if before == self.session {
            return;
        }
        self.history.push(label, before);
        self.redo_labels.clear();
        self.changed();
    }

    /// The session changed (live, before a step is recorded).
    pub fn changed(&mut self) {
        self.dirty = true;
        self.version += 1;
        self.tidy_selection();
    }

    /// Runs `f` on the session as one undo step; false if nothing changed.
    pub fn edit(&mut self, label: &str, f: impl FnOnce(&mut Session)) -> bool {
        let before = self.session.clone();
        f(&mut self.session);
        let changed = before != self.session;
        self.commit(label, before);
        changed
    }

    fn tidy_selection(&mut self) {
        let s = &self.session;
        self.selected.retain(|&id| s.find_clip(id).is_some() || s.find_midi(id).is_some());
        if self.selected_track.is_some_and(|t| s.track_index(t).is_none()) {
            self.selected_track = None;
        }
        let d = self.duration();
        if let Some((a, b)) = self.sel {
            if a >= d.max(b) {
                self.sel = None;
            }
        }
    }

    // --- Undo ---------------------------------------------------------------

    pub fn undo(&mut self) -> bool {
        let label = self.history.undo_label().map(str::to_owned);
        match self.history.undo(self.session.clone()) {
            Some(s) => {
                self.redo_labels.extend(label);
                self.session = s;
                self.changed();
                true
            }
            None => false,
        }
    }

    pub fn redo(&mut self) -> bool {
        match self.history.redo(self.session.clone()) {
            Some(s) => {
                self.redo_labels.pop();
                self.session = s;
                self.changed();
                true
            }
            None => false,
        }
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

    pub fn history_labels(&self) -> Vec<String> {
        self.history.labels().map(str::to_owned).collect()
    }

    pub fn redo_labels(&self) -> Vec<String> {
        self.redo_labels.iter().rev().cloned().collect()
    }

    // --- Cursor, time selection ------------------------------------------------

    pub fn cursor(&self) -> f64 {
        self.cursor
    }

    pub fn set_cursor(&mut self, t: f64) {
        self.cursor = t.max(0.0);
    }

    pub fn selection(&self) -> Option<(f64, f64)> {
        self.sel
    }

    pub fn set_selection(&mut self, a: f64, b: f64) {
        let (a, b) = (a.min(b).max(0.0), a.max(b).max(0.0));
        self.sel = (b - a >= 1e-6).then_some((a, b));
    }

    pub fn clear_selection(&mut self) {
        self.sel = None;
    }

    // --- Clip selection ---------------------------------------------------------

    /// The selected clips, the one clicked last first.
    pub fn selected(&self) -> &[ClipId] {
        &self.selected
    }

    pub fn is_selected(&self, id: ClipId) -> bool {
        self.selected.contains(&id)
    }

    /// Selects one clip (and its track), or none.
    pub fn select(&mut self, id: Option<ClipId>) {
        self.selected = id.into_iter().collect();
        if let Some((ti, _)) = id.and_then(|c| self.session.find_clip(c).or_else(|| self.session.find_midi(c))) {
            self.selected_track = Some(self.session.tracks[ti].id);
        }
    }

    /// Ctrl+click: adds a clip to the selection, or takes it away.
    pub fn toggle(&mut self, id: ClipId) {
        if let Some(i) = self.selected.iter().position(|&x| x == id) {
            self.selected.remove(i);
        } else {
            self.selected.insert(0, id);
            if let Some((ti, _)) = self.session.find_clip(id) {
                self.selected_track = Some(self.session.tracks[ti].id);
            }
        }
    }

    /// The topmost clip on track `ti` at time `t` (a later clip lies on
    /// top of the ones under it).
    pub fn clip_at(&self, ti: usize, t: f64) -> Option<ClipId> {
        let tr = self.session.tracks.get(ti)?;
        tr.clips
            .iter()
            .rev()
            .find(|c| t >= c.start && t < c.end())
            .map(|c| c.id)
            .or_else(|| self.midi_clip_at(ti, t))
    }

    pub fn clip(&self, id: ClipId) -> Option<&Clip> {
        let (ti, ci) = self.session.find_clip(id)?;
        Some(&self.session.tracks[ti].clips[ci])
    }

    fn clip_mut(&mut self, id: ClipId) -> Option<&mut Clip> {
        let (ti, ci) = self.session.find_clip(id)?;
        Some(&mut self.session.tracks[ti].clips[ci])
    }

    // --- Gestures --------------------------------------------------------------

    /// Where the last drag move snapped to (to draw a line there).
    pub fn snap_line(&self) -> Option<f64> {
        self.drag.as_ref().and_then(|d| d.snap)
    }

    pub fn dragging(&self) -> bool {
        self.drag.is_some()
    }

    pub(crate) fn start_drag(&mut self, kind: DragKind) {
        self.drag = Some(Drag {
            kind,
            before: self.session.clone(),
            tucked: Vec::new(),
            snap: None,
        });
    }

    /// Starts moving `clip`, grabbed at time `t`. Several clips selected
    /// (or `copy`, Alt) move together; with `copy` the originals stay and
    /// copies move. False when the clip is position-locked.
    pub fn begin_move(&mut self, clip: ClipId, t: f64, copy: bool) -> bool {
        if self.session.find_midi(clip).is_some() {
            return self.begin_midi_move(clip, t);
        }
        let Some(c) = self.clip(clip).cloned() else {
            return false;
        };
        if !self.is_selected(clip) {
            self.select(Some(clip));
        }
        if self.selected.len() > 1 || copy {
            return self.begin_group(clip, t, copy);
        }
        if c.props.locked {
            return false;
        }
        let (ti, _) = self.session.find_clip(clip).unwrap();
        self.start_drag(DragKind::Move { clip, grab: t - c.start });
        let tucked = overlap::tucked_under(&self.session.tracks[ti].clips, clip);
        if let Some(d) = &mut self.drag {
            d.tucked = tucked;
        }
        true
    }

    fn begin_group(&mut self, first: ClipId, t: f64, copies: bool) -> bool {
        let mut ids: Vec<ClipId> = vec![first];
        ids.extend(self.selected.iter().copied().filter(|&x| x != first));
        let before = self.session.clone();
        let mut orig = Vec::new();
        for id in ids {
            let Some((ti, ci)) = self.session.find_clip(id) else {
                continue;
            };
            let c = self.session.tracks[ti].clips[ci].clone();
            if c.props.locked && !copies {
                continue;
            }
            let id = if copies {
                // The copies move; the originals stay where they were.
                let mut k = c.clone();
                k.id = self.session.alloc_id();
                k.ext_id = None;
                self.session.tracks[ti].clips.push(k.clone());
                k.id
            } else {
                id
            };
            orig.push((id, ti, c.start));
        }
        if orig.is_empty() {
            return false;
        }
        let grab = t - orig[0].2;
        if copies {
            self.selected = orig.iter().map(|o| o.0).collect();
        }
        self.drag = Some(Drag {
            kind: DragKind::Group { grab, orig, copies },
            before,
            tucked: Vec::new(),
            snap: None,
        });
        true
    }

    /// Edges a moving clip snaps to: zero, the cursor, the markers and
    /// every clip edge but those of `moving`.
    fn snap_edges(&self, moving: &[ClipId]) -> Vec<f64> {
        let mut e = vec![0.0, self.cursor];
        e.extend(self.session.markers.iter().map(|m| m.time));
        for tr in &self.session.tracks {
            for c in tr.clips.iter().filter(|c| !moving.contains(&c.id)) {
                e.push(c.start);
                e.push(c.end());
            }
        }
        e
    }

    /// `t` snapped to the nearest edge within the tolerance, else to a
    /// ruler mark; None when nothing is near.
    pub fn snap_time(t: f64, edges: &[f64], snap: Snap) -> Option<f64> {
        let edges = if snap.objects { edges } else { &[] };
        let near = edges
            .iter()
            .copied()
            .filter(|e| (e - t).abs() < snap.tol)
            .min_by(|a, b| (a - t).abs().total_cmp(&(b - t).abs()));
        if near.is_some() {
            return near;
        }
        let step = snap.ruler_step.filter(|s| *s > 0.0)?;
        let m = (t / step).round() * step;
        ((m - t).abs() <= snap.tol && (m - t).abs() > 1e-12).then_some(m)
    }

    /// A start for a `len`-long span near `start`: whichever of its ends
    /// is nearer an edge snaps. Returns the start and the snap line.
    fn snap_span(start: f64, len: f64, edges: &[f64], snap: Snap) -> (f64, Option<f64>) {
        let a = Self::snap_time(start, edges, snap);
        let b = Self::snap_time(start + len, edges, snap);
        match (a, b) {
            (Some(x), Some(y)) if (x - start).abs() <= (y - start - len).abs() => (x, Some(x)),
            (_, Some(y)) => (y - len, Some(y)),
            (Some(x), None) => (x, Some(x)),
            (None, None) => (start, None),
        }
    }

    /// The pointer moved to time `t` over track row `row` (None: not over
    /// a track; past the last row for a group: new tracks).
    pub fn drag_move(&mut self, t: f64, row: Option<usize>, snap: Snap) {
        let Some(drag) = self.drag.clone() else { return };
        match drag.kind {
            DragKind::MidiMove { clip, grab } => self.drag_midi_move(clip, grab, t, row),
            DragKind::Move { clip, grab } => {
                let Some((ti, ci)) = self.session.find_clip(clip) else { return };
                let len = self.session.tracks[ti].clips[ci].length;
                let edges = self.snap_edges(&[clip]);
                let (start, line) = Self::snap_span((t - grab).max(0.0), len, &edges, snap);
                self.session.tracks[ti].clips[ci].start = start.max(0.0);
                let n = self.session.tracks.len();
                if let Some(to) = row.filter(|&to| to != ti && to < n && self.takes_audio(to)) {
                    let c = self.session.tracks[ti].clips.remove(ci);
                    self.session.tracks[to].clips.push(c);
                    self.selected_track = Some(self.session.tracks[to].id);
                }
                let mut tucked = drag.tucked.clone();
                if let Some((ti, _)) = self.session.find_clip(clip) {
                    if let Some(to) = self.drag_layer.filter(|_| self.layers.unfolded(&self.session, ti)) {
                        // Unfolded: the band under the pointer is the
                        // layer it goes to (upstream's layers.rs).
                        crate::layers::move_to_layer(&mut self.session.tracks[ti].clips, clip, to);
                    } else {
                        let clips = &mut self.session.tracks[ti].clips;
                        overlap::prune_tucked(clips, clip, &mut tucked);
                        overlap::restack(clips, clip, &tucked);
                    }
                }
                if self.auto_crossfade {
                    overlap::auto_crossfade_drag(&mut self.session, &drag.before, clip);
                }
                if let Some(d) = &mut self.drag {
                    d.tucked = tucked;
                    d.snap = line;
                }
                self.version += 1;
            }
            DragKind::Group { grab, ref orig, .. } => {
                let ids: Vec<ClipId> = orig.iter().map(|o| o.0).collect();
                let first_len = self.clip(ids[0]).map_or(0.0, |c| c.length);
                let edges = self.snap_edges(&ids);
                let (mut start, line) = Self::snap_span((t - grab).max(0.0), first_len, &edges, snap);
                // The earliest clip stops at zero; the rest keep their spacing.
                let earliest = orig.iter().map(|o| o.2).fold(f64::MAX, f64::min);
                let mut dt = start - orig[0].2;
                if earliest + dt < 0.0 {
                    dt = -earliest;
                    start = orig[0].2 + dt;
                }
                let _ = start;
                let first_row = orig[0].1;
                let shift = row.map_or(0, |r| r as i64 - first_row as i64);
                // Rows past the last track get new tracks.
                let lowest = orig.iter().map(|o| o.1 as i64 + shift).max().unwrap_or(0);
                while (self.session.tracks.len() as i64) <= lowest {
                    self.session.add_track();
                }
                for &(id, ti, s0) in orig {
                    let to = (ti as i64 + shift).max(0) as usize;
                    let to = if self.takes_audio(to) { to } else { ti };
                    let Some((cur, ci)) = self.session.find_clip(id) else { continue };
                    let mut c = self.session.tracks[cur].clips.remove(ci);
                    c.start = (s0 + dt).max(0.0);
                    self.session.tracks[to].clips.push(c);
                }
                if let Some(d) = &mut self.drag {
                    d.snap = line;
                }
                self.version += 1;
            }
            _ => {}
        }
    }

    /// [`Project::drag_move`] with the layer band under the pointer, for a
    /// drag over an unfolded track (None elsewhere).
    pub fn drag_move_layer(&mut self, t: f64, row: Option<usize>, layer: Option<usize>, snap: Snap) {
        self.drag_layer = layer;
        self.drag_move(t, row, snap);
        self.drag_layer = None;
    }

    /// Whether a clip move is being dragged (playback keeps the clips
    /// where they were until they are dropped).
    pub fn moving_clips(&self) -> bool {
        matches!(
            self.drag.as_ref().map(|d| &d.kind),
            Some(DragKind::Move { .. } | DragKind::Group { .. } | DragKind::MidiMove { .. })
        )
    }

    /// Whether notes are being dragged in the Piano Roll.
    pub fn dragging_notes(&self) -> bool {
        matches!(self.drag.as_ref().map(|d| &d.kind), Some(DragKind::Notes { .. }))
    }

    /// Unfolds track `ti` into its layers, or folds it back (a view
    /// change: nothing to undo).
    pub fn toggle_layers(&mut self, ti: usize) {
        self.layers.toggle(&mut self.session, ti);
        self.version += 1;
    }

    /// Selects `ids` (the Move tool's box), the first one's track too.
    pub fn select_many(&mut self, ids: Vec<ClipId>) {
        if let Some((ti, _)) = ids
            .first()
            .and_then(|&c| self.session.find_clip(c).or_else(|| self.session.find_midi(c)))
        {
            self.selected_track = Some(self.session.tracks[ti].id);
        }
        self.selected = ids;
    }

    /// A double-clicked handle back to how a new clip has it (upstream's
    /// multitrack.rs reset_handle): `which` 0 the fade in, 1 the fade out
    /// (each with its curve), 2 the gain to 0 dB. One undo step, and none
    /// when there is nothing to reset.
    pub fn reset_handle(&mut self, clip: ClipId, which: u8) -> bool {
        let Some(c) = self.clip(clip) else {
            return false;
        };
        let (label, changed) = match which {
            0 => ("Fade", c.fade_in > 0.0 || c.props.fade_in_skew != 0.0 || c.props.fade_in_bell),
            1 => ("Fade", c.fade_out > 0.0 || c.props.fade_out_skew != 0.0 || c.props.fade_out_bell),
            2 => ("Clip gain", c.gain_db != 0.0),
            _ => return false,
        };
        if !changed {
            return false;
        }
        self.edit(label, |s| {
            let Some((ti, ci)) = s.find_clip(clip) else { return };
            let c = &mut s.tracks[ti].clips[ci];
            match which {
                0 => {
                    c.fade_in = 0.0;
                    c.props.fade_in_skew = 0.0;
                    c.props.fade_in_bell = false;
                }
                1 => {
                    c.fade_out = 0.0;
                    c.props.fade_out_skew = 0.0;
                    c.props.fade_out_bell = false;
                }
                _ => c.gain_db = 0.0,
            }
        })
    }

    fn takes_audio(&self, ti: usize) -> bool {
        self.session.tracks.get(ti).is_some_and(|t| t.kind == TrackKind::Audio)
    }

    /// Starts trimming the clip's left or right end. False when locked.
    pub fn begin_trim(&mut self, clip: ClipId, left: bool) -> bool {
        if self.session.find_midi(clip).is_some() {
            self.select(Some(clip));
            self.start_drag(DragKind::MidiTrim { clip, left });
            return true;
        }
        match self.clip(clip) {
            Some(c) if !c.props.locked => {}
            _ => return false,
        }
        // Grabbed among several selected clips: their same edge moves with
        // it (locked and MIDI clips stay as they are).
        let others: Vec<ClipId> = if self.selected.len() > 1 && self.selected.contains(&clip) {
            self.selected
                .iter()
                .copied()
                .filter(|&id| id != clip && self.clip(id).is_some_and(|c| !c.props.locked))
                .collect()
        } else {
            self.select(Some(clip));
            Vec::new()
        };
        self.start_drag(DragKind::Trim { clip, left, others });
        true
    }

    /// The trimmed end follows time `t`, kept within the clip's source.
    pub fn drag_trim(&mut self, t: f64, snap: Snap) {
        let Some(drag) = self.drag.clone() else { return };
        if let DragKind::MidiTrim { clip, left } = drag.kind {
            self.drag_midi_trim(clip, left, t);
            return;
        }
        let DragKind::Trim { clip, left, others } = drag.kind else { return };
        let mut fixed = others.clone();
        fixed.push(clip);
        let edges = self.snap_edges(&fixed);
        let (t, line) = match Self::snap_time(t, &edges, snap) {
            Some(x) => (x, Some(x)),
            None => (t, None),
        };
        // How far the grabbed edge moved from where it began: the others'
        // edges move as far (each within its own audio).
        let edge0 = |id: ClipId| {
            drag.before
                .find_clip(id)
                .map(|(ti, ci)| {
                    let c = &drag.before.tracks[ti].clips[ci];
                    if left { c.start } else { c.end() }
                })
        };
        let Some(e0) = edge0(clip) else { return };
        self.trim_clip_to(clip, left, t);
        for &id in &others {
            if let Some(e) = edge0(id) {
                self.trim_clip_to(id, left, e + (t - e0));
            }
        }
        if self.auto_crossfade {
            for &id in &fixed {
                overlap::auto_crossfade_drag(&mut self.session, &drag.before, id);
            }
        }
        if let Some(d) = &mut self.drag {
            d.snap = line;
        }
        self.version += 1;
    }

    /// One clip's start (`left`) or end to time `t`, kept within its
    /// source audio and at least 10 ms long.
    fn trim_clip_to(&mut self, clip: ClipId, left: bool, t: f64) {
        let Some((ti, ci)) = self.session.find_clip(clip) else { return };
        let media_len = {
            let m = self.session.tracks[ti].clips[ci].media;
            self.session
                .media(m)
                .map_or(f64::MAX, |m| if m.duration > 0.0 { m.duration } else { f64::MAX })
        };
        let c = &mut self.session.tracks[ti].clips[ci];
        let ratio = c.props.stretch.applied_ratio();
        let rev = c.props.reversed;
        // Source room before the clip's audio and after it, in timeline
        // seconds.
        let before_room = c.offset * ratio;
        let after_room = (media_len - c.offset - c.length / ratio).max(0.0) * ratio;
        let (room_l, room_r) = if rev {
            (after_room, before_room)
        } else {
            (before_room, after_room)
        };
        if left {
            let end = c.end();
            let new_start = t.clamp(c.start - room_l, end - 0.01).max(0.0);
            let d = new_start - c.start;
            c.start = new_start;
            c.length -= d;
            c.shift_lanes(-d);
            if !rev {
                c.offset = (c.offset + d / ratio).max(0.0);
            }
        } else {
            let new_len = (t - c.start).clamp(0.01, c.length + room_r);
            let d = c.length - new_len;
            c.length = new_len;
            if rev {
                c.offset = (c.offset + d / ratio).max(0.0);
            }
        }
        c.fade_in = c.fade_in.min(c.length);
        c.fade_out = c.fade_out.min(c.length - c.fade_in);
    }

    /// Starts dragging the clip's fade-in (or fade-out) handle.
    pub fn begin_fade(&mut self, clip: ClipId, fade_in: bool) -> bool {
        let Some((ti, _)) = self.session.find_clip(clip) else {
            return false;
        };
        let c = self.clip(clip).unwrap();
        let skew0 = if fade_in { c.props.fade_in_skew } else { c.props.fade_out_skew };
        let partner = if self.link_crossfades {
            overlap::crossfade_partner(&self.session.tracks[ti].clips, clip, fade_in)
        } else {
            None
        };
        self.select(Some(clip));
        self.start_drag(DragKind::Fade { clip, fade_in, skew0, partner });
        true
    }

    /// The fade reaches time `t`; dragging up `dy` pixels bends it.
    pub fn drag_fade(&mut self, t: f64, dy: f32) {
        let Some(drag) = self.drag.clone() else { return };
        let DragKind::Fade { clip, fade_in, skew0, partner } = drag.kind else { return };
        let skew = (skew0 + dy).clamp(-100.0, 100.0);
        let skew = if skew.abs() < 4.0 { 0.0 } else { skew };
        let Some(c) = self.clip_mut(clip) else { return };
        if fade_in {
            c.fade_in = (t - c.start).clamp(0.0, c.length - c.fade_out);
            c.props.fade_in_skew = skew;
        } else {
            c.fade_out = (c.end() - t).clamp(0.0, c.length - c.fade_in);
            c.props.fade_out_skew = skew;
        }
        // The other half of a linked crossfade bends the opposite way.
        if let Some(p) = partner.and_then(|p| self.clip_mut(p)) {
            let mirrored = if skew == 0.0 { 0.0 } else { -skew };
            if fade_in {
                p.props.fade_out_skew = mirrored;
            } else {
                p.props.fade_in_skew = mirrored;
            }
        }
        self.version += 1;
    }

    /// Starts dragging the clip's gain handle.
    pub fn begin_gain(&mut self, clip: ClipId) -> bool {
        let Some(db0) = self.clip(clip).map(|c| c.gain_db) else {
            return false;
        };
        self.select(Some(clip));
        self.start_drag(DragKind::Gain { clip, db0 });
        true
    }

    /// The pointer moved `px` pixels (right or up) since the drag began;
    /// `fine` (Shift) moves in smaller steps.
    pub fn drag_gain(&mut self, px: f32, fine: bool) {
        let Some(DragKind::Gain { clip, db0 }) = self.drag.as_ref().map(|d| d.kind.clone()) else {
            return;
        };
        let db = (db0 + px * if fine { 0.02 } else { 0.1 }).clamp(-96.0, 24.0);
        if let Some(c) = self.clip_mut(clip) {
            c.gain_db = (db * 10.0).round() / 10.0;
        }
        self.version += 1;
    }

    /// Starts a live gesture (a fader, a knob, a track height): the caller
    /// changes `session` directly, then calls `end_drag`.
    pub fn begin_live(&mut self) {
        if self.drag.is_none() {
            self.start_drag(DragKind::Live);
        }
    }

    /// Ends a gesture as one undo step named `label` (if it changed
    /// anything). Returns whether it did.
    pub fn end_drag(&mut self, label: &str) -> bool {
        let Some(d) = self.drag.take() else {
            return false;
        };
        let changed = d.before != self.session;
        let label = match (&d.kind, label.is_empty()) {
            (_, false) => label.to_owned(),
            (DragKind::Move { .. }, _) => "Move clip".into(),
            (DragKind::Trim { others, .. }, _) if !others.is_empty() => "Trim clips".into(),
            (DragKind::Trim { .. }, _) => "Trim clip".into(),
            (DragKind::Fade { .. }, _) => "Fade".into(),
            (DragKind::Gain { .. }, _) => "Clip gain".into(),
            (DragKind::Group { orig, copies, .. }, _) => match (*copies, orig.len() > 1) {
                (true, true) => "Copy clips".into(),
                (true, false) => "Copy clip".into(),
                (false, true) => "Move clips".into(),
                (false, false) => "Move clip".into(),
            },
            (DragKind::Live, _) => "Mixer".into(),
            (DragKind::MidiMove { .. }, _) => "Move clip".into(),
            (DragKind::MidiTrim { .. }, _) => "Trim MIDI clip".into(),
            (DragKind::Notes { .. }, _) => "Edit notes".into(),
        };
        self.commit(&label, d.before);
        changed
    }

    /// Puts everything back as it was when the gesture began.
    pub fn cancel_drag(&mut self) {
        if let Some(d) = self.drag.take() {
            self.session = d.before;
            self.version += 1;
            self.tidy_selection();
        }
    }

    // --- Clip commands ----------------------------------------------------------

    /// Razor: splits `clip` at `t`.
    pub fn split(&mut self, clip: ClipId, t: f64) -> bool {
        self.edit("Split", |s| {
            s.split_clip(clip, t);
        })
    }

    /// Split at the playhead: the selected clips, or every clip under it.
    pub fn split_at_cursor(&mut self) -> bool {
        let t = self.cursor;
        let targets: Vec<ClipId> = if self.selected.is_empty() {
            self.session
                .tracks
                .iter()
                .flat_map(|tr| tr.clips.iter())
                .filter(|c| c.start < t && c.end() > t)
                .map(|c| c.id)
                .collect()
        } else {
            self.selected.clone()
        };
        self.edit("Split", |s| {
            for c in targets {
                s.split_clip(c, t);
            }
        })
    }

    /// Takes the selected clips out, as one undo step.
    pub fn delete_selected(&mut self, label: &str) -> bool {
        let sel = std::mem::take(&mut self.selected);
        if sel.is_empty() {
            return false;
        }
        self.edit(label, |s| {
            for t in &mut s.tracks {
                t.clips.retain(|c| !sel.contains(&c.id));
                t.midi.retain(|c| !sel.contains(&c.id));
            }
        })
    }

    /// Copies the selected clips. None when none is selected.
    pub fn copy(&self) -> Option<ClipBoard> {
        let found: Vec<(usize, Clip)> = self
            .selected
            .iter()
            .filter_map(|&id| {
                let (ti, ci) = self.session.find_clip(id)?;
                Some((ti, self.session.tracks[ti].clips[ci].clone()))
            })
            .collect();
        // MIDI clips copy too (upstream's clip_ops Item::Midi).
        let tempo = &self.session.tempo;
        let midi: Vec<(usize, f64, af2_core::midi::MidiClip)> = self
            .selected
            .iter()
            .filter_map(|&id| {
                let (ti, ci) = self.session.find_midi(id)?;
                let c = self.session.tracks[ti].midi[ci].clone();
                Some((ti, tempo.secs(c.start), c))
            })
            .collect();
        if found.is_empty() && midi.is_empty() {
            return None;
        }
        let top = found.iter().map(|f| f.0).chain(midi.iter().map(|m| m.0)).min().unwrap_or(0);
        let first = found
            .iter()
            .map(|f| f.1.start)
            .chain(midi.iter().map(|m| m.1))
            .fold(f64::MAX, f64::min);
        Some(ClipBoard {
            items: found
                .into_iter()
                .map(|(ti, c)| (ti - top, c.start - first, c))
                .collect(),
            midi: midi.into_iter().map(|(ti, t, c)| (ti - top, t - first, c)).collect(),
        })
    }

    pub fn cut(&mut self) -> Option<ClipBoard> {
        let board = self.copy()?;
        let label = if board.items.len() + board.midi.len() > 1 { "Cut clips" } else { "Cut clip" };
        self.delete_selected(label);
        Some(board)
    }

    /// Copies of clips onto tracks from row `row` (upstream's clip_ops
    /// place): a row that is not a track of the clip's kind (audio clips
    /// on audio tracks, MIDI clips on MIDI tracks) goes to a new track of
    /// that kind with `mismatch_new` (Paste), else to the `home` row
    /// (Duplicate: their own track). Returns their ids.
    fn place(
        &mut self,
        items: Vec<(usize, usize, f64, Clip)>,
        midi: Vec<(usize, usize, f64, af2_core::midi::MidiClip)>,
        mismatch_new: bool,
    ) -> Vec<ClipId> {
        let n = self.session.tracks.len();
        let s = &self.session;
        let fits = |ti: usize, m: bool| {
            let k = s.tracks[ti].kind;
            if m {
                k == TrackKind::Midi
            } else {
                k == TrackKind::Audio
            }
        };
        // Each item's track: (Ok(index)) one there is, (Err(row)) a new one.
        let to = |row: usize, home: usize, m: bool| -> Result<usize, usize> {
            if row < n && fits(row, m) {
                Ok(row)
            } else if row < n && !mismatch_new {
                Ok(home.min(n.saturating_sub(1)))
            } else {
                Err(row)
            }
        };
        let audio_to: Vec<_> = items.iter().map(|i| to(i.0, i.1, false)).collect();
        let midi_to: Vec<_> = midi.iter().map(|i| to(i.0, i.1, true)).collect();
        let mut keys: Vec<(usize, bool)> = audio_to
            .iter()
            .filter_map(|t| t.err().map(|r| (r, false)))
            .chain(midi_to.iter().filter_map(|t| t.err().map(|r| (r, true))))
            .collect();
        keys.sort();
        keys.dedup();
        let mut made = std::collections::HashMap::new();
        for (r, m) in keys {
            self.session.add_track_of(if m { TrackKind::Midi } else { TrackKind::Audio });
            made.insert((r, m), self.session.tracks.len() - 1);
        }
        let mut out = Vec::new();
        for ((_, _, start, mut c), t) in items.into_iter().zip(audio_to) {
            let ti = t.unwrap_or_else(|r| made[&(r, false)]);
            c.id = self.session.alloc_id();
            c.ext_id = None;
            c.start = start.max(0.0);
            out.push(c.id);
            self.session.tracks[ti].clips.push(c);
        }
        for ((_, _, start, mut c), t) in midi.into_iter().zip(midi_to) {
            let ti = t.unwrap_or_else(|r| made[&(r, true)]);
            c.id = self.session.alloc_id();
            c.ext_id = None;
            // MIDI clips sit on whole beats.
            c.start = self.session.tempo.beats(start.max(0.0)).round().max(0.0);
            out.push(c.id);
            self.session.tracks[ti].midi.push(c);
        }
        out
    }

    /// Pastes clips at the cursor, the topmost on the selected track.
    pub fn paste(&mut self, board: &ClipBoard) -> bool {
        if board.items.is_empty() && board.midi.is_empty() {
            return false;
        }
        let base = self
            .selected_track
            .and_then(|id| self.session.track_index(id))
            .unwrap_or(0);
        let at = self.cursor.max(0.0);
        let before = self.session.clone();
        let items = board
            .items
            .iter()
            .map(|(row, rel, c)| (base + row, base, at + rel, c.clone()))
            .collect();
        let midi = board
            .midi
            .iter()
            .map(|(row, rel, c)| (base + row, base, at + rel, c.clone()))
            .collect();
        let ids = self.place(items, midi, true);
        let label = if ids.len() > 1 { "Paste clips" } else { "Paste clip" };
        self.selected = ids;
        self.commit(label, before);
        true
    }

    /// Ctrl+D: copies of the selected clips right after them.
    pub fn duplicate(&mut self) -> bool {
        let Some(board) = self.copy() else {
            return false;
        };
        let tempo = &self.session.tempo;
        let found: Vec<(usize, f64, f64)> = self
            .selected
            .iter()
            .filter_map(|&id| {
                if let Some((ti, ci)) = self.session.find_clip(id) {
                    let c = &self.session.tracks[ti].clips[ci];
                    return Some((ti, c.start, c.end()));
                }
                let (ti, ci) = self.session.find_midi(id)?;
                let c = &self.session.tracks[ti].midi[ci];
                Some((ti, tempo.secs(c.start), c.end_secs(tempo)))
            })
            .collect();
        let first = found.iter().map(|f| f.1).fold(f64::MAX, f64::min);
        let last = found.iter().map(|f| f.2).fold(f64::MIN, f64::max);
        let top = found.iter().map(|f| f.0).min().unwrap_or(0);
        let span = (last - first).max(0.0);
        let before = self.session.clone();
        let items = board
            .items
            .into_iter()
            .map(|(row, rel, c)| (top + row, top + row, first + rel + span, c))
            .collect();
        let midi = board
            .midi
            .into_iter()
            .map(|(row, rel, c)| (top + row, top + row, first + rel + span, c))
            .collect();
        let ids = self.place(items, midi, false);
        let label = if ids.len() > 1 { "Duplicate clips" } else { "Duplicate clip" };
        self.selected = ids;
        self.commit(label, before);
        true
    }

    /// Changes one clip as an undo step.
    pub fn edit_clip(&mut self, id: ClipId, label: &str, f: impl FnOnce(&mut Clip)) -> bool {
        self.edit(label, |s| {
            if let Some((ti, ci)) = s.find_clip(id) {
                f(&mut s.tracks[ti].clips[ci]);
            }
        })
    }

    // --- Media and placing files ---------------------------------------------

    /// The media item for a file (or for audio with no file yet, by name),
    /// added to the session if it is not there yet.
    pub fn media_for(
        &mut self,
        name: &str,
        path: Option<PathBuf>,
        duration: f64,
        rate: u32,
        channels: u16,
    ) -> MediaId {
        if let Some(m) = self
            .session
            .media
            .iter_mut()
            .find(|m| path.is_some() && m.path == path)
        {
            // The file may have been edited (and saved) since.
            m.duration = duration;
            m.rate = rate;
            m.channels = channels;
            return m.id;
        }
        let id = self.session.alloc_id();
        self.session.media.push(MediaItem {
            id,
            name: name.to_owned(),
            path,
            duration,
            rate,
            channels,
            ext_id: None,
        });
        id
    }

    /// Places the whole of `media` on track row `row` (past the last
    /// track, or onto one that is not an audio track: a new track) at
    /// `start`, as one undo step with its media. Returns the clip.
    pub fn add_clip(&mut self, before: Session, row: usize, media: MediaId, start: f64) -> Option<ClipId> {
        let row = if self.takes_audio(row) {
            row
        } else {
            self.session.add_track();
            self.session.tracks.len() - 1
        };
        let tid = self.session.tracks[row].id;
        let id = self.session.add_clip(tid, media, start.max(0.0))?;
        // On top of whatever it lands over.
        let clips = &mut self.session.tracks[row].clips;
        overlap::restack(clips, id, &[]);
        self.select(Some(id));
        // --- media: a video's picture goes on the video track, its sound
        // here (upstream video.rs take_from_placed)
        if let Some(p) = self.session.media.iter().find(|m| m.id == media).and_then(|m| m.path.clone()) {
            af2_upstream_app::video::glue::take_from_placed(&mut self.session, &p, start.max(0.0));
        }
        // --- end media
        self.commit("Add clip", before);
        Some(id)
    }

    // --- Tracks ------------------------------------------------------------------

    /// A new track at the end (audio or bus), selected.
    pub fn add_track(&mut self, kind: TrackKind) -> TrackId {
        self.add_track_at(kind, None)
    }

    /// A new track at row `at` (None, or past the last: at the bottom),
    /// selected; one undo step.
    pub fn add_track_at(&mut self, kind: TrackKind, at: Option<usize>) -> TrackId {
        let before = self.session.clone();
        let id = self.session.add_track_of(kind);
        if let Some(i) = at {
            self.session.move_track(id, i);
        }
        self.selected_track = Some(id);
        self.commit("Add track", before);
        id
    }

    /// A new track right below the one you're on (the selected track),
    /// else at the bottom: the Add Track commands and keys.
    pub fn add_track_here(&mut self, kind: TrackKind) -> TrackId {
        let at = self
            .selected_track
            .and_then(|t| self.session.tracks.iter().position(|x| x.id == t))
            .map(|i| i + 1);
        self.add_track_at(kind, at)
    }

    pub fn delete_track(&mut self, id: TrackId) -> bool {
        self.edit("Delete track", |s| {
            s.delete_track(id);
        })
    }

    pub fn move_track(&mut self, id: TrackId, to: usize) -> bool {
        self.edit("Move track", |s| s.move_track(id, to))
    }

    pub fn duplicate_track(&mut self, id: TrackId) -> bool {
        self.edit("Duplicate track", |s| {
            s.duplicate_track(id);
        })
    }

    pub fn edit_track(&mut self, id: TrackId, label: &str, f: impl FnOnce(&mut af2_core::session::Track)) -> bool {
        self.edit(label, |s| {
            if let Some(t) = s.track_mut(id) {
                f(t);
            }
        })
    }

    /// Solo on or off (exclusive: every other solo off).
    pub fn set_solo(&mut self, id: TrackId, on: bool, exclusive: bool) -> bool {
        self.edit("Solo", |s| s.set_solo(id, on, exclusive))
    }

    /// Routes a track to a bus (or the master); refused when it would
    /// make a loop.
    pub fn set_output(&mut self, id: TrackId, to: Option<TrackId>) -> bool {
        let before = self.session.clone();
        let ok = self.session.set_output(id, to);
        self.commit("Output", before);
        ok
    }

    /// A post-fader send at 0 dB from a track to a bus (refused when it
    /// would make a loop or there is one already).
    pub fn add_send(&mut self, id: TrackId, bus: TrackId) -> bool {
        let Some(t) = self.session.tracks.iter().find(|t| t.id == id) else {
            return false;
        };
        if t.sends.iter().any(|s| s.bus == bus) {
            return false;
        }
        let mut sends = t.sends.clone();
        sends.push(Send::new(bus));
        let before = self.session.clone();
        let ok = self.session.set_sends(id, sends);
        self.commit("Add send", before);
        ok
    }

    pub fn remove_send(&mut self, id: TrackId, index: usize) -> bool {
        self.edit("Routing", |s| {
            if let Some(t) = s.track_mut(id) {
                if index < t.sends.len() {
                    t.sends.remove(index);
                }
            }
        })
    }

    // --- Markers -------------------------------------------------------------------

    pub fn add_marker(&mut self, t: f64, kind: af2_core::session::MarkerKind) -> bool {
        let base = match kind {
            af2_core::session::MarkerKind::Cue => "Marker".to_owned(),
            ref k => k.label().to_owned(),
        };
        self.edit("Add marker", |s| {
            let n = s.markers.len() + 1;
            s.markers.push(Marker {
                name: format!("{base} {n:02}"),
                time: t.max(0.0),
                length: 0.0,
                kind,
                ext_id: None,
            });
            s.markers.sort_by(|a, b| a.time.total_cmp(&b.time));
        })
    }

    pub fn edit_markers(&mut self, label: &str, f: impl FnOnce(&mut Vec<Marker>)) -> bool {
        self.edit(label, |s| {
            f(&mut s.markers);
            s.markers.sort_by(|a, b| a.time.total_cmp(&b.time));
        })
    }

    /// After a save: the file on disk matches.
    pub fn mark_saved(&mut self, path: PathBuf) {
        if let Some(stem) = path.file_stem() {
            self.session.name = stem.to_string_lossy().into_owned();
        }
        self.path = Some(path);
        self.dirty = false;
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    /// Two tracks, a 4 s file on track 0 at 1 s and a 2 s file on track 1.
    fn project() -> (Project, MediaId) {
        let mut p = Project::new(Session::new("Test", 48_000, 2));
        let a = p.media_for("a.wav", Some("/x/a.wav".into()), 4.0, 48_000, 2);
        let b = p.media_for("b.wav", Some("/x/b.wav".into()), 2.0, 48_000, 2);
        let before = p.session.clone();
        p.add_clip(before, 0, a, 1.0).unwrap();
        let before = p.session.clone();
        p.add_clip(before, 1, b, 0.0).unwrap();
        (p, a)
    }

    fn first(p: &Project, ti: usize) -> Clip {
        p.session.tracks[ti].clips[0].clone()
    }

    const NO_SNAP: Snap = Snap { tol: 0.0, ruler_step: None, objects: true };

    #[test]
    fn media_is_shared_by_path_and_clips_go_on_top() {
        let (mut p, a) = project();
        assert_eq!(p.media_for("a.wav", Some("/x/a.wav".into()), 4.0, 48_000, 2), a);
        assert_eq!(p.session.media.len(), 2);
        assert_eq!(p.undo_label(), Some("Add clip"));
        assert!((p.duration() - 5.0).abs() < 1e-9);
        // Onto a row past the last track: a new track.
        let before = p.session.clone();
        p.add_clip(before, 5, a, 0.0).unwrap();
        assert_eq!(p.session.tracks.len(), 3);
        assert!(p.undo());
        assert_eq!(p.session.tracks.len(), 2);
    }

    #[test]
    fn moving_a_clip_snaps_and_changes_track_as_one_step() {
        let (mut p, _) = project();
        let id = first(&p, 0).id;
        assert_eq!(p.clip_at(0, 2.0), Some(id));
        assert!(p.begin_move(id, 2.0, false));
        // Grabbed 1 s in; dropped near 2.05 s on track 1: its start snaps
        // to the other clip's end (2 s) within 0.1 s.
        p.drag_move(3.05, Some(1), Snap { tol: 0.1, ruler_step: None, objects: true });
        assert_eq!(p.snap_line(), Some(2.0));
        assert!(p.end_drag(""));
        assert_eq!(p.undo_label(), Some("Move clip"));
        assert!(p.session.tracks[0].clips.is_empty());
        let moved = p.session.tracks[1].clips.iter().find(|c| c.id == id).unwrap();
        assert!((moved.start - 2.0).abs() < 1e-9);
        p.undo();
        assert!((first(&p, 0).start - 1.0).abs() < 1e-9);
    }

    #[test]
    fn locked_clips_stay_and_cancel_restores() {
        let (mut p, _) = project();
        let id = first(&p, 0).id;
        p.edit_clip(id, "Lock", |c| c.props.locked = true);
        assert!(!p.begin_move(id, 2.0, false));
        assert!(!p.begin_trim(id, true));
        p.edit_clip(id, "Unlock", |c| c.props.locked = false);
        p.begin_move(id, 2.0, false);
        p.drag_move(4.0, None, NO_SNAP);
        p.cancel_drag();
        assert!((first(&p, 0).start - 1.0).abs() < 1e-9);
        assert!(!p.end_drag(""));
    }

    #[test]
    fn trims_stay_within_the_source() {
        let (mut p, _) = project();
        let id = first(&p, 0).id;
        // The left edge can't go before the file's start.
        p.begin_trim(id, true);
        p.drag_trim(0.0, NO_SNAP);
        p.end_drag("");
        let c = first(&p, 0);
        assert!((c.start - 1.0).abs() < 1e-9 && c.offset == 0.0);
        // In by a second: the offset follows.
        p.begin_trim(id, true);
        p.drag_trim(2.0, NO_SNAP);
        p.end_drag("");
        let c = first(&p, 0);
        assert!((c.start - 2.0).abs() < 1e-9 && (c.offset - 1.0).abs() < 1e-9 && (c.length - 3.0).abs() < 1e-9);
        // The right edge can't pass the file's end.
        p.begin_trim(id, false);
        p.drag_trim(99.0, NO_SNAP);
        p.end_drag("");
        assert!((first(&p, 0).end() - 5.0).abs() < 1e-9);
        assert_eq!(p.undo_label(), Some("Trim clip"));
    }

    #[test]
    fn trimming_one_of_several_selected_clips_trims_them_all() {
        let (mut p, _) = project();
        let a = first(&p, 0).id; // 1..5 s, a 4 s file
        let b = first(&p, 1).id; // 0..2 s, a 2 s file
        p.select_many(vec![a, b]);
        // The ends in by half a second, grabbing a's.
        assert!(p.begin_trim(a, false));
        p.drag_trim(4.5, NO_SNAP);
        assert!(p.end_drag(""));
        assert_eq!(p.undo_label(), Some("Trim clips"));
        assert!((first(&p, 0).end() - 4.5).abs() < 1e-9);
        assert!((first(&p, 1).end() - 1.5).abs() < 1e-9);
        assert_eq!(p.selected().len(), 2, "the selection stays");
        // The starts in by a second: each offset follows its own clip.
        assert!(p.begin_trim(b, true));
        p.drag_trim(1.0, NO_SNAP);
        p.end_drag("");
        let (ca, cb) = (first(&p, 0), first(&p, 1));
        assert!((ca.start - 2.0).abs() < 1e-9 && (ca.offset - 1.0).abs() < 1e-9);
        assert!((cb.start - 1.0).abs() < 1e-9 && (cb.offset - 1.0).abs() < 1e-9);
        // Out past b's audio: b stops at its file's end, a goes on.
        p.begin_trim(a, false);
        p.drag_trim(5.0, NO_SNAP);
        p.end_drag("");
        assert!((first(&p, 0).end() - 5.0).abs() < 1e-9);
        assert!((first(&p, 1).end() - 2.0).abs() < 1e-9);
        // One undo step each.
        p.undo();
        assert!((first(&p, 0).end() - 4.5).abs() < 1e-9);
        assert!((first(&p, 1).end() - 1.5).abs() < 1e-9);
        // Grabbing a clip outside the selection trims that clip alone.
        p.select(Some(b));
        p.begin_trim(a, false);
        p.drag_trim(4.0, NO_SNAP);
        p.end_drag("");
        assert_eq!(p.undo_label(), Some("Trim clip"));
        assert!((first(&p, 1).end() - 1.5).abs() < 1e-9);
    }

    #[test]
    fn fades_and_gain_by_dragging() {
        let (mut p, _) = project();
        let id = first(&p, 0).id;
        p.begin_fade(id, true);
        p.drag_fade(1.5, 30.0);
        p.end_drag("");
        let c = first(&p, 0);
        assert!((c.fade_in - 0.5).abs() < 1e-9);
        assert_eq!(c.props.fade_in_skew, 30.0);
        p.begin_gain(id);
        p.drag_gain(-60.0, false);
        p.end_drag("");
        assert_eq!(first(&p, 0).gain_db, -6.0);
        assert_eq!(p.history_labels(), vec!["Add clip", "Add clip", "Fade", "Clip gain"]);
    }

    #[test]
    fn razor_and_split_at_cursor() {
        let (mut p, _) = project();
        let id = first(&p, 0).id;
        assert!(p.split(id, 2.0));
        assert_eq!(p.session.tracks[0].clips.len(), 2);
        // Nothing selected: every clip under the cursor.
        p.select(None);
        p.set_cursor(1.0);
        assert!(p.split_at_cursor());
        assert_eq!(p.session.tracks[1].clips.len(), 2);
        assert_eq!(p.session.tracks[0].clips.len(), 2, "1 s is the edge of track 0's clip");
    }

    #[test]
    fn copy_paste_duplicate_and_delete() {
        let (mut p, _) = project();
        let a = first(&p, 0).id;
        let b = first(&p, 1).id;
        p.select(Some(a));
        p.toggle(b);
        assert_eq!(p.selected().len(), 2);
        let board = p.copy().unwrap();
        // Rows keep their spacing; times count from the earliest (b at 0).
        assert_eq!(board.items.iter().map(|i| (i.0, i.1)).collect::<Vec<_>>(), vec![(1, 0.0), (0, 1.0)]);
        p.selected_track = Some(p.session.tracks[1].id);
        p.set_cursor(10.0);
        assert!(p.paste(&board));
        assert_eq!(p.session.tracks.len(), 3, "the lower one lands on a new track");
        assert_eq!(p.undo_label(), Some("Paste clips"));
        p.undo();
        p.select(Some(a));
        assert!(p.duplicate());
        let d = p.session.tracks[0].clips.last().unwrap();
        assert!((d.start - 5.0).abs() < 1e-9, "right after it");
        assert!(p.delete_selected("Delete clip"));
        assert_eq!(p.session.tracks[0].clips.len(), 1);
        assert!(p.selected().is_empty());
    }

    #[test]
    fn alt_drag_moves_copies_and_groups_keep_spacing() {
        let (mut p, _) = project();
        let a = first(&p, 0).id;
        assert!(p.begin_move(a, 1.0, true));
        p.drag_move(3.0, Some(0), NO_SNAP);
        p.end_drag("");
        assert_eq!(p.undo_label(), Some("Copy clip"));
        assert_eq!(p.session.tracks[0].clips.len(), 2);
        assert!((p.session.tracks[0].clips[0].start - 1.0).abs() < 1e-9, "the original stays");
        // Two clips together, down a row: one lands on a new track.
        let b = first(&p, 1).id;
        p.select(Some(b));
        p.toggle(a);
        p.begin_move(b, 0.0, false);
        p.drag_move(1.0, Some(2), NO_SNAP);
        p.end_drag("");
        assert_eq!(p.undo_label(), Some("Move clips"));
        assert_eq!(p.session.tracks.len(), 3);
        assert!((p.clip(a).unwrap().start - 2.0).abs() < 1e-9);
        assert!((p.clip(b).unwrap().start - 1.0).abs() < 1e-9);
    }

    #[test]
    fn tracks_buses_routing_and_markers() {
        let (mut p, _) = project();
        let bus = p.add_track(TrackKind::Bus);
        let t0 = p.session.tracks[0].id;
        assert!(p.set_output(t0, Some(bus)));
        assert!(p.add_send(p.session.tracks[1].id, bus));
        // A bus can't feed what feeds it.
        assert!(!p.set_output(bus, Some(bus)));
        assert!(p.set_solo(t0, true, true));
        assert!(p.session.heard()[0] && !p.session.heard()[1]);
        assert!(p.delete_track(bus));
        assert_eq!(p.session.tracks[0].output, None);
        assert!(p.session.tracks[1].sends.is_empty());
        assert!(p.add_marker(2.0, Default::default()));
        assert_eq!(p.session.markers[0].name, "Marker 01");
        // A live gesture is one step.
        p.begin_live();
        p.session.tracks[0].volume_db = -3.0;
        p.session.tracks[0].volume_db = -6.0;
        assert!(p.end_drag("Volume"));
        assert_eq!(p.undo_label(), Some("Volume"));
        p.undo();
        assert_eq!(p.session.tracks[0].volume_db, 0.0);
    }

    #[test]
    fn ruler_snapping() {
        let s = Snap { tol: 0.05, ruler_step: Some(0.5), objects: true };
        assert_eq!(Project::snap_time(1.03, &[], s), Some(1.0));
        assert_eq!(Project::snap_time(1.2, &[], s), None);
        assert_eq!(Project::snap_time(1.03, &[1.06], s), Some(1.06), "edges first");
    }
    #[test]
    fn snapping_to_clips_markers_and_playhead_can_be_turned_off() {
        let off = Snap { tol: 0.05, ruler_step: None, objects: false };
        assert_eq!(Project::snap_time(1.03, &[1.06], off), None, "edges off");
        let ruler = Snap { ruler_step: Some(0.5), ..off };
        assert_eq!(Project::snap_time(1.03, &[1.06], ruler), Some(1.0), "the ruler still");
    }

    #[test]
    fn double_click_reset_takes_a_fade_away_and_gain_to_zero() {
        let (mut p, _) = project();
        let id = first(&p, 0).id;
        p.edit("set", |s| {
            let c = &mut s.tracks[0].clips[0];
            c.fade_in = 1.0;
            c.fade_out = 0.5;
            c.props.fade_in_skew = 40.0;
            c.props.fade_in_bell = true;
            c.gain_db = -6.0;
        });
        assert!(p.reset_handle(id, 0));
        let c = first(&p, 0);
        assert_eq!((c.fade_in, c.props.fade_in_skew, c.props.fade_in_bell), (0.0, 0.0, false));
        assert_eq!(c.fade_out, 0.5, "the other fade stays");
        assert!(!p.reset_handle(id, 0), "nothing left to reset");
        assert!(p.reset_handle(id, 2));
        assert_eq!(first(&p, 0).gain_db, 0.0);
        assert_eq!(p.undo_label(), Some("Clip gain"));
        p.undo();
        assert_eq!(first(&p, 0).gain_db, -6.0);
        p.undo();
        assert_eq!(first(&p, 0).fade_in, 1.0);
    }

    #[test]
    fn a_box_selects_clips_and_an_unfolded_drag_restacks_by_band() {
        let (mut p, a) = project();
        let ids: Vec<ClipId> = p.session.tracks.iter().map(|t| t.clips[0].id).collect();
        p.select_many(ids.clone());
        assert_eq!(p.selected(), &ids[..]);
        // Two clips overlapping on track 0: the later lies on top.
        let before = p.session.clone();
        let top = p.add_clip(before, 0, a, 2.0).unwrap();
        let low = first(&p, 0).id;
        assert_eq!(crate::layers::layers(&p.session.tracks[0].clips), vec![0, 1]);
        p.toggle_layers(0);
        assert!(p.layers.unfolded(&p.session, 0));
        // Dragged into the bottom band (layer 0), in place: under the other.
        p.select(Some(top));
        assert!(p.begin_move(top, 2.5, false));
        p.drag_move_layer(2.5, Some(0), Some(0), NO_SNAP);
        assert!(p.moving_clips());
        assert!(p.end_drag(""));
        let order: Vec<ClipId> = p.session.tracks[0].clips.iter().map(|c| c.id).collect();
        assert_eq!(order, vec![top, low]);
        p.toggle_layers(0);
        assert!(!p.layers.unfolded(&p.session, 0));
    }

    // --- bugs-multi
    #[test]
    fn paste_onto_a_bus_makes_a_track_and_midi_clips_copy() {
        let (mut p, _) = project();
        let bus = p.add_track(TrackKind::Bus);
        p.select(Some(first(&p, 0).id));
        let board = p.copy().unwrap();
        // The bus selected: the clip goes onto a new audio track, not the bus.
        p.selected_track = Some(bus);
        assert!(p.paste(&board));
        let bi = p.session.track_index(bus).unwrap();
        assert!(p.session.tracks[bi].clips.is_empty());
        assert_eq!(p.session.tracks.len(), 4);
        assert_eq!(p.session.tracks[3].kind, TrackKind::Audio);
        assert_eq!(p.session.tracks[3].clips.len(), 1);
        // A MIDI clip copies, pastes and duplicates.
        let m = p.add_track(TrackKind::Midi);
        let c = p.add_midi_clip(m, 0.0, 1).unwrap();
        p.select(Some(c));
        let board = p.copy().expect("a MIDI clip copies");
        assert_eq!(board.midi.len(), 1);
        let mi = p.session.track_index(m).unwrap();
        assert!(p.duplicate());
        assert_eq!(p.session.tracks[mi].midi.len(), 2);
        let (a, b) = (&p.session.tracks[mi].midi[0], &p.session.tracks[mi].midi[1]);
        assert!(b.start >= a.start + a.length - 1e-9, "right after it");
        p.set_cursor(10.0);
        p.selected_track = Some(m);
        assert!(p.paste(&board));
        assert_eq!(p.session.tracks[mi].midi.len(), 3);
    }
    // --- end bugs-multi
}
