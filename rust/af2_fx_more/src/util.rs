// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.

//! Small parts the effects share.

/// The coefficient of a one-pole smoother that gets ~63% of the way in
/// `ms` milliseconds at `rate`.
pub fn coef(ms: f64, rate: u32) -> f32 {
    if ms <= 0.0 {
        return 0.0;
    }
    (-1.0 / (ms * 0.001 * rate as f64)).exp() as f32
}

pub fn db(gain: f32) -> f32 {
    20.0 * gain.max(1e-12).log10()
}

pub fn gain(db: f32) -> f32 {
    10f32.powf(db / 20.0)
}

/// A value glided to its target a sample at a time (no zipper noise
/// when a control moves while playing).
#[derive(Debug, Clone, Copy)]
pub struct Glide {
    pub cur: f32,
    pub target: f32,
    k: f32,
}

impl Glide {
    pub fn new(v: f32, rate: u32) -> Self {
        Glide {
            cur: v,
            target: v,
            k: coef(20.0, rate),
        }
    }

    #[inline]
    pub fn next(&mut self) -> f32 {
        self.cur = self.target + (self.cur - self.target) * self.k;
        self.cur
    }

    pub fn settle(&mut self) {
        self.cur = self.target;
    }
}

/// A fixed delay of whole frames, for keeping a bypassed part in time
/// with the latency it would have.
#[derive(Debug, Clone)]
pub struct FrameDelay {
    buf: Vec<[f32; 2]>,
    pos: usize,
}

impl FrameDelay {
    pub fn new(frames: usize) -> Self {
        FrameDelay {
            buf: vec![[0.0; 2]; frames.max(1)],
            pos: 0,
        }
    }

    pub fn len(&self) -> usize {
        self.buf.len()
    }

    /// The frame `len` frames ago, `x` stored in its place.
    #[inline]
    pub fn run(&mut self, x: [f32; 2]) -> [f32; 2] {
        let y = self.buf[self.pos];
        self.buf[self.pos] = x;
        self.pos = (self.pos + 1) % self.buf.len();
        y
    }

    pub fn reset(&mut self) {
        self.buf.iter_mut().for_each(|f| *f = [0.0; 2]);
        self.pos = 0;
    }
}
