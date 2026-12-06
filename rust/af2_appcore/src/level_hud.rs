// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.
// Adapted from AudiForm 2's app/src/level_hud.rs, © The Audiform2
// contributors, GPL-3.0-or-later.

//! The heads-up level knob over the Waveform editor: what it keeps
//! between runs, and the level change it applies. Turning the knob
//! dials a level in (drawn on the waveform, nothing processed); on
//! release it applies to the time selection, or the whole file, as one
//! undo step ("Amplify +3.0 dB"), letting it clip as Amplify does. The
//! panel itself is drawn by the Qt side (src/views/LevelHud).

use serde::{Deserialize, Serialize};

use af2_upstream_app::i18n::{fill, tr};
use af2_upstream_app::state::data_dir;

use crate::Doc;

/// The knob's travel, in dB.
pub const MIN_DB: f64 = -40.0;
pub const MAX_DB: f64 = 40.0;
/// Smaller than this is no change.
pub const NOTHING: f64 = 0.05;

/// What is kept between runs (upstream's level_hud.json).
#[derive(Debug, Clone, Copy, PartialEq, Serialize, Deserialize)]
#[serde(default)]
pub struct HudPrefs {
    /// View › Show HUD.
    pub shown: bool,
    /// Pinned: stays up when the pointer leaves the waveform. On unless
    /// it was turned off (a level_hud.json without it reads as pinned).
    #[serde(default = "pinned_by_default")]
    pub pinned: bool,
    /// Moved by its grip from the top centre of the waveform (points).
    pub offset: [f32; 2],
}

impl Default for HudPrefs {
    fn default() -> Self {
        HudPrefs {
            shown: true,
            pinned: true,
            offset: [0.0, 0.0],
        }
    }
}

fn pinned_by_default() -> bool {
    true
}

impl HudPrefs {
    fn path() -> std::path::PathBuf {
        data_dir().join("level_hud.json")
    }

    pub fn load() -> HudPrefs {
        std::fs::read_to_string(Self::path())
            .ok()
            .and_then(|s| serde_json::from_str(&s).ok())
            .unwrap_or_default()
    }

    pub fn save(&self) {
        let _ = std::fs::create_dir_all(data_dir());
        if let Ok(s) = serde_json::to_string_pretty(self) {
            let _ = std::fs::write(Self::path(), s);
        }
    }
}

pub fn db_gain(db: f64) -> f32 {
    10f64.powf(db / 20.0) as f32
}

/// "+3.0 dB", "-1.5 dB", "+0 dB".
pub fn readout(db: f64) -> String {
    if db.abs() < NOTHING {
        "+0 dB".into()
    } else {
        format!("{db:+.1} dB")
    }
}

/// The undo name of a level change, in the interface's language.
pub fn label(db: f64) -> String {
    fill(tr("Amplify {0} dB"), &[&format!("{db:+.1}")])
}

/// Changes the level of the channels switched on, over the selection (or
/// the whole file; a spectral selection's sounds only while it shows),
/// by `db`, as one undo step. Lets it clip, as Amplify does. True when
/// the audio changed.
pub fn apply(doc: &mut Doc, db: f64) -> bool {
    if db.abs() < NOTHING || !db.is_finite() {
        return false;
    }
    let r = doc.fx_target();
    if r.is_empty() {
        return false;
    }
    let g = db_gain(db);
    if doc.spectral_area().is_some() {
        // A spectral selection: only the sounds it covers.
        let mut seg = doc.buf().slice(r);
        for ch in &mut seg.channels {
            for x in ch.iter_mut() {
                *x *= g;
            }
        }
        let Some(b) = doc.fx_merge(r, &seg) else {
            return false;
        };
        doc.set_buffer_on(&label(db), b);
        return true;
    }
    let mut b = (**doc.buf()).clone();
    for ch in doc.chans.on() {
        if let Some(data) = b.channels.get_mut(ch) {
            let end = r.end.min(data.len());
            for x in &mut data[r.start.min(end)..end] {
                *x *= g;
            }
        }
    }
    doc.set_buffer_on(&label(db), b);
    true
}

/// The loudest sample (linear) of what the HUD changes, from the peaks.
pub fn peak(doc: &Doc) -> f32 {
    let r = doc.fx_target();
    let mut p = 0.0f32;
    for ch in doc.chans.on() {
        let (lo, hi) = doc.min_max(ch, r.start, r.end);
        if lo <= hi {
            p = p.max(lo.abs()).max(hi.abs());
        }
    }
    p
}

/// Whether `db` would take the loudest sample over 0 dBFS.
pub fn would_clip(doc: &Doc, db: f64) -> bool {
    db.abs() >= 1e-9 && peak(doc) * db_gain(db) > 1.0
}

#[cfg(test)]
mod tests {
    use super::*;
    use af2_core::AudioBuffer;

    fn file() -> Doc {
        let mut b = AudioBuffer::new(48_000, 2, 48_000);
        for ch in &mut b.channels {
            ch.fill(0.25);
        }
        let mut d = Doc::new(None, b);
        d.spectral = false;
        d
    }

    fn db_of(x: f32) -> f64 {
        20.0 * (x as f64 / 0.25).log10()
    }

    #[test]
    fn setting_the_level_changes_the_selection_by_that_much_as_one_step() {
        let mut d = file();
        d.set_selection(0.25, 0.5);
        assert!(apply(&mut d, 6.0));
        for ch in 0..2 {
            let c = &d.buf().channels[ch];
            assert!((db_of(c[13_000]) - 6.0).abs() < 1e-4);
            assert!((db_of(c[23_999]) - 6.0).abs() < 1e-4);
            assert_eq!(c[11_999], 0.25);
            assert_eq!(c[24_000], 0.25);
        }
        assert_eq!(d.undo_label(), Some("Amplify +6.0 dB"));
        assert!(d.undo());
        assert_eq!(d.buf().channels[0][13_000], 0.25);
    }

    #[test]
    fn no_selection_changes_the_whole_file_and_it_may_clip() {
        let mut d = file();
        assert!(would_clip(&d, 18.0));
        assert!(!would_clip(&d, 6.0));
        assert!(apply(&mut d, 18.0));
        assert!(d.buf().channels[1][0] > 1.0, "let to clip, as Amplify does");
        assert!(!apply(&mut d, 0.0), "nothing waiting: no step");
    }

    #[test]
    fn readouts_labels_and_prefs() {
        assert_eq!(readout(0.0), "+0 dB");
        assert_eq!(readout(3.0), "+3.0 dB");
        assert_eq!(readout(-1.25), "-1.2 dB");
        assert_eq!(label(3.0), "Amplify +3.0 dB");
        assert!(HudPrefs::default().shown && HudPrefs::default().pinned);
        let p: HudPrefs = serde_json::from_str(r#"{"shown":true,"offset":[3.0,4.0]}"#).unwrap();
        assert!(p.pinned, "never set: pinned");
        assert_eq!(p.offset, [3.0, 4.0]);
        let p: HudPrefs = serde_json::from_str(r#"{"pinned":false}"#).unwrap();
        assert!(!p.pinned);
    }
}
