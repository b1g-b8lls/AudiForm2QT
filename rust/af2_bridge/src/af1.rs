// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.
// Adapted from AudiForm 2's app/src/af1_import.rs (what is read and where
// it goes; the plug-in scan merge), © The Audiform2 contributors,
// GPL-3.0-or-later.

//! Bringing settings and the VST3 plug-in scan over from Audiform 1. It
//! keeps its settings in `preferences.alprefs` and its plug-in scan in
//! `plugins.json`, in its data folder (`io.github.nwh212.audiform`). Both
//! are JSON; only values are read, and only those this app has a place
//! for: they come back as this app's settings keys for the Qt side.

use std::path::{Path, PathBuf};

use serde_json::Value;

use crate::ffi::Af1Found;

/// Where Audiform 1 keeps its data on this system, if it is there.
fn data_dir() -> Option<PathBuf> {
    const ID: &str = "io.github.nwh212.audiform";
    let mut roots = Vec::new();
    if let Some(a) = std::env::var_os("APPDATA") {
        roots.push(PathBuf::from(a));
    }
    if let Some(x) = std::env::var_os("XDG_DATA_HOME") {
        roots.push(PathBuf::from(x));
    }
    if let Some(h) = std::env::var_os("HOME") {
        roots.push(PathBuf::from(&h).join(".local/share"));
        roots.push(PathBuf::from(&h).join("Library/Application Support"));
    }
    roots.into_iter().map(|r| r.join(ID)).find(|d| d.is_dir())
}

fn prefs_in(dir: &Path) -> Option<Value> {
    std::fs::read_to_string(dir.join("preferences.alprefs"))
        .ok()
        .and_then(|s| serde_json::from_str::<Value>(s.trim_start_matches('\u{feff}')).ok())
        .and_then(|v| v.get("values").cloned())
        .filter(Value::is_object)
}

fn scan_in(dir: &Path) -> Option<Value> {
    std::fs::read_to_string(dir.join("plugins.json")).ok().and_then(|s| serde_json::from_str::<Value>(&s).ok())
}

/// Audiform 1's data here: its folder, whether it has settings, and how
/// many scanned plug-ins and folders.
pub fn af1_find() -> Af1Found {
    af1_find_in(data_dir().map(|d| d.to_string_lossy().into_owned()).unwrap_or_default().as_str())
}

pub fn af1_find_in(dir: &str) -> Af1Found {
    let d = Path::new(dir);
    if dir.is_empty() || !d.is_dir() {
        return Af1Found::default();
    }
    let prefs = prefs_in(d).is_some();
    let scan = scan_in(d);
    let plugins = scan.as_ref().map_or(0, |v| v["plugins"].as_array().map_or(0, Vec::len)) as u32;
    let folders = scan.as_ref().map_or(0, |v| v["folders"].as_array().map_or(0, Vec::len)) as u32;
    Af1Found { found: prefs || plugins + folders > 0, dir: dir.into(), settings: prefs, plugins, folders }
}

fn b(v: &Value) -> Option<bool> {
    v.as_bool()
}

fn u(v: &Value) -> Option<u64> {
    v.as_u64().or_else(|| v.as_f64().filter(|x| *x >= 0.0).map(|x| x as u64))
}

/// Audiform 1's settings as this app's: "prefs key\tvalue\tgroup" lines
/// (the group names what came over, for the report).
pub fn af1_settings(dir: &str) -> Vec<String> {
    let Some(v) = prefs_in(Path::new(dir)) else { return Vec::new() };
    let mut out = Vec::new();
    let mut put = |k: &str, val: String, group: &str| out.push(format!("{k}\t{val}\t{group}"));
    let a = &v["app.settings"];
    if let Some(x) = b(&a["autosave"]) {
        put("prefs/autosave", x.to_string(), "Autosave");
    }
    if let Some(x) = u(&a["autosaveMinutes"]) {
        put("prefs/autosaveMinutes", x.clamp(1, 60).to_string(), "Autosave");
    }
    // Backups are on by default here: only Audiform 1's "on" carries (as upstream 2.5).
    if b(&a["backups"]) == Some(true) {
        put("prefs/backups", "true".to_string(), "Backups");
    }
    if let Some(x) = u(&a["backupCount"]) {
        put("prefs/backupsKeep", x.clamp(1, 50).to_string(), "Backups");
    }
    match (b(&a["collectOnSave"]), a["copyMedia"].as_str()) {
        (Some(x), _) => put("prefs/copyOnSave", x.to_string(), "Session media"),
        (None, Some(s)) => put("prefs/copyOnSave", (s != "never" && s != "leave").to_string(), "Session media"),
        _ => {}
    }
    if let Some(s) = a["mediaFolder"].as_str().filter(|s| !s.trim().is_empty()) {
        put("prefs/mediaFolder", s.trim().to_string(), "Session media");
    }
    if let Some(s) = a["output"].as_str() {
        put("prefs/output", s.to_string(), "Audio devices");
    }
    if let Some(s) = a["waveInput"].as_str() {
        put("prefs/input", s.to_string(), "Audio devices");
    }
    if let Some(pair) = a["outputPair"].as_array() {
        if let (Some(l), Some(r)) = (pair.first().and_then(u), pair.get(1).and_then(u)) {
            put("prefs/left", l.to_string(), "Audio devices");
            put("prefs/right", r.to_string(), "Audio devices");
        }
    }
    if let Some(x) = b(&a["soloExclusive"]) {
        put("prefs/exclusiveSolo", x.to_string(), "Exclusive solo");
    }
    let e = &v["editor.settings"];
    if let Some(x) = b(&e["followPlayhead"]) {
        put("prefs/followPlayhead", x.to_string(), "Follow playhead");
    }
    if let Some(s) = e["timeFormat"].as_str() {
        let f = match s {
            "seconds" | "decimal" => 1,
            "bars" => 2,
            "samples" => 3,
            "smpte" | "timecode" => 4,
            _ => 0,
        };
        put("prefs/timeFormat", f.to_string(), "Time display");
    }
    out
}

/// Merges Audiform 1's plug-in scan into the plug-in list: [plug-ins
/// added, folders added].
pub fn af1_import_plugins(dir: &str) -> Result<Vec<u32>, String> {
    let v = scan_in(Path::new(dir)).ok_or("Audiform 1's plug-in scan could not be read.")?;
    let mgr = af2_vst3::manager();
    let (added, folders) = {
        let mut reg = mgr.registry();
        merge(&mut reg, &v)
    };
    mgr.save_registry()?;
    Ok(vec![added as u32, folders as u32])
}

fn merge(reg: &mut af2_vst3::registry::Registry, v: &Value) -> (usize, usize) {
    use af2_vst3::registry::{Failed, Found};
    let mut added = 0;
    for p in v["plugins"].as_array().into_iter().flatten() {
        let Ok(found) = serde_json::from_value::<Found>(p.clone()) else { continue };
        if !reg.plugins.iter().any(|x| x.info.cid == found.info.cid && x.bundle == found.bundle) {
            reg.plugins.push(found);
            added += 1;
        }
    }
    let mut folders = 0;
    for f in v["folders"].as_array().into_iter().flatten() {
        if let Some(s) = f.as_str() {
            let p = PathBuf::from(s);
            if !reg.folders.contains(&p) {
                reg.folders.push(p);
                folders += 1;
            }
        }
    }
    for f in v["skipped"].as_array().into_iter().flatten() {
        if let Some(s) = f.as_str() {
            let p = PathBuf::from(s);
            if !reg.skipped.contains(&p) {
                reg.skipped.push(p);
            }
        }
    }
    for f in v["failed"].as_array().into_iter().flatten() {
        if let Ok(x) = serde_json::from_value::<Failed>(f.clone()) {
            if !reg.failed.iter().any(|y| y.bundle == x.bundle) {
                reg.failed.push(x);
            }
        }
    }
    if let Some(m) = v["stamps"].as_object() {
        for (k, s) in m {
            if let Some(s) = s.as_u64() {
                reg.stamps.entry(PathBuf::from(k)).or_insert(s);
            }
        }
    }
    for m in v["separate_makers"].as_array().into_iter().flatten() {
        if let Some(s) = m.as_str() {
            let s = s.to_lowercase();
            if !reg.separate_makers.contains(&s) {
                reg.separate_makers.push(s);
            }
        }
    }
    reg.dedupe();
    (added, folders)
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn settings_and_the_scan_come_over() {
        let d = std::env::temp_dir().join(format!("af2qt-af1-{}", std::process::id()));
        std::fs::create_dir_all(&d).unwrap();
        assert!(!af1_find_in(d.to_str().unwrap()).found);
        std::fs::write(
            d.join("preferences.alprefs"),
            "\u{feff}{\"values\":{\"app.settings\":{\"autosave\":false,\"autosaveMinutes\":5,\"backupCount\":3,\"soloExclusive\":true,\"outputPair\":[2,3]},\"editor.settings\":{\"timeFormat\":\"bars\",\"followPlayhead\":false}}}",
        )
        .unwrap();
        std::fs::write(d.join("plugins.json"), r#"{"plugins":[],"folders":["/opt/vst3"]}"#).unwrap();
        let f = af1_find_in(d.to_str().unwrap());
        assert!(f.found && f.settings);
        assert_eq!(f.folders, 1);
        let s = af1_settings(d.to_str().unwrap());
        for want in ["prefs/autosave\tfalse", "prefs/autosaveMinutes\t5", "prefs/backupsKeep\t3", "prefs/exclusiveSolo\ttrue",
                     "prefs/left\t2", "prefs/right\t3", "prefs/timeFormat\t2", "prefs/followPlayhead\tfalse"] {
            assert!(s.iter().any(|l| l.starts_with(want)), "{want} in {s:?}");
        }
        let mut reg = af2_vst3::registry::Registry::default();
        let v: Value = serde_json::from_str(r#"{"plugins":[],"folders":["/opt/vst3"]}"#).unwrap();
        assert_eq!(merge(&mut reg, &v), (0, 1));
        assert_eq!(merge(&mut reg, &v), (0, 0), "once");
        let _ = std::fs::remove_dir_all(&d);
    }
}
