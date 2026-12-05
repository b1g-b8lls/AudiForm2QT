// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.
// Adapted from AudiForm 2's app/src/state.rs (markers), app/src/export.rs
// (markers saved with the file) and app/src/generate_ui.rs (the generator
// settings), © The Audiform2 contributors, GPL-3.0-or-later.

//! Markers, channel switches and Generate Tones / Noise.

use std::path::Path;

use af2_appcore::Place;
use af2_appcore::{channels, Doc};
use af2_core::session::MarkerKind;
use af2_core::{AudioBuffer, Marker};
use af2_dsp::generate as gen;
use af2_io::export::{Meta, MarkerOut};

use crate::ffi::{MarkerInfo, NoiseParams, ToneParams, ToneSetParams};
use crate::Editor;

// --------------------------------------------------------------- markers

fn kind_code(k: &MarkerKind) -> u8 {
    MarkerKind::OFFERED
        .iter()
        .position(|o| o == k)
        .map_or(u8::MAX, |i| i as u8)
}

fn kind_of(code: u8) -> Option<MarkerKind> {
    MarkerKind::OFFERED.get(code as usize).cloned()
}

pub fn marker_kind_names() -> Vec<String> {
    MarkerKind::OFFERED.iter().map(|k| k.label().to_owned()).collect()
}

/// The markers and chapters read from a file, as document markers
/// (ranges keep their length, clipped to the file).
pub fn file_markers(path: &Path, rate: u32, dur: f64) -> Vec<Marker> {
    use af2_io::meta::MarkerKind as F;
    af2_io::meta::read_info(path, rate)
        .markers
        .iter()
        .filter(|m| m.time.is_finite() && m.time <= dur + 1e-6)
        .map(|m| Marker {
            name: m.name.clone(),
            time: m.time,
            length: m.length.min((dur - m.time).max(0.0)),
            ext_id: None,
            kind: match m.kind {
                F::Cue => MarkerKind::Cue,
                F::Range => MarkerKind::Range,
                F::Chapter => MarkerKind::Chapter,
            },
        })
        .collect()
}

/// What a save writes besides the audio: the markers.
pub fn file_meta(d: &Doc) -> Meta {
    Meta {
        markers: d
            .markers()
            .iter()
            .map(|m| MarkerOut {
                name: m.name.clone(),
                time: m.time,
                length: m.length,
                chapter: m.kind == MarkerKind::Chapter,
            })
            .collect(),
        tags: Vec::new(),
    }
}

impl Editor {
    pub(crate) fn markers(&self) -> Vec<MarkerInfo> {
        self.doc()
            .map(|d| {
                d.markers()
                    .iter()
                    .map(|m| MarkerInfo {
                        name: m.name.clone(),
                        time: m.time,
                        length: m.length,
                        kind: kind_code(&m.kind),
                    })
                    .collect()
            })
            .unwrap_or_default()
    }

    pub(crate) fn add_marker(&mut self, t: f64, kind: u8) -> bool {
        let kind = kind_of(kind).unwrap_or_default();
        let base = match kind {
            MarkerKind::Cue => "Marker".to_owned(),
            ref k => k.label().to_owned(),
        };
        let Some(d) = self.doc_mut() else {
            return false;
        };
        let t = t.clamp(0.0, d.duration());
        d.edit_markers("Add marker", |ms| {
            let n = ms.len() + 1;
            ms.push(Marker {
                name: format!("{base} {n:02}"),
                time: t,
                length: 0.0,
                ext_id: None,
                kind,
            });
            ms.sort_by(|a, b| a.time.total_cmp(&b.time));
        })
    }

    pub(crate) fn update_marker(&mut self, index: u32, m: MarkerInfo) -> bool {
        let Some(d) = self.doc_mut() else {
            return false;
        };
        let dur = d.duration();
        d.edit_markers("Edit markers", |ms| {
            let Some(old) = ms.get_mut(index as usize) else {
                return;
            };
            old.name = m.name;
            old.time = m.time.clamp(0.0, dur);
            old.length = m.length.clamp(0.0, (dur - old.time).max(0.0));
            if let Some(k) = kind_of(m.kind) {
                old.kind = k;
            }
            ms.sort_by(|a, b| a.time.total_cmp(&b.time));
        })
    }

    pub(crate) fn remove_marker(&mut self, index: u32) -> bool {
        let Some(d) = self.doc_mut() else {
            return false;
        };
        d.edit_markers("Remove marker", |ms| {
            if (index as usize) < ms.len() {
                ms.remove(index as usize);
            }
        })
    }

    // ------------------------------------------------------------ channels

    pub(crate) fn channel_on(&self, k: u32) -> bool {
        self.doc().is_none_or(|d| d.chans.is_on(k as usize))
    }

    /// A change of the channels on plays on with the new set.
    pub(crate) fn toggle_channel(&mut self, k: u32) {
        if let Some(d) = self.doc_mut() {
            d.chans = d.chans.toggle(k as usize);
        }
        self.refresh_program();
    }

    pub(crate) fn solo_channel(&mut self, k: u32) {
        if let Some(d) = self.doc_mut() {
            d.chans = d.chans.solo(k as usize);
        }
        self.refresh_program();
    }

    // (By the file's speaker layout, which a channel's right-click menu
    // can change: upstream's waveform.rs, area wave.)
    pub(crate) fn channel_name(&self, k: u32) -> String {
        let (n, mask) = self.doc().map_or((1, None), |d| (d.channels(), d.speaker_mask()));
        channels::channel_name_in(n, mask, k as usize).to_owned()
    }

    pub(crate) fn channel_long_name(&self, k: u32) -> String {
        let (n, mask) = self.doc().map_or((1, None), |d| (d.channels(), d.speaker_mask()));
        channels::channel_long_name_in(n, mask, k as usize)
    }

    // ------------------------------------------------------------ generate

    /// The rate and channels generated audio is made at: the file's, or
    /// the device's in stereo with no file open.
    fn gen_shape(&self) -> (u32, usize) {
        match self.doc() {
            Some(d) => (d.rate(), d.channels()),
            None => (self.device_rate_or_default(), 2),
        }
    }

    fn device_rate_or_default(&self) -> u32 {
        self.engine.as_ref().map_or(48_000, |e| e.rate)
    }

    fn place(&mut self, buf: AudioBuffer, place: u8, keep: &[u8]) -> bool {
        if self.doc().is_none() {
            self.new_document(buf.rate, buf.num_channels() as u32);
        }
        let place = match place {
            1 => Place::Insert,
            2 => Place::Overlap,
            _ => Place::Replace,
        };
        let keep: Vec<bool> = keep.iter().map(|&k| k != 0).collect();
        let changed = self
            .doc_mut()
            .is_some_and(|d| d.place_generated("Generate", &buf, place, &keep));
        self.edited(changed)
    }

    pub(crate) fn generate_noise(&mut self, p: &NoiseParams, secs: f64, place: u8, keep: &[u8]) -> bool {
        let (rate, ch) = self.gen_shape();
        let buf = gen::noise_with(rate, ch, secs.clamp(0.01, 3600.0), &noise_spec(p));
        self.place(buf, place, keep)
    }

    pub(crate) fn generate_tones(&mut self, p: &ToneParams, secs: f64, place: u8, keep: &[u8]) -> bool {
        let (rate, ch) = self.gen_shape();
        let buf = gen::tones(rate, ch, secs.clamp(0.01, 3600.0), &tone_spec(p));
        self.place(buf, place, keep)
    }

    /// Previews are at most 15 s, like upstream's.
    pub(crate) fn preview_noise(&mut self, p: &NoiseParams, secs: f64) {
        let (rate, ch) = self.gen_shape();
        let buf = gen::noise_with(rate, ch, secs.clamp(0.01, 15.0), &noise_spec(p));
        self.play_buffer(buf);
    }

    pub(crate) fn preview_tones(&mut self, p: &ToneParams, secs: f64) {
        let (rate, ch) = self.gen_shape();
        let buf = gen::tones(rate, ch, secs.clamp(0.01, 15.0), &tone_spec(p));
        self.play_buffer(buf);
    }
}

fn noise_spec(p: &NoiseParams) -> gen::NoiseSpec {
    gen::NoiseSpec {
        color: gen::Noise::ALL[(p.color as usize).min(gen::Noise::ALL.len() - 1)],
        style: match p.style {
            0 => gen::NoiseStyle::Spatial(p.delay_ms),
            2 => gen::NoiseStyle::Mono,
            3 => gen::NoiseStyle::Inverse,
            _ => gen::NoiseStyle::Independent,
        },
        level_db: p.intensity,
        dc_percent: p.dc,
        ..gen::NoiseSpec::default()
    }
}

fn tone_set(s: &ToneSetParams) -> gen::ToneSet {
    let mut set = gen::ToneSet {
        base: s.base,
        mod_depth: s.mod_depth,
        mod_rate: s.mod_rate,
        volume_db: s.volume,
        ..gen::ToneSet::default()
    };
    for (k, c) in set.components.iter_mut().enumerate() {
        c.on = s.comp_on.get(k).is_some_and(|&v| v != 0);
        c.amp_db = s.comp_db.get(k).copied().unwrap_or(c.amp_db);
        c.multiplier = s.comp_mult.get(k).copied().unwrap_or(c.multiplier);
    }
    set
}

fn tone_spec(p: &ToneParams) -> gen::ToneSpec {
    gen::ToneSpec {
        start: tone_set(&p.start),
        end: p.sweep.then(|| tone_set(&p.end)),
        wave: gen::Wave::ALL[(p.wave as usize).min(gen::Wave::ALL.len() - 1)],
        shape: p.shape / 100.0,
        dc_percent: p.dc,
        phase_deg: p.phase,
        channel_phase_deg: p.channel_phase,
    }
}

pub fn generator_noise_names() -> Vec<String> {
    gen::Noise::ALL.iter().map(|n| n.name().to_owned()).collect()
}

pub fn generator_wave_names() -> Vec<String> {
    gen::Wave::ALL.iter().map(|w| w.name().to_owned()).collect()
}

pub fn noise_psd_db(color: u8, hz: f64) -> f64 {
    gen::Noise::ALL[(color as usize).min(gen::Noise::ALL.len() - 1)].psd_db(hz)
}

pub fn wave_at(wave: u8, ph: f64, shape: f64) -> f64 {
    gen::Wave::ALL[(wave as usize).min(gen::Wave::ALL.len() - 1)].at(ph, shape)
}

#[cfg(test)]
mod tests {
    use super::*;

    fn set() -> ToneSetParams {
        ToneSetParams {
            base: 1000.0,
            mod_depth: 0.0,
            mod_rate: 0.0,
            volume: -6.0,
            comp_on: vec![1, 0, 0, 0, 0],
            comp_db: vec![0.0; 5],
            comp_mult: vec![1.0, 2.0, 3.0, 4.0, 5.0],
        }
    }

    #[test]
    fn generating_with_nothing_open_makes_a_new_file() {
        let mut e = crate::new_editor_for_tests();
        let p = ToneParams {
            start: set(),
            end: set(),
            sweep: false,
            wave: 0,
            shape: 50.0,
            dc: 0.0,
            phase: 0.0,
            channel_phase: 0.0,
        };
        assert!(e.generate_tones(&p, 1.0, 0, &[]));
        assert_eq!(e.doc_count(), 1);
        assert_eq!(e.name(), "Untitled 1");
        assert!((e.duration() - 1.0).abs() < 1e-3);
        assert_eq!(e.undo_label(), "Generate");
        // -6 dB sine: peaks near 0.5.
        let peak = e.samples(0, 0, 48_000).iter().fold(0f32, |m, v| m.max(v.abs()));
        assert!((peak - 0.5).abs() < 0.02, "{peak}");
        // Noise inserted at the start of the selection, left channel only.
        e.set_selection(0.25, 0.5);
        let n = NoiseParams { color: 0, style: 1, delay_ms: 5.0, intensity: -20.0, dc: 0.0 };
        assert!(e.generate_noise(&n, 0.5, 1, &[1, 0]));
        assert!((e.duration() - 1.5).abs() < 1e-3);
        let right = e.samples(1, (0.3 * e.rate() as f64) as u64, 100);
        assert!(right.iter().all(|v| *v == 0.0), "right left alone (silence)");
    }

    #[test]
    fn markers_add_edit_remove_and_undo() {
        let mut e = crate::new_editor_for_tests();
        e.new_document(1000, 1);
        e.select_all();
        e.insert_silence(2.0);
        assert!(e.add_marker(1.5, 1));
        assert!(e.add_marker(0.5, 0));
        let ms = e.markers();
        assert_eq!(ms.len(), 2);
        assert_eq!((ms[0].name.as_str(), ms[0].kind), ("Marker 02", 0));
        assert_eq!((ms[1].name.as_str(), ms[1].kind), ("Chapter 01", 1));
        let mut m = e.markers().remove(0);
        m.name = "Intro".into();
        m.time = 1.8;
        assert!(e.update_marker(0, m));
        assert_eq!(e.markers()[1].name, "Intro", "kept in time order");
        assert!(e.remove_marker(0));
        assert_eq!(e.markers().len(), 1);
        e.undo();
        assert_eq!(e.markers().len(), 2);
        assert_eq!(e.undo_label(), "Edit markers");
    }

    #[test]
    fn markers_survive_a_save_and_reopen() {
        let dir = std::env::temp_dir().join(format!("af2qt-markers-{}", std::process::id()));
        std::fs::create_dir_all(&dir).unwrap();
        let path = dir.join("m.wav");
        let mut e = crate::new_editor_for_tests();
        e.new_document(8000, 1);
        e.insert_silence(2.0);
        e.add_marker(0.75, 0);
        e.save_as(path.to_str().unwrap(), 16).unwrap();
        let mut f = crate::new_editor_for_tests();
        f.load(path.to_str().unwrap()).unwrap();
        let ms = f.markers();
        assert_eq!(ms.len(), 1);
        assert!((ms[0].time - 0.75).abs() < 1e-3);
        assert_eq!(ms[0].name, "Marker 01");
        let _ = std::fs::remove_dir_all(&dir);
    }
}
