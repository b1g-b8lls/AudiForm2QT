// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.
//! What upstream's visualizer.rs asks of its `crate::theme`: the colours
//! its Theme colors scheme is made from. The Qt interface hands over the
//! current theme's own (af2_appcore::theme has the whole theme); Studio
//! Lite's are here for upstream's test, from its classic_themes.rs.

use crate::ui_stub::Color32;

pub type Rgb = [u8; 3];

/// As upstream's `theme::c`.
pub fn c(rgb: Rgb) -> Color32 {
    Color32::from_rgb(rgb[0], rgb[1], rgb[2])
}

/// The colours of a theme the Visualizer uses.
#[derive(Debug, Clone, PartialEq)]
pub struct Theme {
    pub accent: Rgb,
    pub accent_alt: Rgb,
    pub wave_background: Rgb,
    pub phase_low: Option<Rgb>,
    pub phase_high: Option<Rgb>,
}

impl Theme {
    /// Studio Lite's (upstream's classic_themes.rs).
    pub fn studio_lite() -> Theme {
        Theme {
            accent: [46, 204, 142],
            accent_alt: [232, 196, 64],
            wave_background: [24, 24, 26],
            phase_low: Some([46, 204, 142]),
            phase_high: Some([200, 255, 228]),
        }
    }
}
