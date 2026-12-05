// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.
// Adapted from AudiForm 2's app/src/separation.rs (the source, the jobs,
// finishing), © The Audiform2 contributors, GPL-3.0-or-later.

//! AI stem separation through the bridge. The neural network runs in
//! AudiForm 2's separation engine, a separate program (`af2_separation`
//! downloads it, and the models, only when asked, and drives it); it runs
//! on this computer. Separate works on the file in front (its selection,
//! if any, and only the channels switched on), or in the Multitrack on the
//! selected clip's whole file. Results open in the Files panel, written
//! to a `Separated` folder beside the source (or the session); for a clip,
//! the app then offers new tracks under its track playing them.

use std::path::PathBuf;
use std::sync::atomic::{AtomicBool, Ordering};
use std::sync::{Arc, Mutex};

use af2_core::{AudioBuffer, ClipId, MediaId};
use af2_separation::{self as sep, Dirs, Model, Shared};

use crate::ffi::{JobEvent, SepModel, SepStatus};
use crate::Editor;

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
}

#[derive(Clone)]
enum Step {
    InstallEngine,
    DownloadModel(Model),
    Separate(Request),
}

struct Running {
    step: Step,
    shared: Shared,
    title: String,
}

/// Separated clips, the media they played, and the stems (name, file).
type Offer = (Vec<ClipId>, MediaId, Vec<(String, PathBuf)>);

#[derive(Default)]
pub struct Separation {
    dirs: Option<Dirs>,
    job: Option<Running>,
    queue: Vec<Step>,
    cancel: Arc<AtomicBool>,
    /// Stems of clips, waiting for an answer: tracks for them?
    offer: Option<Offer>,
    /// Where results go when there is no file or session to put them beside.
    pub fallback_dir: Option<PathBuf>,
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

impl Editor {
    fn fallback_dir(&self) -> PathBuf {
        self.separation.fallback_dir.clone().unwrap_or_else(|| sep::app_dir().join("Separated"))
    }

    /// What Separate would work on.
    fn sep_source(&self) -> Option<Source> {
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
        let part = d.selection().and_then(|(a, b)| {
            let (a, b) = (a.min(b).max(0.0), a.max(b));
            let r = af2_core::buffer::Range {
                start: (a * rate).round() as usize,
                end: ((b * rate).round() as usize).min(d.frames()),
            };
            (r.end > r.start + 1).then_some((r, a, b))
        });
        let (mut label, mut name, buf) = match part {
            Some((r, a, b)) => (
                format!("{} ({} to {})", d.name, af2_core::time::format_time(a), af2_core::time::format_time(b)),
                format!("{} (selection)", base_name(&d.name)),
                Arc::new(d.buf().slice(r)),
            ),
            None => (d.name.clone(), base_name(&d.name), d.buf().clone()),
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
        for (group, ms) in sep::by_mode(models.iter()) {
            for m in ms {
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
                });
            }
        }
        out
    }

    pub(crate) fn sep_status(&mut self) -> SepStatus {
        let source = self.sep_source().map(|s| s.label).unwrap_or_default();
        let s = &mut self.separation;
        let engine = s.dirs().engine().is_some();
        let (busy, title, status, fraction, indeterminate) = match &s.job {
            Some(r) => {
                let g = r.shared.lock().ok();
                (
                    true,
                    r.title.clone(),
                    g.as_ref().map(|g| g.status.clone()).unwrap_or_default(),
                    g.as_ref().map_or(0.0, |g| g.fraction),
                    g.as_ref().is_some_and(|g| g.indeterminate),
                )
            }
            None => (false, String::new(), String::new(), 0.0, false),
        };
        SepStatus {
            engine_installed: engine,
            available: engine || sep::engine_asset().is_some(),
            busy,
            title,
            status,
            fraction,
            indeterminate,
            queued: s.queue.len() as u32,
            source,
            offer_tracks: s.offer.is_some(),
        }
    }

    /// Separates with model `id`: the engine and model are downloaded
    /// first when `download` (asked for by the user) and missing.
    pub(crate) fn sep_separate(&mut self, id: &str, gpu: bool, overlap: u32, download: bool) -> Result<(), String> {
        let source = self.sep_source().ok_or("Open a file (or select a clip in the Multitrack) to separate.")?;
        let dirs = self.separation.dirs().clone();
        let model = sep::catalog(&dirs).into_iter().find(|m| m.id == id).ok_or("No such model.")?;
        let no_engine = dirs.engine().is_none();
        if no_engine && sep::engine_asset().is_none() {
            return Err("Audio Separation is not available for this computer yet.".into());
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
        self.separation.queue.push(Step::Separate(Request { model, source, gpu, overlap }));
        self.sep_next();
        Ok(())
    }

    pub(crate) fn sep_install_engine(&mut self) {
        self.separation.queue.push(Step::InstallEngine);
        self.sep_next();
    }

    pub(crate) fn sep_download_model(&mut self, id: &str) -> bool {
        let dirs = self.separation.dirs().clone();
        let Some(m) = sep::catalog(&dirs).into_iter().find(|m| m.id == id) else { return false };
        self.separation.queue.push(Step::DownloadModel(m));
        self.sep_next();
        true
    }

    pub(crate) fn sep_remove_model(&mut self, id: &str) -> Result<(), String> {
        let dirs = self.separation.dirs().clone();
        let m = sep::catalog(&dirs).into_iter().find(|m| m.id == id).ok_or("No such model.")?;
        sep::remove_model(&dirs, &m)
    }

    pub(crate) fn sep_remove_engine(&mut self) -> Result<(), String> {
        sep::stop_engine();
        let dirs = self.separation.dirs().clone();
        sep::remove_engine(&dirs)
    }

    pub(crate) fn sep_cancel(&mut self) {
        self.separation.queue.clear();
        self.separation.cancel.store(true, Ordering::SeqCst);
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
            status: "Starting".into(),
            ..Default::default()
        }));
        let (title, shared) = match &step {
            Step::InstallEngine => {
                let p = shared.clone();
                background(&shared, move || sep::install_engine(&dirs, &cancel, &p));
                ("Downloading the separation engine".to_string(), shared)
            }
            Step::DownloadModel(m) => {
                let (p, m2) = (shared.clone(), m.clone());
                background(&shared, move || {
                    let dest = dirs.own_model_path(&m2);
                    sep::download(&m2.url, &dest, &m2.sha256, &cancel, &p, m2.bytes)
                });
                (format!("Downloading {}", m.name), shared)
            }
            Step::Separate(r) => {
                let title = format!(
                    "Separating {} with {}{}",
                    r.source.label,
                    r.model.name,
                    if r.gpu { "" } else { " (processor)" }
                );
                let shared = sep::spawn_channels(
                    dirs,
                    r.model.clone(),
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
        let (error, gpu_error, outputs, notes) = {
            let Ok(g) = run.shared.lock() else { return };
            if !g.done {
                return;
            }
            (g.error.clone(), g.gpu_error, g.outputs.clone(), g.notes.clone())
        };
        let run = self.separation.job.take().unwrap();
        let say = |ev: &mut JobEvent, m: String| {
            ev.message = if ev.message.is_empty() { m } else { format!("{}\n{m}", ev.message) };
        };
        match (run.step, error) {
            (Step::Separate(mut r), Some(_)) if gpu_error && r.gpu => {
                // The graphics card could not be used: again on the processor.
                say(ev, "The graphics card could not be used; separating on the processor instead.".into());
                r.gpu = false;
                self.separation.queue.insert(0, Step::Separate(r));
            }
            (_, Some(e)) => {
                self.separation.queue.clear();
                say(ev, e);
            }
            (Step::InstallEngine, None) => say(ev, "The separation engine is installed.".into()),
            (Step::DownloadModel(m), None) => say(ev, format!("{} is downloaded.", m.name)),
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
                let mut msg = format!(
                    "Separated {} into {}; the results are in the Files panel.",
                    r.source.label,
                    opened.join(", ")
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
        // Nothing to separate yet.
        assert!(e.sep_separate(&models[0].id, false, 0, false).is_err());
        e.new_document(8000, 2);
        assert!(e.sep_status().source.starts_with("Untitled"));
        // Engine or model missing (as here, normally): it asks first, and
        // nothing starts.
        let st = e.sep_status();
        if !st.engine_installed || !models[0].downloaded {
            assert_eq!(e.sep_separate(&models[0].id, false, 0, false).unwrap_err(), "download");
            assert!(!e.sep_status().busy);
        }
        assert!(!e.sep_add_tracks(true), "nothing offered");
    }
}
