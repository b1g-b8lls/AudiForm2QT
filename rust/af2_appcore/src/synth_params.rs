// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.
// The controls, their sections and ranges from AudiForm 2's
// app/src/synth_ui.rs, © The Audiform2 contributors, GPL-3.0-or-later.

//! The built-in synth's controls as a table, for a window built from it:
//! each with its section, label, range and where it lives in the
//! instrument (read and written through its saved form, so every field is
//! reached the same way), and the drum kit's per-part level and tuning.

use af2_core::drums::{DrumMix, DrumPart, PartSetup};
use af2_core::midi::Instrument;
use serde_json::Value;

#[derive(Debug, Clone, PartialEq)]
pub enum Kind {
    /// A number: min, max, default, log scale.
    Num(f64, f64, f64, bool),
    /// A whole number: min, max.
    Int(i64, i64),
    /// One of these (as saved), with "" for none where allowed.
    Choice(&'static [&'static str]),
    Toggle,
}

#[derive(Debug, Clone, PartialEq)]
pub struct Param {
    pub section: &'static str,
    pub key: &'static str,
    pub label: &'static str,
    /// "attack" for the instrument's own field, "ext.sub" for the newer ones.
    pub path: &'static str,
    pub kind: Kind,
}

const WAVES: &[&str] = &["Sine", "Triangle", "Saw", "Square", "Pulse"];
const WAVES_OFF: &[&str] = &["", "Sine", "Triangle", "Saw", "Square", "Pulse"];

macro_rules! num {
    ($sec:expr, $key:expr, $label:expr, $path:expr, $lo:expr, $hi:expr, $def:expr, $log:expr) => {
        Param { section: $sec, key: $key, label: $label, path: $path, kind: Kind::Num($lo, $hi, $def, $log) }
    };
}

/// Every control, in the window's order (upstream's sections).
pub fn params() -> Vec<Param> {
    use Kind::*;
    vec![
        Param { section: "Oscillator 1", key: "wave", label: "Wave", path: "wave", kind: Choice(WAVES) },
        Param { section: "Oscillator 1", key: "o1oct", label: "Octave", path: "ext.osc1_octave", kind: Int(-3, 3) },
        Param { section: "Oscillator 1", key: "o1semi", label: "Semi", path: "ext.osc1_semi", kind: Int(-12, 12) },
        num!("Oscillator 1", "o1fine", "Fine", "ext.osc1_fine", -50.0, 50.0, 0.0, false),
        num!("Oscillator 1", "o1lvl", "Level", "ext.osc1_level", 0.0, 1.0, 1.0, false),
        num!("Oscillator 1", "pw", "Pulse Width", "ext.pw", 0.05, 0.95, 0.5, false),
        Param { section: "Oscillator 2", key: "o2wave", label: "Wave", path: "ext.osc2_wave", kind: Choice(WAVES_OFF) },
        Param { section: "Oscillator 2", key: "o2oct", label: "Octave", path: "ext.osc2_octave", kind: Int(-3, 3) },
        Param { section: "Oscillator 2", key: "o2semi", label: "Semi", path: "ext.osc2_semi", kind: Int(-12, 12) },
        num!("Oscillator 2", "o2fine", "Detune", "detune", -50.0, 50.0, 7.0, false),
        num!("Oscillator 2", "o2lvl", "Level", "ext.osc2_level", 0.0, 1.0, 0.0, false),
        Param { section: "Oscillator 2", key: "sync", label: "Hard Sync", path: "ext.sync", kind: Toggle },
        num!("Oscillator 2", "sweep", "Sync Sweep", "ext.osc2_env", -24.0, 24.0, 0.0, false),
        num!("Tone", "sub", "Sub", "ext.sub", 0.0, 1.0, 0.0, false),
        num!("Tone", "noise", "Noise", "ext.noise", 0.0, 1.0, 0.0, false),
        num!("Tone", "air", "Air", "ext.air", 0.0, 1.0, 0.0, false),
        num!("Tone", "fm", "FM", "ext.fm", 0.0, 8.0, 0.0, false),
        num!("Tone", "fmr", "FM Ratio", "ext.fm_ratio", 0.5, 8.0, 1.0, false),
        num!("Tone", "fm2", "FM 2", "ext.fm2", 0.0, 8.0, 0.0, false),
        num!("Tone", "fmd", "FM Decay", "ext.fm_decay", 0.02, 5.0, 1.0, true),
        Param { section: "Filter", key: "ftype", label: "Type", path: "ext.filter_type", kind: Choice(&["LowPass", "HighPass", "BandPass"]) },
        Param { section: "Filter", key: "fkind", label: "Model", path: "ext.filter_kind", kind: Choice(&["Classic", "Ladder"]) },
        num!("Filter", "cut", "Cutoff", "cutoff", 40.0, 18_000.0, 6000.0, true),
        num!("Filter", "res", "Resonance", "resonance", 0.0, 1.0, 0.15, false),
        num!("Filter", "drive", "Drive", "ext.drive", 0.0, 1.0, 0.0, false),
        num!("Filter", "lowcut", "Low Cut", "ext.low_cut", 0.0, 5000.0, 0.0, true),
        num!("Filter", "fenv", "Env Amount", "ext.filter_env", -6.0, 6.0, 0.0, false),
        num!("Filter", "ktrk", "Key Track", "ext.key_track", 0.0, 1.0, 0.0, false),
        num!("Filter", "fvel", "Velocity", "ext.vel_filter", 0.0, 4.0, 0.0, false),
        num!("Amp", "gain", "Level", "gain_db", -40.0, 6.0, -10.0, false),
        num!("Amp", "vel", "Velocity", "ext.velocity", 0.0, 1.0, 1.0, false),
        num!("Amp", "curve", "Curve", "ext.env_curve", 0.0, 1.0, 0.0, false),
        num!("Amp", "accent", "Accent", "ext.accent", 0.0, 1.0, 0.0, false),
        num!("Amp Envelope", "aa", "Attack", "attack", 0.001, 4.0, 0.005, true),
        num!("Amp Envelope", "ad", "Decay", "decay", 0.01, 6.0, 0.25, true),
        num!("Amp Envelope", "as", "Sustain", "sustain", 0.0, 1.0, 0.7, false),
        num!("Amp Envelope", "ar", "Release", "release", 0.01, 8.0, 0.25, true),
        num!("Filter Envelope", "fa", "Attack", "ext.f_attack", 0.001, 4.0, 0.005, true),
        num!("Filter Envelope", "fd", "Decay", "ext.f_decay", 0.01, 6.0, 0.4, true),
        num!("Filter Envelope", "fs", "Sustain", "ext.f_sustain", 0.0, 1.0, 0.0, false),
        num!("Filter Envelope", "fr", "Release", "ext.f_release", 0.01, 8.0, 0.3, true),
        Param { section: "LFO", key: "lshape", label: "Shape", path: "ext.lfo_shape", kind: Choice(&["Sine", "Triangle", "Square", "Saw", "SampleHold"]) },
        num!("LFO", "lrate", "Rate", "ext.lfo_rate", 0.05, 30.0, 5.0, true),
        num!("LFO", "ldepth", "Depth", "ext.lfo_depth", 0.0, 1.0, 0.0, false),
        num!("LFO", "lwheel", "Mod Wheel", "ext.wheel_depth", 0.0, 1.0, 1.0, false),
        num!("LFO", "lpitch", "Pitch", "ext.lfo_pitch", 0.0, 12.0, 0.5, false),
        num!("LFO", "lfilt", "Filter", "ext.lfo_filter", 0.0, 4.0, 0.0, false),
        num!("LFO", "lpwm", "PWM", "ext.lfo_pwm", 0.0, 0.45, 0.0, false),
        num!("LFO", "lamp", "Amp", "ext.lfo_amp", 0.0, 1.0, 0.0, false),
        Param { section: "Voice", key: "mode", label: "Mode", path: "ext.mode", kind: Choice(&["Poly", "Mono", "Legato"]) },
        // --- p2-instr: upstream's Voices and Unison dials
        Param { section: "Voice", key: "voices", label: "Voices", path: "ext.voices", kind: Int(1, af2_core::synth_model::MAX_VOICES as i64) },
        // --- end p2-instr
        num!("Voice", "glide", "Glide", "ext.glide", 0.0, 2.0, 0.0, false),
        // --- p2-instr
        Param { section: "Voice", key: "unison", label: "Unison", path: "ext.unison", kind: Int(1, af2_core::synth_model::MAX_UNISON as i64) },
        // --- end p2-instr
        num!("Voice", "spread", "Spread", "ext.spread", 0.0, 60.0, 15.0, false),
        num!("Voice", "width", "Width", "ext.width", 0.0, 1.0, 0.5, false),
        num!("Voice", "bend", "Bend Range", "ext.bend_range", 0.0, 24.0, 2.0, false),
        num!("Effects", "chorus", "Chorus Mix", "ext.chorus", 0.0, 1.0, 0.0, false),
        num!("Effects", "crate", "Chorus Rate", "ext.chorus_rate", 0.05, 5.0, 0.5, true),
        num!("Effects", "cdepth", "Chorus Depth", "ext.chorus_depth", 0.0, 1.0, 0.5, false),
        num!("Effects", "echo", "Echo Mix", "ext.echo", 0.0, 1.0, 0.0, false),
        num!("Effects", "etime", "Echo Time", "ext.echo_time", 0.02, 2.0, 0.375, true),
        num!("Effects", "efb", "Echo Feedback", "ext.echo_feedback", 0.0, 0.9, 0.35, false),
        num!("Effects", "analog", "Analog", "ext.analog", 0.0, 1.0, 0.0, false),
        num!("Effects", "cbits", "Crush Bits", "ext.crush_bits", 0.0, 16.0, 0.0, false),
        num!("Effects", "cdown", "Downsample", "ext.crush_down", 1.0, 32.0, 1.0, true),
    ]
}

/// The instrument as a JSON value with every newer control present.
fn value_of(inst: &Instrument) -> Value {
    let mut v = serde_json::to_value(inst).unwrap_or(Value::Null);
    if let (Value::Object(o), Ok(ext)) = (&mut v, serde_json::to_value(inst.ext)) {
        o.insert("ext".into(), ext);
    }
    v
}

fn at<'a>(v: &'a Value, path: &str) -> &'a Value {
    path.split('.').fold(v, |v, k| &v[k])
}

/// Control `key`'s value as text: a number, a choice ("" for none) or
/// "true"/"false".
pub fn get(inst: &Instrument, key: &str) -> Option<String> {
    let p = params().into_iter().find(|p| p.key == key)?;
    let v = value_of(inst);
    Some(match at(&v, p.path) {
        Value::Null => String::new(),
        Value::String(s) => s.clone(),
        Value::Bool(b) => b.to_string(),
        Value::Number(n) => n.to_string(),
        other => other.to_string(),
    })
}

/// Sets control `key` from text (as [`get`] gives it), kept to its range.
pub fn set(inst: &mut Instrument, key: &str, text: &str) -> bool {
    let Some(p) = params().into_iter().find(|p| p.key == key) else { return false };
    let new = match &p.kind {
        Kind::Num(lo, hi, _, _) => match text.parse::<f64>() {
            Ok(x) => serde_json::json!(x.clamp(*lo, *hi)),
            Err(_) => return false,
        },
        Kind::Int(lo, hi) => match text.parse::<i64>() {
            Ok(x) => serde_json::json!(x.clamp(*lo, *hi)),
            Err(_) => return false,
        },
        Kind::Choice(opts) => {
            if !opts.contains(&text) {
                return false;
            }
            if text.is_empty() { Value::Null } else { Value::String(text.into()) }
        }
        Kind::Toggle => Value::Bool(text == "true"),
    };
    let mut v = value_of(inst);
    let mut slot = &mut v;
    let mut keys = p.path.split('.').peekable();
    while let Some(k) = keys.next() {
        if keys.peek().is_none() {
            slot[k] = new;
            break;
        }
        slot = &mut slot[k];
    }
    match serde_json::from_value::<Instrument>(v) {
        Ok(i) => {
            *inst = i;
            true
        }
        Err(_) => false,
    }
}

/// The drum parts' names.
pub fn drum_parts() -> Vec<&'static str> {
    DrumPart::ALL.iter().map(|p| p.name()).collect()
}

/// Part `part`'s level (dB) and tuning (semitones).
pub fn drum_part(mix: &DrumMix, part: usize) -> (f32, f32) {
    DrumPart::ALL.get(part).map_or((0.0, 0.0), |&p| {
        let s = mix.part(p);
        (s.level_db, s.tune)
    })
}

pub fn set_drum_part(mix: &mut DrumMix, part: usize, level_db: f32, tune: f32) {
    if let Some(&p) = DrumPart::ALL.get(part) {
        let s = mix.part_mut(p);
        s.level_db = level_db.clamp(PartSetup::LEVEL_MIN, PartSetup::LEVEL_MAX);
        s.tune = tune.clamp(-PartSetup::TUNE_MAX, PartSetup::TUNE_MAX);
    }
}

/// The kit (its index in `DrumKit::ALL`) part `part` comes from when the
/// preset is `kit`; -1 for no such part.
pub fn drum_source(mix: &DrumMix, kit: af2_core::drums::DrumKit, part: usize) -> i32 {
    DrumPart::ALL.get(part).map_or(-1, |&p| {
        let src = mix.source(p, kit);
        af2_core::drums::DrumKit::ALL.iter().position(|k| *k == src).map_or(-1, |i| i as i32)
    })
}

/// Part `part` from kit `source` (an index in `DrumKit::ALL`); the preset
/// `kit` itself is kept as "from the kit" (upstream's drums window).
pub fn set_drum_source(mix: &mut DrumMix, kit: af2_core::drums::DrumKit, part: usize, source: usize) {
    if let (Some(&p), Some(&k)) = (DrumPart::ALL.get(part), af2_core::drums::DrumKit::ALL.get(source)) {
        mix.part_mut(p).source = (k != kit).then_some(k);
    }
}

/// The key part `part`'s pad plays (General MIDI drum map; upstream's
/// drums_ui.rs `pad_key`), or 0 for no part.
pub fn drum_pad_key(part: usize) -> u8 {
    DrumPart::ALL.get(part).map_or(0, |p| match p {
        DrumPart::Kick => 36,
        DrumPart::Snare => 38,
        DrumPart::HiHats => 42,
        DrumPart::Toms => 45,
        DrumPart::Cymbals => 49,
        DrumPart::Percussion => 54,
    })
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn every_control_reads_and_writes() {
        let mut inst = Instrument::default();
        for p in params() {
            let v = get(&inst, p.key).unwrap_or_else(|| panic!("{}", p.key));
            let next = match &p.kind {
                Kind::Num(lo, hi, _, _) => format!("{}", (lo + hi) / 2.0),
                Kind::Int(lo, _) => lo.to_string(),
                Kind::Choice(o) => o.last().unwrap().to_string(),
                Kind::Toggle => (v != "true").to_string(),
            };
            assert!(set(&mut inst, p.key, &next), "{} = {next}", p.key);
            let back = get(&inst, p.key).unwrap();
            match &p.kind {
                Kind::Num(..) => assert!((back.parse::<f64>().unwrap() - next.parse::<f64>().unwrap()).abs() < 1e-3, "{}", p.key),
                _ => assert_eq!(back, next, "{}", p.key),
            }
        }
        assert!(!set(&mut inst, "cut", "nope"));
        assert!(set(&mut inst, "cut", "99999"));
        assert_eq!(get(&inst, "cut").unwrap().parse::<f64>().unwrap(), 18_000.0, "kept to its range");
        let mut mix = DrumMix::default();
        set_drum_part(&mut mix, 1, -6.0, 2.0);
        assert_eq!(drum_part(&mix, 1), (-6.0, 2.0));
        assert_eq!(drum_parts().len(), 6);
    }

    #[test]
    fn every_pad_plays_a_key_of_its_own_part() {
        for (i, p) in DrumPart::ALL.iter().enumerate() {
            assert_eq!(DrumPart::of(drum_pad_key(i)), Some(*p), "{}", p.name());
        }
        assert_eq!(drum_pad_key(DrumPart::ALL.len()), 0);
    }
}
