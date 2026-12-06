// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.
//! A stand-in for the few egui types that upstream's video.rs and
//! visualizer.rs carry in their workings (not their drawing, which the
//! Qt interface does): a repaint handle, a colour, an image, a texture.
//! build.rs points those files' `egui` at this module.

/// egui's `Context`, for the one thing decoder threads ask of it: a
/// repaint. Qt polls instead; this counts the requests.
#[derive(Clone, Default)]
pub struct Context {
    asked: std::sync::Arc<std::sync::atomic::AtomicU64>,
}

impl Context {
    pub fn request_repaint(&self) {
        self.asked.fetch_add(1, std::sync::atomic::Ordering::Relaxed);
    }

    /// How many repaints have been asked for.
    pub fn repaints(&self) -> u64 {
        self.asked.load(std::sync::atomic::Ordering::Relaxed)
    }
}

/// An opaque colour, as egui's `Color32::from_rgb`.
#[derive(Debug, Clone, Copy, PartialEq, Eq, Default)]
pub struct Color32([u8; 3]);

impl Color32 {
    pub const fn from_rgb(r: u8, g: u8, b: u8) -> Color32 {
        Color32([r, g, b])
    }
    pub fn r(self) -> u8 {
        self.0[0]
    }
    pub fn g(self) -> u8 {
        self.0[1]
    }
    pub fn b(self) -> u8 {
        self.0[2]
    }
}

/// A picture, row by row, as egui's `ColorImage`.
pub struct ColorImage {
    pub size: [usize; 2],
    pub pixels: Vec<Color32>,
}

/// Where egui keeps an uploaded picture; nothing here (Qt shows them).
pub struct TextureHandle;
