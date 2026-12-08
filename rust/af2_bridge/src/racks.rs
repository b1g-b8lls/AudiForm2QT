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
use af2_core::{AudioBuffer, EffectSlot, Rack, Session};

use crate::ffi::{AmpSummary, FxCategory, FxControl, FxEntry, FxPreset, IrShape, RackInfo, SlotInfo, TubeMeterInfo};
use crate::Editor;

const CHAIN_SLOTS: usize = af2_core::session::CHAIN_SLOTS;

/// Which slot sits in each of the sixteen rows (slots keep their row, so
/// a rack can have gaps). Slots with no row follow the one before.
pub fn rows(list: &[EffectSlot]) -> [Option<usize>; CHAIN_SLOTS] {
    let mut out = [None; CHAIN_SLOTS];
    let mut next = 0usize;
    for (i, s) in list.iter().enumerate() {
        let want = s.position.map_or(next, |p| (p as usize).max(next));
        let mut r = want.min(CHAIN_SLOTS - 1);
        while r < CHAIN_SLOTS && out[r].is_some() {
            r += 1;
        }
        if r >= CHAIN_SLOTS {
            // No room below: the first free row.
            r = out.iter().position(Option::is_none).unwrap_or(CHAIN_SLOTS - 1);
        }
        out[r] = Some(i);
        next = r + 1;
    }
    out
}

/// Puts slots in row order with their rows written down, after a move:
/// `placed` is (slot index, wanted row) for the slot that moved, which
/// pushes whatever sits there (and after it) down a row. Returns the old
/// index of each slot in the new order.
fn place(list: &mut Vec<EffectSlot>, placed: Option<(usize, usize)>) -> Vec<usize> {
    let mut cur: Vec<(usize, usize)> = rows(list)
        .iter()
        .enumerate()
        .filter_map(|(r, i)| i.map(|i| (i, r)))
        .collect();
    if let Some((mi, mr)) = placed {
        cur.retain(|(i, _)| *i != mi);
        let row_for = |r: usize, taken: &Vec<(usize, usize)>| {
            let mut r = r;
            while taken.iter().any(|(_, x)| *x == r) && r < CHAIN_SLOTS - 1 {
                r += 1;
            }
            r
        };
        let mut taken: Vec<(usize, usize)> = vec![(mi, mr.min(CHAIN_SLOTS - 1))];
        cur.sort_by_key(|(_, r)| *r);
        for (i, r) in cur {
            let nr = if r >= mr { row_for(r, &taken) } else { r };
            let nr = if taken.iter().any(|(_, x)| *x == nr) { row_for(nr, &taken) } else { nr };
            taken.push((i, nr));
        }
        cur = taken;
    }
    cur.sort_by_key(|(_, r)| *r);
    let order: Vec<usize> = cur.iter().map(|(i, _)| *i).collect();
    let mut slots: Vec<Option<EffectSlot>> = std::mem::take(list).into_iter().map(Some).collect();
    for (i, r) in &cur {
        if let Some(mut sl) = slots[*i].take() {
            sl.position = Some(*r as u8);
            list.push(sl);
        }
    }
    order
}

/// The racks of open files (by document id), heard live in the Waveform
/// editor until applied.
#[derive(Default)]
pub struct FileRacks {
    pub racks: HashMap<u64, (Vec<EffectSlot>, Rack)>,
}

/// Rack targets as the C++ side names them: 0 a track (id), 1 the master,
/// 2 a clip (id), 3 the open file's.
const FILE: u8 = 3;
// --- p2-plug: 4 a MIDI track's (id) instrument plug-in, as a rack of one
// slot (its window: upstream native_plugins::windows, To::Instrument)
pub(crate) const INSTRUMENT: u8 = 4;
// --- end p2-plug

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

/// Whether an effect can sit in a rack (run live); the rest work on the
/// selection only (upstream's `fx_menu::runs_live`).
pub fn fx_is_live(id: &str) -> bool {
    fx::is_live(id)
}

/// What the effects lists' search finds for `query` (upstream's
/// `fx_menu::search`): every effect and plug-in whose name, maker or
/// category has all its words, as (id, label, whether it can be picked
/// here). `live` is for a rack: what can't run live is offered greyed.
pub fn fx_search(query: &str, live: bool) -> Vec<crate::ffi::FxSearchHit> {
    use af2_upstream_app::i18n::tr;
    let words: Vec<String> = query.split_whitespace().map(str::to_lowercase).collect();
    if words.is_empty() {
        return Vec::new();
    }
    let has = |hay: &str| {
        let hay = hay.to_lowercase();
        words.iter().all(|w| hay.contains(w.as_str()))
    };
    let mut out = Vec::new();
    let mut builtins: Vec<(String, String, String)> = fx::menu()
        .into_iter()
        .flat_map(|(cat, list)| list.into_iter().map(move |(id, name)| (cat.clone(), id, name)))
        .collect();
    builtins.extend(fx::TOP_LEVEL.iter().map(|e| ("Special".to_string(), e.id().to_string(), e.name().to_string())));
    for (cat, id, name) in builtins {
        let shown = tr(&name).to_string();
        if has(&format!("{shown} {name} {} {cat}", tr(&cat))) {
            let ok = !live || fx::is_live(&id);
            out.push(crate::ffi::FxSearchHit { id, label: shown, ok });
        }
    }
    for p in crate::plugins::plugin_list() {
        if p.instrument || !p.enabled || p.hidden {
            continue;
        }
        if p.format == crate::native::FORMAT {
            if has(&format!("{} {} {} native", p.name, p.group, tr(&p.group))) {
                out.push(crate::ffi::FxSearchHit { id: p.id, label: p.name, ok: true });
            }
        } else if has(&format!("{} {} {} {}", p.name, p.maker, p.group, tr(&p.group))) {
            out.push(crate::ffi::FxSearchHit { label: format!("{} ({})", p.name, p.maker), id: p.id, ok: true });
        }
    }
    out
}

pub fn fx_name(id: &str) -> String {
    fx::name(id)
}

pub fn fx_description(id: &str) -> String {
    fx::description(id)
}

pub fn fx_controls(id: &str) -> Vec<FxControl> {
    let keys: Vec<String> =
        af2_appcore::fx::fx_info(id).map_or_else(Vec::new, |i| i.params.iter().map(|p| p.key.to_string()).collect());
    fx::controls(id)
        .into_iter()
        .enumerate()
        .map(|(k, c)| FxControl {
            key: keys.get(k).cloned().unwrap_or_else(|| c.name.clone()),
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

/// What the last effect could not do, said once (upstream's toast).
static FX_TOAST: std::sync::Mutex<String> = std::sync::Mutex::new(String::new());

/// The last effect's toast ("" for none), forgotten once read.
pub fn fx_take_toast() -> String {
    std::mem::take(&mut *FX_TOAST.lock().unwrap_or_else(|e| e.into_inner()))
}

impl Editor {
    /// Lands an effect's result; one that changes the length can't keep to
    /// a spectral selection, and says so.
    pub(crate) fn land_spectral(&mut self, label: &str, r: af2_core::Range, out: AudioBuffer) -> bool {
        let Some(d) = self.doc_mut() else { return false };
        let spectral = d.spectral_area().is_some();
        let landed = d.land_fx(label, r, out);
        if !landed && spectral {
            *FX_TOAST.lock().unwrap_or_else(|e| e.into_inner()) =
                af2_upstream_app::i18n::fill(af2_upstream_app::i18n::tr("{0} changes the length, so it can't keep to a spectral selection."), &[&af2_upstream_app::i18n::tr(label)]);
        }
        landed
    }

    // --- The Waveform editor's Effects menu ---------------------------------------

    /// Applies effect `id` to the selection (the whole file without one),
    /// on the channels switched on, as one undo step.
    pub(crate) fn apply_effect(&mut self, id: &str, values: &[f32], data: &str) -> bool {
        let Some(d) = self.doc() else { return false };
        // While the spectrum shows a spectral selection, only it changes
        // (upstream's fx_target / land_fx).
        let r = d.fx_target();
        if r.is_empty() {
            return false;
        }
        // (The input goes before the result lands: on a long file it is
        // the size of the file.)
        let Some(out) = fx::apply_with_data(id, values, (!data.is_empty()).then_some(data), &d.segment(r)) else { return false };
        let name = fx::name(id);
        let changed = self.land_spectral(&name, r, out);
        self.edited(changed)
    }

    /// Plays the selection (at most its first 30 s) as the effect would
    /// make it; the file is not changed.
    pub(crate) fn preview_effect(&mut self, id: &str, values: &[f32], data: &str) -> bool {
        let Some(d) = self.doc() else { return false };
        let mut r = d.target();
        r.end = r.end.min(r.start + 30 * d.rate() as usize);
        if r.is_empty() {
            return false;
        }
        let seg = d.buf().slice(r);
        let Some(out) = fx::apply_with_data(id, values, (!data.is_empty()).then_some(data), &seg) else { return false };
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

    /// A slot's data ("" for none): the capture or impulse response loaded.
    pub(crate) fn rack_slot_data(&self, kind: u8, id: u64, slot: u32) -> String {
        self.rack_slot(kind, id, slot).and_then(|s| s.data).unwrap_or_default()
    }

    /// Sets a slot's data as one undo step (the chain is rebuilt).
    pub(crate) fn rack_set_slot_data(&mut self, kind: u8, id: u64, slot: u32, data: &str) -> bool {
        let value = (!data.is_empty()).then(|| data.to_string());
        if kind == FILE {
            let Some((c, _)) = self.file_rack_mut() else { return false };
            let Some(s) = c.get_mut(slot as usize) else { return false };
            s.data = value;
            self.file_rack_changed();
            return true;
        }
        // --- p2-plug: the instrument's settings (one undo step, named
        // after the plug-in as upstream's commit_live)
        if kind == INSTRUMENT {
            if slot != 0 {
                return false;
            }
            let Some(s) = self.rack_slot(kind, id, 0) else { return false };
            let label = fx::name(&s.effect);
            let ok = self.multi.project.as_mut().is_some_and(|p| {
                p.edit_track(id, &label, |t| {
                    if let Some(s) = t.instrument_plugin.as_mut() {
                        s.data = value;
                    }
                })
            });
            return self.mt_edited(ok);
        }
        // --- end p2-plug
        let Some(o) = owner(kind, id) else { return false };
        // Named after the effect, as upstream's fx window commits.
        let label = self.rack_slot(kind, id, slot).map_or_else(String::new, |s| fx::name(&s.effect));
        let ok = self.multi.project.as_mut().is_some_and(|p| {
            p.edit_chain(o, &label, |c, _| {
                if let Some(s) = c.get_mut(slot as usize) {
                    s.data = value;
                }
            })
        });
        self.mt_edited(ok)
    }

    /// Slot `slot` of rack `kind`/`id`, as it is.
    pub(crate) fn rack_slot(&self, kind: u8, id: u64, slot: u32) -> Option<EffectSlot> {
        if kind == FILE {
            return self.file_rack().and_then(|(c, _)| c.get(slot as usize).cloned());
        }
        // --- p2-plug
        if kind == INSTRUMENT {
            let p = self.multi.project.as_ref()?;
            return (slot == 0)
                .then(|| p.session.tracks.iter().find(|t| t.id == id)?.instrument_plugin.clone())
                .flatten();
        }
        // --- end p2-plug
        let p = self.multi.project.as_ref()?;
        p.chain(owner(kind, id)?).and_then(|(c, _)| c.get(slot as usize).cloned())
    }

    pub(crate) fn rack_slots(&self, kind: u8, id: u64) -> Vec<SlotInfo> {
        if kind == FILE {
            return self.file_rack().map(|(c, _)| c.iter().map(slot_info).collect()).unwrap_or_default();
        }
        // --- p2-plug
        if kind == INSTRUMENT {
            return self.rack_slot(kind, id, 0).iter().map(slot_info).collect();
        }
        // --- end p2-plug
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
        self.rack_set_chain(kind, id, b.chain, "Rack preset")
    }

    /// The rack's chain as it is (None: no such rack).
    fn chain_vec(&self, kind: u8, id: u64) -> Option<Vec<EffectSlot>> {
        if kind == FILE {
            // An open file without a rack yet has an empty one.
            self.doc()?;
            return Some(self.file_rack().map(|(c, _)| c.clone()).unwrap_or_default());
        }
        self.multi
            .project
            .as_ref()
            .zip(owner(kind, id))
            .and_then(|(p, o)| p.chain(o).map(|(c, _)| c.clone()))
    }

    pub(crate) fn rack_rows(&self, kind: u8, id: u64) -> Vec<i32> {
        let chain = self.chain_vec(kind, id).unwrap_or_default();
        rows(&chain).iter().map(|r| r.map_or(-1, |i| i as i32)).collect()
    }

    pub(crate) fn rack_place(&mut self, kind: u8, id: u64, slot: u32, row: u32) -> bool {
        let Some(mut chain) = self.chain_vec(kind, id) else { return false };
        let slot = slot as usize;
        if slot >= chain.len() || rows(&chain).get(row as usize).copied().flatten() == Some(slot) {
            return false;
        }
        place(&mut chain, Some((slot, row as usize)));
        self.rack_set_chain(kind, id, chain, "Effects rack")
    }

    pub(crate) fn rack_add_at(&mut self, kind: u8, id: u64, effect: &str, row: u32, replace: bool) -> i32 {
        if fx::controls(effect).is_empty() && !fx::is_live(effect) {
            return -1;
        }
        let Some(mut chain) = self.chain_vec(kind, id) else { return -1 };
        let row = (row as usize).min(CHAIN_SLOTS - 1);
        let replaced = replace.then(|| rows(&chain)[row]).flatten();
        if let Some(i) = replaced {
            chain.remove(i);
        }
        if chain.len() >= CHAIN_SLOTS {
            return -1;
        }
        let mut slot = fx::new_slot(effect);
        slot.position = Some(row as u8);
        chain.push(slot);
        let new_i = chain.len() - 1;
        let order = place(&mut chain, Some((new_i, row)));
        let at = order.iter().position(|&o| o == new_i).map_or(-1, |i| i as i32);
        let label = if replaced.is_some() { "Effects rack" } else { "Add effect" };
        if self.rack_set_chain(kind, id, chain, label) {
            at
        } else {
            -1
        }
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

    pub(crate) fn rack_set_effect(&mut self, kind: u8, id: u64, index: u32, effect: &str, values: &[f32]) -> bool {
        let i = index as usize;
        let Some(mut chain) = self.chain_vec(kind, id) else { return false };
        let Some(slot) = chain.get_mut(i) else { return false };
        let label = format!("{} to {}", fx::name(&slot.effect), fx::name(effect));
        effect.clone_into(&mut slot.effect);
        slot.values = values.to_vec();
        self.rack_set_chain(kind, id, chain, &label)
    }

    pub(crate) fn rack_claim_tube_meter(&mut self, kind: u8, id: u64, index: u32) -> u32 {
        use af2_fx::effects::tube_master as tm;
        let Some(mi) = af2_fx::info(tm::ID).and_then(|i| i.params.iter().position(|p| p.key == "meter")) else {
            return 0;
        };
        let Some(chain) = self.chain_vec(kind, id) else { return 0 };
        let Some(slot) = chain.get(index as usize).filter(|s| s.effect == tm::ID) else { return 0 };
        let meter_of = |s: &EffectSlot| s.values.get(mi).copied().unwrap_or(0.0).round().max(0.0) as usize;
        let mine = meter_of(slot);
        // Every Tube Master in the session and the open files.
        let mut used = vec![0u32; tm::METERS];
        let mut count = |c: &[EffectSlot]| {
            for s in c.iter().filter(|s| s.effect == tm::ID) {
                used[meter_of(s).min(tm::METERS - 1)] += 1;
            }
        };
        if let Some(p) = self.multi.project.as_ref() {
            count(&p.session.master_chain);
            for t in &p.session.tracks {
                count(&t.chain);
            }
        }
        for (c, _) in self.file_racks.racks.values() {
            count(c);
        }
        if mine > 0 && mine < tm::METERS && used[mine] <= 1 {
            return mine as u32;
        }
        let Some(free) = (1..tm::METERS).find(|k| used[*k] == 0) else { return 0 };
        let mut vals = slot.values.clone();
        if vals.len() <= mi {
            let defaults: Vec<f32> = fx::controls(tm::ID).iter().map(|c| c.default).collect();
            let n = vals.len();
            vals.extend_from_slice(&defaults[n.min(defaults.len())..]);
        }
        if let Some(v) = vals.get_mut(mi) {
            *v = free as f32;
        }
        self.rack_set_values(kind, id, index, &vals);
        free as u32
    }

    /// The file rack into the file (the selection, or all of it), as one
    /// undo step; the rack empties (its effects are in the sound now).
    pub(crate) fn rack_apply_file(&mut self) -> bool {
        let Some((chain, rack)) = self.file_rack().cloned() else { return false };
        if chain.is_empty() {
            return false;
        }
        let Some(d) = self.doc() else { return false };
        let r = d.fx_target();
        if r.is_empty() {
            return false;
        }
        let out = fx::apply_chain(&chain, rack, &d.segment(r));
        let changed = self.land_spectral("Effects Rack", r, out);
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
        use af2_appcore::project_ops::LaneOwner;
        let o = if owner_id <= -2 {
            LaneOwner::Clip((-owner_id - 2) as u64)
        } else if owner_id < 0 {
            LaneOwner::Master
        } else {
            LaneOwner::Track(owner_id as u64)
        };
        let i = self
            .multi
            .project
            .as_mut()
            .and_then(|p| p.add_effect_lane(o, slot as usize, param as usize));
        self.rack_edited(i.is_some());
        i.map_or(-1, |i| i as i32)
    }

    /// A lane's range and name as the lanes draw them.
    pub(crate) fn lane_view(&self, o: af2_appcore::project_ops::LaneOwner, target: &af2_core::automation::LaneTarget) -> ((f64, f64), String) {
        match self.multi.project.as_ref() {
            Some(p) => (lane_range(&p.session, o, target), lane_label(&p.session, o, target)),
            None => (target.range(), target.label()),
        }
    }
}

pub fn fx_data_kind(id: &str) -> u8 {
    fx::data_kind(id)
}

pub fn fx_data_summary(id: &str, data: &str) -> String {
    fx::data_summary(id, (!data.is_empty()).then_some(data))
}

/// The data with a file loaded (`which`: 0 capture, 1 cabinet, 2 impulse response).
pub fn fx_data_load(prev: &str, which: u8, path: &str) -> Result<String, String> {
    fx::data_load((!prev.is_empty()).then_some(prev), which, std::path::Path::new(path)).map(Option::unwrap_or_default)
}

pub fn fx_data_clear(prev: &str, which: u8) -> String {
    fx::data_clear((!prev.is_empty()).then_some(prev), which).unwrap_or_default()
}

pub fn fx_ir_shape(data: &str, rate: u32) -> IrShape {
    use af2_fx::effects::reverb;
    let mut out = IrShape {
        ok: false,
        error: String::new(),
        name: String::new(),
        secs: 0.0,
        channels: 0,
        file_rate: 0,
        shape: Vec::new(),
    };
    let Ok(d) = serde_json::from_str::<reverb::ReverbData>(data) else { return out };
    out.name.clone_from(&d.name);
    match reverb::read(&d.path, rate) {
        Err(e) => out.error = e,
        Ok(r) => {
            // Each of 240 stretches' loudest sample against the peak.
            let frames = r.channels.first().map_or(0, Vec::len);
            let n = 240;
            let per = (frames / n).max(1);
            let peak = r.channels.iter().flatten().fold(1e-9f32, |m, v| m.max(v.abs()));
            out.shape = (0..n)
                .map(|k| {
                    let (a, b) = (k * per, ((k + 1) * per).min(frames));
                    let m = r.channels.iter().flat_map(|ch| ch.get(a..b).unwrap_or(&[])).fold(0.0f32, |m, v| m.max(v.abs()));
                    let db = 20.0 * (m / peak).max(1e-6).log10();
                    ((db + 60.0) / 60.0).clamp(0.0, 1.0)
                })
                .collect();
            out.ok = true;
            out.secs = frames as f64 / f64::from(rate.max(1));
            out.channels = r.file_channels as u32;
            out.file_rate = r.file_rate;
        }
    }
    out
}

pub fn fx_amp_summary(data: &str) -> AmpSummary {
    let s = af2_fx::effects::amp::summary((!data.is_empty()).then_some(data));
    let m = s.model.unwrap_or_default();
    let has_model = !m.name.is_empty() || !m.kind.is_empty();
    let (ir_name, ir_ms, ir_rate) = s.ir.clone().unwrap_or_default();
    AmpSummary {
        has_model,
        model_name: m.name,
        model_kind: m.kind,
        model_rate: m.rate.unwrap_or(0.0),
        model_gear: m.gear,
        model_detail: m.detail,
        model_has_cab: m.has_cab,
        has_ir: s.ir.is_some(),
        ir_name,
        ir_ms,
        ir_rate,
        problem: s.problem.unwrap_or_default(),
    }
}

pub fn tube_meter(index: u32) -> TubeMeterInfo {
    use af2_fx::effects::tube_master as tm;
    let r = tm::meter(index as usize).read();
    TubeMeterInfo {
        channels: r.channels as u32,
        passed: r.passed,
        ms: r.ms,
        input_db: r.input_db.to_vec(),
        gr_db: r.gr_db.to_vec(),
        lufs: r.lufs,
        peak_db: r.peak_db,
    }
}

pub fn fx_response(id: &str, values: &[f32], rate: u32, freqs: &[f64]) -> Vec<f64> {
    fx::response(id, values, rate, freqs).unwrap_or_default()
}

pub fn eq_bands() -> Vec<crate::ffi::EqBandInfo> {
    fx::eq_bands()
        .0
        .into_iter()
        .map(|b| crate::ffi::EqBandInfo { label: b.label, name: b.name, kind: b.kind, on: b.on, freq: b.freq, gain: b.gain, q: b.q, slope: b.slope })
        .collect()
}

pub fn eq_gain_index() -> i32 {
    fx::eq_bands().1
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

    /// How long, and how much memory at most, edits of a one-hour stereo
    /// 48 kHz file take (run alone, in release: `cargo test --release
    /// -p af2_bridge long_file_edits -- --ignored --nocapture`).
    #[test]
    #[ignore]
    fn long_file_edits() {
        fn hwm_mb() -> u64 {
            std::fs::read_to_string("/proc/self/status")
                .ok()
                .and_then(|s| s.lines().find(|l| l.starts_with("VmHWM")).and_then(|l| l.split_whitespace().nth(1)?.parse::<u64>().ok()))
                .unwrap_or(0)
                / 1024
        }
        let rate = 48_000usize;
        let n = rate * 3600;
        let ch: Vec<f32> = (0..n).map(|i| ((i % 977) as f32 / 977.0 - 0.5) * 0.5).collect();
        let t = std::time::Instant::now();
        let mut e = crate::new_editor_for_tests();
        e.docs.push(af2_appcore::Doc::new(None, AudioBuffer { rate: rate as u32, channels: vec![ch.clone(), ch] }));
        e.current = Some(0);
        eprintln!("open: {:?}, peak {} MB", t.elapsed(), hwm_mb());
        let t = std::time::Instant::now();
        assert!(e.apply_effect("invert", &[], ""));
        eprintln!("invert whole: {:?}, peak {} MB", t.elapsed(), hwm_mb());
        e.set_selection(1800.0, 1805.0);
        let t = std::time::Instant::now();
        assert!(e.apply_effect("invert", &[], ""));
        eprintln!("invert 5 s: {:?}, peak {} MB", t.elapsed(), hwm_mb());
        // Silence over a minute (an edit through the Doc's general path).
        e.set_selection(600.0, 660.0);
        let t = std::time::Instant::now();
        assert!(e.apply_effect("silence", &[], ""));
        eprintln!("silence 60 s: {:?}, peak {} MB", t.elapsed(), hwm_mb());
        assert!(e.undo());
        let t = std::time::Instant::now();
        assert!(e.undo());
        eprintln!("undo: {:?}", t.elapsed());
        let t = std::time::Instant::now();
        assert!(e.redo());
        eprintln!("redo: {:?}, peak {} MB", t.elapsed(), hwm_mb());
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
        assert!(e.apply_effect(id, &v, ""));
        assert!((peak(&e) / before - 0.501).abs() < 0.02);
        assert_eq!(e.undo_label(), fx_name(id));
        assert!(e.apply_effect("invert", &[], ""));
        assert!(e.apply_effect("normalize", &[-1.0], ""));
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

    #[test]
    fn effect_files_load_into_apply_and_slots() {
        assert_eq!(fx_data_kind("af.amp_model"), 1);
        assert_eq!(fx_data_kind("af.convolution_reverb"), 2);
        assert_eq!(fx_data_kind("invert"), 0);
        // An impulse response from a WAV file.
        let dir = std::env::temp_dir().join(format!("af2qt-ir-{}", std::process::id()));
        std::fs::create_dir_all(&dir).unwrap();
        let wav = dir.join("hall.wav");
        let mut ir = AudioBuffer::new(48_000, 1, 4800);
        ir.channels[0][0] = 1.0;
        ir.channels[0][100] = 0.5;
        af2_io::export::export_buffer(&wav, &ir, &af2_io::export::Options::default(), &af2_io::export::Meta::default()).unwrap();
        let data = fx_data_load("", 2, wav.to_str().unwrap()).unwrap();
        assert!(fx_data_summary("af.convolution_reverb", &data).contains("hall.wav"));
        let cab = fx_data_load("", 1, wav.to_str().unwrap()).unwrap();
        assert!(fx_data_summary("af.amp_model", &cab).contains("Cabinet"));
        assert!(fx_data_clear(&cab, 1).is_empty() || !fx_data_summary("af.amp_model", &fx_data_clear(&cab, 1)).contains("Cabinet"));
        assert!(fx_data_load("", 0, wav.to_str().unwrap()).is_err(), "not a capture");
        // Applied with its impulse response, and kept in a rack slot.
        let mut e = crate::new_editor_for_tests();
        let mut b = AudioBuffer::new(48_000, 2, 48_000);
        b.channels[0][10] = 0.8;
        e.docs.push(af2_appcore::Doc::new(None, b));
        e.current = Some(e.docs.len() - 1);
        let ctl = fx_controls("af.convolution_reverb");
        let v: Vec<f32> = ctl.iter().map(|c| c.default_value).collect();
        assert!(e.apply_effect("af.convolution_reverb", &v, &data));
        e.set_multitrack(true);
        let t = e.mt_tracks()[0].id;
        let i = e.rack_add(0, t, "af.convolution_reverb");
        assert!(i >= 0);
        assert!(e.rack_set_slot_data(0, t, i as u32, &data));
        assert_eq!(e.rack_slot_data(0, t, i as u32), data);
        let _ = std::fs::remove_dir_all(&dir);
    }
}

#[cfg(test)]
mod row_tests {
    use super::*;

    fn slot(pos: Option<u8>, id: &str) -> EffectSlot {
        let mut s = fx::new_slot("af.gain");
        s.position = pos;
        s.effect = id.to_string();
        s
    }

    #[test]
    fn slots_keep_their_rows_with_gaps() {
        let list = vec![slot(Some(2), "a"), slot(None, "b"), slot(Some(9), "c")];
        let r = rows(&list);
        assert_eq!((r[2], r[3], r[9]), (Some(0), Some(1), Some(2)));
        assert_eq!(r.iter().flatten().count(), 3);
    }

    #[test]
    fn a_drop_on_a_taken_row_pushes_down() {
        let mut list = vec![slot(Some(0), "a"), slot(Some(1), "b"), slot(Some(2), "c")];
        // "c" onto row 0: "a" and "b" go down a row each.
        let order = place(&mut list, Some((2, 0)));
        assert_eq!(order, vec![2, 0, 1]);
        let ids: Vec<_> = list.iter().map(|s| (s.effect.as_str(), s.position)).collect();
        assert_eq!(ids, vec![("c", Some(0)), ("a", Some(1)), ("b", Some(2))]);
        // "c" down to row 7 leaves a gap at the top.
        place(&mut list, Some((0, 7)));
        let r = rows(&list);
        assert_eq!((r[0], r[1], r[2], r[7]), (None, Some(0), Some(1), Some(2)));
    }
}
