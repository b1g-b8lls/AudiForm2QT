// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.
// Adapted from AudiForm 2's app/src/inspector.rs (a track's routing
// choices, its SoundFont), app/src/pianoroll.rs (the Drums view's rows and
// key map) and app/src/instruments.rs (the Drum Roll switch), ©
// The Audiform2 contributors, GPL-3.0-or-later. The Piano Roll's drum
// rows, snap and tuning lane are upstream's own drum_roll.rs,
// piano_snap.rs and piano_tune.rs, used in place (af2_upstream_app).

//! The Multitrack's side windows through the bridge: what the Inspector
//! needs beyond the mixer's calls (the buses a track may feed, its
//! SoundFont), and the Piano Roll's Drums view, snap and tuning lane over
//! upstream's own code.

use af2_core::midi::SoundFontRef;
use af2_core::{TrackId, TrackKind};
use af2_upstream_app::drum_roll::{self, DrumRows, KeyMap};
use af2_upstream_app::i18n::tr;
use af2_upstream_app::piano_snap::{Snap, SnapCtx};
use af2_upstream_app::piano_tune;

use crate::ffi::{DrumRowInfo, RollInfo, SnapItem, SoundFontInfo, SoundFontPreset};
use crate::Editor;

/// The snap values by code (their order in upstream's enum).
const SNAPS: [Snap; 16] = [
    Snap::Main,
    Snap::Line,
    Snap::Cell,
    Snap::Off,
    Snap::SixthStep,
    Snap::QuarterStep,
    Snap::ThirdStep,
    Snap::HalfStep,
    Snap::Step,
    Snap::SixthBeat,
    Snap::QuarterBeat,
    Snap::ThirdBeat,
    Snap::HalfBeat,
    Snap::Beat,
    Snap::Bar,
    Snap::Events,
];

fn snap_of(code: u8) -> Snap {
    SNAPS.get(code as usize).copied().unwrap_or_default()
}

fn code_of(s: Snap) -> u8 {
    SNAPS.iter().position(|&x| x == s).unwrap_or(8) as u8
}

fn ctx(zoom: f32, beat: f64, bar: f64, main_on: bool) -> SnapCtx {
    SnapCtx { zoom, beat, bar, main_on }
}

/// The Piano Roll's snap list as its menu shows it (code 255: a line).
pub fn piano_snap_items() -> Vec<SnapItem> {
    Snap::MENU
        .iter()
        .map(|s| match s {
            Some(s) => SnapItem { code: code_of(*s), label: tr(s.label()).into(), hint: tr(s.hint()).into() },
            None => SnapItem { code: 255, label: String::new(), hint: String::new() },
        })
        .collect()
}

/// The snap button's short label.
pub fn piano_snap_short(snap: u8, main_on: bool) -> String {
    snap_of(snap).short(&ctx(80.0, 1.0, 4.0, main_on))
}

/// The snap code the default (upstream's Step).
pub fn piano_snap_default() -> u8 {
    code_of(Snap::default())
}

/// Ctrl+G: the next common snap value (`back`: the one before).
pub fn piano_snap_cycled(snap: u8, back: bool) -> u8 {
    code_of(snap_of(snap).cycled(back))
}

/// Where a note put at beat `b` lands (see upstream's `Snap::place`).
#[allow(clippy::too_many_arguments)]
pub fn piano_snap_place(
    snap: u8,
    b: f64,
    zoom: f32,
    beat: f64,
    bar: f64,
    main_on: bool,
    edges: &[f64],
    down: bool,
    free: bool,
) -> f64 {
    snap_of(snap).place(b, &ctx(zoom, beat, bar, main_on), edges, down, free)
}

/// The step the grid is drawn at (and quantize and new notes use).
pub fn piano_snap_drawn_step(snap: u8, zoom: f32, beat: f64, bar: f64, main_on: bool) -> f64 {
    snap_of(snap).drawn_step(&ctx(zoom, beat, bar, main_on))
}

/// Where `cents` sits in the tuning lane, -1..1.
pub fn piano_tune_pos(cents: f32) -> f32 {
    piano_tune::lane_pos(cents)
}

/// The tuning a stem drag sets (see upstream's `dragged_cents`).
pub fn piano_tune_dragged(u: f32, from: f32, dy_up: f32, shift: bool, ctrl: bool, alt: bool) -> f32 {
    piano_tune::dragged_cents(u, from, dy_up, shift, ctrl, alt)
}

/// A tuning as the lane tags it ("+33.5 ct", "−1 st").
pub fn piano_tune_text(cents: f32) -> String {
    piano_tune::cents_text(cents)
}

/// The key maps' titles, by code (0 General MIDI, 1 Addictive Drums 2).
pub fn piano_key_maps() -> Vec<String> {
    KeyMap::ALL.iter().map(|m| m.title().to_string()).collect()
}

fn map_code(m: KeyMap) -> u8 {
    KeyMap::ALL.iter().position(|&x| x == m).unwrap_or(0) as u8
}

impl Editor {
    fn midi_track_of(&self, clip: u64) -> Option<&af2_core::session::Track> {
        let p = self.multi.project.as_ref()?;
        let (ti, _) = p.session.find_midi(clip)?;
        p.session.tracks.get(ti)
    }

    /// How the Piano Roll may show clip `clip`.
    pub(crate) fn mt_roll_info(&self, clip: u64) -> RollInfo {
        let Some(t) = self.midi_track_of(clip) else { return RollInfo::default() };
        RollInfo {
            can_switch: drum_roll::can_switch(t),
            drum_track: t.is_drums(),
            plugin: t.instrument_plugin.is_some(),
            key_map: map_code(KeyMap::for_track(t)),
        }
    }

    /// The Drums view's rows for clip `clip` (bottom first), by its
    /// track's key map; `hide_unused` keeps the drums it uses and the core
    /// kit.
    pub(crate) fn mt_drum_rows(&self, clip: u64, hide_unused: bool) -> Vec<DrumRowInfo> {
        let (Some(t), Some(c)) = (self.midi_track_of(clip), self.multi.project.as_ref().and_then(|p| p.midi_clip(clip)))
        else {
            return Vec::new();
        };
        let rows = DrumRows::with_map(KeyMap::for_track(t), &c.notes, hide_unused);
        rows.keys()
            .iter()
            .map(|&k| DrumRowInfo { key: k, label: rows.label(k), group: rows.group(k) })
            .collect()
    }

    /// A notes drag in the Drums view: the notes `idx` moved by `beats`
    /// and `rows` rows from where they were, each staying on a row
    /// (upstream's `DrumRows::move_rows`). Inside `mt_begin_notes`.
    pub(crate) fn mt_drag_note_rows(&mut self, clip: u64, idx: &[u32], beats: f64, rows: i32, hide_unused: bool) {
        let idx: Vec<usize> = idx.iter().map(|&i| i as usize).collect();
        if let Some(p) = self.multi.project.as_mut() {
            // Back to their own pitches, moved in time.
            p.move_notes(&idx, beats, 0);
            if rows != 0 {
                if let Some((ti, ci)) = p.session.find_midi(clip) {
                    let map = KeyMap::for_track(&p.session.tracks[ti]);
                    let notes = &mut p.session.tracks[ti].midi[ci].notes;
                    let dr = DrumRows::with_map(map, notes, hide_unused);
                    let orig = notes.clone();
                    dr.move_rows(notes, &orig, &idx, rows);
                }
                p.changed_live();
            }
        }
        self.mt_edited(true);
    }

    /// The notes from beat `a` to `b` on the Drums view's rows from row
    /// pitch `p0` to `p1`.
    pub(crate) fn mt_drum_notes_in_box(&self, clip: u64, a: f64, b: f64, p0: i32, p1: i32, hide_unused: bool) -> Vec<u32> {
        let (Some(t), Some(c)) = (self.midi_track_of(clip), self.multi.project.as_ref().and_then(|p| p.midi_clip(clip)))
        else {
            return Vec::new();
        };
        let rows = DrumRows::with_map(KeyMap::for_track(t), &c.notes, hide_unused);
        rows.in_box(&c.notes, a, b, p0, p1).into_iter().map(|i| i as u32).collect()
    }

    /// The 128 keys' names on clip `clip`'s drum track (the Keys view's
    /// labels): its drums by the key map, note names off the map.
    pub(crate) fn mt_drum_labels(&self, clip: u64) -> Vec<String> {
        let map = self.midi_track_of(clip).map_or(KeyMap::Gm, KeyMap::for_track);
        (0..128u8).map(|k| map.label(k)).collect()
    }

    /// Names clip `clip`'s track's plug-in instrument's notes by key map
    /// `map`. One undo step ("Key Map").
    pub(crate) fn mt_set_key_map(&mut self, clip: u64, map: u8) -> bool {
        let Some(m) = KeyMap::ALL.get(map as usize).copied() else { return false };
        let Some(id) = self.midi_track_of(clip).filter(|t| t.instrument_plugin.is_some()).map(|t| t.id) else {
            return false;
        };
        let ok = self.multi.project.as_mut().is_some_and(|p| {
            p.edit_track(id, "Key Map", |t| {
                if let Some(slot) = t.instrument_plugin.as_mut() {
                    let mut d = slot.plugin_data();
                    d.key_map = Some(m.id().to_string());
                    slot.data = Some(d.to_json());
                }
            })
        });
        self.mt_edited(ok)
    }

    /// Whether track `track`'s plug-in instrument's notes show as drum
    /// rows: None (-1) with no plug-in, else as set or by its name.
    pub(crate) fn mt_drum_roll(&self, track: u64) -> i8 {
        self.track_ref(track)
            .and_then(|t| t.instrument_plugin.as_ref())
            .map_or(-1, |s| s.plugin_data().plays_drums() as i8)
    }

    /// The Drum Roll switch flipped (upstream's instruments::flip_drum_roll).
    pub(crate) fn mt_flip_drum_roll(&mut self, track: u64) -> bool {
        let ok = self.multi.project.as_mut().is_some_and(|p| {
            p.edit_track(track, "Drum Roll", |t| {
                if let Some(slot) = t.instrument_plugin.as_mut() {
                    let mut d = slot.plugin_data();
                    d.drum_roll = Some(!d.plays_drums());
                    slot.data = Some(d.to_json());
                }
            })
        });
        self.mt_edited(ok)
    }

    /// Opens track `track`'s plug-in instrument's own window (upstream's
    /// instruments::open_editor for a VST3 or CLAP instrument). False when
    /// it has none here: not a plug-in with a window, not installed, or a
    /// native one (whose controls are AudiForm's own panel).
    pub(crate) fn mt_open_instrument_window(&mut self, track: u64, title: &str) -> bool {
        let Some(slot) = self.track_ref(track).and_then(|t| t.instrument_plugin.clone()) else { return false };
        if af2_core::plugin::is_native(&slot.effect)
            || !af2_appcore::fx::plugin_found(&slot.effect).is_some_and(|f| f.info.has_editor)
        {
            return false;
        }
        let rate = self.engine.as_ref().map_or(48_000, |e| e.rate);
        let Some(inst) = af2_vst3::manager().live(&slot, rate) else { return false };
        inst.open_editor(title, 0, false);
        true
    }

    fn track_ref(&self, track: u64) -> Option<&af2_core::session::Track> {
        self.multi.project.as_ref()?.session.tracks.iter().find(|t| t.id == track)
    }

    /// The buses track `track` can feed: not itself, nor one that would
    /// feed back into it (the Inspector's Output and sends).
    pub(crate) fn mt_route_buses(&self, track: u64) -> Vec<u64> {
        let Some(p) = self.multi.project.as_ref() else { return Vec::new() };
        let s = &p.session;
        s.tracks
            .iter()
            .filter(|t| t.kind == TrackKind::Bus && t.id != track && s.can_route(track as TrackId, t.id))
            .map(|t| t.id)
            .collect()
    }

    /// Track `track`'s SoundFont (`on` false with none).
    pub(crate) fn mt_soundfont(&self, track: u64) -> SoundFontInfo {
        let Some(f) = self.track_ref(track).and_then(|t| t.soundfont.as_ref()) else {
            return SoundFontInfo::default();
        };
        let error = match af2_engine::soundfont::load(&f.path) {
            Ok(_) => String::new(),
            Err(e) => e,
        };
        SoundFontInfo {
            on: true,
            path: f.path.to_string_lossy().into_owned(),
            bank: f.bank,
            program: f.program,
            preset_name: f.preset_name.clone(),
            gain_db: f.gain_db,
            error,
        }
    }

    /// The presets of track `track`'s SoundFont, by bank then program.
    pub(crate) fn mt_soundfont_presets(&self, track: u64) -> Vec<SoundFontPreset> {
        let Some(f) = self.track_ref(track).and_then(|t| t.soundfont.as_ref()) else { return Vec::new() };
        let Ok(font) = af2_engine::soundfont::load(&f.path) else { return Vec::new() };
        af2_engine::soundfont::presets(&font)
            .into_iter()
            .map(|p| SoundFontPreset { bank: p.bank, program: p.program, name: p.name })
            .collect()
    }

    /// Plays track `track`'s notes through the SoundFont at `path`, in
    /// place of a plug-in (keeping the preset when the new file has it,
    /// else its first). One undo step ("Instrument"); the error, or "".
    pub(crate) fn mt_set_soundfont(&mut self, track: u64, path: &str) -> String {
        let path = std::path::PathBuf::from(path);
        let font = match af2_engine::soundfont::load(&path) {
            Ok(f) => f,
            Err(e) => return e,
        };
        let list = af2_engine::soundfont::presets(&font);
        let keep = self.track_ref(track).and_then(|t| t.soundfont.clone());
        let pick = keep
            .as_ref()
            .and_then(|k| list.iter().find(|p| p.bank == k.bank && p.program == k.program))
            .or_else(|| list.first())
            .cloned();
        let ok = self.multi.project.as_mut().is_some_and(|p| {
            p.edit_track(track, "Instrument", |t| {
                t.instrument_plugin = None;
                t.soundfont = Some(SoundFontRef {
                    path,
                    bank: pick.as_ref().map_or(0, |p| p.bank),
                    program: pick.as_ref().map_or(0, |p| p.program),
                    preset_name: pick.map(|p| p.name).unwrap_or_default(),
                    gain_db: keep.map_or(0.0, |k| k.gain_db),
                });
            })
        });
        self.mt_edited(ok);
        String::new()
    }

    /// Preset `bank`:`program` of the track's SoundFont. One undo step
    /// ("Instrument preset").
    pub(crate) fn mt_set_soundfont_preset(&mut self, track: u64, bank: u16, program: u8, name: &str) -> bool {
        let ok = self.multi.project.as_mut().is_some_and(|p| {
            p.edit_track(track, "Instrument preset", |t| {
                if let Some(f) = t.soundfont.as_mut() {
                    f.bank = bank;
                    f.program = program;
                    f.preset_name = name.to_string();
                }
            })
        });
        self.mt_edited(ok)
    }

    /// The SoundFont's level; live, inside `mt_begin_live` .. `mt_end_drag`.
    pub(crate) fn mt_set_soundfont_gain(&mut self, track: u64, db: f32) {
        let mut ok = false;
        if let Some(p) = self.multi.project.as_mut() {
            if let Some(f) = p.session.track_mut(track).and_then(|t| t.soundfont.as_mut()) {
                f.gain_db = db.clamp(-40.0, 12.0);
                ok = true;
            }
            if ok {
                p.changed_live();
            }
        }
        self.mt_edited(ok);
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn snap_codes_round_trip_and_place_notes() {
        for (i, s) in SNAPS.iter().enumerate() {
            assert_eq!(code_of(*s), i as u8);
        }
        assert_eq!(snap_of(piano_snap_default()), Snap::Step);
        let items = piano_snap_items();
        assert_eq!(items.len(), Snap::MENU.len());
        assert_eq!(items.iter().filter(|i| i.code == 255).count(), 2);
        // A 1/16 step: 0.3 beats lands on 0.25, a new note in its step.
        let step = code_of(Snap::Step);
        assert!((piano_snap_place(step, 0.3, 80.0, 1.0, 4.0, true, &[], false, false) - 0.25).abs() < 1e-9);
        assert!((piano_snap_place(step, 0.49, 80.0, 1.0, 4.0, true, &[], true, false) - 0.25).abs() < 1e-9);
        assert_eq!(piano_snap_place(step, 0.3, 80.0, 1.0, 4.0, true, &[], false, true), 0.3);
        assert_eq!(piano_snap_drawn_step(code_of(Snap::Bar), 80.0, 1.0, 4.0, true), 4.0);
        assert_eq!(piano_snap_cycled(code_of(Snap::Off), false), code_of(Snap::Line));
        assert_eq!(piano_snap_short(code_of(Snap::Main), false), "Main: off");
    }

    #[test]
    fn tuning_lane_is_upstreams() {
        assert_eq!(piano_tune_pos(100.0), 0.5);
        assert_eq!(piano_tune_dragged(0.5, 0.0, 0.0, false, false, false), 100.0);
        assert_eq!(piano_tune_text(-100.0), "\u{2212}1 st");
    }

    #[test]
    fn drum_rows_key_maps_and_routing() {
        let mut e = crate::new_editor_for_tests();
        e.set_multitrack(true);
        let t = e.mt_add_midi_track();
        let c = e.mt_add_midi_clip(t, 0.0, 1);
        assert!(c > 0);
        let c = c as u64;
        // The built-in synth: keys only.
        assert!(!e.mt_roll_info(c).can_switch);
        assert!(e.mt_set_drum_kit(t, 0));
        let info = e.mt_roll_info(c);
        assert!(info.can_switch && info.drum_track && !info.plugin);
        let rows = e.mt_drum_rows(c, false);
        assert_eq!(rows.len(), drum_roll::ORDER.len());
        assert_eq!(rows[0].key, drum_roll::ORDER[0]);
        let hidden = e.mt_drum_rows(c, true);
        assert_eq!(hidden.len(), drum_roll::CORE.len());
        assert_eq!(e.mt_drum_labels(c)[38], "Snare");
        // A hit moved a row up in the Drums view lands on the next drum.
        let i = e.mt_add_note(c, 36, 0.0, 0.25, 100);
        assert!(i >= 0);
        let rows = e.mt_drum_rows(c, false);
        let r = rows.iter().position(|r| r.key == 36).unwrap();
        assert!(e.mt_begin_notes(c));
        e.mt_drag_note_rows(c, &[i as u32], 1.0, 1, false);
        assert!(e.mt_end_drag("Move note"));
        let n = &e.mt_midi_notes(c)[i as usize];
        assert_eq!((n.pitch, n.start), (rows[r + 1].key, 1.0));
        let base = 128 - rows.len() as i32;
        assert_eq!(e.mt_drum_notes_in_box(c, 0.5, 2.0, base + r as i32 + 1, base + r as i32 + 1, false), vec![i as u32]);
        // Key maps belong to plug-in instruments.
        assert!(!e.mt_set_key_map(c, 1));
        assert_eq!(e.mt_drum_roll(t), -1);
        assert!(e.mt_set_instrument_plugin(t, "vst3:0123456789ABCDEF0123456789ABCDEF"));
        assert!(e.mt_set_key_map(c, 1));
        assert_eq!(e.mt_roll_info(c).key_map, 1);
        assert_eq!(e.mt_undo_label(), "Key Map");
        assert_eq!(e.mt_drum_roll(t), 0);
        assert!(e.mt_flip_drum_roll(t));
        assert_eq!(e.mt_drum_roll(t), 1);
        assert!(e.mt_roll_info(c).drum_track);
        // Routing: a bus, not itself.
        let bus = e.mt_add_track(true);
        assert_eq!(e.mt_route_buses(t), vec![bus]);
        assert!(e.mt_route_buses(bus).is_empty());
        // No SoundFont; a missing file is refused with why.
        assert!(!e.mt_soundfont(t).on);
        assert!(!e.mt_set_soundfont(t, "/nonexistent/x.sf2").is_empty());
        assert!(!e.mt_soundfont(t).on);
    }
}
