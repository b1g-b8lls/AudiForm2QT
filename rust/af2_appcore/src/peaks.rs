// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.
// Adapted from AudiForm 2's crates/af2-dsp/src/peaks.rs (the pyramid and
// its lookup), © The Audiform2 contributors, GPL-3.0-or-later.

//! A min/max pyramid so waveforms of long files draw quickly at any zoom,
//! as upstream's, plus what an editor needs on a long file: the channels
//! built side by side, and after an edit of a few seconds only the blocks
//! those seconds touch made again ([`Peaks::update`]) instead of the whole
//! pyramid.

use af2_core::{AudioBuffer, Range};

const BLOCK: usize = 64;
/// Channels longer than this are built on threads of their own.
const PARALLEL: usize = 1 << 20;

type Level = Vec<(f32, f32)>;

#[derive(Debug, Clone, Default)]
pub struct Peaks {
    /// Per channel, per level: (min, max) per block. Level 0 covers
    /// `BLOCK` samples per entry; each next level covers twice as many.
    levels: Vec<Vec<Level>>,
    frames: usize,
}

fn fold(s: &[f32]) -> (f32, f32) {
    s.iter().fold((f32::MAX, f32::MIN), |(lo, hi), &v| (lo.min(v), hi.max(v)))
}

fn fold_pairs(p: &[(f32, f32)]) -> (f32, f32) {
    p.iter().fold((f32::MAX, f32::MIN), |(lo, hi), &(a, b)| (lo.min(a), hi.max(b)))
}

fn build_channel(ch: &[f32]) -> Vec<Level> {
    let mut lv: Vec<Level> = vec![ch.chunks(BLOCK).map(fold).collect()];
    while lv.last().unwrap().len() > 1 {
        let next = lv.last().unwrap().chunks(2).map(fold_pairs).collect();
        lv.push(next);
    }
    lv
}

impl Peaks {
    pub fn build(buf: &AudioBuffer) -> Self {
        let levels = if buf.frames() >= PARALLEL && buf.num_channels() > 1 {
            std::thread::scope(|sc| {
                let hs: Vec<_> = buf.channels.iter().map(|ch| sc.spawn(move || build_channel(ch))).collect();
                hs.into_iter().map(|h| h.join().unwrap_or_default()).collect()
            })
        } else {
            buf.channels.iter().map(|ch| build_channel(ch)).collect()
        };
        Peaks { levels, frames: buf.frames() }
    }

    /// The pyramid of `buf` after only frames `r` changed (same length and
    /// channels as when built): the blocks covering `r` are made again, and
    /// the levels above them. Otherwise built afresh.
    pub fn update(&mut self, buf: &AudioBuffer, r: Range) {
        if buf.frames() != self.frames || buf.num_channels() != self.levels.len() {
            *self = Peaks::build(buf);
            return;
        }
        let r = r.clamp(buf.frames());
        if r.is_empty() {
            return;
        }
        for (ch, lv) in buf.channels.iter().zip(&mut self.levels) {
            let (mut a, mut b) = (r.start / BLOCK, r.end.div_ceil(BLOCK));
            for i in a..b.min(lv[0].len()) {
                lv[0][i] = fold(&ch[i * BLOCK..((i + 1) * BLOCK).min(ch.len())]);
            }
            for l in 1..lv.len() {
                a /= 2;
                b = b.div_ceil(2);
                let (below, here) = lv.split_at_mut(l);
                let prev = &below[l - 1];
                for i in a..b.min(here[0].len()) {
                    here[0][i] = fold_pairs(&prev[2 * i..(2 * i + 2).min(prev.len())]);
                }
            }
        }
    }

    /// (min, max) of `data[start..end]` for channel `ch`, using the raw
    /// samples for short spans and the pyramid for long ones.
    pub fn range(&self, data: &[f32], ch: usize, start: usize, end: usize) -> (f32, f32) {
        let end = end.min(data.len());
        if start >= end {
            return (0.0, 0.0);
        }
        let span = end - start;
        if span <= BLOCK * 2 || ch >= self.levels.len() {
            return fold(&data[start..end]);
        }
        let mut level = 0;
        let mut size = BLOCK;
        while size * 4 <= span && level + 1 < self.levels[ch].len() {
            level += 1;
            size *= 2;
        }
        let lv = &self.levels[ch][level];
        let a = start / size;
        let b = end.div_ceil(size).min(lv.len());
        fold_pairs(&lv[a..b.max(a + 1).min(lv.len())])
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    fn noise(n: usize, ch: usize) -> AudioBuffer {
        let mut b = AudioBuffer::new(48_000, ch, n);
        for (k, c) in b.channels.iter_mut().enumerate() {
            for (i, s) in c.iter_mut().enumerate() {
                *s = (((i + k * 31) * 7919) % 1000) as f32 / 1000.0 - 0.5;
            }
        }
        b
    }

    #[test]
    fn pyramid_matches_raw_scan() {
        let mut b = noise(100_000, 1);
        b.channels[0][54_321] = 0.99;
        let p = Peaks::build(&b);
        let (_, hi) = p.range(&b.channels[0], 0, 0, 100_000);
        assert_eq!(hi, 0.99);
        let (lo, hi) = p.range(&b.channels[0], 0, 10, 50);
        assert_eq!((lo, hi), fold(&b.channels[0][10..50]));
    }

    #[test]
    fn matches_upstream_and_builds_long_channels_side_by_side() {
        let b = noise(PARALLEL + 12_345, 2);
        let ours = Peaks::build(&b);
        let theirs = af2_dsp::peaks::Peaks::build(&b);
        for ch in 0..2 {
            for (s, e) in [(0, b.frames()), (777, 400_000), (PARALLEL - 5000, PARALLEL + 9000), (3, 90)] {
                assert_eq!(ours.range(&b.channels[ch], ch, s, e), theirs.range(&b.channels[ch], ch, s, e));
            }
        }
    }

    #[test]
    fn an_update_of_a_range_equals_a_fresh_build() {
        let mut b = noise(300_001, 2);
        let mut p = Peaks::build(&b);
        let r = Range::new(123_457, 130_003);
        for c in &mut b.channels {
            for s in &mut c[r.start..r.end] {
                *s = -*s * 1.7;
            }
        }
        p.update(&b, r);
        let fresh = Peaks::build(&b);
        assert_eq!(format!("{:?}", p.levels), format!("{:?}", fresh.levels));
        // Another length: built afresh.
        let shorter = noise(1000, 2);
        p.update(&shorter, Range::new(0, 10));
        assert_eq!(p.frames, 1000);
    }
}
