// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.
// Adapted from AudiForm 2's app/src/spectral_select.rs (the selection
// model, rasterising, harmonics, the edit grid, edits and audition),
// © The Audiform2 contributors, GPL-3.0-or-later.

//! Spectral selections: shapes in time x frequency, and the edits on
//! them. Frequencies are kept on a fixed internal logarithmic axis
//! ([`hz_to_u`]), not on the screen, so a selection stays on the same
//! sounds while the display zooms or changes scale. The screen side
//! (bands, pointer handling, drawing) lives in the Qt frontend.

use std::sync::atomic::{AtomicU64, Ordering};

use af2_core::AudioBuffer;
use af2_dsp::spectral_edit::{edit_channel, Action, Grid};

use crate::spectral::FreqScale;

// ------------------------------------------------------------- model

/// The internal frequency axis: octaves above 50 Hz, roughly (log2 of
/// 1 + f / 50), so it is logarithmic over the audible range and still
/// holds 0 Hz.
pub fn hz_to_u(f: f64) -> f64 {
    (1.0 + f.max(0.0) / 50.0).log2()
}

pub fn u_to_hz(u: f64) -> f64 {
    (u.exp2() - 1.0) * 50.0
}

/// A point of a selection: seconds, and frequency on the internal axis.
#[derive(Debug, Clone, Copy, PartialEq)]
pub struct SPoint {
    pub t: f64,
    pub u: f64,
}

/// One shape of a spectral selection.
#[derive(Debug, Clone, PartialEq)]
pub enum Region {
    /// Two opposite corners.
    Box { a: SPoint, b: SPoint },
    /// A closed outline (even-odd fill).
    Lasso(Vec<SPoint>),
    /// A stroke of round dabs, radius `rt` seconds by `ru` axis units.
    /// `erase`: painted with Alt, it takes its area out of the shapes
    /// drawn before it.
    Brush {
        pts: Vec<SPoint>,
        rt: f64,
        ru: f64,
        erase: bool,
    },
}

impl Region {
    /// (t0, t1, u0, u1) around the shape.
    pub fn bounds(&self) -> Option<(f64, f64, f64, f64)> {
        let (pts, rt, ru): (Vec<SPoint>, f64, f64) = match self {
            Region::Box { a, b } => (vec![*a, *b], 0.0, 0.0),
            Region::Lasso(p) => (p.clone(), 0.0, 0.0),
            Region::Brush { pts, rt, ru, .. } => (pts.clone(), *rt, *ru),
        };
        if pts.is_empty() {
            return None;
        }
        let mut b = (f64::MAX, f64::MIN, f64::MAX, f64::MIN);
        for p in pts {
            b = (b.0.min(p.t), b.1.max(p.t), b.2.min(p.u), b.3.max(p.u));
        }
        Some((b.0 - rt, b.1 + rt, b.2 - ru, b.3 + ru))
    }

    /// An Alt brush stroke, which takes away instead of adding.
    pub fn erases(&self) -> bool {
        matches!(self, Region::Brush { erase: true, .. })
    }

    /// Whether the shape covers anything at all.
    pub fn usable(&self) -> bool {
        match self {
            Region::Box { a, b } => (a.t - b.t).abs() > 1e-9 && (a.u - b.u).abs() > 1e-9,
            Region::Lasso(p) => p.len() >= 3,
            Region::Brush { pts, rt, ru, .. } => !pts.is_empty() && *rt > 0.0 && *ru > 0.0,
        }
    }
}

static NEXT_VERSION: AtomicU64 = AtomicU64::new(1);

/// A document's spectral selection.
#[derive(Debug, Clone, Default, PartialEq)]
pub struct SpecSel {
    pub regions: Vec<Region>,
    /// Changes whenever the selection does (unique across documents).
    pub version: u64,
    /// Per shape: the drawn shape it belongs to and which harmonic of it
    /// it is (1 is the shape as drawn). Shorter than `regions` means the
    /// rest are shapes of their own.
    pub harm: Vec<Tag>,
}

/// Which drawn shape a selection shape comes from, and which harmonic of
/// it it is.
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub struct Tag {
    pub group: u32,
    pub k: u8,
}

static NEXT_GROUP: std::sync::atomic::AtomicU32 = std::sync::atomic::AtomicU32::new(1);

fn new_group() -> u32 {
    NEXT_GROUP.fetch_add(1, Ordering::Relaxed)
}

/// The Harmonics setting: bit k set takes the kth harmonic (bit 1 is the
/// shape as drawn). Only bit 1: off.
pub type HarmSet = u64;
/// Just what is drawn.
pub const HARM_OFF: HarmSet = 1 << 1;
/// Every harmonic, up to the top of the spectrum.
pub const HARM_ALL: HarmSet = !1;

impl SpecSel {
    pub fn is_empty(&self) -> bool {
        self.regions.is_empty()
    }

    pub fn bump(&mut self) {
        self.version = NEXT_VERSION.fetch_add(1, Ordering::Relaxed);
    }

    /// The selection's lowest and highest frequency, in Hz.
    pub fn freq_edges(&self) -> Option<(f64, f64)> {
        let (_, _, u0, u1) = self.bounds()?;
        Some((u_to_hz(u0).max(0.0), u_to_hz(u1).max(0.0)))
    }

    /// Moves the selection's low and high edges to `lo` and `hi` Hz, its
    /// shapes stretched along frequency to fit between them (a box's
    /// edges are simply set).
    pub fn set_freq_edges(&mut self, lo: f64, hi: f64) {
        let Some((_, _, u0, u1)) = self.bounds() else { return };
        let (n0, n1) = (hz_to_u(lo.min(hi)), hz_to_u(lo.max(hi)));
        if n1 - n0 < 1e-6 || u1 - u0 < 1e-9 {
            return;
        }
        let s = (n1 - n0) / (u1 - u0);
        let map = |u: f64| n0 + (u - u0) * s;
        for r in &mut self.regions {
            match r {
                Region::Box { a, b } => {
                    a.u = map(a.u);
                    b.u = map(b.u);
                }
                Region::Lasso(pts) => pts.iter_mut().for_each(|p| p.u = map(p.u)),
                Region::Brush { pts, ru, .. } => {
                    pts.iter_mut().for_each(|p| p.u = map(p.u));
                    *ru *= s;
                }
            }
        }
        self.bump();
    }

    /// Whether any shape adds to the selection (erase strokes alone
    /// select nothing).
    pub fn adds_anything(&self) -> bool {
        self.regions.iter().any(|r| !r.erases() && r.usable())
    }

    /// Whether point `p` is in the selection (in a shape, not erased).
    pub fn covers(&self, p: SPoint) -> bool {
        let mut iv = Vec::new();
        let mut inside = false;
        for r in &self.regions {
            iv.clear();
            row_intervals(r, p.u, &mut iv);
            if iv.iter().any(|&(a, b)| p.t >= a && p.t <= b) {
                inside = !r.erases();
            }
        }
        inside
    }

    /// `harm` as long as `regions` (missing ones: shapes of their own).
    fn fill_tags(&mut self) {
        while self.harm.len() < self.regions.len() {
            self.harm.push(Tag {
                group: new_group(),
                k: 1,
            });
        }
        self.harm.truncate(self.regions.len());
    }

    pub fn clear(&mut self) {
        self.harm.clear();
        if !self.regions.is_empty() {
            self.regions.clear();
            self.bump();
        }
    }

    pub fn push(&mut self, r: Region) {
        self.fill_tags();
        self.harm.push(Tag {
            group: new_group(),
            k: 1,
        });
        self.regions.push(r);
        self.bump();
    }

    /// Drops every shape from `n` on.
    pub fn truncate(&mut self, n: usize) {
        self.regions.truncate(n);
        self.harm.truncate(n);
        self.bump();
    }

    /// Harmonics changed while there is a selection: every drawn shape
    /// gets the harmonics in `set` again (found from whichever of its
    /// shapes is left).
    pub fn set_harmonics(&mut self, set: HarmSet, ny: f64) {
        if self.regions.is_empty() {
            return;
        }
        let set = if set & HARM_ALL == 0 { HARM_OFF } else { set };
        self.fill_tags();
        let mut seen: Vec<u32> = Vec::new();
        let mut drawn: Vec<(u32, Region)> = Vec::new();
        for (r, t) in self.regions.iter().zip(&self.harm) {
            if !seen.contains(&t.group) {
                seen.push(t.group);
                drawn.push((t.group, harmonic_shift(r, t.k.max(1) as f64, 1.0)));
            }
        }
        self.regions.clear();
        self.harm.clear();
        for (group, r) in drawn {
            if set & HARM_OFF != 0 {
                self.regions.push(r.clone());
                self.harm.push(Tag { group, k: 1 });
            }
            for (k, h) in harmonics_of(&r, set, ny) {
                self.regions.push(h);
                self.harm.push(Tag { group, k });
            }
        }
        self.bump();
    }

    /// (t0, t1, u0, u1) around every shape.
    pub fn bounds(&self) -> Option<(f64, f64, f64, f64)> {
        self.regions
            .iter()
            .filter(|r| !r.erases())
            .filter_map(Region::bounds)
            .reduce(|a, b| (a.0.min(b.0), a.1.max(b.1), a.2.min(b.2), a.3.max(b.3)))
    }
}

// --------------------------------------------------------- rasterising

/// Where the horizontal line at `u` crosses `r`: intervals in seconds.
fn row_intervals(r: &Region, u: f64, out: &mut Vec<(f64, f64)>) {
    match r {
        Region::Box { a, b } => {
            if u >= a.u.min(b.u) && u <= a.u.max(b.u) {
                out.push((a.t.min(b.t), a.t.max(b.t)));
            }
        }
        Region::Lasso(pts) => {
            let n = pts.len();
            if n < 3 {
                return;
            }
            let mut xs: Vec<f64> = Vec::new();
            for i in 0..n {
                let (p, q) = (pts[i], pts[(i + 1) % n]);
                if (p.u > u) != (q.u > u) {
                    xs.push(p.t + (u - p.u) * (q.t - p.t) / (q.u - p.u));
                }
            }
            xs.sort_by(f64::total_cmp);
            let (pairs, _) = xs.as_chunks::<2>();
            for w in pairs {
                out.push((w[0], w[1]));
            }
        }
        Region::Brush { pts, rt, ru, .. } => {
            if *rt <= 0.0 || *ru <= 0.0 {
                return;
            }
            // In units of the radius every dab is a unit disc and every
            // step between dabs a capsule.
            let y = u / ru;
            let pt = |p: &SPoint| (p.t / rt, p.u / ru);
            let disc = |(cx, cy): (f64, f64)| -> Option<(f64, f64)> {
                let dy = y - cy;
                (dy.abs() <= 1.0).then(|| {
                    let h = (1.0 - dy * dy).sqrt();
                    (cx - h, cx + h)
                })
            };
            for (i, p) in pts.iter().enumerate() {
                let a = pt(p);
                let mut span = disc(a);
                if i > 0 {
                    let b = pt(&pts[i - 1]);
                    let merge = |s: Option<(f64, f64)>, o: Option<(f64, f64)>| match (s, o) {
                        (Some(s), Some(o)) => Some((s.0.min(o.0), s.1.max(o.1))),
                        (s, None) => s,
                        (None, o) => o,
                    };
                    span = merge(span, disc(b));
                    span = merge(span, strip(a, b, y));
                }
                if let Some((x0, x1)) = span {
                    out.push((x0 * rt, x1 * rt));
                }
            }
        }
    }
}

/// The X range on the line Y = `y` within distance 1 of segment `a`-`b`
/// whose foot falls inside the segment.
fn strip(a: (f64, f64), b: (f64, f64), y: f64) -> Option<(f64, f64)> {
    let (dx, dy) = (b.0 - a.0, b.1 - a.1);
    let len = dx.hypot(dy);
    if len < 1e-12 {
        return None;
    }
    let (ex, ey) = (dx / len, dy / len);
    let (nx, ny) = (-ey, ex);
    // lo <= k * X + c <= hi, solved for X.
    let solve = |k: f64, c: f64, lo: f64, hi: f64| -> Option<(f64, f64)> {
        if k.abs() < 1e-12 {
            (c >= lo && c <= hi).then_some((f64::NEG_INFINITY, f64::INFINITY))
        } else {
            let (p, q) = ((lo - c) / k, (hi - c) / k);
            Some((p.min(q), p.max(q)))
        }
    };
    let across = solve(nx, -nx * a.0 + ny * (y - a.1), -1.0, 1.0)?;
    let along = solve(ex, -ex * a.0 + ey * (y - a.1), 0.0, len)?;
    let (lo, hi) = (across.0.max(along.0), across.1.min(along.1));
    (lo <= hi && lo.is_finite() && hi.is_finite()).then_some((lo, hi))
}

/// Rasterises `regions` onto a grid of `us.len()` rows (frequency on the
/// internal axis) by `times.len()` columns (seconds, ascending): 1 inside,
/// 0 outside, row by row. A shape narrower than a column still marks the
/// nearest column.
pub fn rasterise(regions: &[Region], times: &[f64], us: &[f64]) -> Vec<f32> {
    let cols = times.len();
    let mut out = vec![0.0f32; cols * us.len()];
    if cols == 0 {
        return out;
    }
    let half = if cols > 1 {
        (times[1] - times[0]).abs() / 2.0
    } else {
        f64::INFINITY
    };
    let mut iv = Vec::new();
    for (row, &u) in us.iter().enumerate() {
        // In drawing order, so an erase stroke takes away only what was
        // drawn before it.
        for r in regions {
            iv.clear();
            row_intervals(r, u, &mut iv);
            let set = if r.erases() { 0.0 } else { 1.0 };
            let line = &mut out[row * cols..(row + 1) * cols];
            for &(t0, t1) in &iv {
                let i0 = times.partition_point(|&x| x < t0);
                let i1 = times.partition_point(|&x| x <= t1);
                if i0 < i1 {
                    line[i0..i1].iter_mut().for_each(|v| *v = set);
                } else if t1 >= times[0] - half && t0 <= times[cols - 1] + half {
                    let mid = (t0 + t1) / 2.0;
                    let i = times.partition_point(|&x| x < mid).min(cols - 1);
                    let j = if i > 0 && (times[i - 1] - mid).abs() < (times[i] - mid).abs() {
                        i - 1
                    } else {
                        i
                    };
                    line[j] = set;
                }
            }
        }
    }
    out
}

/// The weight grid for an edit of a file `len` samples long at `rate`,
/// with `fft`-sample frames at 75 % overlap. Frames are taken as inside
/// when their centre is, widened by one hop in time so the frames whose
/// windows reach well into the area take part, then feathered outward
/// (one frame in time, two bins in frequency) for soft edges. The view
/// plays no part, so the grid is the same at any zoom or scale.
pub fn edit_grid(regions: &[Region], rate: f64, len: usize, fft: usize) -> Option<Grid> {
    let usable: Vec<Region> = regions.iter().filter(|r| r.usable()).cloned().collect();
    if usable.is_empty() || len == 0 {
        return None;
    }
    let (t0, t1, _, _) = usable
        .iter()
        .filter_map(Region::bounds)
        .reduce(|a, b| (a.0.min(b.0), a.1.max(b.1), a.2.min(b.2), a.3.max(b.3)))?;
    let probe = Grid::new(fft, 0, 0);
    let (n, hop) = (probe.fft, probe.hop);
    let last = ((len - 1) / hop) as i64;
    let k_lo = (((t0 * rate) / hop as f64).floor() as i64 - 3).clamp(0, last);
    let k_hi = (((t1 * rate) / hop as f64).ceil() as i64 + 3).clamp(0, last);
    if k_hi < k_lo {
        return None;
    }
    let frames = (k_hi - k_lo + 1) as usize;
    let bins = n / 2 + 1;
    let times: Vec<f64> = (0..frames)
        .map(|i| ((k_lo + i as i64) * hop as i64) as f64 / rate)
        .collect();
    let us: Vec<f64> = (0..bins)
        .map(|b| hz_to_u(b as f64 * rate / n as f64))
        .collect();
    // rows = bins, columns = frames.
    let hard = rasterise(&usable, &times, &us);
    let at = |f: i64, b: i64| -> f32 {
        if f < 0 || b < 0 || f >= frames as i64 || b >= bins as i64 {
            0.0
        } else {
            hard[b as usize * frames + f as usize]
        }
    };
    // Widen by one frame each way.
    let wide: Vec<f32> = (0..bins as i64)
        .flat_map(|b| (0..frames as i64).map(move |f| (b, f)))
        .map(|(b, f)| at(f - 1, b).max(at(f, b)).max(at(f + 1, b)))
        .collect();
    let wat = |f: i64, b: i64| -> f32 {
        if f < 0 || b < 0 || f >= frames as i64 || b >= bins as i64 {
            0.0
        } else {
            wide[b as usize * frames + f as usize]
        }
    };
    const FT: [f32; 3] = [0.5, 1.0, 0.5];
    const FF: [f32; 5] = [1.0 / 3.0, 2.0 / 3.0, 1.0, 2.0 / 3.0, 1.0 / 3.0];
    let mut g = Grid::new(n, k_lo, frames);
    for f in 0..frames as i64 {
        for b in 0..bins as i64 {
            let mut w = 0.0f32;
            for (i, ft) in FT.iter().enumerate() {
                for (j, ff) in FF.iter().enumerate() {
                    let v = wat(f + i as i64 - 1, b + j as i64 - 2) * ft * ff;
                    w = w.max(v);
                }
            }
            g.w[f as usize * bins + b as usize] = w;
        }
    }
    Some(g)
}

/// The middle of `r` in Hz (halfway between its lowest and highest).
fn centre_hz(r: &Region) -> Option<f64> {
    let (_, _, u0, u1) = r.bounds()?;
    Some((u_to_hz(u0) + u_to_hz(u1)) / 2.0)
}

/// `r`, which sits at harmonic `from` of some sound, moved to harmonic
/// `to`: the same shape and the same size in Hz, its middle at `to /
/// from` times where it was. (A copy, not a stretched shape.)
fn harmonic_shift(r: &Region, from: f64, to: f64) -> Region {
    let Some(c) = centre_hz(r) else {
        return r.clone();
    };
    shifted(r, 0.0, c / from * (to - from))
}

/// `r` moved `dt` seconds and `dhz` Hz: every point keeps its distance
/// in Hz from the others, so the shape keeps its size in Hz (on a
/// logarithmic display it looks smaller higher up).
pub fn shifted(r: &Region, dt: f64, dhz: f64) -> Region {
    let mv = |p: &SPoint| SPoint {
        t: p.t + dt,
        u: hz_to_u((u_to_hz(p.u) + dhz).max(0.0)),
    };
    match r {
        Region::Box { a, b } => Region::Box { a: mv(a), b: mv(b) },
        Region::Lasso(v) => Region::Lasso(v.iter().map(mv).collect()),
        Region::Brush { pts, rt, ru, erase } => Region::Brush {
            erase: *erase,
            pts: pts.iter().map(mv).collect(),
            rt: *rt,
            // The same height in Hz around each dab's new place.
            ru: {
                let mid = pts.iter().map(|p| p.u).sum::<f64>() / pts.len().max(1) as f64;
                let half = (u_to_hz(mid + ru) - u_to_hz(mid - ru)) / 2.0;
                let m = u_to_hz(mid) + dhz;
                ((hz_to_u(m + half) - hz_to_u((m - half).max(0.0))) / 2.0).max(1e-4)
            },
        },
    }
}

/// Moving the whole selection by dragging inside it.
#[derive(Debug, Clone)]
pub struct Move {
    pub orig: Vec<Region>,
    /// Where the drag began: seconds and Hz.
    pub t: f64,
    pub hz: f64,
}

impl Move {
    /// A drag starting at `p`: Some when `p` is in the selection.
    pub fn begin(sel: &SpecSel, p: SPoint) -> Option<Move> {
        sel.covers(p).then(|| Move {
            orig: sel.regions.clone(),
            t: p.t,
            hz: u_to_hz(p.u),
        })
    }

    /// The selection moved so the point grabbed is at `to`, kept inside a
    /// file `dur` long and below `ny` Hz.
    pub fn moved(&self, to: SPoint, dur: f64, ny: f64) -> Vec<Region> {
        let sel = SpecSel {
            regions: self.orig.clone(),
            ..Default::default()
        };
        let Some((t0, t1, u0, u1)) = sel.bounds() else {
            return self.orig.clone();
        };
        let (lo, hi) = (u_to_hz(u0).max(0.0), u_to_hz(u1));
        let dt = (to.t - self.t).clamp(-t0, (dur - t1).max(-t0));
        let dhz = (u_to_hz(to.u) - self.hz).clamp(-lo, (ny - hi).max(-lo));
        self.orig.iter().map(|r| shifted(r, dt, dhz)).collect()
    }
}

/// A copy of `r` at `k` times its frequency (see [`harmonic_shift`]).
pub fn harmonic(r: &Region, k: f64) -> Region {
    harmonic_shift(r, 1.0, k)
}

/// The harmonics in `set` above the first, each with its number, that
/// still fit below `ny` Hz.
pub fn harmonics_of(r: &Region, set: HarmSet, ny: f64) -> Vec<(u8, Region)> {
    let Some(c) = centre_hz(r) else {
        return Vec::new();
    };
    // A shape down at 0 Hz has no meaningful multiples.
    if c < 10.0 {
        return Vec::new();
    }
    (2..=63u8)
        .filter(|k| set & (1 << k) != 0)
        .map(|k| (k, harmonic(r, k as f64)))
        .take_while(|(_, h)| h.bounds().is_some_and(|b| u_to_hz(b.3) <= ny))
        .collect()
}

impl SpecSel {
    /// Shape `base` (being drawn) followed by its harmonics in `set`, and
    /// nothing after them. The drawn shape stays while drawing, so it can
    /// be seen; [`SpecSel::finish`] drops it if `set` leaves it out.
    pub fn regrow(&mut self, base: usize, set: HarmSet, ny: f64) {
        if set & HARM_ALL & !HARM_OFF == 0 || base >= self.regions.len() {
            return;
        }
        self.fill_tags();
        let group = self.harm[base].group;
        self.regions.truncate(base + 1);
        self.harm.truncate(base + 1);
        self.harm[base].k = 1;
        let more = harmonics_of(&self.regions[base], set, ny);
        for (k, h) in more {
            self.regions.push(h);
            self.harm.push(Tag { group, k });
        }
        self.bump();
    }

    /// Done drawing shape `base`: without the first harmonic in `set`, only
    /// its copies stay.
    pub fn finish(&mut self, base: usize, set: HarmSet) {
        if set & HARM_OFF == 0 && base < self.regions.len() && self.regions.len() > base + 1 {
            self.fill_tags();
            self.regions.remove(base);
            self.harm.remove(base);
            self.bump();
        }
    }
}

/// The outline of a mask (`cols` x `rows`, row 0 at the top) as line
/// segments, in 0..1 across and down. Marching squares through the cells'
/// centres: one outline around everything set, however many shapes made
/// it, with corners cut at 45 degrees.
pub fn outline(mask: &[f32], cols: usize, rows: usize) -> Vec<[(f32, f32); 2]> {
    let on = |c: isize, r: isize| {
        c >= 0
            && r >= 0
            && (c as usize) < cols
            && (r as usize) < rows
            && mask[r as usize * cols + c as usize] > 0.0
    };
    let (w, h) = (cols as f32, rows as f32);
    let mut out = Vec::new();
    for r in -1..rows as isize {
        for c in -1..cols as isize {
            let idx = (on(c, r) as u8) << 3
                | (on(c + 1, r) as u8) << 2
                | (on(c + 1, r + 1) as u8) << 1
                | on(c, r + 1) as u8;
            if idx == 0 || idx == 15 {
                continue;
            }
            let (x, y) = (c as f32, r as f32);
            let top = ((x + 1.0) / w, (y + 0.5) / h);
            let right = ((x + 1.5) / w, (y + 1.0) / h);
            let bottom = ((x + 1.0) / w, (y + 1.5) / h);
            let left = ((x + 0.5) / w, (y + 1.0) / h);
            let mut seg = |a: (f32, f32), b: (f32, f32)| out.push([a, b]);
            match idx {
                1 | 14 => seg(left, bottom),
                2 | 13 => seg(bottom, right),
                3 | 12 => seg(left, right),
                4 | 11 => seg(top, right),
                6 | 9 => seg(top, bottom),
                7 | 8 => seg(left, top),
                5 => {
                    seg(top, right);
                    seg(left, bottom);
                }
                _ => {
                    // 10
                    seg(left, top);
                    seg(bottom, right);
                }
            }
        }
    }
    out
}

/// The edit itself: every channel, one at a time.
#[cfg(test)]
pub fn process(
    buf: &AudioBuffer,
    regions: &[Region],
    fft: usize,
    action: Action,
    progress: &mut dyn FnMut(f32),
) -> Option<AudioBuffer> {
    let all: Vec<usize> = (0..buf.num_channels()).collect();
    process_on(buf, regions, fft, action, &all, progress)
}

/// The edit on the channels `on` only (those switched on, or soloed);
/// the others keep their audio.
pub fn process_on(
    buf: &AudioBuffer,
    regions: &[Region],
    fft: usize,
    action: Action,
    on: &[usize],
    progress: &mut dyn FnMut(f32),
) -> Option<AudioBuffer> {
    let grid = edit_grid(regions, buf.rate as f64, buf.frames(), fft)?;
    let nch = on.len().max(1);
    let mut out = buf.clone();
    let mut changed = false;
    for (i, &ch) in on.iter().enumerate() {
        if ch >= buf.num_channels() {
            continue;
        }
        let mut p = |f: f32| progress((i as f32 + f) / nch as f32);
        if let Some((first, seg)) = edit_channel(&buf.channels[ch], &grid, action, &mut p) {
            out.channels[ch][first..first + seg.len()].copy_from_slice(&seg);
            changed = true;
        }
    }
    changed.then_some(out)
}

/// `buf` with only what the selection covers kept, on the channels in
/// `on`: the original minus the original with the selection removed, so
/// Lasso and Brush shapes follow their mask with the same soft edges
/// the edits use. Everything else is silent.
pub fn isolate(buf: &AudioBuffer, regions: &[Region], fft: usize, on: &[usize]) -> AudioBuffer {
    let mut out = AudioBuffer::new(buf.rate, buf.num_channels(), buf.frames());
    let Some(grid) = edit_grid(regions, buf.rate as f64, buf.frames(), fft) else {
        return out;
    };
    for &ch in on {
        let Some(src) = buf.channels.get(ch) else {
            continue;
        };
        if let Some((first, removed)) = edit_channel(src, &grid, Action::Gain(0.0), &mut |_| {}) {
            for (i, r) in removed.iter().enumerate() {
                out.channels[ch][first + i] = src[first + i] - r;
            }
        }
    }
    out
}

// ------------------------------------------------------------ drawing

/// The spectral selection tools that draw a shape.
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub enum Tool {
    Box,
    Lasso,
    /// Brush Select, and Spot Repair (which paints the same way).
    Brush,
    /// Brush Select with Alt: paints the selection away.
    Erase,
}

/// A shape being drawn: which one it is and the harmonics it takes.
#[derive(Debug, Clone, Copy, PartialEq)]
pub struct Drawing {
    pub tool: Tool,
    pub base: usize,
    pub harmonics: HarmSet,
}

impl SpecSel {
    /// Starts a shape at `p` (a brush with radius `rt` seconds by `ru`
    /// axis units). Without `add` it replaces the selection.
    pub fn begin(
        &mut self,
        tool: Tool,
        p: SPoint,
        rt: f64,
        ru: f64,
        add: bool,
        harmonics: HarmSet,
    ) -> Drawing {
        if !add && tool != Tool::Erase {
            self.clear();
        }
        self.push(match tool {
            Tool::Box => Region::Box { a: p, b: p },
            Tool::Lasso => Region::Lasso(vec![p]),
            Tool::Brush | Tool::Erase => Region::Brush {
                pts: vec![p],
                rt: rt.max(1e-6),
                ru: ru.max(1e-4),
                erase: tool == Tool::Erase,
            },
        });
        Drawing {
            tool,
            base: self.regions.len() - 1,
            harmonics,
        }
    }

    /// The pointer moved to `p`: a box's far corner follows it, a lasso
    /// or stroke gets another point (the caller spaces them out). The
    /// shape's harmonics follow.
    pub fn extend(&mut self, d: &Drawing, p: SPoint, ny: f64) {
        match self.regions.get_mut(d.base) {
            Some(Region::Box { b, .. }) => *b = p,
            Some(Region::Lasso(v)) => v.push(p),
            Some(Region::Brush { pts, .. }) => pts.push(p),
            None => return,
        }
        self.bump();
        self.regrow(d.base, d.harmonics, ny);
    }

    /// Done drawing. A shape that covers nothing goes, harmonics and all.
    /// True when the selection has anything in it afterwards.
    pub fn end(&mut self, d: &Drawing) -> bool {
        if self.regions.get(d.base).is_some_and(|r| !r.usable()) {
            self.truncate(d.base);
        } else {
            self.finish(d.base, d.harmonics);
        }
        if !self.adds_anything() {
            // Erased to nothing (or only erase strokes): no selection.
            self.clear();
        }
        !self.is_empty()
    }

    /// The selection's stretch of time, kept inside a file `dur` long.
    pub fn time_span(&self, dur: f64) -> Option<(f64, f64)> {
        let (t0, t1, _, _) = self.bounds()?;
        let (a, b) = (t0.clamp(0.0, dur), t1.clamp(0.0, dur));
        (b - a > 1e-6).then_some((a, b))
    }
}

/// Which edges of the selection's outline are being dragged.
#[derive(Debug, Clone, Copy, Default, PartialEq, Eq)]
pub struct Edges {
    pub l: bool,
    pub r: bool,
    pub t: bool,
    pub b: bool,
}

impl Edges {
    pub fn any(self) -> bool {
        self.l || self.r || self.t || self.b
    }
}

/// Stretching the whole selection by an edge or corner of its outline.
#[derive(Debug, Clone)]
pub struct Resize {
    pub edges: Edges,
    pub orig: Vec<Region>,
    /// The outline when the drag began: seconds, and heights on the
    /// display (0 bottom, 1 top).
    pub t0: f64,
    pub t1: f64,
    pub f0: f64,
    pub f1: f64,
    scale: FreqScale,
    ny: f64,
}

impl Resize {
    /// Starts stretching `sel` by `edges`, with the display's scale.
    pub fn begin(sel: &SpecSel, edges: Edges, scale: FreqScale, ny: f64) -> Option<Resize> {
        let (t0, t1, u0, u1) = sel.bounds()?;
        edges.any().then(|| Resize {
            edges,
            orig: sel.regions.clone(),
            t0,
            t1,
            f0: scale.pos(u_to_hz(u0), ny),
            f1: scale.pos(u_to_hz(u1), ny),
            scale,
            ny,
        })
    }

    fn unfrac(&self, f: f64) -> f64 {
        hz_to_u(self.scale.freq_at(f.clamp(0.0, 1.0), self.ny))
    }

    fn frac(&self, u: f64) -> f64 {
        self.scale.pos(u_to_hz(u), self.ny)
    }

    /// The selection stretched so the dragged edges sit at time `tt` and
    /// display height `ft` (0 bottom, 1 top); `min_t` is the narrowest
    /// it may get, in seconds.
    pub fn apply(&self, tt: f64, ft: f64, min_t: f64) -> Vec<Region> {
        let ft = ft.clamp(0.0, 1.0);
        let (mut t0, mut t1, mut f0, mut f1) = (self.t0, self.t1, self.f0, self.f1);
        if self.edges.l {
            t0 = tt.min(t1 - min_t);
        }
        if self.edges.r {
            t1 = tt.max(t0 + min_t);
        }
        if self.edges.b {
            f0 = ft.min(f1 - 0.004);
        }
        if self.edges.t {
            f1 = ft.max(f0 + 0.004);
        }
        let st = (t1 - t0) / (self.t1 - self.t0).max(1e-9);
        let sf = (f1 - f0) / (self.f1 - self.f0).max(1e-9);
        let map = |p: &SPoint| SPoint {
            t: t0 + (p.t - self.t0) * st,
            u: self.unfrac(f0 + (self.frac(p.u) - self.f0) * sf),
        };
        self.orig
            .iter()
            .map(|reg| match reg {
                Region::Box { a, b } => Region::Box {
                    a: map(a),
                    b: map(b),
                },
                Region::Lasso(v) => Region::Lasso(v.iter().map(map).collect()),
                Region::Brush { pts, rt, ru, erase } => Region::Brush {
                    erase: *erase,
                    pts: pts.iter().map(map).collect(),
                    rt: (rt * st).max(1e-6),
                    ru: (ru * sf).max(1e-4),
                },
            })
            .collect()
    }
}

/// The selection as a picture for one band of the display: `cols` x
/// `rows` cells (row 0 at the top) over `start .. start + len` seconds,
/// 1 inside, and its outline as segments in 0..1 across and down.
#[allow(clippy::too_many_arguments)]
pub fn picture(
    regions: &[Region],
    start: f64,
    len: f64,
    cols: usize,
    rows: usize,
    scale: FreqScale,
    ny: f64,
) -> (Vec<f32>, Vec<[(f32, f32); 2]>) {
    let times: Vec<f64> = (0..cols)
        .map(|c| start + (c as f64 + 0.5) / cols as f64 * len)
        .collect();
    let us: Vec<f64> = (0..rows)
        .map(|r| {
            let frac = 1.0 - (r as f64 + 0.5) / rows as f64;
            hz_to_u(scale.freq_at(frac, ny))
        })
        .collect();
    let mask = rasterise(regions, &times, &us);
    let lines = outline(&mask, cols, rows);
    (mask, lines)
}

#[cfg(test)]
mod tests {
    use super::*;

    fn sp(t: f64, hz: f64) -> SPoint {
        SPoint { t, u: hz_to_u(hz) }
    }

    #[test]
    fn axis_round_trip() {
        for f in [0.0, 20.0, 440.0, 1000.0, 12_345.0, 24_000.0] {
            assert!((u_to_hz(hz_to_u(f)) - f).abs() < 1e-6);
        }
    }

    #[test]
    fn rasterises_box_lasso_and_brush() {
        let times: Vec<f64> = (0..10).map(|i| i as f64).collect();
        let us: Vec<f64> = (0..10).map(|i| i as f64).collect();
        let p = |t, u| SPoint { t, u };
        let on = |g: &[f32], t: usize, u: usize| g[u * 10 + t] > 0.5;
        let b = rasterise(&[Region::Box { a: p(2.5, 6.5), b: p(5.5, 3.5) }], &times, &us);
        assert!(on(&b, 3, 4) && on(&b, 5, 6) && !on(&b, 2, 4) && !on(&b, 3, 7));
        assert_eq!(b.iter().filter(|v| **v > 0.5).count(), 9);
        // A concave (L-shaped) lasso leaves its notch empty.
        let l = rasterise(
            &[Region::Lasso(vec![
                p(0.5, 0.5),
                p(8.5, 0.5),
                p(8.5, 3.5),
                p(3.5, 3.5),
                p(3.5, 8.5),
                p(0.5, 8.5),
            ])],
            &times,
            &us,
        );
        assert!(on(&l, 1, 1) && on(&l, 7, 2) && on(&l, 2, 7));
        assert!(!on(&l, 6, 6));
        let s = rasterise(
            &[Region::Brush { pts: vec![p(1.0, 5.0), p(8.0, 5.0)], rt: 1.5, ru: 1.5, erase: false }],
            &times,
            &us,
        );
        assert!(on(&s, 4, 5) && on(&s, 4, 4) && on(&s, 4, 6) && on(&s, 0, 5));
        assert!(!on(&s, 4, 7) && !on(&s, 4, 3) && !on(&s, 9, 7));
    }

    #[test]
    fn an_erase_stroke_takes_away_only_what_was_drawn_before_it() {
        let times: Vec<f64> = (0..10).map(|i| i as f64).collect();
        let us = [5.0];
        let p = |t, u| SPoint { t, u };
        let bx = Region::Box { a: p(0.5, 0.5), b: p(8.5, 8.5) };
        let erase = Region::Brush { pts: vec![p(4.0, 5.0)], rt: 0.6, ru: 1.2, erase: true };
        let m = rasterise(&[bx.clone(), erase.clone()], &times, &us);
        assert_eq!(&m[2..7], &[1.0, 1.0, 0.0, 1.0, 1.0]);
        assert_eq!(m[4], 0.0);
        assert_eq!(m[2], 1.0);
        // Drawn after the erase stroke, a box is whole.
        let m = rasterise(&[erase.clone(), bx.clone()], &times, &us);
        assert_eq!(m[4], 1.0);
        let mut sel = SpecSel::default();
        sel.push(bx);
        sel.push(erase);
        assert!(sel.adds_anything());
        assert!(sel.covers(p(2.0, 5.0)) && !sel.covers(p(4.0, 5.0)));
        // The bounds are the box's: the stroke adds nothing.
        assert_eq!(sel.bounds().unwrap().0, 0.5);
        // Erasing alone leaves nothing.
        let mut only = SpecSel::default();
        let d = only.begin(Tool::Erase, p(3.0, 3.0), 1.0, 1.0, false, HARM_OFF);
        only.extend(&d, p(4.0, 3.0), 20_000.0);
        assert!(!only.end(&d));
        assert!(only.is_empty());
    }

    #[test]
    fn typed_edges_move_a_box_and_stretch_other_shapes() {
        let mut sel = SpecSel::default();
        sel.push(Region::Box { a: sp(0.1, 1000.0), b: sp(0.5, 4000.0) });
        let (lo, hi) = sel.freq_edges().unwrap();
        assert!((lo - 1000.0).abs() < 1e-6 && (hi - 4000.0).abs() < 1e-6);
        let v = sel.version;
        sel.set_freq_edges(200.0, 8000.0);
        assert_ne!(sel.version, v, "the picture redraws");
        let (lo, hi) = sel.freq_edges().unwrap();
        assert!((lo - 200.0).abs() < 1e-6 && (hi - 8000.0).abs() < 1e-6, "{lo} {hi}");
        let (t0, t1, _, _) = sel.bounds().unwrap();
        assert_eq!((t0, t1), (0.1, 0.5));
        sel.push(Region::Brush { pts: vec![sp(0.2, 500.0)], rt: 0.01, ru: 0.2, erase: false });
        sel.set_freq_edges(100.0, 10_000.0);
        let (lo, hi) = sel.freq_edges().unwrap();
        assert!((lo - 100.0).abs() < 1e-6 && (hi - 10_000.0).abs() < 1e-6, "{lo} {hi}");
    }

    #[test]
    fn a_moved_selection_keeps_its_size_in_hz_and_stays_inside() {
        let mut sel = SpecSel::default();
        sel.push(Region::Box { a: sp(1.0, 1000.0), b: sp(2.0, 2000.0) });
        assert!(Move::begin(&sel, sp(0.5, 1500.0)).is_none(), "outside: no move");
        let mv = Move::begin(&sel, sp(1.5, 1500.0)).unwrap();
        let regions = mv.moved(sp(2.5, 5500.0), 10.0, 24_000.0);
        let moved = SpecSel { regions, ..Default::default() };
        let (t0, t1, _, _) = moved.bounds().unwrap();
        let (lo, hi) = moved.freq_edges().unwrap();
        assert!((t0 - 2.0).abs() < 1e-9 && (t1 - 3.0).abs() < 1e-9);
        assert!((lo - 5000.0).abs() < 1e-6 && (hi - 6000.0).abs() < 1e-6, "{lo} {hi}");
        // Dragged far off: stops at the start and the top.
        let regions = mv.moved(sp(-50.0, 90_000.0), 10.0, 24_000.0);
        let moved = SpecSel { regions, ..Default::default() };
        let (t0, t1, _, _) = moved.bounds().unwrap();
        let (_, hi) = moved.freq_edges().unwrap();
        assert!(t0.abs() < 1e-9 && (t1 - 1.0).abs() < 1e-9);
        assert!(hi <= 24_000.0 + 1e-6, "{hi}");
    }

    #[test]
    fn edits_leave_the_channels_switched_off_alone() {
        let n = 48_000;
        let tone: Vec<f32> = (0..n)
            .map(|i| (i as f32 * 2.0 * std::f32::consts::PI * 1000.0 / 48_000.0).sin() * 0.5)
            .collect();
        let mut buf = AudioBuffer::new(48_000, 3, n);
        for ch in &mut buf.channels {
            ch.copy_from_slice(&tone);
        }
        let sel = vec![Region::Box { a: sp(0.25, 500.0), b: sp(0.75, 2000.0) }];
        let out = process_on(&buf, &sel, 2048, Action::Gain(0.0), &[1], &mut |_| {}).unwrap();
        assert_eq!(out.channels[0], buf.channels[0]);
        assert_eq!(out.channels[2], buf.channels[2]);
        assert_ne!(out.channels[1], buf.channels[1]);
    }

    #[test]
    fn overlapping_shapes_share_one_outline() {
        let (cols, rows) = (12, 8);
        let mut mask = vec![0.0f32; cols * rows];
        for r in 2..6 {
            for c in (2..8).chain(5..11) {
                mask[r * cols + c] = 1.0;
            }
        }
        let segs = outline(&mask, cols, rows);
        assert!(!segs.is_empty());
        for [a, b] in &segs {
            let (x, y) = ((a.0 + b.0) / 2.0 * cols as f32, (a.1 + b.1) / 2.0 * rows as f32);
            assert!(!(x > 5.5 && x < 7.5 && y > 3.0 && y < 5.0), "line in the overlap");
        }
        let key = |p: (f32, f32)| ((p.0 * 1000.0).round() as i32, (p.1 * 1000.0).round() as i32);
        let mut count = std::collections::HashMap::new();
        for [a, b] in &segs {
            *count.entry(key(*a)).or_insert(0) += 1;
            *count.entry(key(*b)).or_insert(0) += 1;
        }
        assert!(count.values().all(|n| *n == 2), "closed");
    }

    #[test]
    fn harmonics_sit_at_whole_multiples() {
        let set = |ks: &[u32]| ks.iter().fold(0u64, |s, k| s | (1u64 << k));
        let r = Region::Box { a: sp(1.0, 200.0), b: sp(2.0, 220.0) };
        let h = harmonics_of(&r, set(&[1, 3, 5]), 24_000.0);
        assert_eq!(h.iter().map(|(k, _)| *k).collect::<Vec<_>>(), vec![3, 5]);
        for (k, reg) in &h {
            let (t0, t1, u0, u1) = reg.bounds().unwrap();
            let n = *k as f64;
            assert_eq!((t0, t1), (1.0, 2.0));
            assert!((u_to_hz(u0) - (210.0 * n - 10.0)).abs() < 1e-6);
            assert!((u_to_hz(u1) - (210.0 * n + 10.0)).abs() < 1e-6);
        }
        assert_eq!(harmonics_of(&r, HARM_ALL, 24_000.0).len(), 62);
        assert_eq!(harmonics_of(&r, HARM_ALL, 2_000.0).len(), 8);
        assert!(harmonics_of(&r, HARM_OFF, 24_000.0).is_empty());
        let mut sel = SpecSel::default();
        sel.push(r.clone());
        sel.regrow(0, set(&[1, 2, 3]), 24_000.0);
        sel.regrow(0, set(&[1, 2, 3]), 24_000.0);
        assert_eq!(sel.regions.len(), 3, "regrowing replaces");
        sel.finish(0, set(&[2, 3]));
        assert_eq!(sel.regions.len(), 2);
        sel.set_harmonics(set(&[1, 4]), 24_000.0);
        assert_eq!(sel.regions.len(), 2);
        let (_, _, u0, u1) = sel.regions[0].bounds().unwrap();
        assert!((u_to_hz(u0) - 200.0).abs() < 1e-6 && (u_to_hz(u1) - 220.0).abs() < 1e-6);
    }

    #[test]
    fn drawing_a_box_with_harmonics_then_a_click_leaves_nothing() {
        let mut sel = SpecSel::default();
        let set = (1u64 << 1) | (1u64 << 2);
        let d = sel.begin(Tool::Box, sp(1.0, 200.0), 0.0, 0.0, false, set);
        sel.extend(&d, sp(2.0, 220.0), 24_000.0);
        assert!(sel.end(&d));
        assert_eq!(sel.regions.len(), 2, "the box and its octave");
        // Shift adds; a click (no area) adds nothing and keeps the rest.
        let d = sel.begin(Tool::Box, sp(3.0, 500.0), 0.0, 0.0, true, HARM_OFF);
        assert!(sel.end(&d));
        assert_eq!(sel.regions.len(), 2);
        // Without Shift a click clears.
        let d = sel.begin(Tool::Lasso, sp(3.0, 500.0), 0.0, 0.0, false, HARM_OFF);
        assert!(!sel.end(&d));
    }

    #[test]
    fn dragging_an_edge_stretches_the_whole_selection() {
        let scale = FreqScale { log_step: 1 };
        let ny = 24_000.0;
        let mut sel = SpecSel::default();
        sel.push(Region::Box { a: sp(2.0, 500.0), b: sp(4.0, 1000.0) });
        sel.push(Region::Box { a: sp(3.0, 2000.0), b: sp(6.0, 3000.0) });
        let right = Edges { r: true, ..Edges::default() };
        let rz = Resize::begin(&sel, right, scale, ny).unwrap();
        let out = rz.apply(8.0, 0.5, 0.01);
        let (b0, b1) = (out[0].bounds().unwrap(), out[1].bounds().unwrap());
        assert!((b0.0 - 2.0).abs() < 1e-9 && (b0.1 - 5.0).abs() < 1e-6, "{b0:?}");
        assert!((b1.1 - 8.0).abs() < 1e-6);
        assert!((u_to_hz(b0.2) - 500.0).abs() < 1e-3 && (u_to_hz(b1.3) - 3000.0).abs() < 1e-3);
        let top = Edges { t: true, ..Edges::default() };
        let rz = Resize::begin(&sel, top, scale, ny).unwrap();
        let out = rz.apply(5.0, scale.pos(6000.0, ny), 0.01);
        let all = out
            .iter()
            .filter_map(Region::bounds)
            .fold((f64::MAX, f64::MIN), |a, b| (a.0.min(b.2), a.1.max(b.3)));
        assert!((u_to_hz(all.1) - 6000.0).abs() < 30.0, "top {}", u_to_hz(all.1));
        assert!((u_to_hz(all.0) - 500.0).abs() < 1e-3, "bottom stays");
    }

    #[test]
    fn edit_grid_has_a_solid_middle_and_soft_edges() {
        let rate = 48_000.0;
        let r = Region::Box { a: sp(0.5, 800.0), b: sp(1.0, 1600.0) };
        let g = edit_grid(&[r], rate, 96_000, 2048).unwrap();
        let bin = |hz: f64| (hz * 2048.0 / rate).round() as usize;
        let frame = |t: f64| (t * rate / g.hop as f64).round() as i64;
        assert_eq!(g.at(frame(0.75), bin(1200.0)), 1.0);
        assert_eq!(g.at(frame(0.75), bin(3000.0)), 0.0);
        assert_eq!(g.at(frame(0.2), bin(1200.0)), 0.0);
        let top = (1600.0 * 2048.0 / rate).floor() as usize;
        let w = g.at(frame(0.75), top + 2);
        assert!(w > 0.0 && w < 1.0, "{w}");
    }

    fn two_tones(rate: u32, n: usize, f1: f64, f2: f64) -> AudioBuffer {
        let tone = |f: f64, i: usize| (std::f64::consts::TAU * f * i as f64 / rate as f64).sin();
        let ch: Vec<f32> = (0..n).map(|i| (0.3 * tone(f1, i) + 0.3 * tone(f2, i)) as f32).collect();
        AudioBuffer { rate, channels: vec![ch.clone(), ch] }
    }

    fn level(x: &[f32], rate: u32, hz: f64, from: usize, to: usize) -> f64 {
        let (mut s, mut c) = (0.0, 0.0);
        for (i, &v) in x.iter().enumerate().take(to).skip(from) {
            let ph = std::f64::consts::TAU * hz * i as f64 / rate as f64;
            s += v as f64 * ph.sin();
            c += v as f64 * ph.cos();
        }
        2.0 * f64::hypot(s, c) / (to - from) as f64
    }

    #[test]
    fn process_edits_every_channel_and_keeps_the_rest() {
        let rate = 48_000;
        let buf = two_tones(rate, 96_000, 1000.0, 7000.0);
        let sel = [Region::Box { a: sp(0.8, 700.0), b: sp(1.2, 1400.0) }];
        let out = process(&buf, &sel, 2048, Action::Gain(0.0), &mut |_| {}).unwrap();
        for ch in 0..2 {
            assert_eq!(&out.channels[ch][..20_000], &buf.channels[ch][..20_000]);
            assert_eq!(&out.channels[ch][80_000..], &buf.channels[ch][80_000..]);
            assert!(level(&out.channels[ch], rate, 1000.0, 46_000, 50_000) < 0.003);
            assert!((level(&out.channels[ch], rate, 7000.0, 46_000, 50_000) - 0.3).abs() < 0.003);
        }
    }

    #[test]
    fn isolate_keeps_only_the_selected_band_and_channels() {
        let rate = 48_000;
        let n = rate as usize;
        let buf = two_tones(rate, n, 200.0, 5000.0);
        let sel = [Region::Box { a: sp(0.25, 3500.0), b: sp(0.75, 7000.0) }];
        let out = isolate(&buf, &sel, 2048, &[0]);
        assert!(out.channels[1].iter().all(|v| *v == 0.0));
        assert!(out.channels[0][..4000].iter().all(|v| v.abs() < 1e-6));
        assert!(level(&out.channels[0], rate, 5000.0, 20_000, 28_000) > 0.25);
        assert!(level(&out.channels[0], rate, 200.0, 20_000, 28_000) < 0.02);
    }

    #[test]
    fn picture_marks_the_box_in_its_band() {
        let scale = FreqScale { log_step: 0 };
        let sel = [Region::Box { a: sp(2.0, 6000.0), b: sp(4.0, 18_000.0) }];
        // 10 s over 10 columns, 0..24 kHz over 4 rows (linear).
        let (mask, lines) = picture(&sel, 0.0, 10.0, 10, 4, scale, 24_000.0);
        let on = |c: usize, r: usize| mask[r * 10 + c] > 0.0;
        // Rows (top first) centre on 21, 15, 9 and 3 kHz.
        assert!(on(2, 1) && on(3, 2) && !on(3, 0) && !on(3, 3) && !on(5, 1));
        assert!(!lines.is_empty());
    }
}
