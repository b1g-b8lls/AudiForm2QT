// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.

//! Themes through the bridge: the list (built-in and the user's own
//! `.af2theme` files in `<data>/themes`, grouped as upstream lists them),
//! a theme's colours for Qt's palette and the views, saving the current
//! one as a file to start from, and importing a file.

use std::path::Path;

use af2_appcore::theme::{grouped, is_system, load_all, user_dir, Rgb, Theme};

use crate::ffi::{ThemeColors, ThemeEntry};

fn rgb(c: Rgb) -> u32 {
    (c[0] as u32) << 16 | (c[1] as u32) << 8 | c[2] as u32
}

fn find(data: &str, name: &str) -> Option<Theme> {
    load_all(&user_dir(Path::new(data))).into_iter().find(|t| t.name == name)
}

/// Every theme, in upstream's groups ("" for the first, unheaded group).
pub fn theme_list(data: &str) -> Vec<ThemeEntry> {
    let themes = load_all(&user_dir(Path::new(data)));
    let mut out = Vec::new();
    for (head, idx) in grouped(&themes) {
        for i in idx {
            let t = &themes[i];
            if t.hidden {
                continue;
            }
            out.push(ThemeEntry { name: t.name.clone(), author: t.author.clone(), group: head.unwrap_or("").to_string() });
        }
    }
    out
}

/// Theme `name`'s colours (found false when there is none of that name);
/// the spectral display takes its spectrum from now on.
pub fn theme_apply(data: &str, name: &str) -> ThemeColors {
    let Some(t) = find(data, name) else { return ThemeColors::default() };
    af2_appcore::spectral::set_stops(if is_system(&t) { Vec::new() } else { t.spectrum.clone() });
    ThemeColors {
        found: true,
        system: is_system(&t),
        dark: t.dark,
        background: rgb(t.background),
        panel: rgb(t.panel),
        panel_raised: rgb(t.panel_raised),
        border: rgb(t.border),
        text: rgb(t.text),
        text_dim: rgb(t.text_dim),
        accent: rgb(t.accent),
        accent_alt: rgb(t.accent_alt),
        wave_peak: rgb(t.wave_peak),
        wave_centre: rgb(t.wave_centre),
        wave_background: rgb(t.wave_background),
        grid: rgb(t.grid),
        selection: rgb(t.selection),
        selection_alpha: t.selection_alpha,
        playhead: rgb(t.playhead),
        marker: rgb(t.marker),
        spectrum: t.spectrum.iter().copied().map(rgb).collect(),
        meter_low: rgb(t.meter_low),
        meter_mid: rgb(t.meter_mid),
        meter_high: rgb(t.meter_high),
        track_colors: t.track_colors.iter().copied().map(rgb).collect(),
        font_scale: t.font_scale,
        icon: t.icon.clone(),
    }
}

/// Writes theme `name` as `<data>/themes/<as_name>.af2theme` under that
/// name, to edit as a start; its path.
pub fn theme_save_as(data: &str, name: &str, as_name: &str) -> Result<String, String> {
    let mut t = find(data, name).ok_or_else(|| format!("There is no theme called {name}."))?;
    let as_name = as_name.trim();
    if as_name.is_empty() {
        return Err("The theme needs a name.".into());
    }
    t.name = as_name.to_string();
    t.author = "You".into();
    t.hidden = false;
    t.unlock.clear();
    let dir = user_dir(Path::new(data));
    std::fs::create_dir_all(&dir).map_err(|e| e.to_string())?;
    let file: String = as_name.chars().map(|c| if c.is_alphanumeric() || c == ' ' || c == '-' { c } else { '_' }).collect();
    let path = dir.join(format!("{file}.af2theme"));
    let json = serde_json::to_string_pretty(&t).map_err(|e| e.to_string())?;
    std::fs::write(&path, json).map_err(|e| format!("Could not write {}: {e}", path.display()))?;
    Ok(path.to_string_lossy().into_owned())
}

/// Copies a theme file into the themes folder; the theme's name.
pub fn theme_import(data: &str, path: &str) -> Result<String, String> {
    let text = std::fs::read_to_string(path).map_err(|e| format!("Could not read {path}: {e}"))?;
    let t: Theme = serde_json::from_str(&text).map_err(|e| format!("Not a theme file: {e}"))?;
    if t.name.trim().is_empty() {
        return Err("The theme file has no name.".into());
    }
    let dir = user_dir(Path::new(data));
    std::fs::create_dir_all(&dir).map_err(|e| e.to_string())?;
    let file = Path::new(path).file_name().map(|f| f.to_owned()).unwrap_or_else(|| "theme.af2theme".into());
    let to = dir.join(Path::new(&file).with_extension("af2theme"));
    std::fs::write(&to, text).map_err(|e| e.to_string())?;
    Ok(t.name)
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn list_apply_save_and_import() {
        let dir = std::env::temp_dir().join(format!("af2qt-th-{}", std::process::id()));
        let data = dir.to_str().unwrap();
        let list = theme_list(data);
        assert_eq!(list[0].name, "Zero Point");
        assert_eq!(list[0].group, "");
        assert!(list.iter().any(|t| t.name == "System"));
        let c = theme_apply(data, "Studio Lite");
        assert!(c.found && !c.system && c.spectrum.len() >= 2);
        assert!(theme_apply(data, "System").system);
        assert!(!theme_apply(data, "No Such").found);
        let path = theme_save_as(data, "Studio Lite", "My Lite").unwrap();
        assert!(theme_list(data).iter().any(|t| t.name == "My Lite" && t.group == "Your Themes"));
        std::fs::rename(&path, dir.join("x.json")).unwrap();
        assert_eq!(theme_import(data, dir.join("x.json").to_str().unwrap()).unwrap(), "My Lite");
        assert!(theme_import(data, "/nonexistent").is_err());
        af2_appcore::spectral::set_stops(Vec::new());
        let _ = std::fs::remove_dir_all(&dir);
    }
}
