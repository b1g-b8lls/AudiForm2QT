// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.
// Adapted from AudiForm 2's app/src/export.rs (the export dialog's
// options and summary, the background jobs, what happens when they
// finish), © The Audiform2 contributors, GPL-3.0-or-later.

//! The export dialog's work: Save Audio As, Save Selection As, Export
//! Multitrack Mixdown and Track Stems, with the rate, channels, bit depth
//! and dither (or MP3 bitrate), FLAC compression and a loudness target.
//! Files are written on a thread with progress and Cancel; a failed or
//! cancelled export leaves no partial file. Whole-session mixdowns and
//! stems ring on until the effects have died away, as upstream's do.

use std::path::{Path, PathBuf};
use std::sync::atomic::{AtomicBool, AtomicU64, Ordering};
use std::sync::Arc;

use af2_appcore::project_ops::{only_track, stem_tracks};
use af2_core::{AudioBuffer, Range, Session};
use af2_io::export::{
    self as ex, ChannelChoice, Container, LoudnessTarget, MarkerOut, Meta, Options, Report, SampleFormat, Tag,
};

use crate::ffi::{ExportOptions, ExportPlan};
use crate::jobs::{self, Class, Ctx, Handle};
use crate::Editor;

/// What a finished job does.
enum Then {
    /// The open file was saved: it takes the new path (and the converted
    /// audio, when the export changed it).
    SaveDoc { doc: u64, path: PathBuf },
    Files,
    /// A mixdown: it opens in the Waveform editor to listen to.
    Mixdown(PathBuf),
}

struct Done {
    reports: Vec<Report>,
    reload: Option<AudioBuffer>,
}

pub struct ExportJob {
    label: String,
    job: Handle<Done>,
    then: Then,
    float: bool,
}

/// Purposes as the C++ side names them.
const SAVE_DOC: u8 = 0;
const SAVE_SELECTION: u8 = 1;
const MIXDOWN: u8 = 2;
const STEMS: u8 = 3;

fn container_of(c: u8) -> Container {
    match c {
        1 => Container::Flac,
        2 => Container::Mp3,
        _ => Container::Wav,
    }
}

/// The dialog's choices as af2_io's options.
fn options(o: &ExportOptions) -> Options {
    let loudness = match o.loudness {
        0 => None,
        k if (k as usize) <= ex::LOUDNESS_PRESETS.len() => Some(ex::LOUDNESS_PRESETS[k as usize - 1].1),
        _ => Some(LoudnessTarget {
            lufs: o.lufs.clamp(-40.0, -5.0),
            true_peak_db: o.true_peak.clamp(-9.0, 0.0),
        }),
    };
    Options {
        container: container_of(o.container),
        rate: (o.rate > 0).then_some(o.rate),
        channels: match o.channels {
            1 => ChannelChoice::Mono,
            2 => ChannelChoice::Stereo,
            _ => ChannelChoice::Keep,
        },
        format: match o.bits {
            8 => SampleFormat::U8,
            16 => SampleFormat::I16,
            32 => SampleFormat::F32,
            _ => SampleFormat::I24,
        },
        dither: o.dither,
        flac_level: o.flac_level.min(8),
        mp3: ex::mp3::Mp3Settings {
            mode: if o.mp3_vbr { ex::mp3::Mp3Mode::Vbr } else { ex::mp3::Mp3Mode::Cbr },
            kbps: if ex::mp3::CBR_KBPS.contains(&o.mp3_kbps) { o.mp3_kbps } else { 320 },
            vbr_quality: o.mp3_quality.min(9),
        },
        loudness,
        channel_mask: None,
    }
}

pub fn export_rates(mp3: bool) -> Vec<u32> {
    if mp3 {
        vec![0, 32_000, 44_100, 48_000]
    } else {
        ex::RATES.iter().map(|r| r.unwrap_or(0)).collect()
    }
}

pub fn export_mp3_kbps() -> Vec<u16> {
    ex::mp3::CBR_KBPS.to_vec()
}

pub fn export_loudness_presets() -> Vec<String> {
    ex::LOUDNESS_PRESETS.iter().map(|p| p.0.to_owned()).collect()
}

/// The bit depths a container holds (8, 16, 24, 32 = float).
pub fn export_bit_depths(container: u8) -> Vec<u8> {
    container_of(container).formats().iter().map(|f| f.bits() as u8).collect()
}

fn tags(title: &str) -> Vec<(Tag, String)> {
    vec![(Tag::Title, title.to_owned()), (Tag::Software, "AudiForm2QT".to_owned())]
}

fn stem_of(p: &Path) -> String {
    p.file_stem().map(|s| s.to_string_lossy().into_owned()).unwrap_or_default()
}

fn with_ext(name: &str, c: Container) -> String {
    let stem = if Container::from_path(Path::new(name)).is_some() {
        Path::new(name).file_stem().map_or(name.to_owned(), |s| s.to_string_lossy().into_owned())
    } else {
        name.to_owned()
    };
    format!("{stem}.{}", c.extension())
}

fn session_meta(s: &Session, from: f64, to: f64, title: &str) -> Meta {
    Meta {
        markers: s
            .markers
            .iter()
            .filter(|m| m.time >= from && m.time <= to)
            .map(|m| MarkerOut {
                name: m.name.clone(),
                time: m.time - from,
                length: m.length.min(to - m.time),
                chapter: m.kind == af2_core::session::MarkerKind::Chapter,
            })
            .collect(),
        tags: tags(title),
    }
}

/// What writes the files, given their staging paths.
type Writer<'a, T> = Box<dyn FnOnce(&[PathBuf]) -> Result<T, String> + 'a>;

/// Writes every target through a staging file beside it (see
/// [`jobs::write_atomically`]): `write` gets the staging paths, and the
/// files are renamed into place only once all of them are written. On an
/// error, a cancel or a panic, the files that were there stay as they were.
fn write_all_atomically<T>(targets: &[PathBuf], write: Writer<'_, T>) -> Result<T, String> {
    fn go<T>(rest: &[PathBuf], mut staged: Vec<PathBuf>, write: Writer<'_, T>) -> Result<T, String> {
        match rest.split_first() {
            None => write(&staged),
            Some((first, rest)) => jobs::write_atomically(first, |tmp| {
                staged.push(tmp.to_path_buf());
                go(rest, staged, write)
            }),
        }
    }
    go(targets, Vec::new(), write)
}

/// Renders `program` from `from` to `to` into a file, written as it
/// renders unless the options need the whole mix first; with a `tail` the
/// render goes on until the effects ring out.
#[allow(clippy::too_many_arguments)]
fn render_to_file(
    program: af2_engine::Program,
    rate: u32,
    from: f64,
    to: f64,
    tail: Option<af2_engine::Tail>,
    path: &Path,
    opts: &Options,
    meta: &Meta,
    done: &dyn Fn(u64),
    cancel: &AtomicBool,
) -> Result<Report, String> {
    let ch = af2_engine::render_channels(&program, false);
    let stopped = || "Cancelled.".to_string();
    if opts.needs_whole(rate) || opts.channels.count(ch) != ch {
        let mut inter = Vec::new();
        af2_engine::render_each_tail(program, rate, from, to, false, tail, |b| {
            inter.extend_from_slice(b);
            done((b.len() / ch) as u64 / 2);
            !cancel.load(Ordering::Relaxed)
        });
        if cancel.load(Ordering::Relaxed) {
            return Err(stopped());
        }
        let buf = AudioBuffer::from_interleaved(rate, ch, &inter);
        drop(inter);
        let r = ex::export_buffer(path, &buf, opts, meta);
        done(buf.frames() as u64 / 2);
        return r;
    }
    let mut w = ex::Exporter::create(path, opts.container, opts.effective_format(), rate, ch, opts, meta)?;
    let mut err = None;
    af2_engine::render_each_tail(program, rate, from, to, false, tail, |b| {
        if let Err(e) = w.push(b) {
            err = Some(e);
            return false;
        }
        done((b.len() / ch) as u64);
        !cancel.load(Ordering::Relaxed)
    });
    if let Some(e) = err {
        return Err(e);
    }
    if cancel.load(Ordering::Relaxed) {
        return Err(stopped());
    }
    let rep = w.finish()?;
    ex::readback_check(path, rep.frames, rep.channels)?;
    Ok(rep)
}

impl Editor {
    /// The session to mix for `range` (0 whole, 1 time selection, 2 the
    /// selected clips alone), and its span.
    fn mix_source(&self, range: u8) -> Option<(Session, f64, f64)> {
        let p = self.multi.project.as_ref()?;
        let s = p.session.clone();
        match range {
            1 => {
                if let Some((a, b)) = p.selection() {
                    return Some((s, a, b));
                }
            }
            2 if !p.selected().is_empty() => {
                let keep = p.selected().to_vec();
                let mut s = s;
                let (mut a, mut b) = (f64::MAX, 0.0f64);
                for t in &mut s.tracks {
                    t.clips.retain(|c| keep.contains(&c.id));
                    t.midi.clear();
                    for c in &t.clips {
                        a = a.min(c.start);
                        b = b.max(c.end());
                    }
                }
                return Some((s, a.min(b), b));
            }
            _ => {}
        }
        let d = s.duration();
        Some((s, 0.0, d))
    }

    /// Source length (seconds), channels, rate and how many files.
    fn source_shape(&self, purpose: u8, range: u8) -> (f64, usize, u32, usize) {
        match purpose {
            SAVE_DOC => self.doc().map_or((0.0, 2, 48_000, 1), |d| (d.duration(), d.channels(), d.rate(), 1)),
            SAVE_SELECTION => self.doc().map_or((0.0, 2, 48_000, 1), |d| {
                let r = d.target();
                (r.len() as f64 / d.rate().max(1) as f64, d.channels(), d.rate(), 1)
            }),
            MIXDOWN => {
                let rate = self.mt_rate();
                self.mix_source(range).map_or((0.0, 2, rate, 1), |(_, a, b)| (b - a, 2, rate, 1))
            }
            _ => {
                let s = self.multi.project.as_ref().map(|p| &p.session);
                (
                    s.map_or(0.0, |s| s.duration()),
                    2,
                    self.mt_rate(),
                    s.map_or(0, |s| stem_tracks(s).len()),
                )
            }
        }
    }

    /// The files an export would write.
    fn targets(&self, purpose: u8, folder: &str, name: &str, c: Container) -> Vec<PathBuf> {
        let dir = Path::new(folder);
        if purpose == STEMS {
            let Some(s) = self.multi.project.as_ref().map(|p| &p.session) else {
                return Vec::new();
            };
            return stem_tracks(s)
                .iter()
                .enumerate()
                .map(|(n, &ti)| dir.join(ex::stem_file_name(&s.name, n + 1, &s.tracks[ti].name, c)))
                .collect();
        }
        vec![dir.join(with_ext(&ex::safe_file_name(name), c))]
    }

    /// What the dialog would do: the files, which of them exist already,
    /// and a line about the result ("48000 Hz, stereo, 24-bit FLAC, 3:20;
    /// about 31 MB").
    pub(crate) fn export_plan(&self, purpose: u8, range: u8, folder: &str, name: &str, o: &ExportOptions) -> ExportPlan {
        let opts = options(o);
        let (secs, src_ch, src_rate, files) = self.source_shape(purpose, range);
        let paths = self.targets(purpose, folder, name, opts.container);
        let out_rate = opts.out_rate(src_rate);
        let out_ch = opts.out_channels(src_ch);
        let frames = (secs.max(0.0) * out_rate as f64).round() as u64;
        let bytes = ex::estimate_bytes_at(&opts, frames, out_rate, src_ch) * files as u64;
        let coding = if opts.container == Container::Mp3 {
            opts.mp3.label()
        } else {
            opts.effective_format().label().to_string()
        };
        let ch_name = match out_ch {
            1 => "mono".to_string(),
            2 => "stereo".to_string(),
            n => format!("{n} channels"),
        };
        let summary = format!(
            "{out_rate} Hz, {ch_name}, {coding} {}, {}{}; about {}",
            opts.container.label(),
            af2_core::time::format_time(secs.max(0.0)),
            if files > 1 { format!(", {files} files") } else { String::new() },
            ex::human_bytes(bytes)
        );
        ExportPlan {
            existing: paths.iter().filter(|p| p.exists()).map(|p| p.to_string_lossy().into_owned()).collect(),
            paths: paths.iter().map(|p| p.to_string_lossy().into_owned()).collect(),
            summary,
            nothing: secs <= 0.0 || files == 0,
        }
    }

    /// Starts the export in the background (one at a time).
    pub(crate) fn export_start(&mut self, purpose: u8, range: u8, folder: &str, name: &str, o: &ExportOptions) -> Result<(), String> {
        if self.export_job.is_some() {
            return Err("An export is still running.".into());
        }
        let mut opts = options(o);
        if purpose == SAVE_DOC || purpose == SAVE_SELECTION {
            // A surround file keeps its speaker mask.
            opts.channel_mask = self.doc().and_then(|d| d.channel_mask).or(opts.channel_mask);
        }
        let paths = self.targets(purpose, folder, name, opts.container);
        let float = opts.effective_format() == SampleFormat::F32;
        match purpose {
            SAVE_DOC | SAVE_SELECTION => {
                let d = self.doc().ok_or("No file is open.")?;
                let path = paths[0].clone();
                let r = if purpose == SAVE_SELECTION { d.target() } else { Range::new(0, d.frames()) };
                if purpose == SAVE_SELECTION && d.path.as_deref() == Some(path.as_path()) {
                    return Err("Save Selection As will not write over the open file. Pick another name.".into());
                }
                let buf = if purpose == SAVE_SELECTION { Arc::new(d.buf().slice(r)) } else { d.buf().clone() };
                let rate = d.rate() as f64;
                let (a, b) = (r.start as f64 / rate, r.end as f64 / rate);
                let meta = Meta {
                    markers: d
                        .markers()
                        .iter()
                        .filter(|m| m.time >= a && m.time <= b)
                        .map(|m| MarkerOut {
                            name: m.name.clone(),
                            time: m.time - a,
                            length: m.length.min(b - m.time),
                            chapter: m.kind == af2_core::session::MarkerKind::Chapter,
                        })
                        .collect(),
                    tags: tags(&stem_of(&path)),
                };
                let changes = purpose == SAVE_DOC
                    && (opts.loudness.is_some()
                        || opts.out_rate(buf.rate) != buf.rate
                        || opts.out_channels(buf.num_channels()) != buf.num_channels());
                let total = buf.frames() as u64;
                let then = if purpose == SAVE_DOC {
                    Then::SaveDoc { doc: d.id, path: path.clone() }
                } else {
                    Then::Files
                };
                self.spawn_export(format!("Saving {}", path.display()), total, then, float, vec![path], move |tmp, done, _| {
                    let rep = ex::export_buffer(&tmp[0], &buf, &opts, &meta)?;
                    done(total);
                    let reload = if changes { Some(af2_io::decode_file(&tmp[0])?) } else { None };
                    Ok(Done { reports: vec![rep], reload })
                });
            }
            MIXDOWN => {
                let (s, from, to) = self.mix_source(range).ok_or("No session is open.")?;
                if to - from <= 0.0 {
                    return Err("There is nothing to mix in that range.".into());
                }
                // A whole session (or clips) rings on; a time selection
                // is exported exactly.
                let tail = (range != 1).then_some(af2_engine::Tail::MIXDOWN);
                let rate = s.rate;
                let program = af2_engine::mix_program(&s, &|m| self.render_media(m), rate);
                let path = paths[0].clone();
                let meta = session_meta(&s, from, to, &stem_of(&path));
                let total = ((to - from) * rate as f64) as u64;
                self.spawn_export(
                    format!("Exporting {}", path.display()),
                    total,
                    Then::Mixdown(path.clone()),
                    float,
                    vec![path],
                    move |tmp, done, cancel| {
                        let r = render_to_file(program, rate, from, to, tail, &tmp[0], &opts, &meta, done, cancel)?;
                        Ok(Done { reports: vec![r], reload: None })
                    },
                );
            }
            _ => {
                let s = self.multi.project.as_ref().ok_or("No session is open.")?.session.clone();
                let tracks = stem_tracks(&s);
                if tracks.is_empty() {
                    return Err("No track has clips to export (muted tracks and buses are left out).".into());
                }
                let to = s.duration();
                let rate = s.rate;
                let mut jobs = Vec::new();
                for (ti, _) in tracks.iter().zip(&paths) {
                    let alone = only_track(&s, *ti);
                    let program = af2_engine::mix_program(&alone, &|m| self.render_media(m), rate);
                    let meta = session_meta(&alone, 0.0, to, &s.tracks[*ti].name);
                    jobs.push((program, meta));
                }
                let total = (to * rate as f64) as u64 * jobs.len() as u64;
                let tail = Some(af2_engine::Tail::MIXDOWN);
                self.spawn_export(
                    format!("Exporting {} stems", jobs.len()),
                    total,
                    Then::Files,
                    float,
                    paths,
                    move |tmp, done, cancel| {
                        let mut reports = Vec::new();
                        for ((program, meta), path) in jobs.into_iter().zip(tmp) {
                            reports.push(render_to_file(program, rate, 0.0, to, tail, path, &opts, &meta, done, cancel)?);
                        }
                        Ok(Done { reports, reload: None })
                    },
                );
            }
        }
        Ok(())
    }

    fn render_media(&self, m: af2_core::MediaId) -> Option<Arc<AudioBuffer>> {
        let id = self.multi.media_docs.get(&m)?;
        self.docs.iter().find(|d| d.id == *id).map(|d| d.buf().clone())
    }

    fn spawn_export(
        &mut self,
        label: String,
        total: u64,
        then: Then,
        float: bool,
        targets: Vec<PathBuf>,
        work: impl FnOnce(&[PathBuf], &dyn Fn(u64), &AtomicBool) -> Result<Done, String> + Send + 'static,
    ) {
        let total = total.max(1);
        let job = jobs::spawn(label.clone(), Class::Heavy, move |ctx: &Ctx| {
            ctx.set_fraction(0.0);
            let done = AtomicU64::new(0);
            let step = |n: u64| {
                let d = done.fetch_add(n, Ordering::Relaxed) + n;
                ctx.set_fraction((d as f64 / total as f64).min(1.0) as f32);
            };
            // Everything is written beside its target under a hidden name
            // and renamed into place only once all of it is written and
            // checked: a failed or cancelled save leaves the file that was
            // there untouched (and no partial file).
            let mut d = write_all_atomically(&targets, Box::new(|tmp: &[PathBuf]| work(tmp, &step, ctx.cancel_flag())))?;
            for rep in &mut d.reports {
                if let Some(t) = targets.iter().find(|t| jobs::staging_path(t) == rep.path) {
                    rep.path = t.clone();
                }
            }
            Ok(d)
        });
        self.export_job = Some(ExportJob { label, job, then, float });
    }

    /// How far the running export is, 0..1; negative for none.
    pub(crate) fn export_progress(&self) -> f32 {
        self.export_job.as_ref().map_or(-1.0, |j| j.job.fraction().clamp(0.0, 1.0))
    }

    pub(crate) fn export_label(&self) -> String {
        self.export_job.as_ref().map(|j| j.label.clone()).unwrap_or_default()
    }

    pub(crate) fn export_cancel(&mut self) {
        if let Some(j) = &self.export_job {
            j.job.cancel();
        }
    }

    /// Picks up a finished export: returns (something changed in the
    /// editor, what to tell the user).
    pub(crate) fn poll_export(&mut self) -> Option<(bool, String)> {
        let r = self.export_job.as_mut()?.job.try_take()?;
        let job = self.export_job.take().unwrap();
        let done = match r {
            Ok(d) => d,
            Err(e) if e == jobs::CANCELLED => return Some((false, "Export cancelled".into())),
            Err(e) => return Some((false, e)),
        };
        let mut notes = Vec::new();
        for rep in &done.reports {
            let name = rep.path.file_name().map(|n| n.to_string_lossy().into_owned()).unwrap_or_default();
            if let Some(n) = rep.clip_note(job.float) {
                notes.push(format!("{name}: {n}"));
            }
            if let Some(l) = rep.loudness {
                let mut s = match l.result_lufs {
                    Some(v) => format!("{name}: {v:.1} LUFS, true peak {:.1} dBTP", l.true_peak_db),
                    None => format!("{name}: too quiet to measure loudness"),
                };
                if l.peak_limited {
                    s.push_str(" (held back by the true-peak ceiling)");
                }
                notes.push(s);
            }
        }
        let bytes: u64 = done.reports.iter().map(|r| r.bytes).sum();
        let mut changed = false;
        let head = match job.then {
            Then::SaveDoc { doc, path } => {
                if let Some(d) = self.docs.iter_mut().find(|d| d.id == doc) {
                    if let Some(b) = done.reload {
                        d.set_buffer("Save As conversion", b);
                    }
                    d.mark_saved(path.clone());
                }
                if self.doc().is_some_and(|d| d.id == doc) {
                    // A conversion is heard from now on; playback goes on
                    // (upstream: a save never stops it).
                    self.refresh_program();
                }
                changed = true;
                format!("Saved {} ({})", path.display(), ex::human_bytes(bytes))
            }
            Then::Files => {
                let n = done.reports.len();
                if n == 1 {
                    format!("Exported {} ({})", done.reports[0].path.display(), ex::human_bytes(bytes))
                } else {
                    format!("Exported {n} files ({})", ex::human_bytes(bytes))
                }
            }
            Then::Mixdown(path) => {
                // The mixdown comes up in the Waveform editor to listen to.
                let text = format!("Exported {} ({})", path.display(), ex::human_bytes(bytes));
                if let Some(i) = self.docs.iter().position(|d| d.path.as_deref() == Some(path.as_path())) {
                    if let Ok(o) = af2_io::open_file(&path) {
                        self.docs[i].set_buffer("Mixdown exported again", o.buf);
                        self.docs[i].dirty = false;
                    }
                    self.current = Some(i);
                } else if let Ok(o) = af2_io::open_file(&path) {
                    let doc = af2_appcore::Doc::new(Some(path.clone()), o.buf);
                    self.docs.push(doc);
                    self.current = Some(self.docs.len() - 1);
                }
                self.stop();
                self.multitrack = false;
                self.program = None;
                self.refresh_program();
                changed = true;
                text
            }
        };
        notes.insert(0, head);
        Some((changed, notes.join("\n")))
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    fn opts(container: u8, bits: u8) -> ExportOptions {
        ExportOptions {
            container,
            rate: 0,
            channels: 0,
            bits,
            dither: true,
            flac_level: 8,
            mp3_vbr: false,
            mp3_kbps: 320,
            mp3_quality: 2,
            loudness: 0,
            lufs: -16.0,
            true_peak: -1.0,
        }
    }

    fn tone_doc(rate: u32, secs: f64) -> af2_appcore::Doc {
        let n = (rate as f64 * secs) as usize;
        let ch: Vec<f32> = (0..n)
            .map(|i| (0.5 * (std::f64::consts::TAU * 440.0 * i as f64 / rate as f64).sin()) as f32)
            .collect();
        af2_appcore::Doc::new(None, AudioBuffer { rate, channels: vec![ch.clone(), ch] })
    }

    fn wait(e: &mut Editor) -> (bool, String) {
        for _ in 0..2000 {
            if let Some(r) = e.poll_export() {
                return r;
            }
            std::thread::sleep(std::time::Duration::from_millis(5));
        }
        panic!("the export never finished");
    }

    #[test]
    fn save_as_with_a_new_rate_converts_the_open_file() {
        let dir = std::env::temp_dir().join(format!("af2qt-export-{}", std::process::id()));
        std::fs::create_dir_all(&dir).unwrap();
        let mut e = crate::new_editor_for_tests();
        e.docs.push(tone_doc(8000, 1.0));
        e.current = Some(0);
        let mut o = opts(1, 16);
        o.rate = 44_100;
        o.channels = 1;
        let plan = e.export_plan(SAVE_DOC, 0, dir.to_str().unwrap(), "song.wav", &o);
        assert_eq!(plan.paths.len(), 1);
        assert!(plan.paths[0].ends_with("song.flac"), "the format's extension");
        assert!(plan.summary.starts_with("44100 Hz, mono, 16-bit FLAC"), "{}", plan.summary);
        assert!(plan.existing.is_empty());
        e.export_start(SAVE_DOC, 0, dir.to_str().unwrap(), "song", &o).unwrap();
        assert!(e.export_start(SAVE_DOC, 0, dir.to_str().unwrap(), "song", &o).is_err(), "one at a time");
        let (changed, msg) = wait(&mut e);
        assert!(changed && msg.starts_with("Saved"), "{msg}");
        assert_eq!(e.rate(), 44_100, "the open file took the conversion");
        assert_eq!(e.channels(), 1);
        assert!(!e.is_dirty());
        assert!(e.path().ends_with("song.flac"));
        assert!(e.export_plan(SAVE_DOC, 0, dir.to_str().unwrap(), "song", &o).existing.len() == 1);
        let _ = std::fs::remove_dir_all(&dir);
    }

    #[test]
    fn a_failed_save_leaves_the_file_that_was_there() {
        let dir = std::env::temp_dir().join(format!("af2qt-export3-{}", std::process::id()));
        std::fs::create_dir_all(&dir).unwrap();
        let target = dir.join("song.wav");
        std::fs::write(&target, b"the original").unwrap();
        let folder = dir.to_str().unwrap();
        let mut e = crate::new_editor_for_tests();
        e.docs.push(tone_doc(8000, 1.0));
        e.current = Some(0);
        // Something in the way of the staging file makes the write fail.
        let staging = jobs::staging_path(&target);
        std::fs::create_dir_all(&staging).unwrap();
        e.export_start(SAVE_DOC, 0, folder, "song", &opts(0, 16)).unwrap();
        let (_, msg) = wait(&mut e);
        assert!(!msg.starts_with("Saved"), "{msg}");
        assert!(!msg.contains(".saving-"), "the error names the file, not the staging one: {msg}");
        assert_eq!(std::fs::read(&target).unwrap(), b"the original");
        // Without it the save replaces the file and leaves nothing beside it.
        std::fs::remove_dir(&staging).unwrap();
        e.export_start(SAVE_DOC, 0, folder, "song", &opts(0, 16)).unwrap();
        let (_, msg) = wait(&mut e);
        assert!(msg.starts_with("Saved"), "{msg}");
        assert_ne!(std::fs::read(&target).unwrap(), b"the original");
        let left: Vec<_> = std::fs::read_dir(&dir).unwrap().map(|d| d.unwrap().file_name()).collect();
        assert_eq!(left, vec![std::ffi::OsString::from("song.wav")]);
        let _ = std::fs::remove_dir_all(&dir);
    }

    #[test]
    fn a_cancelled_mixdown_leaves_the_file_that_was_there() {
        let dir = std::env::temp_dir().join(format!("af2qt-export4-{}", std::process::id()));
        std::fs::create_dir_all(&dir).unwrap();
        let target = dir.join("long.wav");
        std::fs::write(&target, b"the original").unwrap();
        let mut e = crate::new_editor_for_tests();
        e.docs.push(tone_doc(8000, 600.0));
        e.current = Some(0);
        e.set_multitrack(true);
        e.mt_add_doc_clip(0, 0, 0.0);
        e.export_start(MIXDOWN, 0, dir.to_str().unwrap(), "long", &opts(0, 24)).unwrap();
        let id = e.export_job.as_ref().unwrap().job.id();
        assert!(jobs::list().iter().any(|j| j.id == id), "listed for the Tasks view");
        // Cancelled from the Tasks view, as from the dialog.
        assert!(jobs::cancel(id));
        let (_, msg) = wait(&mut e);
        assert_eq!(msg, "Export cancelled");
        assert_eq!(std::fs::read(&target).unwrap(), b"the original");
        let left: Vec<_> = std::fs::read_dir(&dir).unwrap().map(|d| d.unwrap().file_name()).collect();
        assert_eq!(left, vec![std::ffi::OsString::from("long.wav")], "no staging file left");
        let _ = std::fs::remove_dir_all(&dir);
    }

    #[test]
    fn loudness_mixdown_stems_and_cancel() {
        let dir = std::env::temp_dir().join(format!("af2qt-export2-{}", std::process::id()));
        std::fs::create_dir_all(&dir).unwrap();
        let mut e = crate::new_editor_for_tests();
        e.docs.push(tone_doc(8000, 1.0));
        e.current = Some(0);
        e.set_multitrack(true);
        e.mt_add_doc_clip(0, 0, 0.0);
        e.mt_add_doc_clip(0, 1, 0.5);
        let folder = dir.to_str().unwrap();
        // A mixdown to -23 LUFS: the message reports it, and it opens.
        let mut o = opts(0, 24);
        o.loudness = 1;
        e.export_start(MIXDOWN, 0, folder, "mix", &o).unwrap();
        assert!(e.export_progress() >= 0.0);
        let (changed, msg) = wait(&mut e);
        assert!(changed, "{msg}");
        assert!(msg.contains("LUFS"), "{msg}");
        assert!(!e.is_multitrack(), "the mixdown in the Waveform editor");
        assert!(e.name().starts_with("mix"));
        // Stems: one per track, numbered.
        e.set_multitrack(true);
        let plan = e.export_plan(STEMS, 0, folder, "", &opts(1, 16));
        assert_eq!(plan.paths.len(), 2);
        assert!(plan.summary.contains("2 files"));
        e.export_start(STEMS, 0, folder, "", &opts(1, 16)).unwrap();
        let (_, msg) = wait(&mut e);
        assert!(msg.starts_with("Exported 2 files"), "{msg}");
        for p in &plan.paths {
            assert!(Path::new(p).exists());
        }
        // Cancelled: no file is left.
        e.export_start(MIXDOWN, 0, folder, "gone", &opts(0, 16)).unwrap();
        e.export_cancel();
        let (_, msg) = wait(&mut e);
        if msg == "Export cancelled" {
            assert!(!dir.join("gone.wav").exists());
        }
        let _ = std::fs::remove_dir_all(&dir);
    }
}
