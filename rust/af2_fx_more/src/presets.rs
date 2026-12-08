// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.

//! The presets each effect comes with: a name and the values it changes
//! from the defaults (AudiForm 2's `FactoryPreset` form).

use af2_fx::presets::FactoryPreset;

use crate::{distortion, doppler, mastering, multiband};

/// The presets effect `id` comes with (empty for one that has none).
pub fn factory(id: &str) -> &'static [FactoryPreset] {
    match id {
        mastering::ID => MASTERING,
        multiband::ID => MULTIBAND,
        distortion::ID => DISTORTION,
        doppler::ID => DOPPLER,
        _ => &[],
    }
}

#[rustfmt::skip]
const MASTERING: &[FactoryPreset] = &[
    ("Gentle Polish", &[("low_gain", 1.0), ("high_gain", 1.5), ("exciter", 10.0), ("width", 105.0), ("maximizer", 25.0)]),
    ("Brighten and Widen", &[("high_freq", 8000.0), ("high_gain", 3.0), ("exciter_mode", 0.0), ("exciter", 25.0), ("width", 130.0), ("maximizer", 30.0)]),
    ("Warm Analog", &[("low_freq", 120.0), ("low_gain", 2.0), ("high_gain", -1.5), ("exciter_mode", 2.0), ("exciter", 35.0), ("maximizer", 30.0)]),
    ("Loud and Punchy", &[("low_freq", 80.0), ("low_gain", 2.5), ("peak_freq", 350.0), ("peak_gain", -2.0), ("peak_q", 1.2), ("high_gain", 2.0), ("exciter", 20.0), ("maximizer", 75.0), ("ceiling", -1.0)]),
    ("Streaming Master (-1 dBTP)", &[("low_gain", 1.0), ("high_gain", 1.0), ("exciter", 10.0), ("width", 110.0), ("maximizer", 45.0), ("ceiling", -1.0)]),
    ("CD Master (-0.3 dBTP)", &[("low_gain", 1.5), ("high_gain", 1.5), ("exciter", 15.0), ("width", 110.0), ("maximizer", 60.0), ("ceiling", -0.3)]),
    ("Pop: Shiny", &[("low_gain", 1.5), ("peak_freq", 3000.0), ("peak_gain", 1.5), ("high_freq", 12000.0), ("high_gain", 3.0), ("exciter_mode", 1.0), ("exciter", 25.0), ("width", 120.0), ("maximizer", 60.0)]),
    ("Rock: Thick", &[("low_freq", 90.0), ("low_gain", 2.0), ("peak_freq", 2500.0), ("peak_gain", 2.0), ("high_gain", 1.0), ("exciter_mode", 2.0), ("exciter", 25.0), ("maximizer", 65.0)]),
    ("Hip-Hop: Heavy Low End", &[("low_freq", 60.0), ("low_gain", 4.0), ("peak_freq", 300.0), ("peak_gain", -2.5), ("high_gain", 1.5), ("width", 110.0), ("maximizer", 70.0)]),
    ("EDM: Club", &[("low_freq", 55.0), ("low_gain", 3.5), ("peak_freq", 500.0), ("peak_gain", -2.0), ("high_freq", 11000.0), ("high_gain", 3.0), ("exciter_mode", 0.0), ("exciter", 30.0), ("width", 135.0), ("maximizer", 85.0), ("ceiling", -0.5)]),
    ("Acoustic: Air and Space", &[("low_gain", -1.0), ("high_freq", 12000.0), ("high_gain", 2.5), ("exciter_mode", 1.0), ("exciter", 15.0), ("width", 115.0), ("reverb", 20.0), ("maximizer", 25.0)]),
    ("Jazz: Smooth", &[("low_gain", 1.0), ("peak_freq", 4000.0), ("peak_gain", -1.0), ("high_gain", -0.5), ("exciter_mode", 2.0), ("exciter", 15.0), ("reverb", 15.0), ("maximizer", 20.0)]),
    ("Classical: Light Touch", &[("high_gain", 1.0), ("width", 110.0), ("reverb", 10.0), ("maximizer", 10.0), ("ceiling", -1.0)]),
    ("Lo-Fi Retro", &[("low_freq", 150.0), ("low_gain", -4.0), ("peak_freq", 1200.0), ("peak_gain", 3.0), ("peak_q", 0.7), ("high_freq", 6000.0), ("high_gain", -8.0), ("exciter_mode", 0.0), ("exciter", 40.0), ("width", 70.0), ("maximizer", 40.0)]),
    ("Vinyl Warmth", &[("low_freq", 100.0), ("low_gain", 1.5), ("high_freq", 14000.0), ("high_gain", -3.0), ("exciter_mode", 1.0), ("exciter", 30.0), ("width", 90.0), ("maximizer", 25.0)]),
    ("Voice: Podcast Master", &[("low_freq", 80.0), ("low_gain", -3.0), ("peak_freq", 3500.0), ("peak_gain", 2.0), ("high_gain", 1.0), ("exciter", 10.0), ("width", 0.0), ("maximizer", 55.0), ("ceiling", -1.0)]),
    ("Voice: Radio Ready", &[("low_freq", 120.0), ("low_gain", 1.5), ("peak_freq", 2800.0), ("peak_gain", 2.5), ("high_gain", 2.0), ("exciter_mode", 2.0), ("exciter", 25.0), ("width", 0.0), ("maximizer", 80.0), ("ceiling", -2.0)]),
    ("Audiobook (ACX friendly)", &[("low_freq", 90.0), ("low_gain", -2.0), ("peak_freq", 3000.0), ("peak_gain", 1.0), ("width", 0.0), ("maximizer", 45.0), ("ceiling", -3.0)]),
];

#[rustfmt::skip]
const MULTIBAND: &[FactoryPreset] = &[
    ("Gentle Glue", &[("b1_threshold", -20.0), ("b1_ratio", 1.8), ("b2_threshold", -20.0), ("b2_ratio", 1.6), ("b3_threshold", -22.0), ("b3_ratio", 1.6), ("b4_threshold", -24.0), ("b4_ratio", 1.8), ("output", 1.5)]),
    ("Broadcast", &[("b1_threshold", -28.0), ("b1_ratio", 4.0), ("b1_gain", 3.0), ("b2_threshold", -26.0), ("b2_ratio", 3.5), ("b2_gain", 3.0), ("b3_threshold", -26.0), ("b3_ratio", 3.5), ("b3_gain", 3.5), ("b4_threshold", -28.0), ("b4_ratio", 4.0), ("b4_gain", 3.0), ("ceiling", -1.0)]),
    ("Pop Master", &[("x1", 100.0), ("x2", 800.0), ("x3", 5000.0), ("b1_threshold", -22.0), ("b1_ratio", 2.5), ("b1_gain", 1.5), ("b2_threshold", -20.0), ("b2_ratio", 2.0), ("b3_threshold", -22.0), ("b3_ratio", 2.0), ("b3_gain", 1.0), ("b4_threshold", -24.0), ("b4_ratio", 2.5), ("b4_gain", 2.0), ("ceiling", -1.0)]),
    ("Rock Master", &[("x1", 150.0), ("x2", 1200.0), ("x3", 6000.0), ("b1_threshold", -20.0), ("b1_ratio", 3.0), ("b1_gain", 2.0), ("b2_threshold", -18.0), ("b2_ratio", 2.5), ("b2_gain", 1.0), ("b3_threshold", -18.0), ("b3_ratio", 2.5), ("b3_gain", 1.5), ("b4_threshold", -22.0), ("b4_ratio", 2.0), ("b4_gain", 1.0)]),
    ("Hip-Hop: Locked Low End", &[("x1", 90.0), ("x2", 600.0), ("x3", 5000.0), ("b1_threshold", -26.0), ("b1_ratio", 5.0), ("b1_attack", 30.0), ("b1_release", 300.0), ("b1_gain", 4.0), ("b2_threshold", -20.0), ("b2_ratio", 2.0), ("b3_threshold", -20.0), ("b3_ratio", 2.0), ("b4_threshold", -22.0), ("b4_ratio", 2.0), ("b4_gain", 1.5)]),
    ("EDM: Pumping", &[("x1", 110.0), ("b1_threshold", -30.0), ("b1_ratio", 8.0), ("b1_attack", 5.0), ("b1_release", 120.0), ("b1_gain", 5.0), ("b2_threshold", -24.0), ("b2_ratio", 4.0), ("b2_gain", 3.0), ("b3_threshold", -24.0), ("b3_ratio", 3.0), ("b3_gain", 2.0), ("b4_threshold", -26.0), ("b4_ratio", 3.0), ("b4_gain", 3.0), ("ceiling", -0.5)]),
    ("Classical: Light Control", &[("b1_threshold", -14.0), ("b1_ratio", 1.5), ("b2_threshold", -14.0), ("b2_ratio", 1.4), ("b3_threshold", -14.0), ("b3_ratio", 1.4), ("b4_threshold", -16.0), ("b4_ratio", 1.5), ("ceiling", -1.0)]),
    ("Tame Boomy Lows", &[("x1", 200.0), ("b1_threshold", -30.0), ("b1_ratio", 4.0), ("b1_attack", 15.0), ("b1_release", 200.0), ("b2_ratio", 1.0), ("b3_ratio", 1.0), ("b4_ratio", 1.0)]),
    ("De-Mud (200-500 Hz)", &[("x1", 200.0), ("x2", 500.0), ("b1_ratio", 1.0), ("b2_threshold", -30.0), ("b2_ratio", 4.0), ("b2_attack", 8.0), ("b3_ratio", 1.0), ("b4_ratio", 1.0)]),
    ("Tame Harsh Highs", &[("x3", 3500.0), ("b1_ratio", 1.0), ("b2_ratio", 1.0), ("b3_threshold", -26.0), ("b3_ratio", 3.0), ("b3_attack", 2.0), ("b4_threshold", -30.0), ("b4_ratio", 4.0), ("b4_attack", 1.0), ("b4_release", 60.0)]),
    ("Multiband De-Esser", &[("x3", 5000.0), ("b1_ratio", 1.0), ("b2_ratio", 1.0), ("b3_ratio", 1.0), ("b4_threshold", -36.0), ("b4_ratio", 8.0), ("b4_attack", 0.5), ("b4_release", 50.0), ("limit", 0.0)]),
    ("Podcast Voice", &[("x1", 120.0), ("x2", 900.0), ("x3", 5500.0), ("b1_threshold", -32.0), ("b1_ratio", 4.0), ("b2_threshold", -24.0), ("b2_ratio", 3.0), ("b2_gain", 2.0), ("b3_threshold", -24.0), ("b3_ratio", 3.0), ("b3_gain", 2.5), ("b4_threshold", -30.0), ("b4_ratio", 4.0), ("ceiling", -1.0)]),
    ("Bass Guitar: Even", &[("x1", 80.0), ("x2", 400.0), ("x3", 2500.0), ("b1_threshold", -24.0), ("b1_ratio", 4.0), ("b1_gain", 2.0), ("b2_threshold", -24.0), ("b2_ratio", 4.0), ("b2_gain", 2.0), ("b3_threshold", -22.0), ("b3_ratio", 2.5), ("b4_ratio", 1.0)]),
    ("Drum Bus: Smack", &[("x1", 100.0), ("x2", 1000.0), ("x3", 7000.0), ("b1_threshold", -22.0), ("b1_ratio", 4.0), ("b1_attack", 25.0), ("b1_release", 150.0), ("b1_gain", 3.0), ("b2_threshold", -22.0), ("b2_ratio", 3.0), ("b2_attack", 15.0), ("b2_gain", 2.0), ("b3_threshold", -24.0), ("b3_ratio", 3.0), ("b3_attack", 10.0), ("b3_gain", 2.0), ("b4_threshold", -26.0), ("b4_ratio", 2.0), ("b4_gain", 2.0)]),
    ("Enhance Lows and Highs", &[("b1_threshold", -24.0), ("b1_ratio", 2.0), ("b1_gain", 4.0), ("b2_ratio", 1.0), ("b3_ratio", 1.0), ("b4_threshold", -26.0), ("b4_ratio", 2.0), ("b4_gain", 4.0), ("ceiling", -1.0)]),
];

#[rustfmt::skip]
const DISTORTION: &[FactoryPreset] = &[
    ("Warm Saturation", &[("curve", 0.0), ("drive", 6.0), ("output", -3.0), ("mix", 60.0)]),
    ("Tape Push", &[("curve", 0.0), ("drive", 10.0), ("bias", 10.0), ("tone", 14000.0), ("output", -5.0)]),
    ("Tube Crunch", &[("curve", 2.0), ("drive", 20.0), ("bias", 15.0), ("low_cut", 80.0), ("tone", 7000.0), ("output", -10.0)]),
    ("Hard Clip Edge", &[("curve", 1.0), ("drive", 14.0), ("output", -8.0)]),
    ("Fuzz Box", &[("curve", 3.0), ("drive", 30.0), ("low_cut", 120.0), ("tone", 4500.0), ("output", -14.0)]),
    ("Broken Speaker", &[("curve", 1.0), ("drive", 30.0), ("low_cut", 400.0), ("tone", 3000.0), ("bias", 40.0), ("output", -12.0)]),
    ("Telephone Grit", &[("curve", 0.0), ("drive", 18.0), ("low_cut", 450.0), ("tone", 3200.0), ("output", -6.0)]),
    ("Foldback Synth", &[("curve", 4.0), ("drive", 18.0), ("tone", 9000.0), ("output", -9.0)]),
    ("Octave Up Rectifier", &[("curve", 5.0), ("drive", 6.0), ("low_cut", 100.0), ("output", -6.0)]),
    ("8-bit Console", &[("curve", 6.0), ("drive", 0.0), ("bits", 8.0), ("downsample", 4.0), ("output", -2.0)]),
    ("12-bit Sampler", &[("curve", 6.0), ("drive", 0.0), ("bits", 12.0), ("downsample", 2.0), ("tone", 12000.0), ("output", 0.0)]),
    ("Crushed to Bits", &[("curve", 6.0), ("drive", 3.0), ("bits", 4.0), ("downsample", 10.0), ("output", -6.0)]),
    ("Bass Grit (Parallel)", &[("curve", 2.0), ("drive", 24.0), ("low_cut", 150.0), ("tone", 5000.0), ("mix", 40.0), ("output", -10.0)]),
    ("Drum Smash (Parallel)", &[("curve", 1.0), ("drive", 24.0), ("mix", 35.0), ("output", -12.0)]),
    ("Vocal Grit", &[("curve", 2.0), ("drive", 12.0), ("low_cut", 200.0), ("tone", 9000.0), ("mix", 45.0), ("output", -6.0)]),
    ("Megaphone", &[("curve", 1.0), ("drive", 22.0), ("low_cut", 700.0), ("tone", 2800.0), ("output", -8.0)]),
];

#[rustfmt::skip]
const DOPPLER: &[FactoryPreset] = &[
    ("Car Passing: Left to Right", &[("speed", 70.0), ("distance", 60.0), ("direction", 0.0), ("passes", 5.0)]),
    ("Car Passing: Right to Left", &[("speed", 70.0), ("distance", 60.0), ("direction", 180.0), ("passes", 5.0)]),
    ("Race Car Flyby", &[("speed", 280.0), ("distance", 120.0), ("passes", 4.0)]),
    ("Highway Traffic", &[("speed", 110.0), ("distance", 80.0), ("passes", 12.0), ("repeat", 6.0)]),
    ("Train Passing", &[("speed", 90.0), ("distance", 200.0), ("passes", 20.0)]),
    ("Siren Drive-By", &[("speed", 60.0), ("distance", 100.0), ("passes", 8.0), ("direction", 180.0)]),
    ("Jet Flyover", &[("speed", 800.0), ("distance", 900.0), ("passes", 150.0)]),
    ("Slow Walk Past", &[("speed", 5.0), ("distance", 10.0), ("passes", 1.5)]),
    ("Coming Straight at You", &[("speed", 60.0), ("distance", 80.0), ("direction", -90.0), ("passes", 0.5)]),
    ("Bee Round Your Head", &[("path", 1.0), ("radius", 0.6), ("speed", 12.0), ("start_angle", 90.0)]),
    ("Fly Buzzing Close", &[("path", 1.0), ("radius", 0.3), ("speed", 8.0), ("turn", 1.0)]),
    ("Spinning Speaker", &[("path", 1.0), ("radius", 0.25), ("speed", 25.0), ("center", 2.0), ("volume", 0.0)]),
    ("Merry-Go-Round", &[("path", 1.0), ("radius", 6.0), ("speed", 14.0), ("center", 8.0)]),
    ("Helicopter Circling", &[("path", 1.0), ("radius", 60.0), ("speed", 120.0), ("center", 20.0)]),
    ("Race Track Laps", &[("path", 1.0), ("radius", 80.0), ("speed", 220.0), ("center", 85.0)]),
];
