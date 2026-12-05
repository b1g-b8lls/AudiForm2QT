// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.
//! Keyboard shortcuts through the bridge (Edit > Keyboard Shortcuts,
//! src/dialogs/ShortcutsDialog): upstream's commands with their AudiForm 2
//! Default and Audition Style keys (its keymap.rs, in place), and the
//! presets the user saves, in upstream's file format. Keys go both ways as
//! Qt writes them (QKeySequence's portable text).

use std::path::Path;

use af2_appcore::keymap;

use crate::ffi::{KeyBinds, KeyCommand, KeyPreset};

pub fn keymap_commands() -> Vec<KeyCommand> {
    keymap::commands()
        .into_iter()
        .map(|c| KeyCommand {
            id: c.id,
            label: c.label.into(),
            group: c.group.into(),
            defaults: c.defaults,
            in_audition: c.audition.is_some(),
            audition: c.audition.unwrap_or_default(),
        })
        .collect()
}

pub fn keymap_audition_taken() -> Vec<String> {
    keymap::audition_taken()
}

pub fn keymap_user_presets(data: &str) -> Vec<String> {
    keymap::user_presets(Path::new(data))
}

pub fn keymap_read_preset(data: &str, name: &str) -> KeyPreset {
    match keymap::read_preset(Path::new(data), name) {
        Some(p) => KeyPreset {
            found: true,
            base: p.base,
            binds: p.keys.into_iter().map(|(id, keys)| KeyBinds { id, keys }).collect(),
        },
        None => KeyPreset { found: false, base: String::new(), binds: Vec::new() },
    }
}

pub fn keymap_write_preset(data: &str, name: &str, base: &str, binds: Vec<KeyBinds>) -> Result<(), String> {
    let p = keymap::Preset { base: base.to_string(), keys: binds.into_iter().map(|b| (b.id, b.keys)).collect() };
    keymap::write_preset(Path::new(data), name, &p).map_err(|e| e.to_string())
}

pub fn keymap_delete_preset(data: &str, name: &str) {
    keymap::delete_preset(Path::new(data), name);
}

/// Qt's text for a key as upstream writes it ("" when it has no name there).
pub fn keymap_upstream_text(qt: &str) -> String {
    keymap::from_qt(qt).unwrap_or_default()
}
