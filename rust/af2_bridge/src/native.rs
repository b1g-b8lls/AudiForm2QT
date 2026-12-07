// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.
// Adapted from AudiForm 2's app/src/native_plugins.rs (the plug-ins
// folder, reloading, crashes, presets) and app/src/plugins.rs /
// app/src/plugin_face.rs (a slot's device panel: header, controls and
// sections), © The Audiform2 contributors, GPL-3.0-or-later.

//! Native (Rust) plug-ins through the bridge, and every plug-in slot's
//! device panel. Native plug-ins are libraries built with the
//! `af2-plugin` SDK, dropped in `<data>/plugins`; `af2-native` loads a
//! private copy of each (so it can be rebuilt while the program runs)
//! and runs them in the engine's chains on the audio thread, like the
//! built-in effects. A panic in one is caught: it goes silent and its
//! slot offers a reload. Their slots are plug-in slots (`native:<id>`)
//! with the same slot data as VST3 ones.

use std::path::{Path, PathBuf};
use std::sync::Arc;

use af2_core::plugin::{is_native, is_plugin, PluginData};
use af2_core::EffectSlot;
use af2_native::{manager, Instance, Lib};
use af2_upstream_app::i18n::{fill, tr};

use crate::ffi::{FaceGroup, PluginFace, PluginParam};
use crate::Editor;

/// The format name lists and badges show (upstream's `FORMAT`).
pub const FORMAT: &str = "Native";

/// Where native plug-ins go: `<data>/plugins`. Loads the folder; once,
/// at start.
pub fn native_init(data: &str) {
    let f = af2_native::plugins_folder(Path::new(data));
    let _ = std::fs::create_dir_all(&f);
    manager().set_folders(f, std::env::temp_dir().join("af2qt-native-plugins"));
    manager().refresh();
}

/// The plug-ins folder.
pub fn native_folder() -> String {
    manager().folder().to_string_lossy().into_owned()
}

/// Files in the folder that could not be loaded, with why.
pub fn native_errors() -> Vec<String> {
    manager().errors().into_iter().map(|(p, why)| format!("{}: {why}", p.display())).collect()
}

/// How many native plug-ins are loaded.
pub fn native_count() -> u32 {
    manager().plugins().len() as u32
}

/// The native plug-ins as the plug-in list knows plug-ins.
pub(crate) fn entries(disabled: &dyn Fn(&str) -> bool) -> Vec<crate::ffi::PluginEntry> {
    manager()
        .plugins()
        .iter()
        .map(|l| {
            let i = l.info();
            let id = af2_native::effect_id(&i.id);
            crate::ffi::PluginEntry {
                enabled: !disabled(&id),
                id,
                name: i.name.clone(),
                maker: if i.vendor.is_empty() { "Unknown maker".into() } else { i.vendor.clone() },
                category: if i.category.is_empty() { "Other".into() } else { i.category.clone() },
                instrument: i.is_instrument(),
                has_editor: false,
                bundle: l.path.to_string_lossy().into_owned(),
                format: FORMAT.into(),
                group: af2_appcore::fx::plugin_menu_group(&i.category).into(),
                hidden: false,
            }
        })
        .collect()
}

/// A loaded plug-in's controls as the device panel takes them.
fn params_of(lib: &Lib) -> Vec<(u32, String, String, i32, f64, bool, String)> {
    lib.info()
        .params
        .iter()
        .map(|p| {
            (p.id, p.name.clone(), p.unit.clone(), p.steps.min(i32::MAX as u32) as i32, p.default_normalized(), p.hidden, p.group.clone())
        })
        .collect()
}

/// `id` at `v` (0..1) as the plug-in words it.
fn value_text(lib: &Lib, id: u32, v: f64) -> Option<String> {
    let p = lib.info().param(id)?;
    Some(lib.loaded.param_text(id, p.plain(v.clamp(0.0, 1.0))))
}

/// A native preset's folder: `<plug-ins folder>/presets/<plug-in id>`.
fn preset_folder(lib: &Lib) -> PathBuf {
    let safe: String = lib
        .id()
        .chars()
        .map(|c| if c.is_alphanumeric() || c == '.' || c == '-' { c } else { '_' })
        .collect();
    manager().folder().join("presets").join(safe)
}

/// The preset file's text for slot data `d` (upstream's `preset_text`).
fn preset_text(lib: &Lib, d: &PluginData) -> String {
    let only = PluginData {
        params: d.params.clone(),
        state: d.state.clone(),
        name: lib.info().name.clone(),
        ..Default::default()
    };
    let mut v: serde_json::Value = serde_json::from_str(&only.to_json()).unwrap_or_default();
    v["plugin"] = serde_json::Value::String(lib.id().to_string());
    serde_json::to_string_pretty(&v).unwrap_or_default()
}

/// A preset file's values and state, when it is for `lib`.
fn preset_read(lib: &Lib, text: &str) -> Result<PluginData, String> {
    let v: serde_json::Value =
        serde_json::from_str(text).map_err(|_| "It is not a native plug-in preset.".to_string())?;
    if v["plugin"].as_str() != Some(lib.id()) {
        return Err(tr("That preset is for another plug-in.").into());
    }
    Ok(PluginData::parse(Some(text)))
}

/// A native effect's preset folder ("" for one not loaded).
pub fn native_preset_folder(effect: &str) -> String {
    manager().find_effect(effect).map(|l| preset_folder(&l).to_string_lossy().into_owned()).unwrap_or_default()
}

/// A native effect's presets (their files, by name).
pub fn native_presets(effect: &str) -> Vec<String> {
    let Some(lib) = manager().find_effect(effect) else { return Vec::new() };
    let mut v: Vec<PathBuf> = std::fs::read_dir(preset_folder(&lib))
        .map(|rd| {
            rd.flatten().map(|e| e.path()).filter(|p| p.extension().is_some_and(|e| e == "af2preset")).collect()
        })
        .unwrap_or_default();
    v.sort();
    v.into_iter().map(|p| p.to_string_lossy().into_owned()).collect()
}

/// A running copy's settings now, into its slot data.
fn captured(inst: &Instance, d: &mut PluginData) {
    if inst.is_failed() {
        return;
    }
    if let Some(s) = inst.state_now() {
        d.state = Some(s);
    }
    for p in inst.params() {
        if let Some(v) = inst.value(p.id) {
            d.set_param(p.id, v);
        }
    }
}

/// A native slot takes its running copy's settings (before saving, or a
/// reload of its library).
pub(crate) fn capture(slot: &mut EffectSlot) {
    if !is_native(&slot.effect) {
        return;
    }
    let mut d = slot.plugin_data();
    let Some(inst) = manager().get(&d.inst) else { return };
    captured(&inst, &mut d);
    slot.set_plugin_data(&d);
}

impl Editor {
    fn plugin_rate(&self) -> u32 {
        self.engine.as_ref().map_or(48_000, |e| e.rate)
    }

    /// A native slot's running copy, started if need be.
    fn native_instance(&self, slot: &EffectSlot) -> Option<Arc<Instance>> {
        manager().get(&slot.plugin_data().inst).or_else(|| manager().live(slot, self.plugin_rate()))
    }

    /// The mix (or the file's rack) is built again: plug-ins reloaded or
    /// restarted.
    fn rebuild_program(&mut self) {
        self.program = None;
        self.refresh_program();
    }

    /// Every native slot takes its running copy's settings.
    fn capture_native_all(&mut self) {
        if let Some(p) = self.multi.project.as_mut() {
            let s = &mut p.session;
            for t in &mut s.tracks {
                t.chain.iter_mut().for_each(capture);
                for c in &mut t.clips {
                    c.props.chain.iter_mut().for_each(capture);
                }
                if let Some(i) = &mut t.instrument_plugin {
                    capture(i);
                }
            }
            s.master_chain.iter_mut().for_each(capture);
        }
        for (c, _) in self.file_racks.racks.values_mut() {
            c.iter_mut().for_each(capture);
        }
    }

    /// Loads native plug-ins added or rebuilt since the last look; running
    /// copies of a rebuilt one hand their settings to their slots first.
    /// Returns what to tell the user ("" for nothing).
    pub(crate) fn native_reload(&mut self, asked: bool) -> String {
        let before = manager().errors();
        let changed = manager().refresh();
        if !changed.is_empty() {
            self.capture_native_all();
        }
        for id in &changed {
            manager().forget_plugin(id);
        }
        let mut say: Vec<String> = Vec::new();
        for (path, why) in manager().errors().into_iter().filter(|e| !before.contains(e) || asked) {
            let name = path.file_name().map(|n| n.to_string_lossy().into_owned()).unwrap_or_default();
            af2_engine::health::log(&format!("native plug-in {} not loaded: {why}", path.display()));
            say.push(format!("The native plug-in {name} could not be loaded. {why}"));
        }
        if !changed.is_empty() {
            let names: Vec<String> =
                changed.iter().filter_map(|id| manager().find(id).map(|l| l.info().name.clone())).collect();
            self.rebuild_program();
            say.push(format!("Loaded {}.", names.join(", ")));
        } else if asked && say.is_empty() {
            say.push(tr("No native plug-in changed.").into());
        }
        say.join("\n")
    }

    /// Every few hundred milliseconds: tells about a crash once, lines the
    /// mix up again when a plug-in's delay changed, and (while nothing
    /// plays) reloads plug-ins whose library changed on disk. Returns
    /// what to tell the user.
    pub(crate) fn native_tick(&mut self, playing: bool) -> String {
        let mut say: Vec<String> = Vec::new();
        let mut rebuild = false;
        for i in manager().instances() {
            if i.take_crash_report() {
                let why = i.failure().unwrap_or_default();
                af2_engine::health::log(&format!(
                    "native plug-in {} ({}) failed: {why}",
                    i.lib.info().name,
                    i.lib.path.display()
                ));
                say.push(format!("{} crashed and is silent: {why} Click it to reload it.", i.lib.info().name));
            }
            if i.take_latency_moved() && !i.key.ends_with(af2_vst3::live::KEYS) {
                rebuild = true;
            }
        }
        if rebuild {
            self.rebuild_program();
        }
        if !playing && manager().changed_on_disk() {
            let r = self.native_reload(false);
            if !r.is_empty() {
                say.push(r);
            }
        }
        say.join("\n")
    }

    /// A plug-in slot's device panel: who it is, whether it runs, its
    /// controls (values as running, else as saved, else the default) and
    /// their sections. `run`: 0 running, 1 starting, 2 stopped, 3 not here.
    pub(crate) fn rack_plugin_face(&self, kind: u8, target: u64, slot: u32) -> PluginFace {
        let mut face = PluginFace {
            run: 3,
            latency: -1,
            ..Default::default()
        };
        let Some(s) = self.rack_slot(kind, target, slot) else { return face };
        if !is_plugin(&s.effect) {
            return face;
        }
        let d = s.plugin_data();
        face.native = is_native(&s.effect);
        // (id, title, units, steps, default, hidden, section) and the value now.
        let list: Vec<(u32, String, String, i32, f64, bool, String)>;
        let value: Box<dyn Fn(u32) -> Option<f64>>;
        let text: Box<dyn Fn(u32, f64) -> Option<String>> = if face.native {
            let Some(lib) = manager().find_effect(&s.effect) else {
                face.name = d.name.clone();
                face.failure = tr("This native plug-in is not in the plug-ins folder. It stays in the chain with its settings and is skipped when playing.").into();
                face.format = FORMAT.into();
                return face;
            };
            let i = lib.info();
            face.name = i.name.clone();
            face.maker = if i.vendor.is_empty() { "Unknown maker".into() } else { i.vendor.clone() };
            face.kind = if i.is_instrument() {
                if i.category.is_empty() { tr("Instrument").into() } else { i.category.clone() }
            } else if i.category.is_empty() {
                tr("Other").into()
            } else {
                i.category.clone()
            };
            face.version = i.version.clone();
            face.format = FORMAT.into();
            face.has_editor = i.has_editor;
            list = params_of(&lib);
            let inst = self.native_instance(&s);
            face.run = if inst.as_ref().is_some_and(|i| i.is_failed()) { 2 } else { 0 };
            face.failure = inst.as_ref().and_then(|i| i.failure()).unwrap_or_default();
            face.latency = inst.as_ref().map_or(-1, |i| i.latency() as i32);
            let i2 = inst.clone();
            value = Box::new(move |id| i2.as_ref().and_then(|i| i.value(id)));
            let l2 = lib.clone();
            Box::new(move |id, v| value_text(&l2, id, v))
        } else {
            let Some(f) = af2_appcore::fx::plugin_found(&s.effect) else {
                face.name = if d.name.is_empty() { af2_appcore::fx::missing_plugin(&s.effect).into() } else { d.name.clone() };
                face.failure = tr("This plug-in is not installed here (or not scanned yet). It stays in the chain with its settings and is skipped when playing.").into();
                return face;
            };
            face.name = f.info.name.clone();
            face.maker = f.maker();
            face.kind = if f.info.instrument {
                f.instrument_kind().unwrap_or_else(|| tr("Instrument").to_string())
            } else {
                f.category()
            };
            face.version = f.info.version.clone();
            face.format = f.format_name().into();
            face.has_editor = f.info.has_editor;
            let inst = af2_vst3::manager().get(&d.inst);
            face.run = match inst.as_ref().map(|i| i.status()) {
                Some(af2_vst3::live::Status::Running) => 0,
                Some(af2_vst3::live::Status::Starting) => 1,
                Some(af2_vst3::live::Status::Stopped(why)) => {
                    face.failure = why;
                    2
                }
                None => 2,
            };
            if let Some(i) = inst.as_ref().filter(|i| i.running()) {
                face.latency = i.plugin_latency() as i32;
            }
            let params = match inst.as_ref().filter(|i| i.running()) {
                Some(i) if !i.params().is_empty() => i.params(),
                _ => f.info.params.clone(),
            };
            list = params
                .into_iter()
                .map(|p| (p.id, p.title, p.units, p.steps, p.default, p.hidden, p.module.replace('/', " / ")))
                .collect();
            let i2 = inst.clone();
            value = Box::new(move |id| i2.as_ref().filter(|i| i.running()).and_then(|i| i.value(id)));
            let i3 = inst.filter(|i| i.words_values());
            Box::new(move |id, v| i3.as_ref()?.value_text(id, v))
        };
        let shown: Vec<_> = list.into_iter().filter(|p| !p.5).collect();
        // The plug-in's own sections, else the words its names share.
        let names: Vec<String> = shown.iter().map(|p| p.6.clone()).collect();
        let groups = af2_appcore::plugin_face::named_groups(&names).unwrap_or_else(|| {
            let titles: Vec<&str> = shown.iter().map(|p| p.1.as_str()).collect();
            af2_appcore::plugin_face::group(&titles, tr("General"))
        });
        let mut short = vec![String::new(); shown.len()];
        for g in &groups {
            for &m in &g.members {
                short[m as usize] = af2_appcore::plugin_face::short_name(&shown[m as usize].1, g.words);
            }
        }
        face.groups = groups
            .into_iter()
            .map(|g| FaceGroup {
                name: if g.name == "General" { tr("General").into() } else { g.name },
                members: g.members,
            })
            .collect();
        face.params = shown
            .into_iter()
            .zip(short)
            .map(|((id, title, units, steps, default, _, _), short)| {
                let v = value(id).or_else(|| d.param(id)).unwrap_or(default).clamp(0.0, 1.0);
                PluginParam {
                    id,
                    text: text(id, v).unwrap_or_default(),
                    title,
                    units,
                    steps,
                    value: v,
                    short_name: short,
                    default_value: default,
                }
            })
            .collect();
        face
    }

    /// Control `id` of a plug-in slot at `v` (0..1) as the plug-in words
    /// it ("" when it doesn't).
    pub(crate) fn rack_plugin_value_text(&self, kind: u8, target: u64, slot: u32, id: u32, v: f64) -> String {
        let Some(s) = self.rack_slot(kind, target, slot) else { return String::new() };
        if let Some(lib) = manager().find_effect(&s.effect) {
            return value_text(&lib, id, v).unwrap_or_default();
        }
        af2_vst3::manager().get(&s.plugin_data().inst).and_then(|i| i.value_text(id, v)).unwrap_or_default()
    }

    /// Starts a crashed plug-in slot again with its saved settings.
    pub(crate) fn rack_plugin_reload(&mut self, kind: u8, target: u64, slot: u32) -> bool {
        let Some(s) = self.rack_slot(kind, target, slot) else { return false };
        if !is_plugin(&s.effect) {
            return false;
        }
        let key = s.plugin_data().inst;
        if is_native(&s.effect) {
            manager().restart(&key);
        } else {
            af2_vst3::manager().restart(&key);
        }
        // --- p2-plug: an instrument's keys copy too (upstream
        // instruments::restart)
        if kind == crate::racks::INSTRUMENT {
            let keys = format!("{key}{}", af2_vst3::live::KEYS);
            manager().restart(&keys);
            af2_vst3::manager().restart(&keys);
        }
        // --- end p2-plug
        self.rebuild_program();
        true
    }

    /// Loads native preset `path` into a slot (one undo step).
    pub(crate) fn rack_native_load_preset(&mut self, kind: u8, target: u64, slot: u32, path: &str) -> Result<(), String> {
        let s = self.rack_slot(kind, target, slot).ok_or("No such slot.")?;
        let lib = manager().find_effect(&s.effect).ok_or("The plug-in is not loaded.")?;
        let text = std::fs::read_to_string(path).map_err(|e| format!("The preset could not be read: {e}"))?;
        let p = preset_read(&lib, &text)?;
        let mut d = s.plugin_data();
        for (k, v) in &p.params {
            d.params.insert(k.clone(), *v);
        }
        d.state = p.state.clone();
        if let Some(inst) = manager().get(&d.inst) {
            inst.sync(&d);
        }
        if self.rack_set_slot_data(kind, target, slot, &d.to_json()) {
            Ok(())
        } else {
            Err("The preset could not be loaded.".into())
        }
    }

    /// Saves a native slot's settings now as preset `path`.
    pub(crate) fn rack_native_save_preset(&self, kind: u8, target: u64, slot: u32, path: &str) -> Result<(), String> {
        let s = self.rack_slot(kind, target, slot).ok_or("No such slot.")?;
        let lib = manager().find_effect(&s.effect).ok_or("The plug-in is not loaded.")?;
        let mut d = s.plugin_data();
        if let Some(inst) = manager().get(&d.inst) {
            captured(&inst, &mut d);
        }
        if let Some(dir) = Path::new(path).parent() {
            let _ = std::fs::create_dir_all(dir);
        }
        std::fs::write(path, preset_text(&lib, &d)).map_err(|e| fill("The preset could not be saved: {0}", &[&e]))
    }

    /// Sets a native plug-in control (0..1) on its running copy.
    pub(crate) fn native_set_param(&self, s: &EffectSlot, id: u32, v: f64) {
        if let Some(inst) = self.native_instance(s) {
            inst.set_param(id, v);
        }
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    /// The example Drive plug-in (upstream/plugins/drive), linked in.
    fn add_drive() -> Arc<Lib> {
        unsafe extern "C" fn drive_entry(v: u32) -> *const af2_plugin::abi::Descriptor {
            af2_plugin::export::entry::<af2_drive::Drive>(v)
        }
        manager().add_entry(drive_entry, "drive-test").expect("drive loads")
    }

    #[test]
    fn a_native_slot_runs_names_itself_and_keeps_its_presets() {
        let lib = add_drive();
        let effect = af2_native::effect_id(lib.id());
        assert_eq!(af2_appcore::fx::name(&effect), lib.info().name);
        assert!(af2_appcore::fx::is_live(&effect));
        assert_eq!(af2_appcore::fx::name("native:nobody.here"), "Native plug-in (not installed)");
        let mut e = crate::new_editor_for_tests();
        e.set_multitrack(true);
        let t = e.mt_tracks()[0].id;
        let i = e.rack_add(0, t, &effect);
        assert!(i >= 0);
        let face = e.rack_plugin_face(0, t, i as u32);
        assert!(face.native && face.format == FORMAT && face.run == 0);
        assert!(!face.params.is_empty());
        assert!(face.params.iter().all(|p| !p.short_name.is_empty()));
        let p = &face.params[0];
        // The plug-in words its own values.
        assert!(!e.rack_plugin_value_text(0, t, i as u32, p.id, 0.5).is_empty());
        assert!(e.rack_plugin_set_param(0, t, i as u32, p.id, 0.25));
        let face = e.rack_plugin_face(0, t, i as u32);
        assert!((face.params[0].value - 0.25).abs() < 1e-6, "the running copy has the value");
        // A preset round trip.
        let dir = std::env::temp_dir().join(format!("af2qt-native-{}", std::process::id()));
        let path = dir.join("p.af2preset");
        e.rack_native_save_preset(0, t, i as u32, path.to_str().unwrap()).unwrap();
        assert!(e.rack_plugin_set_param(0, t, i as u32, p.id, 0.75));
        e.rack_native_load_preset(0, t, i as u32, path.to_str().unwrap()).unwrap();
        let d = PluginData::parse(Some(&e.rack_slot_data(0, t, i as u32)));
        assert_eq!(d.param(p.id), Some(0.25));
        let _ = std::fs::remove_dir_all(&dir);
        assert!(e.rack_plugin_reload(0, t, i as u32));
    }
}
