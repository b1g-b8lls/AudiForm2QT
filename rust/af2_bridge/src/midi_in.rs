// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.
// Adapted from AudiForm 2's app/src/midi_in.rs (routes, monitoring,
// recording takes), © The Audiform2 contributors, GPL-3.0-or-later.

//! MIDI input: armed MIDI tracks listen to one input or all of them; what
//! is played is heard through the first armed track's instrument (on the
//! MIDI thread, straight to the audio thread); recording turns what each
//! track heard into a bar-aligned MIDI clip. Each event is stamped when it
//! arrives and placed on the timeline through the playhead sampled every
//! tick while recording.

use std::sync::{Arc, Mutex};
use std::time::{Duration, Instant};

use af2_core::midi_live::{curve_event, KeyEvent, Keys, Take, VelocityMap};
use af2_core::{TrackId, TrackKind};
use af2_engine::LiveNote;

use crate::Editor;

const CLIENT: &str = "AudiForm2QT";
const RESCAN: Duration = Duration::from_secs(2);

struct Route {
    track: TrackId,
    /// None: every input.
    input: Option<String>,
    keys: Keys,
}

#[derive(Default)]
struct Shared {
    routes: Vec<Route>,
    /// The track whose instrument plays what is heard.
    monitor: Option<TrackId>,
    sender: Option<rtrb::Producer<LiveNote>>,
    /// Recording: (arrival, track, event).
    capture: Option<Vec<(Instant, TrackId, KeyEvent)>>,
    velocity: VelocityMap,
}

impl Shared {
    fn take_in(&mut self, port: &str, msg: &[u8]) {
        let now = Instant::now();
        let mut events = Vec::new();
        let Shared { routes, monitor, sender, capture, velocity } = self;
        for r in routes.iter_mut() {
            if r.input.as_deref().is_some_and(|p| p != port) {
                continue;
            }
            events.clear();
            r.keys.feed(msg, &mut events);
            for e in events.iter_mut() {
                *e = curve_event(*e, velocity);
            }
            for e in &events {
                if *monitor == Some(r.track) {
                    if let Some(s) = sender.as_mut() {
                        let n = match *e {
                            KeyEvent::On { pitch, velocity, .. } => {
                                Some(LiveNote::On { pitch, velocity: (velocity * 127.0).round().clamp(1.0, 127.0) as u8, pan: 0.0 })
                            }
                            KeyEvent::Off { pitch, .. } => Some(LiveNote::Off(pitch)),
                            KeyEvent::Control { controller, value, .. } => Some(LiveNote::Control { controller, value }),
                        };
                        if let Some(n) = n {
                            let _ = s.push(n);
                        }
                    }
                }
                if let Some(c) = capture.as_mut() {
                    c.push((now, r.track, *e));
                }
            }
        }
    }
}

#[derive(Default)]
pub struct MidiIn {
    shared: Arc<Mutex<Shared>>,
    conns: Vec<(String, midir::MidiInputConnection<String>)>,
    ports: Vec<String>,
    scanned: Option<Instant>,
    /// While recording: (when, playhead) pairs.
    clock: Vec<(Instant, f64)>,
    pub recording: bool,
    failed: Vec<String>,
    notices: Vec<String>,
    no_input_said: bool,
}

/// The MIDI inputs present now, by name.
pub fn midi_inputs() -> Vec<String> {
    let Ok(m) = midir::MidiInput::new(CLIENT) else { return Vec::new() };
    m.ports().iter().filter_map(|p| m.port_name(p).ok()).collect()
}

fn drum_channel(e: KeyEvent) -> KeyEvent {
    match e {
        KeyEvent::On { pitch, velocity, .. } => KeyEvent::On { pitch, velocity, channel: 9 },
        KeyEvent::Off { pitch, .. } => KeyEvent::Off { pitch, channel: 9 },
        KeyEvent::Control { controller, value, .. } => KeyEvent::Control { controller, value, channel: 9 },
    }
}

impl MidiIn {
    fn lock(&self) -> std::sync::MutexGuard<'_, Shared> {
        self.shared.lock().unwrap_or_else(|e| e.into_inner())
    }

    /// Opens exactly the inputs `wanted` names (None in it: every input).
    fn open(&mut self, wanted: &[Option<String>]) {
        let all = wanted.iter().any(Option::is_none);
        let want: Vec<String> = if all { self.ports.clone() } else { wanted.iter().flatten().cloned().collect() };
        self.conns.retain(|(name, _)| want.contains(name));
        for name in want {
            if self.conns.iter().any(|(n, _)| *n == name) || !self.ports.contains(&name) {
                continue;
            }
            let Ok(mut input) = midir::MidiInput::new(CLIENT) else { continue };
            input.ignore(midir::Ignore::SysexAndTime);
            let Some(port) = input.ports().into_iter().find(|p| input.port_name(p).ok().as_deref() == Some(name.as_str())) else {
                continue;
            };
            let shared = self.shared.clone();
            match input.connect(
                &port,
                "AudiForm2QT input",
                move |_stamp, msg, port_name: &mut String| {
                    if let Ok(mut s) = shared.lock() {
                        s.take_in(port_name, msg);
                    }
                },
                name.clone(),
            ) {
                Ok(c) => {
                    self.failed.retain(|f| *f != name);
                    self.conns.push((name, c));
                }
                Err(e) => {
                    if !self.failed.contains(&name) {
                        self.failed.push(name.clone());
                        self.notices.push(format!(
                            "The MIDI input \"{name}\" could not be opened ({e}). If another program is using it, close that program."
                        ));
                    }
                }
            }
        }
    }
}

impl Editor {
    /// Each tick: armed MIDI tracks get their inputs, the first one's
    /// instrument plays what is heard, a recording its clock. What to tell.
    pub(crate) fn midi_tick(&mut self) -> String {
        let armed: Vec<(TrackId, Option<String>)> = self
            .multi
            .project
            .as_ref()
            .map(|p| {
                p.session
                    .tracks
                    .iter()
                    .filter(|t| t.kind == TrackKind::Midi && t.armed && t.midi_in.as_deref() != Some("none"))
                    .map(|t| (t.id, t.midi_in.clone()))
                    .collect()
            })
            .unwrap_or_default();
        let rescan = self.midi_in.scanned.is_none_or(|t| t.elapsed() > RESCAN);
        if armed.is_empty() && self.midi_in.conns.is_empty() && !rescan {
            return String::new();
        }
        if rescan {
            self.midi_in.ports = midi_inputs();
            self.midi_in.scanned = Some(Instant::now());
        }
        // The instrument that plays what is heard: the first armed track's.
        let monitor = armed.first().map(|a| a.0);
        if let Some(t) = monitor {
            // Builds the engine's audition for the track (no note sounds).
            self.mt_audition_prepare(t);
        }
        let need_sender = self.midi_in.lock().sender.as_ref().is_none_or(|p| p.is_abandoned());
        let fresh = if need_sender { self.engine.as_mut().and_then(|e| e.take_note_sender()) } else { None };
        {
            let mut s = self.midi_in.lock();
            if fresh.is_some() {
                s.sender = fresh;
            }
            let old = s.monitor;
            s.monitor = monitor;
            if old != s.monitor {
                if let Some(p) = s.sender.as_mut() {
                    let _ = p.push(LiveNote::AllOff);
                }
            }
            let mut old_routes = std::mem::take(&mut s.routes);
            for (id, input) in &armed {
                let keys = match old_routes.iter().position(|r| r.track == *id && r.input == *input) {
                    Some(k) => old_routes.remove(k).keys,
                    None => {
                        let mut k = Keys::default();
                        k.pass_pedal = true;
                        k
                    }
                };
                s.routes.push(Route { track: *id, input: input.clone(), keys });
            }
        }
        let wanted: Vec<Option<String>> = armed.iter().map(|a| a.1.clone()).collect();
        self.midi_in.open(&wanted);
        let mut notes = std::mem::take(&mut self.midi_in.notices);
        if !armed.is_empty() && self.midi_in.ports.is_empty() && !self.midi_in.no_input_said {
            self.midi_in.no_input_said = true;
            notes.push("No MIDI input was found. Plug in a MIDI keyboard to play armed MIDI tracks.".into());
        }
        if self.midi_in.recording {
            let pos = self.position();
            self.midi_in.clock.push((Instant::now(), pos));
        }
        notes.join("\n")
    }

    /// Any armed MIDI track (it records with Record).
    pub(crate) fn midi_armed(&self) -> bool {
        self.multi
            .project
            .as_ref()
            .is_some_and(|p| p.session.tracks.iter().any(|t| t.kind == TrackKind::Midi && t.armed))
    }

    pub(crate) fn midi_record_start(&mut self) {
        self.midi_in.clock.clear();
        self.midi_in.recording = true;
        self.midi_in.lock().capture = Some(Vec::new());
    }

    /// Stops capturing: each track's take becomes a clip on it (one undo
    /// step); existing clips stay (MIDI records over them). How many.
    pub(crate) fn midi_record_stop(&mut self, stop: f64) -> usize {
        if !self.midi_in.recording {
            return 0;
        }
        self.midi_in.recording = false;
        let events = self.midi_in.lock().capture.take().unwrap_or_default();
        let clock = std::mem::take(&mut self.midi_in.clock);
        self.land_midi_take(events, clock, stop)
    }

    /// Takes in, as clips (separate from the device so it can be tested).
    pub(crate) fn land_midi_take(&mut self, events: Vec<(Instant, TrackId, KeyEvent)>, clock: Vec<(Instant, f64)>, stop: f64) -> usize {
        let place = |at: Instant| -> f64 {
            let k = clock.partition_point(|c| c.0 <= at);
            let (inst, pos) = if k > 0 { clock[k - 1] } else { clock.first().copied().unwrap_or((at, stop)) };
            if at >= inst {
                pos + (at - inst).as_secs_f64()
            } else {
                pos - (inst - at).as_secs_f64()
            }
        };
        let Some(p) = self.multi.project.as_mut() else { return 0 };
        let mut tracks: Vec<TrackId> = events.iter().map(|e| e.1).collect();
        tracks.sort_unstable();
        tracks.dedup();
        let before = p.session.clone();
        let mut added = 0;
        for id in tracks {
            let drums = p.session.tracks.iter().any(|t| t.id == id && t.instrument.kit.is_some());
            let take = Take {
                events: events
                    .iter()
                    .filter(|e| e.1 == id)
                    .map(|e| ((place(e.0)).max(0.0), if drums { drum_channel(e.2) } else { e.2 }))
                    .collect(),
            };
            let cid = p.session.alloc_id();
            let n = p.session.tracks.iter().map(|t| t.midi.len()).sum::<usize>() + 1;
            let Some(clip) = take.to_clip(&p.session.tempo, stop, None, cid, &format!("Take {n}")) else { continue };
            if let Some(t) = p.session.track_mut(id) {
                t.midi.push(clip);
                added += 1;
            }
        }
        if added > 0 {
            p.commit("Record MIDI", before);
        }
        self.mt_edited(added > 0);
        added
    }

    /// A MIDI track's input: "" every input, "none", or an input's name.
    pub(crate) fn mt_midi_input(&self, track: u64) -> String {
        self.multi
            .project
            .as_ref()
            .and_then(|p| p.session.tracks.iter().find(|t| t.id == track))
            .and_then(|t| t.midi_in.clone())
            .unwrap_or_default()
    }

    pub(crate) fn mt_set_midi_input(&mut self, track: u64, input: &str) -> bool {
        let v = (!input.is_empty()).then(|| input.to_string());
        self.multi.project.as_mut().is_some_and(|p| p.edit_track(track, "MIDI input", |t| t.midi_in = v))
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn a_take_lands_on_its_track_on_the_bar() {
        let mut e = crate::new_editor_for_tests();
        e.set_multitrack(true);
        let t = e.mt_add_midi_track();
        assert!(e.mt_set_armed(t, true));
        assert!(e.midi_armed());
        assert!(e.mt_set_midi_input(t, "none"));
        assert_eq!(e.mt_midi_input(t), "none");
        let t0 = Instant::now();
        let clock = vec![(t0, 2.0)];
        let ev = |ms: u64| t0 + Duration::from_millis(ms);
        let events = vec![
            (ev(500), t, KeyEvent::On { pitch: 60, velocity: 0.8, channel: 0 }),
            (ev(1000), t, KeyEvent::Off { pitch: 60, channel: 0 }),
        ];
        assert_eq!(e.land_midi_take(events, clock, 4.0), 1);
        let clip = e.mt_clips().into_iter().find(|c| c.midi).unwrap();
        let notes = e.mt_midi_notes(clip.id);
        assert_eq!(notes.len(), 1);
        assert_eq!(notes[0].pitch, 60);
        assert_eq!(e.mt_undo_label(), "Record MIDI");
        assert!(midi_inputs().len() < 1000); // listing works without a device
        let _ = e.midi_tick();
    }
}
