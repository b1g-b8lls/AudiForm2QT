// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.
// Adapted from AudiForm 2's app/src/plugins.rs and app/src/plugin_manager.rs
// (the plug-in list, scanning, slots and windows), © The Audiform2
// contributors, GPL-3.0-or-later.

//! VST3 (and VST 2) plug-ins through the bridge. Plug-ins never run inside
//! the app: `af2_vst3` starts the app again as a plug-in host process (one
//! per maker), and scans bundles in scan processes, so a plug-in that
//! crashes takes down only its process. Here: starting as one of those
//! processes, the scanned list (`<data>/plugins.json`), scanning, turning
//! plug-ins off, a slot's own window, and plug-ins' settings brought into
//! the session before it is saved.

use std::path::PathBuf;
use std::sync::atomic::Ordering;
use std::sync::{Arc, Mutex};

use af2_core::plugin::{is_plugin, PluginData};
use af2_core::{EffectSlot, Session};
use af2_vst3::manager;
use af2_vst3::registry::ScanProgress;

use crate::ffi::{PluginEntry, PluginParam, ScanState};
use crate::Editor;

static SCAN: Mutex<Option<Arc<ScanProgress>>> = Mutex::new(None);

/// Runs a plug-in host or scan process when the command line asks for
/// one (and never returns then); -1 for a normal start of the app.
pub fn plugin_main(args: Vec<String>) -> i32 {
    match af2_vst3::main_with_args(&args) {
        Some(code) => af2_vst3::exit_now(code),
        None => -1,
    }
}

/// Whether this system can load plug-ins. AudiForm 2's plug-in host
/// loads them on Windows only so far (elsewhere every bundle reports
/// that it could not be read).
pub fn plugins_supported() -> bool {
    cfg!(windows)
}

/// Opens the plug-in list. Once, at start.
pub fn plugins_init(data: &str) {
    manager().open_registry(PathBuf::from(data).join("plugins.json"));
    std::thread::spawn(|| {
        let _ = manager().host_exe();
    });
}

fn entry(f: &af2_vst3::Found, instrument: bool, off: bool, hidden: bool) -> PluginEntry {
    PluginEntry {
        format: f.format_name().into(),
        group: af2_appcore::fx::plugin_menu_group(&f.category()).into(),
        hidden,
        id: format!("{}{}", af2_vst3::PREFIX, f.info.cid),
        name: f.label(),
        maker: f.maker(),
        category: if instrument { f.instrument_kind().unwrap_or_else(|| "Instrument".into()) } else { f.category() },
        instrument,
        enabled: !off,
        has_editor: f.info.has_editor,
        bundle: f.bundle.to_string_lossy().into_owned(),
    }
}

/// Every scanned plug-in (effects, then instruments), with those turned
/// off and the copies menus leave out (installed in a preferred format
/// too: CLAP over VST3 over VST2), then the native (Rust) plug-ins.
pub fn plugin_list() -> Vec<PluginEntry> {
    let reg = manager().registry();
    let hidden = af2_upstream_app::plugin_view::hidden_in_menus(&reg.plugins);
    let hid = |f: &af2_vst3::Found| hidden.contains(&f.info.cid.to_ascii_uppercase());
    let mut out: Vec<PluginEntry> =
        reg.effects().into_iter().map(|f| entry(f, false, reg.is_disabled(&f.info.cid), hid(f))).collect();
    out.extend(reg.instruments().into_iter().map(|f| entry(f, true, reg.is_disabled(&f.info.cid), hid(f))));
    // --- fx: native plug-ins (upstream's plugin_manager.rs lists them too)
    out.extend(crate::native::entries(&|id| reg.is_disabled(id)));
    out
}

/// Whether menus list a plug-in's every format (upstream's "Show
/// Duplicates in Other Formats").
pub fn plugin_show_twins() -> bool {
    af2_upstream_app::plugin_view::prefs().show_vst2_twins
}

pub fn plugin_set_show_twins(on: bool) {
    af2_upstream_app::plugin_view::edit(|p| p.show_vst2_twins = on);
}

/// Bundles that could not be read, with why.
pub fn plugin_failed() -> Vec<String> {
    manager().registry().failed.iter().map(|f| format!("{}: {}", f.bundle.display(), f.error)).collect()
}

pub fn plugin_set_enabled(id: &str, on: bool) {
    // A native plug-in is kept by its effect id in the same list.
    if let Some(cid) = af2_vst3::cid_of(id).or(af2_core::plugin::is_native(id).then_some(id)) {
        manager().registry().set_disabled(cid, !on);
        let _ = manager().save_registry();
    }
}

/// The folders scanned: the system's standard ones, then the user's.
pub fn plugin_folders() -> Vec<String> {
    manager().registry().scan_folders().iter().map(|p| p.to_string_lossy().into_owned()).collect()
}

/// The user's own folders (scanned besides the standard ones).
pub fn plugin_user_folders() -> Vec<String> {
    manager().registry().folders.iter().map(|p| p.to_string_lossy().into_owned()).collect()
}

pub fn plugin_set_user_folders(folders: Vec<String>) {
    manager().registry().folders = folders.into_iter().filter(|f| !f.is_empty()).map(PathBuf::from).collect();
    let _ = manager().save_registry();
}

/// Scans new and changed plug-ins (`all`: every one) in the background.
pub fn plugin_scan_start(all: bool) -> bool {
    if plugin_scan_state().running {
        return false;
    }
    let bundles = {
        let mut reg = manager().registry();
        reg.forget_missing();
        reg.due(all)
    };
    let progress = Arc::new(ScanProgress::default());
    *SCAN.lock().unwrap() = Some(progress.clone());
    crate::jobs::spawn("Scanning plug-ins", crate::jobs::Class::Io, move |ctx| {
        // However the scan ends (a panic too), it is over: the window
        // never waits on it for ever.
        struct Over(Arc<ScanProgress>);
        impl Drop for Over {
            fn drop(&mut self) {
                self.0.finished.store(true, Ordering::SeqCst);
            }
        }
        let over = Over(progress.clone());
        let m = manager();
        let exe = m.host_exe();
        let p = progress.clone();
        // The scan polls a stop flag of its own: Cancel in the Tasks view
        // is passed on to it.
        crate::jobs::watch_while(
            move || af2_vst3::registry::scan_into(m.registry_mutex(), &exe, bundles, &p),
            || {
                if ctx.cancelled() {
                    progress.stop.store(true, Ordering::SeqCst);
                }
                let (done, total) = (progress.done.load(Ordering::SeqCst), progress.total.load(Ordering::SeqCst));
                ctx.set_fraction(if total > 0 { done as f32 / total as f32 } else { -1.0 });
                if let Ok(c) = progress.current.lock() {
                    ctx.set_status(c.clone());
                }
            },
        );
        let _ = manager().save_registry();
        drop(over);
        Ok(())
    });
    true
}

pub fn plugin_scan_state() -> ScanState {
    let Some(p) = SCAN.lock().unwrap().clone() else { return ScanState::default() };
    let current = p.current.lock().map(|c| c.clone()).unwrap_or_default();
    ScanState {
        running: !p.finished.load(Ordering::SeqCst),
        done: p.done.load(Ordering::SeqCst) as u32,
        total: p.total.load(Ordering::SeqCst) as u32,
        current,
    }
}

pub fn plugin_scan_stop() {
    if let Some(p) = SCAN.lock().unwrap().as_ref() {
        p.stop.store(true, Ordering::SeqCst);
    }
}

/// A slot's running copy: its settings now (what the plug-in's window
/// changed) into the slot.
fn capture(slot: &mut EffectSlot) {
    if af2_core::plugin::is_native(&slot.effect) {
        crate::native::capture(slot);
        return;
    }
    if !is_plugin(&slot.effect) {
        return;
    }
    let mut d: PluginData = slot.plugin_data();
    let Some(inst) = manager().get(&d.inst) else { return };
    if !inst.running() {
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
    slot.set_plugin_data(&d);
}

/// Every plug-in slot of a session takes its running copy's settings.
pub(crate) fn capture_all(s: &mut Session) {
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

impl Editor {
    /// Opens a plug-in slot's own window: rack `kind`/`target` (as the
    /// rack calls), slot `slot`. False when it has none or isn't running.
    pub(crate) fn rack_open_plugin_window(&mut self, kind: u8, target: u64, slot: u32, title: &str) -> bool {
        let Some(s) = self.rack_slot(kind, target, slot) else { return false };
        // (A native plug-in has no window of the system's: its device panel.)
        if !is_plugin(&s.effect)
            || af2_core::plugin::is_native(&s.effect)
            || af2_appcore::fx::plugin_found(&s.effect).is_some_and(|f| !f.info.has_editor)
        {
            return false;
        }
        let rate = self.engine.as_ref().map_or(48_000, |e| e.rate);
        let Some(inst) = manager().live(&s, rate) else { return false };
        inst.open_editor(title, 0, s.bypass);
        true
    }

    /// A plug-in slot's controls for the generic window: from the running
    /// copy, else as scanned; values as running, else as saved, else the
    /// control's default (0..1).
    pub(crate) fn rack_plugin_params(&self, kind: u8, target: u64, slot: u32) -> Vec<PluginParam> {
        self.rack_plugin_face(kind, target, slot).params
    }

    /// Sets a plug-in control (0..1): to the running copy, and into the slot
    /// (kept with the session, one undo step).
    pub(crate) fn rack_plugin_set_param(&mut self, kind: u8, target: u64, slot: u32, id: u32, value: f64) -> bool {
        let Some(s) = self.rack_slot(kind, target, slot) else { return false };
        let mut d: PluginData = s.plugin_data();
        if af2_core::plugin::is_native(&s.effect) {
            self.native_set_param(&s, id, value.clamp(0.0, 1.0));
        } else if let Some(i) = manager().get(&d.inst).filter(|i| i.running()) {
            i.set_param(id, value.clamp(0.0, 1.0));
        }
        d.set_param(id, value.clamp(0.0, 1.0));
        let json = d.to_json();
        self.rack_set_slot_data(kind, target, slot, &json)
    }

    /// A MIDI track's instrument plug-in (`id` "" for the built-in synth).
    pub(crate) fn mt_set_instrument_plugin(&mut self, track: u64, id: &str) -> bool {
        let slot = (!id.is_empty()).then(|| af2_appcore::fx::new_slot(id));
        let ok = self
            .multi
            .project
            .as_mut()
            .is_some_and(|p| {
                p.edit_track(track, "Instrument", |t| {
                    // --- mixwin: a plug-in plays in place of a SoundFont
                    if slot.is_some() {
                        t.soundfont = None;
                    }
                    // --- end mixwin
                    t.instrument_plugin = slot
                })
            });
        self.mt_edited(ok)
    }

    pub(crate) fn mt_instrument_plugin(&self, track: u64) -> String {
        self.multi
            .project
            .as_ref()
            .and_then(|p| p.session.tracks.iter().find(|t| t.id == track))
            .and_then(|t| t.instrument_plugin.as_ref())
            .map(|s| s.effect.clone())
            .unwrap_or_default()
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn the_list_scans_nothing_missing_and_slots_name_their_plugin() {
        let dir = std::env::temp_dir().join(format!("af2qt-plug-{}", std::process::id()));
        std::fs::create_dir_all(&dir).unwrap();
        plugins_init(dir.to_str().unwrap());
        plugin_set_user_folders(vec![dir.join("none").to_string_lossy().into_owned()]);
        assert!(plugin_folders().iter().any(|f| f.ends_with("none")));
        assert_eq!(plugin_user_folders().len(), 1);
        // A plug-in that is not installed: a slot that says so, skipped by the mix.
        let slot = af2_appcore::fx::new_slot("vst3:0123456789ABCDEF0123456789ABCDEF");
        assert!(slot.plugin_data().inst.len() > 8);
        assert_eq!(af2_appcore::fx::name(&slot.effect), "VST3 plug-in (not installed)");
        assert!(af2_appcore::fx::is_live(&slot.effect));
        let mut e = crate::new_editor_for_tests();
        e.set_multitrack(true);
        let t = e.mt_add_midi_track();
        assert!(e.mt_set_instrument_plugin(t, &slot.effect));
        assert_eq!(e.mt_instrument_plugin(t), slot.effect);
        let mut s = e.multi.project.as_ref().unwrap().session.clone();
        capture_all(&mut s); // nothing running: unchanged
        assert_eq!(s, e.multi.project.as_ref().unwrap().session);
        let _ = std::fs::remove_dir_all(&dir);
    }

    #[test]
    fn a_missing_plugin_has_no_controls() {
        let mut e = crate::new_editor_for_tests();
        e.set_multitrack(true);
        let t = e.mt_tracks()[0].id;
        let i = e.rack_add(0, t, "vst3:0123456789ABCDEF0123456789ABCDEF");
        assert!(i >= 0);
        assert!(e.rack_plugin_params(0, t, i as u32).is_empty());
        assert!(e.rack_plugin_set_param(0, t, i as u32, 3, 0.25));
        let d = af2_core::plugin::PluginData::parse(Some(&e.rack_slot_data(0, t, i as u32)));
        assert_eq!(d.pairs(), vec![(3, 0.25)], "kept in the slot");
    }
}
