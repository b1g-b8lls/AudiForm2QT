// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.

//! MIDI through the bridge: MIDI tracks and clips, a clip's notes for the
//! Piano Roll, instruments, tempo and MIDI files. The model is
//! `af2_appcore::project_midi`.

use af2_core::midi::{note_name, MidiNote};
use af2_core::TrackKind;

use crate::ffi::{NoteInfo, TempoInfo};
use crate::Editor;

pub fn synth_models() -> Vec<String> {
    af2_core::synth_model::SynthModel::ALL.iter().map(|m| m.name().to_string()).collect()
}

pub fn drum_kits() -> Vec<String> {
    af2_core::drums::DrumKit::ALL.iter().map(|k| k.name().to_string()).collect()
}

pub fn midi_note_name(pitch: u8) -> String {
    note_name(pitch)
}

impl Editor {
    pub(crate) fn mt_add_midi_track(&mut self) -> u64 {
        let id = self.multi.project.as_mut().map_or(0, |p| p.add_track(TrackKind::Midi));
        self.mt_edited(true);
        id
    }

    /// A new empty clip `bars` long at the bar at or before `t`; -1 when
    /// the track isn't a MIDI track.
    pub(crate) fn mt_add_midi_clip(&mut self, track: u64, t: f64, bars: u32) -> i64 {
        let id = self.multi.project.as_mut().and_then(|p| p.add_midi_clip(track, t, bars));
        self.mt_edited(id.is_some());
        id.map_or(-1, |c| c as i64)
    }

    pub(crate) fn mt_is_midi_clip(&self, clip: u64) -> bool {
        self.multi.project.as_ref().is_some_and(|p| p.midi_clip(clip).is_some())
    }

    /// Clip `clip`'s start and end in seconds and its own length in beats
    /// (where the Piano Roll's beats run), as [start, end, length, start_beats].
    pub(crate) fn mt_midi_span(&self, clip: u64) -> Vec<f64> {
        let Some(p) = self.multi.project.as_ref() else { return Vec::new() };
        let Some(c) = p.midi_clip(clip) else { return Vec::new() };
        let t = &p.session.tempo;
        vec![t.secs(c.start), c.end_secs(t), c.length, c.start]
    }

    pub(crate) fn mt_midi_notes(&self, clip: u64) -> Vec<NoteInfo> {
        let Some(c) = self.multi.project.as_ref().and_then(|p| p.midi_clip(clip)) else { return Vec::new() };
        c.notes
            .iter()
            .map(|n| NoteInfo { pitch: n.pitch, start: n.start, length: n.length, velocity: n.velocity, channel: n.channel })
            .collect()
    }

    /// Seconds on the timeline of beat `beats` of clip `clip`.
    pub(crate) fn mt_midi_secs(&self, clip: u64, beats: f64) -> f64 {
        let Some(p) = self.multi.project.as_ref() else { return 0.0 };
        p.midi_clip(clip).map_or(0.0, |c| c.secs_at(beats, &p.session.tempo))
    }

    /// Beat of clip `clip` at `secs` on the timeline.
    pub(crate) fn mt_midi_beats(&self, clip: u64, secs: f64) -> f64 {
        let Some(p) = self.multi.project.as_ref() else { return 0.0 };
        p.midi_clip(clip).map_or(0.0, |c| c.local_at(p.session.tempo.beats(secs), &p.session.tempo))
    }

    pub(crate) fn mt_add_note(&mut self, clip: u64, pitch: u8, start: f64, length: f64, velocity: u8) -> i64 {
        let n = MidiNote {
            pitch: pitch.min(127),
            start: start.max(0.0),
            length: length.max(1.0 / 64.0),
            velocity: velocity.clamp(1, 127),
            channel: 0,
            pan: 0.0,
            cents: 0.0,
        };
        let at = self.multi.project.as_mut().and_then(|p| p.add_note(clip, n));
        self.mt_edited(at.is_some());
        at.map_or(-1, |i| i as i64)
    }

    pub(crate) fn mt_delete_notes(&mut self, clip: u64, idx: &[u32]) -> bool {
        let idx: Vec<usize> = idx.iter().map(|&i| i as usize).collect();
        let ok = !idx.is_empty() && self.multi.project.as_mut().is_some_and(|p| p.delete_notes(clip, &idx));
        self.mt_edited(ok)
    }

    pub(crate) fn mt_begin_notes(&mut self, clip: u64) -> bool {
        self.multi.project.as_mut().is_some_and(|p| p.begin_notes(clip))
    }

    /// What a notes drag does to `idx`: 0 move (beats, semitones), 1
    /// stretch the end, 2 stretch the start (beats).
    pub(crate) fn mt_drag_notes(&mut self, idx: &[u32], what: u8, beats: f64, semitones: i32) {
        let idx: Vec<usize> = idx.iter().map(|&i| i as usize).collect();
        if let Some(p) = self.multi.project.as_mut() {
            match what {
                0 => p.move_notes(&idx, beats, semitones),
                1 => p.resize_notes_end(&idx, beats),
                _ => p.resize_notes_start(&idx, beats),
            }
        }
        self.mt_edited(true);
    }

    /// Velocity while dragging on the lane (inside a `mt_begin_live`).
    pub(crate) fn mt_set_note_velocity(&mut self, clip: u64, idx: &[u32], velocity: u8) {
        let idx: Vec<usize> = idx.iter().map(|&i| i as usize).collect();
        if let Some(p) = self.multi.project.as_mut() {
            p.set_note_velocity(clip, &idx, velocity);
        }
        self.mt_edited(true);
    }

    pub(crate) fn mt_quantize_notes(&mut self, clip: u64, idx: &[u32], grid: f64, strength: f64, swing: f64) -> bool {
        let idx: Vec<usize> = idx.iter().map(|&i| i as usize).collect();
        let ok = self.multi.project.as_mut().is_some_and(|p| p.quantize_notes(clip, &idx, grid, strength, swing));
        self.mt_edited(ok)
    }

    pub(crate) fn mt_notes_in_box(&self, clip: u64, a: f64, b: f64, lo: i32, hi: i32) -> Vec<u32> {
        self.multi
            .project
            .as_ref()
            .map_or_else(Vec::new, |p| p.notes_in_box(clip, a, b, lo, hi))
            .into_iter()
            .map(|i| i as u32)
            .collect()
    }

    // --- Instruments, tempo, files ---

    /// A MIDI track's instrument: [synth model index, drum kit index or -1].
    pub(crate) fn mt_instrument(&self, track: u64) -> Vec<i32> {
        let Some(t) = self.multi.project.as_ref().and_then(|p| p.session.tracks.iter().find(|t| t.id == track)) else {
            return vec![0, -1];
        };
        let model = af2_core::synth_model::SynthModel::ALL.iter().position(|m| *m == t.instrument.ext.model).unwrap_or(0);
        let kit = t
            .instrument
            .kit
            .and_then(|k| af2_core::drums::DrumKit::ALL.iter().position(|x| *x == k))
            .map_or(-1, |k| k as i32);
        vec![model as i32, kit]
    }

    pub(crate) fn mt_set_synth(&mut self, track: u64, model: u32) -> bool {
        let ok = self.multi.project.as_mut().is_some_and(|p| p.set_synth(track, model as usize));
        self.mt_edited(ok)
    }

    pub(crate) fn mt_set_drum_kit(&mut self, track: u64, kit: i32) -> bool {
        let ok = self.multi.project.as_mut().is_some_and(|p| p.set_drum_kit(track, (kit >= 0).then_some(kit as usize)));
        self.mt_edited(ok)
    }

    pub(crate) fn mt_tempo(&self) -> TempoInfo {
        let t = self.multi.project.as_ref().map(|p| p.session.tempo.clone()).unwrap_or_default();
        TempoInfo { bpm: t.bpm, beats_per_bar: t.beats_per_bar, beat_unit: t.beat_unit, metronome: t.metronome }
    }

    pub(crate) fn mt_set_tempo(&mut self, bpm: f64, top: u32, unit: u32) -> bool {
        let ok = self.multi.project.as_mut().is_some_and(|p| p.set_tempo(bpm, top, unit));
        self.mt_edited(ok)
    }

    pub(crate) fn mt_set_metronome(&mut self, on: bool) -> bool {
        let ok = self.multi.project.as_mut().is_some_and(|p| p.set_metronome(on));
        self.mt_edited(ok)
    }

    /// Bar lines and beats for rulers: seconds of beat `beats` on the
    /// session's tempo map, and back.
    pub(crate) fn mt_beat_secs(&self, beats: f64) -> f64 {
        self.multi.project.as_ref().map_or(beats * 0.5, |p| p.session.tempo.secs(beats))
    }

    pub(crate) fn mt_secs_beat(&self, secs: f64) -> f64 {
        self.multi.project.as_ref().map_or(secs * 2.0, |p| p.session.tempo.beats(secs))
    }

    /// A MIDI file's tracks as new MIDI tracks; how many.
    pub(crate) fn mt_import_midi(&mut self, path: &str) -> Result<u32, String> {
        let bytes = std::fs::read(path).map_err(|e| format!("Could not read {path}: {e}"))?;
        let p = self.multi.project.as_mut().ok_or("No session is open.")?;
        let n = p.import_midi(&bytes)?;
        self.mt_edited(true);
        Ok(n as u32)
    }

    pub(crate) fn mt_export_midi(&self, path: &str) -> Result<(), String> {
        let p = self.multi.project.as_ref().ok_or("No session is open.")?;
        let bytes = p.export_midi()?;
        std::fs::write(path, bytes).map_err(|e| format!("Could not write {path}: {e}"))
    }
}

#[cfg(test)]
mod tests {
    #[test]
    fn a_midi_track_clip_and_notes() {
        let mut e = crate::new_editor_for_tests();
        e.set_multitrack(true);
        let t = e.mt_add_midi_track();
        assert_eq!(e.mt_tracks().last().unwrap().kind, 2);
        let audio = e.mt_tracks()[0].id;
        assert_eq!(e.mt_add_midi_clip(audio, 0.0, 1), -1);
        let c = e.mt_add_midi_clip(t, 0.0, 1) as u64;
        assert!(e.mt_is_midi_clip(c));
        let clip = e.mt_clips().into_iter().find(|x| x.id == c).unwrap();
        assert!(clip.midi);
        assert!((clip.length - 2.0).abs() < 1e-9, "one bar of 4/4 at 120");
        assert_eq!(e.mt_clip_at(clip.track, 1.0), c as i64);
        let i = e.mt_add_note(c, 60, 0.5, 1.0, 90);
        assert_eq!(i, 0);
        assert!(e.mt_begin_notes(c));
        e.mt_drag_notes(&[0], 0, 1.0, 12);
        assert!(e.mt_end_drag("Move notes"));
        let n = &e.mt_midi_notes(c)[0];
        assert_eq!((n.pitch, n.start), (72, 1.5));
        assert!((e.mt_midi_secs(c, 2.0) - 1.0).abs() < 1e-9);
        assert!((e.mt_midi_beats(c, 1.0) - 2.0).abs() < 1e-9);
        assert!(e.mt_quantize_notes(c, &[], 1.0, 1.0, 0.0));
        assert_eq!(e.mt_midi_notes(c)[0].start.fract(), 0.0, "on a whole beat");
        assert!(e.mt_set_synth(t, 3));
        assert_eq!(e.mt_instrument(t), vec![3, -1]);
        assert!(e.mt_set_tempo(60.0, 3, 4));
        assert_eq!(e.mt_tempo().beats_per_bar, 3);
        assert!(e.mt_delete_notes(c, &[0]));
        assert!(e.mt_midi_notes(c).is_empty());
        let path = std::env::temp_dir().join(format!("af2qt-midi-{}.mid", std::process::id()));
        e.mt_add_note(c, 64, 0.0, 1.0, 100);
        e.mt_export_midi(path.to_str().unwrap()).unwrap();
        assert_eq!(e.mt_import_midi(path.to_str().unwrap()).unwrap(), 1);
        let _ = std::fs::remove_file(path);
        assert!(!super::synth_models().is_empty() && !super::drum_kits().is_empty());
    }

    #[test]
    fn a_midi_note_is_heard_in_the_mixdown() {
        let mut e = crate::new_editor_for_tests();
        e.set_multitrack(true);
        let t = e.mt_add_midi_track();
        let c = e.mt_add_midi_clip(t, 0.0, 1) as u64;
        e.mt_add_note(c, 60, 0.0, 2.0, 110);
        e.mt_mixdown_to_doc(false).unwrap();
        let d = e.doc().unwrap();
        let peak = d.buf().channels.iter().flatten().fold(0.0f32, |m, s| m.max(s.abs()));
        assert!(peak > 0.01, "the synth plays the note: peak {peak}");
    }
}
