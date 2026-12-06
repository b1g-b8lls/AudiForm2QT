// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.
// The frequency scale is AudiForm 2's (app/src/zoom.rs, SpecView), the
// level mapping and image layout follow app/src/waveform.rs
// (spectrogram_texture); © The Audiform2 contributors, GPL-3.0-or-later.

//! The spectral display's picture: frequency scale, colours and the
//! spectrogram image itself, ready to show.

use af2_core::AudioBuffer;

/// Analysis frame length the display opens with.
pub const FFT_DEFAULT: usize = 2048;
pub const FFT_MIN: usize = 512;
pub const FFT_MAX: usize = 16384;
/// Steps from linear (0) to logarithmic.
pub const LOG_STEPS: u8 = 4;
/// A quarter of the way to logarithmic: about 1 kHz at an eighth of the
/// height, 10 kHz at two thirds.
pub const DEFAULT_LOG_STEP: u8 = 1;
/// The narrowest frequency range shown.
pub const MIN_SPAN_HZ: f64 = 40.0;

/// Levels shown: -110 dBFS is darkest, -10 dBFS brightest.
const FLOOR_DB: f32 = -110.0;
const RANGE_DB: f32 = 100.0;

/// The frequency axis: the range shown (the whole range, or a frequency
/// zoom), bent from linear toward logarithmic by `log_step` (Audiform 1's
/// scale). The arithmetic is upstream's own `SpecView` (app/src/zoom.rs,
/// compiled in place).
#[derive(Debug, Clone, Copy, PartialEq)]
pub struct FreqScale {
    pub log_step: u8,
    /// The frequencies shown (Hz); None is the whole range.
    pub range: Option<(f64, f64)>,
}

impl Default for FreqScale {
    fn default() -> Self {
        FreqScale::new(DEFAULT_LOG_STEP)
    }
}

impl FreqScale {
    /// The whole range on scale `log_step`.
    pub const fn new(log_step: u8) -> FreqScale {
        FreqScale { log_step, range: None }
    }

    /// Upstream's view of the same scale.
    pub fn view(&self) -> SpecView {
        SpecView {
            range: self.range,
            log_step: self.log_step,
            ..SpecView::default()
        }
    }

    /// Takes a frequency view's range back (after a zoom or a drag).
    pub fn set_view(&mut self, v: &SpecView) {
        self.range = v.range;
    }

    /// The range shown for a file whose Nyquist frequency is `ny`.
    pub fn bounds(&self, ny: f64) -> (f64, f64) {
        self.view().bounds(ny)
    }

    /// Where `f` sits on the scale: 0 at the bottom, 1 at the top.
    pub fn pos(&self, f: f64, ny: f64) -> f64 {
        self.view().pos(f, ny)
    }

    /// The frequency at `pos` (0 bottom, 1 top).
    pub fn freq_at(&self, pos: f64, ny: f64) -> f64 {
        self.view().freq_at(pos, ny)
    }

    /// Scale labels for a scale `px` pixels tall: (frequency, label), at
    /// least `gap` pixels apart, lowest first, chosen as Audiform 1
    /// chooses them (upstream's SpecView::ticks, in Hertz).
    pub fn ticks(&self, ny: f64, px: f32, gap: f32) -> Vec<(f64, String)> {
        let mut t = self.view().ticks(ny, px, gap);
        t.sort_by(|a, b| a.0.total_cmp(&b.0));
        t
    }
}

/// A scale label as Audiform 1 writes it: "1.25k", "12k", "500", "62.5".
pub use af2_upstream_app::zoom::hz_label;
use af2_upstream_app::zoom::SpecView;

/// The default theme's spectrum colours, quietest first.
const STOPS: [[u8; 3]; 7] = [
    [3, 5, 12],
    [14, 10, 60],
    [70, 20, 160],
    [200, 30, 190],
    [255, 90, 120],
    [255, 200, 110],
    [255, 255, 255],
];

/// The theme's spectrum colours (quietest first), when it has its own.
static THEME_STOPS: std::sync::RwLock<Vec<[u8; 3]>> = std::sync::RwLock::new(Vec::new());

/// The spectrum colours the display uses from now on (fewer than two:
/// the default theme's).
pub fn set_stops(stops: Vec<[u8; 3]>) {
    if let Ok(mut s) = THEME_STOPS.write() {
        *s = stops;
    }
}

/// 256 colours from quiet to loud, as 0xFFRRGGBB, from the theme's stops.
/// (Upstream also evens out the stops' lightness per theme; plain
/// interpolation is close for the built-in themes.)
pub fn color_lut() -> [u32; 256] {
    let theme = THEME_STOPS.read().map(|s| s.clone()).unwrap_or_default();
    let stops: &[[u8; 3]] = if theme.len() >= 2 { &theme } else { &STOPS };
    let mut lut = [0u32; 256];
    let n = stops.len();
    for (i, out) in lut.iter_mut().enumerate() {
        let t = i as f32 / 255.0 * (n - 1) as f32;
        let k = (t.floor() as usize).min(n - 2);
        let f = t - k as f32;
        let (a, b) = (stops[k], stops[k + 1]);
        let c = |j: usize| (a[j] as f32 + (b[j] as f32 - a[j] as f32) * f).round() as u32;
        *out = 0xFF00_0000 | (c(0) << 16) | (c(1) << 8) | c(2);
    }
    lut
}

/// The FFT bins one pixel row shows.
enum RowBins {
    /// Several whole bins: the loudest of `lo..=hi`.
    Span(usize, usize),
    /// Finer than a bin: between bin `b` and the next, `fr` of the way.
    Between(usize, f32),
}

/// The spectrogram of frames `start..end` of every channel (up to
/// `max_channels`), stacked top to bottom: `cols` wide and
/// `rows_per_channel` high each, top row the highest frequency. Pixels
/// are 0xFFRRGGBB, row by row.
#[allow(clippy::too_many_arguments)]
pub fn render(
    buf: &AudioBuffer,
    start: usize,
    end: usize,
    cols: usize,
    rows_per_channel: usize,
    fft: usize,
    scale: FreqScale,
    max_channels: usize,
) -> Vec<u32> {
    let nch = buf.num_channels().min(max_channels);
    let (cols, rows) = (cols.max(1), rows_per_channel.max(1));
    let size = fft.clamp(FFT_MIN, FFT_MAX).next_power_of_two();
    let bins = size / 2;
    let ny = buf.rate as f64 / 2.0;
    // Each row's span of bins: rows finer than the bins read between two
    // (interpolated, as upstream does); rows covering several bins take
    // the loudest, so a narrow tone never falls between two rows.
    let bin_at = |pos: f64| (scale.freq_at(pos, ny) / ny * bins as f64).clamp(0.0, (bins - 1) as f64);
    let rows_of: Vec<RowBins> = (0..rows)
        .map(|y| {
            let top = bin_at(1.0 - y as f64 / rows as f64);
            let bottom = bin_at(1.0 - (y as f64 + 1.0) / rows as f64);
            let (lo, hi) = (bottom.ceil() as usize, top.floor() as usize);
            if hi > lo {
                RowBins::Span(lo, hi)
            } else {
                let b = bin_at(1.0 - (y as f64 + 0.5) / rows as f64);
                RowBins::Between(b.floor() as usize, b.fract() as f32)
            }
        })
        .collect();
    let lut = color_lut();
    let mut img = vec![lut[0]; cols * rows * nch];
    for ch in 0..nch {
        let spec = af2_dsp::fft::spectrogram(&buf.channels[ch], start, end, cols, size);
        for (x, col) in spec.iter().enumerate() {
            for (y, r) in rows_of.iter().enumerate() {
                let db = match *r {
                    RowBins::Span(lo, hi) => col[lo..=hi].iter().copied().fold(f32::MIN, f32::max),
                    RowBins::Between(b, fr) => {
                        let b1 = (b + 1).min(bins - 1);
                        col[b] + (col[b1] - col[b]) * fr
                    }
                };
                let level = ((db - FLOOR_DB) / RANGE_DB).clamp(0.0, 1.0);
                img[(ch * rows + y) * cols + x] = lut[(level * 255.0).round() as usize];
            }
        }
    }
    img
}

#[cfg(test)]
mod tests {
    #[test]
    fn ticks_are_ordered_apart_and_labelled() {
        for log_step in 0..=super::LOG_STEPS {
            let s = super::FreqScale::new(log_step);
            let t = s.ticks(22_050.0, 300.0, 16.0);
            assert!(t.len() >= 3, "{log_step}: {t:?}");
            assert!(t.windows(2).all(|w| w[0].0 < w[1].0));
            let ys: Vec<f64> = t.iter().map(|x| s.pos(x.0, 22_050.0) * 300.0).collect();
            assert!(ys.windows(2).all(|w| w[1] - w[0] >= 16.0 - 1e-3), "{log_step}: {t:?}");
        }
        assert_eq!(super::hz_label(1250.0), "1.25k");
        assert_eq!(super::hz_label(12000.0), "12k");
        assert_eq!(super::hz_label(500.0), "500");
        assert_eq!(super::hz_label(62.5), "62.5");
    }

    use super::*;

    #[test]
    fn scale_round_trips_and_spans_the_range() {
        let ny = 24_000.0;
        for step in 0..=LOG_STEPS {
            let s = FreqScale::new(step);
            let (lo, hi) = s.bounds(ny);
            assert!((s.freq_at(1.0, ny) - hi).abs() < 1e-6, "step {step}");
            assert!(s.freq_at(0.0, ny) >= lo - 1e-6);
            for f in [100.0, 1000.0, 10_000.0] {
                assert!((s.freq_at(s.pos(f, ny), ny) - f).abs() < 1e-6, "step {step} f {f}");
            }
        }
    }

    #[test]
    fn default_scale_bends_toward_log() {
        // Upstream: about 1 kHz at an eighth of the height.
        let p = FreqScale::default().pos(1000.0, 24_000.0);
        assert!(p > 0.08 && p < 0.2, "{p}");
        assert!((FreqScale::new(0).pos(12_000.0, 24_000.0) - 0.5).abs() < 1e-9);
    }

    // --- chrome: the frequency zoom (upstream's SpecView, in place)
    #[test]
    fn a_frequency_zoom_keeps_its_anchor_and_narrows_the_scale() {
        let ny = 24_000.0;
        for step in 0..=LOG_STEPS {
            let mut s = FreqScale::new(step);
            let at = 2_000.0;
            let before = s.pos(at, ny);
            let mut v = s.view();
            v.zoom(af2_upstream_app::zoom::freq_wheel_factor(3.0), at, ny);
            s.set_view(&v);
            let (lo, hi) = s.bounds(ny);
            assert!(s.range.is_some() && hi - lo < ny * 0.9, "step {step}: {lo}..{hi}");
            assert!((s.pos(at, ny) - before).abs() < 1e-3, "the anchor stays put");
            // The picture follows: the top row is the zoom's top.
            assert!((s.freq_at(1.0, ny) - hi).abs() < 1e-6);
            // Dragged up the scale, then all the way out again.
            let mut v = s.view();
            v.pan(0.1, ny);
            assert!(v.bounds(ny).0 > lo);
            for _ in 0..30 {
                v.zoom_step(false, None, ny);
            }
            assert!(v.range.is_none(), "step {step}: zoomed all the way out: the whole range, {:?}", v.range);
        }
    }
    // --- end chrome

    #[test]
    fn lut_runs_from_quiet_to_loud() {
        let lut = color_lut();
        assert_eq!(lut[0], 0xFF03_050C);
        assert_eq!(lut[255], 0xFFFF_FFFF);
    }

    #[test]
    fn a_tone_lights_its_row() {
        let rate = 8000;
        let mut buf = AudioBuffer::new(rate, 1, rate as usize);
        for (i, s) in buf.channels[0].iter_mut().enumerate() {
            *s = (2.0 * std::f32::consts::PI * 1000.0 * i as f32 / rate as f32).sin() * 0.5;
        }
        let scale = FreqScale::new(0);
        let rows = 64;
        let img = render(&buf, 0, buf.frames(), 8, rows, 1024, scale, 16);
        assert_eq!(img.len(), 8 * rows);
        // Linear scale: 1 kHz of 4 kHz is a quarter of the way up.
        let row = |y: usize| img[y * 8 + 4] & 0xFF_FFFF;
        let tone_row = rows - 1 - (rows as f64 * 0.25) as usize;
        let bright = |c: u32| (c >> 16) + ((c >> 8) & 0xFF) + (c & 0xFF);
        assert!(bright(row(tone_row)) > 500, "{:x}", row(tone_row));
        assert!(bright(row(2)) < 100, "{:x}", row(2));
    }

    #[test]
    fn a_narrow_tone_shows_on_a_log_scale_too() {
        // 15 kHz at 48 kHz on the most logarithmic scale: rows near the top
        // cover many bins; the tone must still light one.
        let rate = 48_000;
        let mut buf = AudioBuffer::new(rate, 1, rate as usize / 4);
        for (i, s) in buf.channels[0].iter_mut().enumerate() {
            *s = (2.0 * std::f32::consts::PI * 15_000.0 * i as f32 / rate as f32).sin() * 0.5;
        }
        let rows = 100;
        let img = render(&buf, 0, buf.frames(), 4, rows, 2048, FreqScale::new(LOG_STEPS), 1);
        let bright = |c: u32| ((c >> 16) & 0xFF) + ((c >> 8) & 0xFF) + (c & 0xFF);
        let max = (0..rows).map(|y| bright(img[y * 4 + 2])).max().unwrap();
        assert!(max > 600, "{max}");
    }

    #[test]
    fn channels_stack_and_cap() {
        let buf = AudioBuffer::new(8000, 3, 100);
        assert_eq!(render(&buf, 0, 100, 4, 5, 512, FreqScale::default(), 2).len(), 4 * 5 * 2);
    }
}
