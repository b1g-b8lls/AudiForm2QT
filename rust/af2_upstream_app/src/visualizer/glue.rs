// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.
// Adapted from AudiForm 2's app/src/visualizer.rs (`panel`: its timing,
// canvas size, stopped calm, look changes and choices), © The Audiform2
// contributors, GPL-3.0-or-later.

//! The Visualizer panel's workings without its egui drawing: when the
//! next picture is due, how big the canvas is, feeding the analyser what
//! is playing, "Change every 30 seconds", and the choices (kept in
//! `visualizer.json` in the data folder, as upstream). The Qt panel shows
//! the canvas and draws the controls.

use std::time::{Duration, Instant};

use super::{
    Look, Palette, Scheme, Visualizer, AREA, AUTO, BACKDROP, CALM, FPS, LOOKS, MAX_PIXELS, SCHEMES,
};
use crate::theme::{Rgb, Theme};

/// The looks' ids and names (English), in the list's order.
pub fn looks() -> Vec<(&'static str, &'static str)> {
    LOOKS.iter().map(|l| (l.id(), l.name())).collect()
}

/// The colour sets' ids and names (English).
pub fn schemes() -> Vec<(&'static str, &'static str)> {
    SCHEMES.iter().map(|(s, label)| (s.id(), *label)).collect()
}

/// The frame rates offered.
pub fn rates() -> &'static [u32] {
    &FPS
}

/// The theme colours the Theme colors set is made from.
#[derive(Debug, Clone, Copy, PartialEq)]
pub struct ThemeColors {
    pub accent: Rgb,
    pub accent_alt: Rgb,
    pub wave_background: Rgb,
}

impl ThemeColors {
    fn theme(&self) -> Theme {
        Theme {
            accent: self.accent,
            accent_alt: self.accent_alt,
            wave_background: self.wave_background,
            phase_low: None,
            phase_high: None,
        }
    }
}

/// The canvas for a picture area of `w` x `h` points at `scale` device
/// pixels a point (at most 1.5 are used), at most a million pixels; None
/// when too small to draw.
pub fn canvas_size(w: f32, h: f32, scale: f32) -> Option<(usize, usize)> {
    let dpr = scale.min(1.5);
    let (mut w, mut h) = ((w * dpr).floor().max(0.0) as usize, (h * dpr).floor().max(0.0) as usize);
    if w < 4 || h < 4 {
        return None;
    }
    if w * h > MAX_PIXELS {
        let k = (MAX_PIXELS as f32 / (w * h) as f32).sqrt();
        w = ((w as f32 * k).floor() as usize).max(4);
        h = ((h as f32 * k).floor() as usize).max(4);
    }
    Some((w, h))
}

impl Visualizer {
    /// The look chosen.
    pub fn look(&self) -> Look {
        Look::by_id(&self.prefs.preset)
    }

    /// Whether the look chosen is Ragdoll (he can be grabbed: the pointer
    /// shows a hand).
    pub fn grabbable(&self) -> bool {
        self.look() == Look::Ragdoll
    }

    /// Changes the choices with `f`, saving them when they changed.
    pub fn choose(&mut self, f: impl FnOnce(&mut super::VizPrefs)) {
        let before = self.prefs.clone();
        f(&mut self.prefs);
        if self.prefs.fps == 0 || !FPS.contains(&self.prefs.fps) {
            self.prefs.fps = before.fps;
        }
        self.prefs.sens = self.prefs.sens.clamp(0.4, 2.5);
        if self.prefs != before {
            self.prefs.save();
        }
    }

    pub fn set_scheme(&mut self, id: &str) {
        if let Some((s, _)) = SCHEMES.iter().find(|(s, _)| s.id() == id) {
            let s: Scheme = *s;
            self.choose(|p| p.scheme = s);
        }
    }

    pub fn scheme_id(&self) -> &'static str {
        self.prefs.scheme.id()
    }

    /// The colour behind the picture (the original's area behind its canvas).
    pub fn area(&self, th: &ThemeColors) -> Rgb {
        let back = Palette::for_theme(self.prefs.scheme, None, None, &th.theme()).back;
        if back == BACKDROP {
            [AREA.r(), AREA.g(), AREA.b()]
        } else {
            [back[0] as u8, back[1] as u8, back[2] as u8]
        }
    }

    /// Whether a picture is due (at the chosen rate, a couple of
    /// milliseconds early being on time).
    pub fn due(&self) -> bool {
        let step = Duration::from_secs_f32(1.0 / self.prefs.fps.max(1) as f32);
        self.last.is_none_or(|t| t.elapsed() + Duration::from_millis(2) >= step)
    }

    /// How long until the next picture is due.
    pub fn next_in(&self) -> Duration {
        let step = Duration::from_secs_f32(1.0 / self.prefs.fps.max(1) as f32);
        self.last.map_or(step, |t| step.saturating_sub(t.elapsed()))
    }

    /// Draws the next picture on a `w` x `h` canvas from the newest frames
    /// heard (`frames` at `rate`), as upstream's panel does when one is
    /// due. `pointer`: the mouse over the picture in canvas pixels, and
    /// whether a button is held. Stopped, it moves calmly.
    #[allow(clippy::too_many_arguments)]
    pub fn step(
        &mut self,
        w: usize,
        h: usize,
        frames: &[[f32; 2]],
        rate: u32,
        playing: bool,
        pointer: Option<(f32, f32, bool)>,
        th: &ThemeColors,
    ) {
        let fps = self.prefs.fps.max(1);
        let now = Instant::now();
        let since = self.last.map(|t| now - t);
        // After a long gap (the tab was hidden) it starts again from one picture's step.
        let dt = match since {
            Some(s) if s.as_secs_f32() <= 1.0 => s.as_secs_f32().min(0.2),
            _ => 1.0 / fps as f32,
        };
        self.last = Some(now);
        self.spectrum.bands(frames, rate, &mut self.db);
        let look = self.look();
        let mut a = self.analyser.feed(&self.db, self.prefs.sens, dt, if playing { 1.0 } else { CALM });
        a.pointer = pointer;
        if self.prefs.auto && now.duration_since(self.switched) > AUTO {
            self.switched = now;
            let i = LOOKS.iter().position(|l| *l == look).unwrap_or(0);
            self.prefs.preset = LOOKS[(i + 1) % LOOKS.len()].id().to_string();
            self.prefs.save();
        }
        let pal = Palette::for_theme(self.prefs.scheme, None, None, &th.theme());
        self.render(look, w, h, &a, &pal);
    }

    /// The canvas's size.
    pub fn size(&self) -> (usize, usize) {
        (self.canvas.w, self.canvas.h)
    }

    /// The canvas as RGB bytes, row by row, into `out` (3 x w x h long),
    /// rounded as upstream's `Canvas::image`.
    pub fn rgb_into(&self, out: &mut [u8]) {
        for (o, p) in out.as_chunks_mut::<3>().0.iter_mut().zip(&self.canvas.px) {
            o[0] = (p[0] + 0.5) as u8;
            o[1] = (p[1] + 0.5) as u8;
            o[2] = (p[2] + 0.5) as u8;
        }
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    const TH: ThemeColors = ThemeColors { accent: [46, 204, 142], accent_alt: [232, 196, 64], wave_background: [24, 24, 26] };

    #[test]
    fn the_canvas_is_capped_and_not_too_small() {
        assert_eq!(canvas_size(100.0, 50.0, 1.0), Some((100, 50)));
        assert_eq!(canvas_size(100.0, 50.0, 2.0), Some((150, 75)), "at most 1.5 pixels a point");
        assert_eq!(canvas_size(3.0, 50.0, 1.0), None);
        let (w, h) = canvas_size(4000.0, 2000.0, 1.0).unwrap();
        assert!(w * h <= MAX_PIXELS && w > h);
    }

    #[test]
    fn a_step_draws_a_picture_and_waits_for_the_next() {
        let mut v = Visualizer::default();
        assert!(v.due());
        let tone: Vec<[f32; 2]> = (0..4096).map(|i| [(i as f32 * 0.05).sin(); 2]).collect();
        v.step(64, 36, &tone, 48_000, true, None, &TH);
        assert_eq!(v.size(), (64, 36));
        assert!(!v.due(), "the next one is a picture's step away");
        assert!(v.next_in() <= Duration::from_millis(34));
        let mut rgb = vec![0u8; 64 * 36 * 3];
        v.rgb_into(&mut rgb);
        assert!(rgb.iter().any(|b| *b > 30));
    }

    #[test]
    fn choices_are_checked() {
        let mut v = Visualizer::default();
        v.choose(|p| {
            p.fps = 7;
            p.sens = 9.0;
        });
        assert_eq!(v.prefs.fps, 30);
        assert_eq!(v.prefs.sens, 2.5);
        v.set_scheme("fire");
        assert_eq!(v.scheme_id(), "fire");
        v.set_scheme("nope");
        assert_eq!(v.scheme_id(), "fire");
        assert_eq!(v.area(&TH), [AREA.r(), AREA.g(), AREA.b()], "other sets draw on the navy");
        v.set_scheme("theme");
        assert_eq!(v.area(&TH), TH.wave_background);
        assert_eq!(looks().len(), LOOKS.len());
        assert!(looks().iter().any(|(id, name)| *id == "ragdoll" && *name == "Ragdoll"));
    }
}
