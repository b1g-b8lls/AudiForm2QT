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
use std::ffi::OsString;
use std::path::{Path, PathBuf};
use std::sync::atomic::Ordering;
use std::sync::{Arc, Mutex};
use std::time::{Duration, Instant};

use af2_core::{AudioBuffer, ClipId, MediaId};
use af2_separation::{self as sep, Dirs, Model, Shared};
use af2_upstream_app::i18n::{fill, tr};
use audiform_separate_client as client;

use crate::download;
use crate::ffi::{JobEvent, SepModel, SepStatus};
use crate::jobs::{self, Class, Ctx};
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
    /// For the interface's tests: 0 panics, 1 runs until cancelled.
    Test(u8),
}

/// What a finished step gives.
enum Outcome {
    Done,
    /// A check's answer (an update is published, the file is stale).
    Flag(bool),
    Separated {
        outputs: Vec<(String, PathBuf)>,
        notes: Vec<String>,
    },
    /// The graphics card could not be used: ask about the processor.
    GpuFailed,
}

/// The step running, as a supervised task (see `jobs`): a panic in it
/// becomes an error, and cancelling reaches it.
struct Running {
    step: Step,
    title: String,
    handle: jobs::Handle<Outcome>,
    /// The running separation's notes (the pass under way).
    notes: Arc<Mutex<Vec<String>>>,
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
                let f = r.handle.fraction();
                let status = if r.handle.ctx().cancelled() { tr("Cancelling").to_string() } else { r.handle.status() };
                let notes = r.notes.lock().map(|n| n.join("\n")).unwrap_or_default();
                (true, r.title.clone(), status, f.max(0.0), f < 0.0, notes)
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

    /// Cancels the running step and those queued after it, and drops a
    /// waiting "Use the processor?".
    pub(crate) fn sep_cancel(&mut self) {
        self.separation.queue.clear();
        self.separation.ask_cpu = None;
        if let Some(r) = &self.separation.job {
            r.handle.cancel();
        }
    }

    /// The running step's task id (for its speed and time left in
    /// `jobs_list`), 0 when none runs.
    pub(crate) fn sep_job_id(&self) -> u64 {
        self.separation.job.as_ref().map_or(0, |r| r.handle.id())
    }

    /// For the interface's tests: queues a step that panics (0) or runs
    /// until cancelled (1).
    pub(crate) fn sep_test_job(&mut self, kind: u8) {
        self.separation.queue.push(Step::Test(kind));
        self.sep_next();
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
        let notes: Arc<Mutex<Vec<String>>> = Arc::default();
        let (title, handle) = match &step {
            Step::InstallEngine => {
                let title = tr("Downloading the separation engine").to_string();
                (title.clone(), jobs::spawn(title, Class::Io, move |ctx| install_engine(ctx, &dirs).map(|_| Outcome::Done)))
            }
            Step::CheckEngine => {
                let title = tr("Checking for an engine update").to_string();
                (title.clone(), jobs::spawn(title, Class::Io, move |ctx| check_engine_update(ctx, &dirs).map(Outcome::Flag)))
            }
            Step::DownloadModel(m) => {
                let title = fill(tr("Downloading {0}"), &[&m.name]);
                let m = m.clone();
                let h = jobs::spawn(title.clone(), Class::Io, move |ctx| {
                    ctx.set_status(tr("Starting"));
                    download::fetch(ctx, &m.url, &dirs.own_model_path(&m), &m.sha256, m.bytes).map(|_| Outcome::Done)
                });
                (title, h)
            }
            Step::CheckModel(m) => {
                let title = fill(tr("Checking {0}"), &[&m.name]);
                let m = m.clone();
                let h = jobs::spawn(title.clone(), Class::Io, move |ctx| {
                    ctx.set_status("Checking the file");
                    // Upstream's check, its progress not needed.
                    sep::check_model(&dirs, &m, &Shared::default()).map(Outcome::Flag)
                });
                (title, h)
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
                let (r, n) = (r.clone(), notes.clone());
                let h = jobs::spawn(title.clone(), Class::Heavy, move |ctx| separate(ctx, dirs, model, r, &n));
                (title, h)
            }
            Step::Test(kind) => {
                let kind = *kind;
                let h = jobs::spawn("Test step", Class::Io, move |ctx| {
                    if kind == 0 {
                        panic!("a test step");
                    }
                    ctx.set_status("Testing");
                    loop {
                        ctx.check()?;
                        std::thread::sleep(Duration::from_millis(20));
                    }
                });
                ("Test step".to_string(), h)
            }
        };
        self.separation.job = Some(Running { step, title, handle, notes });
    }

    /// Opens finished stems in the editor: the one place they are loaded.
    /// Gives the stems opened and the problems met.
    // --- step2-open: they open in the background (big ones held up the
    // window): the stems and the loads started are given; one that cannot
    // be read says so when it lands (load_poll), so no problems are known
    // yet. The tracks offer waits for the loads (sep_poll).
    fn sep_open_results(&mut self, outputs: &[(String, PathBuf)]) -> (Vec<String>, Vec<u64>) {
        let mut opened = Vec::new();
        let mut loads = Vec::new();
        for (stem, p) in outputs {
            loads.push(self.load_async(&p.to_string_lossy()));
            opened.push(stem.clone());
        }
        (opened, loads)
    }
    // --- end step2-open

    /// A finished job: results open; for clips, tracks are offered.
    pub(crate) fn sep_poll(&mut self, ev: &mut JobEvent) {
        let Some(run) = self.separation.job.as_mut() else { return };
        let Some(result) = run.handle.try_take() else { return };
        let run = self.separation.job.take().unwrap();
        let say = |ev: &mut JobEvent, m: String| {
            ev.message = if ev.message.is_empty() { m } else { format!("{}\n{m}", ev.message) };
        };
        let s = &mut self.separation;
        match (run.step, result) {
            (Step::Separate(r), Ok(Outcome::GpuFailed)) if r.gpu => {
                // The graphics card could not be used: the panel asks
                // whether to go on with the processor.
                s.queue.clear();
                s.ask_cpu = Some(r);
            }
            (_, Ok(Outcome::GpuFailed)) => {
                s.queue.clear();
                say(ev, "The graphics card could not be used.".into());
            }
            (_, Err(e)) => {
                s.queue.clear();
                say(ev, e);
            }
            (Step::InstallEngine, Ok(_)) => {
                s.engine_update = EngineUpdate::Current;
                s.engine_version = None;
                say(ev, tr("The separation engine is installed.").into());
            }
            (Step::CheckEngine, Ok(o)) => {
                if matches!(o, Outcome::Flag(true)) {
                    s.engine_update = EngineUpdate::Available;
                    say(ev, tr("A newer separation engine is published.").into());
                } else {
                    s.engine_update = EngineUpdate::Current;
                    say(ev, tr("The separation engine is up to date.").into());
                }
            }
            (Step::DownloadModel(m), Ok(_)) => {
                s.stale.remove(&m.id);
                say(ev, fill(tr("{0} is downloaded."), &[&m.name]));
            }
            (Step::CheckModel(m), Ok(o)) => {
                if matches!(o, Outcome::Flag(true)) {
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
            (Step::Separate(r), Ok(Outcome::Separated { outputs, notes })) => {
                let (opened, loads) = self.sep_open_results(&outputs); // --- step2-open
                ev.exported = true;
                let mut msg = fill(
                    tr("Separated {0} into {1}; the results are in the Files panel."),
                    &[&r.source.label, &opened.join(", ")],
                );
                for n in &notes {
                    msg.push(' ');
                    msg.push_str(n);
                }
                say(ev, msg);
                // --- step2-open: tracks are offered once the stems are open
                // (the new tracks play the open files); load_poll says when.
                if let (false, Some(media)) = (r.source.clips.is_empty(), r.source.media) {
                    let clips = r.source.clips;
                    self.after_loads(
                        loads,
                        Box::new(move |e: &mut Editor| {
                            e.separation.offer = Some((clips, media, outputs));
                            true
                        }),
                    );
                }
                // --- end step2-open
            }
            (_, Ok(_)) => {}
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

// --- The steps' work, each run as a supervised task ------------------------

/// The engine release's manifest (upstream's `fetch_manifest`, through our
/// downloader): this computer's build, its size and SHA-256.
fn fetch_manifest(ctx: &Ctx, dirs: &Dirs) -> Result<client::Manifest, String> {
    let tmp = dirs.own.join("engine2-manifest.json");
    ctx.set_status("Reading the engine's manifest");
    download::fetch(ctx, &sep::manifest_url(), &tmp, "", 0)?;
    let bytes = std::fs::read(&tmp).map_err(|e| e.to_string())?;
    let _ = std::fs::remove_file(&tmp);
    client::Manifest::parse(&bytes).map_err(|e| e.to_string())
}

/// Downloads and installs the separation engine into
/// `separation/engine2` (upstream's `install_engine`, with our
/// downloader): the zip is checked against the manifest's SHA-256,
/// unpacked by the client (which swaps each file in whole), and its
/// record written.
fn install_engine(ctx: &Ctx, dirs: &Dirs) -> Result<(), String> {
    let manifest = fetch_manifest(ctx, dirs)?;
    let asset = manifest.asset().map_err(|e| e.to_string())?.clone();
    let zip = dirs.own.join(&asset.file);
    let url = sep::engine_url(&asset.file);
    download::fetch(ctx, &url, &zip, &asset.sha256, asset.bytes)?;
    ctx.set_fraction(-1.0);
    ctx.set_status("Checking the engine");
    if let Err(e) = client::install::verify(&zip, &asset.sha256) {
        let _ = std::fs::remove_file(&zip);
        return Err(e.to_string());
    }
    ctx.check()?;
    ctx.set_status("Unpacking the engine");
    // A running engine holds its program open: stop it first.
    stop_engine_now();
    let dir = client::engine::engine_dir(&dirs.own);
    let r = client::install::unpack(&zip, &dir).map_err(|e| e.to_string());
    let _ = std::fs::remove_file(&zip);
    r?;
    let _ = std::fs::write(Dirs::engine_record(&dirs.own_engine_path()), &asset.sha256);
    Ok(())
}

/// Whether a newer engine is published (upstream's `check_engine_update`).
fn check_engine_update(ctx: &Ctx, dirs: &Dirs) -> Result<bool, String> {
    let engine = dirs.engine().ok_or("The separation engine is not installed.")?;
    let manifest = fetch_manifest(ctx, dirs)?;
    let installed = sep::engine_version(&engine)?;
    Ok(manifest.is_newer_than(&installed))
}

/// The Enhance models' engine, downloaded with our downloader when there
/// is none (as upstream's `enhance_engine::ensure` would, which then finds
/// it).
fn ensure_enhance_engine(ctx: &Ctx, dirs: &Dirs) -> Result<(), String> {
    use sep::enhance_engine as ee;
    if ee::find(dirs).is_some() {
        return Ok(());
    }
    // Not made for this system: upstream says so.
    let Some(asset) = ee::asset() else { return Ok(()) };
    let dest = ee::own_path(dirs);
    let tmp = dest.with_file_name("engine.sha256");
    ctx.set_status("Downloading the AI enhancement engine");
    download::fetch(ctx, &ee::asset_url(&format!("{asset}.sha256")), &tmp, "", 0)?;
    let sha = std::fs::read_to_string(&tmp)
        .ok()
        .and_then(|t| sep::parse_sha256(&t))
        .ok_or("The AI enhancement engine's checksum could not be read.")?;
    let _ = std::fs::remove_file(&tmp);
    download::fetch(ctx, &ee::asset_url(asset), &dest, &sha, 0)?;
    #[cfg(unix)]
    {
        use std::os::unix::fs::PermissionsExt;
        let _ = std::fs::set_permissions(&dest, std::fs::Permissions::from_mode(0o755));
    }
    Ok(())
}

/// Space a separation needs: (work files in the temporary folder, the
/// results). The engine's input and raw results, and the resampled copies
/// beside them, as 32-bit floats: two copies of the input and two of each
/// stem; then one of each stem written.
fn space_needed(frames: usize, channels: usize, stems: usize, model_rate: u32, source_rate: u32) -> (u64, u64) {
    let one = frames as u64 * channels as u64 * 4;
    // A model working at a higher rate (super-resolution) makes more.
    let scale = (model_rate as f64 / source_rate.max(1) as f64).max(1.0);
    let one = (one as f64 * scale) as u64;
    (one * (2 + 2 * stems as u64), one * stems as u64)
}

/// The file names in `dir` now.
fn listing(dir: &Path) -> HashSet<OsString> {
    std::fs::read_dir(dir).map(|rd| rd.flatten().map(|e| e.file_name()).collect()).unwrap_or_default()
}

/// After a failed or cancelled separation: removes the results it wrote
/// (`<name> (<stem>)….wav` not there before), and the `Separated` folder
/// when it made it and left it empty.
fn remove_partial(out_dir: &Path, name: &str, before: &HashSet<OsString>, existed: bool) -> usize {
    // Named as upstream's `unique` names them.
    let clean: String = name.chars().map(|c| if "<>:\"/\\|?*".contains(c) { '_' } else { c }).collect();
    let prefix = format!("{clean} (");
    let mut n = 0;
    for f in listing(out_dir) {
        let s = f.to_string_lossy();
        if !before.contains(&f) && s.starts_with(&prefix) && s.ends_with(".wav") && std::fs::remove_file(out_dir.join(&f)).is_ok() {
            n += 1;
        }
    }
    if !existed {
        let _ = std::fs::remove_dir(out_dir);
    }
    n
}

/// How a watched separation ended.
#[derive(Debug)]
enum Watched {
    Finished {
        error: Option<String>,
        gpu_error: bool,
        outputs: Vec<(String, PathBuf)>,
        notes: Vec<String>,
    },
    /// No progress for the stall time: cancelled and the engine stopped.
    Hung,
    /// Cancelled, and upstream's thread did not stop in time.
    GaveUp,
}

/// No progress (fraction or status) for this long: the engine is taken
/// to have stopped responding.
const STALL: Duration = Duration::from_secs(10 * 60);
/// Cancelled and still running after this long: the engine is stopped.
const GRACE: Duration = Duration::from_secs(5);

/// Follows upstream's separation thread through `shared`, mirroring its
/// progress into `ctx` and its notes into `notes`, until it finishes. A
/// cancel it does not answer within `grace`, or progress standing still
/// for `stall`, calls `stop` (kills the engine); after a further `grace`
/// it is given up on.
fn watch(ctx: &Ctx, shared: &Shared, notes: &Mutex<Vec<String>>, stall: Duration, grace: Duration, stop: &dyn Fn()) -> Watched {
    let mut last: Option<(u32, String)> = None;
    let mut changed = Instant::now();
    let mut cancel_at: Option<Instant> = None;
    let mut stopped_at: Option<Instant> = None;
    let mut hung = false;
    loop {
        {
            let g = shared.lock().unwrap_or_else(|e| e.into_inner());
            if g.done {
                return Watched::Finished {
                    error: g.error.clone(),
                    gpu_error: g.gpu_error,
                    outputs: g.outputs.clone(),
                    notes: g.notes.clone(),
                };
            }
            ctx.set_fraction(if g.indeterminate { -1.0 } else { g.fraction });
            ctx.set_status(g.status.clone());
            if let Ok(mut n) = notes.lock() {
                n.clone_from(&g.notes);
            }
            let key = (g.fraction.to_bits(), g.status.clone());
            if last.as_ref() != Some(&key) {
                last = Some(key);
                changed = Instant::now();
            }
        }
        if !ctx.cancelled() && changed.elapsed() >= stall {
            // Stopped responding: cancel, and stop the engine at once (it
            // would not hear a cancel either).
            hung = true;
            ctx.cancel_flag().store(true, Ordering::SeqCst);
            stop();
            stopped_at = Some(Instant::now());
        }
        if ctx.cancelled() {
            let at = *cancel_at.get_or_insert_with(Instant::now);
            if stopped_at.is_none() && at.elapsed() >= grace {
                stop();
                stopped_at = Some(Instant::now());
            }
            if stopped_at.is_some_and(|t| t.elapsed() >= grace) {
                return if hung { Watched::Hung } else { Watched::GaveUp };
            }
        }
        std::thread::sleep(Duration::from_millis(100));
    }
}

/// Stops the separation engine now, even while a run holds it: kills the
/// engine processes this app started (so a hung run ends), then drops the
/// session's engine (upstream's `stop_engine`, which waits for the run to
/// let go of it, so on a thread of its own) and the next run starts a
/// fresh one.
pub(crate) fn stop_engine_now() {
    kill_engines();
    std::thread::spawn(sep::stop_engine);
}

/// Kills the separation and enhancement engines started by this app.
#[cfg(target_os = "linux")]
fn kill_engines() {
    let me = std::process::id();
    let names = [client::install::EXE, sep::enhance_engine::EXE];
    let Ok(rd) = std::fs::read_dir("/proc") else { return };
    for e in rd.flatten() {
        let Some(pid) = e.file_name().to_str().and_then(|s| s.parse::<u32>().ok()) else { continue };
        // `pid (name) state ppid …`; the name may hold spaces or brackets.
        let Ok(stat) = std::fs::read_to_string(e.path().join("stat")) else { continue };
        let Some(ppid) = stat.rsplit_once(')').and_then(|(_, rest)| rest.split_whitespace().nth(1)?.parse::<u32>().ok()) else {
            continue;
        };
        if ppid != me {
            continue;
        }
        let exe = std::fs::read_link(e.path().join("exe")).ok();
        let ours = exe
            .as_ref()
            .and_then(|p| p.file_name())
            .map(|n| n.to_string_lossy())
            .is_some_and(|n| names.iter().any(|x| n.starts_with(x)));
        if ours {
            let _ = std::process::Command::new("kill").arg("-KILL").arg(pid.to_string()).status();
        }
    }
}

#[cfg(not(target_os = "linux"))]
fn kill_engines() {
    // Without a cheap way to find our engine processes, upstream's
    // `stop_engine` does it, once the run lets go of the engine.
}

/// A whole separation (or enhancement), run as a heavy task: the
/// enhancement engine fetched if needed, space checked, then upstream's
/// separation thread followed (see [`watch`]). On a failure or a cancel
/// the results it wrote are removed.
fn separate(ctx: &Ctx, dirs: Dirs, model: Model, r: Request, notes: &Mutex<Vec<String>>) -> Result<Outcome, String> {
    ctx.set_status(tr("Starting"));
    if model.native() {
        ensure_enhance_engine(ctx, &dirs)?;
        ctx.set_fraction(-1.0);
    }
    ctx.check()?;
    let src = &r.source;
    let (temp, out) = space_needed(
        src.buf.frames(),
        src.buf.num_channels(),
        model.output_names().len(),
        model.sample_rate(),
        src.buf.rate,
    );
    jobs::ensure_space(&std::env::temp_dir(), temp, "the separation's work files")?;
    jobs::ensure_space(&src.out_dir, out, "the separated files")?;
    let existed = src.out_dir.exists();
    let before = listing(&src.out_dir);
    let shared = sep::spawn_channels(
        dirs,
        model,
        src.buf.clone(),
        src.name.clone(),
        src.out_dir.clone(),
        r.gpu,
        r.overlap,
        ctx.cancel_flag().clone(),
        src.channels.clone(),
    );
    let end = watch(ctx, &shared, notes, STALL, GRACE, &stop_engine_now);
    let cleanup = || remove_partial(&src.out_dir, &src.name, &before, existed);
    match end {
        Watched::Finished { error: None, outputs, notes, .. } if !ctx.cancelled() => Ok(Outcome::Separated { outputs, notes }),
        Watched::Finished { error: Some(_), gpu_error: true, .. } if !ctx.cancelled() => {
            cleanup();
            Ok(Outcome::GpuFailed)
        }
        Watched::Finished { error: Some(e), .. } if !ctx.cancelled() => {
            cleanup();
            Err(e)
        }
        Watched::Hung => {
            cleanup();
            Err("The separation engine stopped responding.".into())
        }
        _ => {
            cleanup();
            Err(tr("Separation cancelled.").into())
        }
    }
}

/// The folder for temporary files, made at start-up (`work/tmp` in the
/// app's data folder) so a separation's large work files go on the data
/// disk rather than a small temporary folder held in memory. "" when it
/// cannot be made.
pub fn jobs_temp_dir() -> String {
    let d = jobs::work_root().join("tmp");
    match std::fs::create_dir_all(&d) {
        Ok(()) => d.to_string_lossy().into_owned(),
        Err(_) => String::new(),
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

    use super::*;
    use std::sync::atomic::AtomicUsize;

    fn wait_job(e: &mut crate::Editor) -> crate::ffi::JobEvent {
        for _ in 0..500 {
            let mut ev = crate::ffi::JobEvent {
                applied: false,
                started: false,
                message: String::new(),
                session_changed: false,
                exported: false,
                separated: false,
            };
            e.sep_poll(&mut ev);
            if e.separation.job.is_none() {
                return ev;
            }
            std::thread::sleep(Duration::from_millis(10));
        }
        panic!("the step never ended");
    }

    #[test]
    fn a_panicking_step_reports_and_frees_the_queue() {
        let mut e = crate::new_editor_for_tests();
        e.sep_test_job(0);
        e.sep_test_job(1);
        assert!(e.sep_status().busy && e.sep_job_id() != 0);
        let ev = wait_job(&mut e);
        assert!(ev.message.contains("stopped unexpectedly"), "{}", ev.message);
        // The error cleared what was queued after it: nothing is busy.
        assert!(!e.sep_status().busy);
        assert_eq!(e.sep_job_id(), 0);
    }

    #[test]
    fn cancel_ends_a_running_step_and_clears_the_question() {
        let mut e = crate::new_editor_for_tests();
        e.sep_test_job(1);
        e.sep_test_job(1);
        let id = e.sep_job_id();
        assert!(jobs::list().iter().any(|i| i.id == id));
        e.sep_cancel();
        assert_eq!(e.sep_status().status, "Cancelling");
        let ev = wait_job(&mut e);
        assert_eq!(ev.message, jobs::CANCELLED);
        assert!(!e.sep_status().busy, "the queued step went with it");
        assert!(!e.sep_status().ask_cpu);
    }

    fn progress(f: impl FnOnce(&mut sep::Progress)) -> Shared {
        let s = Shared::default();
        f(&mut s.lock().unwrap());
        s
    }

    #[test]
    fn the_watch_mirrors_progress_and_ends_with_the_thread() {
        let s = progress(|g| {
            g.fraction = 0.4;
            g.status = "Separating".into();
            g.notes = vec!["Pass 1 of 2".into()];
        });
        let ctx = Ctx::detached("w");
        let notes = Mutex::new(Vec::new());
        let s2 = s.clone();
        let t = std::thread::spawn(move || {
            std::thread::sleep(Duration::from_millis(300));
            let mut g = s2.lock().unwrap();
            g.outputs = vec![("Vocals".into(), PathBuf::from("/x (Vocals).wav"))];
            g.done = true;
        });
        let stops = AtomicUsize::new(0);
        let w = watch(&ctx, &s, &notes, Duration::from_secs(60), Duration::from_secs(5), &|| {
            stops.fetch_add(1, Ordering::SeqCst);
        });
        t.join().unwrap();
        assert!(matches!(w, Watched::Finished { error: None, ref outputs, .. } if outputs.len() == 1), "{w:?}");
        assert_eq!(notes.lock().unwrap().as_slice(), ["Pass 1 of 2"]);
        assert_eq!(stops.load(Ordering::SeqCst), 0);
    }

    #[test]
    fn a_stalled_engine_is_stopped_and_named() {
        let s = progress(|g| g.status = "Separating".into());
        let ctx = Ctx::detached("w");
        let stops = AtomicUsize::new(0);
        let w = watch(&ctx, &s, &Mutex::default(), Duration::from_millis(200), Duration::from_millis(200), &|| {
            stops.fetch_add(1, Ordering::SeqCst);
        });
        assert!(matches!(w, Watched::Hung), "{w:?}");
        assert!(ctx.cancelled());
        assert_eq!(stops.load(Ordering::SeqCst), 1);
    }

    #[test]
    fn a_cancel_not_answered_stops_the_engine() {
        let s = progress(|g| g.status = "Separating".into());
        let ctx = Ctx::detached("w");
        ctx.cancel_flag().store(true, Ordering::SeqCst);
        let stops = AtomicUsize::new(0);
        let t0 = Instant::now();
        let w = watch(&ctx, &s, &Mutex::default(), Duration::from_secs(60), Duration::from_millis(150), &|| {
            stops.fetch_add(1, Ordering::SeqCst);
        });
        assert!(matches!(w, Watched::GaveUp), "{w:?}");
        assert_eq!(stops.load(Ordering::SeqCst), 1);
        assert!(t0.elapsed() >= Duration::from_millis(300));
    }

    #[test]
    fn partial_results_are_removed_and_space_is_estimated() {
        let dir = std::env::temp_dir().join(format!("af2qt-sep-{}", std::process::id())).join("Separated");
        let _ = std::fs::remove_dir_all(&dir);
        std::fs::create_dir_all(&dir).unwrap();
        std::fs::write(dir.join("song (Vocals).wav"), b"old").unwrap();
        let before = listing(&dir);
        std::fs::write(dir.join("song (Vocals) 2.wav"), b"new").unwrap();
        std::fs::write(dir.join("other (Vocals).wav"), b"keep").unwrap();
        assert_eq!(remove_partial(&dir, "song", &before, true), 1);
        assert!(dir.join("song (Vocals).wav").exists() && dir.join("other (Vocals).wav").exists());
        // A folder it made is removed when left empty.
        let made = dir.join("made");
        std::fs::create_dir_all(&made).unwrap();
        std::fs::write(made.join("a:b (Bass).wav"), b"x").unwrap();
        assert_eq!(remove_partial(&made, "a:b", &HashSet::new(), false), 0, "named as upstream cleans it");
        std::fs::remove_file(made.join("a:b (Bass).wav")).unwrap();
        std::fs::write(made.join("a_b (Bass).wav"), b"x").unwrap();
        assert_eq!(remove_partial(&made, "a:b", &HashSet::new(), false), 1);
        assert!(!made.exists());
        let _ = std::fs::remove_dir_all(dir.parent().unwrap());
        // An hour of stereo at 44.1 kHz in 4 stems.
        let (temp, out) = space_needed(44_100 * 3600, 2, 4, 44_100, 44_100);
        assert_eq!(out, 44_100 * 3600 * 2 * 4 * 4);
        assert_eq!(temp, 44_100 * 3600 * 2 * 4 * 10);
        assert!(!jobs_temp_dir().is_empty());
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
