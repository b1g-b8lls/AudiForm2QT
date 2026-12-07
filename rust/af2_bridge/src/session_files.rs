// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.
// Adapted from AudiForm 2's app/src/sessions.rs (Restore From Backup),
// app/src/archive.rs (Export Session Audio and session archives' jobs),
// app/src/linked.rs (session clips' jobs and placing),
// app/src/session_save.rs (the .otio copy) and app/src/new_dialogs.rs
// (making a new session), © The Audiform2 contributors, GPL-3.0-or-later.

//! Sessions and their files, beyond opening and saving: what upstream's
//! State glue did around its in-place files (af2_upstream_app's
//! `archive`, `linked`, `new_dialogs`), for the Qt windows in
//! src/sessions/.
//!
//! The background jobs (an export of the session's audio, an archive,
//! session clips rendering) are kept here on the UI thread, so the Editor
//! needs no fields of its own for them; they run as heavy tasks (see
//! jobs.rs), taking turns with the rest.

use std::cell::RefCell;
use std::collections::{HashMap, HashSet};
use std::path::{Path, PathBuf};
use std::sync::atomic::{AtomicU64, Ordering};
use std::sync::Arc;

use af2_appcore::{backups, Project};
use af2_core::session::LinkedSession;
use af2_core::{AudioBuffer, ClipId, MediaId, Session, TrackId, TrackKind};
use af2_upstream_app::{archive, linked};

use crate::ffi::{ArchiveChoices, ArchiveCounts, BackupInfo, JobState, LinkedPoll, OtioCounts, SessionSummary};
use crate::jobs::{self, Class, Ctx, Handle};
use crate::Editor;

/// A job's kind, as the Qt side names it.
const AUDIO: usize = 0;
const ARCHIVE: usize = 1;

struct Job {
    job: Handle<String>,
    label: String,
}

enum Then {
    Place { track: Option<TrackId>, at: f64 },
    Update(MediaId),
}

struct LinkedJob {
    session: PathBuf,
    then: Then,
    job: Handle<linked::Mix>,
}

/// Runs `work` (counting its progress up to `total` in the counter it is
/// given) with that progress passed on to the task's bar.
fn counted<T: Send>(ctx: &Ctx, total: u64, work: impl FnOnce(&AtomicU64) -> T + Send) -> T {
    let done = AtomicU64::new(0);
    let total = total.max(1) as f64;
    jobs::watch_while(
        || work(&done),
        || ctx.set_fraction((done.load(Ordering::Relaxed) as f64 / total).min(1.0) as f32),
    )
}

/// Files written under staging names, removed when dropped unless kept
/// (a failed, cancelled or panicking job leaves nothing partial).
struct Staged(Vec<PathBuf>);

impl Drop for Staged {
    fn drop(&mut self) {
        for p in &self.0 {
            if p.is_dir() {
                let _ = std::fs::remove_dir_all(p);
            } else {
                let _ = std::fs::remove_file(p);
            }
        }
    }
}

/// The extensions a stem may be written with (upstream's lossless_ext).
const STEM_EXTS: [&str; 2] = ["flac", "wav"];

#[derive(Default)]
struct Files {
    /// Warnings from a save, for the window to show.
    notes: Vec<String>,
    jobs: [Option<Job>; 2],
    linked: Vec<LinkedJob>,
    /// Session files already reported missing, so it's said once.
    told_missing: HashSet<PathBuf>,
}

thread_local! {
    static FILES: RefCell<Files> = RefCell::new(Files::default());
}

/// Something a save has to tell (shown after it).
pub(crate) fn note(text: String) {
    FILES.with(|f| f.borrow_mut().notes.push(text));
}

fn choices_of(o: &archive::Options, a: &archive::AudioOptions) -> ArchiveChoices {
    ArchiveChoices {
        trim: o.trim,
        handles: o.handles,
        drop_hidden: o.drop_hidden,
        exact_float: o.exact_float,
        commit: o.commit,
        keep_originals: o.keep_originals,
        bounce_buses: o.bounce_buses,
        include_files: o.include_files,
        media: a.media,
        dry: a.dry,
        wet: a.wet,
        float_wav: a.float_wav,
        archive: a.archive,
    }
}

fn options_of(c: &ArchiveChoices) -> (archive::Options, archive::AudioOptions) {
    (
        archive::Options {
            trim: c.trim,
            handles: c.handles.clamp(0.0, 30.0),
            drop_hidden: c.drop_hidden,
            exact_float: c.exact_float,
            commit: c.commit,
            keep_originals: c.keep_originals,
            bounce_buses: c.bounce_buses,
            include_files: c.include_files,
        },
        archive::AudioOptions { media: c.media, dry: c.dry, wet: c.wet, float_wav: c.float_wav, archive: c.archive },
    )
}

/// "1 file" / "3 files" (upstream's poll_audio).
fn count(k: usize, one: &str, many: &str) -> String {
    if k == 1 {
        format!("1 {one}")
    } else {
        format!("{k} {many}")
    }
}

/// An archive's note when done (upstream's export.rs spawn_archive).
fn archived_note(out: &Path, s: &archive::Summary) -> String {
    let mut note = format!("Archived to {} ({}", out.display(), af2_io::export::human_bytes(s.bytes));
    if s.source_bytes > 0 {
        note.push_str(&format!(", from {} of audio", af2_io::export::human_bytes(s.source_bytes)));
    }
    note.push(')');
    if s.committed > 0 {
        note.push_str(&format!("; {} tracks rendered", s.committed));
    }
    if s.bounced > 0 {
        note.push_str(&format!("; {} buses bounced", s.bounced));
    }
    note
}

impl Editor {
    /// The audio a media item plays, for work off the UI thread.
    fn session_media(&self) -> HashMap<MediaId, Arc<AudioBuffer>> {
        self.multi.media_docs.keys().filter_map(|m| self.media_buffer(*m).map(|b| (*m, b))).collect()
    }

    /// The session in front as it is written to disk (plug-ins' settings
    /// as their windows left them).
    fn session_now(&mut self) -> Option<Session> {
        if let Some(pr) = self.multi.project.as_mut() {
            crate::plugins::capture_all(&mut pr.session);
        }
        let p = self.multi.project.as_ref()?;
        let mut s = p.session.clone();
        for m in &mut s.media {
            if let Some(path) = self.media_path(m.id) {
                m.path = Some(path);
            }
        }
        Some(s)
    }

    /// Warnings a save left (then cleared).
    pub(crate) fn sess_take_notes(&mut self) -> Vec<String> {
        FILES.with(|f| std::mem::take(&mut f.borrow_mut().notes))
    }

    // --- Restore From Backup (upstream sessions.rs) --------------------------

    /// The front session's backups, newest first.
    pub(crate) fn sess_backups(&self) -> Vec<BackupInfo> {
        let Some(path) = self.multi.project.as_ref().and_then(|p| p.path.clone()) else {
            return Vec::new();
        };
        backups::list_backups(&path)
            .into_iter()
            .map(|b| BackupInfo {
                path: b.path.to_string_lossy().into_owned(),
                stamp: backups::stamp_shown(&b.stamp),
                size: backups::size_shown(b.size),
                pack: b.pack,
            })
            .collect()
    }

    /// Opens `backup` (a copy of a session file as it was, or a one-file
    /// session's session part with its audio gathered from the pack and
    /// the media store) as a new session that has never been saved. The
    /// session it came from is set aside; its file is never written.
    /// `notice` carries the backup's time (UTC, as shown).
    pub(crate) fn sess_restore_backup(&mut self, backup: &str) -> Result<SessionSummary, String> {
        let backup = PathBuf::from(backup);
        let is_pack = backup.extension().is_some_and(|e| e.eq_ignore_ascii_case(backups::PACK_BACKUP_EXT));
        // Relative media paths count from the session's own folder.
        let home = backup.parent().and_then(Path::parent).unwrap_or(Path::new(".")).to_path_buf();
        let (imported, missing_audio) = if is_pack {
            let stamp =
                std::time::SystemTime::now().duration_since(std::time::UNIX_EPOCH).map_or(0, |d| d.as_nanos());
            let into = self
                .media_prefs
                .cache
                .clone()
                .unwrap_or_else(std::env::temp_dir)
                .join(format!("restored-{stamp:x}"));
            let (text, missing) = backups::unpack_pack_backup(&backup, &into)?;
            (af2_interop::audfrm::import(&text, &into)?, missing)
        } else {
            let text = std::fs::read_to_string(&backup)
                .map_err(|e| format!("Could not read {}: {e}", backup.display()))?;
            (af2_interop::audfrm::import(&text, &home)?, 0)
        };
        let mut summary = self.open_imported(imported, None);
        if let Some(p) = self.multi.project.as_mut() {
            p.session.name = format!("{} (restored)", p.session.name);
            p.dirty = true;
            summary.name = p.session.name.clone();
        }
        summary.missing_media = summary.missing_media.max(missing_audio as u32);
        summary.notice = backups::backup_stamp_of(&backup).map(|s| backups::stamp_shown(&s)).unwrap_or_default();
        Ok(summary)
    }

    /// A session read from somewhere comes in front, its media linked to
    /// open files (as mt_open_session does): `path` its own file, if any.
    fn open_imported(&mut self, imported: af2_interop::Imported, path: Option<PathBuf>) -> SessionSummary {
        let mut notices = imported.notices.clone();
        let mut media_docs = HashMap::new();
        let mut missing = 0u32;
        for m in &imported.session.media {
            let Some(mp) = m.path.clone() else {
                missing += 1;
                continue;
            };
            match self.doc_for_path(&mp) {
                Ok(id) => {
                    media_docs.insert(m.id, id);
                }
                Err(e) => {
                    missing += 1;
                    notices.push(format!("{}: {e}", mp.display()));
                }
            }
        }
        let mut project = Project::new(imported.session);
        project.auto_crossfade = self.multi.auto_crossfade;
        project.link_crossfades = self.multi.link_crossfades;
        project.base = imported.base;
        project.path = path;
        let summary = SessionSummary {
            name: project.session.name.clone(),
            tracks: project.session.tracks.len() as u32,
            missing_media: missing,
            notice: notices.join("\n"),
        };
        self.stop();
        self.park_front();
        self.multi.project = Some(project);
        self.multi.media_docs = media_docs;
        self.multitrack = true;
        self.program = None;
        self.refresh_program();
        summary
    }

    // --- Export Session Audio and archives (upstream archive.rs) ------------

    /// The window's choices as last used.
    pub(crate) fn sess_archive_choices(&self) -> ArchiveChoices {
        let (o, a) = archive::load_options();
        choices_of(&o, &a)
    }

    /// Remembers the window's choices.
    pub(crate) fn sess_set_archive_choices(&mut self, c: &ArchiveChoices) {
        let (o, a) = options_of(c);
        archive::save_options(&o, &a);
    }

    /// What the window counts: files, stems, tracks with effects, buses.
    pub(crate) fn sess_archive_counts(&self) -> ArchiveCounts {
        let Some(p) = self.multi.project.as_ref() else {
            return ArchiveCounts { files: 0, tracks: 0, renders: 0, has_buses: false, name: String::new() };
        };
        let s = &p.session;
        let name = p
            .path
            .as_ref()
            .and_then(|p| p.file_stem())
            .map(|s| s.to_string_lossy().to_string())
            .unwrap_or_else(|| s.name.clone());
        ArchiveCounts {
            files: s.media.len() as u32,
            tracks: archive::stem_targets(s).len() as u32,
            renders: archive::commit_targets(s).len() as u32,
            has_buses: s.tracks.iter().any(|t| t.kind == TrackKind::Bus),
            name: af2_io::export::safe_file_name(&name),
        }
    }

    /// Starts exporting the session's audio into `folder` (upstream's
    /// start_audio).
    pub(crate) fn sess_export_audio_start(&mut self, c: &ArchiveChoices, folder: &str) -> Result<(), String> {
        if FILES.with(|f| f.borrow().jobs[AUDIO].is_some()) {
            return Err("An export of the session's audio is still running.".into());
        }
        let session = self.session_now().ok_or("No session is open.")?;
        let (_, a) = options_of(c);
        let folder = PathBuf::from(folder);
        let media = self.session_media();
        let mut plan = archive::plan_audio(&session, &|m| media.get(&m).cloned(), &a, &folder)?;
        let total = archive::audio_work(&plan);
        // Each file is written under a staging name beside it, and all are
        // renamed into place once all are written.
        let staged = archive::stage_audio(&mut plan, &jobs::staging_path);
        let f = folder.clone();
        let name = folder.file_name().map(|n| n.to_string_lossy().into_owned()).unwrap_or_default();
        let job = jobs::spawn(format!("Exporting the session's audio to {name}"), Class::Heavy, move |ctx| {
            af2_engine::denormal::flush_to_zero();
            let mut guard = Staged(
                staged
                    .iter()
                    .flat_map(|(st, _, stem)| {
                        if *stem {
                            STEM_EXTS.iter().map(|e| st.with_extension(e)).collect()
                        } else {
                            vec![st.clone()]
                        }
                    })
                    .collect(),
            );
            // Errors name the files, not their staging names.
            let named = |mut e: String| {
                for (st, to, stem) in &staged {
                    for (x, y) in STEM_EXTS.iter().filter(|_| *stem).map(|x| (st.with_extension(x), to.with_extension(x))) {
                        e = e.replace(&x.display().to_string(), &y.display().to_string());
                    }
                    e = e.replace(&st.display().to_string(), &to.display().to_string());
                }
                e
            };
            let s = counted(ctx, total, |d| archive::build_audio(plan, d, ctx.cancel_flag())).map_err(named)?;
            ctx.check()?;
            for (st, to, stem) in &staged {
                let pairs: Vec<(PathBuf, PathBuf)> = if *stem {
                    STEM_EXTS.iter().map(|e| (st.with_extension(e), to.with_extension(e))).collect()
                } else {
                    vec![(st.clone(), to.clone())]
                };
                for (from, to) in pairs.into_iter().filter(|(from, _)| from.is_file()) {
                    std::fs::rename(&from, &to).map_err(|e| format!("Could not replace {}: {e}", to.display()))?;
                }
            }
            guard.0.clear();
            let mut parts = Vec::new();
            if s.files > 0 {
                parts.push(count(s.files, "file", "files"));
            }
            if s.dry > 0 {
                parts.push(count(s.dry, "stem without effects", "stems without effects"));
            }
            if s.wet > 0 {
                parts.push(count(s.wet, "stem with effects", "stems with effects"));
            }
            let what = if parts.is_empty() { "nothing".to_string() } else { parts.join(", ") };
            Ok(format!("Exported {what} to {}", f.display()))
        });
        let job = Job { job, label: folder.to_string_lossy().into_owned() };
        FILES.with(|f| f.borrow_mut().jobs[AUDIO] = Some(job));
        Ok(())
    }

    /// Starts writing an archive of the session to `out` (upstream's
    /// archive::start).
    pub(crate) fn sess_archive_start(&mut self, c: &ArchiveChoices, out: &str) -> Result<(), String> {
        if FILES.with(|f| f.borrow().jobs[ARCHIVE].is_some()) {
            return Err("An export is still running.".into());
        }
        let session = self.session_now().ok_or("No session is open.")?;
        let base = self.multi.project.as_ref().and_then(|p| p.base.clone());
        let (o, _) = options_of(c);
        let out = PathBuf::from(out);
        let media = self.session_media();
        let plan = archive::plan_archive(session, base, &|m| media.get(&m).cloned(), o, out.clone())?;
        let total = plan.total();
        let o2 = out.clone();
        let name = out.file_name().map(|n| n.to_string_lossy().into_owned()).unwrap_or_default();
        let label = format!("Archiving {name}");
        let job = jobs::spawn(label.clone(), Class::Heavy, move |ctx| {
            af2_engine::denormal::flush_to_zero();
            // The archive is written as `.audarc-part` (from parts in
            // `.audarc-parts`) and renamed into place when whole; this
            // takes those away if the job stops on the way (a panic too).
            let guard = Staged(vec![o2.with_extension("audarc-part"), o2.with_extension("audarc-parts")]);
            let r = counted(ctx, total, |d| archive::build_archive(plan, d, ctx.cancel_flag())).map(|s| archived_note(&o2, &s));
            drop(guard);
            r
        });
        let job = Job { job, label };
        FILES.with(|f| f.borrow_mut().jobs[ARCHIVE] = Some(job));
        Ok(())
    }

    /// A job's progress (0 the export of the session's audio, 1 an
    /// archive); `finished` once, when it ends.
    pub(crate) fn sess_job_poll(&mut self, kind: u8) -> JobState {
        let k = (kind as usize).min(1);
        FILES.with(|f| {
            let mut f = f.borrow_mut();
            let Some(job) = f.jobs[k].as_mut() else {
                return JobState::default();
            };
            let fraction = job.job.fraction().clamp(0.0, 1.0);
            let label = job.label.clone();
            let Some(r) = job.job.try_take() else {
                return JobState { running: true, fraction, label, ..Default::default() };
            };
            f.jobs[k] = None;
            let (ok, cancelled, message) = match r {
                Ok(m) => (true, false, m),
                Err(e) => (false, e == jobs::CANCELLED, e),
            };
            JobState { running: false, fraction: 1.0, finished: true, ok, cancelled, message, label }
        })
    }

    pub(crate) fn sess_job_cancel(&mut self, kind: u8) {
        FILES.with(|f| {
            if let Some(j) = &f.borrow().jobs[(kind as usize).min(1)] {
                j.job.cancel();
            }
        });
    }

    /// Unpacks an archive beside it (or in the data folder) and gives the
    /// session file to open. (On the interface thread still: the open path
    /// that calls it wants the session file back at once.)
    pub(crate) fn sess_archive_unpack(&self, path: &str) -> Result<String, String> {
        archive::unpack(Path::new(path)).map(|p| p.to_string_lossy().into_owned())
    }

    // --- The .otio copy (upstream session_save.rs) ---------------------------

    /// Writes a copy of the session for video editors (OpenTimelineIO) at
    /// `path`, markers in it or not. OTIO points at audio files and has no
    /// notes, so clips whose audio has no file yet are written as WAV
    /// files and each MIDI track is rendered with its instrument and
    /// effects, into a folder named after the .otio beside it.
    // --- menus: upstream export::export_sesx.
    pub(crate) fn sess_export_sesx(&mut self, path: &str) -> Result<String, String> {
        let s = self.session_now().ok_or("No session is open.")?;
        let r = af2_interop::sesx_out::export(&s, &PathBuf::from(path))?;
        Ok(r.notice().unwrap_or_default())
    }
    // --- end menus

    pub(crate) fn sess_export_otio(&mut self, path: &str, markers: bool) -> Result<OtioCounts, String> {
        let path = PathBuf::from(path);
        let mut s = self.session_now().ok_or("No session is open.")?;
        if !markers {
            s.markers.clear();
        }
        let media = self.session_media();
        let s = otio_session(s, &path, &|m| media.get(&m).cloned())?;
        let r = af2_interop::otio::export(&s, &path)?;
        Ok(OtioCounts {
            tracks_left_out: r.tracks_left_out as u32,
            clips_without_files: r.clips_without_files as u32,
            clips_on_extra_tracks: r.clips_on_extra_tracks as u32,
        })
    }

    // --- Session clips (upstream linked.rs) ----------------------------------

    /// Whether a path is a session file (a session clip when dropped).
    pub(crate) fn sess_is_session_file(&self, path: &str) -> bool {
        let p = Path::new(path);
        p.is_file() && linked::is_session_file(p)
    }

    /// Where this session's session clips are written.
    fn linked_folder(&self) -> PathBuf {
        match self.multi.project.as_ref().and_then(|p| p.path.as_ref()).and_then(|p| p.parent()) {
            Some(d) => d.join(linked::LINKED_FOLDER),
            None => af2_upstream_app::state::data_dir().join("linked"),
        }
    }

    /// Starts rendering `session` (from its file, or `open`: a session open
    /// here with its audio, as it is) for `then`. Returns the toast.
    fn linked_spawn(
        &mut self,
        session: PathBuf,
        then: Then,
        open: Option<(Session, HashMap<MediaId, Arc<AudioBuffer>>)>,
    ) -> String {
        if FILES.with(|f| f.borrow().linked.iter().any(|j| linked::same_file(&j.session, &session))) {
            return String::new();
        }
        let file = linked::mix_file(&self.linked_folder(), &session);
        let path = session.clone();
        let name = linked::session_name(&session);
        // A heavy task: several session clips rendering take turns. The mix
        // file is written beside its place and renamed in when whole.
        let job = jobs::spawn(format!("Rendering {name}"), Class::Heavy, move |ctx| {
            af2_engine::denormal::flush_to_zero();
            let mut mix = jobs::write_atomically(&file, |tmp| {
                let m = linked::render_mix(&path, open, tmp.to_path_buf())?;
                ctx.check()?;
                Ok(m)
            })?;
            mix.file = file;
            Ok(mix)
        });
        let text = format!("Rendering {name}...");
        FILES.with(|f| f.borrow_mut().linked.push(LinkedJob { session, then, job }));
        text
    }

    /// Multitrack > Insert Session as Clip, or a session dropped on a
    /// track: `path`'s mix goes on `track` (0: a new track) at `at`.
    /// Returns the toast.
    pub(crate) fn sess_linked_insert(&mut self, path: &str, track: u64, at: f64) -> Result<String, String> {
        let path = PathBuf::from(path);
        if !path.is_file() {
            return Err(format!("{} could not be found.", path.display()));
        }
        let p = self.multi.project.as_ref().ok_or("No session is open.")?;
        if p.path.as_deref().is_some_and(|x| linked::same_file(x, &path)) {
            return Err("A session can't hold its own mix. Bring the other session to the front, then put this one in it.".into());
        }
        let track = Some(track)
            .filter(|t| p.session.tracks.iter().any(|x| x.id == *t && x.kind == TrackKind::Audio));
        // Open here (set aside): its mix as it is, unsaved edits included.
        let open = self.open_elsewhere(&path);
        Ok(self.linked_spawn(path, Then::Place { track, at: at.max(0.0) }, open))
    }

    /// A session set aside here with that file: its session and audio.
    fn open_elsewhere(&self, path: &Path) -> Option<(Session, HashMap<MediaId, Arc<AudioBuffer>>)> {
        let k = self.multi.parked.iter().find(|k| k.project.path.as_deref().is_some_and(|x| linked::same_file(x, path)))?;
        let bufs = k
            .media_docs
            .iter()
            .filter_map(|(m, d)| self.docs.iter().find(|x| x.id == *d).map(|x| (*m, x.buf().clone())))
            .collect();
        Some((k.project.session.clone(), bufs))
    }

    fn clip_media(&self, clip: u64) -> Option<MediaId> {
        let s = &self.multi.project.as_ref()?.session;
        let (ti, ci) = s.find_clip(clip as ClipId)?;
        Some(s.tracks[ti].clips[ci].media)
    }

    /// The session a session clip stands in for ("" for other clips).
    pub(crate) fn sess_clip_session(&self, clip: u64) -> String {
        let Some(m) = self.clip_media(clip) else { return String::new() };
        self.multi
            .project
            .as_ref()
            .and_then(|p| p.session.linked.get(&m))
            .map(|l| l.path.to_string_lossy().into_owned())
            .unwrap_or_default()
    }

    /// Renders a session clip's session again now: as it is when it's open
    /// here (unsaved edits included), else from its file.
    pub(crate) fn sess_linked_render_again(&mut self, clip: u64) -> Result<String, String> {
        let m = self.clip_media(clip).ok_or("No such clip.")?;
        let p = self
            .multi
            .project
            .as_ref()
            .and_then(|p| p.session.linked.get(&m))
            .map(|l| l.path.clone())
            .ok_or("Not a session clip.")?;
        let open = self.open_elsewhere(&p);
        if open.is_none() && !p.is_file() {
            return Err(format!("{} could not be found; the clip keeps its last mix.", p.display()));
        }
        Ok(self.linked_spawn(p, Then::Update(m), open))
    }

    /// Session clips whose session was saved since: rendered again (when
    /// the session comes in front or the window comes back into focus).
    /// Returns what to tell.
    pub(crate) fn sess_linked_check(&mut self) -> Vec<String> {
        let Some(p) = self.multi.project.as_ref() else { return Vec::new() };
        let stale: Vec<(MediaId, PathBuf)> = p
            .session
            .linked
            .iter()
            .filter_map(|(m, l)| match linked::stamp(&l.path) {
                Some(now) => (now != l.stamp).then(|| (*m, l.path.clone())),
                None => None,
            })
            .collect();
        let missing: Vec<PathBuf> = p
            .session
            .linked
            .values()
            .filter(|l| !l.path.is_file())
            .map(|l| l.path.clone())
            .filter(|x| !FILES.with(|f| f.borrow().told_missing.contains(x)))
            .collect();
        let mut out = Vec::new();
        for x in missing {
            out.push(format!("{} could not be found; its clip keeps the last mix.", x.display()));
            FILES.with(|f| f.borrow_mut().told_missing.insert(x));
        }
        for (m, x) in stale {
            let t = self.linked_spawn(x, Then::Update(m), None);
            if !t.is_empty() {
                out.push(t);
            }
        }
        out
    }

    /// Takes in finished session-clip renders.
    pub(crate) fn sess_linked_poll(&mut self) -> LinkedPoll {
        let mut poll = LinkedPoll::default();
        let finished: Vec<(LinkedJob, Result<linked::Mix, String>)> = FILES.with(|f| {
            let mut f = f.borrow_mut();
            let mut out = Vec::new();
            let mut i = 0;
            while i < f.linked.len() {
                let Some(r) = f.linked[i].job.try_take() else {
                    i += 1;
                    continue;
                };
                out.push((f.linked.remove(i), r));
            }
            out
        });
        for (job, r) in finished {
            match r {
                Ok(mix) => self.linked_finish(job, mix, &mut poll),
                Err(e) if e == jobs::CANCELLED => {}
                Err(e) => poll.errors.push(format!("Could not render {}: {e}", job.session.display())),
            }
        }
        poll.busy = FILES.with(|f| !f.borrow().linked.is_empty());
        poll
    }

    fn linked_finish(&mut self, job: LinkedJob, r: linked::Mix, poll: &mut LinkedPoll) {
        poll.toasts.extend(r.notes.iter().cloned());
        let link = LinkedSession { path: job.session.clone(), stamp: r.stamp.clone() };
        let len = r.buf.frames() as f64 / r.buf.rate.max(1) as f64;
        let (rate, channels) = (r.buf.rate, r.buf.num_channels() as u16);
        // The mix file is open as a file of its own (one per session clip).
        let doc_id = match self.docs.iter_mut().find(|d| d.path.as_deref() == Some(r.file.as_path())) {
            Some(d) => {
                d.set_buffer("Update Linked Session", r.buf);
                d.dirty = false;
                d.id
            }
            None => {
                let mut d = af2_appcore::Doc::new(Some(r.file.clone()), r.buf);
                d.name = r.name.clone();
                let id = d.id;
                self.docs.push(d);
                if self.current.is_none() {
                    self.current = Some(self.docs.len() - 1);
                }
                id
            }
        };
        let Some(p) = self.multi.project.as_mut() else { return };
        match job.then {
            Then::Place { track, at } => {
                let before = p.session.clone();
                let track = match track {
                    Some(t) => t,
                    None => {
                        let t = p.session.add_track_of(TrackKind::Audio);
                        if let Some(tr) = p.session.track_mut(t) {
                            tr.name = r.name.clone();
                        }
                        t
                    }
                };
                let m = p.media_for(&r.name, Some(r.file.clone()), len, rate, channels);
                p.session.linked.insert(m, link);
                if let Some(c) = p.session.add_clip(track, m, at) {
                    if let Some((ti, ci)) = p.session.find_clip(c) {
                        p.session.tracks[ti].clips[ci].name = r.name.clone();
                    }
                    p.select(Some(c));
                }
                p.commit("Insert Session as Clip", before);
                self.multi.media_docs.insert(m, doc_id);
                poll.toasts.push(format!("{} is in as a session clip", r.name));
                // The Multitrack comes forward (upstream: mode = Multitrack);
                // an update leaves the editor in front as it is.
                self.set_multitrack(true);
            }
            Then::Update(m) => {
                if !p.session.linked.contains_key(&m) {
                    return;
                }
                let before = p.session.clone();
                let old = p.session.media(m).map_or(len, |x| x.duration);
                if let Some(item) = p.session.media.iter_mut().find(|x| x.id == m) {
                    item.duration = len;
                    item.rate = rate;
                    item.channels = channels;
                }
                linked::follow(&mut p.session, m, old, len);
                p.session.linked.insert(m, link);
                p.commit("Update Linked Session", before);
                self.multi.media_docs.insert(m, doc_id);
                poll.toasts.push(format!("{} updated", r.name));
            }
        }
        poll.changed = true;
        self.mt_edited(true);
    }

    // --- New Multitrack Session (upstream new_dialogs.rs) --------------------

    /// The sample rates the dialog offers.
    pub(crate) fn sess_sample_rates(&self) -> Vec<u32> {
        af2_upstream_app::new_dialogs::SAMPLE_RATES.to_vec()
    }

    /// The Mix choices: "2.0" (stereo) and the 3D Space layouts.
    pub(crate) fn sess_mix_layouts(&self) -> Vec<String> {
        af2_core::space::SpaceLayout::ALL.iter().map(|l| l.label().to_string()).collect()
    }

    /// Where session templates go (upstream's templates_dir), made if
    /// it isn't there yet.
    pub(crate) fn sess_templates_dir(&self) -> String {
        let dir = templates_dir();
        let _ = std::fs::create_dir_all(&dir);
        dir.to_string_lossy().into_owned()
    }

    /// Session templates (`<data>/templates/*.audfrm`), by name.
    pub(crate) fn sess_templates(&self) -> Vec<String> {
        let dir = templates_dir();
        let mut v: Vec<String> = std::fs::read_dir(dir)
            .into_iter()
            .flatten()
            .flatten()
            .map(|e| e.path())
            .filter(|p| p.extension().and_then(|x| x.to_str()) == Some("audfrm"))
            .map(|p| p.to_string_lossy().into_owned())
            .collect();
        v.sort_by_key(|p| p.to_lowercase());
        v
    }

    /// File > Save as Session Template (upstream's save_template): the
    /// session as it is (tracks, levels, clips, markers) written as an
    /// .audfrm at `path`, upstream's format, so templates go both ways.
    /// The session itself is not changed (its file, base and saved state
    /// stay). Returns the toast.
    pub(crate) fn sess_save_template(&mut self, path: &str) -> Result<String, String> {
        let path = Path::new(path);
        let pr = self.multi.project.as_ref().ok_or("No session is open.")?;
        let mut s = pr.session.clone();
        let base = pr.base.clone();
        // Media paths as they are now (a file saved under a new name since).
        for m in &mut s.media {
            if let Some(p) = self.media_path(m.id) {
                m.path = Some(p);
            }
        }
        if let Some(dir) = path.parent() {
            let _ = std::fs::create_dir_all(dir);
        }
        // (audfrm::save writes beside the file and renames it into place.)
        af2_interop::audfrm::save(&mut s, base.as_ref(), path)?;
        Ok(format!(
            "Saved the template {}",
            path.file_stem().unwrap_or_default().to_string_lossy()
        ))
    }

    /// A name for a folder (upstream's clean_name).
    pub(crate) fn sess_folder_name(&self, name: &str) -> String {
        af2_upstream_app::new_dialogs::session_folder_name(name)
    }

    /// Makes the session (from `template`, or blank) with the dialog's
    /// choices, then its folder and file on disk right away, as upstream
    /// does, so recordings and imports land beside it. Returns the file
    /// to save to (the caller saves, as a one-file session or not); an
    /// error when the folder can't be made (the session stays, unsaved).
    #[allow(clippy::too_many_arguments)] // the dialog's choices, as the bridge passes them
    pub(crate) fn sess_new_session(
        &mut self,
        name: &str,
        folder: &str,
        from_template: &str,
        rate: u32,
        bits: u16,
        mix: &str,
        ext: &str,
    ) -> Result<String, String> {
        let name = af2_upstream_app::new_dialogs::session_folder_name(name);
        let made = if from_template.is_empty() { None } else { Some(af2_interop::import(Path::new(from_template))?) };
        match made {
            None => self.mt_new_session(rate),
            Some(mut i) => {
                // A session of its own: a new id, and where it came from.
                i.base = i.base.map(|mut b| {
                    if let Some(o) = b.as_object_mut() {
                        let from = o.remove("id").unwrap_or(serde_json::Value::Null);
                        o.remove("created");
                        o.insert("template_id".into(), from);
                    }
                    b
                });
                self.open_imported(i, None);
            }
        }
        let p = self.multi.project.as_mut().ok_or("No session is open.")?;
        p.session.name = name.clone();
        p.session.rate = rate;
        p.session.bit_depth = bits;
        p.session.space = af2_core::space::SpaceLayout::ALL
            .into_iter()
            .find(|l| l.label() == mix && *l != af2_core::space::SpaceLayout::Stereo20);
        p.changed();
        self.mt_edited(true);
        let dir = Path::new(folder).join(&name);
        std::fs::create_dir_all(&dir).map_err(|e| {
            format!(
                "Could not make the session folder {}: {e}. The session is open but not saved yet.",
                dir.display()
            )
        })?;
        Ok(dir.join(format!("{name}.{ext}")).to_string_lossy().into_owned())
    }
}

/// Where session templates are (upstream's templates_dir).
fn templates_dir() -> PathBuf {
    af2_upstream_app::state::data_dir().join("templates")
}

/// The session as the .otio copy holds it (upstream's otio_session, its
/// State given as the session and its audio).
fn otio_session(
    mut s: Session,
    path: &Path,
    get: &dyn Fn(MediaId) -> Option<Arc<AudioBuffer>>,
) -> Result<Session, String> {
    let stem = path.file_stem().map(|x| x.to_string_lossy().to_string()).unwrap_or_else(|| "Session".into());
    let dir = path.parent().unwrap_or(Path::new(".")).join(af2_io::export::safe_file_name(&format!("{stem} Audio")));
    let mut used_names = HashSet::new();
    let mut write = |name: &str, buf: &AudioBuffer| -> Result<PathBuf, String> {
        std::fs::create_dir_all(&dir).map_err(|e| format!("Could not make {}: {e}", dir.display()))?;
        let base = af2_io::export::safe_file_name(name);
        let base = if base.trim().is_empty() { "Audio".to_string() } else { base };
        let mut file = format!("{base}.wav");
        let mut k = 2;
        while !used_names.insert(file.to_lowercase()) {
            file = format!("{base} {k}.wav");
            k += 1;
        }
        let p = dir.join(file);
        af2_io::write_wav(&p, buf, af2_io::WavFormat::Float32)?;
        Ok(p)
    };
    // Clips on audio tracks whose audio has no file yet.
    let used: HashSet<MediaId> = s.tracks.iter().flat_map(|t| t.clips.iter().map(|c| c.media)).collect();
    for m in &mut s.media {
        if !used.contains(&m.id) || m.path.as_ref().is_some_and(|p| p.is_file()) {
            continue;
        }
        if let Some(buf) = get(m.id) {
            m.path = Some(write(&m.name, &buf)?);
        }
    }
    // MIDI tracks: rendered to audio.
    let midi: Vec<TrackId> =
        s.tracks.iter().filter(|t| t.kind == TrackKind::Midi && !t.midi.is_empty()).map(|t| t.id).collect();
    let src = s.clone();
    for id in midi {
        let Some((start, buf)) = archive::render_alone(&src, id, get) else {
            continue;
        };
        let name = src.tracks.iter().find(|t| t.id == id).map(|t| t.name.clone()).unwrap_or_default();
        let file = write(&name, &buf)?;
        let mid = s.alloc_id();
        s.media.push(af2_core::session::MediaItem {
            id: mid,
            name: name.clone(),
            path: Some(file),
            duration: buf.frames() as f64 / buf.rate as f64,
            rate: buf.rate,
            channels: buf.num_channels() as u16,
            ext_id: None,
        });
        if let Some(t) = s.track_mut(id) {
            t.kind = TrackKind::Audio;
            t.midi.clear();
            t.clips.clear();
            // The render has the instrument and effects in it already.
            t.chain.clear();
        }
        if let Some(c) = s.add_clip(id, mid, start) {
            if let Some((ti, ci)) = s.find_clip(c) {
                let cl = &mut s.tracks[ti].clips[ci];
                cl.length = buf.frames() as f64 / buf.rate as f64;
                cl.fade_in = 0.0;
                cl.fade_out = 0.0;
            }
        }
    }
    Ok(s)
}

// --- p2-sess: a set-aside session dragged out of the Files panel, where a
// drop lands, and the open file's tags for the Inspector's File Info.

impl Editor {
    /// A session set aside (`i` among the open sessions as
    /// mt_session_title counts them, the one in front 0) let go of on the
    /// Multitrack: its mix as it is here, unsaved edits included, on
    /// `track` (0, or not an audio track: a new one) at `at`. Returns the
    /// toast. (upstream linked.rs insert_parked)
    pub(crate) fn sess_linked_insert_parked(&mut self, i: u32, track: u64, at: f64) -> Result<String, String> {
        let front = self.multi.project.as_ref().ok_or("No session is open.")?;
        let parked = (i as usize).checked_sub(1).and_then(|k| self.multi.parked.get(k)).ok_or("No such session.")?;
        let path = parked
            .project
            .path
            .clone()
            .ok_or("Save that session first: a session clip follows its session's file.")?;
        let track = Some(track)
            .filter(|t| front.session.tracks.iter().any(|x| x.id == *t && x.kind == TrackKind::Audio));
        let session = parked.project.session.clone();
        let bufs = parked
            .media_docs
            .iter()
            .filter_map(|(m, d)| self.docs.iter().find(|x| x.id == *d).map(|x| (*m, x.buf().clone())))
            .collect();
        Ok(self.linked_spawn(path, Then::Place { track, at: at.max(0.0) }, Some((session, bufs))))
    }

    /// Where something let go of on the lanes at `t` lands (upstream
    /// multitrack.rs file_drop's land): snapped as a dragged edge is, to
    /// the markers, the playhead and clip edges when `objects`, else to
    /// ruler marks `step` apart, within `tol` seconds; then onto the
    /// session start when within three times ruler::EDGE_PX of it at
    /// `px_per_sec` (sessions.rs snap_drop_start).
    pub(crate) fn mt_drop_time(&self, t: f64, tol: f64, step: f64, objects: bool, px_per_sec: f64) -> f64 {
        let t = t.max(0.0);
        let t = match self.multi.project.as_ref() {
            Some(p) => {
                let mut edges: Vec<f64> = p.session.markers.iter().map(|m| m.time).collect();
                edges.push(p.cursor());
                for tr in &p.session.tracks {
                    for c in &tr.clips {
                        edges.push(c.start);
                        edges.push(c.end());
                    }
                }
                let snap = af2_appcore::Snap { tol: tol.max(0.0), ruler_step: (step > 0.0).then_some(step), objects };
                Project::snap_time(t, &edges, snap).unwrap_or(t).max(0.0)
            }
            None => t,
        };
        // Upstream's ruler::EDGE_PX, 6 px.
        if t * px_per_sec <= 3.0 * 6.0 {
            0.0
        } else {
            t
        }
    }
}

/// The tags of the file at `path` (label and value in turn, empty fields
/// left out) and how many cues, ranges and chapters it holds: the
/// Inspector's File Info (upstream inspector.rs file_info, over
/// af2_io::meta). `rate` is the decoded rate, for files whose header has
/// none.
pub fn file_info(path: &str, rate: u32) -> crate::ffi::FileInfoRows {
    use af2_io::meta::MarkerKind;
    let mut out = crate::ffi::FileInfoRows::default();
    if path.is_empty() {
        return out;
    }
    let info = af2_io::meta::read_info(Path::new(path), rate);
    for (k, v) in info.tags.rows() {
        out.rows.push(k);
        out.rows.push(v);
    }
    let n = |k| info.markers.iter().filter(|m| m.kind == k).count() as u32;
    out.cues = n(MarkerKind::Cue);
    out.ranges = n(MarkerKind::Range);
    out.chapters = n(MarkerKind::Chapter);
    out
}
// --- end p2-sess

#[cfg(test)]
mod tests {
    use super::*;

    fn tone(rate: u32, secs: f64) -> AudioBuffer {
        let n = (rate as f64 * secs) as usize;
        let mut b = AudioBuffer::new(rate, 2, n);
        for ch in &mut b.channels {
            for (i, x) in ch.iter_mut().enumerate() {
                *x = 0.25 * (i as f32 * 440.0 * std::f32::consts::TAU / rate as f32).sin();
            }
        }
        b
    }

    fn dir(name: &str) -> PathBuf {
        let d = std::env::temp_dir().join(format!("af2qt-sessfiles-{name}-{}", std::process::id()));
        let _ = std::fs::remove_dir_all(&d);
        std::fs::create_dir_all(&d).unwrap();
        d
    }

    /// A saved session with one clip of a tone file.
    fn saved_session(e: &mut Editor, d: &Path, name: &str) -> PathBuf {
        let wav = d.join(format!("{name} tone.wav"));
        af2_io::write_wav(&wav, &tone(48_000, 1.0), af2_io::WavFormat::Float32).unwrap();
        e.set_multitrack(true);
        e.mt_new_session(48_000);
        e.load(wav.to_str().unwrap()).unwrap();
        let doc = (e.docs.len() - 1) as u32;
        assert!(e.mt_add_doc_clip(doc, 0, 0.5));
        let path = d.join(format!("{name}.audfrm"));
        e.mt_save_session(path.to_str().unwrap()).unwrap();
        path
    }

    fn wait<T>(mut f: impl FnMut() -> Option<T>) -> T {
        for _ in 0..600 {
            if let Some(v) = f() {
                return v;
            }
            std::thread::sleep(std::time::Duration::from_millis(50));
        }
        panic!("timed out");
    }

    #[test]
    fn backups_list_and_restore_as_a_new_unsaved_session() {
        let d = dir("restore");
        let mut e = crate::new_editor_for_tests();
        e.autosave_configure(d.join("auto").to_str().unwrap(), false, 5, true, 3);
        let path = saved_session(&mut e, &d, "Show");
        let tracks_then = e.mt_tracks().len(); // what the first save held
        e.mt_add_track(false);
        e.mt_save_session(path.to_str().unwrap()).unwrap();
        let list = e.sess_backups();
        assert_eq!(list.len(), 1, "the first save had nothing to back up");
        assert!(!list[0].pack);
        let sessions = e.mt_session_count();
        let s = e.sess_restore_backup(&list[0].path).unwrap();
        assert!(s.name.ends_with("(restored)"), "{}", s.name);
        assert_eq!(s.missing_media, 0, "relative paths count from the session's folder");
        assert!(!s.notice.is_empty(), "the backup's time");
        assert_eq!(e.mt_session_path(), "", "never saved: the next save asks where");
        assert!(e.mt_dirty());
        assert_eq!(e.mt_tracks().len(), tracks_then);
        assert_eq!(e.mt_session_count(), sessions + 1, "the session it came from is set aside");
        let _ = std::fs::remove_dir_all(&d);
    }

    #[test]
    fn a_one_file_session_backs_up_its_session_part() {
        let d = dir("packbackup");
        let mut e = crate::new_editor_for_tests();
        e.autosave_configure(d.join("auto").to_str().unwrap(), false, 5, true, 3);
        e.media_configure(true, "Audio", d.join("cache").to_str().unwrap());
        saved_session(&mut e, &d, "Pack");
        let pack = d.join("Pack.audpack");
        e.mt_save_session(pack.to_str().unwrap()).unwrap();
        e.mt_add_track(false);
        e.mt_save_session(pack.to_str().unwrap()).unwrap();
        let list = e.sess_backups();
        assert_eq!(list.len(), 1);
        assert!(list[0].pack, "the session part only");
        assert!(list[0].size.ends_with("KB") || list[0].size.ends_with("bytes"), "{}", list[0].size);
        let s = e.sess_restore_backup(&list[0].path).unwrap();
        assert_eq!(s.missing_media, 0, "its audio found again in the pack: {}", s.notice);
        assert_eq!(e.mt_clips().len(), 1);
        let _ = std::fs::remove_dir_all(&d);
    }

    #[test]
    fn archives_write_and_unpack_and_audio_exports() {
        let d = dir("archive");
        let mut e = crate::new_editor_for_tests();
        saved_session(&mut e, &d, "Arc");
        let mut c = e.sess_archive_choices();
        c.media = true;
        c.wet = true;
        c.dry = true;
        let out = d.join("Arc.audarc");
        e.sess_archive_start(&c, out.to_str().unwrap()).unwrap();
        let st = wait(|| Some(e.sess_job_poll(1)).filter(|s| s.finished));
        assert!(st.ok, "{}", st.message);
        assert!(st.message.starts_with("Archived to"), "{}", st.message);
        let opened = e.sess_archive_unpack(out.to_str().unwrap()).unwrap();
        assert!(Path::new(&opened).is_file());
        assert_eq!(e.sess_archive_unpack(out.to_str().unwrap()).unwrap(), opened, "opened again: the same folder");
        let back = af2_interop::import(Path::new(&opened)).unwrap().session;
        assert_eq!(back.tracks.iter().map(|t| t.clips.len()).sum::<usize>(), 1);
        // Export Session Audio: the file, a dry and a wet stem.
        let to = d.join("export");
        e.sess_export_audio_start(&c, to.to_str().unwrap()).unwrap();
        let st = wait(|| Some(e.sess_job_poll(0)).filter(|s| s.finished));
        assert!(st.ok, "{}", st.message);
        assert!(st.message.contains("1 file"), "{}", st.message);
        assert!(to.join(archive::RECORDINGS_DIR).is_dir());
        assert!(to.join(archive::WET_DIR).is_dir());
        let _ = std::fs::remove_dir_all(&d);
    }

    #[test]
    fn session_clips_place_a_mix_and_follow_its_saves() {
        let d = dir("linked");
        let mut e = crate::new_editor_for_tests();
        let inner = saved_session(&mut e, &d, "Inner");
        let host = d.join("Host.audfrm");
        e.mt_new_session(48_000);
        e.mt_save_session(host.to_str().unwrap()).unwrap();
        assert!(e.sess_is_session_file(inner.to_str().unwrap()));
        assert!(e.sess_linked_insert(host.to_str().unwrap(), 0, 0.0).is_err(), "not its own mix");
        let toast = e.sess_linked_insert(inner.to_str().unwrap(), 0, 2.0).unwrap();
        assert!(toast.starts_with("Rendering Inner"), "{toast}");
        let poll = wait(|| Some(e.sess_linked_poll()).filter(|p| p.changed || !p.errors.is_empty()));
        assert!(poll.errors.is_empty(), "{:?}", poll.errors);
        let clips = e.mt_clips();
        assert_eq!(clips.len(), 1);
        assert!((clips[0].start - 2.0).abs() < 1e-9);
        assert!(e.sess_clip_session(clips[0].id).ends_with("Inner.audfrm"));
        assert!(d.join(linked::LINKED_FOLDER).is_dir(), "beside the session");
        assert_eq!(e.mt_undo_label(), "Insert Session as Clip");
        // Rendered again on request: one undo step.
        e.sess_linked_render_again(clips[0].id).unwrap();
        let poll = wait(|| Some(e.sess_linked_poll()).filter(|p| p.changed));
        assert!(poll.toasts.iter().any(|t| t.ends_with("updated")), "{:?}", poll.toasts);
        // (The same mix again changes nothing, so it adds no undo step.)
        let _ = std::fs::remove_dir_all(&d);
    }

    #[test]
    fn a_saved_template_makes_the_same_session_again() {
        let d = dir("template");
        let mut e = crate::new_editor_for_tests();
        let path = saved_session(&mut e, &d, "Band");
        e.mt_add_track(true); // a bus
        let t0 = e.mt_tracks()[0].id;
        assert!(e.mt_rename_track(t0, "Lead Vocal"));
        assert!(e.mt_set_track_color(t0, 0x12_34_56));
        assert!(e.mt_add_marker(0.25, 0));
        let before = e.mt_tracks();
        let dirty = e.mt_dirty();
        // In upstream's place and format, under the name given.
        let dir = PathBuf::from(e.sess_templates_dir());
        assert!(dir.is_dir() && dir.ends_with("templates"));
        let file = dir.join("Band Setup.audfrm");
        let toast = e.sess_save_template(file.to_str().unwrap()).unwrap();
        assert_eq!(toast, "Saved the template Band Setup");
        assert!(e.sess_templates().contains(&file.to_string_lossy().into_owned()), "listed at once");
        assert!(af2_interop::import(&file).is_ok(), "upstream's reader opens it");
        // The session itself is left as it was.
        assert_eq!(e.mt_session_path(), path.to_string_lossy());
        assert_eq!(e.mt_dirty(), dirty);
        // Saved again under the same name: replaced, nothing left beside it.
        e.sess_save_template(file.to_str().unwrap()).unwrap();
        assert_eq!(std::fs::read_dir(&dir).unwrap().count(), e.sess_templates().len());
        // New Session from it: the same tracks, clips and markers, the
        // dialog's rate.
        e.sess_new_session("From Template", d.to_str().unwrap(), file.to_str().unwrap(), 44_100, 24, "2.0", "audfrm")
            .unwrap();
        let after = e.mt_tracks();
        assert_eq!(after.len(), before.len());
        for (a, b) in after.iter().zip(&before) {
            assert_eq!((&a.name, a.kind, a.color), (&b.name, b.kind, b.color));
        }
        assert_eq!(e.mt_clips().len(), 1, "upstream keeps the clips");
        assert_eq!(e.mt_markers().len(), 1);
        assert_eq!(e.mt_rate(), 44_100);
        assert_eq!(e.mt_session_path(), "");
        let _ = std::fs::remove_file(&file);
        let _ = std::fs::remove_dir_all(&d);
    }

    #[test]
    fn an_otio_copy_and_a_new_session_in_its_folder() {
        let d = dir("otio");
        let mut e = crate::new_editor_for_tests();
        saved_session(&mut e, &d, "Cut");
        let otio = d.join("Cut.otio");
        let r = e.sess_export_otio(otio.to_str().unwrap(), true).unwrap();
        assert!(otio.is_file());
        assert_eq!(r.clips_without_files, 0);
        let file = e
            .sess_new_session("My: Show", d.to_str().unwrap(), "", 44_100, 16, "5.1", "audfrm")
            .unwrap();
        assert!(file.ends_with("My_ Show/My_ Show.audfrm"), "{file}");
        assert_eq!(e.mt_rate(), 44_100);
        assert!(e.multi.project.as_ref().unwrap().session.space.is_some());
        assert!(e.sess_mix_layouts().contains(&"2.0".to_string()));
        let _ = std::fs::remove_dir_all(&d);
    }

    // --- p2-sess
    #[test]
    fn a_set_aside_session_goes_in_as_a_session_clip_with_its_unsaved_edits() {
        let d = dir("parked");
        let mut e = crate::new_editor_for_tests();
        saved_session(&mut e, &d, "Aside");
        e.mt_add_track(false); // unsaved: its mix still comes from here
        let host = d.join("Front.audfrm");
        e.park_front();
        e.mt_new_session(48_000);
        e.mt_save_session(host.to_str().unwrap()).unwrap();
        assert_eq!(e.mt_session_count(), 2);
        assert_eq!(e.mt_session_title(1), "Aside");
        assert!(e.sess_linked_insert_parked(0, 0, 0.0).is_err(), "the one in front");
        assert!(e.sess_linked_insert_parked(5, 0, 0.0).is_err());
        let toast = e.sess_linked_insert_parked(1, 0, 1.5).unwrap();
        assert!(toast.starts_with("Rendering Aside"), "{toast}");
        let poll = wait(|| Some(e.sess_linked_poll()).filter(|p| p.changed || !p.errors.is_empty()));
        assert!(poll.errors.is_empty(), "{:?}", poll.errors);
        let clips = e.mt_clips();
        assert_eq!(clips.len(), 1);
        assert!((clips[0].start - 1.5).abs() < 1e-9);
        assert!(e.sess_clip_session(clips[0].id).ends_with("Aside.audfrm"));
        assert_eq!(e.mt_undo_label(), "Insert Session as Clip");
        assert_eq!(e.mt_session_count(), 2, "it stays set aside");
        // Never saved: asked to save it first.
        e.park_front();
        e.mt_new_session(48_000);
        e.mt_switch_session(1);
        assert!(e.sess_linked_insert_parked(1, 0, 0.0).unwrap_err().starts_with("Save that session first"));
        let _ = std::fs::remove_dir_all(&d);
    }

    #[test]
    fn a_drop_snaps_to_edges_marks_and_the_session_start() {
        let d = dir("droptime");
        let mut e = crate::new_editor_for_tests();
        saved_session(&mut e, &d, "Snap"); // a 1 s clip at 0.5
        e.mt_set_cursor(4.0);
        assert!(e.mt_add_marker(3.0, 0));
        let px = 100.0; // pixels a second
        assert_eq!(e.mt_drop_time(1.53, 0.05, 0.0, true, px), 1.5, "a clip's end");
        assert_eq!(e.mt_drop_time(2.97, 0.05, 0.0, true, px), 3.0, "a marker");
        assert_eq!(e.mt_drop_time(3.96, 0.05, 0.0, true, px), 4.0, "the playhead");
        assert_eq!(e.mt_drop_time(2.97, 0.05, 0.0, false, px), 2.97, "edges off");
        assert_eq!(e.mt_drop_time(2.27, 0.05, 0.25, false, px), 2.25, "a ruler mark");
        assert_eq!(e.mt_drop_time(2.37, 0.05, 0.0, true, px), 2.37, "nothing near");
        assert_eq!(e.mt_drop_time(0.15, 0.0, 0.0, false, px), 0.0, "within 18 px of the start");
        assert_eq!(e.mt_drop_time(0.2, 0.0, 0.0, false, px), 0.2);
        let _ = std::fs::remove_dir_all(&d);
    }

    #[test]
    fn file_info_reads_a_wav_files_cues_and_tags() {
        let d = dir("fileinfo");
        let wav = d.join("plain.wav");
        af2_io::write_wav(&wav, &tone(48_000, 0.5), af2_io::WavFormat::Float32).unwrap();
        let i = file_info(wav.to_str().unwrap(), 48_000);
        assert!(i.rows.len().is_multiple_of(2));
        assert_eq!((i.cues, i.ranges, i.chapters), (0, 0, 0));
        assert!(file_info("", 48_000).rows.is_empty());
        assert!(file_info(d.join("none.wav").to_str().unwrap(), 48_000).rows.is_empty());
        let _ = std::fs::remove_dir_all(&d);
    }
    // --- end p2-sess
}
