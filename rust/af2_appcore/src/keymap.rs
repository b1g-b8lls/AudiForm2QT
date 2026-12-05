// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.
// Adapted from AudiForm 2's app/src/keymap.rs (the Keymap's presets and
// their files), © The Audiform2 contributors, GPL-3.0-or-later. The
// commands themselves (labels, groups, default and Audition Style keys)
// are upstream's own, compiled in place (af2_upstream_app::keymap).

//! The keyboard shortcuts' data for Edit > Keyboard Shortcuts: upstream's
//! commands with their keys written as Qt writes them, and the presets the
//! user saves (`<data>/keymaps/<name>.json`, upstream's file format, so a
//! preset moves between AudiForm 2 and this program). Commands of this
//! program's own (menu items upstream has no command for) are kept in the
//! same files under ids of their own; upstream skips ids it doesn't know.

use std::collections::BTreeMap;
use std::path::{Path, PathBuf};

use af2_upstream_app::egui_key::Key;
use af2_upstream_app::keymap::{Binding, Cmd, KeySet};
use serde::{Deserialize, Serialize};

/// One of upstream's commands, its keys as Qt writes them ("Ctrl+Shift+Z").
#[derive(Debug, Clone, PartialEq)]
pub struct Command {
    /// Upstream's name for it ("Save", "ZoomIn"), as in its keymap files.
    pub id: String,
    pub label: &'static str,
    pub group: &'static str,
    /// AudiForm 2 Default's keys.
    pub defaults: Vec<String>,
    /// Audition Style's keys (None: Audition has no such command).
    pub audition: Option<Vec<String>>,
}

/// Every upstream command, in its order.
pub fn commands() -> Vec<Command> {
    let qt = |v: Vec<Binding>| v.iter().filter_map(|b| to_qt(&b.to_string())).collect::<Vec<_>>();
    Cmd::ALL
        .iter()
        .map(|&c| Command {
            id: format!("{c:?}"),
            label: c.label(),
            group: c.group(),
            defaults: qt(KeySet::AudiForm.keys(c)),
            audition: c.audition().map(qt),
        })
        .collect()
}

/// Every key Audition Style gives some command, as Qt writes them: a
/// command Audition lacks keeps its own keys only where Audition leaves
/// them free (as upstream's KeySet::Audition).
pub fn audition_taken() -> Vec<String> {
    Cmd::ALL
        .iter()
        .filter_map(|c| c.audition())
        .flatten()
        .filter_map(|b| to_qt(&b.to_string()))
        .collect()
}

/// Built-in preset names, as upstream's preset list shows them.
pub const AUDIFORM: &str = "AudiForm 2 Default";
pub const AUDITION: &str = "Audition Style";

/// Upstream's key names that Qt spells otherwise (and back).
const NAMES: [(&str, &str); 21] = [
    ("Escape", "Esc"),
    ("Delete", "Del"),
    ("Enter", "Return"),
    ("Insert", "Ins"),
    ("PageUp", "PgUp"),
    ("PageDown", "PgDown"),
    ("Colon", ":"),
    ("Comma", ","),
    ("Minus", "-"),
    ("Period", "."),
    ("Plus", "+"),
    ("Equals", "="),
    ("Semicolon", ";"),
    ("Backslash", "\\"),
    ("Slash", "/"),
    ("Pipe", "|"),
    ("Questionmark", "?"),
    ("OpenBracket", "["),
    ("CloseBracket", "]"),
    ("Backtick", "`"),
    ("Quote", "'"),
];

/// Splits "Ctrl+Shift+Z" (or "Ctrl++") into its modifiers and key.
fn split(s: &str) -> Option<(bool, bool, bool, &str)> {
    let s = s.trim();
    if s.is_empty() {
        return None;
    }
    let (mut ctrl, mut alt, mut shift) = (false, false, false);
    let mut rest = s;
    // The key is what's left after the last modifier; a lone "+" is the key.
    while let Some(i) = rest.find('+').filter(|&i| i > 0) {
        match rest[..i].trim().to_ascii_lowercase().as_str() {
            "ctrl" | "cmd" | "command" | "control" => ctrl = true,
            "alt" | "option" => alt = true,
            "shift" => shift = true,
            _ => break,
        }
        rest = &rest[i + 1..];
    }
    let key = rest.trim();
    (!key.is_empty()).then_some((ctrl, alt, shift, key))
}

fn join(ctrl: bool, alt: bool, shift: bool, key: &str) -> String {
    let mut s = String::new();
    if ctrl {
        s.push_str("Ctrl+");
    }
    if alt {
        s.push_str("Alt+");
    }
    if shift {
        s.push_str("Shift+");
    }
    s.push_str(key);
    s
}

/// Upstream's text for a key ("Ctrl+Shift+Delete", "Alt+Equals") as Qt
/// writes it ("Ctrl+Shift+Del", "Alt+="); None when it isn't a key.
pub fn to_qt(up: &str) -> Option<String> {
    let b = Binding::parse(up)?;
    let name = b.key.name();
    let key = NAMES.iter().find(|(u, _)| *u == name).map_or(name, |(_, q)| q);
    Some(join(b.ctrl, b.alt, b.shift, key))
}

/// Qt's text for a key (QKeySequence's portable text) as upstream writes
/// it; None for a key upstream has no name for.
pub fn from_qt(qt: &str) -> Option<String> {
    let (ctrl, alt, shift, key) = split(qt)?;
    let name = NAMES.iter().find(|(_, q)| q.eq_ignore_ascii_case(key)).map_or(key, |(u, _)| u);
    let key = Key::from_name(name)?;
    Some(Binding { ctrl, shift, alt, key }.to_string())
}

/// A preset as its file holds it: the built-in set it started from
/// ("AudiForm" or "Audition") and each command's keys (Qt's text).
#[derive(Debug, Clone, Default, PartialEq)]
pub struct Preset {
    pub base: String,
    pub keys: BTreeMap<String, Vec<String>>,
}

/// Upstream's keymap file.
#[derive(Serialize, Deserialize)]
struct SavedFile {
    #[serde(default)]
    preset: String,
    #[serde(default)]
    base: String,
    keys: BTreeMap<String, Vec<String>>,
}

/// The folder of the presets the user saved.
pub fn presets_dir(data: &Path) -> PathBuf {
    data.join("keymaps")
}

fn preset_file(data: &Path, name: &str) -> PathBuf {
    let safe: String = name
        .chars()
        .map(|c| if r#"<>:"/\|?*"#.contains(c) || c.is_control() { '_' } else { c })
        .collect();
    presets_dir(data).join(format!("{}.json", safe.trim()))
}

/// The presets the user saved, by name (case ignored in the order).
pub fn user_presets(data: &Path) -> Vec<String> {
    let mut v: Vec<String> = std::fs::read_dir(presets_dir(data))
        .into_iter()
        .flatten()
        .flatten()
        .filter_map(|e| {
            let p = e.path();
            (p.extension()? == "json").then(|| p.file_stem()?.to_str().map(String::from))?
        })
        .collect();
    v.sort_by_key(|s| s.to_lowercase());
    v
}

/// Preset `name` as saved (None when there is no such file, or it can't
/// be read). Keys upstream's file names in its own spelling come back in
/// Qt's.
pub fn read_preset(data: &Path, name: &str) -> Option<Preset> {
    let text = std::fs::read_to_string(preset_file(data, name)).ok()?;
    parse(&text)
}

/// A keymap file's text as a preset (upstream's format, or its first
/// versions': only the keys).
pub fn parse(text: &str) -> Option<Preset> {
    let (base, raw) = match serde_json::from_str::<SavedFile>(text) {
        Ok(f) => (f.base, f.keys),
        Err(_) => (String::new(), serde_json::from_str::<BTreeMap<String, Vec<String>>>(text).ok()?),
    };
    let keys = raw.into_iter().map(|(id, v)| (id, v.iter().filter_map(|k| to_qt(k)).collect())).collect();
    Some(Preset { base: if base == "Audition" { base } else { "AudiForm".into() }, keys })
}

/// Saves the keys as preset `name`, in upstream's format.
pub fn write_preset(data: &Path, name: &str, p: &Preset) -> std::io::Result<()> {
    let name = name.trim();
    let file = SavedFile {
        preset: name.to_string(),
        base: if p.base == "Audition" { "Audition".into() } else { "AudiForm".into() },
        keys: p
            .keys
            .iter()
            .map(|(id, v)| (id.clone(), v.iter().filter_map(|k| from_qt(k)).collect()))
            .collect(),
    };
    std::fs::create_dir_all(presets_dir(data))?;
    std::fs::write(preset_file(data, name), serde_json::to_string_pretty(&file).unwrap_or_default())
}

/// Deletes a saved preset (never a built-in one).
pub fn delete_preset(data: &Path, name: &str) {
    if name == AUDIFORM || name == AUDITION {
        return;
    }
    let _ = std::fs::remove_file(preset_file(data, name));
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn keys_cross_between_spellings() {
        for (up, qt) in [
            ("Ctrl+Shift+Delete", "Ctrl+Shift+Del"),
            ("Alt+Equals", "Alt+="),
            ("Pipe", "|"),
            ("Ctrl+Alt+Left", "Ctrl+Alt+Left"),
            ("Shift+Space", "Shift+Space"),
            ("Plus", "+"),
            ("Ctrl+1", "Ctrl+1"),
            ("F9", "F9"),
        ] {
            assert_eq!(to_qt(up).as_deref(), Some(qt), "{up}");
            assert_eq!(from_qt(qt).as_deref(), Some(up), "{qt}");
        }
        // Qt's own order and Ctrl++.
        assert_eq!(from_qt("Ctrl+Alt+Shift+S").as_deref(), Some("Ctrl+Alt+Shift+S"));
        assert_eq!(from_qt("Ctrl++").as_deref(), Some("Ctrl+Plus"));
        assert_eq!(from_qt("Meta+Ctrl+X"), None);
        assert_eq!(from_qt(""), None);
    }

    #[test]
    fn upstreams_commands_come_through_with_both_sets() {
        let all = commands();
        assert!(all.len() > 100);
        let save = all.iter().find(|c| c.id == "Save").unwrap();
        assert_eq!(save.label, "Save");
        assert_eq!(save.defaults, vec!["Ctrl+S".to_string()]);
        let new = all.iter().find(|c| c.id == "NewFile").unwrap();
        assert_eq!(new.audition.as_deref(), Some(&["Ctrl+Shift+N".to_string()][..]));
        assert!(audition_taken().contains(&"Ctrl+N".to_string()));
        // Every key reads back as upstream writes it.
        for c in &all {
            for k in c.defaults.iter().chain(c.audition.iter().flatten()) {
                assert!(from_qt(k).is_some(), "{} {k}", c.id);
            }
        }
    }

    #[test]
    fn presets_save_read_and_delete() {
        let dir = std::env::temp_dir().join(format!("af2qt-keymaps-{}", std::process::id()));
        let _ = std::fs::remove_dir_all(&dir);
        let mut p = Preset { base: "Audition".into(), ..Default::default() };
        p.keys.insert("Save".into(), vec!["Ctrl+S".into(), "F12".into()]);
        p.keys.insert("qt:Multitrack/Add Track".into(), vec!["Ctrl+Shift+T".into()]);
        write_preset(&dir, "Mine: one", &p).unwrap();
        assert_eq!(user_presets(&dir), vec!["Mine_ one".to_string()]);
        // Upstream's spelling in the file.
        let text = std::fs::read_to_string(presets_dir(&dir).join("Mine_ one.json")).unwrap();
        assert!(text.contains("\"Audition\"") && text.contains("Ctrl+S"));
        assert_eq!(read_preset(&dir, "Mine: one"), Some(p));
        delete_preset(&dir, "Mine: one");
        assert!(user_presets(&dir).is_empty());
        // The first files held only the keys.
        let old = parse(r#"{"Undo": ["Ctrl+Z"], "ZoomFull": ["Pipe"]}"#).unwrap();
        assert_eq!(old.base, "AudiForm");
        assert_eq!(old.keys["ZoomFull"], vec!["|".to_string()]);
        let _ = std::fs::remove_dir_all(&dir);
    }
}
