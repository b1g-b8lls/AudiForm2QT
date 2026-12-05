// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.
// Adapted from AudiForm 2's app/src/multitrack.rs (the Move tool's box,
// double-click resets, snapping choices, live takes), app/src/layers.rs
// (unfolded layers) and app/src/record_input.rs (punched spans), ©
// The Audiform2 contributors, GPL-3.0-or-later.

//! The Multitrack's additions from upstream 2.4 to 2.5.2, through the
//! bridge: snapping choices in drags, the Move tool's box selection,
//! double-click resets of fade and gain handles, unfolded layers and the
//! takes drawn live while recording.

use af2_appcore::Snap;

use crate::ffi::LiveTake;
use crate::Editor;

impl Editor {
    fn snap3(tol: f64, step: f64, objects: bool) -> Snap {
        Snap {
            tol: tol.max(0.0),
            ruler_step: (step > 0.0).then_some(step),
            objects,
        }
    }

    /// A clip drag with the snapping choices: edges (clips, markers, the
    /// playhead) when `objects`, ruler marks `step` apart when `step` > 0,
    /// within `tol` seconds; `layer` is the band under the pointer on an
    /// unfolded track (-1 elsewhere).
    pub(crate) fn mt_drag_move_snap(&mut self, t: f64, row: i32, layer: i32, tol: f64, step: f64, objects: bool) {
        if let Some(p) = self.multi.project.as_mut() {
            p.drag_move_layer(
                t,
                (row >= 0).then_some(row as usize),
                (layer >= 0).then_some(layer as usize),
                Self::snap3(tol, step, objects),
            );
        }
        self.mt_edited(true);
    }

    pub(crate) fn mt_drag_trim_snap(&mut self, t: f64, tol: f64, step: f64, objects: bool) {
        if let Some(p) = self.multi.project.as_mut() {
            p.drag_trim(t, Self::snap3(tol, step, objects));
        }
        self.mt_edited(true);
    }

    /// The Move tool's box: these clips selected.
    pub(crate) fn mt_select_clips(&mut self, ids: &[u64]) {
        if let Some(p) = self.multi.project.as_mut() {
            p.select_many(ids.to_vec());
        }
    }

    /// A double-clicked handle reset: 0 the fade in, 1 the fade out, 2 the
    /// gain. One undo step; false when there was nothing to reset.
    pub(crate) fn mt_reset_handle(&mut self, clip: u64, which: u8) -> bool {
        let ok = self.multi.project.as_mut().is_some_and(|p| p.reset_handle(clip, which));
        self.mt_edited(ok)
    }

    /// How many layers the track's clips make (0 with none).
    pub(crate) fn mt_layer_count(&self, track: u64) -> u32 {
        self.multi
            .project
            .as_ref()
            .and_then(|p| p.session.tracks.iter().find(|t| t.id == track))
            .map_or(0, |t| af2_appcore::layers::count(&t.clips) as u32)
    }

    pub(crate) fn mt_unfolded(&self, track: u64) -> bool {
        self.multi
            .project
            .as_ref()
            .is_some_and(|p| p.session.track_index(track).is_some_and(|ti| p.layers.unfolded(&p.session, ti)))
    }

    /// Unfolds the track into its layers, or folds it back (a view change).
    pub(crate) fn mt_toggle_layers(&mut self, track: u64) -> bool {
        let Some(p) = self.multi.project.as_mut() else { return false };
        let Some(ti) = p.session.track_index(track) else { return false };
        p.toggle_layers(ti);
        true
    }

    /// While recording onto tracks: each take's stretch on each track it
    /// goes to so far (all of it, or from and to where R punched it in
    /// and out), in timeline seconds.
    pub(crate) fn mt_live_takes(&self) -> Vec<LiveTake> {
        let Some(at) = self.recording_onto_tracks() else { return Vec::new() };
        let Some(e) = self.engine.as_ref() else { return Vec::new() };
        let mut lens: Vec<(usize, f64)> = Vec::new();
        e.recording_live(|i, rate, peaks| {
            if rate > 0 {
                lens.push((i, peaks.len() as f64 * af2_engine::RECORD_LIVE_BIN as f64 / rate as f64));
            }
        });
        let mut out = Vec::new();
        for (i, len) in lens {
            for (track, from, to) in self.spans_of_take(i) {
                let end = to.unwrap_or(len).min(len);
                if end > from {
                    out.push(LiveTake { track, take: i as u32, start: at + from, end: at + end });
                }
            }
        }
        out
    }

    /// `columns` (min, max) pairs of live take `take`, column `k` covering
    /// timeline seconds `t0 + k * per_col ..`; NaN where nothing is
    /// recorded yet.
    pub(crate) fn mt_live_peaks(&self, take: u32, t0: f64, per_col: f64, columns: u32) -> Vec<f32> {
        let mut out = vec![f32::NAN; columns as usize * 2];
        let (Some(at), Some(e)) = (self.recording_onto_tracks(), self.engine.as_ref()) else {
            return out;
        };
        e.recording_live(|i, rate, peaks| {
            if i != take as usize || rate == 0 || peaks.is_empty() {
                return;
            }
            let bin = af2_engine::RECORD_LIVE_BIN as f64 / rate as f64;
            for k in 0..columns as usize {
                let a = t0 + k as f64 * per_col - at;
                let b = a + per_col;
                if b <= 0.0 {
                    continue;
                }
                let i0 = (a.max(0.0) / bin).floor() as usize;
                if i0 >= peaks.len() {
                    break;
                }
                let i1 = ((b / bin).ceil() as usize).max(i0 + 1).min(peaks.len());
                let (mut lo, mut hi) = (0.0f32, 0.0f32);
                for pk in &peaks[i0..i1] {
                    lo = lo.min(pk[0]);
                    hi = hi.max(pk[1]);
                }
                out[2 * k] = lo;
                out[2 * k + 1] = hi;
            }
        });
        out
    }
}

#[cfg(test)]
mod tests {
    use af2_core::AudioBuffer;

    #[test]
    fn layers_unfold_through_the_bridge_and_reset_handles_are_steps() {
        let mut e = crate::new_editor_for_tests();
        e.docs.push(af2_appcore::Doc::new(None, AudioBuffer::new(8000, 1, 16_000)));
        e.current = Some(0);
        e.set_multitrack(true);
        let tid = e.mt_tracks()[0].id;
        assert!(e.mt_add_doc_clip(0, 0, 0.0));
        assert!(e.mt_add_doc_clip(0, 0, 1.0));
        assert_eq!(e.mt_layer_count(tid), 2);
        assert!(!e.mt_unfolded(tid));
        assert!(e.mt_toggle_layers(tid));
        assert!(e.mt_unfolded(tid));
        let clips = e.mt_clips();
        assert_eq!((clips[0].layer, clips[0].layers), (0, 2));
        assert_eq!((clips[1].layer, clips[1].layers), (1, 2));
        // The box selects both.
        let ids: Vec<u64> = clips.iter().map(|c| c.id).collect();
        e.mt_select_clips(&ids);
        assert_eq!(e.mt_selected_clips().len(), 2);
        // Nothing to reset on a fresh clip's gain.
        assert!(!e.mt_reset_handle(ids[0], 2));
        assert!(e.mt_live_takes().is_empty(), "not recording");
    }
}
