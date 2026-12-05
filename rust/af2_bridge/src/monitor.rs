// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.
// Adapted from AudiForm 2's app/src/record_input.rs (the tracks to
// monitor), app/src/track_views.rs (the monitor button's click) and
// app/src/state.rs (the per-frame sync), © The
// Audiform2 contributors, GPL-3.0-or-later.

//! Input monitoring and the per-tick upkeep of the track headers' live
//! states. A track with Monitor Input on that is armed hears its input
//! live through its effects, fader and pan (the engine opens the inputs
//! and adds them to the playing mix; takes stay dry). Monitoring stays
//! on until it is turned off: upstream 2.5.1 took its feedback guard out
//! (it didn't work well), and so does this port.

use af2_core::TrackKind;

use crate::ffi::{LivePoll, TrackLive};
use crate::Editor;

/// Monitoring's state on the UI thread.
#[derive(Default)]
pub struct Live {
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

    /// The meters were read. (The feedback guard that listened here went
    /// with upstream 2.5.1; kept as a no-op for the meters' caller.)
    pub(crate) fn howl_meter(&self, _l: f32, _r: f32) {}

    /// Every tick: hands the engine the tracks to monitor (it opens and
    /// closes inputs only when they change), keeps a monitored mix ready
    /// while stopped, runs the pre-renders.
    pub(crate) fn mt_poll_live(&mut self) -> LivePoll {
        let mut out = LivePoll::default();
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
        // Notes dragged while playing: the mix they were last heard in
        // catches up once DRAG_REBUILD has gone by (upstream's state.rs).
        if self.multitrack
            && self.is_playing()
            && self.multi.project.as_ref().is_some_and(|p| p.dragging_notes())
            && self.multi.sent_at.is_none_or(|t| t.elapsed() >= crate::multi::DRAG_REBUILD)
            && self.program != Some(self.wanted_program())
        {
            self.multi.sent_at = Some(std::time::Instant::now());
            self.refresh_program();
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
}
