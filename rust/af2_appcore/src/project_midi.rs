// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.
// Adapted from AudiForm 2's app/src/multitrack.rs (MIDI clips land on
// whole beats, trim_midi), app/src/pianoroll.rs (note gestures through
// af2_core::noteops, quantize) and app/src/tempo.rs (tempo, MIDI import),
// © The Audiform2 contributors, GPL-3.0-or-later.

//! MIDI in the Multitrack: MIDI tracks and their clips (they move and
//! trim on whole beats), the notes of a clip as the Piano Roll edits them
//! (every gesture one undo step), quantize, the track's instrument (a
//! built-in synth model or drum kit), the session's tempo and metronome,
//! and MIDI files coming in.

use af2_core::midi::{MidiClip, MidiNote};
use af2_core::noteops as ops;
use af2_core::quantize::Quantize;
use af2_core::{ClipId, TrackId, TrackKind};

use crate::project::{DragKind, Project};

impl Project {
    pub fn midi_clip(&self, id: ClipId) -> Option<&MidiClip> {
        let (ti, ci) = self.session.find_midi(id)?;
        Some(&self.session.tracks[ti].midi[ci])
    }

    fn midi_clip_mut(&mut self, id: ClipId) -> Option<&mut MidiClip> {
        let (ti, ci) = self.session.find_midi(id)?;
        Some(&mut self.session.tracks[ti].midi[ci])
    }

    /// The topmost MIDI clip on track `ti` at `t` seconds.
    pub fn midi_clip_at(&self, ti: usize, t: f64) -> Option<ClipId> {
        let tempo = &self.session.tempo;
        self.session.tracks.get(ti)?.midi.iter().rev().find(|c| {
            let (a, b) = (tempo.secs(c.start), c.end_secs(tempo));
            t >= a && t < b
        }).map(|c| c.id)
    }

    /// A new empty clip `bars` bars long on MIDI track `track` at the bar
    /// line at or before `t` seconds; selected. None on another kind of track.
    pub fn add_midi_clip(&mut self, track: TrackId, t: f64, bars: u32) -> Option<ClipId> {
        let ti = self.session.track_index(track)?;
        if self.session.tracks[ti].kind != TrackKind::Midi {
            return None;
        }
        let tempo = self.session.tempo.clone();
        let start = tempo.bar_floor(tempo.beats(t.max(0.0)));
        let len = (bars.max(1) * tempo.beats_per_bar.max(1)) as f64 * 4.0 / tempo.beat_unit.max(1) as f64;
        let before = self.session.clone();
        let id = self.session.alloc_id();
        let n = self.session.tracks[ti].midi.len() + 1;
        let name = format!("{} {n}", self.session.tracks[ti].name);
        self.session.tracks[ti].midi.push(MidiClip::new(id, name, start, len));
        self.select(Some(id));
        self.commit("New MIDI clip", before);
        Some(id)
    }

    pub(crate) fn begin_midi_move(&mut self, clip: ClipId, t: f64) -> bool {
        let Some(c) = self.midi_clip(clip) else { return false };
        let grab = self.session.tempo.beats(t) - c.start;
        self.select(Some(clip));
        self.start_drag(DragKind::MidiMove { clip, grab });
        true
    }

    /// MIDI clips land on whole beats, on MIDI tracks only.
    pub(crate) fn drag_midi_move(&mut self, clip: ClipId, grab: f64, t: f64, row: Option<usize>) {
        let tempo = self.session.tempo.clone();
        let start = (tempo.beats(t.max(0.0)) - grab).round().max(0.0);
        let Some((ti, ci)) = self.session.find_midi(clip) else { return };
        self.session.tracks[ti].midi[ci].start = start;
        let n = self.session.tracks.len();
        if let Some(to) = row.filter(|&r| r != ti && r < n && self.session.tracks[r].kind == TrackKind::Midi) {
            let c = self.session.tracks[ti].midi.remove(ci);
            self.session.tracks[to].midi.push(c);
            self.selected_track = Some(self.session.tracks[to].id);
        }
        if let Some(d) = &mut self.drag {
            d.snap = Some(tempo.secs(start));
        }
        self.changed_live();
    }

    /// A MIDI clip's end on the nearest whole beat (upstream's trim_midi).
    pub(crate) fn drag_midi_trim(&mut self, clip: ClipId, left: bool, t: f64) {
        let tempo = self.session.tempo.clone();
        let b = tempo.beats(t.max(0.0)).round().max(0.0);
        let Some(c) = self.midi_clip_mut(clip) else { return };
        let end = c.end_beats(&tempo);
        if left {
            let new_start = b.min(end - 0.25).max(0.0);
            let own = c.length / (end - c.start).max(1e-9);
            let d = (new_start - c.start) * own;
            if d.abs() > 1e-12 {
                c.start = new_start;
                c.length = (c.length - d).max(0.25 * own);
                for n in &mut c.notes {
                    n.start -= d;
                }
                for e in &mut c.controls {
                    e.at -= d;
                }
            }
        } else {
            let target = b.max(c.start + 0.25);
            let (mut lo, mut hi) = (0.0f64, (c.length * 4.0).max(target - c.start) * 4.0 + 4.0);
            for _ in 0..60 {
                let mid = (lo + hi) / 2.0;
                let mut probe = c.clone();
                probe.length = mid;
                if probe.end_beats(&tempo) < target {
                    lo = mid;
                } else {
                    hi = mid;
                }
            }
            c.length = hi.max(0.0625);
        }
        self.changed_live();
    }

    // --- Notes (the Piano Roll) -------------------------------------------------

    /// Changes a clip's notes as one undo step named `label`.
    pub fn edit_notes(&mut self, clip: ClipId, label: &str, f: impl FnOnce(&mut Vec<MidiNote>)) -> bool {
        self.edit(label, |s| {
            if let Some((ti, ci)) = s.find_midi(clip) {
                f(&mut s.tracks[ti].midi[ci].notes);
            }
        })
    }

    /// Adds a note; its index.
    pub fn add_note(&mut self, clip: ClipId, n: MidiNote) -> Option<usize> {
        let mut at = None;
        self.edit_notes(clip, "Add note", |notes| {
            notes.push(n);
            at = Some(notes.len() - 1);
        });
        at
    }

    pub fn delete_notes(&mut self, clip: ClipId, idx: &[usize]) -> bool {
        self.edit_notes(clip, if idx.len() > 1 { "Delete notes" } else { "Delete note" }, |notes| ops::remove(notes, idx))
    }

    /// Starts moving or stretching notes (a drag): later calls work from
    /// the notes as they are now.
    pub fn begin_notes(&mut self, clip: ClipId) -> bool {
        let Some(orig) = self.midi_clip(clip).map(|c| c.notes.clone()) else { return false };
        self.start_drag(DragKind::Notes { clip, orig });
        true
    }

    fn with_orig(&mut self, f: impl FnOnce(&mut Vec<MidiNote>, &[MidiNote])) {
        let Some(DragKind::Notes { clip, orig }) = self.drag.as_ref().map(|d| d.kind.clone()) else { return };
        if let Some(c) = self.midi_clip_mut(clip) {
            f(&mut c.notes, &orig);
        }
        self.changed_live();
    }

    /// The notes `idx` moved by `beats` and `semitones` from where they were.
    pub fn move_notes(&mut self, idx: &[usize], beats: f64, semitones: i32) {
        self.with_orig(|n, o| ops::move_from(n, o, idx, beats, semitones));
    }

    pub fn resize_notes_end(&mut self, idx: &[usize], beats: f64) {
        self.with_orig(|n, o| ops::resize_end_from(n, o, idx, beats));
    }

    pub fn resize_notes_start(&mut self, idx: &[usize], beats: f64) {
        self.with_orig(|n, o| ops::resize_start_from(n, o, idx, beats));
    }

    /// Velocity of the notes `idx` (a drag on the velocity lane: live).
    pub fn set_note_velocity(&mut self, clip: ClipId, idx: &[usize], v: u8) {
        if let Some(c) = self.midi_clip_mut(clip) {
            ops::set_velocity(&mut c.notes, idx, v.clamp(1, 127));
        }
        self.changed_live();
    }

    /// Pan of the notes `idx` (a drag on the pan lane: live).
    pub fn set_note_pan(&mut self, clip: ClipId, idx: &[usize], pan: f32) {
        if let Some(c) = self.midi_clip_mut(clip) {
            ops::set_pan(&mut c.notes, idx, pan);
        }
        self.changed_live();
    }

    /// Tuning in cents of the notes `idx` (live).
    pub fn set_note_cents(&mut self, clip: ClipId, idx: &[usize], cents: f32) {
        if let Some(c) = self.midi_clip_mut(clip) {
            ops::set_cents(&mut c.notes, idx, cents);
        }
        self.changed_live();
    }

    /// Draws controller `controller`'s value `frac` (0..1) at beat `b`, the
    /// moves dragged over since `from` giving way (upstream's paint_control);
    /// live, inside a gesture.
    pub fn paint_control(&mut self, clip: ClipId, controller: u8, from: f64, b: f64, frac: f32) {
        use af2_core::midi::{ControlEvent, PITCH_BEND};
        let f = frac.clamp(0.0, 1.0);
        let value = if ControlEvent::is_switch(controller) {
            if f >= 0.5 { 1.0 } else { 0.0 }
        } else if controller == PITCH_BEND {
            (f * 16383.0).round() / 16383.0
        } else {
            (f * 127.0).round() / 127.0
        };
        let Some(c) = self.midi_clip_mut(clip) else { return };
        let controls = &mut c.controls;
        let channel = 0;
        let inside = |at: f64| {
            if b > from {
                at > from && at <= b
            } else if b < from {
                at >= b && at < from
            } else {
                at == b
            }
        };
        controls.retain(|e| !(e.controller == controller && e.channel == channel && inside(e.at)));
        let before = controls
            .iter()
            .filter(|e| e.controller == controller && e.channel == channel && e.at < b)
            .max_by(|x, y| x.at.total_cmp(&y.at))
            .map(|e| e.value);
        if !(ControlEvent::is_switch(controller) && before == Some(value)) {
            controls.push(ControlEvent { at: b.max(0.0), controller, value, channel });
            controls.sort_by(|x, y| x.at.total_cmp(&y.at));
        }
        self.changed_live();
    }

    /// Removes controller `controller`'s moves between beats `a` and `b`.
    pub fn clear_controls(&mut self, clip: ClipId, controller: u8, a: f64, b: f64) -> bool {
        self.edit("Clear controller", |s| {
            if let Some((ti, ci)) = s.find_midi(clip) {
                s.tracks[ti].midi[ci].controls.retain(|e| !(e.controller == controller && e.at >= a && e.at <= b));
            }
        })
    }

    /// The notes `idx` (all when empty) as copied.
    pub fn copy_notes(&self, clip: ClipId, idx: &[usize]) -> Vec<MidiNote> {
        let Some(c) = self.midi_clip(clip) else { return Vec::new() };
        let idx = if idx.is_empty() { (0..c.notes.len()).collect() } else { idx.to_vec() };
        ops::copy(&c.notes, &idx)
    }

    /// Copied notes in at beat `at` (one undo step); their indexes.
    pub fn paste_notes(&mut self, clip: ClipId, copied: &[MidiNote], at: f64) -> Vec<usize> {
        let mut out = Vec::new();
        self.edit_notes(clip, "Paste notes", |notes| out = ops::paste(notes, copied, at.max(0.0)));
        out
    }

    /// A note tool on the notes `idx` (all when empty), one undo step:
    /// 0 set velocity, 1 scale velocity (%), 2 randomize velocity (±), 3
    /// set pan, 4 randomize pan (±), 5 set tuning (cents), 6 randomize
    /// tuning (±), 7 set channel, 8 humanize timing (± beats).
    pub fn note_tool(&mut self, clip: ClipId, idx: &[usize], tool: u8, amount: f64) -> bool {
        let n = self.midi_clip(clip).map_or(0, |c| c.notes.len());
        let idx: Vec<usize> = if idx.is_empty() { (0..n).collect() } else { idx.to_vec() };
        let mut rng = ops::Rng::from_time();
        let label = match tool {
            0 => "Set velocity",
            1 => "Scale velocity",
            2 => "Randomize velocity",
            3 => "Set pan",
            4 => "Randomize pan",
            5 => "Set note pitch",
            6 => "Randomize note pitch",
            7 => "Set channel",
            _ => "Humanize",
        };
        self.edit_notes(clip, label, |notes| match tool {
            0 => ops::set_velocity(notes, &idx, amount.clamp(1.0, 127.0) as u8),
            1 => ops::scale_velocity(notes, &idx, amount),
            2 => ops::randomize_velocity(notes, &idx, amount, &mut rng),
            3 => ops::set_pan(notes, &idx, amount as f32),
            4 => ops::randomize_pan(notes, &idx, amount as f32, &mut rng),
            5 => ops::set_cents(notes, &idx, amount as f32),
            6 => ops::randomize_cents(notes, &idx, amount as f32, &mut rng),
            7 => ops::set_channel(notes, &idx, amount.clamp(0.0, 15.0) as u8),
            _ => ops::humanize(notes, &idx, amount, &mut rng),
        })
    }

    /// Quantizes the notes `idx` (all when empty) to `grid` quarter notes.
    pub fn quantize_notes(&mut self, clip: ClipId, idx: &[usize], grid: f64, strength: f64, swing: f64) -> bool {
        let Some(start) = self.midi_clip(clip).map(|c| c.start) else { return false };
        let q = Quantize { grid, strength, swing, ..Quantize::default() };
        let all = idx.is_empty();
        let idx = idx.to_vec();
        self.edit_notes(clip, "Quantize", |notes| q.notes(notes, start, |i| all || idx.contains(&i)))
    }

    /// The notes of a clip's beats `a..b` and pitches `lo..=hi`.
    pub fn notes_in_box(&self, clip: ClipId, a: f64, b: f64, lo: i32, hi: i32) -> Vec<usize> {
        self.midi_clip(clip).map_or_else(Vec::new, |c| ops::in_box(&c.notes, a, b, lo, hi))
    }

    // --- Instruments, tempo, files ---------------------------------------------

    /// The built-in synth model `k` on a MIDI track (its preset).
    pub fn set_synth(&mut self, track: TrackId, k: usize) -> bool {
        let Some(m) = af2_core::synth_model::SynthModel::ALL.get(k).copied() else { return false };
        self.edit_track(track, "Instrument", |t| {
            t.instrument = m.preset();
            t.soundfont = None;
            t.instrument_plugin = None;
        })
    }

    /// A built-in drum kit plays the track's notes (None: back to the synth).
    /// Plays a drum kit preset (None: the synth). As upstream's
    /// instruments::choose_kit: a kit picked takes every piece group from
    /// it again (levels and tunings stay, they are the mix's).
    pub fn set_drum_kit(&mut self, track: TrackId, k: Option<usize>) -> bool {
        let kit = k.and_then(|k| af2_core::drums::DrumKit::ALL.get(k).copied());
        self.edit_track(track, if kit.is_some() { "Drum Kit" } else { "Instrument" }, |t| {
            if kit.is_some() {
                for part in &mut t.instrument.kit_mix.parts {
                    part.source = None;
                }
            }
            t.instrument.kit = kit;
            // In place of any SoundFont or plug-in instrument (mixwin).
            t.soundfont = None;
            t.instrument_plugin = None;
        })
    }

    /// Changes a drum track's piece groups (the kit each comes from, its
    /// level and tuning) as one undo step, "Drum Pieces".
    pub fn edit_drum_pieces(&mut self, track: TrackId, f: impl FnOnce(&mut af2_core::drums::DrumMix, af2_core::drums::DrumKit)) -> bool {
        self.edit_track(track, "Drum Pieces", |t| {
            if let Some(kit) = t.instrument.kit {
                f(&mut t.instrument.kit_mix, kit);
            }
        })
    }

    pub fn set_tempo(&mut self, bpm: f64, top: u32, unit: u32) -> bool {
        self.edit("Tempo", |s| {
            s.tempo.bpm = bpm.clamp(20.0, 400.0);
            s.tempo.beats_per_bar = top.clamp(1, 32);
            s.tempo.beat_unit = if [2, 4, 8, 16].contains(&unit) { unit } else { 4 };
        })
    }

    /// Changes the tempo map as one undo step (kept tidy).
    pub fn edit_tempo(&mut self, label: &str, f: impl FnOnce(&mut af2_core::midi::Tempo)) -> bool {
        self.edit(label, |s| {
            f(&mut s.tempo);
            s.tempo.normalize();
        })
    }

    /// Changes a track's instrument without an undo step of its own (inside
    /// a `begin_live` gesture, which `end_drag` makes one step).
    pub fn set_instrument_live(&mut self, track: TrackId, f: impl FnOnce(&mut af2_core::midi::Instrument)) {
        if let Some(t) = self.session.track_mut(track) {
            f(&mut t.instrument);
        }
        self.changed_live();
    }

    pub fn set_metronome(&mut self, on: bool) -> bool {
        self.edit(if on { "Metronome on" } else { "Metronome off" }, |s| s.tempo.metronome = on)
    }

    /// A MIDI file's tracks as new MIDI tracks (the session takes its tempo
    /// when it has no changes of its own). How many tracks came in.
    pub fn import_midi(&mut self, bytes: &[u8]) -> Result<usize, String> {
        let imp = af2_interop::smf::read(bytes)?;
        if imp.tracks.is_empty() {
            return Err("The MIDI file has no notes.".into());
        }
        let replace = imp.has_tempo && !self.session.tempo.has_changes();
        let before = self.session.clone();
        let ids = af2_interop::smf::add_to_session(&mut self.session, &imp, replace);
        self.commit("Import MIDI File", before);
        Ok(ids.len())
    }

    /// The session's MIDI clips as a Standard MIDI File.
    pub fn export_midi(&self) -> Result<Vec<u8>, String> {
        af2_interop::smf::write(&self.session)
    }

    pub fn changed_live(&mut self) {
        self.changed();
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    use af2_core::Session;

    fn note(pitch: u8, start: f64, length: f64) -> MidiNote {
        MidiNote { pitch, start, length, velocity: 100, channel: 0, pan: 0.0, cents: 0.0 }
    }

    fn project() -> (Project, TrackId, ClipId) {
        let mut p = Project::new(Session::new("T", 48_000, 1));
        let before = p.session.clone();
        let t = p.session.add_track_of(TrackKind::Midi);
        p.commit("Add MIDI track", before);
        let c = p.add_midi_clip(t, 2.3, 2).unwrap();
        (p, t, c)
    }

    #[test]
    fn clips_start_on_bars_move_on_beats_and_trim() {
        let (mut p, t, c) = project();
        let clip = p.midi_clip(c).unwrap();
        assert_eq!((clip.start, clip.length), (4.0, 8.0), "120 bpm 4/4: the bar at 2 s, two bars");
        // Not on an audio track.
        let audio = p.session.tracks[0].id;
        assert!(p.add_midi_clip(audio, 0.0, 1).is_none());
        assert_eq!(p.midi_clip_at(1, 2.5), Some(c));
        // Grabbed at 2.5 s (beat 5), dropped at 3.3 s: start on a whole beat.
        assert!(p.begin_move(c, 2.5, false));
        p.drag_move(3.3, Some(1), Default::default());
        p.end_drag("");
        assert_eq!(p.midi_clip(c).unwrap().start, 6.0);
        assert_eq!(p.undo_label(), Some("Move clip"));
        // Not onto the audio track.
        p.begin_move(c, 3.1, false);
        p.drag_move(3.1, Some(0), Default::default());
        p.end_drag("");
        assert_eq!(p.session.find_midi(c).unwrap().0, 1);
        // Trim the end to beat 10.
        p.begin_trim(c, false);
        p.drag_trim(5.0, Default::default());
        p.end_drag("");
        assert!((p.midi_clip(c).unwrap().end_beats(&p.session.tempo) - 10.0).abs() < 1e-3);
        // Delete with the clip selection.
        p.select(Some(c));
        assert!(p.delete_selected("Delete clip"));
        assert!(p.session.tracks[1].midi.is_empty());
        let _ = t;
    }

    #[test]
    fn note_gestures_quantize_and_undo() {
        let (mut p, _, c) = project();
        let i = p.add_note(c, note(60, 0.1, 1.0)).unwrap();
        p.add_note(c, note(64, 1.05, 0.5));
        assert!(p.begin_notes(c));
        p.move_notes(&[i], 1.0, 2);
        p.move_notes(&[i], 2.0, 3); // from the original, not cumulative
        p.end_drag("Move notes");
        let n = p.midi_clip(c).unwrap().notes[i];
        assert_eq!((n.pitch, n.start), (63, 2.1));
        assert_eq!(p.undo_label(), Some("Move notes"));
        p.begin_notes(c);
        p.resize_notes_end(&[i], -5.0);
        p.end_drag("Stretch notes");
        assert!(p.midi_clip(c).unwrap().notes[i].length > 0.0, "never below the shortest note");
        assert!(p.quantize_notes(c, &[], 0.5, 1.0, 0.0));
        let ns = &p.midi_clip(c).unwrap().notes;
        assert_eq!(ns[0].start, 2.0);
        assert_eq!(ns[1].start, 1.0);
        assert_eq!(p.notes_in_box(c, 0.9, 1.2, 60, 70), vec![1]);
        assert!(p.delete_notes(c, &[0]));
        assert_eq!(p.midi_clip(c).unwrap().notes.len(), 1);
        p.undo();
        assert_eq!(p.midi_clip(c).unwrap().notes.len(), 2);
    }

    #[test]
    fn drum_pieces_from_other_kits_mix_reset_and_undo() {
        use crate::synth_params::{drum_source, set_drum_source};
        use af2_core::drums::DrumKit;
        let (mut p, t, _) = project();
        assert!(p.set_drum_kit(t, Some(0)));
        assert_eq!(p.undo_label(), Some("Drum Kit"));
        let kit = || DrumKit::ALL[0];
        // The snare (part 1) from the second kit: mixed, one step.
        assert!(p.edit_drum_pieces(t, |m, k| set_drum_source(m, k, 1, 1)));
        assert_eq!(p.undo_label(), Some("Drum Pieces"));
        let mix = p.session.tracks[1].instrument.kit_mix;
        assert_eq!(drum_source(&mix, kit(), 1), 1);
        assert_eq!(drum_source(&mix, kit(), 0), 0);
        // Its own kit again is "from the kit", not a source of its own.
        assert!(p.edit_drum_pieces(t, |m, k| set_drum_source(m, k, 1, 0)));
        assert!(p.session.tracks[1].instrument.kit_mix.is_default());
        p.undo();
        assert_eq!(drum_source(&p.session.tracks[1].instrument.kit_mix, kit(), 1), 1);
        // Picking the kit preset takes every piece from it; levels stay.
        p.edit_drum_pieces(t, |m, _| crate::synth_params::set_drum_part(m, 0, -6.0, 0.0));
        assert!(p.set_drum_kit(t, Some(0)));
        let mix = p.session.tracks[1].instrument.kit_mix;
        assert_eq!(drum_source(&mix, kit(), 1), 0);
        assert_eq!(crate::synth_params::drum_part(&mix, 0).0, -6.0);
        // Reset All Pieces.
        assert!(p.edit_drum_pieces(t, |m, _| *m = af2_core::drums::DrumMix::default()));
        assert!(p.session.tracks[1].instrument.kit_mix.is_default());
        assert!(!p.edit_drum_pieces(t, |m, _| *m = af2_core::drums::DrumMix::default()), "nothing to reset");
    }

    #[test]
    fn instruments_tempo_and_midi_files() {
        let (mut p, t, c) = project();
        assert!(p.set_synth(t, 5));
        assert_eq!(p.session.tracks[1].instrument.ext.model, af2_core::synth_model::SynthModel::ALL[5]);
        assert!(p.set_drum_kit(t, Some(1)));
        assert!(p.session.tracks[1].instrument.kit.is_some());
        assert!(p.set_tempo(90.0, 3, 4));
        assert_eq!(p.session.tempo.beats_per_bar, 3);
        assert!(p.set_metronome(true));
        p.add_note(c, note(60, 0.0, 1.0));
        let bytes = p.export_midi().unwrap();
        let mut q = Project::new(Session::new("U", 48_000, 0));
        assert_eq!(q.import_midi(&bytes).unwrap(), 1);
        assert_eq!(q.session.tracks[0].kind, TrackKind::Midi);
        assert_eq!(q.session.tracks[0].midi[0].notes.len(), 1);
        assert!((q.session.tempo.bpm - 90.0).abs() < 0.01, "the file's tempo");
        assert!(q.import_midi(b"nope").is_err());
    }
}
