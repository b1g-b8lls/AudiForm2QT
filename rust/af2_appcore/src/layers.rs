// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.
// Adapted from AudiForm 2's app/src/layers.rs, © The Audiform2
// contributors, GPL-3.0-or-later.

//! Unfolded layers: a track whose clips overlap (its header shows a
//! Layers key, and its right-click menu Unfold Layers) can be opened out
//! into one band per layer, the top layer at the top, so every clip is
//! seen whole and none hides another. Dragging a clip up or down into
//! another band moves it up or down the stack (which clip is heard where
//! clips overlap); sideways it moves in time as usual. Folding the track
//! back returns it to its own height.
//!
//! A clip's layer follows from the stacking order (later clips lie on
//! top): it is one above the highest layer of the clips under it that it
//! overlaps, or 0 (the bottom) over none.
//!
//! Upstream keeps which tracks are unfolded in its app state; here it is
//! [`LayersUi`], kept by the [`crate::Project`] (a view setting: nothing
//! to undo).

use std::collections::{HashMap, HashSet};

use af2_core::{Clip, ClipId, Session, TrackId, TrackKind};

use crate::overlap::{overlaps, span};

/// The least height of a band, in points.
pub const BAND_MIN: f32 = 46.0;

/// Which tracks are unfolded, and the heights to fold them back to.
#[derive(Debug, Default, Clone)]
pub struct LayersUi {
    open: HashSet<TrackId>,
    folded_height: HashMap<TrackId, f32>,
}

/// Each clip's layer, in `clips`' order.
pub fn layers(clips: &[Clip]) -> Vec<usize> {
    let mut out: Vec<usize> = Vec::with_capacity(clips.len());
    for (i, c) in clips.iter().enumerate() {
        let l = clips[..i]
            .iter()
            .zip(&out)
            .filter(|(u, _)| overlaps(span(u), span(c)))
            .map(|(_, &l)| l + 1)
            .max()
            .unwrap_or(0);
        out.push(l);
    }
    out
}

/// How many layers `clips` make (1 when none overlap, 0 with no clips).
pub fn count(clips: &[Clip]) -> usize {
    layers(clips).into_iter().max().map_or(0, |m| m + 1)
}

/// Moves clip `id` of `clips` up or down the stack so it lies in layer
/// `to` (or as near it as the clips it overlaps allow): over every clip
/// it overlaps in a layer under `to`, under every one in `to` or above.
/// False when its place did not change.
pub fn move_to_layer(clips: &mut Vec<Clip>, id: ClipId, to: usize) -> bool {
    let Some(i) = clips.iter().position(|c| c.id == id) else {
        return false;
    };
    let before: Vec<ClipId> = clips.iter().map(|c| c.id).collect();
    let c = clips.remove(i);
    let ls = layers(clips);
    let over: Vec<(usize, usize)> = clips
        .iter()
        .enumerate()
        .filter(|(_, u)| overlaps(span(u), span(&c)))
        .map(|(k, _)| (k, ls[k]))
        .collect();
    let at = if over.is_empty() {
        i
    } else {
        let above_low = over.iter().filter(|o| o.1 < to).map(|o| o.0 + 1).max();
        let first_high = over.iter().filter(|o| o.1 >= to).map(|o| o.0).min();
        match (above_low, first_high) {
            (Some(a), Some(h)) => a.min(h),
            (Some(a), None) => a,
            (None, Some(h)) => h,
            (None, None) => i,
        }
    };
    clips.insert(at.min(clips.len()), c);
    clips.iter().map(|c| c.id).ne(before)
}

/// Band `layer` of `n` within a row from `top`, `h` high: (top, height).
/// The top layer is the top band.
pub fn band(top: f32, h: f32, layer: usize, n: usize) -> (f32, f32) {
    let n = n.max(1);
    let bh = h / n as f32;
    let k = n - 1 - layer.min(n - 1);
    (top + k as f32 * bh, bh)
}

/// The layer of the band at `y` in a row from `top`, `h` high, of `n`.
pub fn layer_at(top: f32, h: f32, n: usize, y: f32) -> usize {
    let n = n.max(1);
    let k = (((y - top) / (h / n as f32)).floor().max(0.0) as usize).min(n - 1);
    n - 1 - k
}

impl LayersUi {
    /// Whether track `ti` of `s` is unfolded into its layers (an audio
    /// track asked to, with clips).
    pub fn unfolded(&self, s: &Session, ti: usize) -> bool {
        s.tracks
            .get(ti)
            .is_some_and(|t| t.kind == TrackKind::Audio && !t.clips.is_empty() && self.open.contains(&t.id))
    }

    /// Unfolds track `ti` into its layers, or folds it back. Unfolding
    /// makes the track tall enough for every band; folding gives it back
    /// the height it had. A view change: nothing to undo.
    pub fn toggle(&mut self, s: &mut Session, ti: usize) {
        let Some(t) = s.tracks.get_mut(ti) else {
            return;
        };
        let id = t.id;
        if self.open.remove(&id) {
            if let Some(h) = self.folded_height.remove(&id) {
                t.height = h;
            }
        } else {
            self.open.insert(id);
            self.folded_height.insert(id, t.height);
            let n = count(&t.clips).max(1) as f32;
            t.height = t.height.max(n * BAND_MIN + 4.0).min(1200.0);
        }
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    fn clip(id: ClipId, start: f64, length: f64) -> Clip {
        Clip {
            id,
            media: 1,
            name: format!("c{id}"),
            start,
            offset: 0.0,
            length,
            gain_db: 0.0,
            fade_in: 0.0,
            fade_out: 0.0,
            muted: false,
            props: Default::default(),
            ext_id: None,
        }
    }

    fn order(clips: &[Clip]) -> Vec<ClipId> {
        clips.iter().map(|c| c.id).collect()
    }

    #[test]
    fn a_clip_lies_one_above_the_highest_clip_it_covers() {
        // 1 and 2 side by side; 3 over both; 4 over 3 only; 5 alone.
        let clips = vec![
            clip(1, 0.0, 4.0),
            clip(2, 4.0, 4.0),
            clip(3, 2.0, 4.0),
            clip(4, 5.0, 2.0),
            clip(5, 20.0, 1.0),
        ];
        assert_eq!(layers(&clips), vec![0, 0, 1, 2, 0]);
        assert_eq!(count(&clips), 3);
        assert_eq!(count(&[]), 0);
    }

    #[test]
    fn moving_a_clip_to_another_layer_restacks_only_what_it_overlaps() {
        let mut clips = vec![clip(1, 0.0, 4.0), clip(2, 1.0, 2.0), clip(3, 10.0, 1.0)];
        assert!(move_to_layer(&mut clips, 2, 0));
        assert_eq!(order(&clips), vec![2, 1, 3]);
        assert_eq!(layers(&clips), vec![0, 1, 0]);
        assert!(!move_to_layer(&mut clips, 2, 0));
        assert!(move_to_layer(&mut clips, 2, 1));
        assert_eq!(order(&clips), vec![1, 2, 3]);
        assert!(!move_to_layer(&mut clips, 3, 2));
    }

    #[test]
    fn three_stacked_clips_can_be_put_in_any_order() {
        let mut clips = vec![clip(1, 0.0, 4.0), clip(2, 0.0, 4.0), clip(3, 0.0, 4.0)];
        assert!(move_to_layer(&mut clips, 3, 1));
        assert_eq!(order(&clips), vec![1, 3, 2]);
        assert!(move_to_layer(&mut clips, 1, 2));
        assert_eq!(order(&clips), vec![3, 2, 1]);
        assert!(move_to_layer(&mut clips, 1, 0));
        assert_eq!(order(&clips), vec![1, 3, 2]);
    }

    #[test]
    fn bands_run_from_the_top_layer_down() {
        assert_eq!(band(100.0, 90.0, 2, 3), (100.0, 30.0));
        assert_eq!(band(100.0, 90.0, 0, 3), (160.0, 30.0));
        assert_eq!(layer_at(100.0, 90.0, 3, 105.0), 2);
        assert_eq!(layer_at(100.0, 90.0, 3, 189.0), 0);
        assert_eq!(layer_at(100.0, 90.0, 3, 500.0), 0);
        assert_eq!(layer_at(100.0, 90.0, 3, 0.0), 2);
    }

    #[test]
    fn unfolding_makes_room_for_every_band_and_folding_gives_the_height_back() {
        let mut s = Session::default();
        let t = s.add_track();
        let ti = s.track_index(t).unwrap();
        s.tracks[ti].height = 60.0;
        let mut ui = LayersUi::default();
        assert!(!ui.unfolded(&s, ti), "no clips: nothing to unfold");
        s.tracks[ti].clips = vec![clip(1, 0.0, 4.0), clip(2, 1.0, 2.0), clip(3, 1.5, 1.0)];
        ui.toggle(&mut s, ti);
        assert!(ui.unfolded(&s, ti));
        assert!(s.tracks[ti].height >= 3.0 * BAND_MIN);
        ui.toggle(&mut s, ti);
        assert!(!ui.unfolded(&s, ti));
        assert_eq!(s.tracks[ti].height, 60.0);
    }
}
