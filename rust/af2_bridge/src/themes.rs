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

/// Theme `name` as made (a live one blended for the sky now, live.rs).
pub(crate) fn find_plain(data: &str, name: &str) -> Option<Theme> {
    let all = load_all(&user_dir(Path::new(data)));
    let t = all.iter().find(|t| t.name == name)?.clone();
    Some(crate::live::as_shown(t, &all))
}

/// Theme `name` as shown: in the user's own hues for it, when saved
/// (View > Theme Colors). The System theme keeps the desktop's.
fn find(data: &str, name: &str) -> Option<Theme> {
    let t = find_plain(data, name)?;
    if is_system(&t) {
        return Some(t);
    }
    Some(match crate::props::load_hues(data, name) {
        Some(h) => t.with_hues(&h),
        None => t,
    })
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
        icon_data: icon_file(data, &t),
        motion: t.motion,
        reactive: t.reactive,
        glow: t.glow,
    }
}

/// Theme `name` whole, as its theme file's JSON ("" for none).
pub fn theme_json(data: &str, name: &str) -> String {
    let Some(t) = find(data, name) else { return String::new() };
    let Ok(mut v) = serde_json::to_value(&t) else { return String::new() };
    // A live theme's blend (never saved, so not in the file's fields):
    // how far into its night it is, for its pictures' cross-fade.
    if let (true, Some(o)) = (t.live_blended, v.as_object_mut()) {
        o.insert("live_mix".into(), serde_json::json!(t.live_mix));
    }
    serde_json::to_string(&v).unwrap_or_default()
}

/// A theme file's own icon, as upstream's app_icon `theme_file_icon` and
/// pictures `theme_file` find it: a plain file name with a picture
/// extension, carried in the theme file's `"assets"` (a `data:` URI or
/// plain base64) or a file beside it in the themes folder.
fn icon_file(data: &str, t: &Theme) -> Vec<u8> {
    let name = t.icon.as_str();
    let lower = name.to_ascii_lowercase();
    let plain = !name.is_empty()
        && !name.contains(['/', '\\', ':'])
        && !name.starts_with('.')
        && [".png", ".jpg", ".jpeg", ".webp"].iter().any(|e| lower.ends_with(e));
    if !plain {
        return Vec::new();
    }
    let dir = user_dir(Path::new(data));
    // Carried in the theme's own file.
    if let Ok(rd) = std::fs::read_dir(&dir) {
        for p in rd.flatten().map(|e| e.path()) {
            if !p.extension().is_some_and(|e| e == "af2theme" || e == "af27theme") {
                continue;
            }
            let Some(v) = std::fs::read_to_string(&p).ok().and_then(|s| serde_json::from_str::<serde_json::Value>(&s).ok())
            else {
                continue;
            };
            if v.get("name").and_then(|n| n.as_str()) != Some(t.name.as_str()) {
                continue;
            }
            if let Some(text) = v.get("assets").and_then(|a| a.get(name)).and_then(|x| x.as_str()) {
                let b64 = text.split_once(";base64,").map_or(text, |(_, d)| d);
                if let Some(bytes) = af2_vst3::protocol::base64_decode(b64.trim()) {
                    return bytes;
                }
            }
        }
    }
    // Beside it in the themes folder.
    std::fs::read(dir.join(name)).unwrap_or_default()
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
