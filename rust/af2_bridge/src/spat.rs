// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.
// Adapted from AudiForm 2's app/src/spatialize_ui.rs (its meters, the
// stretch they and Preview listen to, and Preview's Source / Upmix /
// Fold), © The Audiform2 contributors, GPL-3.0-or-later.

//! Spatialize to Surround's live side: the meters (a level per speaker
//! and how far the stereo fold is from the original, worked out on a
//! thread once the settings have rested), and Preview, which plays a
//! stretch as the original, as the upmix on headphones, or as the upmix
//! folded back to stereo, switching in place.

use std::sync::{Arc, Mutex};
use std::time::{Duration, Instant};

use af2_core::space::{Monitor, SpaceLayout};
use af2_core::AudioBuffer;
use af2_space::render as upmix;

use crate::ffi::{SpatReading, SpotInfo, UpmixParams};
use crate::space::{pos_of, upmix_of};
use crate::Editor;

/// How long Preview plays.
const PREVIEW_SECS: f64 = 12.0;
/// How much of the file the meters listen to.
const ANALYSIS_SECS: f64 = 6.0;
/// The settings rest this long before the meters are worked out again.
const SETTLE: Duration = Duration::from_millis(250);

/// The meters' reading, and the thread that fills it in.
pub struct SpatMeters {
    /// The settings (and stretch) last seen, and when they changed.
    key: String,
    changed_at: Option<Instant>,
    /// The newest reading: the number of the measuring that made it.
    slot: Arc<Mutex<Option<(u64, SpatReading)>>>,
    /// Measurings started, and the one whose reading was last handed on.
    started: u64,
    seen: u64,
}

pub fn spat_meters_new() -> Box<SpatMeters> {
    Box::new(SpatMeters { key: String::new(), changed_at: None, slot: Arc::new(Mutex::new(None)), started: 0, seen: 0 })
}

/// The file's channels put into the room.
fn render(seg: &AudioBuffer, layout: SpaceLayout, spot: &SpotInfo, up: &UpmixParams) -> AudioBuffer {
    AudioBuffer {
        rate: seg.rate,
        channels: upmix::spatialize_with(layout, &pos_of(spot), &upmix_of(up), seg.rate, &seg.channels),
    }
}

/// Per speaker its level (dB), and how far the fold is from `seg`.
fn measure(seg: &AudioBuffer, layout: SpaceLayout, spot: &SpotInfo, up: &UpmixParams) -> SpatReading {
    let bed = render(seg, layout, spot, up);
    let db = bed
        .channels
        .iter()
        .map(|ch| {
            let ms = ch.iter().map(|v| v * v).sum::<f32>() / ch.len().max(1) as f32;
            (10.0 * ms.max(1e-12).log10()).max(-90.0)
        })
        .collect();
    let fold_db = upmix::fold_error_db(layout, &bed.channels, &seg.channels);
    SpatReading { ready: true, db, fold_db }
}

impl SpatMeters {
    /// Each tick while the window is open: starts the meters again once
    /// the settings have rested (upstream's keep_meters). True when a new
    /// reading has come in since the last call.
    pub fn keep(&mut self, ed: &Editor, layout: &str, spot: &SpotInfo, up: &UpmixParams) -> bool {
        let k = ed.spat_key(layout, spot, up);
        if k != self.key {
            self.key = k.clone();
            self.changed_at = Some(Instant::now());
        }
        if let Some(t) = self.changed_at {
            if t.elapsed() >= SETTLE {
                self.changed_at = None;
                let l = SpaceLayout::from_label(layout);
                if let (None, Some(l), Some(seg)) = (ed.spat_refusal(), l, ed.spat_stretch(ANALYSIS_SECS)) {
                    self.started += 1;
                    let (n, spot, up, slot) = (self.started, *spot, *up, Arc::clone(&self.slot));
                    std::thread::spawn(move || {
                        let r = measure(&seg, l, &spot, &up);
                        if let Ok(mut s) = slot.lock() {
                            // A later measuring that finished first wins.
                            if s.as_ref().is_none_or(|(m, _)| *m < n) {
                                *s = Some((n, r));
                            }
                        }
                    });
                }
            }
        }
        let newest = self.slot.lock().ok().and_then(|s| s.as_ref().map(|(n, _)| *n)).unwrap_or(0);
        let fresh = newest != self.seen;
        self.seen = newest;
        fresh
    }

    /// The latest reading (`ready` false before the first).
    pub fn reading(&self) -> SpatReading {
        self.slot
            .lock()
            .ok()
            .and_then(|s| s.as_ref().map(|(_, r)| r.clone()))
            .unwrap_or_default()
    }

    /// Settings changed and not yet measured, or a measuring running.
    pub fn working(&self) -> bool {
        let newest = self.slot.lock().ok().and_then(|s| s.as_ref().map(|(n, _)| *n)).unwrap_or(0);
        self.changed_at.is_some() || newest < self.started
    }
}

/// A stereo spot's left and right sides in the room (upstream's
/// pan::sides, as its room view draws them): [lx, ly, rx, ry].
pub fn spat_sides(spot: &SpotInfo) -> Vec<f32> {
    let [l, r] = af2_space::pan::sides(&pos_of(spot));
    vec![l[0], l[1], r[0], r[1]]
}

/// The last preview: its settings, the stretch and its upmix, so
/// switching what is heard needs no new render (the UI thread's).
type Preview = (String, AudioBuffer, AudioBuffer);
thread_local! {
    static PREVIEW: std::cell::RefCell<Option<Preview>> = const { std::cell::RefCell::new(None) };
}

/// The window closed: the preview's audio let go.
pub fn spatialize_preview_clear() {
    PREVIEW.with(|p| p.borrow_mut().take());
}

impl Editor {
    /// Why the open file cannot be spatialized ("" when it can).
    pub(crate) fn spatialize_refusal(&self) -> String {
        self.spat_refusal().unwrap_or_default()
    }

    fn spat_refusal(&self) -> Option<String> {
        if self.multitrack {
            return Some(af2_upstream_app::i18n::tr("Open a file in the Waveform editor first.").to_string());
        }
        let Some(d) = self.doc() else {
            return Some(af2_upstream_app::i18n::tr("Open a file in the Waveform editor first.").to_string());
        };
        let n = d.channels();
        (n > 2).then(|| format!("This file already has {n} channels: Spatialize takes a mono or stereo file."))
    }

    /// A key for "the same settings on the same stretch".
    fn spat_key(&self, layout: &str, spot: &SpotInfo, up: &UpmixParams) -> String {
        let at = self.doc().map(|d| (d.id, d.version(), d.frames(), d.cursor(), d.selection(), d.channels()));
        format!("{layout}|{:?}|{:?}|{at:?}", pos_of(spot), upmix_of(up))
    }

    /// The stretch Preview and the meters listen to: from the selection
    /// or the playhead, `secs` long (moved back if the file ends sooner).
    fn spat_stretch(&self, secs: f64) -> Option<AudioBuffer> {
        let d = self.doc()?;
        let rate = d.rate() as f64;
        let from = match d.selection() {
            Some((a, b)) if b - a > 1e-6 => a,
            _ => d.cursor(),
        };
        let len = (secs * rate) as usize;
        let a = ((from.max(0.0) * rate) as usize).min(d.frames());
        let b = (a + len).min(d.frames());
        let a = if b - a < rate as usize / 2 { b.saturating_sub(len) } else { a };
        (b > a).then(|| d.buf().slice(af2_core::Range::new(a, b)))
    }

    /// Preview: plays a stretch as the original (`hear` 0), the upmix on
    /// headphones (1) or the upmix folded to stereo (2), from `at`
    /// seconds into it. False when there is nothing to play.
    pub(crate) fn spatialize_hear(&mut self, layout: &str, spot: &SpotInfo, up: &UpmixParams, hear: u8, at: f64) -> bool {
        let Some(l) = SpaceLayout::from_label(layout) else { return false };
        if self.spat_refusal().is_some() || self.engine.is_none() {
            return false;
        }
        let Some(heard) = self.spat_heard(l, spot, up, hear) else { return false };
        let len = heard.duration_secs();
        self.stop_sent = false;
        if let Some(e) = &mut self.engine {
            e.set_program(af2_engine::buffer_program(Arc::new(heard)));
            e.play(at.clamp(0.0, len), None, false, len);
        }
        // The file's own program again on the next play.
        self.program = None;
        self.spec.pending_play = None;
        true
    }

    /// What Preview plays for `hear`, from the last preview's render when
    /// the settings and stretch are the same.
    fn spat_heard(&self, layout: SpaceLayout, spot: &SpotInfo, up: &UpmixParams, hear: u8) -> Option<AudioBuffer> {
        let k = self.spat_key(layout.label(), spot, up);
        PREVIEW.with(|p| {
            let mut p = p.borrow_mut();
            if p.as_ref().is_none_or(|(pk, _, _)| *pk != k) {
                let seg = self.spat_stretch(PREVIEW_SECS)?;
                let bed = render(&seg, layout, spot, up);
                *p = Some((k, seg, bed));
            }
            let (_, seg, bed) = p.as_ref()?;
            Some(heard(layout, seg, bed, hear))
        })
    }
}

/// The stretch as heard: the original, the upmix around your head, or
/// the upmix folded back to stereo.
fn heard(layout: SpaceLayout, seg: &AudioBuffer, bed: &AudioBuffer, hear: u8) -> AudioBuffer {
    let rate = seg.rate;
    match hear {
        0 if seg.num_channels() == 1 => AudioBuffer { rate, channels: vec![seg.channels[0].clone(), seg.channels[0].clone()] },
        0 => seg.clone(),
        2 => {
            let (l, r) = upmix::downmix(layout, &bed.channels);
            AudioBuffer { rate, channels: vec![l, r] }
        }
        _ => {
            let mut m = af2_space::Monitoring::new(layout, Monitor::Binaural, rate);
            let inter = bed.to_interleaved();
            let mut out = vec![0.0f32; bed.frames() * 2];
            m.process(&inter, &mut out);
            AudioBuffer::from_interleaved(rate, 2, &out)
        }
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    fn editor_with(channels: usize, secs: f64) -> Editor {
        let mut e = crate::new_editor_for_tests();
        let rate = 8000;
        let n = (secs * rate as f64) as usize;
        let mut b = AudioBuffer::new(rate, channels, n);
        for (c, ch) in b.channels.iter_mut().enumerate() {
            ch.iter_mut().enumerate().for_each(|(i, v)| *v = ((i * (c + 1) % 40) as f32 / 40.0 - 0.5) * 0.5);
        }
        e.docs.push(af2_appcore::Doc::new(None, b));
        e.current = Some(0);
        e
    }

    fn settle(m: &mut SpatMeters, e: &Editor, layout: &str, spot: &SpotInfo, up: &UpmixParams) -> SpatReading {
        let t = Instant::now();
        while t.elapsed() < Duration::from_secs(10) {
            if m.keep(e, layout, spot, up) && !m.working() {
                return m.reading();
            }
            std::thread::sleep(Duration::from_millis(20));
        }
        panic!("no reading");
    }

    #[test]
    fn the_meters_read_each_speaker_and_the_fold() {
        let e = editor_with(2, 10.0);
        let mut m = spat_meters_new();
        assert!(!m.reading().ready, "nothing before the first measuring");
        let spot = crate::space::spatialize_start();
        let mut up = crate::space::spatialize_upmix_start();
        let r = settle(&mut m, &e, "5.1", &spot, &up);
        assert_eq!(r.db.len(), 6);
        assert!(r.db[0] > -60.0 && r.db[1] > -60.0, "{:?}", r.db);
        assert!(r.fold_db.is_finite());
        // Exact: the fold gives the original back.
        up.exact = true;
        let r = settle(&mut m, &e, "7.1.4", &spot, &up);
        assert_eq!(r.db.len(), 12);
        assert!(r.fold_db < -40.0, "{}", r.fold_db);
        // Nothing changed: no new measuring.
        assert!(!m.keep(&e, "7.1.4", &spot, &up));
        assert!(!m.working());
    }

    #[test]
    fn a_file_of_more_than_two_channels_is_refused_and_not_measured() {
        let e = editor_with(4, 2.0);
        assert!(e.spatialize_refusal().contains("4 channels"));
        let mut m = spat_meters_new();
        let (spot, up) = (crate::space::spatialize_start(), crate::space::spatialize_upmix_start());
        m.keep(&e, "5.1", &spot, &up);
        std::thread::sleep(SETTLE + Duration::from_millis(50));
        m.keep(&e, "5.1", &spot, &up);
        assert!(!m.working() && !m.reading().ready);
        assert!(editor_with(1, 1.0).spatialize_refusal().is_empty());
    }

    #[test]
    fn preview_hears_the_source_the_upmix_or_the_fold() {
        let e = editor_with(1, 20.0);
        let (spot, up) = (crate::space::spatialize_start(), crate::space::spatialize_upmix_start());
        let l = SpaceLayout::Surround51;
        // Twelve seconds from the playhead, two channels whatever is heard.
        let src = e.spat_heard(l, &spot, &up, 0).unwrap();
        assert_eq!(src.num_channels(), 2);
        assert_eq!(src.frames(), 12 * 8000);
        assert_eq!(src.channels[0], src.channels[1], "a mono file heard as itself");
        let fold = e.spat_heard(l, &spot, &up, 2).unwrap();
        let bin = e.spat_heard(l, &spot, &up, 1).unwrap();
        assert_eq!((fold.num_channels(), bin.num_channels()), (2, 2));
        assert_eq!((fold.frames(), bin.frames()), (src.frames(), src.frames()));
        assert_ne!(fold.channels[0], bin.channels[0]);
        spatialize_preview_clear();
    }

    #[test]
    fn a_stereo_spot_has_its_sides_either_side() {
        let spot = crate::space::spatialize_start();
        let lr = spat_sides(&spot);
        assert_eq!(lr.len(), 4);
        assert!(lr[0] < lr[2], "left on the left: {lr:?}");
        // Turned a quarter clockwise: the left side in front.
        let turned = spat_sides(&SpotInfo { y: 0.0, rotation: 90.0, ..spot });
        assert!(turned[1] > turned[3], "{turned:?}");
    }

    #[test]
    fn the_stretch_starts_at_the_selection_and_backs_off_the_end() {
        let mut e = editor_with(2, 10.0);
        let d = &mut e.docs[0];
        d.set_selection(9.9, 10.0);
        let s = e.spat_stretch(6.0).unwrap();
        assert_eq!(s.frames(), 6 * 8000, "moved back from the end");
    }
}
