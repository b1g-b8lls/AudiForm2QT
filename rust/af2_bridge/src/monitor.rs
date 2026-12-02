// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.
// Adapted from AudiForm 2's app/src/record_input.rs (the tracks to
// monitor), app/src/track_views.rs (the monitor button's click) and
// app/src/state.rs (the feedback guard, the per-frame sync), © The
// Audiform2 contributors, GPL-3.0-or-later.

//! Input monitoring and the per-tick upkeep of the track headers' live
//! states. A track with Monitor Input on that is armed hears its input
//! live through its effects, fader and pan (the engine opens the inputs
//! and adds them to the playing mix; takes stay dry). A howl while
//! monitoring (the output at full scale, or a loud near-pure tone, for
//! half a second) turns monitoring off.

use std::cell::Cell;
use std::time::Instant;

use af2_core::TrackKind;

use crate::ffi::{LivePoll, TrackLive};
use crate::Editor;

/// Seconds of howl before monitoring turns itself off.
pub const HOWL_SECS: f32 = 0.5;

/// The feedback guard's clock: grows while an input is monitored and the
/// output howls, falls back twice as fast otherwise. A howl is either the
/// output at full scale, or a loud near-pure tone (feedback rings at one
/// frequency, so its peak is close to a sine's: peak² about twice its mean
/// square, where voices and instruments run three to ten times). `ms` is
/// the mean square of the frame's sound, when there was any.
pub fn howl_step(secs: f32, monitoring: bool, peak: f32, ms: Option<f32>, dt: f32) -> f32 {
    let tone = ms.is_some_and(|m| m > 0.0 && peak >= 0.1 && peak * peak / m <= 2.6);
    if monitoring && (peak >= 0.97 || tone) {
        secs + dt
    } else {
        (secs - 2.0 * dt).max(0.0)
    }
}

/// Monitoring's state on the UI thread.
#[derive(Default)]
pub struct Live {
    /// The feedback guard's clock (stepped where the meters are read).
    howl: Cell<f32>,
    /// When the meters were last read.
    meter_at: Cell<Option<Instant>>,
    /// What the headers were last told (see `prerender_shown`).
    shown: u64,
}

impl Editor {
    /// The tracks to hear live: in the Multitrack, every audio track with
    /// its monitor button on that is armed, each with its input.
    pub(crate) fn monitor_lanes(&self) -> Vec<af2_engine::MonitorLane> {
        if !self.multitrack {
            return Vec::new();
        }
        let Some(p) = self.multi.project.as_ref() else { return Vec::new() };
        p.session
            .tracks
            .iter()
            .filter(|t| t.monitor && t.armed && t.kind == TrackKind::Audio)
            .map(|t| af2_engine::MonitorLane { track: t.id, source: self.source_for(t.id) })
            .collect()
    }

    fn monitoring(&self) -> bool {
        !self.monitor_lanes().is_empty()
    }

    /// Monitor Input on or off for a track (`all`: every audio track), as
    /// one undo step.
    pub(crate) fn mt_set_monitor(&mut self, track: u64, on: bool, all: bool) -> bool {
        let label = if on { "Monitor Input On" } else { "Monitor Input Off" };
        let ok = self.multi.project.as_mut().is_some_and(|p| {
            if all {
                p.edit(label, |s| {
                    for t in s.tracks.iter_mut().filter(|t| t.kind == TrackKind::Audio) {
                        t.monitor = on;
                    }
                })
            } else {
                p.edit_track(track, label, |t| t.monitor = on)
            }
        });
        self.mt_edited(ok)
    }

    /// A track's monitor and pre-render states, for its header.
    pub(crate) fn mt_track_live(&self, track: u64) -> TrackLive {
        let t = self.multi.project.as_ref().and_then(|p| p.session.tracks.iter().find(|t| t.id == track));
        TrackLive {
            monitor: t.is_some_and(|t| t.monitor),
            armed: t.is_some_and(|t| t.armed),
            prerender: t.is_some_and(|t| t.prerender),
            status: self.prerender_status(track).map_or(0, |s| s.code()),
            progress: self.prerender_progress(track).unwrap_or(-1.0),
        }
    }

    /// The meters were read: the feedback guard listens to them.
    pub(crate) fn howl_meter(&self, l: f32, r: f32) {
        let now = Instant::now();
        let dt = self.multi.live.meter_at.get().map_or(0.0, |t| now.duration_since(t).as_secs_f32());
        self.multi.live.meter_at.set(Some(now));
        let Some(e) = &self.engine else { return };
        let monitoring = e.is_monitoring() && self.monitoring();
        let ms = e.take_mean_squares();
        // While recording the input's level is what the meters show.
        let (peak, ms) = if e.is_recording() {
            let lvl = e.recording_level();
            (lvl, None)
        } else {
            (l.max(r), ms.map(|(a, b)| if l >= r { a } else { b }))
        };
        self.multi.live.howl.set(howl_step(self.multi.live.howl.get(), monitoring, peak, ms, dt));
    }

    /// Every tick: hands the engine the tracks to monitor (it opens and
    /// closes inputs only when they change), keeps a monitored mix ready
    /// while stopped, runs the feedback guard and the pre-renders.
    pub(crate) fn mt_poll_live(&mut self) -> LivePoll {
        let mut out = LivePoll::default();
        // The feedback guard tripped: monitoring stops.
        if self.multi.live.howl.get() >= HOWL_SECS {
            self.multi.live.howl.set(0.0);
            let off = self.multi.project.as_mut().is_some_and(|p| {
                p.edit("Monitor Input Off (feedback)", |s| {
                    for t in &mut s.tracks {
                        t.monitor = false;
                    }
                })
            });
            self.mt_edited(off);
            out.session_changed = off;
            out.message = "Feedback: the input was howling, so monitoring is off. Move the headphones away \
                           from the microphone or turn them down, then turn monitoring on again."
                .into();
        }
        let lanes = self.monitor_lanes();
        let monitoring = !lanes.is_empty();
        if let Some(e) = &mut self.engine {
            e.set_monitor(lanes);
            if let Some(note) = e.take_monitor_note() {
                if out.message.is_empty() {
                    out.message = note;
                }
            }
        }
        let heard_moved = self.prerender_poll();
        // A new render (or the live track again) plays at once; stopped and
        // monitoring, the input goes through the session's current mix.
        let playing = self.is_playing();
        if self.multitrack && (heard_moved && playing || monitoring && !playing && (heard_moved || self.program.is_none())) {
            self.refresh_program();
            self.live_strips();
        }
        let shown = self.prerender_shown();
        if shown != self.multi.live.shown {
            self.multi.live.shown = shown;
            out.changed = true;
        }
        out
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn a_sustained_full_scale_howl_trips_the_guard_but_peaks_do_not() {
        let mut s = 0.0;
        for _ in 0..32 {
            s = howl_step(s, true, 1.0, None, 1.0 / 60.0);
        }
        assert!(s >= HOWL_SECS);
        // Loud drum hits (a frame at full scale now and then) never add up.
        let mut s = 0.0;
        for k in 0..600 {
            let pk = if k % 6 == 0 { 1.0 } else { 0.5 };
            s = howl_step(s, true, pk, Some(pk * pk / 8.0), 1.0 / 60.0);
        }
        assert!(s < HOWL_SECS);
        // Not monitoring: full-scale playback is not a howl.
        assert_eq!(howl_step(0.0, false, 1.0, None, 1.0), 0.0);
    }

    #[test]
    fn armed_audio_tracks_with_monitor_on_are_heard_in_the_multitrack_only() {
        let mut ed = crate::new_editor_for_tests();
        ed.set_multitrack(true);
        let a = ed.mt_add_track(false);
        let b = ed.mt_add_track(false);
        let m = ed.mt_add_midi_track();
        for id in [a, b, m] {
            ed.mt_set_monitor(id, true, false);
            if id != b {
                ed.mt_set_armed(id, true);
            }
        }
        let line = "system";
        assert!(ed.rec_set_track_line(a, line));
        let lanes = ed.monitor_lanes();
        // b waits for its arm; MIDI tracks don't take audio in.
        assert_eq!(lanes.len(), 1);
        assert_eq!(lanes[0].track, a);
        assert_eq!(crate::record::source_line(&lanes[0].source), line);
        let live = ed.mt_track_live(b);
        assert!(live.monitor && !live.armed);
        ed.set_multitrack(false);
        assert!(ed.monitor_lanes().is_empty());
    }

    #[test]
    fn every_audio_track_switches_as_one_step_and_undo_brings_it_back() {
        let mut ed = crate::new_editor_for_tests();
        ed.set_multitrack(true);
        let m = ed.mt_add_midi_track();
        let ids: Vec<u64> = ed.multi.project.as_ref().unwrap().session.tracks.iter().map(|t| t.id).collect();
        assert!(ed.mt_set_monitor(ids[0], true, true));
        assert_eq!(ed.mt_undo_label(), "Monitor Input On");
        let s = &ed.multi.project.as_ref().unwrap().session;
        assert!(s.tracks.iter().filter(|t| t.kind == TrackKind::Audio).all(|t| t.monitor));
        assert!(!ed.mt_track_live(m).monitor, "MIDI tracks are left alone");
        assert!(ed.mt_undo());
        assert!(ids.iter().all(|id| !ed.mt_track_live(*id).monitor));
    }

    #[test]
    fn a_howl_turns_monitoring_off_as_an_undo_step() {
        let mut ed = crate::new_editor_for_tests();
        ed.set_multitrack(true);
        let a = ed.multi.project.as_ref().unwrap().session.tracks[0].id;
        ed.mt_set_monitor(a, true, false);
        ed.multi.live.howl.set(HOWL_SECS);
        let poll = ed.mt_poll_live();
        assert!(poll.session_changed);
        assert!(poll.message.contains("Feedback"));
        assert!(!ed.mt_track_live(a).monitor);
        assert_eq!(ed.mt_undo_label(), "Monitor Input Off (feedback)");
    }
}
