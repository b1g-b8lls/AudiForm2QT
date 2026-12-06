// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.

//! What Preferences sets through the bridge: the audio devices (output,
//! input, buffer size, rate and which outputs the stereo mix plays on,
//! after AudiForm 2's Audio Devices page), and autosave and backups of
//! sessions (after its General page; the files are
//! `af2_appcore::autosave`).

use std::path::PathBuf;
use std::time::Instant;

use af2_appcore::autosave;
use af2_engine::{DeviceChoice, Engine, HostKind};

use crate::ffi::{DeviceListing, DeviceSetup, RecoverInfo, SessionSummary};
use crate::Editor;

/// What the system's driver offers, for the output `output` ("" for the
/// default) as to rates and buffer sizes.
pub fn audio_devices(output: &str) -> DeviceListing {
    let l = af2_engine::devices::list(HostKind::System, None, (!output.is_empty()).then_some(output));
    DeviceListing {
        driver: l.driver,
        outputs: l.outputs.iter().map(|d| d.name.clone()).collect(),
        output_channels: l.outputs.iter().map(|d| d.channels).collect(),
        inputs: l.inputs.iter().map(|d| d.name.clone()).collect(),
        default_out: l.default_out.unwrap_or_default(),
        default_in: l.default_in.unwrap_or_default(),
        rates: l.rates,
        rate: l.rate.unwrap_or(0),
        buffer_min: l.buffer_range.map_or(0, |r| r.0),
        buffer_max: l.buffer_range.map_or(0, |r| r.1),
        error: l.error.unwrap_or_default(),
    }
}

fn opt(s: &str) -> Option<String> {
    (!s.is_empty()).then(|| s.to_string())
}

#[derive(Default)]
pub struct Autosave {
    dir: Option<PathBuf>,
    on: bool,
    minutes: u32,
    backups: bool,
    keep: u32,
    last: Option<Instant>,
    last_lock: Option<Instant>,
}

impl Editor {
    /// The devices asked for (names "" for the system default, 0 for the
    /// device's own rate or the driver's buffer).
    pub(crate) fn device_setup(&self) -> DeviceSetup {
        let c = &self.device_choice;
        DeviceSetup {
            output: c.output.clone().unwrap_or_default(),
            input: c.input.clone().unwrap_or_default(),
            buffer: c.buffer.unwrap_or(0),
            rate: c.rate.unwrap_or(0),
            left: c.map.stereo[0],
            right: c.map.stereo[1],
        }
    }

    /// Opens the devices asked for (the output again, playback stopped);
    /// false with `engine_error` saying why when it could not.
    pub(crate) fn set_devices(&mut self, s: &DeviceSetup) -> bool {
        let mut c = DeviceChoice {
            host: HostKind::System,
            asio_driver: None,
            output: opt(&s.output),
            input: opt(&s.input),
            buffer: (s.buffer > 0).then_some(s.buffer),
            rate: (s.rate > 0).then_some(s.rate),
            map: self.device_choice.map.clone(),
        };
        c.map.stereo = [s.left, s.right];
        af2_engine::set_input_device(c.input.clone());
        self.device_choice = c;
        self.reopen()
    }

    /// What the user should know about how the device opened (a rate or
    /// buffer size it could not use), or "".
    pub(crate) fn device_note(&self) -> String {
        self.engine.as_ref().and_then(|e| e.note.clone()).unwrap_or_default()
    }

    /// The output device's channels as opened (0 without one).
    pub(crate) fn device_channels(&self) -> u32 {
        self.engine.as_ref().map_or(0, |e| e.channels as u32)
    }

    pub(crate) fn open_engine(&self) -> Result<Engine, String> {
        open_engine_with_fallback(&self.device_choice)
    }

    // --- Playback, Multitrack and Clips preferences ---

    /// `secs` as bar.beat.tick on the session's tempo (120 bpm 4/4 outside
    /// a session).
    pub(crate) fn format_bars(&self, secs: f64) -> String {
        let tempo = self.multi.project.as_ref().map(|p| p.session.tempo.clone()).unwrap_or_default();
        tempo.format(secs)
    }

    /// Clip effects ring past the clip's end (a reverb's tail), or stop
    /// there; the mix is rebuilt.
    pub(crate) fn set_clip_tails(&mut self, on: bool) {
        af2_engine::mix::CLIP_TAILS.store(on, std::sync::atomic::Ordering::Relaxed);
        self.program = None;
        if self.is_playing() {
            self.refresh_program();
        }
    }

    /// Overlaps made by moves and trims crossfade; crossfade halves bend
    /// together. For every open session and those opened later.
    pub(crate) fn set_crossfade_prefs(&mut self, overlaps: bool, link: bool) {
        self.multi.auto_crossfade = overlaps;
        self.multi.link_crossfades = link;
        for p in self.multi.project.iter_mut().chain(self.multi.parked.iter_mut().map(|k| &mut k.project)) {
            p.auto_crossfade = overlaps;
            p.link_crossfades = link;
        }
    }

    // --- Autosave and backups ---

    pub(crate) fn autosave_configure(&mut self, dir: &str, on: bool, minutes: u32, backups: bool, keep: u32) {
        let a = &mut self.autosave;
        a.dir = opt(dir).map(PathBuf::from);
        a.on = on;
        a.minutes = minutes.clamp(1, 60);
        a.backups = backups;
        a.keep = keep.clamp(1, 50);
    }

    /// From the tick: keeps this run's lock fresh, and every few minutes
    /// writes recovery copies of sessions with unsaved changes.
    pub(crate) fn autosave_tick(&mut self) {
        let Some(dir) = self.autosave.dir.clone() else { return };
        if self.autosave.last_lock.is_none_or(|t| t.elapsed().as_secs() >= 30) {
            autosave::touch_lock(&dir);
            self.autosave.last_lock = Some(Instant::now());
        }
        let every = self.autosave.minutes.max(1) as u64 * 60;
        let last = *self.autosave.last.get_or_insert_with(Instant::now);
        if !self.autosave.on || last.elapsed().as_secs() < every {
            return;
        }
        self.autosave_now();
    }

    /// Writes recovery copies of every session with unsaved changes now.
    pub(crate) fn autosave_now(&mut self) -> u32 {
        self.autosave.last = Some(Instant::now());
        let Some(dir) = self.autosave.dir.clone() else { return 0 };
        let mut written = 0;
        if let Some(p) = self.multi.project.as_ref().filter(|p| p.dirty) {
            let s = self.disk_session(&p.session, &self.multi.media_docs);
            written += autosave::write_autosave(&dir, p.key, &s, p.base.as_ref(), p.path.as_deref()).is_ok() as u32;
        }
        for k in &self.multi.parked {
            if k.project.dirty {
                let s = self.disk_session(&k.project.session, &k.media_docs);
                let p = &k.project;
                written += autosave::write_autosave(&dir, p.key, &s, p.base.as_ref(), p.path.as_deref()).is_ok() as u32;
            }
        }
        written
    }

    /// A session as it is written to disk: each media item's path is its
    /// open file's (which may have been saved under a new name).
    fn disk_session(&self, s: &af2_core::Session, media_docs: &std::collections::HashMap<af2_core::MediaId, u64>) -> af2_core::Session {
        let mut s = s.clone();
        for m in &mut s.media {
            if let Some(path) = media_docs.get(&m.id).and_then(|d| self.docs.iter().find(|x| x.id == *d)).and_then(|d| d.path.clone()) {
                m.path = Some(path);
            }
        }
        s
    }

    /// Before a session is saved over `path`: the old file into Backups.
    pub(crate) fn backup_before_save(&self, path: &std::path::Path) {
        if self.autosave.backups {
            let _ = autosave::back_up(path, self.autosave.keep as usize);
        }
    }

    // --- sessions: how many backups to keep (None: backups off)
    pub(crate) fn backups_keep(&self) -> Option<usize> {
        self.autosave.backups.then_some(self.autosave.keep as usize)
    }
    // --- end sessions

    /// A session saved or closed: its recovery copy goes.
    pub(crate) fn forget_autosave(&self, key: u64) {
        if let Some(dir) = &self.autosave.dir {
            autosave::delete_autosave(dir, key);
        }
    }

    /// Recovery copies left by a run that ended.
    pub(crate) fn autosave_recoverable(&self) -> Vec<RecoverInfo> {
        let Some(dir) = &self.autosave.dir else { return Vec::new() };
        autosave::find_recoverable(dir)
            .into_iter()
            .map(|r| RecoverInfo {
                file: r.file.to_string_lossy().into_owned(),
                name: r.note.as_ref().map(|n| n.name.clone()).unwrap_or_else(|| "Untitled Session".into()),
                path: r.note.as_ref().and_then(|n| n.path.as_ref()).map(|p| p.to_string_lossy().into_owned()).unwrap_or_default(),
                saved: std::fs::metadata(&r.file)
                    .and_then(|m| m.modified())
                    .ok()
                    .and_then(|t| t.duration_since(std::time::UNIX_EPOCH).ok())
                    .map_or(0, |d| d.as_secs() as i64),
            })
            .collect()
    }

    /// Opens a recovery copy as unsaved work (saving goes to the session's
    /// own file, when it had one); the copy is then removed.
    pub(crate) fn autosave_recover(&mut self, file: &str) -> Result<SessionSummary, String> {
        let f = PathBuf::from(file);
        let note: Option<autosave::AutosaveNote> = std::fs::read_to_string(f.with_extension("json"))
            .ok()
            .and_then(|s| serde_json::from_str(&s).ok());
        let summary = self.mt_open_session(file)?;
        if let Some(p) = self.multi.project.as_mut() {
            p.path = note.as_ref().and_then(|n| n.path.clone());
            if let Some(n) = &note {
                p.session.name = n.name.clone();
            }
            p.dirty = true;
        }
        autosave::delete_recoverable(&f);
        Ok(summary)
    }

    pub(crate) fn autosave_discard(&mut self, file: &str) {
        autosave::delete_recoverable(std::path::Path::new(file));
    }

    /// Quitting cleanly: this run's recovery copies and lock go.
    pub(crate) fn autosave_clean_exit(&mut self) {
        if let Some(dir) = &self.autosave.dir {
            autosave::clean_exit(dir);
        }
    }
}

/// Opens the chosen output; when that fails on Linux, tries the sound
/// server's own ALSA devices ("pipewire", then "pulse") before giving up.
/// The system default can fail to open where those work (seen on PipeWire
/// with pipewire-alsa installed: `snd_pcm_hw_params` fails on "default").
pub(crate) fn open_engine_with_fallback(choice: &af2_engine::DeviceChoice) -> Result<Engine, String> {
    let first = Engine::open(choice);
    if first.is_ok() || !cfg!(target_os = "linux") {
        return first;
    }
    for name in ["pipewire", "pulse"] {
        if choice.output.as_deref() == Some(name) {
            continue;
        }
        let mut c = choice.clone();
        c.output = Some(name.to_string());
        if let Ok(e) = Engine::open(&c) {
            return Ok(e);
        }
    }
    first
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn devices_list_and_a_missing_choice_falls_back() {
        let l = audio_devices("");
        assert!(!l.driver.is_empty());
        let mut e = crate::new_editor_for_tests();
        let setup = DeviceSetup { output: "No Such Device".into(), input: String::new(), buffer: 256, rate: 0, left: 0, right: 1 };
        // Opens the default when the named one is gone (or fails without any device).
        let _ = e.set_devices(&setup);
        assert_eq!(e.device_setup().output, "No Such Device", "the choice is kept for when it comes back");
        assert_eq!(e.device_setup().buffer, 256);
        af2_engine::set_input_device(None);
    }

    #[test]
    fn autosave_writes_dirty_sessions_and_recovers_them() {
        let dir = std::env::temp_dir().join(format!("af2qt-as-{}", std::process::id()));
        let _ = std::fs::remove_dir_all(&dir);
        let mut e = crate::new_editor_for_tests();
        e.autosave_configure(dir.to_str().unwrap(), true, 2, true, 3);
        e.set_multitrack(true);
        assert_eq!(e.autosave_now(), 0, "nothing changed yet");
        e.mt_add_track(false);
        assert_eq!(e.autosave_now(), 1);
        let key = e.multi.project.as_ref().unwrap().key;
        assert!(autosave::autosave_file(&dir, key).exists());
        // Ours while running: not offered.
        assert!(e.autosave_recoverable().is_empty());
        // As if the run had ended: offered, and recovered as unsaved work.
        let f = autosave::autosave_file(&dir, key);
        let mut note: autosave::AutosaveNote =
            serde_json::from_str(&std::fs::read_to_string(f.with_extension("json")).unwrap()).unwrap();
        note.pid = u32::MAX - 2;
        std::fs::write(f.with_extension("json"), serde_json::to_string(&note).unwrap()).unwrap();
        let found = e.autosave_recoverable();
        assert_eq!(found.len(), 1);
        let tracks = e.mt_tracks().len();
        let mut fresh = crate::new_editor_for_tests();
        fresh.autosave_configure(dir.to_str().unwrap(), true, 2, true, 3);
        fresh.autosave_recover(&found[0].file).unwrap();
        assert_eq!(fresh.mt_tracks().len(), tracks);
        assert!(fresh.multi.project.as_ref().unwrap().dirty);
        assert!(!f.exists(), "the copy goes once recovered");
        // Saving keeps a backup of what it overwrote and drops the recovery copy.
        let path = dir.join("Show.audfrm");
        fresh.mt_save_session(path.to_str().unwrap()).unwrap();
        fresh.mt_add_track(false);
        fresh.autosave_now();
        fresh.mt_save_session(path.to_str().unwrap()).unwrap();
        assert_eq!(std::fs::read_dir(dir.join("Backups")).unwrap().count(), 1);
        let k = fresh.multi.project.as_ref().unwrap().key;
        assert!(!autosave::autosave_file(&dir, k).exists());
        fresh.autosave_clean_exit();
        let _ = std::fs::remove_dir_all(&dir);
    }
}
