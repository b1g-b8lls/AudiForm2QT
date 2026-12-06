// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.
// Adapted from AudiForm 2's app/src/level_hud.rs, © The Audiform2
// contributors, GPL-3.0-or-later.

//! The level knob over the Waveform editor (src/views/LevelHud): its
//! saved place and pin, and the level change it applies on release
//! (af2_appcore's level_hud.rs).

use std::cell::Cell;

use af2_appcore::level_hud::{self, HudPrefs};

use crate::ffi::HudState;
use crate::Editor;

pub fn hud_prefs() -> HudState {
    let p = HudPrefs::load();
    HudState {
        shown: p.shown,
        pinned: p.pinned,
        x: p.offset[0],
        y: p.offset[1],
    }
}

pub fn hud_set_prefs(s: HudState) {
    HudPrefs {
        shown: s.shown,
        pinned: s.pinned,
        offset: [s.x, s.y],
    }
    .save();
}

/// "+3.0 dB", "-1.5 dB", "+0 dB".
pub fn hud_readout(db: f64) -> String {
    level_hud::readout(db)
}

/// The knob's travel, in dB: [min, max].
pub fn hud_travel() -> Vec<f64> {
    vec![level_hud::MIN_DB, level_hud::MAX_DB]
}

/// What the peak was measured for: (file, version, selection, spectral).
type PeakKey = (u64, u64, usize, usize);

thread_local! {
    /// The loudest sample of what the knob changes: (file, version,
    /// selection, spectral) and the peak, so the clip hint costs nothing
    /// per frame.
    static PEAK: Cell<Option<(PeakKey, f32)>> = const { Cell::new(None) };
}

impl Editor {
    /// Applies `db` to the selection (or the whole file) as one undo step
    /// ("Amplify +3.0 dB"); false when nothing changed.
    pub(crate) fn hud_apply(&mut self, db: f64) -> bool {
        let changed = self.doc_mut().is_some_and(|d| level_hud::apply(d, db));
        self.edited(changed)
    }

    /// Whether `db` would take the loudest sample of what it changes over
    /// 0 dBFS (the readout turns red).
    pub(crate) fn hud_would_clip(&self, db: f64) -> bool {
        let Some(d) = self.doc() else { return false };
        if db.abs() < 1e-9 {
            return false;
        }
        let r = d.fx_target();
        let key = (d.id, d.version(), r.start, r.end);
        let p = match PEAK.with(Cell::get) {
            Some((k, p)) if k == key => p,
            _ => {
                let p = level_hud::peak(d);
                PEAK.with(|c| c.set(Some((key, p))));
                p
            }
        };
        p * level_hud::db_gain(db) > 1.0
    }

    /// Whether the waveform shows the waiting level scaled in (not with a
    /// spectral selection: only some of the sound changes there, so
    /// scaling the whole waveform would mislead).
    pub(crate) fn hud_previews(&self) -> bool {
        self.doc().is_some_and(|d| d.spectral_area().is_none())
    }
}

#[cfg(test)]
mod tests {
    use af2_core::AudioBuffer;

    #[test]
    fn the_knob_applies_once_and_names_the_step() {
        let mut e = crate::new_editor_for_tests();
        let mut b = AudioBuffer::new(48_000, 1, 4_800);
        b.channels[0].fill(0.25);
        e.docs.push(af2_appcore::Doc::new(None, b));
        e.current = Some(0);
        assert!(e.hud_would_clip(18.0));
        assert!(!e.hud_would_clip(6.0));
        assert!(e.hud_apply(6.0));
        assert_eq!(e.undo_label(), "Amplify +6.0 dB");
        assert!(!e.hud_apply(0.01), "too small to be a change");
        assert_eq!(super::hud_readout(0.0), "+0 dB");
    }
}
