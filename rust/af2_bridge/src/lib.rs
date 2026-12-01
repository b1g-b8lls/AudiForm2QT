// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.

//! The C++ side's view of the AudiForm 2 core.
//!
//! Everything here runs on the Qt UI thread. The engine itself hands
//! audio to its own real-time thread; this layer only builds programs,
//! sends transport commands and reads back position and meters, which
//! the engine keeps in atomics.

use std::path::Path;
use std::sync::Arc;
use std::time::Instant;

use af2_core::buffer::AudioBuffer;
use af2_engine::Engine;

#[cxx::bridge(namespace = "af2")]
mod ffi {
    /// What was loaded, for the UI.
    struct FileSummary {
        rate: u32,
        channels: u32,
        frames: u64,
        duration: f64,
        /// Decoding notes ("3 damaged packets were skipped"); empty if clean.
        notice: String,
    }

    /// Output peaks since the last call, linear.
    struct Peaks {
        left: f32,
        right: f32,
    }

    extern "Rust" {
        type Player;

        /// Opens the default output device. Never fails: without a device
        /// the player still loads and draws files, and `engine_error`
        /// says why it cannot play.
        fn new_player() -> Box<Player>;

        fn has_engine(&self) -> bool;
        fn engine_error(&self) -> String;
        fn device_name(&self) -> String;
        fn device_rate(&self) -> u32;
        /// Retries opening the default device (after it was lost).
        fn reopen(&mut self) -> bool;

        /// Decodes a whole file and makes it the program to play.
        fn load(&mut self, path: &str) -> Result<FileSummary>;
        fn is_loaded(&self) -> bool;
        fn duration(&self) -> f64;
        fn channels(&self) -> u32;
        fn frames(&self) -> u64;
        fn rate(&self) -> u32;

        /// `columns` (min, max) pairs for one channel over frames
        /// `start..end`, flattened.
        fn overview(&self, channel: u32, start: u64, end: u64, columns: u32) -> Vec<f32>;

        fn play(&mut self, from: f64);
        fn stop(&mut self);
        fn is_playing(&self) -> bool;
        /// Seconds into the file.
        fn position(&self) -> f64;
        fn take_peaks(&self) -> Peaks;

        /// Call regularly from the UI (every frame / timer tick): frees
        /// finished programs and returns why the device needs reopening,
        /// or an empty string.
        fn tick(&mut self) -> String;
    }
}

use ffi::{FileSummary, Peaks};

pub struct Player {
    engine: Option<Engine>,
    engine_error: String,
    buf: Option<Arc<AudioBuffer>>,
}

fn new_player() -> Box<Player> {
    let (engine, engine_error) = match Engine::new() {
        Ok(e) => (Some(e), String::new()),
        Err(e) => (None, e),
    };
    Box::new(Player {
        engine,
        engine_error,
        buf: None,
    })
}

impl Player {
    fn has_engine(&self) -> bool {
        self.engine.is_some()
    }

    fn engine_error(&self) -> String {
        self.engine_error.clone()
    }

    fn device_name(&self) -> String {
        self.engine
            .as_ref()
            .map(|e| e.device.clone())
            .unwrap_or_default()
    }

    fn device_rate(&self) -> u32 {
        self.engine.as_ref().map_or(0, |e| e.rate)
    }

    fn reopen(&mut self) -> bool {
        // Drop the old stream before opening the device again.
        self.engine = None;
        match Engine::new() {
            Ok(mut e) => {
                if let Some(buf) = &self.buf {
                    e.set_program(af2_engine::buffer_program(buf.clone()));
                }
                self.engine = Some(e);
                self.engine_error.clear();
                true
            }
            Err(err) => {
                self.engine_error = err;
                false
            }
        }
    }

    fn load(&mut self, path: &str) -> Result<FileSummary, String> {
        let opened = af2_io::open_file(Path::new(path))?;
        let notice = opened.notice().unwrap_or_default();
        let buf = Arc::new(opened.buf);
        if let Some(e) = &mut self.engine {
            e.stop();
            e.set_program(af2_engine::buffer_program(buf.clone()));
        }
        let summary = FileSummary {
            rate: buf.rate,
            channels: buf.num_channels() as u32,
            frames: buf.frames() as u64,
            duration: buf.duration_secs(),
            notice,
        };
        self.buf = Some(buf);
        Ok(summary)
    }

    fn is_loaded(&self) -> bool {
        self.buf.is_some()
    }

    fn duration(&self) -> f64 {
        self.buf.as_ref().map_or(0.0, |b| b.duration_secs())
    }

    fn channels(&self) -> u32 {
        self.buf.as_ref().map_or(0, |b| b.num_channels() as u32)
    }

    fn frames(&self) -> u64 {
        self.buf.as_ref().map_or(0, |b| b.frames() as u64)
    }

    fn rate(&self) -> u32 {
        self.buf.as_ref().map_or(0, |b| b.rate)
    }

    fn overview(&self, channel: u32, start: u64, end: u64, columns: u32) -> Vec<f32> {
        let Some(buf) = &self.buf else {
            return Vec::new();
        };
        let Some(samples) = buf.channels.get(channel as usize) else {
            return Vec::new();
        };
        overview(samples, start as usize, end as usize, columns as usize)
    }

    fn play(&mut self, from: f64) {
        let len = self.duration();
        if let Some(e) = &mut self.engine {
            if self.buf.is_some() {
                e.play(from.clamp(0.0, len), None, false, len);
            }
        }
    }

    fn stop(&mut self) {
        if let Some(e) = &mut self.engine {
            e.stop();
        }
    }

    fn is_playing(&self) -> bool {
        self.engine.as_ref().is_some_and(|e| e.is_playing())
    }

    fn position(&self) -> f64 {
        self.engine.as_ref().map_or(0.0, |e| e.position())
    }

    fn take_peaks(&self) -> Peaks {
        let (left, right) = self
            .engine
            .as_ref()
            .map_or((0.0, 0.0), |e| e.take_peaks());
        Peaks { left, right }
    }

    fn tick(&mut self) -> String {
        let Some(e) = &mut self.engine else {
            return String::new();
        };
        e.collect();
        e.check(Instant::now()).unwrap_or_default()
    }
}

/// Min/max of each of `columns` equal slices of `samples[start..end]`,
/// flattened as [min0, max0, min1, max1, ...]. A column that falls
/// between two samples (zoomed in past one sample per column) takes the
/// nearest sample, so the trace stays continuous.
fn overview(samples: &[f32], start: usize, end: usize, columns: usize) -> Vec<f32> {
    let end = end.min(samples.len());
    if columns == 0 || start >= end {
        return Vec::new();
    }
    let span = (end - start) as f64;
    let mut out = Vec::with_capacity(columns * 2);
    for c in 0..columns {
        let a = start + (span * c as f64 / columns as f64) as usize;
        let b = (start + (span * (c + 1) as f64 / columns as f64) as usize)
            .max(a + 1)
            .min(end);
        let (mut lo, mut hi) = (f32::INFINITY, f32::NEG_INFINITY);
        for &s in &samples[a..b] {
            lo = lo.min(s);
            hi = hi.max(s);
        }
        out.push(lo);
        out.push(hi);
    }
    out
}

#[cfg(test)]
mod tests {
    use super::overview;

    #[test]
    fn overview_min_max_per_column() {
        let s = [0.0, 1.0, -1.0, 0.5, 0.25, -0.5];
        assert_eq!(overview(&s, 0, 6, 2), vec![-1.0, 1.0, -0.5, 0.5]);
    }

    #[test]
    fn overview_more_columns_than_samples() {
        let s = [0.5, -0.5];
        let o = overview(&s, 0, 2, 4);
        assert_eq!(o.len(), 8);
        assert!(o.iter().all(|v| v.is_finite()));
    }

    #[test]
    fn overview_empty_and_clamped() {
        assert!(overview(&[1.0], 0, 1, 0).is_empty());
        assert!(overview(&[1.0], 5, 9, 3).is_empty());
        assert_eq!(overview(&[0.1, 0.2], 0, 99, 1), vec![0.1, 0.2]);
    }
}
