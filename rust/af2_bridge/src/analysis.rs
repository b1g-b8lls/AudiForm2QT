// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.
// Adapted from AudiForm 2's app/src/panels.rs (Spectrum, Level
// Statistics), app/src/phasewheel.rs, app/src/loudness_meter.rs and
// State::scope_frames, © The Audiform2 contributors, GPL-3.0-or-later.

//! What the analysis panels read. While playing: the engine's ring of the
//! newest output frames (after the master fader). While stopped in the
//! Waveform editor: the audio just before the cursor. Level Statistics
//! scans the selection (or the file), or in the Multitrack the mix.

use af2_dsp::loudness::{self, LiveLoudness};
use af2_dsp::phase::{self, Signal};

use crate::ffi::{LevelStats, LoudnessInfo, PhaseInfo};
use crate::Editor;

type ScopeKey = (u64, i64);
/// How much of the mix before the cursor is made: as much as any panel
/// asks for (the Phase Wheel's top), so the Visualizer's, the Spectrum's
/// and the Phase Wheel's different sizes share one mix instead of each
/// replacing the others' (which made a new mix every frame).
const SCOPE_MAX: usize = 16384;
/// A background mix for the stopped Multitrack, and what it was asked for.
type ScopeJob = (ScopeKey, crate::jobs::Handle<Vec<[f32; 2]>>);

#[derive(Default)]
pub struct Analysis {
    live: Option<LiveLoudness>,
    /// The scope ring's write position last read for the loudness meter.
    pos: usize,
    /// Stopped in the Multitrack: the mix just before the cursor, made in
    /// the background (without plug-ins), and the last one made.
    scope_cache: std::cell::RefCell<Option<(ScopeKey, Vec<[f32; 2]>)>>,
    scope_job: std::cell::RefCell<Option<ScopeJob>>,
}

fn signal(k: u8) -> Signal {
    *Signal::ALL.get(k as usize).unwrap_or(&Signal::Left)
}

fn db_opt(v: Option<f64>) -> f64 {
    v.unwrap_or(f64::NEG_INFINITY)
}

impl Editor {
    /// The newest `n` stereo frames and their rate.
    pub(crate) fn frames_now(&self, n: usize) -> (Vec<[f32; 2]>, u32) { // --- media: the Visualizer reads it too (viz.rs)
        if self.is_playing() {
            return (af2_engine::scope::latest(n), af2_engine::scope::rate());
        }
        if self.multitrack {
            return (self.mix_before_cursor(n), self.mt_rate().max(1));
        }
        match self.doc() {
            Some(d) => {
                let end = (d.cursor() * d.rate() as f64) as usize;
                let start = end.saturating_sub(n);
                let frames = d.frames();
                let b = d.buf();
                let v = (start..start + n)
                    .map(|i| if i < frames { let (l, r) = b.stereo_at(i); [l, r] } else { [0.0; 2] })
                    .collect();
                (v, d.rate())
            }
            None => (vec![[0.0; 2]; n], 48_000),
        }
    }

    /// Stopped in the Multitrack: the mix of the `n` frames before the
    /// cursor, made in the background (plug-ins left out, as upstream does:
    /// starting them for a picture froze large sessions). Until it is
    /// ready, the last one shows.
    fn mix_before_cursor(&self, n: usize) -> Vec<[f32; 2]> {
        let Some(p) = self.multi.project.as_ref() else { return vec![[0.0; 2]; n] };
        let t = p.cursor();
        let key: ScopeKey = (p.version() + self.docs.iter().map(|d| d.version()).sum::<u64>(), (t * 1000.0) as i64);
        let a = &self.analysis;
        let finished = match a.scope_job.borrow_mut().as_mut() {
            Some((k, job)) => match job.try_take() {
                Some(Ok(frames)) => {
                    *a.scope_cache.borrow_mut() = Some((*k, frames));
                    true
                }
                // A mix that failed (a panic in it) shows silence for that
                // key rather than being tried again every frame.
                Some(Err(e)) => {
                    eprintln!("scope mix: {e}");
                    *a.scope_cache.borrow_mut() = Some((*k, Vec::new()));
                    true
                }
                None => false,
            },
            None => false,
        };
        if finished {
            *a.scope_job.borrow_mut() = None;
        }
        // The newest `n` of the mix made (the frames just before its cursor).
        let tail = |f: &[[f32; 2]]| {
            let mut v = vec![[0.0; 2]; n.saturating_sub(f.len())];
            v.extend_from_slice(&f[f.len().saturating_sub(n)..]);
            v
        };
        let cache = a.scope_cache.borrow();
        if let Some((k, f)) = cache.as_ref() {
            if *k == key {
                return tail(f);
            }
        }
        // One mix at a time: while one is being made (for this key or an
        // older one) none starts; the next call after it lands asks again.
        if a.scope_job.borrow().is_none() {
            let mut session = p.session.clone();
            let keep = |c: &mut Vec<af2_core::EffectSlot>| c.retain(|s| !af2_core::plugin::is_plugin(&s.effect));
            for tr in &mut session.tracks {
                keep(&mut tr.chain);
                if tr.instrument_plugin.take().is_some() {
                    tr.midi.clear();
                }
            }
            keep(&mut session.master_chain);
            let media: std::collections::HashMap<af2_core::MediaId, std::sync::Arc<af2_core::AudioBuffer>> =
                session.media.iter().filter_map(|m| self.media_buffer(m.id).map(|b| (m.id, b))).collect();
            let rate = session.rate.max(1);
            let n = SCOPE_MAX;
            // A light task: not listed, but a panic in it is caught.
            let job = crate::jobs::spawn("Scope mix", crate::jobs::Class::Light, move |_| {
                let span = n as f64 / rate as f64;
                let from = (t - span).max(0.0);
                let program = af2_engine::mix_program(&session, &|m| media.get(&m).cloned(), rate);
                let b = af2_engine::render(program, rate, from, from + span);
                let frames: Vec<[f32; 2]> = (0..n)
                    .map(|i| {
                        let l = b.channels.first().and_then(|c| c.get(i)).copied().unwrap_or(0.0);
                        let r = b.channels.get(1).and_then(|c| c.get(i)).copied().unwrap_or(l);
                        [l, r]
                    })
                    .collect();
                Ok(frames)
            });
            *a.scope_job.borrow_mut() = Some((key, job));
        }
        cache.as_ref().map_or_else(|| vec![[0.0; 2]; n], |(_, f)| tail(f))
    }

    /// The spectrum now: `size` / 2 bins in dB (0 Hz up to half the rate),
    /// then the rate as the last value.
    pub(crate) fn spectrum_now(&self, size: u32) -> Vec<f32> {
        let size = (size as usize).clamp(512, 16384).next_power_of_two();
        let (frames, rate) = self.frames_now(size);
        let mono: Vec<f32> = frames.iter().map(|f| (f[0] + f[1]) * 0.5).collect();
        let mut col = af2_dsp::fft::spectrogram(&mono, 0, mono.len(), 1, size).into_iter().next().unwrap_or_default();
        col.push(rate as f32);
        col
    }

    /// The Phase Wheel's bands (`n` frames, signal `a` against `b`: 0 L,
    /// 1 R, 2 mid, 3 side).
    pub(crate) fn phase_now(&self, n: u32, a: u8, b: u8) -> PhaseInfo {
        let n = (n as usize).clamp(1024, 16384);
        let (frames, rate) = self.frames_now(n);
        let p = phase::analyse(&frames, signal(a), signal(b), rate);
        let mut bins = Vec::with_capacity(p.bins.len() * 4);
        for b in &p.bins {
            bins.extend([b.phase, b.level, b.pitch, b.coherence]);
        }
        PhaseInfo { correlation: p.correlation, bins }
    }

    /// Feeds the live loudness meter what played since it last looked.
    pub(crate) fn loudness_now(&mut self) -> LoudnessInfo {
        let rate = af2_engine::scope::rate().max(1);
        if self.analysis.live.as_ref().is_none_or(|l| l.rate() != rate) {
            self.analysis.live = Some(LiveLoudness::new(rate));
            self.analysis.pos = af2_engine::scope::written();
        }
        if self.is_playing() {
            let (frames, pos) = af2_engine::scope::since(self.analysis.pos);
            self.analysis.pos = pos;
            if let Some(l) = &mut self.analysis.live {
                l.feed(&frames);
            }
        } else {
            self.analysis.pos = af2_engine::scope::written();
        }
        let l = self.analysis.live.as_ref().unwrap();
        LoudnessInfo {
            momentary: db_opt(l.momentary()),
            short_term: db_opt(l.short_term()),
            integrated: db_opt(l.integrated()),
            range: l.range().unwrap_or(0.0),
            true_peak: l.true_peak_db(),
            seconds: l.measured_secs(),
        }
    }

    pub(crate) fn loudness_reset(&mut self) {
        self.analysis.live = None;
    }

    /// Level Statistics of the selection (or the whole file), or in the
    /// Multitrack of the mix (its time selection, or all of it).
    pub(crate) fn level_stats(&self) -> LevelStats {
        let (what, buf) = if self.multitrack {
            let Some(p) = self.multi.project.as_ref() else { return LevelStats::default() };
            let (a, b, what) = match p.selection() {
                Some((a, b)) => (a, b, "mix selection"),
                None => (0.0, p.duration(), "mix"),
            };
            if b - a <= 1e-6 {
                return LevelStats::default();
            }
            (what, self.render_session(&p.session, a, b))
        } else {
            let Some(d) = self.doc() else { return LevelStats::default() };
            let what = if d.selection().is_some() { "selection" } else { "file" };
            (what, d.buf().slice(d.target()))
        };
        let s = loudness::analyze(&buf);
        LevelStats {
            valid: true,
            what: what.into(),
            integrated: db_opt(s.integrated_lufs),
            true_peak: s.true_peak_db,
            sample_peak: s.sample_peak_db,
            rms: s.rms_db,
            dc_offset: s.dc_offset,
            duration: s.duration,
        }
    }
}

#[cfg(test)]
mod tests {
    use af2_core::AudioBuffer;

    #[test]
    fn statistics_spectrum_and_phase_of_the_file_before_the_cursor() {
        let mut e = crate::new_editor_for_tests();
        let rate = 48_000;
        let n = rate as usize * 2;
        let mut b = AudioBuffer::new(rate, 2, n);
        for i in 0..n {
            let v = (i as f32 * std::f32::consts::TAU * 1000.0 / rate as f32).sin() * 0.5;
            b.channels[0][i] = v;
            b.channels[1][i] = v;
        }
        e.docs.push(af2_appcore::Doc::new(None, b));
        e.current = Some(0);
        let s = e.level_stats();
        assert!(s.valid && s.what == "file");
        assert!((s.sample_peak - (-6.02)).abs() < 0.1, "{}", s.sample_peak);
        assert!(s.integrated.is_finite());
        e.set_cursor(1.0);
        let sp = e.spectrum_now(4096);
        assert_eq!(*sp.last().unwrap(), rate as f32);
        let bins = &sp[..sp.len() - 1];
        let peak = bins.iter().enumerate().max_by(|a, b| a.1.total_cmp(b.1)).unwrap().0;
        let hz = peak as f32 * rate as f32 / 2.0 / bins.len() as f32;
        assert!((hz - 1000.0).abs() < 30.0, "{hz}");
        let p = e.phase_now(4096, 0, 1);
        assert!(p.correlation > 0.99, "identical channels: {}", p.correlation);
        assert_eq!(p.bins.len() % 4, 0);
        let l = e.loudness_now();
        assert_eq!(l.seconds, 0.0, "nothing played");
    }

    #[test]
    fn stopped_in_the_multitrack_the_mix_before_the_cursor_shows() {
        let mut e = crate::new_editor_for_tests();
        let mut b = AudioBuffer::new(48_000, 1, 96_000);
        for (i, v) in b.channels[0].iter_mut().enumerate() {
            *v = (i as f32 * std::f32::consts::TAU * 1000.0 / 48_000.0).sin() * 0.5;
        }
        e.docs.push(af2_appcore::Doc::new(None, b));
        e.current = Some(0);
        e.set_multitrack(true);
        assert!(e.mt_add_doc_clip(0, 0, 0.0));
        e.mt_set_cursor(1.0);
        // The first look starts the mix; a moment later it is there.
        let _ = e.spectrum_now(4096);
        let mut peak = 0.0f32;
        for _ in 0..200 {
            let sp = e.spectrum_now(4096);
            peak = sp[..sp.len() - 1].iter().copied().fold(f32::MIN, f32::max);
            if peak > -40.0 {
                break;
            }
            std::thread::sleep(std::time::Duration::from_millis(10));
        }
        assert!(peak > -40.0, "the tone shows: {peak}");
        // Panels asking for different sizes share that mix: nothing new
        // is made while the cursor and the session stay as they are.
        for _ in 0..5 {
            assert_eq!(e.frames_now(2048).0.len(), 2048);
            let _ = e.spectrum_now(4096);
            let _ = e.phase_now(16384, 0, 1);
            assert!(e.analysis.scope_job.borrow().is_none(), "no new mix");
        }
    }
}
