// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.
// Adapted from AudiForm 2's app/src/state.rs (the session program, live
// mixer moves, media linked to open files) and app/src/sessions.rs
// (opening and saving sessions), © The Audiform2 contributors,
// GPL-3.0-or-later.

//! The Multitrack through the bridge: one session (af2_appcore's
//! Project), its media linked to the files open in the editor (so a file
//! edited in the Waveform editor is heard edited in the session), the
//! mix the engine plays, live mixer moves, and mixdowns.

use std::collections::HashMap;
use std::hash::{Hash, Hasher};
use std::path::{Path, PathBuf};
use std::sync::Arc;

use af2_appcore::{Project, Snap};
use af2_core::session::{fader_gain, MarkerKind};
use af2_core::{AudioBuffer, ClipId, MediaId, Session, TrackId, TrackKind};

use crate::ffi::{ClipInfo, MarkerInfo, SaveReport, SendInfo, SessionSummary, TrackInfo};
use crate::{Editor, ProgramKey};

/// The Multitrack's state in the editor.
pub struct Multi {
    pub project: Option<Project>,
    /// Which open file each media item plays (by document id).
    pub media_docs: HashMap<MediaId, u64>,
    pub clipboard: Option<af2_appcore::ClipBoard>,
    /// The playing mix's track meters, by track index.
    pub meters: Vec<Arc<af2_engine::mix::RackMeter>>,
    /// The next "Untitled Session n".
    pub untitled: usize,
    /// Automation written while playing.
    pub writing: crate::multi2::Writing,
    /// Sessions set aside (the one in front is `project`).
    pub parked: Vec<crate::multi2::Parked>,
    /// Preferences for sessions: overlaps crossfade, crossfade halves bend together.
    pub auto_crossfade: bool,
    pub link_crossfades: bool,
    /// Pre-rendered tracks' renders.
    pub prerender: crate::prerender::Prerender,
    /// Input monitoring's feedback guard and the headers' live states.
    pub live: crate::monitor::Live,
    /// When the playing mix was last rebuilt for an edit (notes being
    /// dragged rebuild it at most every [`DRAG_REBUILD`]).
    pub sent_at: Option<std::time::Instant>,
    /// The session's end as playback last knew it (set when play starts).
    pub play_end: Option<f64>,
    /// The session the Multitrack made for itself on opening (by key),
    /// dropped rather than set aside while nothing is done to it.
    pub blank: Option<u64>,
}

/// How often the playing mix is rebuilt while notes are dragged
/// (upstream's state.rs DRAG_REBUILD).
pub const DRAG_REBUILD: std::time::Duration = std::time::Duration::from_millis(100);

impl Default for Multi {
    fn default() -> Self {
        Multi {
            project: None,
            media_docs: HashMap::new(),
            clipboard: None,
            meters: Vec::new(),
            untitled: 0,
            writing: Default::default(),
            sent_at: None,
            play_end: None,
            blank: None,
            parked: Vec::new(),
            auto_crossfade: true,
            link_crossfades: true,
            prerender: Default::default(),
            live: Default::default(),
        }
    }
}

/// A track's fader and pan (linear, -1..1) and its sends (level, pan, on).
type Strip = (f32, f32, Vec<(f32, f32, bool)>);

fn rgb(c: [u8; 3]) -> u32 {
    (c[0] as u32) << 16 | (c[1] as u32) << 8 | c[2] as u32
}

fn from_rgb(c: u32) -> [u8; 3] {
    [(c >> 16) as u8, (c >> 8) as u8, c as u8]
}

/// The session as the mix hears it, without what live moves carry
/// (faders, pans, mute and solo, send levels) or what plays no part
/// (names, colours, heights, markers): two sessions alike here need no
/// new mix.
fn mix_view(s: &Session) -> Session {
    let mut s = s.clone();
    s.name.clear();
    s.playhead = 0.0;
    s.markers.clear();
    s.master_db = 0.0;
    for t in &mut s.tracks {
        t.height = 0.0;
        t.color = [0; 3];
        t.name.clear();
        t.volume_db = 0.0;
        t.pan = 0.0;
        t.mute = false;
        t.solo = false;
        t.armed = false;
        // Monitoring goes to the engine apart; pre-render plays through
        // the session playback hears (its renders' version is in the key).
        t.monitor = false;
        t.prerender = false;
        for snd in &mut t.sends {
            snd.level_db = 0.0;
            snd.pan = 0.0;
            snd.enabled = true;
        }
    }
    crate::racks::strip_live(&mut s);
    s
}

fn kind_code(k: TrackKind) -> u8 {
    match k {
        TrackKind::Audio => 0,
        TrackKind::Bus => 1,
        TrackKind::Midi => 2,
    }
}

impl Editor {
    fn project(&self) -> Option<&Project> {
        self.multi.project.as_ref()
    }

    fn project_mut(&mut self) -> Option<&mut Project> {
        self.multi.project.as_mut()
    }

    /// The audio a media item plays: the open file linked to it.
    pub(crate) fn media_buffer(&self, m: MediaId) -> Option<Arc<AudioBuffer>> {
        let id = self.multi.media_docs.get(&m)?;
        self.docs.iter().find(|d| d.id == *id).map(|d| d.buf().clone())
    }

    /// What the engine should play in the Multitrack: a fingerprint of
    /// the session's mix and the files it plays.
    pub(crate) fn mix_key(&self) -> ProgramKey {
        let Some(p) = self.project() else {
            return ProgramKey::Empty;
        };
        let mut h = std::collections::hash_map::DefaultHasher::new();
        mix_view(&p.session).to_json().hash(&mut h);
        let mut docs: Vec<(MediaId, u64, u64)> = self
            .multi
            .media_docs
            .iter()
            .map(|(m, d)| (*m, *d, self.docs.iter().find(|x| x.id == *d).map_or(0, |x| x.version())))
            .collect();
        docs.sort();
        docs.hash(&mut h);
        self.multi.prerender.version.hash(&mut h);
        // What a recording silences is part of the mix (see heard_session).
        if let Some((tracks, at)) = self.recording_cut() {
            tracks.hash(&mut h);
            at.to_bits().hash(&mut h);
        }
        ProgramKey::Mix(h.finish())
    }

    /// The session's mix for the engine, at the device's rate.
    pub(crate) fn mix_program(&mut self) -> af2_engine::Program {
        let rate = self.engine.as_ref().map_or(48_000, |e| e.rate);
        self.refresh_media();
        // Pre-rendered tracks play their renders (see `prerender`).
        let session = self.heard_session();
        let p = af2_engine::mix_program(&session, &|m| self.heard_media(m), rate);
        if let af2_engine::Program::Mix(m) = &p {
            self.multi.meters = m.tracks.iter().map(|t| t.meter.clone()).collect();
        }
        p
    }

    /// Media durations follow their files (edited in the Waveform editor).
    pub(crate) fn refresh_media(&mut self) {
        let lens: Vec<(MediaId, f64, u32, u16)> = self
            .multi
            .media_docs
            .iter()
            .filter_map(|(m, d)| {
                let doc = self.docs.iter().find(|x| x.id == *d)?;
                Some((*m, doc.duration(), doc.rate(), doc.channels() as u16))
            })
            .collect();
        if let Some(p) = self.project_mut() {
            for (m, dur, rate, ch) in lens {
                if let Some(item) = p.session.media.iter_mut().find(|x| x.id == m) {
                    item.duration = dur;
                    item.rate = rate;
                    item.channels = ch;
                }
            }
        }
    }

    /// Sends every track's fader, pan, sends and audibility, and the
    /// master, to the playing mix (no rebuild, so nothing restarts).
    pub(crate) fn live_strips(&mut self) {
        if self.program != Some(self.mix_key()) {
            return; // a new mix is coming, built with these settings
        }
        let Some(p) = self.multi.project.as_ref() else { return };
        let s = &p.session;
        let heard = s.heard();
        let strips: Vec<Strip> = s
            .tracks
            .iter()
            .map(|t| {
                let sends = t
                    .sends
                    .iter()
                    .filter(|x| s.track_index(x.bus).is_some())
                    .map(|x| (af2_core::time::db_to_gain(x.level_db.clamp(-96.0, 12.0)), x.pan, x.enabled))
                    .collect();
                (fader_gain(t.volume_db), t.pan, sends)
            })
            .collect();
        let master = af2_core::time::db_to_gain(s.master_db);
        let Some(e) = &mut self.engine else { return };
        for (i, (fader, pan, sends)) in strips.into_iter().enumerate() {
            e.set_strip(i, fader, pan);
            for (k, (level, pan, on)) in sends.into_iter().enumerate() {
                e.set_send(i, k, level, pan, on);
            }
        }
        for (i, a) in heard.into_iter().enumerate() {
            e.set_audible(i, a);
        }
        e.set_master(master);
    }

    /// After a Multitrack edit: the mix follows (rebuilt only when what
    /// it plays changed; mixer moves go live).
    pub(crate) fn mt_edited(&mut self, changed: bool) -> bool {
        if changed && self.multitrack {
            if self.is_playing() {
                let p = self.project();
                // Clips on the move are heard where they were until they
                // are dropped; notes being dragged rebuild the mix a few
                // times a second, not on every move (upstream 2.4/2.5.2).
                if p.is_some_and(|p| p.moving_clips()) {
                    return changed;
                }
                let now = std::time::Instant::now();
                if p.is_some_and(|p| p.dragging_notes())
                    && self.multi.sent_at.is_some_and(|t| now.duration_since(t) < DRAG_REBUILD)
                {
                    return changed;
                }
                self.multi.sent_at = Some(now);
                self.refresh_program();
                self.live_strips();
                self.follow_end();
            } else {
                // Built when playback starts: a drag changes the session
                // on every move.
                self.program = None;
            }
        }
        changed
    }

    /// While playing: the session's end moved, so the stop at its end (or
    /// a loop of the whole session) moves with it (upstream's state.rs
    /// follow_end). A plan change only.
    pub(crate) fn follow_end(&mut self) {
        if self.is_recording() {
            return;
        }
        let len = self.mt_duration();
        let Some(old) = self.multi.play_end.replace(len) else { return };
        if let Some(e) = &mut self.engine {
            e.follow_end(old, len, true);
        }
    }

    // --- Mode and the session -------------------------------------------------------

    pub(crate) fn set_multitrack(&mut self, on: bool) {
        if self.multitrack == on {
            return;
        }
        self.stop();
        self.multitrack = on;
        if on && self.multi.project.is_none() {
            self.mt_new_session(48_000);
            self.multi.blank = self.multi.project.as_ref().map(|p| p.key);
        }
        self.refresh_program();
    }

    pub(crate) fn is_multitrack(&self) -> bool {
        self.multitrack
    }

    pub(crate) fn has_session(&self) -> bool {
        self.multi.project.is_some()
    }

    pub(crate) fn mt_new_session(&mut self, rate: u32) {
        let rate = if rate == 0 { self.engine.as_ref().map_or(48_000, |e| e.rate) } else { rate };
        self.park_front();
        self.multi.untitled += 1;
        let name = format!("Untitled Session {}", self.multi.untitled);
        let mut project = Project::new(Session::new(&name, rate, 4));
        project.auto_crossfade = self.multi.auto_crossfade;
        project.link_crossfades = self.multi.link_crossfades;
        self.multi.project = Some(project);
        self.multi.media_docs.clear();
        self.mt_edited(true);
    }

    /// Opens a session file (`.audfrm`, or another editor's: `.sesx`,
    /// `.aup3`, `.otio`); its media files open alongside.
    pub(crate) fn mt_open_session(&mut self, path: &str) -> Result<SessionSummary, String> {
        let p = PathBuf::from(path);
        // Already open: brought to the front (upstream's find_open).
        let open_here = |x: &Project| x.path.as_deref() == Some(p.as_path());
        if self.multi.project.as_ref().is_some_and(open_here) {
            self.set_multitrack(true);
            return Ok(self.open_summary());
        }
        if let Some(k) = self.multi.parked.iter().position(|x| open_here(&x.project)) {
            let i = k + self.multi.project.is_some() as usize;
            self.mt_switch_session(i as u32);
            self.multitrack = true;
            self.refresh_program();
            return Ok(self.open_summary());
        }
        // A one-file session: unpacked, then read like any session file.
        let pack = af2_appcore::session_pack::is_pack_path(&p);
        let read_from = if pack { self.unpack(&p)? } else { p.clone() };
        let imported = af2_interop::import(&read_from)?;
        let mut notices = imported.notices.clone();
        let mut media_docs = HashMap::new();
        let mut missing = 0u32;
        // --- step2-open: the media files decode side by side first (a few
        // at once), not one after another; what failed is not read again.
        let paths: Vec<PathBuf> = imported.session.media.iter().filter_map(|m| m.path.clone()).collect();
        let failed = self.open_many(&paths);
        // --- end step2-open
        for m in &imported.session.media {
            let Some(mp) = m.path.clone() else {
                missing += 1;
                continue;
            };
            // --- step2-open
            if let Some(e) = failed.get(&mp) {
                missing += 1;
                notices.push(format!("{}: {e}", mp.display()));
                continue;
            }
            // --- end step2-open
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
        let native = p
            .extension()
            .is_some_and(|e| e.eq_ignore_ascii_case("audfrm"))
            || pack;
        project.path = native.then(|| p.clone());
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
        Ok(summary)
    }

    /// What opening says of a session already open.
    fn open_summary(&self) -> SessionSummary {
        let p = self.project();
        SessionSummary {
            name: p.map(|p| p.session.name.clone()).unwrap_or_default(),
            tracks: p.map_or(0, |p| p.session.tracks.len() as u32),
            missing_media: 0,
            notice: String::new(),
        }
    }

    /// The open file for `path`, opened (in the background of the Files
    /// list, not brought to the front) when it is not open yet.
    // --- sessions: pub(crate) for session_files.rs (Restore From Backup)
    pub(crate) fn doc_for_path(&mut self, path: &Path) -> Result<u64, String> {
        if let Some(d) = self.docs.iter().find(|d| d.path.as_deref() == Some(path)) {
            return Ok(d.id);
        }
        let opened = af2_io::open_file(path)?;
        let rate = opened.buf.rate;
        let mut doc = af2_appcore::Doc::new(Some(path.to_path_buf()), opened.buf);
        doc.set_file_markers(crate::extras::file_markers(path, rate, doc.duration()));
        let id = doc.id;
        self.docs.push(doc);
        if self.current.is_none() {
            self.current = Some(self.docs.len() - 1);
        }
        Ok(id)
    }

    /// Saves the session as an `.audfrm` file (Audiform's format, read
    /// back losslessly), media paths relative to it.
    pub(crate) fn mt_save_session(&mut self, path: &str) -> Result<(), String> {
        let p = PathBuf::from(path);
        self.project().ok_or("No session is open.")?;
        let pack = af2_appcore::session_pack::is_pack_path(&p);
        // Plug-ins' settings as their windows left them.
        if let Some(pr) = self.project_mut() {
            crate::plugins::capture_all(&mut pr.session);
        }
        let key = self.project().unwrap().key;
        if pack {
            // --- sessions: a one-file session backs up its session part (save_pack)
            self.save_pack(&p)?;
            let pr = self.project_mut().unwrap();
            pr.mark_saved(p);
            self.forget_autosave(key);
            return Ok(());
        }
        // Audio with no file yet goes into the media folder; audio that
        // came from elsewhere is copied in (when the preference says so).
        let dir = p.parent().map(PathBuf::from).unwrap_or_default();
        self.write_unsaved_media(&dir.join(&self.media_prefs.folder))?;
        self.copy_new_media_on_save(&p);
        let paths: Vec<(MediaId, PathBuf)> = self
            .project()
            .unwrap()
            .session
            .media
            .iter()
            .filter_map(|m| Some((m.id, self.media_path(m.id)?)))
            .collect();
        let pr = self.project_mut().unwrap();
        for (m, path) in paths {
            if let Some(item) = pr.session.media.iter_mut().find(|x| x.id == m) {
                item.path = Some(path);
            }
        }
        if let Some(stem) = p.file_stem() {
            pr.session.name = stem.to_string_lossy().into_owned();
        }
        let mut s = pr.session.clone();
        let base_in = pr.base.clone();
        self.backup_before_save(&p);
        let base = af2_interop::audfrm::save(&mut s, base_in.as_ref(), &p)?;
        let pr = self.project_mut().unwrap();
        pr.session = s;
        pr.base = Some(base);
        pr.mark_saved(p);
        self.forget_autosave(key);
        Ok(())
    }

    /// Where a media item's audio is on disk now: its file's path (the
    /// file may have been saved under a new name since it was placed).
    pub(crate) fn media_path(&self, m: MediaId) -> Option<PathBuf> {
        match self.multi.media_docs.get(&m) {
            Some(id) => self.docs.iter().find(|d| d.id == *id)?.path.clone(),
            None => self.project()?.session.media(m)?.path.clone(),
        }
    }

    pub(crate) fn mt_session_name(&self) -> String {
        self.project().map(|p| p.session.name.clone()).unwrap_or_default()
    }

    pub(crate) fn mt_session_path(&self) -> String {
        self.project()
            .and_then(|p| p.path.as_ref())
            .map(|p| p.to_string_lossy().into_owned())
            .unwrap_or_default()
    }

    pub(crate) fn mt_dirty(&self) -> bool {
        self.project().is_some_and(|p| p.dirty)
    }

    pub(crate) fn mt_version(&self) -> u64 {
        self.project().map_or(0, |p| p.version())
    }

    pub(crate) fn mt_rate(&self) -> u32 {
        self.project().map_or(0, |p| p.session.rate)
    }

    pub(crate) fn mt_duration(&self) -> f64 {
        self.project().map_or(0.0, |p| p.duration())
    }

    /// Whether an open file plays in the session (closing it would
    /// silence its clips).
    pub(crate) fn doc_in_session(&self, index: u32) -> bool {
        let Some(d) = self.docs.get(index as usize) else {
            return false;
        };
        let Some(p) = self.project() else { return false };
        self.multi.media_docs.iter().any(|(m, id)| {
            *id == d.id && p.session.tracks.iter().any(|t| t.clips.iter().any(|c| c.media == *m))
        })
    }

    // --- Drawing data -----------------------------------------------------------------

    pub(crate) fn mt_tracks(&self) -> Vec<TrackInfo> {
        let Some(p) = self.project() else { return Vec::new() };
        let heard = p.session.heard();
        p.session
            .tracks
            .iter()
            .zip(heard)
            .map(|(t, heard)| TrackInfo {
                id: t.id,
                name: t.name.clone(),
                kind: kind_code(t.kind),
                color: rgb(t.color),
                volume_db: t.volume_db,
                pan: t.pan,
                mute: t.mute,
                solo: t.solo,
                heard,
                height: t.height,
                output: t.output.map_or(-1, |o| o as i64),
                sends: t.sends.len() as u32,
                selected: p.selected_track == Some(t.id),
            })
            .collect()
    }

    pub(crate) fn mt_clips(&self) -> Vec<ClipInfo> {
        let Some(p) = self.project() else { return Vec::new() };
        let mut out = Vec::new();
        for (ti, t) in p.session.tracks.iter().enumerate() {
            let unfolded = p.layers.unfolded(&p.session, ti);
            let ls = af2_appcore::layers::layers(&t.clips);
            let n = ls.iter().max().map_or(1, |m| m + 1) as u32;
            for (ci, c) in t.clips.iter().enumerate() {
                let channels = p.session.media(c.media).map_or(0, |m| m.channels as u32);
                out.push(ClipInfo {
                    id: c.id,
                    track: ti as u32,
                    name: c.name.clone(),
                    start: c.start,
                    length: c.length,
                    offset: c.offset,
                    gain_db: c.gain_db,
                    fade_in: c.fade_in,
                    fade_out: c.fade_out,
                    fade_in_skew: c.props.fade_in_skew,
                    fade_out_skew: c.props.fade_out_skew,
                    muted: c.muted,
                    locked: c.props.locked,
                    selected: p.is_selected(c.id),
                    color: rgb(c.props.color.unwrap_or(t.color)),
                    channels,
                    missing: self.media_buffer(c.media).is_none(),
                    midi: false,
                    layer: if unfolded { ls[ci] as u32 } else { 0 },
                    layers: if unfolded { n } else { 0 },
                    covered: !unfolded && af2_appcore::overlap::wholly_covered(&t.clips, ci),
                });
            }
            for c in &t.midi {
                let tempo = &p.session.tempo;
                let start = tempo.secs(c.start);
                out.push(ClipInfo {
                    id: c.id,
                    track: ti as u32,
                    name: c.name.clone(),
                    start,
                    length: c.end_secs(tempo) - start,
                    gain_db: c.gain_db,
                    muted: c.muted,
                    selected: p.is_selected(c.id),
                    color: rgb(t.color),
                    midi: true,
                    ..Default::default()
                });
            }
        }
        out
    }

    // --- step3-mtpaint: clip overviews without a copy of the clip
    /// `columns` (min, max) pairs of a clip's channel `ch` as heard
    /// (gain and fades applied), column `k` covering timeline seconds
    /// `t0 + k * per_col .. t0 + (k + 1) * per_col`; NaN outside the clip.
    pub(crate) fn mt_clip_overview(&self, clip: u64, ch: u32, t0: f64, per_col: f64, columns: u32) -> Vec<f32> {
        let mut out = Vec::with_capacity(columns as usize * 2);
        match self.overview_source(None, clip) {
            Some((c, d)) => overview_into(&mut out, c, d, ch as usize, t0, per_col, columns as usize),
            None => out.resize(columns as usize * 2, f32::NAN),
        }
        out
    }

    /// The same for channels `0..channels` at once, one after another
    /// (`channels * columns` pairs). `track` is the clip's track index (as
    /// in ClipInfo), so the clip is found among that track's clips only.
    pub(crate) fn mt_clip_overviews(
        &self,
        track: u32,
        clip: u64,
        channels: u32,
        t0: f64,
        per_col: f64,
        columns: u32,
    ) -> Vec<f32> {
        let n = channels as usize * columns as usize * 2;
        let mut out = Vec::with_capacity(n);
        match self.overview_source(Some(track as usize), clip) {
            Some((c, d)) => {
                for ch in 0..channels as usize {
                    overview_into(&mut out, c, d, ch, t0, per_col, columns as usize);
                }
            }
            None => out.resize(n, f32::NAN),
        }
        out
    }

    /// A clip (looked for on track `track` first) and the open file it plays.
    fn overview_source(&self, track: Option<usize>, clip: u64) -> Option<(&af2_core::session::Clip, &af2_appcore::Doc)> {
        let p = self.project()?;
        let c = track
            .and_then(|ti| p.session.tracks.get(ti))
            .and_then(|t| t.clips.iter().find(|c| c.id == clip))
            .or_else(|| p.clip(clip))?;
        let id = self.multi.media_docs.get(&c.media)?;
        let d = self.docs.iter().find(|d| d.id == *id)?;
        Some((c, d))
    }
    // --- end step3-mtpaint

    pub(crate) fn mt_track_meters(&self) -> Vec<f32> {
        let Some(p) = self.project() else { return Vec::new() };
        self.multi
            .meters
            .iter()
            .enumerate()
            .flat_map(|(i, m)| {
                let (input, out) = m.take();
                let fader = p.session.tracks.get(i).map_or(1.0, |t| fader_gain(t.volume_db));
                [input, out, out * fader]
            })
            .collect()
    }

    // --- Time, selection ----------------------------------------------------------

    pub(crate) fn mt_cursor(&self) -> f64 {
        self.project().map_or(0.0, |p| p.cursor())
    }

    pub(crate) fn mt_set_cursor(&mut self, t: f64) {
        if let Some(p) = self.project_mut() {
            p.set_cursor(t);
        }
    }

    pub(crate) fn mt_has_selection(&self) -> bool {
        self.project().is_some_and(|p| p.selection().is_some())
    }

    pub(crate) fn mt_selection_start(&self) -> f64 {
        self.project().and_then(|p| p.selection()).map_or(0.0, |s| s.0)
    }

    pub(crate) fn mt_selection_end(&self) -> f64 {
        self.project().and_then(|p| p.selection()).map_or(0.0, |s| s.1)
    }

    pub(crate) fn mt_set_selection(&mut self, a: f64, b: f64) {
        if let Some(p) = self.project_mut() {
            p.set_selection(a, b);
        }
    }

    pub(crate) fn mt_clear_selection(&mut self) {
        if let Some(p) = self.project_mut() {
            p.clear_selection();
        }
    }

    pub(crate) fn mt_clip_at(&self, row: u32, t: f64) -> i64 {
        self.project()
            .and_then(|p| p.clip_at(row as usize, t))
            .map_or(-1, |c| c as i64)
    }

    pub(crate) fn mt_select_clip(&mut self, clip: i64) {
        if let Some(p) = self.project_mut() {
            p.select((clip >= 0).then_some(clip as ClipId));
        }
    }

    pub(crate) fn mt_toggle_clip(&mut self, clip: u64) {
        if let Some(p) = self.project_mut() {
            p.toggle(clip);
        }
    }

    pub(crate) fn mt_selected_clips(&self) -> Vec<u64> {
        self.project().map(|p| p.selected().to_vec()).unwrap_or_default()
    }

    pub(crate) fn mt_select_track(&mut self, track: i64) {
        if let Some(p) = self.project_mut() {
            p.selected_track = (track >= 0).then_some(track as TrackId);
        }
    }

    // --- Gestures -----------------------------------------------------------------

    fn snap(tol: f64, step: f64) -> Snap {
        Snap {
            tol: tol.max(0.0),
            ruler_step: (step > 0.0).then_some(step),
            objects: true,
        }
    }

    pub(crate) fn mt_begin_move(&mut self, clip: u64, t: f64, copy: bool) -> bool {
        self.project_mut().is_some_and(|p| p.begin_move(clip, t, copy))
    }

    pub(crate) fn mt_drag_move(&mut self, t: f64, row: i32, tol: f64, step: f64) {
        if let Some(p) = self.project_mut() {
            p.drag_move(t, (row >= 0).then_some(row as usize), Self::snap(tol, step));
        }
        self.mt_edited(true);
    }

    pub(crate) fn mt_begin_trim(&mut self, clip: u64, left: bool) -> bool {
        self.project_mut().is_some_and(|p| p.begin_trim(clip, left))
    }

    pub(crate) fn mt_drag_trim(&mut self, t: f64, tol: f64, step: f64) {
        if let Some(p) = self.project_mut() {
            p.drag_trim(t, Self::snap(tol, step));
        }
        self.mt_edited(true);
    }

    pub(crate) fn mt_begin_fade(&mut self, clip: u64, fade_in: bool) -> bool {
        self.project_mut().is_some_and(|p| p.begin_fade(clip, fade_in))
    }

    pub(crate) fn mt_drag_fade(&mut self, t: f64, dy: f32) {
        if let Some(p) = self.project_mut() {
            p.drag_fade(t, dy);
        }
        self.mt_edited(true);
    }

    pub(crate) fn mt_begin_gain(&mut self, clip: u64) -> bool {
        self.project_mut().is_some_and(|p| p.begin_gain(clip))
    }

    pub(crate) fn mt_drag_gain(&mut self, px: f32, fine: bool) {
        if let Some(p) = self.project_mut() {
            p.drag_gain(px, fine);
        }
        self.mt_edited(true);
    }

    pub(crate) fn mt_begin_live(&mut self) {
        if let Some(p) = self.project_mut() {
            p.begin_live();
        }
    }

    pub(crate) fn mt_end_drag(&mut self, label: &str) -> bool {
        let changed = self.project_mut().is_some_and(|p| p.end_drag(label));
        self.mt_edited(changed)
    }

    pub(crate) fn mt_cancel_drag(&mut self) {
        if let Some(p) = self.project_mut() {
            p.cancel_drag();
        }
        self.mt_edited(true);
    }

    pub(crate) fn mt_snap_line(&self) -> f64 {
        self.project().and_then(|p| p.snap_line()).unwrap_or(f64::NAN)
    }

    // --- Clip commands ---------------------------------------------------------------

    /// Places the whole of open file `doc` on track row `row` at `start`.
    pub(crate) fn mt_add_doc_clip(&mut self, doc: u32, row: u32, start: f64) -> bool {
        let Some(d) = self.docs.get(doc as usize) else { return false };
        let (name, path, dur, rate, ch, id) =
            (d.name.clone(), d.path.clone(), d.duration(), d.rate(), d.channels() as u16, d.id);
        if dur <= 0.0 {
            return false;
        }
        let Some(p) = self.project_mut() else { return false };
        let before = p.session.clone();
        // A file with no path yet gets its own media, linked by document.
        let existing = self.multi.media_docs.iter().find(|(_, d)| **d == id).map(|(m, _)| *m);
        let p = self.multi.project.as_mut().unwrap();
        let media = match (existing, &path) {
            (Some(m), None) => m,
            _ => p.media_for(&name, path, dur, rate, ch),
        };
        let ok = p.add_clip(before, row as usize, media, start).is_some();
        self.multi.media_docs.insert(media, id);
        self.mt_edited(ok)
    }

    pub(crate) fn mt_split(&mut self, clip: u64, t: f64) -> bool {
        let ok = self.project_mut().is_some_and(|p| p.split(clip, t));
        self.mt_edited(ok)
    }

    pub(crate) fn mt_split_at_cursor(&mut self) -> bool {
        let ok = self.project_mut().is_some_and(|p| p.split_at_cursor());
        self.mt_edited(ok)
    }

    pub(crate) fn mt_delete_clips(&mut self) -> bool {
        let ok = self.project_mut().is_some_and(|p| {
            let n = p.selected().len();
            p.delete_selected(if n > 1 { "Delete clips" } else { "Delete clip" })
        });
        self.mt_edited(ok)
    }

    pub(crate) fn mt_copy(&mut self) -> bool {
        match self.project().and_then(|p| p.copy()) {
            Some(b) => {
                self.multi.clipboard = Some(b);
                true
            }
            None => false,
        }
    }

    pub(crate) fn mt_cut(&mut self) -> bool {
        let board = self.project_mut().and_then(|p| p.cut());
        let ok = board.is_some();
        if ok {
            self.multi.clipboard = board;
        }
        self.mt_edited(ok)
    }

    pub(crate) fn mt_paste(&mut self) -> bool {
        let Some(b) = self.multi.clipboard.clone() else { return false };
        let ok = self.project_mut().is_some_and(|p| p.paste(&b));
        self.mt_edited(ok)
    }

    pub(crate) fn mt_has_clipboard(&self) -> bool {
        self.multi.clipboard.is_some()
    }

    pub(crate) fn mt_duplicate(&mut self) -> bool {
        let ok = self.project_mut().is_some_and(|p| p.duplicate());
        self.mt_edited(ok)
    }

    pub(crate) fn mt_set_clip_muted(&mut self, clip: u64, on: bool) -> bool {
        let label = "Mute clip"; // upstream's, either way
        let ok = self.project_mut().is_some_and(|p| p.edit_clip(clip, label, |c| c.muted = on));
        self.mt_edited(ok)
    }

    pub(crate) fn mt_set_clip_locked(&mut self, clip: u64, on: bool) -> bool {
        let label = "Lock clip"; // upstream's, either way
        self.project_mut().is_some_and(|p| p.edit_clip(clip, label, |c| c.props.locked = on))
    }

    pub(crate) fn mt_set_clip_gain(&mut self, clip: u64, db: f32) -> bool {
        let ok = self
            .project_mut()
            .is_some_and(|p| p.edit_clip(clip, "Clip gain", |c| c.gain_db = db.clamp(-96.0, 24.0)));
        self.mt_edited(ok)
    }

    pub(crate) fn mt_rename_clip(&mut self, clip: u64, name: &str) -> bool {
        self.project_mut()
            .is_some_and(|p| p.edit_clip(clip, "Clip properties", |c| c.name = name.to_owned()))
    }

    /// The open file a clip plays, or -1.
    pub(crate) fn mt_clip_doc(&self, clip: u64) -> i32 {
        let Some(m) = self.project().and_then(|p| p.clip(clip)).map(|c| c.media) else {
            return -1;
        };
        let Some(id) = self.multi.media_docs.get(&m) else { return -1 };
        self.docs.iter().position(|d| d.id == *id).map_or(-1, |i| i as i32)
    }

    // --- Tracks --------------------------------------------------------------------

    pub(crate) fn mt_add_track(&mut self, bus: bool) -> u64 {
        let kind = if bus { TrackKind::Bus } else { TrackKind::Audio };
        let id = self.project_mut().map_or(0, |p| p.add_track(kind));
        self.mt_edited(true);
        id
    }

    /// A new track of `kind` (0 audio, 1 bus, 2 MIDI) at row `row`, or with
    /// -1 right below the selected track (else at the bottom).
    pub(crate) fn mt_add_track_at(&mut self, kind: u8, row: i32) -> u64 {
        let kind = match kind {
            1 => TrackKind::Bus,
            2 => TrackKind::Midi,
            _ => TrackKind::Audio,
        };
        let id = self.project_mut().map_or(0, |p| {
            if row >= 0 {
                p.add_track_at(kind, Some(row as usize))
            } else {
                p.add_track_here(kind)
            }
        });
        self.mt_edited(true);
        id
    }

    pub(crate) fn mt_delete_track(&mut self, track: u64) -> bool {
        let ok = self.project_mut().is_some_and(|p| p.delete_track(track));
        self.mt_edited(ok)
    }

    pub(crate) fn mt_move_track(&mut self, track: u64, to: u32) -> bool {
        let ok = self.project_mut().is_some_and(|p| p.move_track(track, to as usize));
        self.mt_edited(ok)
    }

    pub(crate) fn mt_duplicate_track(&mut self, track: u64) -> bool {
        let ok = self.project_mut().is_some_and(|p| p.duplicate_track(track));
        self.mt_edited(ok)
    }

    pub(crate) fn mt_rename_track(&mut self, track: u64, name: &str) -> bool {
        self.project_mut()
            .is_some_and(|p| p.edit_track(track, "Track settings", |t| t.name = name.to_owned()))
    }

    pub(crate) fn mt_set_track_color(&mut self, track: u64, color: u32) -> bool {
        self.project_mut()
            .is_some_and(|p| p.edit_track(track, "Track colour", |t| t.color = from_rgb(color)))
    }

    pub(crate) fn mt_set_mute(&mut self, track: u64, on: bool) -> bool {
        let ok = self.project_mut().is_some_and(|p| p.edit_track(track, "Mute", |t| t.mute = on));
        self.mt_edited(ok)
    }

    pub(crate) fn mt_set_solo(&mut self, track: u64, on: bool, exclusive: bool) -> bool {
        let ok = self.project_mut().is_some_and(|p| p.set_solo(track, on, exclusive));
        self.mt_edited(ok)
    }

    /// Live (inside begin_live / end_drag): the fader moves at once.
    pub(crate) fn mt_set_volume(&mut self, track: u64, db: f32) {
        if let Some(t) = self.project_mut().and_then(|p| p.session.track_mut(track)) {
            t.volume_db = db.clamp(-96.0, 24.0);
        }
        self.mt_live();
        let v = db.clamp(-96.0, 24.0) as f64;
        self.auto_moved(af2_core::automation::Owner::Track(track), af2_core::automation::LaneTarget::Volume, v);
    }

    pub(crate) fn mt_set_pan(&mut self, track: u64, pan: f32) {
        if let Some(t) = self.project_mut().and_then(|p| p.session.track_mut(track)) {
            t.pan = pan.clamp(-1.0, 1.0);
        }
        self.mt_live();
        let v = pan.clamp(-1.0, 1.0) as f64;
        self.auto_moved(af2_core::automation::Owner::Track(track), af2_core::automation::LaneTarget::Pan, v);
    }

    pub(crate) fn mt_set_height(&mut self, track: u64, h: f32) {
        if let Some(t) = self.project_mut().and_then(|p| p.session.track_mut(track)) {
            t.height = h.clamp(30.0, 600.0);
        }
        if let Some(p) = self.project_mut() {
            p.changed();
        }
    }

    pub(crate) fn mt_master_db(&self) -> f32 {
        self.project().map_or(0.0, |p| p.session.master_db)
    }

    pub(crate) fn mt_set_master_db(&mut self, db: f32) {
        if let Some(p) = self.project_mut() {
            p.session.master_db = db.clamp(-90.0, 12.0);
        }
        self.mt_live();
    }

    fn mt_live(&mut self) {
        if let Some(p) = self.project_mut() {
            p.changed();
        }
        if self.multitrack {
            self.live_strips();
        }
    }

    pub(crate) fn mt_set_output(&mut self, track: u64, to: i64) -> bool {
        let ok = self
            .project_mut()
            .is_some_and(|p| p.set_output(track, (to >= 0).then_some(to as TrackId)));
        self.mt_edited(ok)
    }

    pub(crate) fn mt_sends(&self, track: u64) -> Vec<SendInfo> {
        self.project()
            .and_then(|p| p.session.tracks.iter().find(|t| t.id == track))
            .map(|t| {
                t.sends
                    .iter()
                    .map(|s| SendInfo {
                        bus: s.bus,
                        level_db: s.level_db,
                        pan: s.pan,
                        pre_fader: s.pre_fader,
                        enabled: s.enabled,
                    })
                    .collect()
            })
            .unwrap_or_default()
    }

    pub(crate) fn mt_add_send(&mut self, track: u64, bus: u64) -> bool {
        let ok = self.project_mut().is_some_and(|p| p.add_send(track, bus));
        self.mt_edited(ok)
    }

    pub(crate) fn mt_remove_send(&mut self, track: u64, index: u32) -> bool {
        let ok = self.project_mut().is_some_and(|p| p.remove_send(track, index as usize));
        self.mt_edited(ok)
    }

    /// Live: level, pan and on/off go to the playing mix; pre/post
    /// rebuilds it.
    pub(crate) fn mt_set_send(&mut self, track: u64, index: u32, s: SendInfo) {
        if let Some(t) = self.project_mut().and_then(|p| p.session.track_mut(track)) {
            if let Some(x) = t.sends.get_mut(index as usize) {
                x.level_db = s.level_db;
                x.pan = s.pan;
                x.pre_fader = s.pre_fader;
                x.enabled = s.enabled;
                x.tidy();
            }
        }
        self.mt_live();
        self.mt_edited(true); // pre/post fader reshapes the mix
    }

    // --- Markers ---------------------------------------------------------------------

    pub(crate) fn mt_markers(&self) -> Vec<MarkerInfo> {
        self.project()
            .map(|p| {
                p.session
                    .markers
                    .iter()
                    .map(|m| MarkerInfo {
                        name: m.name.clone(),
                        time: m.time,
                        length: m.length,
                        kind: MarkerKind::OFFERED.iter().position(|k| *k == m.kind).map_or(u8::MAX, |i| i as u8),
                    })
                    .collect()
            })
            .unwrap_or_default()
    }

    pub(crate) fn mt_add_marker(&mut self, t: f64, kind: u8) -> bool {
        let k = MarkerKind::OFFERED.get(kind as usize).cloned().unwrap_or_default();
        self.project_mut().is_some_and(|p| p.add_marker(t, k))
    }

    pub(crate) fn mt_update_marker(&mut self, index: u32, m: MarkerInfo) -> bool {
        self.project_mut().is_some_and(|p| {
            p.edit_markers("Edit markers", |ms| {
                if let Some(old) = ms.get_mut(index as usize) {
                    old.name = m.name;
                    old.time = m.time.max(0.0);
                    old.length = m.length.max(0.0);
                    if let Some(k) = MarkerKind::OFFERED.get(m.kind as usize) {
                        old.kind = k.clone();
                    }
                }
            })
        })
    }

    pub(crate) fn mt_remove_marker(&mut self, index: u32) -> bool {
        self.project_mut().is_some_and(|p| {
            p.edit_markers("Edit markers", |ms| {
                if (index as usize) < ms.len() {
                    ms.remove(index as usize);
                }
            })
        })
    }

    // --- Undo -------------------------------------------------------------------------

    pub(crate) fn mt_undo(&mut self) -> bool {
        let ok = self.project_mut().is_some_and(|p| p.undo());
        if ok {
            self.sync_running_plugins(); // --- chrome: plug-ins follow the undo
        }
        self.mt_edited(ok)
    }

    pub(crate) fn mt_redo(&mut self) -> bool {
        let ok = self.project_mut().is_some_and(|p| p.redo());
        if ok {
            self.sync_running_plugins(); // --- chrome: plug-ins follow the undo
        }
        self.mt_edited(ok)
    }

    pub(crate) fn mt_undo_label(&self) -> String {
        self.project().and_then(|p| p.undo_label()).unwrap_or_default().to_owned()
    }

    pub(crate) fn mt_redo_label(&self) -> String {
        self.project().and_then(|p| p.redo_label()).unwrap_or_default().to_owned()
    }

    pub(crate) fn mt_history_labels(&self) -> Vec<String> {
        self.project().map(|p| p.history_labels()).unwrap_or_default()
    }

    pub(crate) fn mt_redo_labels(&self) -> Vec<String> {
        self.project().map(|p| p.redo_labels()).unwrap_or_default()
    }

    // --- Mixdown -------------------------------------------------------------------

    /// Renders the session (or its time selection) to a file, at the
    /// session's rate.
    pub(crate) fn mt_mixdown(&mut self, path: &str, bits: u32, selection: bool) -> Result<SaveReport, String> {
        use af2_io::export::{self, Container, Options, SampleFormat};
        self.refresh_media();
        let p = self.project().ok_or("No session is open.")?;
        let (from, to) = match (selection, p.selection()) {
            (true, Some((a, b))) => (a, b),
            _ => (0.0, p.duration()),
        };
        if to - from <= 1e-6 {
            return Err("There is nothing to mix down (the session has no clips).".into());
        }
        let rate = p.session.rate;
        // As playback hears it: pre-rendered tracks play their renders.
        let session = self.heard_session();
        let program = af2_engine::mix_program(&session, &|m| self.heard_media(m), rate);
        let buf = af2_engine::render(program, rate, from, to);
        let path = Path::new(path);
        let container = Container::from_path(path)
            .ok_or("Mix down to .wav, .flac or .mp3.")?;
        let opts = Options {
            container,
            format: match bits {
                16 => SampleFormat::I16,
                32 => SampleFormat::F32,
                _ => SampleFormat::I24,
            },
            ..Options::default()
        };
        let rep = export::export_buffer(path, &buf, &opts, &export::Meta::default())?;
        Ok(SaveReport {
            bytes: rep.bytes,
            clipped: rep.clipped,
            peak_db: rep.peak_db,
        })
    }
}

// --- step3-mtpaint: one channel's overview columns of clip `c` playing `d`
fn overview_into(
    out: &mut Vec<f32>,
    c: &af2_core::session::Clip,
    d: &af2_appcore::Doc,
    ch: usize,
    t0: f64,
    per_col: f64,
    columns: usize,
) {
    let rate = d.rate() as f64;
    let frames = d.frames();
    let chans = d.channels().max(1);
    let ch = ch.min(chans - 1);
    let (start, end) = (c.start, c.end());
    for k in 0..columns {
        let a = t0 + k as f64 * per_col;
        let b = a + per_col;
        if b <= start || a >= end {
            out.extend([f32::NAN, f32::NAN]);
            continue;
        }
        let (a, b) = (a.max(start), b.min(end));
        let sa = c.timeline_to_source(a);
        let sb = c.timeline_to_source(b);
        let (lo_s, hi_s) = (sa.min(sb), sa.max(sb));
        let f0 = ((lo_s * rate).floor().max(0.0) as usize).min(frames);
        let f1 = ((hi_s * rate).ceil().max(0.0) as usize).clamp(f0, frames);
        if f0 >= frames {
            out.extend([0.0, 0.0]);
            continue;
        }
        let (lo, hi) = d.min_max(ch, f0, f1.max(f0 + 1).min(frames));
        let mut g = c.gain_at((a + b) / 2.0);
        if c.props.inverted {
            g = -g;
        }
        let (x, y) = (lo * g, hi * g);
        out.extend([x.min(y), x.max(y)]);
    }
}
// --- end step3-mtpaint

#[cfg(test)]
mod tests {
    use super::*;

    fn tone_doc(rate: u32, secs: f64) -> af2_appcore::Doc {
        let n = (rate as f64 * secs) as usize;
        let ch: Vec<f32> = (0..n)
            .map(|i| (0.5 * (std::f64::consts::TAU * 440.0 * i as f64 / rate as f64).sin()) as f32)
            .collect();
        af2_appcore::Doc::new(None, AudioBuffer { rate, channels: vec![ch.clone(), ch] })
    }

    #[test]
    fn clips_from_open_files_mix_down_and_follow_edits() {
        let mut e = crate::new_editor_for_tests();
        e.docs.push(tone_doc(8000, 1.0));
        e.current = Some(0);
        e.set_multitrack(true);
        assert!(e.has_session());
        assert!(e.mt_add_doc_clip(0, 0, 0.5));
        assert!(e.mt_add_doc_clip(0, 1, 1.0));
        assert_eq!(e.mt_clips().len(), 2);
        assert!((e.mt_duration() - 2.0).abs() < 1e-9);
        assert_eq!(e.mt_undo_label(), "Add clip");
        // The file plays in the session: closing it would silence clips.
        assert!(e.doc_in_session(0));
        let ov = e.mt_clip_overview(e.mt_clips()[0].id, 0, 0.0, 0.25, 8);
        assert!(ov[0].is_nan(), "before the clip");
        assert!(ov[5] > 0.4, "the tone's peak inside it");
        // --- step3-mtpaint: every channel at once gives the same columns
        let all = e.mt_clip_overviews(0, e.mt_clips()[0].id, 2, 0.0, 0.25, 8);
        assert_eq!(all.len(), 32);
        for (x, y) in all[..16].iter().zip(&ov) {
            assert!(x == y || (x.is_nan() && y.is_nan()));
        }
        assert!(e.mt_clip_overviews(0, 999_999, 2, 0.0, 0.25, 8).iter().all(|v| v.is_nan()));
        // --- end step3-mtpaint

        let dir = std::env::temp_dir().join(format!("af2qt-mix-{}", std::process::id()));
        std::fs::create_dir_all(&dir).unwrap();
        let out = dir.join("mix.wav");
        e.mt_mixdown(out.to_str().unwrap(), 16, false).unwrap();
        let mixed = af2_io::open_file(&out).unwrap().buf;
        assert_eq!(mixed.rate, 48_000, "the session's rate");
        assert!((mixed.duration_secs() - 2.0).abs() < 0.01);
        // 1.0..1.5 s: both clips play.
        let peak = |a: f64, b: f64| {
            let r = mixed.rate as f64;
            mixed.channels[0][(a * r) as usize..(b * r) as usize].iter().fold(0f32, |m, v| m.max(v.abs()))
        };
        assert!(peak(0.0, 0.45) < 1e-4);
        assert!(peak(1.1, 1.4) > 0.9, "two clips summed: {}", peak(1.1, 1.4));

        // A track muted: its clip is gone from the mix.
        let t0 = e.mt_tracks()[0].id;
        e.mt_set_mute(t0, true);
        e.mt_mixdown(out.to_str().unwrap(), 16, false).unwrap();
        let mixed = af2_io::open_file(&out).unwrap().buf;
        let r = mixed.rate as f64;
        let p = mixed.channels[0][(0.6 * r) as usize..(0.9 * r) as usize].iter().fold(0f32, |m, v| m.max(v.abs()));
        assert!(p < 1e-4);
        let _ = std::fs::remove_dir_all(&dir);
    }

    #[test]
    fn the_mix_key_ignores_live_moves_and_follows_clips_and_files() {
        let mut e = crate::new_editor_for_tests();
        e.docs.push(tone_doc(8000, 1.0));
        e.set_multitrack(true);
        e.mt_add_doc_clip(0, 0, 0.0);
        let k = e.mix_key();
        let t0 = e.mt_tracks()[0].id;
        e.mt_begin_live();
        e.mt_set_volume(t0, -12.0);
        e.mt_set_pan(t0, 0.5);
        e.mt_end_drag("Volume");
        assert_eq!(e.mix_key(), k, "fader and pan move live");
        assert_eq!(e.mt_undo_label(), "Volume");
        let c = e.mt_clips()[0].id;
        e.mt_set_clip_gain(c, -6.0);
        assert_ne!(e.mix_key(), k, "clip gain rebuilds");
        let k2 = e.mix_key();
        // An edit of the file in the Waveform editor.
        e.current = Some(0);
        e.select_all();
        e.silence();
        assert_ne!(e.mix_key(), k2);
    }

    #[test]
    fn sessions_save_and_open_with_their_files() {
        let dir = std::env::temp_dir().join(format!("af2qt-session-{}", std::process::id()));
        std::fs::create_dir_all(&dir).unwrap();
        let wav = dir.join("tone.wav");
        let mut e = crate::new_editor_for_tests();
        e.docs.push(tone_doc(8000, 1.0));
        e.current = Some(0);
        // Audio with no file yet is written into the session's media folder.
        e.set_multitrack(true);
        e.mt_add_doc_clip(0, 0, 0.25);
        let s = dir.join("Show.audfrm");
        e.mt_save_session(s.to_str().unwrap()).unwrap();
        assert!(std::fs::read_dir(dir.join("Audio")).unwrap().count() == 1);
        e.save_as(wav.to_str().unwrap(), 16).unwrap();
        e.mt_save_session(s.to_str().unwrap()).unwrap();
        assert!(!e.mt_dirty());
        assert_eq!(e.mt_session_name(), "Show");

        let mut f = crate::new_editor_for_tests();
        let sum = f.mt_open_session(s.to_str().unwrap()).unwrap();
        assert_eq!(sum.missing_media, 0, "{}", sum.notice);
        assert!(f.is_multitrack());
        assert_eq!(f.doc_count(), 1, "its file opened alongside");
        let clips = f.mt_clips();
        assert_eq!(clips.len(), 1);
        assert!((clips[0].start - 0.25).abs() < 1e-3);
        assert!(!clips[0].missing);
        let _ = std::fs::remove_dir_all(&dir);
    }
    // --- bugs-multi
    #[test]
    fn opening_a_session_already_open_brings_it_to_the_front() {
        let dir = std::env::temp_dir().join(format!("af2qt-reopen-{}", std::process::id()));
        std::fs::create_dir_all(&dir).unwrap();
        let mut e = crate::new_editor_for_tests();
        e.docs.push(tone_doc(8000, 1.0));
        e.current = Some(0);
        e.set_multitrack(true);
        e.mt_add_doc_clip(0, 0, 0.25);
        let s = dir.join("Show.audfrm");
        e.mt_save_session(s.to_str().unwrap()).unwrap();
        // Open again while in front: still one session (upstream's find_open).
        e.mt_open_session(s.to_str().unwrap()).unwrap();
        assert_eq!(e.mt_session_count(), 1);
        // Set aside behind a new one, then opened again: it comes back.
        e.mt_new_session(0);
        e.mt_add_track(false);
        assert_eq!(e.mt_session_count(), 2);
        e.mt_open_session(s.to_str().unwrap()).unwrap();
        assert_eq!(e.mt_session_count(), 2);
        assert_eq!(e.mt_session_name(), "Show");
        assert_eq!(e.mt_clips().len(), 1);
        let _ = std::fs::remove_dir_all(&dir);
    }

    #[test]
    fn the_blank_session_the_multitrack_starts_with_gives_way() {
        let dir = std::env::temp_dir().join(format!("af2qt-blank-{}", std::process::id()));
        std::fs::create_dir_all(&dir).unwrap();
        let mut e = crate::new_editor_for_tests();
        e.docs.push(tone_doc(8000, 1.0));
        e.current = Some(0);
        e.set_multitrack(true);
        e.mt_add_doc_clip(0, 0, 0.25);
        let s = dir.join("Show.audfrm");
        e.mt_save_session(s.to_str().unwrap()).unwrap();
        // Another run: the Multitrack shows its blank session, then the
        // saved one is opened in its place (upstream's park_front).
        let mut f = crate::new_editor_for_tests();
        f.set_multitrack(true);
        assert_eq!(f.mt_session_count(), 1);
        f.mt_open_session(s.to_str().unwrap()).unwrap();
        assert_eq!(f.mt_session_count(), 1, "the blank one is dropped");
        // A session made with New Session stays, empty or not.
        f.mt_new_session(0);
        f.mt_open_session(s.to_str().unwrap()).unwrap();
        assert_eq!(f.mt_session_count(), 2);
        let _ = std::fs::remove_dir_all(&dir);
    }
    // --- end bugs-multi
}
