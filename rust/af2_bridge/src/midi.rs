// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.

//! MIDI through the bridge: MIDI tracks and clips, a clip's notes for the
//! Piano Roll, instruments, tempo and MIDI files. The model is
//! `af2_appcore::project_midi`.

use af2_core::midi::{note_name, MidiNote};
use af2_core::TrackKind;

use crate::ffi::{NoteInfo, SynthParam, TempoChangeInfo, TempoInfo};
use crate::Editor;

pub fn synth_models() -> Vec<String> {
    af2_core::synth_model::SynthModel::ALL.iter().map(|m| m.name().to_string()).collect()
}

pub fn drum_kits() -> Vec<String> {
    af2_core::drums::DrumKit::ALL.iter().map(|k| k.name().to_string()).collect()
}

pub fn drum_kit_shorts() -> Vec<String> {
    af2_core::drums::DrumKit::ALL.iter().map(|k| k.short().to_string()).collect()
}

pub fn drum_kit_blurbs() -> Vec<String> {
    af2_core::drums::DrumKit::ALL.iter().map(|k| k.blurb().to_string()).collect()
}

pub fn midi_note_name(pitch: u8) -> String {
    note_name(pitch)
}

/// The synth's controls, for a window built from them.
pub fn synth_params() -> Vec<SynthParam> {
    use af2_appcore::synth_params::{params, Kind};
    params()
        .into_iter()
        .map(|p| {
            let (kind, min, max, def, log, choices) = match p.kind {
                Kind::Num(lo, hi, d, l) => (0, lo, hi, d, l, Vec::new()),
                Kind::Int(lo, hi) => (1, lo as f64, hi as f64, 0.0, false, Vec::new()),
                Kind::Choice(o) => (2, 0.0, 0.0, 0.0, false, o.iter().map(|s| s.to_string()).collect()),
                Kind::Toggle => (3, 0.0, 1.0, 0.0, false, Vec::new()),
            };
            SynthParam { section: p.section.into(), key: p.key.into(), label: p.label.into(), kind, min, max, def, log, choices }
        })
        .collect()
}

pub fn drum_parts() -> Vec<String> {
    af2_appcore::synth_params::drum_parts().into_iter().map(String::from).collect()
}

thread_local! {
    /// The keys held by `mt_audition_on` and not yet let go, kept whether
    /// or not a device sounds them (the Instrument window's pads, tests).
    static AUDITION_HELD: std::cell::RefCell<Vec<u8>> = const { std::cell::RefCell::new(Vec::new()) };
}

/// A key's General MIDI drum name ("" for none).
pub fn gm_drum_name(key: u8) -> String {
    af2_core::drums::gm_drum_name(key).to_string()
}

/// The controllers offered as lanes: "number\tname".
pub fn midi_controllers() -> Vec<String> {
    use af2_core::midi::{ControlEvent, AFTERTOUCH, PITCH_BEND};
    [1u8, 2, 7, 10, 11, 64, 66, 67, AFTERTOUCH, PITCH_BEND]
        .iter()
        .map(|&c| format!("{c}\t{}", ControlEvent::name(c)))
        .collect()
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
            .map(|n| NoteInfo {
                pitch: n.pitch,
                start: n.start,
                length: n.length,
                velocity: n.velocity,
                channel: n.channel,
                pan: n.pan,
                cents: n.tuning(),
            })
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

    pub(crate) fn mt_set_note_pan(&mut self, clip: u64, idx: &[u32], pan: f32) {
        let idx: Vec<usize> = idx.iter().map(|&i| i as usize).collect();
        if let Some(p) = self.multi.project.as_mut() {
            p.set_note_pan(clip, &idx, pan);
        }
        self.mt_edited(true);
    }

    pub(crate) fn mt_set_note_cents(&mut self, clip: u64, idx: &[u32], cents: f32) {
        let idx: Vec<usize> = idx.iter().map(|&i| i as usize).collect();
        if let Some(p) = self.multi.project.as_mut() {
            p.set_note_cents(clip, &idx, cents);
        }
        self.mt_edited(true);
    }

    /// Controller `controller`'s moves in clip `clip`: [beat, value 0..1, ...].
    pub(crate) fn mt_midi_controls(&self, clip: u64, controller: u8) -> Vec<f64> {
        let Some(c) = self.multi.project.as_ref().and_then(|p| p.midi_clip(clip)) else { return Vec::new() };
        c.controls.iter().filter(|e| e.controller == controller).flat_map(|e| [e.at, e.value as f64]).collect()
    }

    /// Draws a controller value (inside a `mt_begin_live` gesture).
    pub(crate) fn mt_paint_control(&mut self, clip: u64, controller: u8, from: f64, at: f64, value: f32) {
        if let Some(p) = self.multi.project.as_mut() {
            p.paint_control(clip, controller, from, at, value);
        }
        self.mt_edited(true);
    }

    pub(crate) fn mt_clear_controls(&mut self, clip: u64, controller: u8, a: f64, b: f64) -> bool {
        let ok = self.multi.project.as_mut().is_some_and(|p| p.clear_controls(clip, controller, a, b));
        self.mt_edited(ok)
    }

    /// A MIDI track plays a drum kit (its notes are drums by name).
    pub(crate) fn mt_is_drum_track(&self, track: u64) -> bool {
        self.multi
            .project
            .as_ref()
            .and_then(|p| p.session.tracks.iter().find(|t| t.id == track))
            .is_some_and(|t| t.instrument.kit.is_some())
    }

    /// Starts a note on track `track`'s built-in instrument (the Piano Roll
    /// sounding what is drawn and the keys clicked).
    pub(crate) fn mt_audition_on(&mut self, track: u64, pitch: u8, velocity: u8, pan: f32) {
        if self.multi.project.as_ref().is_some_and(|p| p.session.tracks.iter().any(|t| t.id == track)) {
            AUDITION_HELD.with(|h| {
                let mut h = h.borrow_mut();
                if !h.contains(&pitch) {
                    h.push(pitch);
                }
            });
        }
        if self.mt_audition_prepare(track) {
            if let Some(e) = self.engine.as_mut() {
                e.note_on(pitch, velocity, pan);
            }
        }
    }

    /// Points the engine's audition at track `track`'s instrument, built
    /// only when the track or its settings changed.
    pub(crate) fn mt_audition_prepare(&mut self, track: u64) -> bool {
        let Some(t) = self.multi.project.as_ref().and_then(|p| p.session.tracks.iter().find(|t| t.id == track)) else {
            return false;
        };
        let inst = t.instrument;
        let key = format!("{track}:{}", serde_json::to_string(&inst).unwrap_or_default());
        let Some(e) = self.engine.as_mut() else { return false };
        if self.audition_key.as_deref() != Some(key.as_str()) {
            e.set_audition(af2_engine::soundfont::Audition::synth(inst, e.rate));
            self.audition_key = Some(key);
        }
        true
    }

    pub(crate) fn mt_audition_off(&mut self, pitch: u8) {
        AUDITION_HELD.with(|h| h.borrow_mut().retain(|&k| pitch != 255 && k != pitch));
        if let Some(e) = self.engine.as_mut() {
            if pitch == 255 {
                e.all_notes_off();
            } else {
                e.note_off(pitch);
            }
        }
    }

    /// The key drum part `part`'s pad plays (0 for none).
    pub(crate) fn mt_drum_pad_key(&self, part: u32) -> u8 {
        af2_appcore::synth_params::drum_pad_key(part as usize)
    }

    /// The keys auditioned and still held, in the order pressed.
    pub(crate) fn mt_audition_held(&self) -> Vec<u8> {
        AUDITION_HELD.with(|h| h.borrow().clone())
    }

    /// Copies the notes `idx` (all when empty) for Paste.
    pub(crate) fn mt_copy_notes(&mut self, clip: u64, idx: &[u32]) -> u32 {
        let idx: Vec<usize> = idx.iter().map(|&i| i as usize).collect();
        self.note_clipboard = self.multi.project.as_ref().map(|p| p.copy_notes(clip, &idx)).unwrap_or_default();
        self.note_clipboard.len() as u32
    }

    /// The copied notes in at beat `at`; their indexes.
    pub(crate) fn mt_paste_notes(&mut self, clip: u64, at: f64) -> Vec<u32> {
        let copied = self.note_clipboard.clone();
        if copied.is_empty() {
            return Vec::new();
        }
        let out = self.multi.project.as_mut().map(|p| p.paste_notes(clip, &copied, at)).unwrap_or_default();
        self.mt_edited(!out.is_empty());
        out.into_iter().map(|i| i as u32).collect()
    }

    pub(crate) fn mt_note_tool(&mut self, clip: u64, idx: &[u32], tool: u8, amount: f64) -> bool {
        let idx: Vec<usize> = idx.iter().map(|&i| i as usize).collect();
        let ok = self.multi.project.as_mut().is_some_and(|p| p.note_tool(clip, &idx, tool, amount));
        self.mt_edited(ok)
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

    /// The tempo changes after the start, in bar order.
    pub(crate) fn mt_tempo_changes(&self) -> Vec<TempoChangeInfo> {
        let Some(p) = self.multi.project.as_ref() else { return Vec::new() };
        p.session
            .tempo
            .changes
            .iter()
            .map(|c| TempoChangeInfo {
                bar: c.bar,
                bpm: c.bpm,
                beats_per_bar: c.beats_per_bar,
                beat_unit: c.beat_unit,
                ramp_from: c.kind.ramp_from().map_or(-1, |b| b as i64),
            })
            .collect()
    }

    /// A change at bar `bar` (from 1) with the values in effect there; its index.
    pub(crate) fn mt_tempo_add_change(&mut self, bar: u32) -> i32 {
        let mut at = -1;
        let ok = self.multi.project.as_mut().is_some_and(|p| {
            p.edit_tempo("Add tempo change", |t| at = t.add_change(bar.max(1)) as i32)
        });
        self.mt_edited(ok);
        at
    }

    /// The tempo and meter of change `i` (-1: the start).
    pub(crate) fn mt_tempo_set_change(&mut self, i: i32, bpm: f64, top: u32, unit: u32) -> bool {
        let ok = self.multi.project.as_mut().is_some_and(|p| {
            p.edit_tempo("Tempo map", |t| t.set_values((i >= 0).then_some(i as usize), bpm, top, unit))
        });
        self.mt_edited(ok)
    }

    pub(crate) fn mt_tempo_move_change(&mut self, i: u32, bar: u32) -> bool {
        let ok = self.multi.project.as_mut().is_some_and(|p| {
            p.edit_tempo("Move tempo change", |t| {
                if (i as usize) < t.changes.len() {
                    t.move_change(i as usize, bar.max(1));
                }
            })
        });
        self.mt_edited(ok)
    }

    /// Change `i` glides in from bar `from` (-1: immediate).
    pub(crate) fn mt_tempo_set_ramp(&mut self, i: u32, from: i64) -> bool {
        let ok = self.multi.project.as_mut().is_some_and(|p| {
            p.edit_tempo(if from < 0 { "Immediate tempo change" } else { "Gradual tempo change" }, |t| {
                if (i as usize) < t.changes.len() {
                    t.set_ramp(i as usize, (from >= 0).then_some(from as u32));
                }
            })
        });
        self.mt_edited(ok)
    }

    pub(crate) fn mt_tempo_remove_change(&mut self, i: u32) -> bool {
        let ok = self.multi.project.as_mut().is_some_and(|p| {
            p.edit_tempo("Delete tempo change", |t| {
                if (i as usize) < t.changes.len() {
                    t.remove_change(i as usize);
                }
            })
        });
        self.mt_edited(ok)
    }

    /// Seconds where bar `bar` (from 0) starts on the session's tempo map.
    pub(crate) fn mt_bar_secs(&self, bar: u32) -> f64 {
        self.multi.project.as_ref().map_or(bar as f64 * 2.0, |p| p.session.tempo.secs(p.session.tempo.bar_start(bar)))
    }

    /// A synth control's value as text (see `af2_appcore::synth_params`).
    pub(crate) fn mt_synth_get(&self, track: u64, key: &str) -> String {
        self.multi
            .project
            .as_ref()
            .and_then(|p| p.session.tracks.iter().find(|t| t.id == track))
            .and_then(|t| af2_appcore::synth_params::get(&t.instrument, key))
            .unwrap_or_default()
    }

    /// Sets a synth control (inside `mt_begin_live` .. `mt_end_drag`).
    pub(crate) fn mt_synth_set(&mut self, track: u64, key: &str, text: &str) -> bool {
        let mut ok = false;
        if let Some(p) = self.multi.project.as_mut() {
            p.set_instrument_live(track, |i| ok = af2_appcore::synth_params::set(i, key, text));
        }
        self.mt_edited(ok)
    }

    /// The drum part's [level dB, tuning semitones].
    pub(crate) fn mt_drum_part(&self, track: u64, part: u32) -> Vec<f32> {
        let Some(t) = self.multi.project.as_ref().and_then(|p| p.session.tracks.iter().find(|t| t.id == track)) else {
            return vec![0.0, 0.0];
        };
        let (l, tu) = af2_appcore::synth_params::drum_part(&t.instrument.kit_mix, part as usize);
        vec![l, tu]
    }

    pub(crate) fn mt_drum_source(&self, track: u64, part: u32) -> i32 {
        let Some(t) = self.multi.project.as_ref().and_then(|p| p.session.tracks.iter().find(|t| t.id == track)) else {
            return -1;
        };
        t.instrument.kit.map_or(-1, |kit| af2_appcore::synth_params::drum_source(&t.instrument.kit_mix, kit, part as usize))
    }

    pub(crate) fn mt_set_drum_source(&mut self, track: u64, part: u32, kit: u32) -> bool {
        let ok = self.multi.project.as_mut().is_some_and(|p| {
            p.edit_drum_pieces(track, |mix, preset| af2_appcore::synth_params::set_drum_source(mix, preset, part as usize, kit as usize))
        });
        self.mt_edited(ok)
    }

    pub(crate) fn mt_reset_drum_pieces(&mut self, track: u64) -> bool {
        let ok = self
            .multi
            .project
            .as_mut()
            .is_some_and(|p| p.edit_drum_pieces(track, |mix, _| *mix = af2_core::drums::DrumMix::default()));
        self.mt_edited(ok)
    }

    /// Sets a drum part's level and tuning (inside a live gesture).
    pub(crate) fn mt_set_drum_part(&mut self, track: u64, part: u32, level_db: f32, tune: f32) {
        if let Some(p) = self.multi.project.as_mut() {
            p.set_instrument_live(track, |i| af2_appcore::synth_params::set_drum_part(&mut i.kit_mix, part as usize, level_db, tune));
        }
        self.mt_edited(true);
    }

    /// The Instrument window's waveform (`synth_preview`): the sound and
    /// the sound before the filter, one after the other.
    pub(crate) fn mt_synth_preview(&self, track: u64) -> Vec<f32> {
        let Some(t) = self.multi.project.as_ref().and_then(|p| p.session.tracks.iter().find(|t| t.id == track)) else {
            return Vec::new();
        };
        let (mut out, open) = synth_preview(&t.instrument);
        out.extend(open);
        out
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

/// The preview's note (A3) and sample rate.
const PREVIEW_PITCH: u8 = 57;
const PREVIEW_RATE: u32 = 48_000;

/// The voice's sound for a held A3 once its envelopes have settled, and
/// the same with the filter wide open (the ghost), from the same sample
/// (upstream's synth_ui.rs `render_preview`): rendered with the synth's own
/// engine, the LFO, chorus and echo left out so the shape holds still.
/// Two cycles of its lowest part, from a rising zero.
pub(crate) fn synth_preview(inst: &af2_core::midi::Instrument) -> (Vec<f32>, Vec<f32>) {
    use af2_core::synth_model::{FilterKind, FilterType};
    use af2_engine::synth::{note, Synth};
    let mut still = *inst;
    still.ext.lfo_depth = 0.0;
    still.ext.chorus = 0.0;
    still.ext.echo = 0.0;
    still.ext.glide = 0.0;
    let mut open = still;
    open.cutoff = 18_000.0;
    open.resonance = 0.0;
    open.ext.filter_type = FilterType::LowPass;
    open.ext.filter_kind = FilterKind::Classic;
    open.ext.drive = 0.0;
    open.ext.filter_env = 0.0;
    open.ext.key_track = 0.0;
    open.ext.vel_filter = 0.0;
    open.ext.lfo_filter = 0.0;
    open.ext.accent = 0.0;

    let n = note(0.0, 1.0e4, PREVIEW_PITCH, 100, 0.0);
    let x = inst.ext;
    let semis = |o: i8, s: i8, cents: f32| 2f32.powf((f32::from(o) * 12.0 + f32::from(s) + cents / 100.0) / 12.0);
    let r1 = semis(x.osc1_octave, x.osc1_semi, x.osc1_fine);
    let r2 = semis(x.osc2_octave, x.osc2_semi, 0.0);
    let mut lo = r1;
    if x.osc2_level > 0.0 && !x.sync {
        lo = lo.min(r2);
    }
    if x.sub > 0.0 {
        lo = lo.min(r1 * 0.5);
    }
    let rate = PREVIEW_RATE as f32;
    let period = (rate / (n.freq * lo).max(10.0)).clamp(8.0, 6000.0);
    let span = (2.0 * period).round() as usize;
    // Past the attacks and decays, so both envelopes sit at sustain.
    let settle = f64::from((inst.attack + inst.decay).max(x.f_attack + x.f_decay).clamp(0.0, 20.0)) + 0.05;
    let warm = (0.03 * rate) as usize;
    let len = warm + period.ceil() as usize + span + 4;
    let run = |i: af2_core::midi::Instrument| -> Vec<f32> {
        let mut s = Synth::new(i, vec![n], PREVIEW_RATE);
        let mut l = vec![0.0f32; len];
        let mut r = vec![0.0f32; len];
        s.render(settle, 1.0 / f64::from(PREVIEW_RATE), &mut l, &mut r);
        l.iter().zip(&r).map(|(a, b)| 0.5 * (a + b)).collect()
    };
    let out = run(still);
    let dry = run(open);
    // Start on the steepest rising crossing of the middle within a cycle.
    let p = period.ceil() as usize;
    let mid = out[warm..warm + p].iter().sum::<f32>() / p as f32;
    let mut start = warm;
    let mut best = f32::MIN;
    for i in warm.max(1)..warm + p {
        if out[i - 1] < mid && out[i] >= mid {
            let slope = out[i] - out[i - 1];
            if slope > best {
                best = slope;
                start = i;
            }
        }
    }
    let end = (start + span).min(len);
    (out[start..end].iter().map(|v| v - mid).collect(), dry[start..end].to_vec())
}

#[cfg(test)]
mod tests {
    #[test]
    fn the_synth_preview_holds_two_cycles_and_follows_the_filter() {
        let mut e = crate::new_editor_for_tests();
        e.set_multitrack(true);
        let t = e.mt_add_midi_track();
        let v = e.mt_synth_preview(t);
        assert!(!v.is_empty() && v.len().is_multiple_of(2));
        let peak = v.iter().fold(0.0f32, |m, s| m.max(s.abs()));
        assert!(peak > 1e-3 && peak.is_finite(), "peak {peak}");
        for m in af2_core::synth_model::SynthModel::ALL {
            let t0 = std::time::Instant::now();
            let (out, open) = super::synth_preview(&m.preset());
            assert!(!out.is_empty() && out.len() == open.len(), "{m:?}");
            assert!(t0.elapsed().as_millis() < 500, "{m:?} is quick enough to redo on a change");
        }
        e.mt_begin_live();
        assert!(e.mt_synth_set(t, "cut", "200"));
        e.mt_end_drag("Synth settings");
        assert_ne!(e.mt_synth_preview(t), v, "a lower cutoff changes the sound");
        assert!(e.mt_synth_preview(99_999).is_empty());
    }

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

    #[test]
    fn tempo_changes_glides_and_bars() {
        let mut e = crate::new_editor_for_tests();
        e.set_multitrack(true);
        assert!(e.mt_tempo_changes().is_empty());
        let i = e.mt_tempo_add_change(4);
        assert_eq!(i, 0);
        assert!(e.mt_tempo_set_change(0, 90.0, 3, 4));
        let c = &e.mt_tempo_changes()[0];
        assert_eq!((c.bar, c.bpm, c.beats_per_bar, c.ramp_from), (4, 90.0, 3, -1));
        assert!((e.mt_bar_secs(4) - 8.0).abs() < 1e-9, "4 bars of 4/4 at 120");
        assert!(e.mt_tempo_set_ramp(0, 2));
        assert_eq!(e.mt_tempo_changes()[0].ramp_from, 2);
        assert!(e.mt_tempo_move_change(0, 6));
        assert_eq!(e.mt_tempo_changes()[0].bar, 6);
        assert!(e.mt_tempo_remove_change(0));
        assert!(e.mt_tempo_changes().is_empty());
        assert_eq!(e.mt_undo_label(), "Delete tempo change");
    }

    #[test]
    fn pan_tuning_controllers_and_drums() {
        let mut e = crate::new_editor_for_tests();
        e.set_multitrack(true);
        let t = e.mt_add_midi_track();
        let c = e.mt_add_midi_clip(t, 0.0, 1) as u64;
        e.mt_add_note(c, 36, 0.0, 1.0, 100);
        e.mt_begin_live();
        e.mt_set_note_pan(c, &[0], -0.5);
        e.mt_set_note_cents(c, &[0], 25.0);
        e.mt_end_drag("Note pan");
        let n = &e.mt_midi_notes(c)[0];
        assert_eq!((n.pan, n.cents), (-0.5, 25.0));
        e.mt_begin_live();
        e.mt_paint_control(c, 1, 0.0, 0.0, 0.5);
        e.mt_paint_control(c, 1, 0.0, 1.0, 1.0);
        e.mt_end_drag("Mod Wheel");
        let ctl = e.mt_midi_controls(c, 1);
        assert_eq!(ctl.len(), 4);
        assert!((ctl[1] - 64.0 / 127.0).abs() < 0.01);
        assert!(e.mt_clear_controls(c, 1, 0.0, 4.0));
        assert!(e.mt_midi_controls(c, 1).is_empty());
        assert!(!e.mt_is_drum_track(t));
        e.mt_set_drum_kit(t, 0);
        assert!(e.mt_is_drum_track(t));
        assert!(!super::gm_drum_name(36).is_empty());
        assert!(super::midi_controllers().len() >= 8);
        e.mt_audition_on(t, 60, 100, 0.0); // no device here: nothing, no panic
        assert_eq!(e.mt_audition_held(), vec![60], "held all the same");
        e.mt_audition_off(255);
        assert!(e.mt_audition_held().is_empty());
        assert_eq!(e.mt_drum_pad_key(0), 36);
    }

    #[test]
    fn copy_paste_and_note_tools() {
        let mut e = crate::new_editor_for_tests();
        e.set_multitrack(true);
        let t = e.mt_add_midi_track();
        let c = e.mt_add_midi_clip(t, 0.0, 2) as u64;
        e.mt_add_note(c, 60, 0.0, 1.0, 100);
        e.mt_add_note(c, 64, 1.0, 1.0, 100);
        assert_eq!(e.mt_copy_notes(c, &[]), 2);
        let pasted = e.mt_paste_notes(c, 4.0);
        assert_eq!(pasted.len(), 2);
        assert_eq!(e.mt_midi_notes(c).len(), 4);
        assert!(e.mt_midi_notes(c).iter().any(|n| n.start == 5.0 && n.pitch == 64));
        assert!(e.mt_note_tool(c, &[0], 0, 40.0));
        assert_eq!(e.mt_midi_notes(c)[0].velocity, 40);
        assert!(e.mt_note_tool(c, &[], 1, 50.0));
        assert_eq!(e.mt_midi_notes(c)[1].velocity, 50);
        assert!(e.mt_note_tool(c, &[1], 7, 9.0));
        assert_eq!(e.mt_midi_notes(c)[1].channel, 9);
        assert_eq!(e.mt_undo_label(), "Set channel");
    }
}
