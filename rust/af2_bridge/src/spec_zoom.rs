// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.
// Adapted from AudiForm 2's app/src/waveform.rs (the frequency scale's
// wheel, drag and right-click zooms) over app/src/zoom.rs's SpecView
// (compiled in place), © The Audiform2 contributors, GPL-3.0-or-later.

//! The spectral display's frequency zoom. As upstream's `st.spec`, it is
//! one view for the run of the program, across files: the frequencies
//! shown (the whole range, or zoomed in by the wheel over the spectrum,
//! the right-click menu's Zoom In / Out / Reset (Frequency), and slid by
//! dragging the frequency scale). Every frequency scale the bridge builds
//! (the picture, the scale's marks, selection shapes) takes it from here.

use std::cell::Cell;

use af2_appcore::spectral::FreqScale;
use af2_upstream_app::zoom::{freq_wheel_factor, SpecView};

// The UI thread's (where every call comes from; a picture rendered on a
// worker takes its scale along, see SpectrumJob).
thread_local! {
    static RANGE: Cell<Option<(f64, f64)>> = const { Cell::new(None) };
    static VERSION: Cell<u64> = const { Cell::new(1) };
}

fn range() -> Option<(f64, f64)> {
    RANGE.with(Cell::get)
}

/// Scale `log_step` over the frequencies shown now.
pub(crate) fn scale(log_step: u8) -> FreqScale {
    FreqScale {
        log_step,
        range: range(),
    }
}

/// Changes the frequency view through upstream's SpecView.
fn change(log_step: u8, f: impl FnOnce(&mut SpecView)) {
    let was = range();
    let mut v = FreqScale { log_step, range: was }.view();
    f(&mut v);
    if v.range != was {
        RANGE.with(|r| r.set(v.range));
        VERSION.with(|n| n.set(n.get() + 1));
    }
}

/// The wheel over the spectrum (or its scale): `notches` (away from you
/// positive, zooming in) around `anchor_hz`.
pub fn spectral_zoom_wheel(notches: f64, anchor_hz: f64, nyquist: f64, log_step: u8) {
    change(log_step, |v| v.zoom(freq_wheel_factor(notches), anchor_hz, nyquist));
}

/// Zoom In / Zoom Out (Frequency) from the menu, around `at_hz` (where
/// it was opened; negative: the middle of the scale).
pub fn spectral_zoom_step(zoom_in: bool, at_hz: f64, nyquist: f64, log_step: u8) {
    change(log_step, |v| v.zoom_step(zoom_in, (at_hz >= 0.0).then_some(at_hz), nyquist));
}

/// Dragging the frequency scale by `d` of a band's height (down
/// positive): slides through the frequencies when zoomed in.
pub fn spectral_pan(d: f64, nyquist: f64, log_step: u8) {
    change(log_step, |v| v.pan(d, nyquist));
}

/// Zoom Reset (Frequency).
pub fn spectral_zoom_reset() {
    change(0, SpecView::reset_zoom);
}

/// Whether the frequencies are zoomed in (the scale can be dragged, Zoom
/// Out and Reset are offered).
pub fn spectral_zoomed() -> bool {
    range().is_some()
}

/// Bumps on every change of the frequencies shown, for the views' caches.
pub fn spectral_zoom_version() -> u64 {
    VERSION.with(Cell::get)
}

/// After the scale's bend changed: a zoomed view below a logarithmic
/// scale's floor starts at it (upstream's settle_floor, through
/// more_log / more_linear).
pub fn spectral_settle_floor(log_step: u8) {
    change(log_step, |v| {
        // more_linear then more_log lands on log_step again, settled.
        if log_step > 0 {
            v.log_step = log_step - 1;
            v.more_log();
        } else {
            v.log_step = 1;
            v.more_linear();
        }
    });
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn the_wheel_zooms_and_reset_shows_everything_again() {
        spectral_zoom_reset();
        let v0 = spectral_zoom_version();
        assert!(!spectral_zoomed());
        spectral_zoom_wheel(2.0, 1_000.0, 24_000.0, 1);
        assert!(spectral_zoomed());
        assert!(spectral_zoom_version() > v0);
        let (lo, hi) = scale(1).bounds(24_000.0);
        assert!(lo < 1_000.0 && hi > 1_000.0 && hi < 24_000.0, "{lo}..{hi}");
        spectral_pan(0.2, 24_000.0, 1);
        assert!(scale(1).bounds(24_000.0).0 > lo, "dragged to higher frequencies");
        spectral_zoom_step(false, -1.0, 24_000.0, 1);
        spectral_zoom_reset();
        assert!(!spectral_zoomed());
        assert_eq!(scale(1), FreqScale::new(1));
    }
}
