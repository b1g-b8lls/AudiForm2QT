// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.
// Adapted from AudiForm 2's app/src/record_input.rs (sources, plans,
// finishing takes) and app/src/state.rs (start and stop recording),
// © The Audiform2 contributors, GPL-3.0-or-later.

//! Recording through the bridge. Where it comes from: the default input,
//! chosen channels of an input device, everything the computer plays, or
//! one application (where the system can capture those). Where it goes:
//! in the Waveform editor into the open file from the cursor (a new file
//! when none is open); in the Multitrack onto every armed track while the
//! session plays, each track recording its own source (tracks that share
//! one share the capture). Takes are kept as files in the recordings
//! folder, written in the background.

use std::path::PathBuf;
use std::sync::mpsc::{channel, Receiver, TryRecvError};

use af2_appcore::record::{fit_take, inputs_map, mono_if_one_sided};
use af2_core::{AudioBuffer, TrackId, TrackKind};
use af2_engine::{InputPick, RecordSource};

use crate::ffi::RecSource;
use crate::Editor;

/// Where the running recording goes.
#[derive(Debug, Clone, Copy, PartialEq)]
pub enum Target {
    /// Into the open file (by id) from this time.
    File(u64, f64),
    /// Onto the armed tracks, from this time.
    Tracks(f64),
}

/// A take file being written: (document, path, result).
type TakeSave = (u64, PathBuf, Receiver<Result<(), String>>);

#[derive(Default)]
pub struct Recording {
    /// The source by the Record button (the default for the Waveform
    /// editor and every track without its own).
    pub default: Option<RecordSource>,
    target: Option<Target>,
    /// Per take (in source order), the tracks it goes to.
    plan: Vec<Vec<TrackId>>,
    /// Where take files are written.
    pub dir: Option<PathBuf>,
    /// Take files being written: (document, path, result).
    saves: Vec<TakeSave>,
    /// Takes made so far (for their names).
    count: usize,
}

/// The saved form of a source (upstream's), as a track's `record_from`.
pub fn source_line(s: &RecordSource) -> String {
    match s {
        RecordSource::SystemExceptSelf => "system".to_string(),
        RecordSource::System(None) => "system-all".to_string(),
        RecordSource::Channels(p) if p.is_whole() => format!("device\t{}", p.device.clone().unwrap_or_default()),
        RecordSource::Channels(p) => {
            let ch: Vec<String> = p.channels.iter().map(|c| c.to_string()).collect();
            format!("channels\t{}\t{}", p.device.clone().unwrap_or_default(), ch.join(","))
        }
        RecordSource::App(a) => format!("app\t{}\t{}", a.pid, a.name),
        _ => "input".to_string(),
    }
}

/// Reads a source back.
pub fn parse_source(line: &str) -> Option<RecordSource> {
    let line = line.trim_matches(|c: char| c == ' ' || c == '\r' || c == '\n');
    match line {
        "system" => return Some(RecordSource::SystemExceptSelf),
        "system-all" => return Some(RecordSource::System(None)),
        "input" | "" => return Some(RecordSource::Input),
        _ => {}
    }
    if let Some(name) = line.strip_prefix("device\t") {
        let name = name.trim();
        return Some(RecordSource::Channels(InputPick::whole((!name.is_empty()).then(|| name.to_string()))));
    }
    let mut it = line.split('\t');
    match it.next()? {
        "channels" => {
            let device = it.next()?.to_string();
            let channels: Vec<u16> = it.next()?.split(',').filter_map(|c| c.trim().parse().ok()).collect();
            if channels.is_empty() || channels.len() > 2 {
                return None;
            }
            Some(RecordSource::Channels(InputPick { device: (!device.is_empty()).then_some(device), channels }))
        }
        "app" => {
            let pid = it.next()?.parse().ok()?;
            let name = it.next().unwrap_or("").to_string();
            Some(RecordSource::App(af2_engine::AudioApp { pid, name, exe: String::new(), active: false }))
        }
        _ => None,
    }
}

fn same_source(a: &RecordSource, b: &RecordSource) -> bool {
    match (a, b) {
        (RecordSource::App(x), RecordSource::App(y)) => x.pid == y.pid,
        _ => a == b,
    }
}

fn entry(s: RecordSource, group: &str) -> RecSource {
    RecSource { line: source_line(&s), label: s.label(), group: group.to_owned() }
}

/// Every source this computer offers, grouped: the default input, each
/// input device whole and by channel (mono and pairs), system sound and
/// applications where they can be captured.
pub fn rec_sources() -> Vec<RecSource> {
    let mut out = vec![entry(RecordSource::Input, "Inputs")];
    let list = af2_engine::devices::list(af2_engine::HostKind::System, None, None);
    for d in &list.inputs {
        out.push(RecSource {
            line: source_line(&RecordSource::Channels(InputPick::whole(Some(d.name.clone())))),
            label: format!("{} (all {} channels)", d.name, d.channels),
            group: d.name.clone(),
        });
        for pick in af2_engine::routing::input_choices(d.channels) {
            let p = InputPick { device: Some(d.name.clone()), channels: pick };
            out.push(entry(RecordSource::Channels(p), &d.name));
        }
    }
    let support = af2_engine::capture::support();
    if support.loopback {
        out.push(entry(RecordSource::SystemExceptSelf, "System audio"));
        out.push(entry(RecordSource::System(None), "System audio"));
    }
    if support.per_app {
        if let Ok(apps) = af2_engine::capture::list_audio_apps() {
            for a in apps {
                out.push(entry(RecordSource::App(a), "Applications"));
            }
        }
    }
    out
}

impl Editor {
    fn default_source(&self) -> RecordSource {
        self.recording.default.clone().unwrap_or(RecordSource::Input)
    }

    pub(crate) fn rec_default_line(&self) -> String {
        source_line(&self.default_source())
    }

    pub(crate) fn rec_set_default(&mut self, line: &str) -> bool {
        match parse_source(line) {
            Some(s) => {
                self.recording.default = Some(s);
                true
            }
            None => false,
        }
    }

    pub(crate) fn rec_set_dir(&mut self, dir: &str) {
        self.recording.dir = Some(PathBuf::from(dir));
    }

    /// A track's own source ("" for the default), saved with the session.
    pub(crate) fn rec_track_line(&self, track: u64) -> String {
        self.multi
            .project
            .as_ref()
            .and_then(|p| p.session.tracks.iter().find(|t| t.id == track))
            .and_then(|t| t.record_from.clone())
            .unwrap_or_default()
    }

    pub(crate) fn rec_set_track_line(&mut self, track: u64, line: &str) -> bool {
        let value = (!line.is_empty() && parse_source(line).is_some()).then(|| line.to_owned());
        self.multi
            .project
            .as_mut()
            .is_some_and(|p| p.edit_track(track, "Track input", |t| t.record_from = value))
    }

    pub(crate) fn source_for(&self, track: TrackId) -> RecordSource {
        parse_source(&self.rec_track_line(track))
            .filter(|_| !self.rec_track_line(track).is_empty())
            .unwrap_or_else(|| self.default_source())
    }

    pub(crate) fn mt_set_armed(&mut self, track: u64, on: bool) -> bool {
        self.multi
            .project
            .as_mut()
            .is_some_and(|p| p.edit_track(track, if on { "Arm track" } else { "Disarm track" }, |t| t.armed = on))
    }

    pub(crate) fn mt_armed(&self, track: u64) -> bool {
        self.multi
            .project
            .as_ref()
            .and_then(|p| p.session.tracks.iter().find(|t| t.id == track))
            .is_some_and(|t| t.armed)
    }

    pub(crate) fn is_recording(&self) -> bool {
        self.engine.as_ref().is_some_and(|e| e.is_recording()) || self.midi_in.recording
    }

    pub(crate) fn recording_secs(&self) -> f64 {
        self.engine.as_ref().map_or(0.0, |e| e.recording_len_secs())
    }

    pub(crate) fn recording_level(&self) -> f32 {
        self.engine.as_ref().map_or(0.0, |e| e.recording_level())
    }

    /// Works out the target and the sources: in the Multitrack every armed
    /// audio track (or the selected one), grouped by source.
    fn plan_recording(&mut self) -> Result<(Target, Vec<RecordSource>), String> {
        if !self.multitrack {
            if self.doc().is_none() {
                // No file yet: a new one at the device's rate, in stereo.
                let rate = self.engine.as_ref().map_or(48_000, |e| e.rate);
                self.new_document(rate, 2);
            }
            let (id, at) = self.doc().map(|d| (d.id, d.cursor())).unwrap();
            self.recording.plan = vec![Vec::new()];
            return Ok((Target::File(id, at), vec![self.default_source()]));
        }
        let p = self.multi.project.as_ref().ok_or("No session is open.")?;
        let mut tracks: Vec<TrackId> = p
            .session
            .tracks
            .iter()
            .filter(|t| t.armed && t.kind == TrackKind::Audio)
            .map(|t| t.id)
            .collect();
        let midi = p.session.tracks.iter().any(|t| t.armed && t.kind == TrackKind::Midi);
        if tracks.is_empty() && !midi {
            match p.selected_track.filter(|id| p.session.tracks.iter().any(|t| t.id == *id && t.kind == TrackKind::Audio)) {
                Some(t) => tracks.push(t),
                None => return Err("Arm a track (R) to record onto it.".into()),
            }
        }
        let at = p.cursor();
        let mut plan: Vec<(RecordSource, Vec<TrackId>)> = Vec::new();
        for t in tracks {
            let s = self.source_for(t);
            match plan.iter_mut().find(|(o, _)| same_source(o, &s)) {
                Some((_, ts)) => ts.push(t),
                None => plan.push((s, vec![t])),
            }
        }
        self.recording.plan = plan.iter().map(|(_, ts)| ts.clone()).collect();
        Ok((Target::Tracks(at), plan.into_iter().map(|(s, _)| s).collect()))
    }

    /// Starts recording (in the Multitrack, playback starts with it).
    pub(crate) fn record_start(&mut self) -> Result<(), String> {
        if self.engine.is_none() {
            return Err(format!("No audio device: {}", self.engine_error));
        }
        if self.is_recording() {
            return Ok(());
        }
        self.stop();
        let (target, sources) = self.plan_recording()?;
        // Armed MIDI tracks record what they hear, alongside any audio.
        let midi = self.multitrack && self.midi_armed();
        if !sources.is_empty() {
            self.engine.as_mut().unwrap().start_recording_from(&sources)?;
        }
        if midi {
            self.midi_record_start();
        }
        self.recording.target = Some(target);
        if let Target::Tracks(at) = target {
            self.play_range(at, 0.0, false);
        }
        Ok(())
    }

    /// Stops recording; the takes land. Returns what to tell the user.
    pub(crate) fn record_stop(&mut self) -> String {
        let stop_at = self.position();
        let Some(e) = &mut self.engine else { return String::new() };
        let takes = if e.is_recording() { e.stop_recording_all() } else { Vec::new() };
        e.stop();
        let midi = self.midi_record_stop(stop_at);
        let target = self.recording.target.take();
        if takes.is_empty() && midi > 0 {
            return String::new();
        }
        let takes = takes.into_iter().map(|t| (t.buf, t.source, t.note)).collect();
        self.finish_takes(takes, target)
    }

    /// Puts takes where the recording was going (separate from the engine
    /// so it can be tested): into the open file, or onto the planned
    /// tracks (each take a file of its own, saved in the background).
    pub(crate) fn finish_takes(&mut self, mut takes: Vec<(AudioBuffer, RecordSource, Option<String>)>, target: Option<Target>) -> String {
        let mut notes: Vec<String> = takes
            .iter()
            .filter_map(|(_, s, n)| n.as_ref().map(|n| format!("{}: {n}", s.label())))
            .collect();
        takes.retain(|(b, _, _)| b.frames() > 0);
        if takes.is_empty() {
            notes.push("Nothing was recorded.".into());
            return notes.join("\n");
        }
        if let Some(Target::File(doc, at)) = target {
            let (buf, _, _) = takes.remove(0);
            if let Some(i) = self.docs.iter().position(|d| d.id == doc) {
                self.docs[i].record_into(at, buf);
                self.current = Some(i);
                self.edited(true);
            }
            if takes.is_empty() {
                return notes.join("\n");
            }
        }
        let plan = std::mem::take(&mut self.recording.plan);
        let to_tracks = matches!(target, Some(Target::Tracks(_)));
        let session_rate = self.mt_rate();
        let before = self.multi.project.as_ref().map(|p| p.session.clone());
        let mut placed = false;
        for (i, (mut buf, source, _)) in takes.into_iter().enumerate() {
            if to_tracks && matches!(source, RecordSource::Input) {
                if let Some(m) = mono_if_one_sided(&buf) {
                    buf = m;
                }
            }
            if to_tracks && session_rate > 0 && buf.rate != session_rate {
                buf = fit_take(buf.clone(), session_rate, buf.num_channels());
            }
            self.recording.count += 1;
            let n = self.recording.count;
            let name = if source.is_system() {
                format!("Recording {n} ({})", source.label())
            } else {
                format!("Recording {n}")
            };
            let chans = buf.num_channels();
            let mut doc = af2_appcore::Doc::new(None, buf);
            doc.name = name.clone();
            doc.dirty = true;
            let id = doc.id;
            self.docs.push(doc);
            let index = self.docs.len() - 1;
            self.save_take(id);
            if let Some(Target::Tracks(at)) = target {
                for &t in plan.get(i).map(Vec::as_slice).unwrap_or(&[]) {
                    let row = self.multi.project.as_ref().and_then(|p| p.session.track_index(t));
                    if let Some(row) = row {
                        self.place_take(index as u32, row as u32, at, chans);
                        placed = true;
                    }
                }
            } else if i == 0 {
                self.current = Some(index);
            }
        }
        // All the takes' clips: one undo step.
        if let (true, Some(before), Some(p)) = (placed, before, self.multi.project.as_mut()) {
            p.commit("Record", before);
        }
        self.program = None;
        notes.join("\n")
    }

    /// Places take `doc` on track `row` at `at` (no undo step of its own:
    /// the recording is one); many plain inputs spread left to right.
    fn place_take(&mut self, doc: u32, row: u32, at: f64, chans: usize) {
        let Some(d) = self.docs.get(doc as usize) else { return };
        let (name, dur, rate, id) = (d.name.clone(), d.duration(), d.rate(), d.id);
        let Some(p) = self.multi.project.as_mut() else { return };
        let media = p.media_for(&name, None, dur, rate, chans as u16);
        let Some(tid) = p.session.tracks.get(row as usize).map(|t| t.id) else { return };
        if let Some(c) = p.session.add_clip(tid, media, at) {
            if chans > 2 {
                if let Some((ti, ci)) = p.session.find_clip(c) {
                    p.session.tracks[ti].clips[ci].props.channel_map = Some(inputs_map(chans));
                }
            }
            p.select(Some(c));
        }
        self.multi.media_docs.insert(media, id);
    }

    /// Writes a take's file in the background (FLAC, 24-bit; WAV past
    /// eight channels); the file takes its path when it is written.
    fn save_take(&mut self, doc: u64) {
        let Some(dir) = self.recording.dir.clone() else { return };
        let Some(d) = self.docs.iter().find(|d| d.id == doc) else { return };
        let buf = d.buf().clone();
        let _ = std::fs::create_dir_all(&dir);
        let stamp = std::time::SystemTime::now()
            .duration_since(std::time::UNIX_EPOCH)
            .map(|d| d.as_millis())
            .unwrap_or(0);
        let ext = if buf.num_channels() > 8 { "wav" } else { "flac" };
        let path = dir.join(format!("Recording {stamp}-{}.{ext}", self.recording.count));
        let (tx, rx) = channel();
        let p = path.clone();
        std::thread::spawn(move || {
            use af2_io::export::{self, Container, Options, SampleFormat};
            let opts = Options {
                container: Container::from_path(&p).unwrap_or(Container::Wav),
                format: SampleFormat::I24,
                dither: false,
                ..Options::default()
            };
            let r = export::export_buffer(&p, &buf, &opts, &export::Meta::default()).map(|_| ());
            let _ = tx.send(r);
        });
        self.recording.saves.push((doc, path, rx));
    }

    /// Take files that finished writing: the file takes its path (so a
    /// session can point at it). Returns a problem to tell, or "".
    pub(crate) fn poll_takes(&mut self) -> (bool, String) {
        let mut left = Vec::new();
        let mut changed = false;
        let mut msg = String::new();
        for (doc, path, rx) in std::mem::take(&mut self.recording.saves) {
            match rx.try_recv() {
                Ok(Ok(())) => {
                    if let Some(d) = self.docs.iter_mut().find(|d| d.id == doc) {
                        if d.path.is_none() {
                            d.path = Some(path);
                            d.dirty = false;
                            changed = true;
                        }
                    }
                }
                Ok(Err(e)) => msg = format!("The recording could not be saved: {e}"),
                Err(TryRecvError::Empty) => left.push((doc, path, rx)),
                Err(TryRecvError::Disconnected) => msg = "The recording could not be saved.".into(),
            }
        }
        self.recording.saves = left;
        (changed, msg)
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    fn take(rate: u32, secs: f64, ch: usize) -> AudioBuffer {
        let n = (rate as f64 * secs) as usize;
        let mut b = AudioBuffer::new(rate, ch, n);
        b.channels[0].iter_mut().for_each(|s| *s = 0.25);
        b
    }

    #[test]
    fn sources_round_trip_their_saved_form() {
        for s in [
            RecordSource::Input,
            RecordSource::SystemExceptSelf,
            RecordSource::System(None),
            RecordSource::Channels(InputPick { device: Some("USB".into()), channels: vec![0, 1] }),
            RecordSource::Channels(InputPick::whole(None)),
        ] {
            assert_eq!(parse_source(&source_line(&s)), Some(s.clone()), "{}", source_line(&s));
        }
        assert!(parse_source("channels\tx\t0,1,2").is_none());
        assert!(!rec_sources().is_empty(), "at least the default input");
    }

    #[test]
    fn a_take_goes_into_the_open_file() {
        let mut e = crate::new_editor_for_tests();
        e.new_document(8000, 2);
        let id = e.doc_id(0) as u64;
        let msg = e.finish_takes(vec![(take(8000, 1.0, 2), RecordSource::Input, None)], Some(Target::File(id, 0.0)));
        assert!(msg.is_empty(), "{msg}");
        assert!((e.duration() - 1.0).abs() < 1e-6);
        assert_eq!(e.undo_label(), "Record");
        assert_eq!(e.doc_count(), 1);
    }

    #[test]
    fn takes_land_on_the_armed_tracks_as_one_step_and_are_saved() {
        let dir = std::env::temp_dir().join(format!("af2qt-rec-{}", std::process::id()));
        let mut e = crate::new_editor_for_tests();
        e.rec_set_dir(dir.to_str().unwrap());
        e.set_multitrack(true);
        let tracks: Vec<u64> = e.mt_tracks().iter().map(|t| t.id).collect();
        assert!(e.mt_set_armed(tracks[0], true));
        assert!(e.mt_set_armed(tracks[2], true));
        assert!(e.rec_set_track_line(tracks[2], "system"));
        assert_eq!(e.rec_track_line(tracks[2]), "system");
        e.mt_set_cursor(1.5);
        let (target, sources) = e.plan_recording().unwrap();
        assert_eq!(target, Target::Tracks(1.5));
        assert_eq!(sources, vec![RecordSource::Input, RecordSource::SystemExceptSelf]);
        let before = e.mt_undo_label();
        // One stereo take with one side silent: kept mono.
        let msg = e.finish_takes(
            vec![
                (take(48_000, 1.0, 2), RecordSource::Input, None),
                (take(48_000, 0.5, 2), RecordSource::SystemExceptSelf, Some("fell back".into())),
            ],
            Some(target),
        );
        assert!(msg.contains("fell back"), "{msg}");
        let clips = e.mt_clips();
        assert_eq!(clips.len(), 2);
        assert!(clips.iter().all(|c| (c.start - 1.5).abs() < 1e-9));
        assert_eq!(clips[0].channels, 1, "one-sided stereo kept mono");
        assert_eq!(e.mt_undo_label(), "Record");
        e.mt_undo();
        assert!(e.mt_clips().is_empty(), "one step");
        assert_eq!(e.mt_undo_label(), before);
        // The take files are written in the background.
        for _ in 0..400 {
            e.poll_takes();
            if (0..e.doc_count()).all(|i| !e.doc_path(i).is_empty()) {
                break;
            }
            std::thread::sleep(std::time::Duration::from_millis(5));
        }
        assert!((0..e.doc_count()).all(|i| std::path::Path::new(&e.doc_path(i)).exists()));
        // Nothing armed nor selected: an error.
        e.mt_set_armed(tracks[0], false);
        e.mt_set_armed(tracks[2], false);
        e.mt_select_track(-1);
        assert!(e.plan_recording().is_err());
        let _ = std::fs::remove_dir_all(&dir);
    }
}
