// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.
// Adapted from AudiForm 2's app/src/sessions.rs (Session Properties) and
// app/src/state.rs (a theme's own hues), © The Audiform2 contributors,
// GPL-3.0-or-later.

//! File > Session Properties (the session's name and sample rate as one
//! undoable step, and what it holds), and View > Theme Colors (a user's
//! own hues for a theme, kept per theme in `<data>/hues`).

use std::collections::HashSet;
use std::path::{Path, PathBuf};

use af2_appcore::theme::Hues;
use af2_core::MediaId;

use crate::ffi::SessionProps;
use crate::Editor;

impl Editor {
    /// What the Session Properties window shows.
    pub(crate) fn mt_props(&self) -> SessionProps {
        let Some(p) = self.multi.project.as_ref() else { return SessionProps::default() };
        let s = &p.session;
        let used: HashSet<MediaId> = s.tracks.iter().flat_map(|t| t.clips.iter().map(|c| c.media)).collect();
        SessionProps {
            name: s.name.clone(),
            rate: s.rate,
            bit_depth: s.bit_depth,
            tracks: s.tracks.len() as u32,
            clips: s.tracks.iter().map(|t| (t.clips.len() + t.midi.len()) as u32).sum(),
            files: used.len() as u32,
            markers: s.markers.len() as u32,
            length: s.duration(),
        }
    }

    /// Session Properties' OK: name and sample rate, one undo step
    /// (upstream's apply_props). An empty name keeps the old one.
    pub(crate) fn mt_apply_props(&mut self, name: &str, rate: u32) -> bool {
        let Some(p) = self.multi.project.as_mut() else { return false };
        let name = name.trim();
        let rate = rate.max(8_000);
        if (name.is_empty() || name == p.session.name) && rate == p.session.rate {
            return false;
        }
        let ok = p.edit("Session Properties", |s| {
            if !name.is_empty() {
                s.name = name.to_string();
            }
            s.rate = rate;
        });
        self.mt_edited(ok)
    }

    /// Counts the session as changed (Session Properties switched how it
    /// keeps its audio: it moves at the next save).
    pub(crate) fn mt_mark_dirty(&mut self) {
        if let Some(p) = self.multi.project.as_mut() {
            p.dirty = true;
        }
    }
}

fn hues_path(data: &str, theme: &str) -> PathBuf {
    let safe: String = theme.chars().map(|c| if c.is_alphanumeric() { c } else { '_' }).collect();
    Path::new(data).join("hues").join(format!("{safe}.json"))
}

/// The user's saved hues for theme `name` (upstream's load_hues).
pub fn load_hues(data: &str, name: &str) -> Option<Hues> {
    serde_json::from_str(&std::fs::read_to_string(hues_path(data, name)).ok()?).ok()
}

/// Theme `name`'s hues: [main light, second light, base tint, saved (1)
/// or the theme's own (0)]. Empty when there is no such theme.
pub fn theme_hues(data: &str, name: &str) -> Vec<f32> {
    if let Some(h) = load_hues(data, name) {
        return vec![h.primary, h.secondary, h.surface, 1.0];
    }
    match crate::themes::find_plain(data, name) {
        Some(t) => {
            let h = t.hues();
            vec![h.primary, h.secondary, h.surface, 0.0]
        }
        None => Vec::new(),
    }
}

/// Saves hues [main, second, base] for theme `name`; an empty slice goes
/// back to the theme's own colours.
pub fn theme_set_hues(data: &str, name: &str, hues: &[f32]) -> bool {
    let p = hues_path(data, name);
    if hues.len() < 3 {
        return std::fs::remove_file(&p).is_ok() || !p.exists();
    }
    let h = Hues { primary: hues[0].rem_euclid(360.0), secondary: hues[1].rem_euclid(360.0), surface: hues[2].rem_euclid(360.0) };
    let _ = std::fs::create_dir_all(p.parent().unwrap_or(&p));
    std::fs::write(&p, serde_json::to_string(&h).unwrap_or_default()).is_ok()
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn hues_are_kept_per_theme_and_go_back() {
        let dir = std::env::temp_dir().join(format!("af2-hues-{}", std::process::id()));
        let data = dir.to_string_lossy().to_string();
        let own = theme_hues(&data, "Zero Point");
        assert_eq!(own.len(), 4);
        assert_eq!(own[3], 0.0, "the theme's own until changed");
        assert!(theme_set_hues(&data, "Zero Point", &[10.0, 370.0, 200.0]));
        assert_eq!(theme_hues(&data, "Zero Point"), vec![10.0, 10.0, 200.0, 1.0]);
        assert!(theme_set_hues(&data, "Zero Point", &[]));
        assert_eq!(theme_hues(&data, "Zero Point")[3], 0.0);
        let _ = std::fs::remove_dir_all(dir);
    }
}
