// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.

//! A first look at files dragged over the Multitrack, for the ghost clips
//! that show where they will land (src/multitrack/MultitrackView): each
//! file's length from its header, then a coarse picture of its sound, read
//! on threads of their own so the drag never waits.
//!
//! * The length comes from Symphonia's probe (the WAV/AIFF chunk sizes,
//!   FLAC's STREAMINFO, MP3's Xing/Info header or its bitrate, MP4's
//!   tables): a few kilobytes read, not the file decoded.
//! * The picture is [`BUCKETS`] (min, max) pairs over the whole file, its
//!   channels together. The file is decoded from the start for
//!   [`SEQ_BUDGET`]; what is left of a longer one is sampled by seeking to
//!   each bucket not yet filled and decoding a packet there, for at most
//!   [`TOTAL_BUDGET`] in all; what is not read by then stays empty (NaN).
//!   It is handed over as it fills, so the waveform draws in as it comes.
//! * Results are kept by path, modification time and size, so the same
//!   file dragged again is drawn at once. A file no longer wanted (the
//!   drag left) stops being read and is forgotten unless finished.

use std::collections::{HashMap, HashSet};
use std::fs::File;
use std::path::{Path, PathBuf};
use std::sync::atomic::{AtomicBool, AtomicU64, Ordering};
use std::sync::{Arc, Condvar, Mutex};
use std::time::{Duration, Instant, SystemTime};

use symphonia::core::audio::SampleBuffer;
use symphonia::core::codecs::{DecoderOptions, CODEC_TYPE_NULL};
use symphonia::core::errors::Error as SymError;
use symphonia::core::formats::{FormatOptions, FormatReader, SeekMode, SeekTo};
use symphonia::core::io::{MediaSource, MediaSourceStream};
use symphonia::core::meta::MetadataOptions;
use symphonia::core::probe::Hint;
use symphonia::core::units::Time;

use crate::ffi;

/// (min, max) pairs in a picture.
pub const BUCKETS: usize = 1024;
/// Decoding from the start goes on this long before the rest is sampled.
const SEQ_BUDGET: Duration = Duration::from_millis(350);
/// All the reading of one file stops after this long.
const TOTAL_BUDGET: Duration = Duration::from_secs(4);
/// How often a picture being read is handed over.
const PUBLISH_EVERY: Duration = Duration::from_millis(40);
/// Files decoded at once (lengths are all read at once).
const MAX_DECODING: usize = 2;
/// Finished files remembered.
const CACHE_MAX: usize = 64;

#[derive(Clone, PartialEq, Eq, Debug)]
struct Key {
    mtime: Option<SystemTime>,
    len: u64,
}

fn key_of(p: &Path) -> Option<Key> {
    let m = std::fs::metadata(p).ok()?;
    m.is_file().then(|| Key { mtime: m.modified().ok(), len: m.len() })
}

struct Entry {
    key: Key,
    seconds: Option<f64>,
    failed: bool,
    peaks: Vec<f32>,
    done: bool,
    cancel: Arc<AtomicBool>,
    used: u64,
}

#[derive(Default)]
struct State {
    entries: HashMap<PathBuf, Entry>,
    stamp: u64,
}

static STATE: Mutex<Option<State>> = Mutex::new(None);
static VERSION: AtomicU64 = AtomicU64::new(0);
/// Times a file was read (tests: a second drag of the same file reads nothing).
static READS: AtomicU64 = AtomicU64::new(0);
static SLOTS: (Mutex<usize>, Condvar) = (Mutex::new(0), Condvar::new());

fn with_state<R>(f: impl FnOnce(&mut State) -> R) -> R {
    let mut g = STATE.lock().unwrap_or_else(|e| e.into_inner());
    f(g.get_or_insert_with(State::default))
}

/// What the files being dragged are: these paths are read (when not known
/// yet); any other one still being read stops and is forgotten.
pub fn drag_peek_want(paths: &[String]) {
    let wanted: HashSet<PathBuf> = paths.iter().map(PathBuf::from).collect();
    let mut start = Vec::new();
    with_state(|s| {
        s.entries.retain(|p, e| {
            let keep = e.done || wanted.contains(p);
            if !keep {
                e.cancel.store(true, Ordering::Relaxed);
            }
            keep
        });
        for p in &wanted {
            let Some(key) = key_of(p) else { continue };
            s.stamp += 1;
            let stamp = s.stamp;
            if let Some(e) = s.entries.get_mut(p) {
                if e.key == key {
                    e.used = stamp;
                    continue;
                }
                e.cancel.store(true, Ordering::Relaxed);
            }
            let cancel = Arc::new(AtomicBool::new(false));
            s.entries.insert(
                p.clone(),
                Entry { key, seconds: None, failed: false, peaks: Vec::new(), done: false, cancel: cancel.clone(), used: stamp },
            );
            start.push((p.clone(), cancel));
        }
        // The least recently dragged finished files go first.
        while s.entries.len() > CACHE_MAX {
            let Some(old) = s.entries.iter().filter(|(_, e)| e.done).min_by_key(|(_, e)| e.used).map(|(p, _)| p.clone())
            else {
                break;
            };
            s.entries.remove(&old);
        }
    });
    if !start.is_empty() {
        VERSION.fetch_add(1, Ordering::Relaxed);
    }
    for (p, cancel) in start {
        READS.fetch_add(1, Ordering::Relaxed);
        let _ = std::thread::Builder::new().name("af2-drag-peek".into()).spawn(move || read_file(&p, &cancel));
    }
}

/// What is known of a dragged file so far.
pub fn drag_peek_get(path: &str) -> ffi::DragPeek {
    with_state(|s| match s.entries.get(Path::new(path)) {
        Some(e) => ffi::DragPeek {
            known: e.seconds.is_some(),
            seconds: e.seconds.unwrap_or(0.0),
            failed: e.failed,
            done: e.done,
            has_peaks: !e.peaks.is_empty(),
        },
        None => ffi::DragPeek { known: false, seconds: 0.0, failed: false, done: false, has_peaks: false },
    })
}

/// Its picture so far: [`BUCKETS`] (min, max) pairs, NaN where not read
/// (empty before anything is).
pub fn drag_peek_peaks(path: &str) -> Vec<f32> {
    with_state(|s| s.entries.get(Path::new(path)).map(|e| e.peaks.clone()).unwrap_or_default())
}

/// Bumps whenever anything above changes.
pub fn drag_peek_version() -> u64 {
    VERSION.load(Ordering::Relaxed)
}

/// Files read so far (tests).
pub fn drag_peek_reads() -> u64 {
    READS.load(Ordering::Relaxed)
}

/// Whether `path` is a file the Multitrack takes (audio or a session), by
/// its extension.
pub fn drop_takes(path: &str) -> bool {
    let p = Path::new(path);
    crate::drop_layout::is_audio_path(p) || crate::drop_layout::is_session_path(p)
}

/// Hands a change over, if the file is still wanted as this read of it.
fn publish(path: &Path, cancel: &Arc<AtomicBool>, f: impl FnOnce(&mut Entry)) -> bool {
    let ok = with_state(|s| match s.entries.get_mut(path) {
        Some(e) if Arc::ptr_eq(&e.cancel, cancel) && !cancel.load(Ordering::Relaxed) => {
            f(e);
            true
        }
        _ => false,
    });
    if ok {
        VERSION.fetch_add(1, Ordering::Relaxed);
    }
    ok
}

/// One of [`MAX_DECODING`] places to decode, held while it lives.
struct Slot;

impl Slot {
    fn take(cancel: &AtomicBool) -> Option<Slot> {
        let (m, cv) = &SLOTS;
        let mut n = m.lock().unwrap_or_else(|e| e.into_inner());
        while *n >= MAX_DECODING {
            if cancel.load(Ordering::Relaxed) {
                return None;
            }
            n = cv.wait_timeout(n, Duration::from_millis(50)).unwrap_or_else(|e| e.into_inner()).0;
        }
        *n += 1;
        Some(Slot)
    }
}

impl Drop for Slot {
    fn drop(&mut self) {
        let (m, cv) = &SLOTS;
        *m.lock().unwrap_or_else(|e| e.into_inner()) -= 1;
        cv.notify_one();
    }
}

fn read_file(path: &Path, cancel: &Arc<AtomicBool>) {
    let ext = path.extension().and_then(|e| e.to_str()).unwrap_or("").to_ascii_lowercase();
    let probed = File::open(path).ok().and_then(|f| probe(Box::new(f), &ext));
    let Some(info) = probed else {
        publish(path, cancel, |e| {
            e.failed = true;
            e.done = true;
        });
        return;
    };
    if !publish(path, cancel, |e| e.seconds = info.seconds) {
        return;
    }
    let Some(_slot) = Slot::take(cancel) else { return };
    let mut last = Instant::now();
    let result = read_peaks(path, &ext, cancel, |peaks, seconds, done| {
        // Handed over every so often, and at the end.
        if !done && last.elapsed() < PUBLISH_EVERY {
            return true;
        }
        last = Instant::now();
        let peaks = peaks.to_vec();
        publish(path, cancel, |e| {
            e.peaks = peaks;
            if seconds.is_some() {
                e.seconds = seconds;
            }
            e.done = done;
        })
    });
    if result.is_none() {
        publish(path, cancel, |e| e.done = true);
    }
}

/// What a file's header says.
#[derive(Debug, Clone, Copy, PartialEq)]
pub struct Probe {
    pub seconds: Option<f64>,
    pub rate: u32,
    pub channels: usize,
}

fn open_format(src: Box<dyn MediaSource>, ext: &str) -> Option<Box<dyn FormatReader>> {
    let mss = MediaSourceStream::new(src, Default::default());
    let mut hint = Hint::new();
    if !ext.is_empty() {
        hint.with_extension(ext);
    }
    // Gapless, as af2_io decodes: the length matches the file once opened.
    let opts = FormatOptions { enable_gapless: true, ..Default::default() };
    symphonia::default::get_probe().format(&hint, mss, &opts, &MetadataOptions::default()).ok().map(|p| p.format)
}

/// The length of a file from its header, without decoding it (None when
/// it is not a file Symphonia reads; `seconds` None when the header does
/// not say).
pub fn probe(src: Box<dyn MediaSource>, ext: &str) -> Option<Probe> {
    let format = open_format(src, ext)?;
    let t = format.tracks().iter().find(|t| t.codec_params.codec != CODEC_TYPE_NULL)?;
    let p = &t.codec_params;
    let rate = p.sample_rate.unwrap_or(0);
    let seconds = match (p.n_frames, rate) {
        (Some(n), r) if r > 0 && n > 0 => Some(n as f64 / r as f64),
        _ => None,
    };
    Some(Probe { seconds, rate, channels: p.channels.map_or(0, |c| c.count()) })
}

/// Folds interleaved `samples` (`ch` channels) starting at frame `start`
/// into `peaks` spread over `total` frames.
fn fold(peaks: &mut [f32], total: u64, start: u64, samples: &[f32], ch: usize) {
    let n = (peaks.len() / 2) as u64;
    let frames = (samples.len() / ch.max(1)) as u64;
    let mut f = start;
    let end = (start + frames).min(total);
    while f < end {
        let b = f * n / total;
        // The first frame of the next bucket.
        let next = ((b + 1) * total).div_ceil(n).min(end);
        let (mut lo, mut hi) = (f32::MAX, f32::MIN);
        for &v in &samples[((f - start) as usize) * ch..((next - start) as usize) * ch] {
            lo = lo.min(v);
            hi = hi.max(v);
        }
        let i = 2 * b as usize;
        if peaks[i].is_nan() {
            peaks[i] = lo;
            peaks[i + 1] = hi;
        } else {
            peaks[i] = peaks[i].min(lo);
            peaks[i + 1] = peaks[i + 1].max(hi);
        }
        f = next.max(f + 1);
    }
}

/// Reads the picture of a file, calling `out(peaks, seconds, done)` as it
/// fills (`seconds` the exact length once the whole file was decoded);
/// stops when `out` says false or `cancel` is set. None when the file
/// cannot be decoded at all.
pub fn read_peaks(
    path: &Path,
    ext: &str,
    cancel: &AtomicBool,
    mut out: impl FnMut(&[f32], Option<f64>, bool) -> bool,
) -> Option<()> {
    let began = Instant::now();
    let mut format = open_format(Box::new(File::open(path).ok()?), ext)?;
    let track = format.tracks().iter().find(|t| t.codec_params.codec != CODEC_TYPE_NULL)?.clone();
    let id = track.id;
    let params = track.codec_params.clone();
    let mut decoder = symphonia::default::get_codecs().make(&params, &DecoderOptions::default()).ok()?;
    let rate = params.sample_rate.unwrap_or(0).max(1);
    // Packet times to frames.
    let tb = params.time_base;
    let to_frame = |ts: u64| match tb {
        Some(tb) => {
            let t = tb.calc_time(ts);
            ((t.seconds as f64 + t.frac) * rate as f64).round() as u64
        }
        None => ts,
    };
    let total = params.n_frames.filter(|&n| n > 0);
    // Unknown length: blocks of a fixed size, spread over buckets at the end.
    const BLOCK: u64 = 4096;
    let mut blocks: Vec<f32> = Vec::new();
    let mut peaks = vec![f32::NAN; 2 * BUCKETS];
    let mut sample_buf: Option<SampleBuffer<f32>> = None;
    let mut pos: u64 = 0;
    let mut sampling = false; // seeking from bucket to bucket
    let mut next_bucket = 0usize;
    let mut seek_failed = false;
    let mut errors = 0usize;
    loop {
        if cancel.load(Ordering::Relaxed) {
            return Some(());
        }
        if began.elapsed() > TOTAL_BUDGET {
            break;
        }
        if let Some(total) = total {
            if !sampling && !seek_failed && began.elapsed() > SEQ_BUDGET {
                sampling = true;
                next_bucket = (pos * BUCKETS as u64 / total) as usize + 1;
            }
            if sampling {
                // The next bucket nothing has been read into yet.
                while next_bucket < BUCKETS && !peaks[2 * next_bucket].is_nan() {
                    next_bucket += 1;
                }
                if next_bucket >= BUCKETS {
                    break;
                }
                let frame = next_bucket as u64 * total / BUCKETS as u64;
                let time = Time::new(frame / rate as u64, (frame % rate as u64) as f64 / rate as f64);
                match format.seek(SeekMode::Coarse, SeekTo::Time { time, track_id: Some(id) }) {
                    Ok(_) => decoder.reset(),
                    Err(_) => {
                        // Not seekable after all: on from where it was.
                        seek_failed = true;
                        sampling = false;
                        let _ = format.seek(
                            SeekMode::Coarse,
                            SeekTo::Time { time: Time::new(pos / rate as u64, 0.0), track_id: Some(id) },
                        );
                        continue;
                    }
                }
                next_bucket += 1;
            }
        }
        let packet = match format.next_packet() {
            Ok(p) => p,
            Err(SymError::IoError(e)) if e.kind() == std::io::ErrorKind::UnexpectedEof => {
                if sampling {
                    continue;
                }
                // The whole file decoded: its exact length too.
                let secs = (pos > 0).then(|| pos as f64 / rate as f64);
                finish(&mut peaks, &blocks, total, secs, &mut out);
                return Some(());
            }
            Err(SymError::ResetRequired) => {
                decoder = symphonia::default::get_codecs().make(&params, &DecoderOptions::default()).ok()?;
                continue;
            }
            Err(SymError::DecodeError(_)) if sampling || errors < 100 => {
                errors += usize::from(!sampling);
                continue;
            }
            Err(_) => break,
        };
        if packet.track_id() != id {
            continue;
        }
        let at = if sampling { to_frame(packet.ts()) } else { pos };
        let decoded = match decoder.decode(&packet) {
            Ok(d) => d,
            Err(SymError::DecodeError(_)) | Err(SymError::IoError(_)) if sampling || errors < 100 => {
                errors += usize::from(!sampling);
                continue;
            }
            Err(_) => break,
        };
        let spec = *decoded.spec();
        let ch = spec.channels.count().max(1);
        let buf = match &mut sample_buf {
            Some(b) if b.capacity() >= decoded.capacity() * ch => b,
            _ => sample_buf.insert(SampleBuffer::new(decoded.capacity() as u64, spec)),
        };
        buf.copy_interleaved_ref(decoded);
        let s = buf.samples();
        let frames = (s.len() / ch) as u64;
        match total {
            Some(total) => fold(&mut peaks, total, at, s, ch),
            None => {
                // Into fixed blocks, by frame.
                for (k, frame) in s.chunks_exact(ch).enumerate() {
                    let b = ((pos + k as u64) / BLOCK) as usize;
                    if blocks.len() <= 2 * b {
                        blocks.resize(2 * b + 2, f32::NAN);
                    }
                    for &v in frame {
                        if blocks[2 * b].is_nan() {
                            blocks[2 * b] = v;
                            blocks[2 * b + 1] = v;
                        }
                        blocks[2 * b] = blocks[2 * b].min(v);
                        blocks[2 * b + 1] = blocks[2 * b + 1].max(v);
                    }
                }
            }
        }
        if !sampling {
            pos += frames;
        }
        if total.is_some() && !out(&peaks, None, false) {
            return Some(());
        }
    }
    // Out of time (or the rest unreadable): what was read.
    finish(&mut peaks, &blocks, total, None, &mut out);
    Some(())
}

fn finish(
    peaks: &mut [f32],
    blocks: &[f32],
    total: Option<u64>,
    secs: Option<f64>,
    out: &mut impl FnMut(&[f32], Option<f64>, bool) -> bool,
) {
    if total.is_none() {
        // Spread the blocks over the buckets; a length only when all was read.
        let nb = (blocks.len() / 2) as u64;
        if nb > 0 && secs.is_some() {
            for b in 0..nb as usize {
                let pair = &blocks[2 * b..2 * b + 2];
                if !pair[0].is_nan() {
                    fold(peaks, nb, b as u64, pair, 2);
                }
            }
        } else if secs.is_none() {
            out(&[], None, true);
            return;
        }
    }
    out(peaks, secs, true);
}

#[cfg(test)]
mod tests {
    use super::*;
    use std::io::{Read, Seek, SeekFrom, Write};

    /// A file that counts the bytes read from it.
    struct Counting(File, Arc<AtomicU64>);
    impl Read for Counting {
        fn read(&mut self, b: &mut [u8]) -> std::io::Result<usize> {
            let n = self.0.read(b)?;
            self.1.fetch_add(n as u64, Ordering::Relaxed);
            Ok(n)
        }
    }
    impl Seek for Counting {
        fn seek(&mut self, p: SeekFrom) -> std::io::Result<u64> {
            self.0.seek(p)
        }
    }
    impl MediaSource for Counting {
        fn is_seekable(&self) -> bool {
            true
        }
        fn byte_len(&self) -> Option<u64> {
            self.0.metadata().ok().map(|m| m.len())
        }
    }

    fn dir() -> PathBuf {
        let d = std::env::temp_dir().join(format!("af2_drag_peek_{}", std::process::id()));
        std::fs::create_dir_all(&d).unwrap();
        d
    }

    /// A 16-bit stereo WAV of a tone growing louder: `secs` long.
    fn write_wav(path: &Path, rate: u32, secs: f64) {
        let frames = (rate as f64 * secs) as u32;
        let mut f = std::io::BufWriter::new(File::create(path).unwrap());
        let data = frames * 4;
        f.write_all(b"RIFF").unwrap();
        f.write_all(&(36 + data).to_le_bytes()).unwrap();
        f.write_all(b"WAVEfmt ").unwrap();
        for v in [16u32.to_le_bytes(), [1, 0, 2, 0], rate.to_le_bytes(), (rate * 4).to_le_bytes(), [4, 0, 16, 0]] {
            f.write_all(&v).unwrap();
        }
        f.write_all(b"data").unwrap();
        f.write_all(&data.to_le_bytes()).unwrap();
        for i in 0..frames {
            let amp = i as f64 / frames as f64;
            let v = (amp * 30000.0 * (i as f64 * 0.05).sin()) as i16;
            f.write_all(&v.to_le_bytes()).unwrap();
            f.write_all(&0i16.to_le_bytes()).unwrap();
        }
    }

    fn probe_counting(path: &Path) -> (Probe, u64) {
        let n = Arc::new(AtomicU64::new(0));
        let p = probe(Box::new(Counting(File::open(path).unwrap(), n.clone())), "").unwrap();
        (p, n.load(Ordering::Relaxed))
    }

    #[test]
    fn the_length_of_a_wav_and_a_flac_comes_from_the_header() {
        let d = dir();
        let wav = d.join("long.wav");
        write_wav(&wav, 44_100, 120.0); // ~21 MB
        let (p, read) = probe_counting(&wav);
        assert_eq!(p.seconds, Some(120.0));
        assert_eq!((p.rate, p.channels), (44_100, 2));
        let size = std::fs::metadata(&wav).unwrap().len();
        assert!(read < size / 50, "read {read} of {size}");

        // FLAC: 90 s of a ramp, through af2_io's own writer.
        let flac = d.join("long.flac");
        let rate = 48_000u32;
        let frames = rate as usize * 90;
        let mut w = af2_io::export::flac::FlacWriter::new(File::create(&flac).unwrap(), rate, 1, 16, 5, &[]).unwrap();
        let block: Vec<i32> = (0..rate as i32).map(|i| (i % 2000) * 10 - 10000).collect();
        for _ in 0..frames / rate as usize {
            w.write(&block).unwrap();
        }
        w.finish().unwrap();
        let (p, read) = probe_counting(&flac);
        assert_eq!(p.seconds, Some(90.0));
        let size = std::fs::metadata(&flac).unwrap().len();
        assert!(read < size / 4, "read {read} of {size}");
        std::fs::remove_dir_all(&d).ok();
    }

    #[test]
    fn peaks_fill_the_buckets_and_follow_the_sound() {
        let d = dir().join("peaks");
        std::fs::create_dir_all(&d).unwrap();
        let wav = d.join("ramp.wav");
        write_wav(&wav, 8000, 10.0);
        let mut last = Vec::new();
        let mut secs = None;
        read_peaks(&wav, "wav", &AtomicBool::new(false), |p, s, done| {
            if done {
                last = p.to_vec();
                secs = s;
            }
            true
        })
        .unwrap();
        assert_eq!(last.len(), 2 * BUCKETS);
        assert_eq!(secs, Some(10.0));
        assert!(last.iter().all(|v| !v.is_nan()));
        // Louder towards the end, as the tone grows.
        let hi = |r: std::ops::Range<usize>| r.map(|b| last[2 * b + 1]).fold(f32::MIN, f32::max);
        let (quiet, loud) = (hi(0..20), hi(BUCKETS - 20..BUCKETS));
        assert!(quiet < 0.05 && loud > 0.85, "{quiet} {loud}");
        std::fs::remove_dir_all(&d).ok();
    }

    #[test]
    fn a_file_dragged_again_is_not_read_again() {
        let d = dir().join("cache");
        std::fs::create_dir_all(&d).unwrap();
        let wav = d.join("again.wav");
        write_wav(&wav, 8000, 4.0);
        let path = wav.to_string_lossy().to_string();
        let reads = drag_peek_reads();
        drag_peek_want(std::slice::from_ref(&path));
        let t = Instant::now();
        while !drag_peek_get(&path).done {
            assert!(t.elapsed() < Duration::from_secs(10));
            std::thread::sleep(Duration::from_millis(5));
        }
        let got = drag_peek_get(&path);
        assert!(got.known && got.has_peaks && !got.failed);
        assert_eq!(got.seconds, 4.0);
        assert_eq!(drag_peek_peaks(&path).len(), 2 * BUCKETS);
        // The drag leaves and comes back: known at once, nothing read.
        drag_peek_want(&[]);
        let after = drag_peek_reads();
        assert_eq!(after, reads + 1);
        drag_peek_want(std::slice::from_ref(&path));
        assert!(drag_peek_get(&path).done);
        assert_eq!(drag_peek_reads(), after);
        // Changed on disk: read again.
        std::thread::sleep(Duration::from_millis(20));
        write_wav(&wav, 8000, 2.0);
        drag_peek_want(std::slice::from_ref(&path));
        assert_eq!(drag_peek_reads(), after + 1);
        drag_peek_want(&[]);
        std::fs::remove_dir_all(&d).ok();
    }
}

