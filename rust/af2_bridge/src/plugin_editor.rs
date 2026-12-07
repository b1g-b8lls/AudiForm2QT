// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.
// Adapted from AudiForm 2's app/src/plugin_editor.rs and
// app/src/native_plugins.rs (apply_edits), © The Audiform2 contributors,
// GPL-3.0-or-later.

//! A native plug-in's own panel in its window (the SDK side is
//! `af2_plugin::editor`; see upstream's docs/native-plugins.md).
//!
//! Each frame the window paints, the plug-in's editor gets the pointer
//! and modifiers (in its design space, mapped by src/fx/PluginEditorView)
//! and every parameter's value, and hands back a display list and its
//! parameter gestures. The list is decoded here into plain drawing
//! operations for Qt's painter; the gestures move the slot as the device
//! panel does: the running copy follows every move, and a gesture (Begin
//! to End, or a lone Set) is kept in the slot as one undo step.
//!
//! A panel that panics stops for good (until the plug-in reloads): the
//! window says so and shows the device panel instead. The sound carries
//! on: the editor is an object apart from the playing instance.

use std::cell::RefCell;
use std::collections::{HashMap, HashSet};
use std::ffi::c_void;
use std::sync::Arc;

use af2_core::plugin::is_native;
use af2_native::{manager, Instance};
use af2_plugin::abi;
use af2_plugin::editor::{self as pe, Command};
use af2_plugin::host;

use crate::ffi::{PeFrame, PeInput, PeOp};
use crate::Editor;

/// One running copy's panel.
struct Ed {
    /// The copy and the library it was made from: a reloaded plug-in or
    /// a fresh copy gets a fresh editor.
    who: (usize, u64),
    handle: Option<host::Editor>,
    size: abi::EditorSize,
    failed: Option<String>,
    /// Gestures begun and not yet ended, with the last value set (0..1).
    open: Vec<(u32, Option<f64>)>,
    values: Vec<f32>,
}

thread_local! {
    static EDS: RefCell<HashMap<String, Ed>> = RefCell::new(HashMap::new());
    /// Copies whose window shows the device panel by choice.
    static GENERIC: RefCell<HashSet<String>> = RefCell::new(HashSet::new());
}

fn who(inst: &Arc<Instance>) -> (usize, u64) {
    (Arc::as_ptr(inst) as usize, inst.lib.generation)
}

/// Makes (or keeps) the editor of copy `key`.
fn ensure(eds: &mut HashMap<String, Ed>, key: &str, inst: &Arc<Instance>) {
    let w = who(inst);
    if eds.get(key).is_some_and(|e| e.who == w) {
        return;
    }
    let mut handle = inst.create_editor();
    let mut failed = None;
    let size = match handle.as_mut().map(|h| h.size()) {
        Some(Ok(s)) => s,
        Some(Err(why)) => {
            failed = Some(why);
            abi::EditorSize::default()
        }
        None => abi::EditorSize::default(),
    };
    eds.insert(
        key.to_string(),
        Ed {
            who: w,
            handle,
            size,
            failed,
            open: Vec::new(),
            values: Vec::with_capacity(inst.params().len()),
        },
    );
}

fn available(key: &str, inst: &Arc<Instance>) -> bool {
    if !inst.lib.info().has_editor || inst.is_failed() {
        return false;
    }
    EDS.with(|e| {
        let mut eds = e.borrow_mut();
        ensure(&mut eds, key, inst);
        eds.get(key).is_some_and(|e| e.handle.is_some() && e.failed.is_none())
    })
}

/// The host side of `measure_text`: the widths Qt's fonts give the
/// printable ASCII characters (at 100 px), from the window.
struct Measure<'a> {
    widths: &'a [f32],
}

unsafe extern "C" fn measure(host: *mut c_void, font: u32, size: f32, text: abi::Str) -> f32 {
    let Some(m) = (host as *const Measure).as_ref() else {
        return -1.0;
    };
    let text = text.to_str();
    text_width(m.widths, font == abi::FONT_MONOSPACE, size, text)
}

/// The width of `text` at `size`, from per-character widths at 100 px
/// (95 proportional, then 95 monospaced, for ' '..='~'); other characters
/// take the width of 'n'.
fn text_width(widths: &[f32], mono: bool, size: f32, text: &str) -> f32 {
    if widths.len() < 190 || !size.is_finite() {
        // Without the window's fonts: a usual width.
        return text.chars().count() as f32 * size * if mono { 0.6 } else { 0.55 };
    }
    let base = if mono { 95 } else { 0 };
    let w: f32 = text
        .chars()
        .map(|c| {
            let k = if (' '..='~').contains(&c) { c as usize - 32 } else { 'n' as usize - 32 };
            widths[base + k]
        })
        .sum();
    w * size / 100.0
}

/// A premultiplied colour as Qt's straight 0xAARRGGBB.
fn argb(c: pe::Color32) -> u32 {
    let [r, g, b, a] = c.0;
    let un = |v: u8| if a == 0 { 0 } else { ((v as u32 * 255 + a as u32 / 2) / a as u32).min(255) };
    (a as u32) << 24 | un(r) << 16 | un(g) << 8 | un(b)
}

fn rect(r: pe::Rect) -> [f32; 4] {
    [r.min.x, r.min.y, r.max.x, r.max.y]
}

fn op(kind: u8) -> PeOp {
    PeOp {
        kind,
        id: 0,
        f: Vec::new(),
        colors: Vec::new(),
        indices: Vec::new(),
        text: String::new(),
        bytes: Vec::new(),
    }
}

/// The display list as drawing operations (see PeOp's kinds), and what it
/// asks of the window beyond drawing.
fn decode(list: &[u8], frame: &mut PeFrame) {
    for cmd in pe::commands(list) {
        let o = match cmd {
            Command::RectFill { rect: r, rounding: k, color } => {
                let mut o = op(0);
                o.f.extend(rect(r));
                o.f.extend([k.nw, k.ne, k.sw, k.se]);
                o.colors.push(argb(color));
                o
            }
            Command::RectStroke { rect: r, rounding: k, stroke } => {
                let mut o = op(1);
                o.f.extend(rect(r));
                o.f.extend([k.nw, k.ne, k.sw, k.se, stroke.width]);
                o.colors.push(argb(stroke.color));
                o
            }
            Command::Gradient { rect: r, horizontal, stops } => {
                let mut o = op(2);
                o.id = u32::from(horizontal);
                o.f.extend(rect(r));
                for (t, c) in stops.iter() {
                    o.f.push(t);
                    o.colors.push(argb(c));
                }
                o
            }
            Command::Mesh { vertices, indices } => {
                let n = vertices.len() as u32;
                if indices.len() % 3 != 0 || indices.iter().any(|i| i >= n) {
                    continue;
                }
                let mut o = op(3);
                for i in 0..vertices.len() {
                    let (p, c) = vertices.get(i);
                    o.f.extend([p.x, p.y]);
                    o.colors.push(argb(c));
                }
                o.indices.extend(indices.iter());
                o
            }
            Command::Line { stroke, closed, points } => {
                let mut o = op(4);
                o.id = u32::from(closed);
                o.f.push(stroke.width);
                o.f.extend(points.iter().flat_map(|p| [p.x, p.y]));
                o.colors.push(argb(stroke.color));
                o
            }
            Command::CircleFill { center, radius, color } => {
                let mut o = op(5);
                o.f.extend([center.x, center.y, radius]);
                o.colors.push(argb(color));
                o
            }
            Command::CircleStroke { center, radius, stroke } => {
                let mut o = op(6);
                o.f.extend([center.x, center.y, radius, stroke.width]);
                o.colors.push(argb(stroke.color));
                o
            }
            Command::Arc { center, radius, from, to, stroke } => {
                let mut o = op(7);
                o.f.extend([center.x, center.y, radius, from, to, stroke.width]);
                o.colors.push(argb(stroke.color));
                o
            }
            Command::Convex { fill, stroke, points } => {
                let mut o = op(8);
                o.f.push(stroke.width);
                o.f.extend(points.iter().flat_map(|p| [p.x, p.y]));
                o.colors.extend([argb(fill), argb(stroke.color)]);
                o
            }
            Command::Text { pos, size, color, align, family, text } => {
                let mut o = op(9);
                let mono = matches!(family, pe::FontFamily::Monospace);
                o.id = align.0[0] as u32 | (align.0[1] as u32) << 8 | u32::from(mono) << 16;
                o.f.extend([pos.x, pos.y, size]);
                o.colors.push(argb(color));
                o.text = text.to_string();
                o
            }
            Command::ImageUpload { id, width, height, rgba } => {
                let mut o = op(10);
                o.id = id;
                o.f.extend([width as f32, height as f32]);
                o.bytes.extend_from_slice(rgba);
                o
            }
            Command::Image { id, rect: r, uv, tint } => {
                let mut o = op(11);
                o.id = id;
                o.f.extend(rect(r));
                o.f.extend(rect(uv));
                o.colors.push(argb(tint));
                o
            }
            Command::ClipPush { rect: r } => {
                let mut o = op(12);
                o.f.extend(rect(r));
                o
            }
            Command::ClipPop => op(13),
            Command::Tooltip { text } => {
                frame.tooltip = text.to_string();
                continue;
            }
            Command::Cursor { cursor } => {
                frame.cursor = cursor as i32;
                continue;
            }
            Command::RepaintAfter { seconds } => {
                if seconds.is_finite() {
                    frame.repaint = seconds.clamp(0.0, 60.0);
                }
                continue;
            }
        };
        frame.ops.push(o);
    }
}

impl Editor {
    /// After an undo or redo: running plug-ins follow the session's slots
    /// again (upstream's plugins::tick and instruments' catch-up), so the
    /// sound and the panels have the values undone.
    pub(crate) fn sync_running_plugins(&self) {
        let Some(p) = self.multi.project.as_ref() else { return };
        let s = &p.session;
        let slots = s
            .tracks
            .iter()
            .flat_map(|t| {
                t.chain
                    .iter()
                    .chain(t.clips.iter().flat_map(|c| c.props.chain.iter()))
                    .chain(t.instrument_plugin.iter())
            })
            .chain(s.master_chain.iter());
        for slot in slots.filter(|x| af2_core::plugin::is_plugin(&x.effect)) {
            let d = slot.plugin_data();
            if is_native(&slot.effect) {
                if let Some(i) = manager().get(&d.inst) {
                    i.sync(&d);
                }
            } else if let Some(i) = af2_vst3::manager().get(&d.inst) {
                i.sync(&d);
            }
        }
    }

    /// Slot `slot` of rack (`kind`, `target`) when it holds a native
    /// plug-in: its copy's key and running copy (started if need be).
    fn pe_copy(&self, kind: u8, target: u64, slot: u32) -> Option<(String, Arc<Instance>)> {
        let s = self.rack_slot(kind, target, slot).filter(|s| is_native(&s.effect))?;
        let key = s.plugin_data().inst;
        let rate = self.engine.as_ref().map_or(48_000, |e| e.rate);
        let inst = manager().get(&key).or_else(|| manager().live(&s, rate))?;
        Some((key, inst))
    }

    /// Whether the slot's plug-in draws a panel of its own that works now.
    pub(crate) fn pe_available(&self, kind: u8, target: u64, slot: u32) -> bool {
        self.pe_copy(kind, target, slot).is_some_and(|(k, i)| available(&k, &i))
    }

    /// Whether the window draws the plug-in's own panel now (it has one
    /// that works, and Generic Controls is off).
    pub(crate) fn pe_showing(&self, kind: u8, target: u64, slot: u32) -> bool {
        self.pe_copy(kind, target, slot)
            .is_some_and(|(k, i)| available(&k, &i) && !GENERIC.with(|g| g.borrow().contains(&k)))
    }

    /// The window shows the device panel instead of the plug-in's own.
    pub(crate) fn pe_generic(&self, kind: u8, target: u64, slot: u32) -> bool {
        self.pe_copy(kind, target, slot).is_some_and(|(k, _)| GENERIC.with(|g| g.borrow().contains(&k)))
    }

    pub(crate) fn pe_set_generic(&self, kind: u8, target: u64, slot: u32, on: bool) {
        let Some((k, _)) = self.pe_copy(kind, target, slot) else { return };
        GENERIC.with(|g| {
            let mut g = g.borrow_mut();
            if on {
                g.insert(k);
            } else {
                g.remove(&k);
            }
        });
    }

    /// The panel's design size and preferred zoom: [width, height, scale]
    /// ([] without a working panel).
    pub(crate) fn pe_size(&self, kind: u8, target: u64, slot: u32) -> Vec<f32> {
        let Some((k, i)) = self.pe_copy(kind, target, slot) else { return Vec::new() };
        if !available(&k, &i) {
            return Vec::new();
        }
        EDS.with(|e| e.borrow().get(&k).map(|e| vec![e.size.width, e.size.height, e.size.scale]))
            .unwrap_or_default()
    }

    /// Why the slot's own panel stopped (it panicked), "" if it didn't.
    pub(crate) fn pe_failure(&self, kind: u8, target: u64, slot: u32) -> String {
        let Some((k, _)) = self.pe_copy(kind, target, slot) else { return String::new() };
        EDS.with(|e| e.borrow().get(&k).and_then(|e| e.failed.clone())).unwrap_or_default()
    }

    /// Forgets the slot's panel (its window closed): the editor and its
    /// pictures go.
    pub(crate) fn pe_forget(&self, kind: u8, target: u64, slot: u32) {
        if let Some((k, _)) = self.pe_copy(kind, target, slot) {
            EDS.with(|e| e.borrow_mut().remove(&k));
        }
    }

    /// Draws one frame of the slot's own panel with `input` and takes its
    /// gestures into the slot. `ok` false (and nothing to draw) when it
    /// has no working panel, or it panicked now (`failure` says why).
    pub(crate) fn pe_draw(&mut self, kind: u8, target: u64, slot: u32, input: &PeInput) -> PeFrame {
        let mut frame = PeFrame {
            ok: false,
            failure: String::new(),
            ops: Vec::new(),
            tooltip: String::new(),
            cursor: -1,
            repaint: -1.0,
            edited: false,
        };
        let Some((key, inst)) = self.pe_copy(kind, target, slot) else { return frame };
        if !available(&key, &inst) {
            frame.failure = self.pe_failure(kind, target, slot);
            return frame;
        }
        // The gestures, as (id, value 0..1 or None for Begin/End markers).
        let mut moves: Vec<(u32, f64)> = Vec::new();
        let mut kept: Vec<(u32, f64)> = Vec::new();
        let mut bypass: Option<bool> = None;
        EDS.with(|e| {
            let mut eds = e.borrow_mut();
            let Some(ed) = eds.get_mut(&key) else { return };
            ed.values.clear();
            for p in inst.params() {
                let n = inst.value(p.id).unwrap_or_else(|| p.default_normalized());
                ed.values.push(p.plain(n));
            }
            let host = Measure { widths: &input.widths };
            let raw = abi::EditorInput {
                size: 0,
                flags: input.flags,
                pointer_x: input.pointer_x,
                pointer_y: input.pointer_y,
                press_x: input.press_x,
                press_y: input.press_y,
                drag_x: input.drag_x,
                drag_y: input.drag_y,
                wheel_x: input.wheel_x,
                wheel_y: input.wheel_y,
                scale: input.scale,
                time: input.time,
                values: ed.values.as_ptr(),
                value_count: ed.values.len() as u32,
                host: &host as *const Measure as *mut c_void,
                measure_text: Some(measure),
            };
            let Some(handle) = ed.handle.as_mut() else { return };
            match handle.draw(&raw) {
                Ok(f) => {
                    frame.ok = true;
                    for ev in f.edits {
                        let Some(p) = inst.lib.info().param(ev.id) else {
                            if ev.kind == abi::EDIT_BYPASS {
                                bypass = Some(ev.value >= 0.5);
                            }
                            continue;
                        };
                        match ev.kind {
                            abi::EDIT_BEGIN => {
                                if !ed.open.iter().any(|(id, _)| *id == ev.id) {
                                    ed.open.push((ev.id, None));
                                }
                            }
                            abi::EDIT_SET if ev.value.is_finite() => {
                                let v = p.normalize(ev.value).clamp(0.0, 1.0);
                                moves.push((ev.id, v));
                                match ed.open.iter_mut().find(|(id, _)| *id == ev.id) {
                                    Some(g) => g.1 = Some(v),
                                    // Outside a gesture: one undo step by itself.
                                    None => kept.push((ev.id, v)),
                                }
                            }
                            abi::EDIT_END => {
                                if let Some(i) = ed.open.iter().position(|(id, _)| *id == ev.id) {
                                    if let (id, Some(v)) = ed.open.remove(i) {
                                        kept.push((id, v));
                                    }
                                }
                            }
                            abi::EDIT_BYPASS => bypass = Some(ev.value >= 0.5),
                            _ => {}
                        }
                    }
                    decode(f.commands, &mut frame);
                }
                Err(why) => {
                    af2_engine::health::log(&format!(
                        "native plug-in {} panel stopped: {why}",
                        inst.lib.info().name
                    ));
                    ed.failed = Some(why.clone());
                    frame.failure = why;
                }
            }
            // A gesture the plug-in left open ends with the press.
            if input.flags & abi::INPUT_DOWN == 0 {
                for (id, v) in std::mem::take(&mut ed.open) {
                    if let Some(v) = v {
                        kept.push((id, v));
                    }
                }
            }
        });
        // The running copy follows every move; the slot keeps each
        // gesture's last value as one undo step.
        for (id, v) in moves {
            inst.set_param(id, v);
        }
        for (id, v) in kept {
            frame.edited |= self.rack_plugin_set_param(kind, target, slot, id, v);
        }
        if let Some(off) = bypass {
            if self.rack_slot(kind, target, slot).is_some_and(|s| s.bypass != off) {
                frame.edited |= self.rack_set_bypass(kind, target, slot, off);
            }
        }
        frame
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    /// The example Drive plug-in (upstream/plugins/drive), linked in: it
    /// has a panel of its own.
    fn add_drive() -> Arc<af2_native::Lib> {
        unsafe extern "C" fn drive_entry(v: u32) -> *const abi::Descriptor {
            af2_plugin::export::entry::<af2_drive::Drive>(v)
        }
        manager().add_entry(drive_entry, "drive-editor-test").expect("drive loads")
    }

    fn input(flags: u32, x: f32, y: f32, drag_y: f32) -> PeInput {
        PeInput {
            flags,
            pointer_x: x,
            pointer_y: y,
            press_x: x,
            press_y: y,
            drag_x: 0.0,
            drag_y,
            wheel_x: 0.0,
            wheel_y: 0.0,
            scale: 1.0,
            time: 1.0,
            widths: Vec::new(),
        }
    }

    #[test]
    fn a_native_panel_draws_and_its_gestures_move_the_slot() {
        let lib = add_drive();
        assert!(lib.info().has_editor);
        let effect = af2_native::effect_id(lib.id());
        let mut e = crate::new_editor_for_tests();
        e.set_multitrack(true);
        let t = e.mt_tracks()[0].id;
        let i = e.rack_add(0, t, &effect) as u32;
        assert!(e.pe_available(0, t, i) && e.pe_showing(0, t, i));
        let size = e.pe_size(0, t, i);
        assert_eq!(size.len(), 3);
        // A frame: a display list with fills and text.
        let f = e.pe_draw(0, t, i, &input(0, -10.0, -10.0, 0.0));
        assert!(f.ok, "{}", f.failure);
        assert!(f.ops.iter().any(|o| o.kind == 0 || o.kind == 2), "fills");
        assert!(f.ops.iter().any(|o| o.kind == 9 && !o.text.is_empty()), "words");
        // Generic Controls swaps to the device panel and back.
        e.pe_set_generic(0, t, i, true);
        assert!(!e.pe_showing(0, t, i) && e.pe_generic(0, t, i));
        e.pe_set_generic(0, t, i, false);
        // Dragging a knob up: find one by trying the panel's left half.
        let before = e.rack_plugin_face(0, t, i).params.iter().map(|p| p.value).collect::<Vec<_>>();
        let undo_before = e.mt_undo_label();
        let mut moved = false;
        'search: for gy in (40..(size[1] as i32 - 20)).step_by(20) {
            for gx in (20..(size[0] as i32 / 2)).step_by(20) {
                let (x, y) = (gx as f32, gy as f32);
                let base = abi::INPUT_HOVER | abi::INPUT_HAS_PRESS;
                e.pe_draw(0, t, i, &input(base | abi::INPUT_DOWN | abi::INPUT_PRESSED, x, y, 0.0));
                for _ in 0..4 {
                    e.pe_draw(0, t, i, &input(base | abi::INPUT_DOWN, x, y, -10.0));
                }
                let f = e.pe_draw(0, t, i, &input(base | abi::INPUT_RELEASED, x, y, 0.0));
                if f.edited {
                    moved = true;
                    break 'search;
                }
            }
        }
        assert!(moved, "a knob somewhere on the panel turns");
        let after = e.rack_plugin_face(0, t, i).params.iter().map(|p| p.value).collect::<Vec<_>>();
        assert_ne!(before, after, "the slot keeps the new value");
        assert_ne!(e.mt_undo_label(), undo_before, "one undo step for the gesture");
        e.pe_forget(0, t, i);
        assert!(e.pe_available(0, t, i), "made again when shown again");
    }

    #[test]
    fn undo_and_redo_reach_the_running_copy() {
        let lib = add_drive();
        let effect = af2_native::effect_id(lib.id());
        let mut e = crate::new_editor_for_tests();
        e.set_multitrack(true);
        let t = e.mt_tracks()[0].id;
        let i = e.rack_add(0, t, &effect) as u32;
        let id = e.rack_plugin_face(0, t, i).params[0].id;
        let value = |e: &Editor| e.rack_plugin_face(0, t, i).params[0].value;
        let was = value(&e);
        assert!(e.rack_plugin_set_param(0, t, i, id, 0.9));
        assert!((value(&e) - 0.9).abs() < 1e-6);
        assert!(e.mt_undo());
        assert!((value(&e) - was).abs() < 1e-6, "undone: {} (was {was})", value(&e));
        assert!(e.mt_redo());
        assert!((value(&e) - 0.9).abs() < 1e-6);
    }

    // --- p2-plug
    /// A native plug-in as a track's instrument: its window is rack kind 4
    /// (the track's one slot), panel and controls as a chain slot's.
    #[test]
    fn an_instrument_has_a_panel_and_its_moves_are_kept() {
        let lib = add_drive();
        let effect = af2_native::effect_id(lib.id());
        let mut e = crate::new_editor_for_tests();
        e.set_multitrack(true);
        let t = e.mt_add_midi_track();
        assert!(e.mt_set_instrument_plugin(t, &effect));
        let k = crate::racks::INSTRUMENT;
        assert_eq!(e.rack_slots(k, t).len(), 1);
        assert!(e.rack_slot(k, t, 1).is_none());
        assert!(e.pe_showing(k, t, 0));
        let f = e.pe_draw(k, t, 0, &input(0, -10.0, -10.0, 0.0));
        assert!(f.ok, "{}", f.failure);
        assert!(!f.ops.is_empty());
        let face = e.rack_plugin_face(k, t, 0);
        assert!(face.native && face.run == 0 && !face.params.is_empty());
        let id = face.params[0].id;
        let steps = e.mt_history_labels().len();
        assert!(e.rack_plugin_set_param(k, t, 0, id, 0.75));
        assert_eq!(e.mt_history_labels().len(), steps + 1, "one undo step");
        assert!((e.rack_plugin_face(k, t, 0).params[0].value - 0.75).abs() < 1e-6);
        assert!(e.mt_undo_label().contains(&fx_name(&effect)), "{}", e.mt_undo_label());
        assert!(e.mt_undo());
        assert!((e.rack_plugin_face(k, t, 0).params[0].value - 0.75).abs() > 1e-6);
        // No bypass for an instrument.
        assert!(!e.rack_set_bypass(k, t, 0, true));
        assert!(e.rack_plugin_reload(k, t, 0));
        e.pe_forget(k, t, 0);
    }

    fn fx_name(effect: &str) -> String {
        af2_appcore::fx::name(effect)
    }
    // --- end p2-plug

    #[test]
    fn text_widths_follow_the_fonts() {
        let mut w = vec![50.0; 190];
        w[('W' as usize) - 32] = 90.0;
        assert_eq!(text_width(&w, false, 10.0, "WW"), 18.0);
        assert_eq!(text_width(&w, true, 10.0, "WW"), 10.0);
        assert!(text_width(&[], false, 10.0, "abc") > 0.0);
        // Premultiplied to straight.
        assert_eq!(argb(pe::Color32([64, 0, 0, 128])), 0x8080_0000);
    }
}
