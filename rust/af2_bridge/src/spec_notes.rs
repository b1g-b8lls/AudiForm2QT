// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.
// After AudiForm 2's app/src/waveform.rs (the frequency scale's Hertz /
// Notes) over app/src/zoom.rs's SpecView (compiled in place), © The
// Audiform2 contributors, GPL-3.0-or-later.

//! The frequency scale in Hertz or in note names. As upstream's
//! `st.spec.notes`, it lasts for the run of the program, across files.

use std::cell::Cell;

use af2_upstream_app::zoom::SpecView;

thread_local! {
    static NOTES: Cell<bool> = const { Cell::new(false) };
}

/// Note names on the scale instead of Hertz.
pub fn spectral_notes() -> bool {
    NOTES.with(Cell::get)
}

pub fn spectral_set_notes(on: bool) {
    NOTES.with(|n| n.set(on));
}

/// `v` labelled in Hertz or notes, as the scale is now.
pub(crate) fn labelled(mut v: SpecView) -> SpecView {
    v.notes = spectral_notes();
    v
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn notes_label_the_scale_by_note_name() {
        spectral_set_notes(false);
        let hz = crate::spectral_ticks(24_000.0, 4, 400.0, 16.0);
        assert!(hz.iter().all(|t| t.label.chars().next().is_some_and(|c| c.is_ascii_digit())), "{:?}", hz.iter().map(|t| &t.label).collect::<Vec<_>>());
        spectral_set_notes(true);
        assert!(spectral_notes());
        let notes = crate::spectral_ticks(24_000.0, 4, 400.0, 16.0);
        assert!(!notes.is_empty());
        assert!(notes.iter().all(|t| t.label.starts_with('C')), "every C on a short scale");
        assert!(notes.iter().any(|t| t.label == "C4"));
        // Tall enough for a mark per note.
        let every = crate::spectral_ticks(24_000.0, 4, 8000.0, 16.0);
        assert!(every.iter().any(|t| t.label == "A4"));
        spectral_set_notes(false);
    }
}
