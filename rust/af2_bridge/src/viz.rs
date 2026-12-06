// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.
// Adapted from AudiForm 2's app/src/visualizer.rs (the panel) and
// State::scope_spectrum, © The Audiform2 contributors, GPL-3.0-or-later.

//! The Visualizer for the Qt interface. Upstream's own looks, analysis
//! and Ragdoll draw each picture (in place in af2_upstream_app); this
//! hands them what is playing, as upstream's panel does: the engine's
//! newest output frames while playing, the audio just before the
//! playhead while stopped.

use af2_upstream_app::visualizer::glue::{self, ThemeColors};
use af2_upstream_app::visualizer::{Spectrum, Visualizer};

use crate::ffi::{VizChoice, VizColors, VizPrefsInfo};
use crate::Editor;

pub struct Viz {
    v: Visualizer,
}

/// With the choices kept from the last run.
pub fn viz_new() -> Box<Viz> {
    Box::new(Viz { v: Visualizer::load() })
}

fn choices(list: Vec<(&'static str, &'static str)>) -> Vec<VizChoice> {
    list.into_iter().map(|(id, name)| VizChoice { id: id.into(), name: name.into() }).collect()
}

pub fn viz_looks() -> Vec<VizChoice> {
    choices(glue::looks())
}

pub fn viz_schemes() -> Vec<VizChoice> {
    choices(glue::schemes())
}

pub fn viz_rates() -> Vec<u32> {
    glue::rates().to_vec()
}

fn rgb(c: u32) -> [u8; 3] {
    [(c >> 16) as u8, (c >> 8) as u8, c as u8]
}

fn theme(c: &VizColors) -> ThemeColors {
    ThemeColors { accent: rgb(c.accent), accent_alt: rgb(c.accent_alt), wave_background: rgb(c.wave_background) }
}

impl Viz {
    pub fn prefs(&self) -> VizPrefsInfo {
        let p = &self.v.prefs;
        VizPrefsInfo {
            look: self.v.look().id().into(),
            scheme: self.v.scheme_id().into(),
            sens: p.sens,
            fps: p.fps,
            auto_change: p.auto,
        }
    }

    pub fn set_look(&mut self, id: &str) {
        let id = af2_upstream_app::visualizer::Look::by_id(id).id().to_string();
        self.v.choose(|p| p.preset = id);
    }

    pub fn set_scheme(&mut self, id: &str) {
        self.v.set_scheme(id);
    }

    pub fn set_sens(&mut self, sens: f32) {
        self.v.choose(|p| p.sens = sens);
    }

    pub fn set_fps(&mut self, fps: u32) {
        self.v.choose(|p| p.fps = fps);
    }

    pub fn set_auto(&mut self, on: bool) {
        self.v.choose(|p| p.auto = on);
    }

    pub fn grabbable(&self) -> bool {
        self.v.grabbable()
    }

    pub fn due(&self) -> bool {
        self.v.due()
    }

    pub fn next_in_ms(&self) -> u32 {
        self.v.next_in().as_millis() as u32
    }

    /// The colour behind the picture, 0xRRGGBB.
    pub fn area(&self, colors: &VizColors) -> u32 {
        let [r, g, b] = self.v.area(&theme(colors));
        (u32::from(r) << 16) | (u32::from(g) << 8) | u32::from(b)
    }

    /// Draws the next picture for an area `w` x `h` points at `scale`
    /// device pixels a point; the pointer at `px`, `py` points in it (when
    /// `pointer`), a button `held`. False when the area is too small.
    #[allow(clippy::too_many_arguments)]
    pub fn step(
        &mut self,
        ed: &Editor,
        w: f32,
        h: f32,
        scale: f32,
        px: f32,
        py: f32,
        pointer: bool,
        held: bool,
        colors: &VizColors,
    ) -> bool {
        let Some((cw, ch)) = glue::canvas_size(w, h, scale) else { return false };
        let (frames, rate) = ed.frames_now(Spectrum::SIZE);
        let at = pointer.then(|| (px * cw as f32 / w, py * ch as f32 / h, held));
        self.v.step(cw, ch, &frames, rate, ed.is_playing(), at, &theme(colors));
        true
    }

    pub fn width(&self) -> u32 {
        self.v.size().0 as u32
    }

    pub fn height(&self) -> u32 {
        self.v.size().1 as u32
    }

    /// The picture as RGB bytes (3 x width x height).
    pub fn rgb_into(&self, out: &mut [u8]) -> bool {
        let (w, h) = self.v.size();
        if out.len() != w * h * 3 {
            return false;
        }
        self.v.rgb_into(out);
        true
    }
}
