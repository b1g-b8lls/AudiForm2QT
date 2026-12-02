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
/// The lowest frequency the bend toward logarithmic measures from.
const LOG_FLOOR: f64 = 10.0;
/// Where a scale half way to logarithmic or more starts.
const LOG_MIN_HZ: f64 = 30.0;

/// Levels shown: -110 dBFS is darkest, -10 dBFS brightest.
const FLOOR_DB: f32 = -110.0;
const RANGE_DB: f32 = 100.0;

/// The frequency axis: the whole range, bent from linear toward
/// logarithmic by `log_step` (Audiform 1's scale).
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub struct FreqScale {
    pub log_step: u8,
}

impl Default for FreqScale {
    fn default() -> Self {
        FreqScale {
            log_step: DEFAULT_LOG_STEP,
        }
    }
}

impl FreqScale {
    fn bend(&self) -> f64 {
        self.log_step.min(LOG_STEPS) as f64 / LOG_STEPS as f64
    }

    /// The range shown for a file whose Nyquist frequency is `ny`.
    pub fn bounds(&self, ny: f64) -> (f64, f64) {
        let ny = ny.max(MIN_SPAN_HZ);
        let floor = if self.bend() >= 0.5 { LOG_MIN_HZ } else { 0.0 };
        (floor.min(ny - MIN_SPAN_HZ).max(0.0), ny)
    }

    /// (start, top, a): the frequency at height t (0..1) is
    /// `start + (top - start) * expm1(a t) / expm1(a)`.
    fn curve(&self, ny: f64) -> (f64, f64, f64) {
        let (lo, hi) = self.bounds(ny);
        let k = self.bend();
        let l0 = lo.max(LOG_FLOOR);
        let top = hi.max(l0 + 1.0);
        let a = k * (top / l0).ln();
        let start = lo + (l0 - lo) * k;
        (start, top, a)
    }

    /// Where `f` sits on the scale: 0 at the bottom, 1 at the top.
    pub fn pos(&self, f: f64, ny: f64) -> f64 {
        let (start, top, a) = self.curve(ny);
        let lin = (f - start) / (top - start);
        if a < 1e-6 {
            return lin;
        }
        let x = 1.0 + lin * a.exp_m1();
        if x <= 1e-12 {
            return lin.min(-1e-3);
        }
        x.ln() / a
    }

    /// The frequency at `pos` (0 bottom, 1 top).
    pub fn freq_at(&self, pos: f64, ny: f64) -> f64 {
        let (start, top, a) = self.curve(ny);
        if a < 1e-6 {
            return start + (top - start) * pos;
        }
        start + (top - start) * (a * pos).exp_m1() / a.exp_m1()
    }

    /// Scale labels for a scale `px` pixels tall: (frequency, label), at
    /// least `gap` pixels apart, lowest first, chosen as Audiform 1
    /// chooses them (upstream's SpecView::ticks, in Hertz).
    pub fn ticks(&self, ny: f64, px: f32, gap: f32) -> Vec<(f64, String)> {
        let (lo, hi) = self.bounds(ny);
        let y_of = |f: f64| (self.pos(f, ny) as f32) * px;
        let mut kept: Vec<(f64, f32)> = Vec::new();
        if self.log_step == 0 {
            // A straight scale: evenly stepped marks.
            let span = hi - lo;
            let want = ((px / (gap * 2.0)).floor() as f64).max(2.0);
            let raw = span / want;
            let p = 10f64.powf(raw.log10().floor());
            let step = [1.0, 2.0, 5.0, 10.0]
                .iter()
                .map(|m| m * p)
                .find(|s| *s >= raw)
                .unwrap_or(raw);
            let mut f = (lo / step).ceil() * step;
            while f <= hi && kept.len() < 400 {
                let fr = (f * 1000.0).round() / 1000.0;
                let y = y_of(fr);
                if fr > lo && fr < hi && kept.last().is_none_or(|k| (k.1 - y).abs() >= gap) {
                    kept.push((fr, y));
                }
                f += step;
            }
        } else {
            // Bent or log: round steps from coarse to fine, each adding the
            // marks that still fit, only where the whole step fits so the
            // marks stay evenly stepped.
            let span = hi - lo;
            let mut e = hi.max(1.0).log10().ceil() as i32;
            while e >= -2 {
                for m in [5.0, 2.0, 1.0] {
                    let step = m * 10f64.powi(e);
                    if step > hi || span / step > 4000.0 {
                        continue;
                    }
                    let mut i = (lo / step).floor() + 1.0;
                    while i * step < hi {
                        let f = (i * step * 1000.0).round() / 1000.0;
                        i += 1.0;
                        if f <= lo || kept.iter().any(|k| k.0 == f) {
                            continue;
                        }
                        let y = y_of(f);
                        let room = (y_of(f - step) - y).abs().min((y - y_of(f + step)).abs());
                        if room >= gap && kept.iter().all(|k| (k.1 - y).abs() >= gap) {
                            kept.push((f, y));
                        }
                    }
                }
                e -= 1;
            }
            kept.sort_by(|a, b| a.0.total_cmp(&b.0));
        }
        kept.into_iter().map(|(f, _)| (f, hz_label(f))).collect()
    }
}

/// A scale label as Audiform 1 writes it: "1.25k", "12k", "500", "62.5".
pub fn hz_label(f: f64) -> String {
    let trim = |s: String| {
        if s.contains('.') {
            s.trim_end_matches('0').trim_end_matches('.').to_string()
        } else {
            s
        }
    };
    if f >= 1000.0 {
        format!("{}k", trim(format!("{:.2}", f / 1000.0)))
    } else if f < 100.0 {
        trim(format!("{:.1}", f))
    } else {
        format!("{:.0}", f)
    }
}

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
            let s = super::FreqScale { log_step };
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
            let s = FreqScale { log_step: step };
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
        assert!((FreqScale { log_step: 0 }.pos(12_000.0, 24_000.0) - 0.5).abs() < 1e-9);
    }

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
        let scale = FreqScale { log_step: 0 };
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
        let img = render(&buf, 0, buf.frames(), 4, rows, 2048, FreqScale { log_step: LOG_STEPS }, 1);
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
