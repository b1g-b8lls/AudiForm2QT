// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.
// Adapted from AudiForm 2's app/src/rack.rs (the racks, live slot
// changes, the file rack), app/src/state.rs (applying an effect, the file
// rack's live program) and app/src/panels.rs (the effect window's Apply
// and Preview), © The Audiform2 contributors, GPL-3.0-or-later.

//! Effects through the bridge: the catalogue, applying an effect to the
//! Waveform editor's selection (and previewing it), the effects racks of
//! tracks, buses, the master and clips (changes to Audiform effects go to
//! the playing mix at once), and the open file's rack, heard live in the
//! Waveform editor until it is applied.

use std::collections::HashMap;
use std::hash::{Hash, Hasher};
use std::sync::Arc;

use af2_appcore::fx;
use af2_appcore::project_ops::{lane_label, lane_range, RackOwner};
use af2_core::automation::Owner;
use af2_core::{AudioBuffer, EffectSlot, Rack, Session};

use crate::ffi::{FxCategory, FxControl, FxEntry, FxPreset, RackInfo, SlotInfo};
use crate::Editor;

/// The racks of open files (by document id), heard live in the Waveform
/// editor until applied.
#[derive(Default)]
pub struct FileRacks {
    pub racks: HashMap<u64, (Vec<EffectSlot>, Rack)>,
}

/// Rack targets as the C++ side names them: 0 a track (id), 1 the master,
/// 2 a clip (id), 3 the open file's.
const FILE: u8 = 3;

fn owner(kind: u8, id: u64) -> Option<RackOwner> {
    Some(match kind {
        0 => RackOwner::Track(id),
        1 => RackOwner::Master,
        2 => RackOwner::Clip(id),
        _ => return None,
    })
}

fn entries(list: Vec<(String, String)>) -> Vec<FxEntry> {
    list.into_iter().map(|(id, name)| FxEntry { id, name }).collect()
}

fn categories(cats: Vec<(String, Vec<(String, String)>)>) -> Vec<FxCategory> {
    cats.into_iter()
        .map(|(name, list)| FxCategory { name, entries: entries(list) })
        .collect()
}

pub fn fx_menu() -> Vec<FxCategory> {
    categories(fx::menu())
}

pub fn fx_catalog() -> Vec<FxCategory> {
    categories(fx::catalog())
}

pub fn fx_top_level() -> Vec<FxEntry> {
    fx::TOP_LEVEL
        .iter()
        .map(|e| FxEntry { id: e.id().to_owned(), name: e.name().to_owned() })
        .collect()
}

pub fn fx_name(id: &str) -> String {
    fx::name(id)
}

pub fn fx_description(id: &str) -> String {
    fx::description(id)
}

pub fn fx_controls(id: &str) -> Vec<FxControl> {
    fx::controls(id)
        .into_iter()
        .map(|c| FxControl {
            name: c.name,
            unit: c.unit,
            min: c.min,
            max: c.max,
            default_value: c.default,
            log: c.log,
            choices: c.choices,
            toggle: c.toggle,
            hidden: c.hidden,
            group: c.group,
        })
        .collect()
}

pub fn fx_presets(id: &str) -> Vec<FxPreset> {
    fx::presets(id).into_iter().map(|(name, values)| FxPreset { name, values }).collect()
}

/// The built-in rack presets: "group/name" each.
pub fn rack_preset_names() -> Vec<String> {
    af2_appcore::rack_presets::all()
        .iter()
        .map(|b| format!("{}/{}", b.group, b.name))
        .collect()
}

fn rack_info(r: Rack) -> RackInfo {
    RackInfo {
        bypass: r.bypass,
        input_db: r.input_db,
        output_db: r.output_db,
        mix: r.mix,
    }
}

fn slot_info(s: &EffectSlot) -> SlotInfo {
    SlotInfo {
        effect: s.effect.clone(),
        name: fx::name(&s.effect),
        bypass: s.bypass,
        values: s.values.clone(),
        live: fx::is_fx(&s.effect),
    }
}

/// A fingerprint of a file rack, for the program key: 0 when not heard.
/// Audiform effects' values are left out (they change live).
pub fn file_rack_key(chain: &[EffectSlot], rack: Rack) -> u64 {
    if rack.bypass || chain.iter().all(|s| s.bypass) {
        return 0;
    }
    let mut h = std::collections::hash_map::DefaultHasher::new();
    for s in chain {
        s.effect.hash(&mut h);
        s.bypass.hash(&mut h);
        if !fx::is_fx(&s.effect) {
            for v in &s.values {
                v.to_bits().hash(&mut h);
            }
        }
    }
    h.finish() | 1
}

/// What the engine plays for a file through its rack: a one-track mix.
pub fn file_mix_program(buf: Arc<AudioBuffer>, chain: &[EffectSlot], rack: Rack, rate: u32) -> af2_engine::Program {
    let mut s = Session::new("file", rate, 0);
    let tid = s.add_track_of(af2_core::TrackKind::Audio);
    let media = s.alloc_id();
    let length = buf.frames() as f64 / f64::from(buf.rate.max(1));
    s.media.push(af2_core::MediaItem {
        id: media,
        name: "file".into(),
        path: None,
        duration: length,
        rate: buf.rate,
        channels: buf.num_channels() as u16,
        ext_id: None,
    });
    if let Some(t) = s.track_mut(tid) {
        t.chain = chain.to_vec();
        t.rack = rack;
    }
    s.add_clip(tid, media, 0.0);
    af2_engine::mix_program(&s, &|m| (m == media).then(|| buf.clone()), rate)
}

/// The session's effects with the values that move live taken out (and
/// the rack controls, which move live too), for the mix fingerprint.
pub fn strip_live(s: &mut Session) {
    let strip = |chain: &mut Vec<EffectSlot>, rack: &mut Rack| {
        for slot in chain.iter_mut().filter(|x| fx::is_fx(&x.effect)) {
            slot.values.clear();
        }
        *rack = Rack { bypass: rack.bypass, ..Rack::default() };
    };
    strip(&mut s.master_chain, &mut s.master_rack);
    for t in &mut s.tracks {
        strip(&mut t.chain, &mut t.rack);
        for c in &mut t.clips {
            strip(&mut c.props.chain, &mut c.props.rack);
        }
    }
}

impl Editor {
    // --- The Waveform editor's Effects menu ---------------------------------------

    /// Applies effect `id` to the selection (the whole file without one),
    /// on the channels switched on, as one undo step.
    pub(crate) fn apply_effect(&mut self, id: &str, values: &[f32]) -> bool {
        let Some(d) = self.doc() else { return false };
        let r = d.target();
        if r.is_empty() {
            return false;
        }
        let seg = d.buf().slice(r);
        let Some(out) = fx::apply(id, values, &seg) else { return false };
        let name = fx::name(id);
        let changed = self.doc_mut().is_some_and(|d| d.replace_target(&name, out));
        self.edited(changed)
    }

    /// Plays the selection (at most its first 30 s) as the effect would
    /// make it; the file is not changed.
    pub(crate) fn preview_effect(&mut self, id: &str, values: &[f32]) -> bool {
        let Some(d) = self.doc() else { return false };
        let mut r = d.target();
        r.end = r.end.min(r.start + 30 * d.rate() as usize);
        if r.is_empty() {
            return false;
        }
        let seg = d.buf().slice(r);
        let Some(out) = fx::apply(id, values, &seg) else { return false };
        self.play_buffer(out);
        true
    }

    // --- Racks -----------------------------------------------------------------------

    fn file_rack(&self) -> Option<&(Vec<EffectSlot>, Rack)> {
        self.doc().and_then(|d| self.file_racks.racks.get(&d.id))
    }

    fn file_rack_mut(&mut self) -> Option<&mut (Vec<EffectSlot>, Rack)> {
        let id = self.doc()?.id;
        Some(self.file_racks.racks.entry(id).or_insert_with(|| (Vec::new(), Rack::default())))
    }

    /// The file rack heard live: it changed the program.
    fn file_rack_changed(&mut self) {
        if !self.multitrack {
            self.refresh_program();
        }
    }

    /// Slot `slot` of rack `kind`/`id`, as it is.
    pub(crate) fn rack_slot(&self, kind: u8, id: u64, slot: u32) -> Option<EffectSlot> {
        if kind == FILE {
            return self.file_rack().and_then(|(c, _)| c.get(slot as usize).cloned());
        }
        let p = self.multi.project.as_ref()?;
        p.chain(owner(kind, id)?).and_then(|(c, _)| c.get(slot as usize).cloned())
    }

    pub(crate) fn rack_slots(&self, kind: u8, id: u64) -> Vec<SlotInfo> {
        if kind == FILE {
            return self.file_rack().map(|(c, _)| c.iter().map(slot_info).collect()).unwrap_or_default();
        }
        let (Some(p), Some(r)) = (self.multi.project.as_ref(), owner(kind, id)) else {
            return Vec::new();
        };
        p.chain(r).map(|(c, _)| c.iter().map(slot_info).collect()).unwrap_or_default()
    }

    pub(crate) fn rack_info(&self, kind: u8, id: u64) -> RackInfo {
        if kind == FILE {
            return rack_info(self.file_rack().map_or(Rack::default(), |r| r.1));
        }
        let r = self
            .multi
            .project
            .as_ref()
            .zip(owner(kind, id))
            .and_then(|(p, o)| p.chain(o).map(|(_, k)| k));
        rack_info(r.unwrap_or_default())
    }

    /// Adds effect `effect` at the end; its index, or -1 (full, unknown).
    pub(crate) fn rack_add(&mut self, kind: u8, id: u64, effect: &str) -> i32 {
        if fx::controls(effect).is_empty() && !fx::is_live(effect) {
            return -1;
        }
        if kind == FILE {
            let Some((c, _)) = self.file_rack_mut() else { return -1 };
            if c.len() >= af2_core::session::CHAIN_SLOTS {
                return -1;
            }
            c.push(fx::new_slot(effect));
            let i = c.len() as i32 - 1;
            self.file_rack_changed();
            return i;
        }
        let i = self
            .multi
            .project
            .as_mut()
            .zip(owner(kind, id))
            .and_then(|(p, o)| p.add_effect(o, effect));
        self.rack_edited(i.is_some());
        i.map_or(-1, |i| i as i32)
    }

    pub(crate) fn rack_remove(&mut self, kind: u8, id: u64, index: u32) -> bool {
        let i = index as usize;
        if kind == FILE {
            let ok = self.file_rack_mut().is_some_and(|(c, _)| i < c.len() && {
                c.remove(i);
                true
            });
            self.file_rack_changed();
            return ok;
        }
        let ok = self
            .multi
            .project
            .as_mut()
            .zip(owner(kind, id))
            .is_some_and(|(p, o)| p.remove_effect(o, i));
        self.rack_edited(ok)
    }

    pub(crate) fn rack_move(&mut self, kind: u8, id: u64, from: u32, to: u32) -> bool {
        let (from, to) = (from as usize, to as usize);
        if kind == FILE {
            let ok = self.file_rack_mut().is_some_and(|(c, _)| {
                if from < c.len() && to < c.len() {
                    let s = c.remove(from);
                    c.insert(to, s);
                    true
                } else {
                    false
                }
            });
            self.file_rack_changed();
            return ok;
        }
        let ok = self
            .multi
            .project
            .as_mut()
            .zip(owner(kind, id))
            .is_some_and(|(p, o)| p.move_effect(o, from, to));
        self.rack_edited(ok)
    }

    pub(crate) fn rack_set_bypass(&mut self, kind: u8, id: u64, index: u32, off: bool) -> bool {
        let i = index as usize;
        if kind == FILE {
            let ok = self.file_rack_mut().and_then(|(c, _)| c.get_mut(i)).is_some_and(|s| {
                s.bypass = off;
                true
            });
            self.file_rack_changed();
            return ok;
        }
        let ok = self
            .multi
            .project
            .as_mut()
            .zip(owner(kind, id))
            .is_some_and(|(p, o)| p.set_effect_bypass(o, i, off));
        self.rack_edited(ok)
    }

    /// Live (for a session rack, between mt_begin_live and mt_end_drag):
    /// an Audiform effect takes the values while playing; a built-in one
    /// is rebuilt when the gesture ends.
    pub(crate) fn rack_set_values(&mut self, kind: u8, id: u64, index: u32, values: &[f32]) {
        let i = index as usize;
        if kind == FILE {
            let live = self.file_rack().and_then(|(c, _)| c.get(i)).is_some_and(|s| fx::is_fx(&s.effect));
            if let Some(s) = self.file_rack_mut().and_then(|(c, _)| c.get_mut(i)) {
                s.values = values.to_vec();
            }
            if live && self.program_is_file_rack() {
                if let Some(e) = &mut self.engine {
                    e.set_param(0, i, values);
                }
            } else {
                self.file_rack_changed();
            }
            return;
        }
        let Some(o) = owner(kind, id) else { return };
        if let Some(p) = self.multi.project.as_mut() {
            p.set_effect_values(o, i, values);
        }
        let live = self.rack_slots(kind, id).get(i).is_some_and(|s| s.live);
        if !live || !self.multitrack {
            return;
        }
        let track = self.multi.project.as_ref().and_then(|p| match o {
            RackOwner::Track(t) => p.session.track_index(t).map(|x| x as u16),
            RackOwner::Master => Some(af2_engine::MASTER),
            RackOwner::Clip(_) => None,
        });
        if let Some(e) = &mut self.engine {
            match (o, track) {
                (RackOwner::Clip(c), _) => e.set_clip_param(c, i, values),
                (_, Some(t)) => e.set_param(t, i, values),
                _ => {}
            }
        }
    }

    /// Live: the rack's power, input and output gain, and mix.
    pub(crate) fn rack_set_rack(&mut self, kind: u8, id: u64, r: RackInfo) {
        let rack = Rack {
            bypass: r.bypass,
            input_db: r.input_db.clamp(-24.0, 24.0),
            output_db: r.output_db.clamp(-24.0, 24.0),
            mix: r.mix.clamp(0.0, 1.0),
        };
        if kind == FILE {
            let was = self.file_rack().map(|(_, k)| k.bypass);
            if let Some((_, k)) = self.file_rack_mut() {
                *k = rack;
            }
            if was == Some(rack.bypass) && self.program_is_file_rack() {
                if let Some(e) = &mut self.engine {
                    e.set_rack(0, rack);
                }
            } else {
                self.file_rack_changed();
            }
            return;
        }
        let Some(o) = owner(kind, id) else { return };
        let was = self.multi.project.as_ref().and_then(|p| p.chain(o).map(|(_, k)| k.bypass));
        if let Some(p) = self.multi.project.as_mut() {
            p.set_rack(o, rack);
        }
        if was != Some(rack.bypass) {
            self.rack_edited(true); // power reshapes the mix
            return;
        }
        if !self.multitrack {
            return;
        }
        let track = self.multi.project.as_ref().and_then(|p| match o {
            RackOwner::Track(t) => p.session.track_index(t).map(|x| x as u16),
            RackOwner::Master => Some(af2_engine::MASTER),
            RackOwner::Clip(_) => None,
        });
        if let Some(e) = &mut self.engine {
            match (o, track) {
                (RackOwner::Clip(c), _) => e.set_clip_rack(c, rack),
                (_, Some(t)) => e.set_rack(t, rack),
                _ => {}
            }
        }
    }

    /// Loads built-in rack preset `index` in place of the rack's chain.
    pub(crate) fn rack_load_preset(&mut self, kind: u8, id: u64, index: u32) -> bool {
        let Some(b) = af2_appcore::rack_presets::all().into_iter().nth(index as usize) else {
            return false;
        };
        self.rack_set_chain(kind, id, b.chain, &format!("Rack preset {}", b.name))
    }

    /// The rack's chain as JSON (a saved rack preset).
    pub(crate) fn rack_chain_json(&self, kind: u8, id: u64) -> String {
        let chain: Vec<EffectSlot> = if kind == FILE {
            self.file_rack().map(|(c, _)| c.clone()).unwrap_or_default()
        } else {
            self.multi
                .project
                .as_ref()
                .zip(owner(kind, id))
                .and_then(|(p, o)| p.chain(o).map(|(c, _)| c.clone()))
                .unwrap_or_default()
        };
        serde_json::to_string_pretty(&chain).unwrap_or_default()
    }

    /// A saved chain in place of the rack's. False for a bad file.
    pub(crate) fn rack_set_chain_json(&mut self, kind: u8, id: u64, json: &str) -> bool {
        let Ok(mut chain) = serde_json::from_str::<Vec<EffectSlot>>(json) else {
            return false;
        };
        chain.truncate(af2_core::session::CHAIN_SLOTS);
        for s in &mut chain {
            s.ext_id = Some(af2_core::session::new_uuid());
        }
        self.rack_set_chain(kind, id, chain, "Rack preset")
    }

    fn rack_set_chain(&mut self, kind: u8, id: u64, chain: Vec<EffectSlot>, label: &str) -> bool {
        if kind == FILE {
            if let Some((c, _)) = self.file_rack_mut() {
                *c = chain;
            }
            self.file_rack_changed();
            return true;
        }
        let ok = self
            .multi
            .project
            .as_mut()
            .zip(owner(kind, id))
            .is_some_and(|(p, o)| p.set_chain(o, chain, label));
        self.rack_edited(ok)
    }

    /// The file rack into the file (the selection, or all of it), as one
    /// undo step; the rack empties (its effects are in the sound now).
    pub(crate) fn rack_apply_file(&mut self) -> bool {
        let Some((chain, rack)) = self.file_rack().cloned() else { return false };
        if chain.is_empty() {
            return false;
        }
        let Some(d) = self.doc() else { return false };
        let r = d.target();
        if r.is_empty() {
            return false;
        }
        let out = fx::apply_chain(&chain, rack, &d.buf().slice(r));
        let changed = self.doc_mut().is_some_and(|d| d.replace_target("Effects Rack", out));
        if changed {
            if let Some((c, k)) = self.file_rack_mut() {
                c.clear();
                *k = Rack::default();
            }
        }
        self.edited(changed)
    }

    fn program_is_file_rack(&self) -> bool {
        matches!(self.program, Some(crate::ProgramKey::File { fx, .. }) if fx != 0)
    }

    /// After a rack edit in the session: the mix follows (rebuilt only when
    /// what it plays changed).
    fn rack_edited(&mut self, changed: bool) -> bool {
        if changed && self.multitrack {
            self.program = None;
            if self.is_playing() {
                self.refresh_program();
            }
        }
        changed
    }

    /// The file rack's fingerprint, for the program key.
    pub(crate) fn file_fx_key(&self) -> u64 {
        if self.doc().is_some_and(|d| d.channels() > 2) {
            return 0; // live racks play mono and stereo files
        }
        self.file_rack().map_or(0, |(c, k)| file_rack_key(c, *k))
    }

    /// The program for the file in front through its rack.
    pub(crate) fn file_rack_program(&self, buf: Arc<AudioBuffer>) -> Option<af2_engine::Program> {
        let (c, k) = self.file_rack()?;
        let rate = self.engine.as_ref().map_or(buf.rate, |e| e.rate);
        Some(file_mix_program(buf, c, *k, rate))
    }

    // --- Effect lanes ------------------------------------------------------------------

    /// A lane for value `param` of the effect in slot `slot` of a track's
    /// (or the master's, owner -1) rack.
    pub(crate) fn mt_add_effect_lane(&mut self, owner_id: i64, slot: u32, param: u32) -> i32 {
        let o = if owner_id < 0 { Owner::Master } else { Owner::Track(owner_id as u64) };
        let i = self
            .multi
            .project
            .as_mut()
            .and_then(|p| p.add_effect_lane(o, slot as usize, param as usize));
        self.rack_edited(i.is_some());
        i.map_or(-1, |i| i as i32)
    }

    /// A lane's range and name as the lanes draw them.
    pub(crate) fn lane_view(&self, o: Owner, target: &af2_core::automation::LaneTarget) -> ((f64, f64), String) {
        match self.multi.project.as_ref() {
            Some(p) => (lane_range(&p.session, o, target), lane_label(&p.session, o, target)),
            None => (target.range(), target.label()),
        }
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    fn tone_doc() -> af2_appcore::Doc {
        let rate = 8000;
        let ch: Vec<f32> = (0..rate)
            .map(|i| (0.5 * (std::f64::consts::TAU * 440.0 * i as f64 / rate as f64).sin()) as f32)
            .collect();
        af2_appcore::Doc::new(None, AudioBuffer { rate: rate as u32, channels: vec![ch.clone(), ch] })
    }

    fn peak(e: &Editor) -> f32 {
        e.samples(0, 2000, 4000).iter().fold(0f32, |m, v| m.max(v.abs()))
    }

    #[test]
    fn effects_apply_to_the_selection_as_one_step() {
        let mut e = crate::new_editor_for_tests();
        e.docs.push(tone_doc());
        e.current = Some(0);
        assert!(!fx_menu().is_empty());
        assert_eq!(fx_top_level().len(), 4);
        let before = peak(&e);
        let id = af2_fx::effects::dynamics::GAIN;
        let mut v: Vec<f32> = fx_controls(id).iter().map(|c| c.default_value).collect();
        v[0] = -6.0;
        assert!(e.apply_effect(id, &v));
        assert!((peak(&e) / before - 0.501).abs() < 0.02);
        assert_eq!(e.undo_label(), fx_name(id));
        assert!(e.apply_effect("invert", &[]));
        assert!(e.apply_effect("normalize", &[-1.0]));
        assert!((peak(&e) - 0.891).abs() < 0.01, "normalized to -1 dBFS: {}", peak(&e));
    }

    #[test]
    fn the_file_rack_plays_live_and_applies() {
        let mut e = crate::new_editor_for_tests();
        e.docs.push(tone_doc());
        e.current = Some(0);
        let gain = af2_fx::effects::dynamics::GAIN;
        assert_eq!(e.file_fx_key(), 0);
        assert_eq!(e.rack_add(FILE, 0, gain), 0);
        assert_ne!(e.file_fx_key(), 0, "heard: the program changes");
        let k = e.file_fx_key();
        let mut v = fx::defaults(gain);
        v[0] = -6.0;
        e.rack_set_values(FILE, 0, 0, &v);
        assert_eq!(e.file_fx_key(), k, "Audiform effects' values move live");
        let before = peak(&e);
        assert!(e.rack_apply_file());
        assert!((peak(&e) / before - 0.501).abs() < 0.02);
        assert!(e.rack_slots(FILE, 0).is_empty(), "applied: the rack empties");
        assert_eq!(e.undo_label(), "Effects Rack");
    }

    #[test]
    fn session_racks_presets_and_the_mix_key() {
        let mut e = crate::new_editor_for_tests();
        e.docs.push(tone_doc());
        e.set_multitrack(true);
        e.mt_add_doc_clip(0, 0, 0.0);
        let t0 = e.mt_tracks()[0].id;
        let gain = af2_fx::effects::dynamics::GAIN;
        assert_eq!(e.rack_add(0, t0, gain), 0);
        let k = e.mix_key();
        e.mt_begin_live();
        e.rack_set_values(0, t0, 0, &[-6.0]);
        e.mt_end_drag("Effect settings");
        assert_eq!(e.mix_key(), k, "values move live");
        assert_eq!(e.mt_undo_label(), "Effect settings");
        assert!(e.rack_set_bypass(0, t0, 0, true));
        assert_ne!(e.mix_key(), k, "power rebuilds");
        // A built-in preset, then save and load it as JSON.
        let names = rack_preset_names();
        assert!(names.iter().any(|n| n.contains("Podcast Vocal")));
        assert!(e.rack_load_preset(1, 0, 0));
        assert!(!e.rack_slots(1, 0).is_empty());
        let json = e.rack_chain_json(1, 0);
        let c = e.mt_clips()[0].id;
        assert!(e.rack_set_chain_json(2, c, &json));
        assert_eq!(e.rack_slots(2, c).len(), e.rack_slots(1, 0).len());
        assert!(!e.rack_set_chain_json(2, c, "not json"));
        // A mixdown through the track's rack: -6 dB.
        let lane = e.mt_add_effect_lane(t0 as i64, 0, 0);
        assert!(lane >= 0);
        let ls = e.mt_lanes(t0 as i64);
        assert!(ls[lane as usize].label.contains(':'));
    }
}
