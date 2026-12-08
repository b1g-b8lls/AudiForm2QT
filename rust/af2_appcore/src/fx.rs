// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.
// Adapted from AudiForm 2's app/src/fx.rs (one view of both effect
// families, the live adapter, offline processing), app/src/fx_menu.rs
// (the Effects menu's categories) and app/src/rack.rs (new slots, the
// file rack's Apply), © The Audiform2 contributors, GPL-3.0-or-later.

//! Every effect a chain can hold, in one view: the built-in effects
//! (`af2-dsp`) and the ported Audiform effects (`af2-fx`). Their
//! controls, the Effects menu's categories, the adapter that runs an
//! `af2-fx` processor in a live chain ([`register`] must run once at
//! start-up, or the engine skips those effects), and offline processing
//! for the Waveform editor. VST3 plug-ins join here in their own step.

use af2_core::{AudioBuffer, EffectSlot, Rack};
use af2_dsp::live::Live;
use af2_dsp::Effect;

/// Samples per block, as the engine runs chains.
const BLOCK: usize = af2_engine::BLOCK;

/// One control as an effect window draws it.
#[derive(Debug, Clone, PartialEq)]
pub struct Control {
    pub name: String,
    pub unit: String,
    pub min: f32,
    pub max: f32,
    pub default: f32,
    pub log: bool,
    pub choices: Vec<String>,
    pub toggle: bool,
    pub hidden: bool,
    pub group: String,
}

/// The Effects menu's categories, as long-time editors name them.
pub const CATEGORIES: [&str; 9] = [
    "Amplitude and Compression",
    "Delay and Echo",
    "Filter and EQ",
    "Modulation",
    "Noise Reduction / Restoration",
    "Reverb",
    "Special",
    "Stereo Imagery",
    "Time and Pitch",
];

/// The built-in effects with their own items at the top of the menu.
pub const TOP_LEVEL: [Effect; 4] = [Effect::Invert, Effect::Reverse, Effect::Silence, Effect::MatchLoudness];

/// Built-in effects kept for the sessions that use them but no longer
/// offered (Audiform's own effects took their places).
pub const RETIRED: [Effect; 14] = [
    Effect::Echo,
    Effect::ParametricEq,
    Effect::Compressor,
    Effect::Limiter,
    Effect::NoiseGate,
    Effect::DeEsser,
    Effect::Amplify,
    Effect::Reverb,
    Effect::StereoWidth,
    Effect::HighPass,
    Effect::LowPass,
    Effect::Notch,
    Effect::HumRemover,
    Effect::DcOffset,
];

/// Audiform effects kept for the sessions that use them but not offered.
pub const HIDDEN_FX: &[&str] = &[
    "af.studio_reverb",
    "af.convolution_reverb",
    "af.phase_rotate",
    "af.center_remover",
];

// --- more-fx: AudiForm2QT's own effects (af2_fx_more) beside AudiForm 2's
/// The description of an effect of `af2-fx` or of AudiForm2QT's own.
pub fn fx_info(id: &str) -> Option<af2_fx::EffectInfo> {
    af2_fx::info(id).or_else(|| af2_fx_more::info(id))
}

/// Both families' effects, in menu order (AudiForm 2's first).
fn fx_registry() -> Vec<af2_fx::EffectInfo> {
    let mut v = af2_fx::registry();
    v.extend(af2_fx_more::registry());
    v
}

/// The presets an effect of either family comes with.
pub fn fx_factory(id: &str) -> &'static [af2_fx::presets::FactoryPreset] {
    let p = af2_fx::presets::factory(id);
    if p.is_empty() {
        af2_fx_more::factory(id)
    } else {
        p
    }
}

fn fx_build(
    id: &str,
    rate: u32,
    params: &af2_fx::Params,
    data: Option<&str>,
) -> Option<Box<dyn af2_fx::Processor>> {
    af2_fx::build_with(id, rate, params, data, None).or_else(|| af2_fx_more::build(id, rate, params))
}
// --- end more-fx

fn builtin_category(e: Effect) -> Option<&'static str> {
    use Effect as E;
    if RETIRED.contains(&e) {
        return None;
    }
    Some(match e {
        E::Amplify | E::Normalize | E::FadeIn | E::FadeOut | E::Compressor | E::Limiter | E::NoiseGate | E::DeEsser => {
            "Amplitude and Compression"
        }
        E::Echo => "Delay and Echo",
        E::ParametricEq | E::HighPass | E::LowPass | E::Notch => "Filter and EQ",
        E::NoiseReduction | E::HumRemover | E::DcOffset => "Noise Reduction / Restoration",
        E::Reverb => "Reverb",
        E::StereoWidth => "Stereo Imagery",
        E::Speed => "Time and Pitch",
        E::Invert | E::Reverse | E::Silence | E::MatchLoudness => return None,
    })
}

fn fx_category(id: &str, category: &str) -> &'static str {
    if id == af2_fx::effects::echo::ID {
        return "Delay and Echo";
    }
    match category {
        "Amplitude" | "Dynamics" => "Amplitude and Compression",
        "Delay and Reverb" | "Reverb" => "Reverb",
        "Delay" | "Echo" => "Delay and Echo",
        "Modulation" => "Modulation",
        "Stereo" => "Stereo Imagery",
        "Filter" | "EQ" => "Filter and EQ",
        "Restoration" => "Noise Reduction / Restoration",
        "Time" | "Pitch" => "Time and Pitch",
        _ => "Special",
    }
}

/// The Effects menu (Waveform editor): each category and its effects,
/// (id, name), built-in and Audiform's side by side.
pub fn menu() -> Vec<(String, Vec<(String, String)>)> {
    let mut out: Vec<(String, Vec<(String, String)>)> =
        CATEGORIES.iter().map(|c| (c.to_string(), Vec::new())).collect();
    let mut put = |cat: &str, id: &str, name: &str| {
        if let Some((_, v)) = out.iter_mut().find(|(c, _)| c == cat) {
            v.push((id.to_string(), name.to_string()));
        }
    };
    for e in Effect::all() {
        if let Some(cat) = builtin_category(e) {
            put(cat, e.id(), e.name());
        }
    }
    for info in fx_registry() {
        if !HIDDEN_FX.contains(&info.id) {
            put(fx_category(info.id, info.category), info.id, info.name);
        }
    }
    out.retain(|(_, v)| !v.is_empty());
    out
}

/// What a chain can hold, for the rack's Add Effect menu: the menu's
/// categories with only what runs live, then live built-ins the menu
/// keeps at its top level.
pub fn catalog() -> Vec<(String, Vec<(String, String)>)> {
    let mut out: Vec<(String, Vec<(String, String)>)> = menu()
        .into_iter()
        .map(|(c, list)| {
            let live = list
                .into_iter()
                .filter(|(id, _)| Effect::from_id(id).is_none_or(|e| e.realtime()))
                .collect::<Vec<_>>();
            (c, live)
        })
        .filter(|(_, v)| !v.is_empty())
        .collect();
    let placed: Vec<String> = out.iter().flat_map(|(_, v)| v.iter().map(|(id, _)| id.clone())).collect();
    let rest: Vec<(String, String)> = Effect::all()
        .filter(|e| e.realtime() && !RETIRED.contains(e) && !placed.iter().any(|p| p == e.id()))
        .map(|e| (e.id().to_string(), e.name().to_string()))
        .collect();
    if !rest.is_empty() {
        match out.iter_mut().find(|(c, _)| c == "Special") {
            Some((_, v)) => v.extend(rest),
            None => out.push(("Special".to_string(), rest)),
        }
    }
    out
}

pub fn name(id: &str) -> String {
    if af2_native::is_native(id) {
        return af2_native::manager()
            .find_effect(id)
            .map_or_else(|| missing_plugin(id).to_string(), |l| l.info().name.clone());
    }
    if af2_core::plugin::is_plugin(id) {
        return plugin_found(id).map_or_else(|| missing_plugin(id).to_string(), |f| f.label());
    }
    if let Some(e) = Effect::from_id(id) {
        return e.name().to_string();
    }
    fx_info(id).map_or_else(|| id.to_string(), |i| i.name.to_string())
}

pub fn description(id: &str) -> String {
    fx_info(id).map(|i| i.description.to_string()).unwrap_or_default()
}

/// Runs live in a chain (some built-ins only apply to a file: Normalize,
/// Reverse...).
pub fn is_live(id: &str) -> bool {
    if af2_core::plugin::is_plugin(id) {
        return true;
    }
    Effect::from_id(id).map_or_else(|| fx_info(id).is_some(), |e| e.realtime())
}

/// An Audiform effect: takes new values while playing (built-ins are
/// rebuilt when a gesture ends).
pub fn is_fx(id: &str) -> bool {
    fx_info(id).is_some()
}

pub fn controls(id: &str) -> Vec<Control> {
    if let Some(e) = Effect::from_id(id) {
        return e
            .params()
            .iter()
            .map(|p| Control {
                name: p.name.into(),
                unit: p.unit.into(),
                min: p.min,
                max: p.max,
                default: p.default,
                log: p.log,
                choices: Vec::new(),
                toggle: false,
                hidden: false,
                group: String::new(),
            })
            .collect();
    }
    fx_info(id).map_or_else(Vec::new, |i| {
        i.params
            .iter()
            .map(|p| Control {
                name: p.name.into(),
                unit: p.unit.into(),
                min: p.min as f32,
                max: p.max as f32,
                default: p.default as f32,
                log: p.log,
                choices: p.choices.iter().map(|c| c.to_string()).collect(),
                toggle: p.toggle,
                hidden: p.hidden,
                group: p.group.into(),
            })
            .collect()
    })
}

pub fn defaults(id: &str) -> Vec<f32> {
    controls(id).iter().map(|c| c.default).collect()
}

/// The presets an Audiform effect comes with: (name, values), each the
/// defaults with the preset's changes.
pub fn presets(id: &str) -> Vec<(String, Vec<f32>)> {
    let Some(info) = fx_info(id) else {
        return Vec::new();
    };
    fx_factory(id)
        .iter()
        .map(|(name, sets)| {
            let values = info
                .params
                .iter()
                .map(|p| {
                    sets.iter()
                        .find(|(k, _)| *k == p.key)
                        .map_or(p.default, |(_, v)| p.clamp(*v)) as f32
                })
                .collect();
            (name.to_string(), values)
        })
        .collect()
}

/// The menu group a plug-in's own category goes in (upstream's
/// `plugins::menu_group`). Plug-ins name their categories many ways
/// ("Dynamics - Multiband", "Spatial + Panner", "Channel Strip");
/// near-duplicates share one group so the menu stays short.
pub fn plugin_menu_group(raw: &str) -> &'static str {
    let s = raw.to_lowercase();
    let has = |w: &[&str]| w.iter().any(|x| s.contains(x));
    if has(&["dynamic", "drum", "compress", "limit", "gate", "transient"]) {
        "Dynamics"
    } else if has(&["spatial", "stereo", "sound field", "surround", "panner", "imag", "ambison"]) {
        "Spatial and Stereo"
    } else if has(&["channel strip", "effect"]) {
        "Effects"
    } else if has(&["eq", "filter"]) {
        "EQ and Filter"
    } else if has(&["distort", "guitar", "bass", "amp", "saturat"]) {
        "Distortion and Amps"
    } else if has(&["pitch", "time"]) {
        "Pitch and Time"
    } else if has(&["reverb"]) {
        "Reverb"
    } else if has(&["delay", "echo"]) {
        "Delay"
    } else if has(&["modulation", "chorus", "flanger", "phaser"]) {
        "Modulation"
    } else if has(&["restor", "noise", "repair"]) {
        "Restoration"
    } else if has(&["master"]) {
        "Mastering"
    } else if has(&["vocal", "voice"]) {
        "Vocals"
    } else if has(&["analy", "tool", "generator", "meter", "utility"]) {
        "Tools and Analyzers"
    } else {
        "Other"
    }
}

/// What a plug-in that is not here is called (upstream's
/// `plugins::missing`).
pub fn missing_plugin(id: &str) -> &'static str {
    if af2_native::is_native(id) {
        "Native plug-in (not installed)"
    } else if af2_vst3::cid_of(id).is_some_and(af2_vst3::clap::is_clap_cid) {
        "CLAP plug-in (not installed)"
    } else {
        "VST3 plug-in (not installed)"
    }
}

/// A slot of effect `id` at its defaults.
pub fn new_slot(id: &str) -> EffectSlot {
    if let Some(lib) = af2_native::manager().find_effect(id) {
        // A native plug-in: its own running copy, every value at its default.
        let d = af2_native::fresh_data(&lib);
        return EffectSlot {
            position: None,
            values: Vec::new(),
            effect: id.to_string(),
            bypass: false,
            sidechain: None,
            data: Some(d.to_json()),
            ext_id: Some(af2_core::session::new_uuid()),
        };
    }
    if af2_core::plugin::is_plugin(id) {
        // A plug-in: its own running copy, named for the session file.
        let f = plugin_found(id);
        let d = af2_core::plugin::PluginData {
            inst: af2_core::plugin::new_inst(),
            name: f.as_ref().map(|f| f.info.name.clone()).unwrap_or_default(),
            vendor: f.as_ref().map(|f| f.maker()).unwrap_or_default(),
            ..Default::default()
        };
        return EffectSlot {
            position: None,
            values: Vec::new(),
            effect: id.to_string(),
            bypass: false,
            sidechain: None,
            data: Some(d.to_json()),
            ext_id: Some(af2_core::session::new_uuid()),
        };
    }
    EffectSlot {
        position: None,
        values: defaults(id),
        effect: id.to_string(),
        bypass: false,
        sidechain: None,
        data: None,
        ext_id: Some(af2_core::session::new_uuid()),
    }
}

fn params_for(id: &str, values: &[f32]) -> Option<af2_fx::Params> {
    let info = fx_info(id)?;
    let pairs: Vec<(String, f64)> = info
        .params
        .iter()
        .zip(values)
        .map(|(p, v)| (p.key.to_string(), *v as f64))
        .collect();
    Some(af2_fx::Params::from_pairs(&info, &pairs))
}

/// Runs an `af2-fx` processor (interleaved stereo) inside a live chain.
struct FxLive {
    p: Box<dyn af2_fx::Processor>,
    buf: Vec<f32>,
    key: Vec<f32>,
    info: af2_fx::EffectInfo,
    params: af2_fx::Params,
}

fn take(p: &mut dyn af2_fx::Processor, info: &af2_fx::EffectInfo, params: &mut af2_fx::Params, vals: &[f32]) {
    for (c, v) in info.params.iter().zip(vals) {
        params.set(c.key, c.clamp(*v as f64));
    }
    let _ = p.update(params);
}

impl Live for FxLive {
    fn process(&mut self, l: &mut [f32], r: &mut [f32]) {
        let len = l.len().min(r.len());
        let step = (self.buf.len() / 2).max(1);
        let mut at = 0;
        while at < len {
            let n = (len - at).min(step);
            for i in 0..n {
                self.buf[i * 2] = l[at + i];
                self.buf[i * 2 + 1] = r[at + i];
            }
            self.p.process(&mut self.buf[..n * 2]);
            for i in 0..n {
                l[at + i] = self.buf[i * 2];
                r[at + i] = self.buf[i * 2 + 1];
            }
            at += n;
        }
    }

    fn takes_key(&self) -> bool {
        !self.key.is_empty()
    }

    fn process_sidechain(&mut self, l: &mut [f32], r: &mut [f32], kl: &[f32], kr: &[f32]) {
        if self.key.is_empty() {
            return self.process(l, r);
        }
        let len = l.len().min(r.len()).min(kl.len()).min(kr.len());
        let step = (self.buf.len() / 2).min(self.key.len() / 2).max(1);
        let mut at = 0;
        while at < len {
            let n = (len - at).min(step);
            for i in 0..n {
                self.buf[i * 2] = l[at + i];
                self.buf[i * 2 + 1] = r[at + i];
                self.key[i * 2] = kl[at + i];
                self.key[i * 2 + 1] = kr[at + i];
            }
            self.p.process_keyed(&mut self.buf[..n * 2], &self.key[..n * 2]);
            for i in 0..n {
                l[at + i] = self.buf[i * 2];
                r[at + i] = self.buf[i * 2 + 1];
            }
            at += n;
        }
    }

    fn set(&mut self, vals: &[f32]) {
        take(self.p.as_mut(), &self.info, &mut self.params, vals);
    }

    fn reset(&mut self) {
        self.p.reset();
    }

    fn latency(&self) -> usize {
        self.p.latency()
    }

    fn vary(&mut self, k: usize) {
        self.p.vary(k);
    }
}

/// The scanned plug-in of a `vst3:<class id>` effect.
pub fn plugin_found(id: &str) -> Option<af2_vst3::Found> {
    af2_vst3::manager().find(af2_vst3::cid_of(id)?)
}

fn factory(slot: &EffectSlot, rate: u32) -> Option<Box<dyn Live>> {
    if af2_native::is_native(&slot.effect) {
        // Runs in the engine itself (see af2-native).
        return af2_native::build_live(slot, rate);
    }
    if af2_core::plugin::is_plugin(&slot.effect) {
        // Runs in a plug-in host process (see af2-vst3).
        return af2_vst3::build_live(slot, rate);
    }
    let info = fx_info(&slot.effect)?;
    let params = params_for(&slot.effect, &slot.values)?;
    let p = fx_build(&slot.effect, rate, &params, slot.data.as_deref())?;
    let key = if info.sidechain { vec![0.0; BLOCK * 2] } else { Vec::new() };
    Some(Box::new(FxLive {
        p,
        buf: vec![0.0; BLOCK * 2],
        key,
        info,
        params,
    }))
}

struct FxWide {
    p: Box<dyn af2_fx::Processor>,
    info: af2_fx::EffectInfo,
    params: af2_fx::Params,
}

impl af2_dsp::wide::Wide for FxWide {
    fn process(&mut self, buf: &mut [f32]) {
        self.p.process(buf);
    }

    fn set(&mut self, vals: &[f32]) {
        take(self.p.as_mut(), &self.info, &mut self.params, vals);
    }

    fn reset(&mut self) {
        self.p.reset();
    }

    fn latency(&self) -> usize {
        self.p.latency()
    }
}

fn wide_factory(slot: &EffectSlot, rate: u32, names: &[String], _block: usize) -> Option<Box<dyn af2_dsp::wide::Wide>> {
    let info = fx_info(&slot.effect)?;
    let params = params_for(&slot.effect, &slot.values)?;
    let p = af2_fx::build_wide(&slot.effect, rate, &params, slot.data.as_deref(), names)?;
    Some(Box::new(FxWide { p, info, params }))
}

/// Lets live chains run Audiform's effects. Call once at start-up (more
/// calls do nothing).
pub fn register() {
    static ONCE: std::sync::Once = std::sync::Once::new();
    ONCE.call_once(|| {
        af2_dsp::live::register_factory(factory);
        af2_dsp::wide::register_wide_factory(wide_factory);
        af2_dsp::instrument::register_instrument_factory(instrument_factory);
    });
}

/// A MIDI track's plug-in instrument: native or VST3 (upstream's
/// `fx::instrument_factory`).
fn instrument_factory(
    slot: &EffectSlot,
    rate: u32,
    use_: af2_dsp::instrument::Use,
) -> Option<Box<dyn af2_dsp::instrument::Instrument>> {
    if af2_native::is_native(&slot.effect) {
        return af2_native::build_instrument(slot, rate, use_);
    }
    af2_vst3::build_instrument(slot, rate, use_)
}

/// Runs a slot over a whole buffer, latency taken out (wider files on
/// every channel by its speaker).
pub fn process_offline(slot: &EffectSlot, input: &AudioBuffer) -> Option<AudioBuffer> {
    register();
    if input.num_channels() > 2 {
        return af2_dsp::wide::process_buffer(slot, input, BLOCK);
    }
    let mut p = af2_dsp::live::build_slot(slot, input.rate)?;
    p.set_offline(true);
    let mut out = input.clone();
    let frames = out.frames();
    let lat = p.latency();
    let n = out.num_channels();
    let mut c = 0;
    while c < n {
        let mut l = out.channels[c].clone();
        let mut r = if c + 1 < n { out.channels[c + 1].clone() } else { l.clone() };
        l.resize(frames + lat, 0.0);
        r.resize(frames + lat, 0.0);
        for (x, y) in l.chunks_mut(BLOCK).zip(r.chunks_mut(BLOCK)) {
            p.process(x, y);
        }
        out.channels[c].copy_from_slice(&l[lat..lat + frames]);
        if c + 1 < n {
            out.channels[c + 1].copy_from_slice(&r[lat..lat + frames]);
        }
        c += 2;
        if c < n {
            p = af2_dsp::live::build_slot(slot, input.rate)?;
            p.set_offline(true);
        }
    }
    Some(out)
}

/// An effect applied to audio, as the Waveform editor's Effects menu does:
/// built-ins by their own processing (some change the length: Speed),
/// Audiform's through a chain. None for an unknown effect.
pub fn apply(id: &str, values: &[f32], input: &AudioBuffer) -> Option<AudioBuffer> {
    apply_with_data(id, values, None, input)
}

/// [`apply`] with the slot's data (the Amp Model's capture and cabinet,
/// the Convolution Reverb's impulse response).
pub fn apply_with_data(id: &str, values: &[f32], data: Option<&str>, input: &AudioBuffer) -> Option<AudioBuffer> {
    if let Some(e) = Effect::from_id(id) {
        return Some(e.process(input, values));
    }
    let mut slot = new_slot(id);
    slot.values = values.to_vec();
    if data.is_some() {
        slot.data = data.map(str::to_string);
    }
    process_offline(&slot, input)
}

/// What file an effect takes: 0 none, 1 the Amp Model (a capture and a
/// cabinet impulse response), 2 the Convolution Reverb (an impulse response).
pub fn data_kind(id: &str) -> u8 {
    match id {
        af2_fx::effects::amp::AMP => 1,
        af2_fx::effects::reverb::ID => 2,
        _ => 0,
    }
}

/// What an effect's data holds, for its window ("" for nothing loaded).
pub fn data_summary(id: &str, data: Option<&str>) -> String {
    match data_kind(id) {
        1 => {
            let s = af2_fx::effects::amp::summary(data);
            let mut parts = Vec::new();
            if let Some(m) = &s.model {
                parts.push(format!("Capture: {} ({})", m.name, m.detail));
            }
            if let Some((name, ms, rate)) = &s.ir {
                parts.push(format!("Cabinet: {name} ({ms} ms at {rate} Hz)"));
            }
            if let Some(p) = &s.problem {
                parts.push(p.clone());
            }
            parts.join("\n")
        }
        2 => data
            .and_then(|t| serde_json::from_str::<af2_fx::effects::reverb::ReverbData>(t).ok())
            .map(|d| format!("Impulse response: {}", d.name))
            .unwrap_or_default(),
        _ => String::new(),
    }
}

/// The data with a file loaded: `which` 0 the Amp Model's capture (.nam),
/// 1 its cabinet, 2 the Convolution Reverb's impulse response.
pub fn data_load(prev: Option<&str>, which: u8, path: &std::path::Path) -> Result<Option<String>, String> {
    use af2_fx::effects::{amp, reverb};
    match which {
        0 => amp::with_model(prev, path),
        1 => amp::with_ir(prev, path),
        _ => {
            reverb::forget(path);
            let name = path.file_name().map_or_else(String::new, |n| n.to_string_lossy().into_owned());
            let d = reverb::ReverbData { path: path.to_path_buf(), name };
            serde_json::to_string(&d).map(Some).map_err(|e| e.to_string())
        }
    }
}

/// The data without the file `which` (as in [`data_load`]).
pub fn data_clear(prev: Option<&str>, which: u8) -> Option<String> {
    match which {
        0 => af2_fx::effects::amp::without(prev, true),
        1 => af2_fx::effects::amp::without(prev, false),
        _ => None,
    }
}

/// A whole rack applied to audio (the file rack's Apply): input gain, the
/// slots that are on in order, then the dry/wet mix and output gain.
pub fn apply_chain(chain: &[EffectSlot], rack: Rack, input: &AudioBuffer) -> AudioBuffer {
    let gin = af2_core::time::db_to_gain(rack.input_db);
    let gout = af2_core::time::db_to_gain(rack.output_db);
    let mut seg = input.clone();
    for ch in &mut seg.channels {
        for s in ch.iter_mut() {
            *s *= gin;
        }
    }
    if rack.bypass {
        return input.clone();
    }
    let dry = seg.clone();
    for slot in chain.iter().filter(|s| !s.bypass) {
        if let Some(out) = process_offline(slot, &seg) {
            seg = out;
        }
    }
    for (ch, dch) in seg.channels.iter_mut().zip(&dry.channels) {
        for (s, d) in ch.iter_mut().zip(dch) {
            *s = (*s * rack.mix + *d * (1.0 - rack.mix)) * gout;
        }
    }
    seg
}

#[cfg(test)]
mod tests {
    use super::*;

    fn tone(frames: usize, ch: usize) -> AudioBuffer {
        let mut b = AudioBuffer::new(48_000, ch, frames);
        for c in &mut b.channels {
            for (i, s) in c.iter_mut().enumerate() {
                *s = (0.5 * (std::f64::consts::TAU * 440.0 * i as f64 / 48_000.0).sin()) as f32;
            }
        }
        b
    }

    #[test]
    fn every_menu_effect_has_a_name_and_runs_finite() {
        let input = tone(4800, 2);
        let mut count = 0;
        for (_, list) in menu() {
            for (id, name) in list {
                assert!(!name.is_empty());
                let out = apply(&id, &defaults(&id), &input).unwrap_or_else(|| panic!("{id} applies"));
                assert!(out.channels.iter().flatten().all(|v| v.is_finite()), "{id}");
                count += 1;
            }
        }
        assert!(count >= 30, "{count}");
        // Every live one is in the rack's catalog, none of the file-only ones.
        let live: Vec<String> = catalog().into_iter().flat_map(|(_, v)| v.into_iter().map(|(id, _)| id)).collect();
        assert!(live.iter().any(|i| i == "af.reverb"));
        assert!(!live.iter().any(|i| i == "normalize"), "Normalize is file-only");
        assert!(live.iter().all(|i| is_live(i)));
    }

    #[test]
    fn the_gain_effect_changes_the_level_and_a_chain_mixes() {
        let input = tone(4800, 2);
        let id = af2_fx::effects::dynamics::GAIN;
        let ctl = controls(id);
        let k = ctl.iter().position(|c| c.unit == "dB").expect("a dB control");
        let mut v = defaults(id);
        v[k] = -6.0;
        let out = apply(id, &v, &input).unwrap();
        let peak = |b: &AudioBuffer| b.channels[0][2000..].iter().fold(0f32, |m, x| m.max(x.abs()));
        assert!((peak(&out) / peak(&input) - 0.501).abs() < 0.02, "{}", peak(&out) / peak(&input));
        // Through a rack at 50 % wet and -6 dB out.
        let mut slot = new_slot(id);
        slot.values = v;
        let rack = Rack { mix: 0.5, output_db: -6.0, ..Rack::default() };
        let mixed = apply_chain(&[slot], rack, &input);
        let expect = (0.5 * 0.501 + 0.5) * 0.501;
        assert!((peak(&mixed) / peak(&input) - expect).abs() < 0.02);
    }

    #[test]
    fn presets_start_from_the_defaults() {
        let id = af2_fx::effects::dynamics::DYNAMICS;
        let ps = presets(id);
        assert!(!ps.is_empty());
        for (_, vals) in &ps {
            assert_eq!(vals.len(), controls(id).len());
        }
        assert!(presets("amplify").is_empty());
    }
}


/// The effect's gain in dB at each of `freqs`, from the sections it runs
/// (the Parametric EQ and the filters); None for effects without a curve.
pub fn response(id: &str, values: &[f32], rate: u32, freqs: &[f64]) -> Option<Vec<f64>> {
    use af2_fx::effects::{filters, parametric_eq};
    let p = params_for(id, values)?;
    if id == parametric_eq::ID {
        return Some(freqs.iter().map(|&f| parametric_eq::response_db(&p, rate, f)).collect());
    }
    filters::response_db(id, &p, rate, 1000.0)?;
    Some(freqs.iter().map(|&f| filters::response_db(id, &p, rate, f).unwrap_or(0.0)).collect())
}

/// One band of the Parametric EQ for its graph: what it is, and the
/// indexes of its values (-1 for none).
#[derive(Debug, Clone, PartialEq)]
pub struct EqBand {
    pub label: String,
    pub name: String,
    /// 0 high-pass, 1 low shelf, 2 bell, 3 high shelf, 4 low-pass.
    pub kind: u8,
    pub on: i32,
    pub freq: i32,
    pub gain: i32,
    pub q: i32,
    pub slope: i32,
}

/// The Parametric EQ's bands, and the index of its output gain last.
pub fn eq_bands() -> (Vec<EqBand>, i32) {
    use af2_fx::effects::parametric_eq::{self as eq, Kind, BANDS};
    let Some(info) = fx_info(eq::ID) else { return (Vec::new(), -1) };
    let at = |k: &str| info.params.iter().position(|p| p.key == k).map_or(-1, |i| i as i32);
    let bands = BANDS
        .iter()
        .map(|b| EqBand {
            label: b.label.into(),
            name: b.name.into(),
            kind: match b.kind {
                Kind::HighPass => 0,
                Kind::LowShelf => 1,
                Kind::Bell => 2,
                Kind::HighShelf => 3,
                Kind::LowPass => 4,
            },
            on: at(b.on),
            freq: at(b.freq),
            gain: b.gain.map_or(-1, at),
            q: b.q.map_or(-1, at),
            slope: b.slope.map_or(-1, at),
        })
        .collect();
    (bands, at(eq::GAIN))
}

#[cfg(test)]
mod more_fx_tests {
    use super::*;

    #[test]
    fn the_qt_effects_are_in_the_menu_with_their_presets_and_run_on_a_file() {
        let menu = menu();
        let find = |id: &str| menu.iter().find(|(_, v)| v.iter().any(|(i, _)| i == id)).map(|(c, _)| c.clone());
        assert_eq!(find(af2_fx_more::mastering::ID).as_deref(), Some("Special"));
        assert_eq!(find(af2_fx_more::distortion::ID).as_deref(), Some("Special"));
        assert_eq!(find(af2_fx_more::doppler::ID).as_deref(), Some("Special"));
        assert_eq!(find(af2_fx_more::multiband::ID).as_deref(), Some("Amplitude and Compression"));
        for i in af2_fx_more::registry() {
            assert!(is_live(i.id) && is_fx(i.id));
            assert_eq!(name(i.id), i.name);
            assert_eq!(controls(i.id).len(), i.params.len());
            assert!(presets(i.id).len() >= 10, "{}", i.id);
            assert!(catalog().iter().any(|(_, v)| v.iter().any(|(id, _)| id == i.id)));
            // Applied to a file, its latency taken out: as long as it was.
            let slot = new_slot(i.id);
            assert_eq!(slot.values.len(), i.params.len());
            let mut b = AudioBuffer::new(48_000, 2, 24_000);
            for c in &mut b.channels {
                for (k, s) in c.iter_mut().enumerate() {
                    *s = (0.3 * (std::f64::consts::TAU * 330.0 * k as f64 / 48_000.0).sin()) as f32;
                }
            }
            let out = process_offline(&slot, &b).expect(i.id);
            assert_eq!(out.frames(), b.frames());
            assert!(out.channels.iter().flatten().all(|s| s.is_finite()));
        }
    }
}

#[cfg(test)]
mod response_tests {
    use super::*;

    #[test]
    fn the_eq_curve_follows_its_bands() {
        let id = af2_fx::effects::parametric_eq::ID;
        let (bands, gain) = eq_bands();
        assert_eq!(bands.len(), 9);
        assert!(gain >= 0);
        let mut v = defaults(id);
        let b1 = &bands[2];
        v[b1.on as usize] = 1.0;
        v[b1.freq as usize] = 1000.0;
        v[b1.gain as usize] = 6.0;
        let r = response(id, &v, 48_000, &[100.0, 1000.0, 10_000.0]).unwrap();
        assert!((r[1] - 6.0).abs() < 0.5, "{r:?}");
        assert!(r[0].abs() < 1.0 && r[2].abs() < 1.0, "{r:?}");
        assert!(response("af.echo", &defaults("af.echo"), 48_000, &[1000.0]).is_none());
    }
}
