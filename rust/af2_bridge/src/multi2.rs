// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.
// Adapted from AudiForm 2's app/src/mixing.rs (automation writing while
// playing), app/src/clip_props.rs (clip properties), app/src/export.rs
// (stems, bounce to track, mixdown to a new file) and app/src/sessions.rs
// (sessions set aside), © The Audiform2 contributors, GPL-3.0-or-later.

//! The rest of the Multitrack through the bridge: automation lanes and
//! writing them while the session plays, clip properties, track and
//! master options, ripple deletes and nudges, stems, bounces, and more
//! than one open session.

use std::collections::HashMap;
use std::path::{Path, PathBuf};
use std::time::Instant;

use af2_appcore::project_ops::{lanes_of, only_track, stem_tracks, LaneOwner};
use af2_appcore::Project;
use af2_core::automation::{apply, AutoWriter, AutomationMode, Curve, LaneTarget, Owner, Written};
use af2_core::session::{ChannelSend, StretchKind, StretchMode};
use af2_core::{AudioBuffer, ClipId, MediaId, Session, TrackId};
use af2_engine::mix::LaneKind;

use crate::ffi::{ClipLine, ClipProps, LaneInfo, MasterOpts, TrackOptions};
use crate::Editor;

/// Automation being written while the session plays.
#[derive(Default)]
pub struct Writing {
    pub writer: AutoWriter,
    /// The session as the pass began (its undo step).
    before: Option<Session>,
    /// Stretches finished during the pass (a Touch let go).
    done: Vec<Written>,
    /// Lanes the engine plays from their live control now.
    live: Vec<(Owner, LaneTarget)>,
    born: Option<Instant>,
    /// Written points landed in the session since the last poll.
    pub landed: bool,
}

/// Nothing done to a session yet (upstream's front_is_blank).
fn front_is_blank(p: &Project) -> bool {
    p.path.is_none()
        && !p.dirty
        && !p.can_undo()
        && p.session.markers.is_empty()
        && p.session.tracks.iter().all(|t| t.clips.is_empty() && t.midi.is_empty())
}

/// A session set aside, with the files its media play.
pub struct Parked {
    pub project: Project,
    pub media_docs: HashMap<MediaId, u64>,
}

/// A lane owner as the UI names it: a track id, -1 the master, -2 - id a
/// clip (its points shown on the timeline, kept from its left edge).
fn owner_of(owner: i64) -> LaneOwner {
    if owner <= -2 {
        LaneOwner::Clip((-owner - 2) as ClipId)
    } else if owner < 0 {
        LaneOwner::Master
    } else {
        LaneOwner::Track(owner as TrackId)
    }
}

fn target_code(t: &LaneTarget) -> u8 {
    match t {
        LaneTarget::Volume => 0,
        LaneTarget::Pan => 1,
        LaneTarget::Mute => 2,
        LaneTarget::Effect { .. } => 3,
        _ => 255,
    }
}

fn target_of(code: u8) -> Option<LaneTarget> {
    Some(match code {
        0 => LaneTarget::Volume,
        1 => LaneTarget::Pan,
        2 => LaneTarget::Mute,
        _ => return None,
    })
}

/// A lane's control as it is now: the fader, the pan, the effect's value.
fn control_value(s: &Session, o: LaneOwner, target: &LaneTarget) -> f64 {
    match (o, target) {
        (LaneOwner::Master, LaneTarget::Volume) => s.master_db as f64,
        (LaneOwner::Track(id), LaneTarget::Volume) => s.tracks.iter().find(|t| t.id == id).map_or(0.0, |t| t.volume_db as f64),
        (LaneOwner::Track(id), LaneTarget::Pan) => s.tracks.iter().find(|t| t.id == id).map_or(0.0, |t| t.pan as f64),
        // A clip's volume lane is on top of its gain; its pan from the middle.
        (LaneOwner::Clip(_), LaneTarget::Volume | LaneTarget::Pan) => 0.0,
        (_, LaneTarget::Effect { slot, param, .. }) => af2_appcore::project_ops::chain_of(s, o)
            .and_then(|c| c.iter().find(|x| x.ext_id.as_deref() == Some(slot.as_str())))
            .and_then(|x| x.values.get(*param))
            .map_or(0.0, |v| *v as f64),
        _ => target.range().0,
    }
}

fn curve_code(c: Curve) -> f64 {
    match c {
        Curve::Linear => 0.0,
        Curve::Hold => 1.0,
        Curve::Spline => 2.0,
    }
}

fn mode_code(m: AutomationMode) -> u8 {
    AutomationMode::ALL.iter().position(|x| *x == m).unwrap_or(0) as u8
}

impl Editor {
    fn proj(&self) -> Option<&Project> {
        self.multi.project.as_ref()
    }

    fn proj_mut(&mut self) -> Option<&mut Project> {
        self.multi.project.as_mut()
    }

    /// After an edit made here: as multi.rs's own edits.
    fn edited_mt(&mut self, changed: bool) -> bool {
        if changed && self.multitrack {
            self.program = None;
            if self.is_playing() {
                self.refresh_program();
                self.follow_end();
            }
        }
        changed
    }

    // --- Commands ---------------------------------------------------------------

    pub(crate) fn mt_nudge(&mut self, dt: f64) -> bool {
        let ok = self.proj_mut().is_some_and(|p| p.nudge(dt));
        self.edited_mt(ok)
    }

    pub(crate) fn mt_ripple_delete_clips(&mut self) -> bool {
        let ok = self.proj_mut().is_some_and(|p| p.ripple_delete_clips());
        self.edited_mt(ok)
    }

    /// The time selection out of one track (`track` >= 0) or every track.
    pub(crate) fn mt_ripple_delete_time(&mut self, track: i64) -> bool {
        let ok = self
            .proj_mut()
            .is_some_and(|p| p.ripple_delete_time((track >= 0).then_some(track as TrackId)));
        self.edited_mt(ok)
    }

    pub(crate) fn mt_ripple_delete_gap(&mut self, track: u64, t: f64) -> bool {
        let ok = self.proj_mut().is_some_and(|p| p.ripple_delete_gap(track, t));
        self.edited_mt(ok)
    }

    pub(crate) fn mt_trim_to_cursor(&mut self, clip: u64, start: bool) -> bool {
        let ok = self.proj_mut().is_some_and(|p| p.trim_to_cursor(clip, start));
        self.edited_mt(ok)
    }

    pub(crate) fn mt_quick_fade(&mut self, clip: u64, fade_in: bool, on: bool) -> bool {
        let ok = self.proj_mut().is_some_and(|p| p.quick_fade(clip, fade_in, on));
        self.edited_mt(ok)
    }

    pub(crate) fn mt_set_stereo(&mut self, track: u64, swap: bool) -> u32 {
        let n = self.proj_mut().map_or(0, |p| p.set_stereo(track, swap));
        self.edited_mt(n > 0);
        n as u32
    }

    pub(crate) fn mt_delete_empty_tracks(&mut self) -> bool {
        let ok = self.proj_mut().is_some_and(|p| p.delete_empty_tracks());
        self.edited_mt(ok)
    }

    // --- Track and master options ------------------------------------------------

    pub(crate) fn mt_track_options(&self, track: u64) -> TrackOptions {
        let t = self.proj().and_then(|p| p.session.tracks.iter().find(|t| t.id == track));
        TrackOptions {
            mono: t.is_some_and(|t| t.mono),
            polarity: t.is_some_and(|t| t.polarity),
            solo_safe: t.is_some_and(|t| t.solo_safe),
            automation: t.map_or(0, |t| mode_code(t.automation)),
            show_lanes: t.is_some_and(|t| t.show_lanes),
            stereo_clips: t.map_or(0, |t| {
                let s = &self.proj().unwrap().session;
                t.clips.iter().filter(|c| s.media(c.media).is_some_and(|m| m.channels == 2)).count() as u32
            }),
        }
    }

    /// `which`: 0 mono, 1 polarity, 2 solo safe.
    pub(crate) fn mt_set_track_flag(&mut self, track: u64, which: u8, on: bool) -> bool {
        let label = match which {
            0 => "Fold to Mono",
            1 => "Polarity",
            _ => "Solo Safe",
        };
        let ok = self.proj_mut().is_some_and(|p| {
            p.edit_track(track, label, |t| match which {
                0 => t.mono = on,
                1 => t.polarity = on,
                _ => t.solo_safe = on,
            })
        });
        self.edited_mt(ok)
    }

    pub(crate) fn mt_master_opts(&self) -> MasterOpts {
        let s = self.proj().map(|p| &p.session);
        MasterOpts {
            db: s.map_or(0.0, |s| s.master_db),
            pan: s.map_or(0.0, |s| s.master_pan),
            mono: s.is_some_and(|s| s.master_mono),
            invert: s.is_some_and(|s| s.master_invert),
        }
    }

    /// Live (between mt_begin_live and mt_end_drag).
    pub(crate) fn mt_set_master_pan(&mut self, pan: f32) {
        if let Some(p) = self.proj_mut() {
            p.session.master_pan = pan.clamp(-1.0, 1.0);
            p.changed();
        }
        self.send_master_opts();
    }

    pub(crate) fn mt_set_master_flag(&mut self, invert: bool, on: bool) -> bool {
        let label = "Master";
        let ok = self.proj_mut().is_some_and(|p| {
            p.edit(label, |s| {
                if invert {
                    s.master_invert = on;
                } else {
                    s.master_mono = on;
                }
            })
        });
        self.send_master_opts();
        ok
    }

    fn send_master_opts(&mut self) {
        let Some(s) = self.proj().map(|p| (p.session.master_pan, p.session.master_mono, p.session.master_invert)) else {
            return;
        };
        if self.multitrack {
            if let Some(e) = &mut self.engine {
                e.set_master_opts(s.0, s.1, s.2);
            }
        }
    }

    // --- Clip properties ---------------------------------------------------------

    pub(crate) fn mt_clip_props(&self, clip: u64) -> ClipProps {
        let p = self.proj();
        let c = p.and_then(|p| p.clip(clip));
        let channels = c
            .and_then(|c| p.unwrap().session.media(c.media))
            .map_or(0, |m| m.channels as u32);
        let Some(c) = c else {
            return ClipProps::default();
        };
        let map = c
            .props
            .channel_map
            .clone()
            .unwrap_or_else(|| af2_core::session::usual_channel_map(channels as usize));
        ClipProps {
            name: c.name.clone(),
            has_color: c.props.color.is_some(),
            color: c.props.color.map_or(0, |k| (k[0] as u32) << 16 | (k[1] as u32) << 8 | k[2] as u32),
            gain_db: c.gain_db,
            muted: c.muted,
            locked: c.props.locked,
            reversed: c.props.reversed,
            inverted: c.props.inverted,
            fade_in: c.fade_in,
            fade_out: c.fade_out,
            fade_in_skew: c.props.fade_in_skew,
            fade_out_skew: c.props.fade_out_skew,
            fade_in_bell: c.props.fade_in_bell,
            fade_out_bell: c.props.fade_out_bell,
            stretch_mode: match c.props.stretch.mode {
                StretchMode::Off => 0,
                StretchMode::Live => 1,
                StretchMode::Rendered => 2,
            },
            stretch_kind: match c.props.stretch.kind {
                StretchKind::Monophonic => 0,
                StretchKind::Polyphonic => 1,
                StretchKind::Varispeed => 2,
            },
            ratio: c.props.stretch.ratio,
            pitch: c.props.stretch.pitch,
            preserve_formants: c.props.stretch.preserve_formants,
            has_map: c.props.channel_map.is_some(),
            channel_map: map.iter().flat_map(|s| [s.left, s.right]).collect(),
            file_channels: channels,
            length: c.length,
        }
    }

    /// Applies the Clip Properties window's settings as one undo step.
    /// A new stretch ratio keeps the clip's span of its file (its length
    /// on the timeline follows).
    pub(crate) fn mt_set_clip_props(&mut self, clip: u64, v: ClipProps) -> bool {
        let ok = self.proj_mut().is_some_and(|p| {
            p.edit_clip(clip, "Clip properties", |c| {
                c.name = v.name.clone();
                c.props.color = v
                    .has_color
                    .then_some([(v.color >> 16) as u8, (v.color >> 8) as u8, v.color as u8]);
                c.gain_db = v.gain_db.clamp(-96.0, 24.0);
                c.muted = v.muted;
                c.props.locked = v.locked;
                c.props.reversed = v.reversed;
                c.props.inverted = v.inverted;
                let src = c.source_len();
                c.props.stretch.mode = match v.stretch_mode {
                    1 => StretchMode::Live,
                    2 => StretchMode::Rendered,
                    _ => StretchMode::Off,
                };
                c.props.stretch.kind = match v.stretch_kind {
                    1 => StretchKind::Polyphonic,
                    2 => StretchKind::Varispeed,
                    _ => StretchKind::Monophonic,
                };
                c.props.stretch.ratio = v.ratio.clamp(0.25, 4.0);
                c.props.stretch.pitch = v.pitch.clamp(-24.0, 24.0);
                c.props.stretch.preserve_formants = v.preserve_formants;
                let new_len = src * c.props.stretch.applied_ratio();
                if (new_len - c.length).abs() > 1e-9 {
                    c.scale_lanes(new_len / c.length.max(1e-9));
                    c.length = new_len;
                }
                c.fade_in = v.fade_in.clamp(0.0, c.length);
                c.fade_out = v.fade_out.clamp(0.0, c.length - c.fade_in);
                c.props.fade_in_skew = v.fade_in_skew.clamp(-100.0, 100.0);
                c.props.fade_out_skew = v.fade_out_skew.clamp(-100.0, 100.0);
                c.props.fade_in_bell = v.fade_in_bell;
                c.props.fade_out_bell = v.fade_out_bell;
                c.props.channel_map = v.has_map.then(|| {
                    v.channel_map
                        .as_chunks::<2>().0.iter()
                        .map(|w| ChannelSend { left: w[0].clamp(-1.0, 1.0), right: w[1].clamp(-1.0, 1.0) })
                        .collect()
                });
            })
        });
        self.edited_mt(ok)
    }

    // --- Automation lanes --------------------------------------------------------

    pub(crate) fn mt_lanes(&self, owner: i64) -> Vec<LaneInfo> {
        let Some(p) = self.proj() else { return Vec::new() };
        let o = owner_of(owner);
        let Some(lanes) = lanes_of(&p.session, o) else {
            return Vec::new();
        };
        lanes.iter().map(|l| self.lane_info(&p.session, o, l)).collect()
    }

    /// One lane as the UI draws it.
    fn lane_info(&self, s: &Session, o: LaneOwner, l: &af2_core::automation::Lane) -> LaneInfo {
        let off = self.lane_offset(o);
        let ((lo, hi), label) = self.lane_view(o, &l.target);
        let value = control_value(s, o, &l.target);
        // While written, the lane shows what is being written.
        let draft = self
            .multi
            .writing
            .writer
            .drafts()
            .find(|(ow, t, _)| LaneOwner::from(*ow) == o && **t == l.target)
            .map(|(_, _, pts)| pts.to_vec());
        LaneInfo {
            target: target_code(&l.target),
            label,
            enabled: l.enabled,
            min: lo,
            max: hi,
            points: l.points.iter().flat_map(|q| [q.time + off, q.value, curve_code(q.curve)]).collect(),
            draft: draft.unwrap_or_default().iter().flat_map(|q| [q.time, q.value]).collect(),
            value,
        }
    }

    /// The lines an audio clip shows with Enable Clip Keyframe Editing on
    /// (upstream's clip_lanes.rs clip_lines_shown, by default): its volume
    /// and pan, made or not yet (lane -1: the first point makes it), then
    /// any other lane it has points on. No pan in a 3D Space session.
    pub(crate) fn mt_clip_lines(&self, clip: u64) -> Vec<ClipLine> {
        let Some(p) = self.proj() else { return Vec::new() };
        let o = LaneOwner::Clip(clip as ClipId);
        let Some(lanes) = lanes_of(&p.session, o) else { return Vec::new() };
        let mut want = vec![LaneTarget::Volume];
        if p.session.space.is_none() {
            want.push(LaneTarget::Pan);
        }
        for l in lanes {
            if !l.points.is_empty() && !want.contains(&l.target) {
                want.push(l.target.clone());
            }
        }
        want.iter()
            .map(|t| match lanes.iter().position(|l| l.target == *t) {
                Some(i) => ClipLine { lane: i as i32, info: self.lane_info(&p.session, o, &lanes[i]) },
                None => {
                    let ((lo, hi), label) = self.lane_view(o, t);
                    ClipLine {
                        lane: -1,
                        info: LaneInfo {
                            target: target_code(t),
                            label,
                            enabled: true,
                            min: lo,
                            max: hi,
                            points: Vec::new(),
                            draft: Vec::new(),
                            value: control_value(&p.session, o, t),
                        },
                    }
                }
            })
            .collect()
    }

    /// A point on clip `clip`'s `target` line (0 volume, 1 pan), its lane
    /// made first when it has none: one undo step. [lane, point], or
    /// empty when nothing was added.
    pub(crate) fn mt_add_clip_point(&mut self, clip: u64, target: u8, t: f64, v: f64) -> Vec<i32> {
        let Some(target) = target_of(target) else { return Vec::new() };
        let o = LaneOwner::Clip(clip as ClipId);
        let t = (t - self.lane_offset(o)).max(0.0);
        let Some(p) = self.proj_mut() else { return Vec::new() };
        if lanes_of(&p.session, o).is_none() {
            return Vec::new();
        }
        let (lo, hi) = af2_appcore::project_ops::lane_range(&p.session, o, &target);
        let mut out = Vec::new();
        p.edit("Add Clip Automation Point", |s| {
            let Some(ls) = af2_appcore::project_ops::lanes_of_mut(s, o) else { return };
            let li = match ls.iter().position(|l| l.target == target) {
                Some(i) => i,
                None => {
                    ls.push(af2_core::automation::Lane::new(target.clone()));
                    ls.len() - 1
                }
            };
            let l = &mut ls[li];
            let q = af2_core::automation::LanePoint { time: t, value: v.clamp(lo, hi), curve: Curve::Linear };
            let i = l.points.partition_point(|x| x.time <= q.time);
            l.points.insert(i, q);
            out = vec![li as i32, i as i32];
        });
        self.edited_mt(!out.is_empty());
        out
    }

    pub(crate) fn mt_add_lane(&mut self, owner: i64, target: u8) -> i32 {
        let Some(t) = target_of(target) else { return -1 };
        let i = self.proj_mut().and_then(|p| p.add_lane(owner_of(owner), t));
        self.edited_mt(i.is_some());
        i.map_or(-1, |i| i as i32)
    }

    pub(crate) fn mt_remove_lane(&mut self, owner: i64, lane: u32) -> bool {
        let ok = self.proj_mut().is_some_and(|p| p.remove_lane(owner_of(owner), lane as usize));
        self.edited_mt(ok)
    }

    pub(crate) fn mt_set_lane_enabled(&mut self, owner: i64, lane: u32, on: bool) -> bool {
        let ok = self.proj_mut().is_some_and(|p| p.set_lane_enabled(owner_of(owner), lane as usize, on));
        self.edited_mt(ok)
    }

    /// Where a lane's times start on the timeline: a clip's left edge, else 0.
    fn lane_offset(&self, o: LaneOwner) -> f64 {
        match o {
            LaneOwner::Clip(id) => self.proj().and_then(|p| p.clip(id)).map_or(0.0, |c| c.start),
            _ => 0.0,
        }
    }

    pub(crate) fn mt_add_point(&mut self, owner: i64, lane: u32, t: f64, v: f64) -> i32 {
        let o = owner_of(owner);
        let t = t - self.lane_offset(o);
        let i = self.proj_mut().and_then(|p| p.add_point(o, lane as usize, t, v));
        self.edited_mt(i.is_some());
        i.map_or(-1, |i| i as i32)
    }

    pub(crate) fn mt_move_point(&mut self, owner: i64, lane: u32, index: u32, t: f64, v: f64) {
        let o = owner_of(owner);
        let t = t - self.lane_offset(o);
        if let Some(p) = self.proj_mut() {
            p.move_point(o, lane as usize, index as usize, t, v);
        }
        self.edited_mt(true);
    }

    pub(crate) fn mt_delete_point(&mut self, owner: i64, lane: u32, index: u32) -> bool {
        let ok = self.proj_mut().is_some_and(|p| p.delete_point(owner_of(owner), lane as usize, index as usize));
        self.edited_mt(ok)
    }

    /// `curve`: 0 linear, 1 hold, 2 spline.
    pub(crate) fn mt_set_point_curve(&mut self, owner: i64, lane: u32, index: u32, curve: u8) -> bool {
        let c = match curve {
            1 => Curve::Hold,
            2 => Curve::Spline,
            _ => Curve::Linear,
        };
        let ok = self
            .proj_mut()
            .is_some_and(|p| p.set_point_curve(owner_of(owner), lane as usize, index as usize, c));
        self.edited_mt(ok)
    }

    pub(crate) fn mt_clear_lane(&mut self, owner: i64, lane: u32) -> bool {
        let ok = self.proj_mut().is_some_and(|p| p.clear_lane(owner_of(owner), lane as usize));
        self.edited_mt(ok)
    }

    /// `mode`: 0 Read, 1 Write, 2 Latch, 3 Touch.
    pub(crate) fn mt_set_automation_mode(&mut self, track: u64, mode: u8) -> bool {
        let m = AutomationMode::ALL.get(mode as usize).copied().unwrap_or_default();
        self.proj_mut().is_some_and(|p| p.set_automation_mode(track, m))
    }

    pub(crate) fn mt_show_lanes(&mut self, track: u64, on: bool) -> bool {
        let ok = self.proj_mut().is_some_and(|p| p.show_lanes(track, on));
        self.edited_mt(ok)
    }

    // --- Writing automation while playing ---------------------------------------------

    fn clock(&mut self) -> f64 {
        let born = *self.multi.writing.born.get_or_insert_with(Instant::now);
        born.elapsed().as_secs_f64()
    }

    /// Play started at `t`: owners in Write mode record every control.
    pub(crate) fn auto_start(&mut self, t: f64) {
        let now = self.clock();
        let Some(p) = self.proj() else { return };
        let mut write = Vec::new();
        for tr in &p.session.tracks {
            if tr.automation == AutomationMode::Write {
                write.push((Owner::Track(tr.id), LaneTarget::Volume, tr.volume_db as f64));
                write.push((Owner::Track(tr.id), LaneTarget::Pan, tr.pan as f64));
            }
        }
        // The pass's undo step starts here only when Write records from the
        // start; Latch and Touch start it at the first move (upstream's
        // auto_start), so edits made while playing before then stay apart.
        let before = (!write.is_empty()).then(|| p.session.clone());
        let w = &mut self.multi.writing;
        w.writer.start(t, now, &write);
        w.done.clear();
        w.before = before;
        self.sync_live_lanes();
        self.multi.play_end = Some(self.mt_duration());
    }

    /// A control moved while playing (from the mixer or a header).
    pub(crate) fn auto_moved(&mut self, owner: Owner, target: LaneTarget, value: f64) {
        if !self.multitrack || !self.is_playing() {
            return;
        }
        let mode = match owner {
            Owner::Track(id) => self.proj().and_then(|p| p.session.tracks.iter().find(|t| t.id == id)).map(|t| t.automation),
            Owner::Master => None,
        };
        let Some(mode) = mode.filter(|m| m.writes()) else { return };
        let t = self.position();
        let now = self.clock();
        if self.multi.writing.before.is_none() {
            self.multi.writing.before = self.proj().map(|p| p.session.clone());
        }
        self.multi.writing.writer.moved(owner, target, mode, value, t, now);
        self.sync_live_lanes();
    }

    /// Every tick while playing: held values carry on, Touch lets go.
    pub(crate) fn auto_tick(&mut self) {
        if !self.multi.writing.writer.is_active() {
            return;
        }
        if !self.engine.as_ref().is_some_and(|e| e.is_playing()) {
            self.auto_stop();
            return;
        }
        let t = self.position();
        let now = self.clock();
        let done = self.multi.writing.writer.tick(t, now);
        self.multi.writing.done.extend(done);
        self.sync_live_lanes();
    }

    /// Play stopped: what was written lands in the lanes as one undo step.
    pub(crate) fn auto_stop(&mut self) {
        let w = &mut self.multi.writing;
        if !w.writer.is_active() && w.done.is_empty() {
            w.before = None;
            return;
        }
        let t = self.engine.as_ref().map_or(0.0, |e| e.position());
        let mut written = std::mem::take(&mut self.multi.writing.done);
        written.extend(self.multi.writing.writer.stop(t));
        let before = self.multi.writing.before.take();
        self.sync_live_lanes();
        let (Some(p), Some(before)) = (self.multi.project.as_mut(), before) else { return };
        if written.iter().all(|w| w.points.is_empty()) {
            return;
        }
        // On top of the session as it is (the moves themselves were live
        // changes since `before`): one step back to before the pass.
        apply(&mut p.session, &written);
        p.commit("Write Automation", before);
        self.multi.writing.landed = true;
        self.program = None;
    }

    /// Tells the engine which lanes play from their live control.
    fn sync_live_lanes(&mut self) {
        let now: Vec<(Owner, LaneTarget)> = self.multi.writing.writer.live();
        let was = std::mem::replace(&mut self.multi.writing.live, now.clone());
        let Some(p) = self.multi.project.as_ref() else { return };
        let index = |o: &Owner| match o {
            Owner::Master => Some(None),
            Owner::Track(id) => p.session.track_index(*id).map(Some),
        };
        let kind = |t: &LaneTarget| match t {
            LaneTarget::Volume => Some(LaneKind::Volume),
            LaneTarget::Pan => Some(LaneKind::Pan),
            _ => None,
        };
        let mut changes = Vec::new();
        for (o, t) in now.iter().filter(|x| !was.contains(x)) {
            if let (Some(i), Some(k)) = (index(o), kind(t)) {
                changes.push((i, k, true));
            }
        }
        for (o, t) in was.iter().filter(|x| !now.contains(x)) {
            if let (Some(i), Some(k)) = (index(o), kind(t)) {
                changes.push((i, k, false));
            }
        }
        if let Some(e) = &mut self.engine {
            for (i, k, live) in changes {
                e.set_lane_live(i, k, live);
            }
        }
    }

    // --- Stems, bounces, mixdowns -------------------------------------------------

    pub(crate) fn render_session(&self, s: &Session, from: f64, to: f64) -> AudioBuffer {
        let rate = s.rate;
        let program = af2_engine::mix_program(s, &|m| self.media_for_render(m), rate);
        af2_engine::render(program, rate, from, to)
    }

    fn media_for_render(&self, m: MediaId) -> Option<std::sync::Arc<AudioBuffer>> {
        let id = self.multi.media_docs.get(&m)?;
        self.docs.iter().find(|d| d.id == *id).map(|d| d.buf().clone())
    }

    fn span(&self, selection: bool) -> Result<(f64, f64), String> {
        let p = self.proj().ok_or("No session is open.")?;
        let (a, b) = match (selection, p.selection()) {
            (true, Some(s)) => s,
            _ => (0.0, p.duration()),
        };
        if b - a <= 1e-6 {
            return Err("There is nothing to render (the session has no clips).".into());
        }
        Ok((a, b))
    }

    /// One file per track with clips (unmuted, not a bus), each alone
    /// through its effects, fader, pan and buses: `<dir>/<session> -
    /// <track>.<ext>`. Returns the files written.
    pub(crate) fn mt_export_stems(&mut self, dir: &str, ext: &str, bits: u32) -> Result<Vec<String>, String> {
        use af2_io::export::{self, Container, Options, SampleFormat};
        let (from, to) = self.span(false)?;
        let s = self.proj().unwrap().session.clone();
        let tracks = stem_tracks(&s);
        if tracks.is_empty() {
            return Err("No track has clips to export (muted tracks and buses are left out).".into());
        }
        let mut out = Vec::new();
        for ti in tracks {
            let buf = self.render_session(&only_track(&s, ti), from, to);
            let name = format!("{} - {}.{ext}", s.name, s.tracks[ti].name);
            let safe: String = name.chars().map(|c| if r#"/\:*?"<>|"#.contains(c) { '_' } else { c }).collect();
            let path = Path::new(dir).join(safe);
            let container = Container::from_path(&path).ok_or("Stems are written as .wav, .flac or .mp3.")?;
            let opts = Options {
                container,
                format: match bits {
                    16 => SampleFormat::I16,
                    32 => SampleFormat::F32,
                    _ => SampleFormat::I24,
                },
                ..Options::default()
            };
            export::export_buffer(&path, &buf, &opts, &export::Meta::default())?;
            out.push(path.to_string_lossy().into_owned());
        }
        Ok(out)
    }

    /// Bounce Track to New Track: the track alone (through its fader, pan
    /// and buses) over the time selection or the whole session, written
    /// to `path` (32-bit float WAV), opened, and placed on a new track
    /// named after it, where the rendered span began.
    pub(crate) fn mt_bounce_track(&mut self, track: u64, path: &str) -> Result<(), String> {
        use af2_io::export::{self, Container, Options, SampleFormat};
        let s = self.proj().ok_or("No session is open.")?.session.clone();
        let ti = s.track_index(track).ok_or("Select a track to bounce.")?;
        if s.tracks[ti].clips.is_empty() {
            return Err("The track has no clips.".into());
        }
        let (from, to) = self.span(true)?;
        let buf = self.render_session(&only_track(&s, ti), from, to);
        let p = PathBuf::from(path);
        if let Some(dir) = p.parent() {
            let _ = std::fs::create_dir_all(dir);
        }
        let opts = Options {
            container: Container::from_path(&p).unwrap_or(Container::Wav),
            format: SampleFormat::F32,
            ..Options::default()
        };
        export::export_buffer(&p, &buf, &opts, &export::Meta::default())?;
        let name = format!("{} Bounce", s.tracks[ti].name);
        let mut doc = af2_appcore::Doc::new(Some(p.clone()), buf);
        doc.name = name.clone();
        let doc_id = doc.id;
        self.docs.push(doc);
        let doc_index = self.docs.len() - 1;
        if self.current.is_none() {
            self.current = Some(doc_index);
        }
        let row = self.proj().unwrap().session.tracks.len() as u32;
        // The new track and its clip: one step with the add.
        self.mt_add_doc_clip(doc_index as u32, row, from);
        if let Some(p) = self.proj_mut() {
            if let Some(t) = p.session.tracks.last_mut() {
                t.name = name;
            }
        }
        let _ = doc_id;
        Ok(())
    }

    /// Mixdown Session to New File: the mix (or the time selection's)
    /// opens as a new file in the Waveform editor.
    pub(crate) fn mt_mixdown_to_doc(&mut self, selection: bool) -> Result<(), String> {
        let (from, to) = self.span(selection)?;
        let s = self.proj().unwrap().session.clone();
        let buf = self.render_session(&s, from, to);
        let mut doc = af2_appcore::Doc::new(None, buf);
        doc.name = format!("{} Mixdown", s.name);
        doc.dirty = true;
        self.docs.push(doc);
        self.current = Some(self.docs.len() - 1);
        Ok(())
    }

    // --- Several sessions ---------------------------------------------------------

    /// Sets the session in front aside (before a new one comes in front).
    pub(crate) fn park_front(&mut self) {
        // Playback stops (upstream's park_front); a recording is left to
        // its own Stop.
        if self.is_playing() && !self.is_recording() {
            self.stop();
        }
        self.auto_stop();
        // The blank session the Multitrack opened with gives way.
        if self.multi.project.as_ref().is_some_and(|p| self.multi.blank == Some(p.key) && front_is_blank(p)) {
            self.multi.project = None;
            self.multi.media_docs.clear();
            return;
        }
        self.multi.blank = None;
        if let Some(p) = self.multi.project.take() {
            let media_docs = std::mem::take(&mut self.multi.media_docs);
            self.multi.parked.insert(0, crate::multi2::Parked { project: p, media_docs });
        }
    }

    /// The open sessions: the one in front first, then those set aside.
    pub(crate) fn mt_session_count(&self) -> u32 {
        self.multi.project.is_some() as u32 + self.multi.parked.len() as u32
    }

    fn session_at(&self, i: u32) -> Option<&Project> {
        match (i, &self.multi.project) {
            (0, Some(p)) => Some(p),
            (i, Some(_)) => self.multi.parked.get(i as usize - 1).map(|x| &x.project),
            (i, None) => self.multi.parked.get(i as usize).map(|x| &x.project),
        }
    }

    pub(crate) fn mt_session_title(&self, i: u32) -> String {
        self.session_at(i).map(|p| p.session.name.clone()).unwrap_or_default()
    }

    pub(crate) fn mt_session_dirty_at(&self, i: u32) -> bool {
        self.session_at(i).is_some_and(|p| p.dirty)
    }

    /// Brings session `i` to the front (the front one is set aside).
    pub(crate) fn mt_switch_session(&mut self, i: u32) -> bool {
        let k = if self.multi.project.is_some() { i as usize } else { i as usize + 1 };
        if k == 0 || k > self.multi.parked.len() {
            return false;
        }
        self.stop();
        let chosen = self.multi.parked.remove(k - 1);
        self.park_front();
        self.multi.project = Some(chosen.project);
        self.multi.media_docs = chosen.media_docs;
        self.program = None;
        self.refresh_program();
        true
    }

    /// Closes session `i` (unsaved changes are the caller's to ask
    /// about); the next one set aside comes to the front.
    pub(crate) fn mt_close_session(&mut self, i: u32) -> bool {
        let front = self.multi.project.is_some();
        if front && i == 0 {
            self.stop();
            if let Some(p) = &self.multi.project {
                self.forget_autosave(p.key);
            }
            self.multi.project = None;
            self.multi.media_docs.clear();
            if !self.multi.parked.is_empty() {
                let next = self.multi.parked.remove(0);
                self.multi.project = Some(next.project);
                self.multi.media_docs = next.media_docs;
            }
            self.program = None;
            self.refresh_program();
            return true;
        }
        let k = if front { i as usize - 1 } else { i as usize };
        if k < self.multi.parked.len() {
            let gone = self.multi.parked.remove(k);
            self.forget_autosave(gone.project.key);
            return true;
        }
        false
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    fn tone_doc(rate: u32, secs: f64) -> af2_appcore::Doc {
        let n = (rate as f64 * secs) as usize;
        let ch: Vec<f32> = (0..n)
            .map(|i| (0.5 * (std::f64::consts::TAU * 440.0 * i as f64 / rate as f64).sin()) as f32)
            .collect();
        af2_appcore::Doc::new(None, AudioBuffer { rate, channels: vec![ch.clone(), ch] })
    }

    fn editor() -> Editor {
        let mut e = crate::new_editor_for_tests();
        e.docs.push(tone_doc(8000, 1.0));
        e.current = Some(0);
        e.set_multitrack(true);
        e
    }

    #[test]
    fn clip_properties_round_trip_and_stretch_keeps_the_source_span() {
        let mut e = editor();
        e.mt_add_doc_clip(0, 0, 0.0);
        let c = e.mt_clips()[0].id;
        let mut v = e.mt_clip_props(c);
        assert_eq!(v.file_channels, 2);
        assert_eq!(v.channel_map, vec![1.0, 0.0, 0.0, 1.0], "the usual map");
        assert!(!v.has_map);
        v.name = "Hook".into();
        v.reversed = true;
        v.stretch_mode = 1;
        v.ratio = 2.0;
        v.fade_in_bell = true;
        v.has_map = true;
        v.channel_map = vec![0.0, 1.0, 1.0, 0.0];
        assert!(e.mt_set_clip_props(c, v));
        let back = e.mt_clip_props(c);
        assert_eq!(back.name, "Hook");
        assert!(back.reversed && back.fade_in_bell && back.has_map);
        assert!((back.length - 2.0).abs() < 1e-9, "twice as long at half speed");
        assert_eq!(back.channel_map, vec![0.0, 1.0, 1.0, 0.0]);
        assert_eq!(e.mt_undo_label(), "Clip properties");
    }

    #[test]
    fn stems_bounce_and_mixdown_to_a_new_file() {
        let dir = std::env::temp_dir().join(format!("af2qt-stems-{}", std::process::id()));
        std::fs::create_dir_all(&dir).unwrap();
        let mut e = editor();
        e.mt_add_doc_clip(0, 0, 0.0);
        e.mt_add_doc_clip(0, 1, 0.5);
        let files = e.mt_export_stems(dir.to_str().unwrap(), "wav", 16).unwrap();
        assert_eq!(files.len(), 2);
        let first = af2_io::open_file(Path::new(&files[0])).unwrap().buf;
        assert!((first.duration_secs() - 1.5).abs() < 0.01, "the whole session's length");
        let r = first.rate as f64;
        let late = first.channels[0][(1.1 * r) as usize..(1.4 * r) as usize].iter().fold(0f32, |m, v| m.max(v.abs()));
        assert!(late < 1e-4, "track 1's clip ends at 1 s; only it plays");

        let t1 = e.mt_tracks()[1].id;
        e.mt_bounce_track(t1, dir.join("b.wav").to_str().unwrap()).unwrap();
        assert_eq!(e.mt_tracks().len(), 5);
        assert_eq!(e.mt_tracks()[4].name, "Track 2 Bounce");
        assert_eq!(e.doc_count(), 2);

        e.mt_mixdown_to_doc(false).unwrap();
        assert_eq!(e.doc_count(), 3);
        assert!(e.name().ends_with("Mixdown"));
        let _ = std::fs::remove_dir_all(&dir);
    }

    #[test]
    fn written_automation_lands_as_one_step_when_play_stops() {
        let mut e = editor();
        e.mt_add_doc_clip(0, 0, 0.0);
        let t0 = e.mt_tracks()[0].id;
        assert!(e.mt_set_automation_mode(t0, 3)); // Touch
        // No engine here: drive the writer as the playing editor would.
        e.multi.writing.before = e.proj().map(|p| p.session.clone());
        let now = e.clock();
        e.multi.writing.writer.moved(Owner::Track(t0), LaneTarget::Volume, AutomationMode::Touch, -6.0, 0.2, now);
        e.multi.writing.writer.moved(Owner::Track(t0), LaneTarget::Volume, AutomationMode::Touch, -12.0, 0.6, now);
        e.auto_stop();
        assert!(e.multi.writing.landed);
        assert_eq!(e.mt_undo_label(), "Write Automation");
        let lanes = e.mt_lanes(t0 as i64);
        assert_eq!(lanes.len(), 1);
        assert_eq!(lanes[0].target, 0);
        assert!(lanes[0].points.len() >= 6, "{:?}", lanes[0].points);
        e.mt_undo();
        assert!(e.mt_lanes(t0 as i64).is_empty());
    }

    #[test]
    fn several_sessions_switch_and_close() {
        let mut e = editor();
        e.mt_add_doc_clip(0, 0, 0.0);
        let first = e.mt_session_name();
        e.park_front();
        e.mt_new_session(48_000);
        assert_eq!(e.mt_session_count(), 2);
        assert!(e.mt_clips().is_empty());
        assert_eq!(e.mt_session_title(1), first);
        assert!(e.mt_switch_session(1));
        assert_eq!(e.mt_session_name(), first);
        assert_eq!(e.mt_clips().len(), 1, "its clips came back with it");
        assert!(!e.mt_clips()[0].missing);
        assert!(e.mt_close_session(0));
        assert_eq!(e.mt_session_count(), 1);
        assert!(e.mt_clips().is_empty());
        assert!(e.mt_close_session(0));
        assert!(!e.has_session());
    }

    #[test]
    fn clip_lanes_count_from_the_clip_and_move_with_it() {
        let mut e = crate::new_editor_for_tests();
        e.docs.push(af2_appcore::Doc::new(None, AudioBuffer::new(8000, 1, 16000)));
        e.current = Some(0);
        e.set_multitrack(true);
        assert!(e.mt_add_doc_clip(0, 0, 1.0));
        let clip = e.mt_clips()[0].id as i64;
        let owner = -2 - clip;
        let lane = e.mt_add_lane(owner, 0);
        assert_eq!(lane, 0);
        // A point at 1.5 s on the timeline: half a second into the clip.
        assert_eq!(e.mt_add_point(owner, 0, 1.5, -6.0), 0);
        let l = &e.mt_lanes(owner)[0];
        assert_eq!(l.value, 0.0, "a clip's volume lane starts at its gain");
        assert!((l.points[0] - 1.5).abs() < 1e-9);
        let p = e.multi.project.as_ref().unwrap();
        assert!((p.clip(clip as u64).unwrap().props.lanes[0].points[0].time - 0.5).abs() < 1e-9, "kept from the clip's edge");
        // The clip moves: so does its lane.
        assert!(e.mt_begin_move(clip as u64, 1.2, false));
        e.mt_drag_move(3.2, 0, 0.0, 0.0);
        e.mt_end_drag("Move clip");
        assert!((e.mt_lanes(owner)[0].points[0] - 3.5).abs() < 1e-6);
        assert!(e.mt_delete_point(owner, 0, 0));
        assert!(e.mt_lanes(owner)[0].points.is_empty());
    }
}
