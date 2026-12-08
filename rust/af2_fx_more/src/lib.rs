// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.

//! AudiForm2QT's own effects, the kinds a long-time editor's Effects menu
//! has that AudiForm 2 does not: Mastering (EQ, exciter, widener, a touch
//! of room and a loudness maximizer in one), a four-band Multiband
//! Compressor, Distortion (seven curves, oversampled) and the Doppler
//! Shifter (a source passing by or circling round). Written on AudiForm
//! 2's effect framework (`af2_fx::framework`): the same [`EffectInfo`],
//! [`Params`] and [`Processor`], so each runs live in a chain, applies
//! to a file and keeps its presets like AudiForm 2's own, and could join
//! `af2-fx` as it is.

pub mod distortion;
pub mod doppler;
pub mod mastering;
pub mod multiband;
mod presets;
mod util;

pub use af2_fx::{EffectInfo, Params, Processor};
pub use presets::factory;

/// Every effect here, in menu order.
pub fn registry() -> Vec<EffectInfo> {
    vec![mastering::info(), multiband::info(), distortion::info(), doppler::info()]
}

/// The description of effect `id`, when it is one of these.
pub fn info(id: &str) -> Option<EffectInfo> {
    registry().into_iter().find(|i| i.id == id)
}

/// A running processor for effect `id` at `rate` (interleaved stereo).
pub fn build(id: &str, rate: u32, params: &Params) -> Option<Box<dyn Processor>> {
    let rate = rate.max(1);
    Some(match id {
        mastering::ID => Box::new(mastering::Mastering::new(params, rate)),
        multiband::ID => Box::new(multiband::Multiband::new(params, rate)),
        distortion::ID => Box::new(distortion::Distortion::new(params, rate)),
        doppler::ID => Box::new(doppler::Doppler::new(params, rate)),
        _ => return None,
    })
}

#[cfg(test)]
mod tests {
    use super::*;
    use std::collections::BTreeMap;

    pub(crate) fn defaults(id: &str) -> Params {
        Params::resolve(&info(id).unwrap(), &BTreeMap::new())
    }

    /// A stereo tone, interleaved.
    pub(crate) fn tone(rate: u32, secs: f64, hz: f64, amp: f32) -> Vec<f32> {
        let n = (secs * rate as f64) as usize;
        (0..n)
            .flat_map(|i| {
                let s = (2.0 * std::f64::consts::PI * hz * i as f64 / rate as f64).sin() as f32 * amp;
                [s, s]
            })
            .collect()
    }

    pub(crate) fn peak(buf: &[f32]) -> f32 {
        buf.iter().fold(0.0f32, |m, s| m.max(s.abs()))
    }

    pub(crate) fn rms(buf: &[f32]) -> f32 {
        (buf.iter().map(|s| s * s).sum::<f32>() / buf.len().max(1) as f32).sqrt()
    }

    #[test]
    fn every_effect_builds_runs_and_stays_finite_with_every_preset() {
        for i in registry() {
            assert!(!factory(i.id).is_empty(), "{} has presets", i.id);
            let mut sets: Vec<Params> = vec![defaults(i.id)];
            for (name, values) in factory(i.id) {
                for (k, _) in values.iter() {
                    assert!(i.param(k).is_some(), "{}: preset {name} sets unknown {k}", i.id);
                }
                let pairs: Vec<(String, f64)> = values.iter().map(|(k, v)| (k.to_string(), *v)).collect();
                sets.push(Params::from_pairs(&i, &pairs));
            }
            for p in sets {
                for rate in [44_100, 48_000, 96_000] {
                    let mut fx = build(i.id, rate, &p).unwrap();
                    let mut buf = tone(rate, 0.5, 220.0, 0.5);
                    // Some noise too, for the multiband and the exciter.
                    let mut seed = 1u32;
                    for s in buf.iter_mut() {
                        seed = seed.wrapping_mul(1_664_525).wrapping_add(1_013_904_223);
                        *s += ((seed >> 9) as f32 / (1u32 << 23) as f32 - 0.5) * 0.1;
                    }
                    for block in buf.chunks_mut(512) {
                        fx.process(block);
                    }
                    assert!(buf.iter().all(|s| s.is_finite()), "{} at {rate}", i.id);
                    assert!(peak(&buf) < 8.0, "{} at {rate}: {}", i.id, peak(&buf));
                    // Takes its own values back while it plays.
                    assert!(fx.update(&p));
                    fx.reset();
                }
            }
        }
    }
}
