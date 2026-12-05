// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.
// Adapted from AudiForm 2's app/src/separation.rs (the source, the jobs,
// finishing, the model list's wording, the input cutoff and Detail
// settings), © The Audiform2 contributors, GPL-3.0-or-later.

//! AI stem separation and enhancement through the bridge. The separation
//! models run in AudiForm 2's separation engine, a separate program
//! (`af2_separation` downloads it, and the models, only when asked, and
//! drives it); the Enhance models ("native" in the catalogue) run in
//! AudiForm 2's own enhancement engine, which `af2_separation` fetches the
//! first time one runs. Both run on this computer. Separate works on the
//! file in front (its spectral selection or selection, if any, and only
//! the channels switched on), or in the Multitrack on the selected clip's
//! whole file. Results open in the Files panel, written to a `Separated`
//! folder beside the source (or the session); for a clip, the app then
//! offers new tracks under its track playing them.

use std::collections::HashSet;
use std::path::PathBuf;
use std::sync::atomic::{AtomicBool, Ordering};
use std::sync::{Arc, Mutex};

use af2_core::{AudioBuffer, ClipId, MediaId};
use af2_separation::{self as sep, Dirs, Model, Shared};
use af2_upstream_app::i18n::{fill, tr};

use crate::ffi::{JobEvent, SepModel, SepStatus};
use crate::Editor;

/// The frame size spectral selections are isolated with (upstream's
/// `spectral_select::edit_fft` at its default).
const SPECTRAL_FFT: usize = 2048;

/// What Separate works on.
#[derive(Clone)]
struct Source {
    label: String,
    name: String,
    buf: Arc<AudioBuffer>,
    out_dir: PathBuf,
    clips: Vec<ClipId>,
    media: Option<MediaId>,
    channels: sep::Channels,
}

#[derive(Clone)]
struct Request {
    model: Model,
    source: Source,
    gpu: bool,
    overlap: Option<u32>,
    /// Super-resolution models' input cutoff (None: measured).
    cutoff: Option<f32>,
    /// Diffusion models' steps (None: the model's usual).
    steps: Option<u32>,
}

#[derive(Clone)]
enum Step {
    InstallEngine,
    CheckEngine,
    DownloadModel(Model),
    CheckModel(Model),
    Separate(Request),
}

struct Running {
    step: Step,
    shared: Shared,
    title: String,
}

/// Separated clips, the media they played, and the stems (name, file).
type Offer = (Vec<ClipId>, MediaId, Vec<(String, PathBuf)>);

/// Whether a newer separation engine is published (as upstream's).
#[derive(Clone, Copy, Default, PartialEq)]
enum EngineUpdate {
    #[default]
    Unknown,
    Current,
    Available,
}

#[derive(Default)]
pub struct Separation {
    dirs: Option<Dirs>,
    job: Option<Running>,
    queue: Vec<Step>,
    cancel: Arc<AtomicBool>,
    /// Stems of clips, waiting for an answer: tracks for them?
    offer: Option<Offer>,
    /// A separation the graphics card failed: on the processor instead?
    ask_cpu: Option<Request>,
    /// Where results go when there is no file or session to put them beside.
    pub fallback_dir: Option<PathBuf>,
    /// Models whose file no longer matches its published checksum.
    stale: HashSet<String>,
    engine_update: EngineUpdate,
    /// The downloaded engine's version, read once (by its path).
    engine_version: Option<(PathBuf, String)>,
    /// The front file's measured cutoff, by its id and version.
    measured: Option<((u64, u64), Option<f32>)>,
}

impl Separation {
    fn dirs(&mut self) -> &Dirs {
        self.dirs.get_or_insert_with(Dirs::detect)
    }
}

/// Where models are looked for: AudiForm 2's own folder, and Audiform's
/// when it is installed.
pub fn sep_folders() -> Vec<String> {
    let d = Dirs::detect();
    std::iter::once(d.own).chain(d.legacy).map(|p| p.to_string_lossy().into_owned()).collect()
}

/// The model list's tabs, in order (every catalogue category is one).
pub fn sep_tabs() -> Vec<String> {
    sep::TABS.iter().map(|t| t.to_string()).collect()
}

fn base_name(name: &str) -> String {
    name.rsplit_once('.').map_or(name, |(a, _)| a).to_string()
}

fn background(shared: &Shared, f: impl FnOnce() -> Result<(), String> + Send + 'static) {
    let p = shared.clone();
    std::thread::spawn(move || {
        let r = f();
        if let Ok(mut g) = p.lock() {
            g.done = true;
            if let Err(e) = r {
                g.error = Some(e);
            }
        }
    });
}

/// Where `buf`'s sound stops: measured, or the top its sample rate allows
/// when it reaches that.
fn measured_cutoff(buf: &AudioBuffer) -> f32 {
    af2_dsp::bandwidth::cutoff(buf).unwrap_or(buf.rate as f32 / 2.0)
}

/// A model's tip in the list (upstream's `hover`).
fn hover(m: &Model) -> String {
    format!(
        "{}\n{}\n{}\n{} {}\n{}\n{}",
        m.name,
        if m.stems.is_empty() {
            fill(tr("{0} and {1}"), &[&m.target_name, &m.rest_name])
        } else {
            m.output_names().join(", ")
        },
        sep::size_text(m.bytes),
        fill(tr("By {0}."), &[&m.author]),
        m.licence,
        if m.sdr_note.is_empty() || m.native() {
            String::new()
        } else {
            fill(tr("Score: {0}. Higher is better."), &[&m.sdr_note])
        },
        m.page
    )
}

impl Editor {
    fn fallback_dir(&self) -> PathBuf {
        self.separation.fallback_dir.clone().unwrap_or_else(|| sep::app_dir().join("Separated"))
    }

    /// What Separate would work on; `audio` false gives only its label
    /// and names (`buf` is the file as it is), cheap enough for the
    /// panel's every look. The audio itself (a slice, or a spectral
    /// selection's sounds) is made once, when Separate is pressed.
    fn sep_source(&self, audio: bool) -> Option<Source> {
        if self.multitrack {
            let p = self.multi.project.as_ref()?;
            let id = *p.selected().first()?;
            let clip = p.clip(id)?;
            let media = p.session.media(clip.media)?;
            let buf = self.media_buffer(clip.media)?;
            let out_dir = p
                .path
                .as_ref()
                .and_then(|x| x.parent())
                .map(PathBuf::from)
                .or_else(|| self.media_path(clip.media).and_then(|x| x.parent().map(PathBuf::from)))
                .map_or_else(|| self.fallback_dir(), |d| d.join("Separated"));
            return Some(Source {
                label: format!("\"{}\" (its whole file)", clip.name),
                name: base_name(&media.name),
                buf,
                out_dir,
                clips: vec![id],
                media: Some(clip.media),
                channels: sep::Channels::default(),
            });
        }
        let d = self.doc()?;
        let rate = d.rate().max(1) as f64;
        let len = d.frames() as i64;
        // A spectral selection: only its sounds are separated, over its
        // stretch of time (a frame to spare either side, as effects take).
        let usable = d.spec_sel.regions.iter().any(|r| r.usable());
        let spectral = d.spec_sel.bounds().filter(|_| usable).map(|(t0, t1, _, _)| {
            let fft = SPECTRAL_FFT as i64;
            let a = ((t0 * rate).floor() as i64 - fft).clamp(0, len) as usize;
            let b = ((t1 * rate).ceil() as i64 + fft).clamp(0, len) as usize;
            let r = af2_core::buffer::Range { start: a.min(b), end: b };
            if !audio {
                return (r, d.buf().clone());
            }
            let only = af2_appcore::spec_sel::isolate(d.buf(), &d.spec_sel.regions, SPECTRAL_FFT, &d.chans.on());
            (r, Arc::new(only.slice(r)))
        });
        // A highlighted part of the file: only that part is separated, and
        // the stems are just as long as it.
        let part = d.selection().and_then(|(a, b)| {
            let (a, b) = (a.min(b).max(0.0), a.max(b));
            let r = af2_core::buffer::Range {
                start: (a * rate).round() as usize,
                end: ((b * rate).round() as usize).min(d.frames()),
            };
            (r.end > r.start + 1).then_some((r, a, b))
        });
        let (label, name, buf) = match part {
            Some((r, a, b)) => (
                format!("{} ({} to {})", d.name, af2_core::time::format_time(a), af2_core::time::format_time(b)),
                format!("{} (selection)", base_name(&d.name)),
                if audio && spectral.is_none() { Arc::new(d.buf().slice(r)) } else { d.buf().clone() },
            ),
            None => (d.name.clone(), base_name(&d.name), d.buf().clone()),
        };
        let (mut label, mut name, buf) = match spectral {
            Some((r, only)) => (
                format!(
                    "{} (spectral selection, {} to {})",
                    d.name,
                    af2_core::time::format_time(r.start as f64 / rate),
                    af2_core::time::format_time(r.end as f64 / rate)
                ),
                format!("{} (spectral selection)", base_name(&d.name)),
                only,
            ),
            None => (label, name, buf),
        };
        let n = d.channels();
        let enabled: Vec<bool> = (0..n).map(|k| d.chans.is_on(k)).collect();
        if enabled.iter().any(|on| !on) {
            let on: Vec<String> = (0..n).filter(|&k| enabled[k]).map(|k| (k + 1).to_string()).collect();
            let on = on.join(", ");
            label = format!("{label}, channels {on}");
            name = format!("{name} (channels {on})");
        }
        Some(Source {
            label,
            name,
            buf,
            out_dir: d
                .path
                .as_ref()
                .and_then(|p| p.parent())
                .map_or_else(|| self.fallback_dir(), |p| p.join("Separated")),
            clips: Vec::new(),
            media: None,
            channels: sep::Channels { mask: None, enabled },
        })
    }

    pub(crate) fn sep_set_fallback_dir(&mut self, dir: &str) {
        self.separation.fallback_dir = Some(PathBuf::from(dir));
    }

    pub(crate) fn sep_models(&mut self) -> Vec<SepModel> {
        let dirs = self.separation.dirs().clone();
        let models = sep::catalog(&dirs);
        let mut out = Vec::new();
        // Hidden entries are other entries' versions (picked by cutoff).
        for (group, ms) in sep::by_mode(models.iter().filter(|m| !m.hidden)) {
            for m in ms {
                let copies = dirs.model_copies(m);
                out.push(SepModel {
                    id: m.id.clone(),
                    name: m.name.clone(),
                    tab: m.category.clone(),
                    group: group.to_string(),
                    score: sep::sdr_text(m),
                    size: sep::size_text(m.bytes),
                    downloaded: dirs.model(m).is_some(),
                    stems: m.output_names().join(", "),
                    author: m.author.clone(),
                    licence: m.licence.clone(),
                    page: m.page.clone(),
                    native: m.native(),
                    cutoff_min: m.cutoff.map_or(0.0, |c| c.min_hz),
                    cutoff_max: m.cutoff.map_or(0.0, |c| c.max_hz),
                    steps: m.steps.clone(),
                    hover: hover(m),
                    stale: self.separation.stale.contains(&m.id),
                    shared: copies.iter().any(|p| dirs.is_shared(p)),
                });
            }
        }
        out
    }

    pub(crate) fn sep_status(&mut self) -> SepStatus {
        let source = self.sep_source(false).map(|s| s.label).unwrap_or_default();
        let s = &mut self.separation;
        let engine = s.dirs().engine();
        let dirs = s.dirs().clone();
        let (engine_version, engine_size, engine_shared) = match &engine {
            Some(p) => {
                if s.engine_version.as_ref().is_none_or(|(at, _)| at != p) {
                    let v = sep::engine_version(p).unwrap_or_else(|e| e);
                    s.engine_version = Some((p.clone(), v));
                }
                (
                    s.engine_version.as_ref().map(|(_, v)| v.clone()).unwrap_or_default(),
                    std::fs::metadata(p).map(|m| sep::size_text(m.len())).unwrap_or_default(),
                    dirs.is_shared(p),
                )
            }
            None => (String::new(), String::new(), false),
        };
        let (busy, title, status, fraction, indeterminate, notes) = match &s.job {
            Some(r) => {
                let g = r.shared.lock().ok();
                (
                    true,
                    r.title.clone(),
                    g.as_ref().map(|g| g.status.clone()).unwrap_or_default(),
                    g.as_ref().map_or(0.0, |g| g.fraction),
                    g.as_ref().is_some_and(|g| g.indeterminate),
                    g.as_ref().map(|g| g.notes.join("\n")).unwrap_or_default(),
                )
            }
            None => (false, String::new(), String::new(), 0.0, false, String::new()),
        };
        SepStatus {
            engine_installed: engine.is_some(),
            available: engine.is_some() || sep::engine_asset().is_some(),
            busy,
            title,
            status,
            fraction,
            indeterminate,
            queued: s.queue.len() as u32,
            source,
            offer_tracks: s.offer.is_some(),
            engine_version: engine_version.clone(),
            engine_size,
            engine_ok: engine.is_some() && sep::engine_is_new_enough(&engine_version),
            engine_update: match s.engine_update {
                EngineUpdate::Unknown => 0,
                EngineUpdate::Current => 1,
                EngineUpdate::Available => 2,
            },
            engine_shared,
            engine_removable: std::env::var_os("AUDIFORM_SEPARATE").is_none(),
            ask_cpu: s.ask_cpu.is_some(),
            notes,
        }
    }

    /// The front file's measured input cutoff in Hz (kept by its id and
    /// version); 0 when its sound reaches the top its rate allows, -1 with
    /// no file in front.
    pub(crate) fn sep_measured_cutoff(&mut self) -> f32 {
        let Some(d) = self.doc() else { return -1.0 };
        let key = (d.id, d.version());
        if self.separation.measured.as_ref().map(|m| m.0) != Some(key) {
            let m = af2_dsp::bandwidth::cutoff(d.buf());
            self.separation.measured = Some((key, m));
        }
        self.separation.measured.as_ref().and_then(|m| m.1).unwrap_or(0.0)
    }

    /// Separates (or enhances) with model `id`: the engine and model are
    /// downloaded first when `download` (asked for by the user) and
    /// missing. `cutoff_hz` <= 0 measures the input's cutoff; `steps` 0
    /// is the model's usual.
    pub(crate) fn sep_separate(
        &mut self,
        id: &str,
        gpu: bool,
        overlap: u32,
        download: bool,
        cutoff_hz: f32,
        steps: u32,
    ) -> Result<(), String> {
        let source = self
            .sep_source(true)
            .ok_or_else(|| tr("Open a file in the Waveform editor, or select a clip or a file, to separate it.").to_string())?;
        let dirs = self.separation.dirs().clone();
        let catalog = sep::catalog(&dirs);
        let model = catalog.iter().find(|m| m.id == id).cloned().ok_or("No such model.")?;
        let cutoff = (cutoff_hz > 0.0).then_some(cutoff_hz);
        // A model trained in versions for different cutoffs: the one for
        // this recording (the user's cutoff, or where its sound stops).
        let model = if model.variants.is_empty() {
            model
        } else {
            let hz = cutoff.or_else(|| Some(measured_cutoff(&source.buf)));
            sep::pick_variant(&catalog, &model, hz)
        };
        let no_engine = !model.native() && dirs.engine().is_none();
        if no_engine && sep::engine_asset().is_none() {
            return Err(tr("Audio Separation is not available for this computer yet.").into());
        }
        let no_model = dirs.model(&model).is_none();
        if (no_engine || no_model) && !download {
            return Err("download".into());
        }
        if no_engine {
            self.separation.queue.push(Step::InstallEngine);
        }
        if no_model {
            self.separation.queue.push(Step::DownloadModel(model.clone()));
        }
        let overlap = (overlap > 0).then_some(overlap);
        let steps = (steps > 0).then_some(steps);
        self.separation.queue.push(Step::Separate(Request {
            model,
            source,
            gpu,
            overlap,
            cutoff,
            steps,
        }));
        self.sep_next();
        Ok(())
    }

    /// What Separate with model `id` would download first: "" for
    /// nothing, else upstream's "Download first?" text.
    pub(crate) fn sep_download_question(&mut self, id: &str) -> String {
        let dirs = self.separation.dirs().clone();
        let Some(model) = sep::catalog(&dirs).into_iter().find(|m| m.id == id) else { return String::new() };
        let engine = !model.native() && dirs.engine().is_none();
        let missing = dirs.model(&model).is_none();
        let mut parts: Vec<String> = Vec::new();
        if missing {
            parts.push(format!("{} ({})", model.name, sep::size_text(model.bytes)));
        }
        if engine {
            parts.push(tr("the separation engine (about 10 MB, once)").into());
        }
        if parts.is_empty() {
            return String::new();
        }
        let both = if parts.len() == 2 { fill(tr("{0} and {1}"), &[&parts[0], &parts[1]]) } else { parts.join("") };
        fill(
            tr("To separate with {0}, AudiForm 2 needs to download {1} into its own files, where it is kept for next time.\n\n{2}"),
            &[&model.name, &both, &tr(sep_consent())],
        )
    }

    pub(crate) fn sep_install_engine(&mut self) {
        self.separation.queue.push(Step::InstallEngine);
        self.sep_next();
    }

    pub(crate) fn sep_check_engine(&mut self) {
        self.separation.queue.push(Step::CheckEngine);
        self.sep_next();
    }

    fn sep_model(&mut self, id: &str) -> Option<Model> {
        let dirs = self.separation.dirs().clone();
        sep::catalog(&dirs).into_iter().find(|m| m.id == id)
    }

    pub(crate) fn sep_download_model(&mut self, id: &str) -> bool {
        let Some(m) = self.sep_model(id) else { return false };
        self.separation.queue.push(Step::DownloadModel(m));
        self.sep_next();
        true
    }

    /// Checks a downloaded model against its published checksum.
    pub(crate) fn sep_check_model(&mut self, id: &str) -> bool {
        let Some(m) = self.sep_model(id) else { return false };
        self.separation.queue.push(Step::CheckModel(m));
        self.sep_next();
        true
    }

    pub(crate) fn sep_remove_model(&mut self, id: &str) -> Result<String, String> {
        let m = self.sep_model(id).ok_or("No such model.")?;
        let dirs = self.separation.dirs().clone();
        sep::remove_model(&dirs, &m)?;
        self.separation.stale.remove(&m.id);
        Ok(fill(tr("Removed {0}."), &[&m.name]))
    }

    pub(crate) fn sep_remove_engine(&mut self) -> Result<String, String> {
        sep::stop_engine();
        let dirs = self.separation.dirs().clone();
        sep::remove_engine(&dirs)?;
        self.separation.engine_update = EngineUpdate::Unknown;
        self.separation.engine_version = None;
        Ok(tr("Removed the separation engine.").into())
    }

    pub(crate) fn sep_cancel(&mut self) {
        self.separation.queue.clear();
        self.separation.cancel.store(true, Ordering::SeqCst);
    }

    /// Answers "Use the processor?" after the graphics card failed.
    pub(crate) fn sep_use_cpu(&mut self, yes: bool) {
        let Some(mut r) = self.separation.ask_cpu.take() else { return };
        if yes {
            r.gpu = false;
            self.separation.queue.insert(0, Step::Separate(r));
            self.sep_next();
        }
    }

    fn sep_next(&mut self) {
        if self.separation.job.is_some() || self.separation.queue.is_empty() {
            return;
        }
        let step = self.separation.queue.remove(0);
        let dirs = self.separation.dirs().clone();
        let cancel = Arc::new(AtomicBool::new(false));
        self.separation.cancel = cancel.clone();
        let shared: Shared = Arc::new(Mutex::new(sep::Progress {
            indeterminate: true,
            status: tr("Starting").into(),
            ..Default::default()
        }));
        let (title, shared) = match &step {
            Step::InstallEngine => {
                let p = shared.clone();
                background(&shared, move || sep::install_engine(&dirs, &cancel, &p));
                (tr("Downloading the separation engine").to_string(), shared)
            }
            Step::CheckEngine => {
                let p = shared.clone();
                background(&shared, move || sep::check_engine_update(&dirs, &cancel, &p).map(|_| ()));
                (tr("Checking for an engine update").to_string(), shared)
            }
            Step::DownloadModel(m) => {
                let (p, m2) = (shared.clone(), m.clone());
                background(&shared, move || {
                    let dest = dirs.own_model_path(&m2);
                    sep::download(&m2.url, &dest, &m2.sha256, &cancel, &p, m2.bytes)
                });
                (fill(tr("Downloading {0}"), &[&m.name]), shared)
            }
            Step::CheckModel(m) => {
                let (p, m2) = (shared.clone(), m.clone());
                background(&shared, move || sep::check_model(&dirs, &m2, &p).map(|_| ()));
                (fill(tr("Checking {0}"), &[&m.name]), shared)
            }
            Step::Separate(r) => {
                let title = if r.gpu {
                    fill(tr("Separating {0} with {1}"), &[&r.source.label, &r.model.name])
                } else {
                    fill(tr("Separating {0} with {1} (processor)"), &[&r.source.label, &r.model.name])
                };
                // Super-resolution: where the sound stops, the user's or measured.
                let model = if r.model.cutoff.is_some() {
                    let hz = r.cutoff.or_else(|| Some(measured_cutoff(&r.source.buf)));
                    r.model.with_cutoff(hz)
                } else {
                    r.model.clone()
                };
                let model = model.with_steps(r.steps);
                let shared = sep::spawn_channels(
                    dirs,
                    model,
                    r.source.buf.clone(),
                    r.source.name.clone(),
                    r.source.out_dir.clone(),
                    r.gpu,
                    r.overlap,
                    cancel,
                    r.source.channels.clone(),
                );
                (title, shared)
            }
        };
        self.separation.job = Some(Running { step, shared, title });
    }

    /// A finished job: results open; for clips, tracks are offered.
    pub(crate) fn sep_poll(&mut self, ev: &mut JobEvent) {
        let Some(run) = &self.separation.job else { return };
        let (error, gpu_error, flag, outputs, notes) = {
            let Ok(g) = run.shared.lock() else { return };
            if !g.done {
                return;
            }
            (g.error.clone(), g.gpu_error, g.flag, g.outputs.clone(), g.notes.clone())
        };
        let run = self.separation.job.take().unwrap();
        let say = |ev: &mut JobEvent, m: String| {
            ev.message = if ev.message.is_empty() { m } else { format!("{}\n{m}", ev.message) };
        };
        let s = &mut self.separation;
        match (run.step, error) {
            (Step::Separate(r), Some(_)) if gpu_error && r.gpu => {
                // The graphics card could not be used: the panel asks
                // whether to go on with the processor.
                s.queue.clear();
                s.ask_cpu = Some(r);
            }
            (_, Some(e)) => {
                s.queue.clear();
                say(ev, e);
            }
            (Step::InstallEngine, None) => {
                s.engine_update = EngineUpdate::Current;
                s.engine_version = None;
                say(ev, tr("The separation engine is installed.").into());
            }
            (Step::CheckEngine, None) => {
                if flag {
                    s.engine_update = EngineUpdate::Available;
                    say(ev, tr("A newer separation engine is published.").into());
                } else {
                    s.engine_update = EngineUpdate::Current;
                    say(ev, tr("The separation engine is up to date.").into());
                }
            }
            (Step::DownloadModel(m), None) => {
                s.stale.remove(&m.id);
                say(ev, fill(tr("{0} is downloaded."), &[&m.name]));
            }
            (Step::CheckModel(m), None) => {
                if flag {
                    s.stale.insert(m.id.clone());
                    say(
                        ev,
                        fill(tr("{0} does not match its published file. Update downloads it again."), &[&m.name]),
                    );
                } else {
                    s.stale.remove(&m.id);
                    say(ev, fill(tr("{0} matches its published file."), &[&m.name]));
                }
            }
            (Step::Separate(r), None) => {
                let mut opened = Vec::new();
                let mut problems = Vec::new();
                for (stem, p) in &outputs {
                    match self.load(&p.to_string_lossy()) {
                        Ok(_) => opened.push(stem.clone()),
                        Err(e) => problems.push(e),
                    }
                }
                ev.exported = true;
                let mut msg = fill(
                    tr("Separated {0} into {1}; the results are in the Files panel."),
                    &[&r.source.label, &opened.join(", ")],
                );
                for n in notes.iter().chain(&problems) {
                    msg.push(' ');
                    msg.push_str(n);
                }
                say(ev, msg);
                if let (false, Some(media)) = (r.source.clips.is_empty(), r.source.media) {
                    self.separation.offer = Some((r.source.clips, media, outputs));
                    ev.separated = true;
                }
            }
        }
        self.sep_next();
    }

    /// The tracks question for the stems waiting (upstream's wording), or
    /// "" when none wait.
    pub(crate) fn sep_offer_text(&self) -> String {
        let Some((_, _, outputs)) = &self.separation.offer else { return String::new() };
        let names: Vec<String> = outputs.iter().map(|(n, _)| n.to_lowercase()).collect();
        if names.len() == 2 {
            fill(
                tr("Put the {0} and {1} on two new tracks below the clip's track? They copy that track's effects and settings."),
                &[&names[0], &names[1]],
            )
        } else {
            fill(
                tr("Put the {0} results on {0} new tracks below the clip's track? They copy that track's effects and settings."),
                &[&names.len()],
            )
        }
    }

    /// Answers the offer: new tracks under each separated clip's track,
    /// playing the stems (one undo step), or none.
    pub(crate) fn sep_add_tracks(&mut self, yes: bool) -> bool {
        let Some((clips, media, outputs)) = self.separation.offer.take() else { return false };
        if !yes {
            return false;
        }
        let Some(p) = self.multi.project.as_mut() else { return false };
        let before = p.session.clone();
        let made = af2_appcore::separate::add_separated_tracks(&mut p.session, &clips, media, &outputs);
        if made.is_empty() {
            return false;
        }
        p.commit("Add Separated Tracks", before);
        for (m, path) in made {
            if let Some(d) = self.docs.iter().find(|d| d.path.as_deref() == Some(path.as_path())) {
                self.multi.media_docs.insert(m, d.id);
            }
        }
        self.mt_edited(true)
    }
}

/// Upstream's wording wherever something is downloaded (English; the
/// caller translates).
pub fn sep_consent() -> &'static str {
    "It only pulls the necessary model for demixing; audio separation is handled locally on user hardware and speeds / results depend on that hardware."
}

#[cfg(test)]
mod tests {
    #[test]
    fn models_listed_and_separate_asks_before_downloading() {
        let mut e = crate::new_editor_for_tests();
        let models = e.sep_models();
        assert!(!models.is_empty());
        // The score text is upstream's (sep::sdr_text): an SDR, or a note for
        // models that run inside the program; only check it is there.
        assert!(models.iter().all(|m| !m.name.is_empty() && !m.score.is_empty()));
        // Every tab the list has is one of upstream's.
        let tabs = super::sep_tabs();
        assert!(models.iter().all(|m| tabs.contains(&m.tab)));
        // Nothing to separate yet.
        assert!(e.sep_separate(&models[0].id, false, 0, false, 0.0, 0).is_err());
        assert_eq!(e.sep_measured_cutoff(), -1.0);
        e.new_document(8000, 2);
        assert!(e.sep_status().source.starts_with("Untitled"));
        // Silence: nothing measured, so "reaches the top".
        assert!(e.sep_measured_cutoff() >= 0.0);
        // Engine or model missing (as here, normally): it asks first, and
        // nothing starts.
        let st = e.sep_status();
        if !st.engine_installed || !models[0].downloaded {
            assert_eq!(e.sep_separate(&models[0].id, false, 0, false, 0.0, 0).unwrap_err(), "download");
            assert!(!e.sep_download_question(&models[0].id).is_empty());
            assert!(!e.sep_status().busy);
        }
        assert!(!e.sep_add_tracks(true), "nothing offered");
        assert!(e.sep_offer_text().is_empty());
    }

    #[test]
    fn enhance_models_run_inside_and_show_a_note_not_a_score() {
        let mut e = crate::new_editor_for_tests();
        let models = e.sep_models();
        let native: Vec<_> = models.iter().filter(|m| m.native).collect();
        // Upstream's catalogue has Enhance models; when it does, they say
        // where they run instead of an SDR, and a super-resolution one
        // offers the input cutoff.
        for m in &native {
            assert!(!m.score.starts_with("SDR"), "{}: {}", m.name, m.score);
            assert!(!m.hover.contains("Score:"), "{}", m.hover);
        }
        if !native.is_empty() {
            assert!(native.iter().any(|m| m.cutoff_max > m.cutoff_min));
            // Not the separation engine: only the model is asked for.
            let q = e.sep_download_question(&native[0].id);
            if !native[0].downloaded {
                assert!(!q.contains("separation engine"), "{q}");
            }
        }
    }
}
