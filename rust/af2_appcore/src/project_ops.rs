// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.
// Adapted from AudiForm 2's app/src/lane_menu.rs (trims to the playhead,
// fades, ripple deletes, stereo Source Channels), app/src/clip_ops.rs
// (nudge), app/src/export.rs (stems: one track alone) and
// app/src/mixing.rs (automation lanes), © The Audiform2 contributors,
// GPL-3.0-or-later.

//! More of the Multitrack's commands: nudging, ripple deletes, trims to
//! the playhead, quick fades, stereo Source Channels, empty tracks, the
//! session with one track alone (stems, bounces), and automation lanes:
//! their points, curves and modes.

use af2_core::automation::{AutomationMode, Curve, Lane, LanePoint, LaneTarget, Owner};
use af2_core::session::ChannelSend;
use af2_core::{ClipId, Session, TrackId, TrackKind};

use crate::project::Project;

/// Where a lane lives: a track's lanes or the master's.
/// Whose automation a lane is: a track's, the master's, or a clip's own
/// (its points count from the clip's left edge).
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub enum LaneOwner {
    Track(TrackId),
    Master,
    Clip(ClipId),
}

impl From<Owner> for LaneOwner {
    fn from(o: Owner) -> Self {
        match o {
            Owner::Track(id) => LaneOwner::Track(id),
            Owner::Master => LaneOwner::Master,
        }
    }
}

pub fn lanes_of(s: &Session, owner: impl Into<LaneOwner>) -> Option<&Vec<Lane>> {
    match owner.into() {
        LaneOwner::Master => Some(&s.master_lanes),
        LaneOwner::Track(id) => s.tracks.iter().find(|t| t.id == id).map(|t| &t.lanes),
        LaneOwner::Clip(id) => s.find_clip(id).map(|(ti, ci)| &s.tracks[ti].clips[ci].props.lanes),
    }
}

/// A clip's own lanes (upstream labels their steps "Clip Automation").
fn is_clip(owner: impl Into<LaneOwner>) -> bool {
    matches!(owner.into(), LaneOwner::Clip(_))
}

pub fn lanes_of_mut(s: &mut Session, owner: impl Into<LaneOwner>) -> Option<&mut Vec<Lane>> {
    match owner.into() {
        LaneOwner::Master => Some(&mut s.master_lanes),
        LaneOwner::Track(id) => s.track_mut(id).map(|t| &mut t.lanes),
        LaneOwner::Clip(id) => {
            let (ti, ci) = s.find_clip(id)?;
            Some(&mut s.tracks[ti].clips[ci].props.lanes)
        }
    }
}

/// The chain a lane's owner runs (a track's, or the master's).
pub fn chain_of(s: &Session, owner: impl Into<LaneOwner>) -> Option<&Vec<af2_core::EffectSlot>> {
    match owner.into() {
        LaneOwner::Master => Some(&s.master_chain),
        LaneOwner::Track(id) => s.tracks.iter().find(|t| t.id == id).map(|t| &t.chain),
        LaneOwner::Clip(id) => s.find_clip(id).map(|(ti, ci)| &s.tracks[ti].clips[ci].props.chain),
    }
}

/// The range a lane's values cover: an effect value's own (from its
/// control), else the target's.
pub fn lane_range(s: &Session, owner: impl Into<LaneOwner> + Copy, target: &LaneTarget) -> (f64, f64) {
    if let LaneTarget::Effect { slot, param, .. } = target {
        if let Some(sl) = chain_of(s, owner).and_then(|c| c.iter().find(|x| x.ext_id.as_deref() == Some(slot.as_str()))) {
            if let Some(c) = crate::fx::controls(&sl.effect).get(*param) {
                return (c.min as f64, c.max as f64);
            }
        }
    }
    target.range()
}

/// A lane's name: "Volume", or "Reverb: Decay" for an effect value.
pub fn lane_label(s: &Session, owner: impl Into<LaneOwner> + Copy, target: &LaneTarget) -> String {
    if let LaneTarget::Effect { slot, param, .. } = target {
        if let Some(sl) = chain_of(s, owner).and_then(|c| c.iter().find(|x| x.ext_id.as_deref() == Some(slot.as_str()))) {
            if let Some(c) = crate::fx::controls(&sl.effect).get(*param) {
                return format!("{}: {}", crate::fx::name(&sl.effect), c.name);
            }
        }
    }
    target.label()
}

/// The session with only track `ti` playing (solo ignored); buses stay
/// so a track routed through one still reaches the master.
pub fn only_track(s: &Session, ti: usize) -> Session {
    let mut s = s.clone();
    for (i, t) in s.tracks.iter_mut().enumerate() {
        t.solo = false;
        if i == ti {
            t.mute = false;
        } else if t.kind != TrackKind::Bus {
            t.mute = true;
        }
    }
    s
}

/// Tracks that become stems: unmuted, not buses, with clips.
pub fn stem_tracks(s: &Session) -> Vec<usize> {
    s.tracks
        .iter()
        .enumerate()
        .filter(|(_, t)| !t.mute && t.kind != TrackKind::Bus && (!t.clips.is_empty() || !t.midi.is_empty()))
        .map(|(i, _)| i)
        .collect()
}

impl Project {
    /// Moves the selected clips `dt` seconds as one undo step (the
    /// earliest stops at zero; locked clips stay). False when nothing moved.
    pub fn nudge(&mut self, dt: f64) -> bool {
        let ids: Vec<ClipId> = self
            .selected()
            .iter()
            .copied()
            .filter(|&id| self.clip(id).is_some_and(|c| !c.props.locked))
            .collect();
        if ids.is_empty() || dt == 0.0 {
            return false;
        }
        let earliest = ids.iter().filter_map(|&id| self.clip(id)).map(|c| c.start).fold(f64::MAX, f64::min);
        let dt = dt.max(-earliest);
        if dt.abs() < 1e-12 {
            return false;
        }
        self.edit(if ids.len() > 1 { "Nudge clips" } else { "Nudge clip" }, |s| {
            for id in &ids {
                if let Some((ti, ci)) = s.find_clip(*id) {
                    let c = &mut s.tracks[ti].clips[ci];
                    c.start = (c.start + dt).max(0.0);
                }
            }
        })
    }

    /// Takes the selected clips out and closes their gaps on their tracks.
    pub fn ripple_delete_clips(&mut self) -> bool {
        let ids = self.selected().to_vec();
        if ids.is_empty() {
            return false;
        }
        self.select(None);
        self.edit("Ripple delete", |s| s.ripple_delete_clips(&ids))
    }

    /// Cuts the time selection out of one track (or every track).
    pub fn ripple_delete_time(&mut self, track: Option<TrackId>) -> bool {
        let Some((a, b)) = self.selection() else {
            return false;
        };
        let ok = self.edit("Ripple delete", |s| match track {
            Some(t) => s.ripple_delete_time(a, b, Some(&[t])),
            None => s.ripple_delete_time(a, b, None),
        });
        if ok {
            self.clear_selection();
            self.set_cursor(a);
        }
        ok
    }

    /// Closes the empty gap on `track` around time `t`.
    pub fn ripple_delete_gap(&mut self, track: TrackId, t: f64) -> bool {
        self.edit("Ripple delete gap", |s| {
            s.ripple_delete_gap(track, t);
        })
    }

    /// Trim Start (or End) to Playhead.
    pub fn trim_to_cursor(&mut self, clip: ClipId, start: bool) -> bool {
        let t = self.cursor();
        self.edit("Trim", |s| {
            if start {
                s.trim_start_to(clip, t);
            } else {
                s.trim_end_to(clip, t);
            }
        })
    }

    /// Fade In / Fade Out: a quarter of the clip (at most 1 s); 0 removes it.
    pub fn quick_fade(&mut self, clip: ClipId, fade_in: bool, on: bool) -> bool {
        let label = match (fade_in, on) {
            (true, true) => "Fade in",
            (false, true) => "Fade out",
            (true, false) => "Fade in",
            (false, false) => "Fade out",
        };
        self.edit_clip(clip, label, |c| {
            let len = if on { (c.length / 4.0).min(1.0) } else { 0.0 };
            if fade_in {
                c.fade_in = len.min(c.length - c.fade_out);
            } else {
                c.fade_out = len.min(c.length - c.fade_in);
            }
        })
    }

    /// Swap Stereo Channels (or Split Stereo to Center Mono) for the
    /// track's two-channel clips: their Source Channels change, the audio
    /// is not rewritten. Returns how many clips changed.
    pub fn set_stereo(&mut self, track: TrackId, swap: bool) -> usize {
        let map = if swap {
            vec![ChannelSend { left: 0.0, right: 1.0 }, ChannelSend { left: 1.0, right: 0.0 }]
        } else {
            vec![ChannelSend { left: 0.5, right: 0.5 }, ChannelSend { left: 0.5, right: 0.5 }]
        };
        let mut n = 0;
        let label = if swap { "Swap stereo channels" } else { "Split stereo to center mono" };
        self.edit(label, |s| {
            let stereo: Vec<u64> = s.media.iter().filter(|m| m.channels == 2).map(|m| m.id).collect();
            if let Some(t) = s.track_mut(track) {
                for c in t.clips.iter_mut().filter(|c| stereo.contains(&c.media)) {
                    c.props.channel_map = Some(map.clone());
                    n += 1;
                }
            }
        });
        n
    }

    pub fn delete_empty_tracks(&mut self) -> bool {
        self.edit("Delete empty tracks", |s| {
            s.delete_empty_tracks();
        })
    }

    // --- Automation --------------------------------------------------------------

    pub fn set_automation_mode(&mut self, track: TrackId, mode: AutomationMode) -> bool {
        self.edit_track(track, "Automation mode", |t| t.automation = mode)
    }

    /// Shows a track's lanes over its clips (adding a Volume lane when it
    /// has none).
    pub fn show_lanes(&mut self, track: TrackId, on: bool) -> bool {
        // Upstream's toggle_lanes: a track with no lane gets a Volume lane.
        let none = self.session.tracks.iter().any(|t| t.id == track && t.lanes.is_empty());
        let label = match (on, none) {
            (true, true) => "Add Automation Lane",
            (true, false) => "Show Lanes",
            _ => "Hide Lanes",
        };
        self.edit_track(track, label, |t| {
            t.show_lanes = on;
            if on && t.lanes.is_empty() {
                t.lanes.push(Lane::new(LaneTarget::Volume));
            }
        })
    }

    /// Adds a lane for `target` (none if there is one already); returns
    /// its index.
    pub fn add_lane(&mut self, owner: impl Into<LaneOwner> + Copy, target: LaneTarget) -> Option<usize> {
        if let Some(i) = lanes_of(&self.session, owner)?.iter().position(|l| l.target == target) {
            return Some(i);
        }
        let mut index = None;
        self.edit("Add Automation Lane", |s| {
            if let Some(ls) = lanes_of_mut(s, owner) {
                ls.push(Lane::new(target));
                index = Some(ls.len() - 1);
            }
            if let LaneOwner::Track(id) = owner.into() {
                if let Some(t) = s.track_mut(id) {
                    t.show_lanes = true;
                }
            }
        });
        index
    }

    pub fn remove_lane(&mut self, owner: impl Into<LaneOwner> + Copy, lane: usize) -> bool {
        let label = if is_clip(owner) { "Remove Clip Automation" } else { "Remove lane" };
        self.edit(label, |s| {
            if let Some(ls) = lanes_of_mut(s, owner) {
                if lane < ls.len() {
                    ls.remove(lane);
                }
            }
        })
    }

    pub fn set_lane_enabled(&mut self, owner: impl Into<LaneOwner> + Copy, lane: usize, on: bool) -> bool {
        self.edit(if on { "Lane on" } else { "Lane off" }, |s| {
            if let Some(l) = lanes_of_mut(s, owner).and_then(|ls| ls.get_mut(lane)) {
                l.enabled = on;
            }
        })
    }

    /// Adds a point; returns its index (points stay in time order).
    pub fn add_point(&mut self, owner: impl Into<LaneOwner> + Copy, lane: usize, t: f64, v: f64) -> Option<usize> {
        let mut index = None;
        let range = lanes_of(&self.session, owner)
            .and_then(|ls| ls.get(lane))
            .map(|l| lane_range(&self.session, owner, &l.target));
        let label = if is_clip(owner) { "Add Clip Automation Point" } else { "Add Automation Point" };
        self.edit(label, |s| {
            if let Some(l) = lanes_of_mut(s, owner).and_then(|ls| ls.get_mut(lane)) {
                let (lo, hi) = range.unwrap_or((0.0, 1.0));
                let p = LanePoint { time: t.max(0.0), value: v.clamp(lo, hi), curve: Curve::Linear };
                let i = l.points.partition_point(|q| q.time <= p.time);
                l.points.insert(i, p);
                index = Some(i);
            }
        });
        index
    }

    /// Moves a point (live: inside begin_live / end_drag). It stays
    /// between its neighbours. Returns its index.
    pub fn move_point(&mut self, owner: impl Into<LaneOwner> + Copy, lane: usize, index: usize, t: f64, v: f64) -> usize {
        let Some(range) = lanes_of(&self.session, owner)
            .and_then(|ls| ls.get(lane))
            .map(|l| lane_range(&self.session, owner, &l.target))
        else {
            return index;
        };
        let Some(l) = lanes_of_mut(&mut self.session, owner).and_then(|ls| ls.get_mut(lane)) else {
            return index;
        };
        if index >= l.points.len() {
            return index;
        }
        let (lo, hi) = range;
        let before = if index > 0 { l.points[index - 1].time } else { 0.0 };
        let after = l.points.get(index + 1).map_or(f64::MAX, |p| p.time);
        let p = &mut l.points[index];
        p.time = t.clamp(before, after).max(0.0);
        p.value = v.clamp(lo, hi);
        self.changed();
        index
    }

    pub fn delete_point(&mut self, owner: impl Into<LaneOwner> + Copy, lane: usize, index: usize) -> bool {
        let label = if is_clip(owner) { "Remove Clip Automation Point" } else { "Remove Automation Point" };
        self.edit(label, |s| {
            if let Some(l) = lanes_of_mut(s, owner).and_then(|ls| ls.get_mut(lane)) {
                if index < l.points.len() {
                    l.points.remove(index);
                }
            }
        })
    }

    pub fn set_point_curve(&mut self, owner: impl Into<LaneOwner> + Copy, lane: usize, index: usize, curve: Curve) -> bool {
        let label = if is_clip(owner) { "Edit Clip Automation" } else { "Edit Automation" };
        self.edit(label, |s| {
            if let Some(p) = lanes_of_mut(s, owner).and_then(|ls| ls.get_mut(lane)).and_then(|l| l.points.get_mut(index)) {
                p.curve = curve;
            }
        })
    }

    /// A lane for value `param` of the owner's effect in slot `slot`.
    pub fn add_effect_lane(&mut self, owner: impl Into<LaneOwner> + Copy, slot: usize, param: usize) -> Option<usize> {
        let s = chain_of(&self.session, owner)?.get(slot)?.clone();
        let ext = s.ext_id.clone()?;
        let key = crate::fx::fx_info(&s.effect).and_then(|i| i.params.get(param).map(|p| p.key.to_string()));
        self.add_lane(owner, LaneTarget::Effect { slot: ext, param, key })
    }

    pub fn clear_lane(&mut self, owner: impl Into<LaneOwner> + Copy, lane: usize) -> bool {
        self.edit("Clear lane", |s| {
            if let Some(l) = lanes_of_mut(s, owner).and_then(|ls| ls.get_mut(lane)) {
                l.points.clear();
            }
        })
    }
}

/// Whose effects rack: a track's, the master's or a clip's.
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub enum RackOwner {
    Track(TrackId),
    Master,
    Clip(ClipId),
}

impl Project {
    pub fn chain(&self, r: RackOwner) -> Option<(&Vec<af2_core::EffectSlot>, af2_core::Rack)> {
        let s = &self.session;
        match r {
            RackOwner::Master => Some((&s.master_chain, s.master_rack)),
            RackOwner::Track(id) => s.tracks.iter().find(|t| t.id == id).map(|t| (&t.chain, t.rack)),
            RackOwner::Clip(id) => self.clip(id).map(|c| (&c.props.chain, c.props.rack)),
        }
    }

    /// The chain and rack controls of `r`, to change in place.
    pub fn chain_mut(&mut self, r: RackOwner) -> Option<(&mut Vec<af2_core::EffectSlot>, &mut af2_core::Rack)> {
        let s = &mut self.session;
        match r {
            RackOwner::Master => Some((&mut s.master_chain, &mut s.master_rack)),
            RackOwner::Track(id) => s.track_mut(id).map(|t| (&mut t.chain, &mut t.rack)),
            RackOwner::Clip(id) => {
                let (ti, ci) = s.find_clip(id)?;
                let c = &mut s.tracks[ti].clips[ci];
                Some((&mut c.props.chain, &mut c.props.rack))
            }
        }
    }

    pub fn edit_chain(&mut self, r: RackOwner, label: &str, f: impl FnOnce(&mut Vec<af2_core::EffectSlot>, &mut af2_core::Rack)) -> bool {
        let before = self.session.clone();
        if let Some((c, k)) = self.chain_mut(r) {
            f(c, k);
        }
        let changed = before != self.session;
        self.commit(label, before);
        changed
    }

    /// Adds effect `id` at the end of the rack (16 at most); its index.
    pub fn add_effect(&mut self, r: RackOwner, id: &str) -> Option<usize> {
        if self.chain(r)?.0.len() >= af2_core::session::CHAIN_SLOTS {
            return None;
        }
        let mut at = None;
        self.edit_chain(r, "Add effect", |c, _| {
            c.push(crate::fx::new_slot(id));
            at = Some(c.len() - 1);
        });
        at
    }

    pub fn remove_effect(&mut self, r: RackOwner, i: usize) -> bool {
        self.edit_chain(r, "Effects rack", |c, _| {
            if i < c.len() {
                c.remove(i);
            }
        })
    }

    pub fn move_effect(&mut self, r: RackOwner, from: usize, to: usize) -> bool {
        self.edit_chain(r, "Effects rack", |c, _| {
            if from < c.len() && to < c.len() {
                let s = c.remove(from);
                c.insert(to, s);
            }
        })
    }

    pub fn set_effect_bypass(&mut self, r: RackOwner, i: usize, off: bool) -> bool {
        self.edit_chain(r, "Bypass", |c, _| {
            if let Some(s) = c.get_mut(i) {
                s.bypass = off;
            }
        })
    }

    /// Live (inside begin_live / end_drag).
    pub fn set_effect_values(&mut self, r: RackOwner, i: usize, values: &[f32]) {
        if let Some(s) = self.chain_mut(r).and_then(|(c, _)| c.get_mut(i)) {
            let ctl = crate::fx::controls(&s.effect);
            s.values = values
                .iter()
                .enumerate()
                .map(|(k, v)| ctl.get(k).map_or(*v, |c| v.clamp(c.min, c.max)))
                .collect();
        }
        self.changed();
    }

    /// Live: the rack's power, gains and mix.
    pub fn set_rack(&mut self, r: RackOwner, rack: af2_core::Rack) {
        if let Some((_, k)) = self.chain_mut(r) {
            *k = rack;
        }
        self.changed();
    }

    /// A whole chain in place of the rack's (a preset), one undo step.
    pub fn set_chain(&mut self, r: RackOwner, chain: Vec<af2_core::EffectSlot>, label: &str) -> bool {
        self.edit_chain(r, label, |c, _| *c = chain)
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    use af2_core::Session;

    fn project() -> Project {
        let mut p = Project::new(Session::new("T", 48_000, 3));
        let m = p.media_for("a", Some("/a.wav".into()), 4.0, 48_000, 2);
        for (row, start) in [(0, 0.0), (0, 5.0), (1, 2.0)] {
            let before = p.session.clone();
            p.add_clip(before, row, m, start);
        }
        p
    }

    fn starts(p: &Project, ti: usize) -> Vec<f64> {
        p.session.tracks[ti].clips.iter().map(|c| c.start).collect()
    }

    #[test]
    fn nudge_stops_at_zero_and_skips_locked() {
        let mut p = project();
        let a = p.session.tracks[0].clips[0].id;
        let b = p.session.tracks[0].clips[1].id;
        p.select(Some(b));
        p.toggle(a);
        assert!(p.nudge(0.5));
        assert_eq!(starts(&p, 0), vec![0.5, 5.5]);
        assert!(p.nudge(-2.0), "stops at zero");
        assert_eq!(starts(&p, 0), vec![0.0, 5.0]);
        assert!(!p.nudge(-1.0));
        p.edit_clip(a, "Lock", |c| c.props.locked = true);
        p.nudge(1.0);
        assert_eq!(starts(&p, 0), vec![0.0, 6.0]);
    }

    #[test]
    fn ripple_deletes() {
        let mut p = project();
        let a = p.session.tracks[0].clips[0].id;
        p.select(Some(a));
        assert!(p.ripple_delete_clips());
        assert_eq!(starts(&p, 0), vec![1.0], "the one after moved back 4 s");
        // A time selection out of every track.
        let mut p = project();
        p.set_selection(1.0, 2.0);
        assert!(p.ripple_delete_time(None));
        assert_eq!(p.session.tracks[0].clips.len(), 3, "split around the cut");
        assert!((p.session.tracks[1].clips[0].start - 1.0).abs() < 1e-9);
        assert_eq!(p.selection(), None);
        // A gap.
        let mut p = project();
        let t0 = p.session.tracks[0].id;
        assert!(p.ripple_delete_gap(t0, 4.5));
        assert_eq!(starts(&p, 0), vec![0.0, 4.0]);
    }

    #[test]
    fn trims_fades_and_stereo_maps() {
        let mut p = project();
        let a = p.session.tracks[0].clips[0].id;
        p.set_cursor(1.0);
        assert!(p.trim_to_cursor(a, true));
        p.set_cursor(3.0);
        assert!(p.trim_to_cursor(a, false));
        let c = p.clip(a).unwrap().clone();
        assert_eq!((c.start, c.length, c.offset), (1.0, 2.0, 1.0));
        assert!(p.quick_fade(a, true, true));
        assert_eq!(p.clip(a).unwrap().fade_in, 0.5);
        p.quick_fade(a, true, false);
        assert_eq!(p.clip(a).unwrap().fade_in, 0.0);
        let t0 = p.session.tracks[0].id;
        assert_eq!(p.set_stereo(t0, true), 2);
        assert_eq!(p.clip(a).unwrap().props.channel_map.as_ref().unwrap()[0].right, 1.0);
        assert!(p.delete_empty_tracks());
        assert_eq!(p.session.tracks.len(), 2);
    }

    #[test]
    fn stems_and_one_track_alone() {
        let mut p = project();
        let bus = p.add_track(TrackKind::Bus);
        p.session.tracks[1].solo = true;
        assert_eq!(stem_tracks(&p.session), vec![0, 1]);
        let alone = only_track(&p.session, 0);
        assert!(!alone.tracks[0].mute && alone.tracks[1].mute && !alone.tracks[1].solo);
        assert!(!alone.tracks.iter().find(|t| t.id == bus).unwrap().mute, "buses stay");
    }

    #[test]
    fn racks_add_move_bypass_and_effect_lanes_use_the_values_range() {
        let mut p = project();
        let t0 = p.session.tracks[0].id;
        let r = RackOwner::Track(t0);
        let gain = af2_fx::effects::dynamics::GAIN;
        assert_eq!(p.add_effect(r, gain), Some(0));
        assert_eq!(p.add_effect(r, "af.reverb"), Some(1));
        assert!(p.move_effect(r, 1, 0));
        assert_eq!(p.chain(r).unwrap().0[0].effect, "af.reverb");
        assert!(p.set_effect_bypass(r, 0, true));
        p.begin_live();
        let mut v = crate::fx::defaults(gain);
        v[0] = 999.0;
        p.set_effect_values(r, 1, &v);
        p.end_drag("Effect settings");
        let max = crate::fx::controls(gain)[0].max;
        assert_eq!(p.chain(r).unwrap().0[1].values[0], max, "kept in range");
        assert_eq!(p.undo_label(), Some("Effect settings"));
        // An automation lane on the Gain's first value covers its range.
        let lane = p.add_effect_lane(Owner::Track(t0), 1, 0).unwrap();
        let (lo, hi) = lane_range(&p.session, Owner::Track(t0), &p.session.tracks[0].lanes[lane].target);
        assert_eq!((lo as f32, hi as f32), (crate::fx::controls(gain)[0].min, max));
        assert!(lane_label(&p.session, Owner::Track(t0), &p.session.tracks[0].lanes[lane].target).contains(':'));
        let i = p.add_point(Owner::Track(t0), lane, 1.0, lo - 50.0).unwrap();
        assert_eq!(p.session.tracks[0].lanes[lane].points[i].value, lo);
        // Clip and master racks.
        let c = p.session.tracks[0].clips[0].id;
        assert_eq!(p.add_effect(RackOwner::Clip(c), gain), Some(0));
        assert_eq!(p.add_effect(RackOwner::Master, gain), Some(0));
        for _ in 0..20 {
            p.add_effect(RackOwner::Master, gain);
        }
        assert_eq!(p.chain(RackOwner::Master).unwrap().0.len(), 16, "sixteen slots");
    }

    #[test]
    fn lane_points_stay_in_order_and_in_range() {
        let mut p = project();
        let t0 = p.session.tracks[0].id;
        let owner = Owner::Track(t0);
        assert!(p.show_lanes(t0, true));
        assert_eq!(p.session.tracks[0].lanes[0].target, LaneTarget::Volume);
        assert_eq!(p.add_point(owner, 0, 2.0, -6.0), Some(0));
        assert_eq!(p.add_point(owner, 0, 1.0, 99.0), Some(0));
        let pts = &p.session.tracks[0].lanes[0].points;
        assert_eq!((pts[0].time, pts[0].value), (1.0, 12.0), "clamped to the lane's range");
        // A moved point can't pass its neighbours.
        p.begin_live();
        p.move_point(owner, 0, 0, 5.0, -3.0);
        p.end_drag("Move point");
        assert_eq!(p.session.tracks[0].lanes[0].points[0].time, 2.0);
        assert_eq!(p.undo_label(), Some("Move point"));
        assert!(p.set_point_curve(owner, 0, 1, Curve::Hold));
        assert!(p.delete_point(owner, 0, 0));
        assert_eq!(p.session.tracks[0].lanes[0].points.len(), 1);
        let pan = p.add_lane(owner, LaneTarget::Pan).unwrap();
        assert_eq!(pan, 1);
        assert_eq!(p.add_lane(owner, LaneTarget::Pan), Some(1), "no second Pan lane");
        assert!(p.set_automation_mode(t0, AutomationMode::Touch));
        assert_eq!(p.add_lane(Owner::Master, LaneTarget::Volume), Some(0));
        assert!(p.remove_lane(owner, pan));
    }
}
