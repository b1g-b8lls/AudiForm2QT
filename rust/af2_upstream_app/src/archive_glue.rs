// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.
// Included in `archive` (upstream's app/src/archive.rs in place): what its
// `plan`, `start`, `start_audio` and `ArchiveUi` did with upstream's app
// state, given the session and its audio instead. af2_bridge's
// session_files.rs runs the jobs and the Qt window shows them.

/// An archive's work, planned on the UI thread (upstream's `Plan`).
pub struct ArchivePlan(Plan);

impl ArchivePlan {
    /// The progress bar's total, as upstream's `start` counts it.
    pub fn total(&self) -> u64 {
        self.0.renders.len() as u64 * 100 + self.0.media.len() as u64 * 20 + 50
    }
}

/// Upstream's `plan` without its State: `get` gives a media item's audio.
pub fn plan_archive(
    session: Session,
    base: Option<serde_json::Value>,
    get: &dyn Fn(MediaId) -> Option<Arc<AudioBuffer>>,
    opts: Options,
    out: PathBuf,
) -> Result<ArchivePlan, String> {
    plan_with(session, base, get, opts, out).map(ArchivePlan)
}

/// Writes the archive (on a worker thread): upstream's `build`.
pub fn build_archive(p: ArchivePlan, done: &AtomicU64, cancel: &AtomicBool) -> Result<Summary, String> {
    build(p.0, done, cancel)
}

/// The progress bar's total for an export of the session's audio.
pub fn audio_work(p: &AudioPlan) -> u64 {
    audio_total(p).max(1)
}

/// Whether the export has something to write (upstream's `AudioOptions::any`).
pub fn audio_any(o: &AudioOptions) -> bool {
    o.any()
}

/// The window's choices as last used (upstream keeps them in its data
/// folder, `archive.json` and `export-session-audio.json`).
pub fn load_options() -> (Options, AudioOptions) {
    let mut u = ArchiveUi::default();
    (u.opts().clone(), u.audio_opts().clone())
}

/// Remembers the window's choices.
pub fn save_options(o: &Options, a: &AudioOptions) {
    let u = ArchiveUi { opts: Some(o.clone()), audio: Some(a.clone()), ..Default::default() };
    u.save();
}

/// Points every file an export of the session's audio writes at a staging
/// name beside it (`stage` gives one), so they can be renamed into place
/// once all of them are written and nothing partial is left on a failure.
/// Gives (staged, target, stem) for each: a stem's extension follows its
/// audio (WAV or FLAC, see `new_dialogs::lossless_ext`), so for a stem the
/// file written is `staged` with that extension, to go to `target` with it.
pub fn stage_audio(p: &mut AudioPlan, stage: &dyn Fn(&Path) -> PathBuf) -> Vec<(PathBuf, PathBuf, bool)> {
    let mut out = Vec::new();
    for (_, to) in &mut p.files {
        let staged = stage(to);
        out.push((staged.clone(), std::mem::replace(to, staged), false));
    }
    for s in &mut p.stems {
        let staged = stage(&s.file);
        out.push((staged.clone(), std::mem::replace(&mut s.file, staged), true));
    }
    out
}
