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
//!
//! While recording onto tracks, R on a track punches it in or out
//! (upstream 2.5.2's `record_input::punch`): armed, it records from that
//! moment; disarmed, its recording ends there. A track on an input not
//! being recorded adds that input to the running take, lined up with the
//! rest. Stopping places the takes at once; a take at another rate than
//! the session's is converted in the background with its file.

use std::path::PathBuf;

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

/// A take file being written: (document, path, result: the take at the
/// session's rate when it had to be converted).
type TakeSave = (u64, PathBuf, crate::jobs::Handle<Option<AudioBuffer>>);

/// A track's stretch of a running take, from arming it (R) while
/// recording to disarming it: seconds into take `take`.
#[derive(Debug, Clone, PartialEq)]
struct Punch {
    take: usize,
    track: TrackId,
    from: f64,
    to: Option<f64>,
}

#[derive(Default)]
pub struct Recording {
    /// The source by the Record button (the default for the Waveform
    /// editor and every track without its own).
    pub default: Option<RecordSource>,
    target: Option<Target>,
    /// Per take (in source order), the tracks it goes to...
    plan: Vec<Vec<TrackId>>,
    /// ...each take's source, in the same order.
    plan_sources: Vec<RecordSource>,
    /// Tracks armed or disarmed while the take ran: each gets only its
    /// stretch of the take.
    punches: Vec<Punch>,
    /// Where take files are written.
    pub dir: Option<PathBuf>,
    /// Take files being written: (document, path, result).
    saves: Vec<TakeSave>,
    /// Takes made so far (for their names).
    count: usize,
    /// What a punch had to tell.
    message: String,
    /// --- bugs-transport: the device the default input was opened as,
    /// when the system default wouldn't open (see `start_with_fallback`).
    input_fallback: Option<RecordSource>,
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

/// --- p2-trans: where the default input is taken from when it won't open
/// (Linux): the sound server's own ALSA devices.
fn fallback_inputs() -> [RecordSource; 2] {
    ["pipewire", "pulse"].map(|name| RecordSource::Channels(InputPick::whole(Some(name.to_string()))))
}

/// Adds `src` to a running recording with `add`; the default input, when
/// it won't open on Linux, falls back as at the start of the recording
/// (not to a device already in `taken`). Returns the take's index and the
/// device opened in the input's place.
fn add_with_fallback(
    src: &RecordSource,
    taken: &[RecordSource],
    mut add: impl FnMut(&RecordSource) -> Result<usize, String>,
) -> Result<(usize, Option<RecordSource>), String> {
    let err = match add(src) {
        Ok(i) => return Ok((i, None)),
        Err(e) => e,
    };
    if !cfg!(target_os = "linux") || *src != RecordSource::Input {
        return Err(err);
    }
    for alt in fallback_inputs() {
        if taken.contains(&alt) {
            continue;
        }
        if let Ok(i) = add(&alt) {
            return Ok((i, Some(alt)));
        }
    }
    Err(err)
}
// --- end p2-trans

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
            .is_some_and(|p| p.edit_track(track, "Track Input", |t| t.record_from = value))
    }

    pub(crate) fn source_for(&self, track: TrackId) -> RecordSource {
        parse_source(&self.rec_track_line(track))
            .filter(|_| !self.rec_track_line(track).is_empty())
            .unwrap_or_else(|| self.default_source())
    }

    pub(crate) fn mt_set_armed(&mut self, track: u64, on: bool) -> bool {
        let ok = self
            .multi
            .project
            .as_mut()
            .is_some_and(|p| p.edit_track(track, "Arm", |t| t.armed = on));
        // While recording onto tracks, R punches an audio track in or out.
        let audio = self
            .multi
            .project
            .as_ref()
            .and_then(|p| p.session.tracks.iter().find(|t| t.id == track))
            .is_some_and(|t| t.kind == TrackKind::Audio);
        if ok && audio && self.recording_onto_tracks().is_some() {
            self.recording.message = self.punch(track, on);
            self.program = None;
            self.refresh_program();
        }
        ok
    }

    /// What the last punch had to tell ("" nothing), once.
    pub(crate) fn rec_take_message(&mut self) -> String {
        std::mem::take(&mut self.recording.message)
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
            self.recording.plan_sources = vec![self.default_source()];
            self.recording.punches.clear();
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
        self.recording.plan_sources = plan.iter().map(|(s, _)| s.clone()).collect();
        self.recording.punches.clear();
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
            self.start_with_fallback(&sources)?;
        }
        if midi {
            self.midi_record_start();
        }
        self.recording.target = Some(target);
        if let Target::Tracks(at) = target {
            // --- bugs-transport: recording never stops at the session's
            // end (upstream's plan_for), nor starts anywhere but `at`.
            self.stop_sent = false;
            self.refresh_program();
            if let Some(e) = &mut self.engine {
                e.play_plan(at.max(0.0), af2_engine::Plan::default());
            }
            self.auto_stop();
            self.auto_start(at);
        }
        Ok(())
    }

    /// --- bugs-transport: starts the recorders. When the default input
    /// won't open on Linux, it is taken from the sound server's own ALSA
    /// devices ("pipewire", then "pulse"), as playback does
    /// (`prefs::open_engine_with_fallback`); its takes still count as the
    /// default input's.
    fn start_with_fallback(&mut self, sources: &[RecordSource]) -> Result<(), String> {
        self.recording.input_fallback = None;
        let e = self.engine.as_mut().unwrap();
        let first = e.start_recording_from(sources);
        if first.is_ok() || !cfg!(target_os = "linux") || !sources.contains(&RecordSource::Input) {
            return first;
        }
        for alt in fallback_inputs() {
            if sources.contains(&alt) {
                continue;
            }
            let swapped: Vec<RecordSource> =
                sources.iter().map(|s| if *s == RecordSource::Input { alt.clone() } else { s.clone() }).collect();
            if e.start_recording_from(&swapped).is_ok() {
                self.recording.input_fallback = Some(alt);
                return Ok(());
            }
        }
        first
    }

    /// Stops recording; the takes land. Returns what to tell the user.
    pub(crate) fn record_stop(&mut self) -> String {
        let stop_at = self.position();
        // What was recorded over is heard again (see `heard_session`).
        self.program = None;
        let Some(e) = &mut self.engine else { return String::new() };
        let takes = if e.is_recording() { e.stop_recording_all() } else { Vec::new() };
        e.stop();
        self.stop_sent = true;
        let midi = self.midi_record_stop(stop_at);
        let target = self.recording.target.take();
        if takes.is_empty() && midi > 0 {
            return String::new();
        }
        let fallback = self.recording.input_fallback.take();
        let takes = takes
            .into_iter()
            .map(|t| {
                let source = if Some(&t.source) == fallback.as_ref() { RecordSource::Input } else { t.source };
                (t.buf, source, t.note)
            })
            .collect();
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
        let punches = std::mem::take(&mut self.recording.punches);
        self.recording.plan_sources.clear();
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
            // A take at another rate than the session's is converted with
            // its file, in the background (seconds for a long take, which
            // froze the window when Stop did it); until then the clip
            // plays at the take's own rate.
            let convert = (to_tracks && session_rate > 0 && buf.rate != session_rate && buf.frames() > 0)
                .then_some(session_rate);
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
            self.save_take(id, convert);
            if let Some(Target::Tracks(at)) = target {
                let whole = plan.get(i).map(Vec::as_slice).unwrap_or(&[]).iter().map(|&t| (t, 0.0, None));
                let parts = punches.iter().filter(|p| p.take == i).map(|p| (p.track, p.from, p.to));
                for (t, from, to) in whole.chain(parts).collect::<Vec<_>>() {
                    let row = self.multi.project.as_ref().and_then(|p| p.session.track_index(t));
                    if let Some(row) = row {
                        self.place_take(index as u32, row as u32, at, chans, from, to);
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
    /// A punched track (`from` > 0 or `to` set: seconds into the take)
    /// gets only its stretch of it.
    fn place_take(&mut self, doc: u32, row: u32, at: f64, chans: usize, from: f64, to: Option<f64>) {
        let Some(d) = self.docs.get(doc as usize) else { return };
        let (name, dur, rate, id) = (d.name.clone(), d.duration(), d.rate(), d.id);
        let Some(p) = self.multi.project.as_mut() else { return };
        let media = p.media_for(&name, None, dur, rate, chans as u16);
        let Some(tid) = p.session.tracks.get(row as usize).map(|t| t.id) else { return };
        if let Some(c) = p.session.add_clip(tid, media, at + from) {
            if let Some((ti, ci)) = p.session.find_clip(c) {
                let c = &mut p.session.tracks[ti].clips[ci];
                if from > 0.0 || to.is_some() {
                    let end = to.unwrap_or(c.length).min(c.length);
                    c.offset = from.min(c.length);
                    c.length = (end - c.offset).max(0.0);
                }
                if chans > 2 {
                    c.props.channel_map = Some(inputs_map(chans));
                }
            }
            p.select(Some(c));
        }
        self.multi.media_docs.insert(media, id);
    }

    /// Writes a take's file in the background (FLAC, 24-bit; WAV past
    /// eight channels); the file takes its path when it is written.
    fn save_take(&mut self, doc: u64, convert: Option<u32>) {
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
        let p = path.clone();
        let name = path.file_name().map(|n| n.to_string_lossy().into_owned()).unwrap_or_default();
        // Quitting waits for it: a take cut short is a recording lost.
        use crate::jobs::{self, Class, OnQuit};
        let job = jobs::spawn_with(format!("Saving {name}"), Class::Io, OnQuit::Finish, None, move |ctx| {
            use af2_io::export::{self, Container, Options, SampleFormat};
            ctx.set_status("Saving the recording");
            let opts = Options {
                container: Container::from_path(&p).unwrap_or(Container::Wav),
                format: SampleFormat::I24,
                dither: false,
                ..Options::default()
            };
            let conv = convert.map(|r| fit_take((*buf).clone(), r, buf.num_channels()));
            let whole: &AudioBuffer = &buf;
            jobs::write_atomically(&p, |tmp| {
                export::export_buffer(tmp, conv.as_ref().unwrap_or(whole), &opts, &export::Meta::default())
            })
            .map(|_| conv)
        });
        self.recording.saves.push((doc, path, job));
    }

    /// Take files that finished writing: the file takes its path (so a
    /// session can point at it). Returns a problem to tell, or "".
    pub(crate) fn poll_takes(&mut self) -> (bool, String) {
        let mut left = Vec::new();
        let mut changed = false;
        let mut msg = String::new();
        for (doc, path, mut job) in std::mem::take(&mut self.recording.saves) {
            match job.try_take() {
                Some(Ok(conv)) => {
                    if let Some(b) = conv {
                        self.take_converted(doc, b);
                        changed = true;
                    }
                    if let Some(d) = self.docs.iter_mut().find(|d| d.id == doc) {
                        if d.path.is_none() {
                            d.path = Some(path);
                            d.dirty = false;
                            changed = true;
                        }
                    }
                }
                Some(Err(e)) => msg = format!("The recording could not be saved: {e}"),
                None => left.push((doc, path, job)),
            }
        }
        self.recording.saves = left;
        (changed, msg)
    }

    /// A take's buffer swapped for its copy at the session's rate (the
    /// same sound and length; not an undo step).
    fn take_converted(&mut self, doc: u64, b: AudioBuffer) {
        let rate = b.rate;
        if let Some(d) = self.docs.iter_mut().find(|d| d.id == doc) {
            let mut n = af2_appcore::Doc::new(d.path.clone(), b);
            n.id = d.id;
            n.name = std::mem::take(&mut d.name);
            n.dirty = d.dirty;
            *d = n;
        }
        if let Some(&m) = self.multi.media_docs.iter().find(|(_, &d)| d == doc).map(|(m, _)| m) {
            if let Some(p) = self.multi.project.as_mut() {
                if let Some(item) = p.session.media.iter_mut().find(|i| i.id == m) {
                    item.rate = rate;
                }
            }
        }
        self.program = None;
        if self.is_playing() {
            self.refresh_program();
        }
    }

    /// While recording onto tracks: each track take `i` goes to, with the
    /// stretch of it that is that track's (seconds into the take; None: on
    /// to the end). Tracks punched in or out with R have more than one, or
    /// part.
    pub(crate) fn spans_of_take(&self, i: usize) -> Vec<(TrackId, f64, Option<f64>)> {
        let r = &self.recording;
        let whole = r.plan.get(i).map(Vec::as_slice).unwrap_or(&[]).iter().map(|&t| (t, 0.0, None));
        let parts = r.punches.iter().filter(|p| p.take == i).map(|p| (p.track, p.from, p.to));
        whole.chain(parts).collect()
    }

    /// How many takes the running recording has.
    pub(crate) fn take_count(&self) -> usize {
        self.recording.plan.len()
    }

    /// Where the running recording onto tracks began (None: not recording
    /// onto tracks).
    pub(crate) fn recording_onto_tracks(&self) -> Option<f64> {
        match self.recording.target {
            Some(Target::Tracks(at)) if self.engine.as_ref().is_some_and(|e| e.is_recording()) => Some(at),
            _ => None,
        }
    }

    /// R on a track while recording onto tracks: armed, it records from
    /// now on (punch in); disarmed, its recording ends here (punch out).
    /// The take keeps running for the other tracks; each gets its stretch
    /// when recording stops. A track on an input not yet recorded adds
    /// that input to the running take. Returns what to tell ("" nothing).
    pub(crate) fn punch(&mut self, track: TrackId, on: bool) -> String {
        if self.recording_onto_tracks().is_none() {
            return String::new();
        }
        let now = self.recording_secs();
        if on {
            let src = self.source_for(track);
            if !self.recording.plan_sources.iter().any(|s| same_source(s, &src)) {
                let Some(e) = self.engine.as_mut() else { return String::new() };
                // --- p2-trans: the default input falls back as it does
                // when recording starts (`start_with_fallback`).
                match add_with_fallback(&src, &self.recording.plan_sources, |s| e.add_recording_source(s)) {
                    Ok((i, alt)) => {
                        if alt.is_some() {
                            self.recording.input_fallback = alt;
                        }
                        self.recording.add_take(i, src)
                    }
                    Err(err) => return format!("{}: {err}", src.label()),
                }
                // --- end p2-trans
            }
        }
        let src = self.source_for(track);
        if !self.recording.punch_at(track, &src, on, now) {
            return "That track's input isn't being recorded: it records from the next take.".into();
        }
        String::new()
    }
}

impl Recording {
    /// A source added to the running recording as take `i` (the engine
    /// numbers takes in the order sources were given, these last).
    fn add_take(&mut self, i: usize, source: RecordSource) {
        debug_assert_eq!(i, self.plan_sources.len());
        self.plan_sources.push(source);
        self.plan.push(Vec::new());
    }

    /// [`Editor::punch`] at `now` seconds into the take, for a track
    /// recording `src`; false when arming a track whose input is not
    /// being recorded.
    fn punch_at(&mut self, track: TrackId, src: &RecordSource, on: bool, now: f64) -> bool {
        if on {
            let Some(take) = self.plan_sources.iter().position(|s| same_source(s, src)) else {
                return false;
            };
            let already = self.plan[take].contains(&track)
                || self.punches.iter().any(|p| p.track == track && p.to.is_none());
            if !already {
                self.punches.push(Punch { take, track, from: now, to: None });
            }
        } else {
            for (take, ts) in self.plan.iter_mut().enumerate() {
                if let Some(k) = ts.iter().position(|&t| t == track) {
                    ts.remove(k);
                    self.punches.push(Punch { take, track, from: 0.0, to: Some(now) });
                }
            }
            for p in self.punches.iter_mut().filter(|p| p.track == track && p.to.is_none()) {
                p.to = Some(now);
            }
        }
        true
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    // --- p2-trans
    #[cfg(target_os = "linux")]
    #[test]
    fn a_punch_on_the_default_input_falls_back_as_recording_does() {
        let pw = RecordSource::Channels(InputPick::whole(Some("pipewire".into())));
        let pulse = RecordSource::Channels(InputPick::whole(Some("pulse".into())));
        let mut tried = Vec::new();
        let got = add_with_fallback(&RecordSource::Input, &[], |s| {
            tried.push(s.clone());
            if *s == pulse { Ok(3) } else { Err("busy".into()) }
        });
        assert_eq!(got, Ok((3, Some(pulse.clone()))));
        assert_eq!(tried, vec![RecordSource::Input, pw.clone(), pulse.clone()]);
        // A device already recorded isn't opened again in its place.
        let got = add_with_fallback(&RecordSource::Input, &[pw.clone(), pulse.clone()], |_| Err("busy".into()));
        assert_eq!(got, Err("busy".to_string()));
        // Any other source fails as it is.
        let mut n = 0;
        let got = add_with_fallback(&RecordSource::SystemExceptSelf, &[], |_| {
            n += 1;
            Err("no".into())
        });
        assert_eq!((got, n), (Err("no".to_string()), 1));
        assert_eq!(add_with_fallback(&RecordSource::Input, &[], |_| Ok(1)), Ok((1, None)));
    }
    // --- end p2-trans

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

    #[test]
    fn r_while_recording_punches_tracks_in_and_out() {
        let mut e = crate::new_editor_for_tests();
        e.set_multitrack(true);
        let tracks: Vec<u64> = e.mt_tracks().iter().map(|t| t.id).collect();
        let (t1, t2) = (tracks[0], tracks[1]);
        assert!(e.mt_set_armed(t1, true));
        let (target, sources) = e.plan_recording().unwrap();
        assert_eq!(sources, vec![RecordSource::Input]);
        let input = RecordSource::Input;
        // 2 s in: arm track 2. 5 s in: disarm track 1. 6 s: track 2 off,
        // 7 s: back on (a second clip).
        assert!(e.recording.punch_at(t2, &input, true, 2.0));
        assert!(e.recording.punch_at(t1, &input, false, 5.0));
        assert!(e.recording.punch_at(t2, &input, false, 6.0));
        assert!(e.recording.punch_at(t2, &input, true, 7.0));
        let mut spans = e.spans_of_take(0);
        spans.sort_by(|a, b| a.1.total_cmp(&b.1));
        assert_eq!(spans, vec![(t1, 0.0, Some(5.0)), (t2, 2.0, Some(6.0)), (t2, 7.0, None)]);
        // A track on an input not in the take: refused until it is added.
        let other = RecordSource::SystemExceptSelf;
        assert!(!e.recording.punch_at(tracks[2], &other, true, 3.0));
        e.recording.add_take(1, other.clone());
        assert!(e.recording.punch_at(tracks[2], &other, true, 3.0));
        assert_eq!(e.spans_of_take(1), vec![(tracks[2], 3.0, None)]);
        e.finish_takes(
            vec![(take(48_000, 8.0, 1), RecordSource::Input, None), (take(48_000, 8.0, 1), other, None)],
            Some(target),
        );
        let p = e.multi.project.as_ref().unwrap();
        let clips = |id: u64| {
            let mut v: Vec<(f64, f64, f64)> = p
                .session
                .tracks
                .iter()
                .find(|t| t.id == id)
                .unwrap()
                .clips
                .iter()
                .map(|c| (c.start, c.offset, c.length))
                .collect();
            v.sort_by(|a, b| a.0.total_cmp(&b.0));
            v
        };
        let near = |a: &[(f64, f64, f64)], b: &[(f64, f64, f64)]| {
            a.len() == b.len() && a.iter().zip(b).all(|(x, y)| (x.0 - y.0).abs() < 1e-6 && (x.1 - y.1).abs() < 1e-6 && (x.2 - y.2).abs() < 1e-3)
        };
        assert!(near(&clips(t1), &[(0.0, 0.0, 5.0)]), "{:?}", clips(t1));
        assert!(near(&clips(t2), &[(2.0, 2.0, 4.0), (7.0, 7.0, 1.0)]), "{:?}", clips(t2));
        assert!(near(&clips(tracks[2]), &[(3.0, 3.0, 5.0)]), "{:?}", clips(tracks[2]));
    }

    #[test]
    fn a_take_at_another_rate_is_placed_at_once_and_converted_behind() {
        let dir = std::env::temp_dir().join(format!("af2qt-rec-rate-{}", std::process::id()));
        let mut e = crate::new_editor_for_tests();
        e.rec_set_dir(dir.to_str().unwrap());
        e.set_multitrack(true);
        let rate = e.mt_rate();
        let other = if rate == 44_100 { 48_000 } else { 44_100 };
        let t = e.mt_tracks()[0].id;
        assert!(e.mt_set_armed(t, true));
        let (target, _) = e.plan_recording().unwrap();
        e.finish_takes(vec![(take(other, 2.0, 1), RecordSource::Input, None)], Some(target));
        let c = &e.mt_clips()[0];
        assert!((c.length - 2.0).abs() < 1e-3, "placed straight away");
        assert_eq!(e.docs.last().unwrap().rate(), other, "at its own rate until converted");
        for _ in 0..2000 {
            e.poll_takes();
            if e.recording.saves.is_empty() {
                break;
            }
            std::thread::sleep(std::time::Duration::from_millis(5));
        }
        let d = e.docs.last().unwrap();
        assert_eq!(d.rate(), rate, "converted to the session's rate");
        assert!((d.duration() - 2.0).abs() < 1e-3);
        assert!(d.path.as_ref().is_some_and(|p| p.exists()), "and saved");
        let _ = std::fs::remove_dir_all(&dir);
    }
}
