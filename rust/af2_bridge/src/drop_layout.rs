// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.
// Adapted from AudiForm 2's app/src/sessions.rs (layout_drop, place_batch,
// expand_paths, natural_cmp, strip_speaker_number), © The Audiform2
// contributors, GPL-3.0-or-later. That file leans on upstream's app state
// throughout, so the pieces a drop on the Multitrack needs are copied here.

//! Where files dropped on the Multitrack land, for the ghost that follows
//! the pointer while they are dragged (src/multitrack/MultitrackView) and
//! for the drop itself, so both agree.

use std::path::{Path, PathBuf};

use af2_core::TrackKind;

use crate::{ffi, Editor};

/// Folders are searched this deep, for at most this many files (upstream's
/// MAX_DEPTH / MAX_FILES).
const MAX_DEPTH: usize = 8;
const MAX_FILES: usize = 5_000;

/// Where an imported file goes: an existing track (by index) or the k-th
/// new track added below the last (upstream's `Lane`).
#[derive(Debug, Clone, Copy, PartialEq)]
pub enum Lane {
    Track(usize),
    New(usize),
}

#[derive(Debug, Clone, Copy, PartialEq)]
pub struct Placement {
    pub lane: Lane,
    pub start: f64,
}

/// Where files dropped on the Multitrack land (upstream's
/// `sessions::layout_drop`, unchanged).
///
/// `lengths` are the files' lengths in seconds, in order; `audio` says
/// for each track whether it takes audio clips; `target` is the track
/// under the pointer (None: below the last track); `at` is the drop time.
///
/// Without Alt: one per track, all from `at`. The first goes on the
/// target track, the rest on the audio tracks below it in order, then on
/// new tracks. With Alt: one after another on the target track from `at`.
/// A target that cannot take audio (a bus or MIDI track), or none, means
/// new tracks.
pub fn layout_drop(lengths: &[f64], audio: &[bool], target: Option<usize>, at: f64, alt: bool) -> Vec<Placement> {
    let at = at.max(0.0);
    let first = target.filter(|&i| audio.get(i).copied().unwrap_or(false));
    if alt {
        let lane = first.map_or(Lane::New(0), Lane::Track);
        let mut t = at;
        return lengths
            .iter()
            .map(|len| {
                let p = Placement { lane, start: t };
                t += len.max(0.0);
                p
            })
            .collect();
    }
    let mut lanes = Vec::new();
    if let Some(f) = first {
        lanes.push(Lane::Track(f));
        lanes.extend((f + 1..audio.len()).filter(|&i| audio[i]).map(Lane::Track));
    }
    let mut new = 0;
    (0..lengths.len())
        .map(|i| {
            let lane = lanes.get(i).copied().unwrap_or_else(|| {
                new += 1;
                Lane::New(new - 1)
            });
            Placement { lane, start: at }
        })
        .collect()
}

/// A track name from a file name: no extension, and no leading speaker
/// number ("1-name.flac" becomes "name"); upstream's `strip_speaker_number`.
/// A drop with session files in it: they go first, one per track as
/// [`layout_drop`] lays files without Alt (a session's length is known
/// only once its mix is rendered), and the audio files follow from the
/// lane after them. Returns the sessions' lanes and the target for the
/// audio (None: new tracks after the sessions' own). Upstream's
/// `sessions::split_drop` (AudiFormer/AudiForm2#27).
pub fn split_drop(sessions: usize, audio: &[bool], target: Option<usize>) -> (Vec<Lane>, Option<usize>) {
    let mut lanes: Vec<Lane> = layout_drop(&vec![0.0; sessions + 1], audio, target, 0.0, false)
        .into_iter()
        .map(|p| p.lane)
        .collect();
    let next = match lanes.pop() {
        Some(Lane::Track(i)) => Some(i),
        _ => None,
    };
    (lanes, next)
}

pub fn strip_speaker_number(file_name: &str) -> String {
    let stem = Path::new(file_name).file_stem().and_then(|s| s.to_str()).unwrap_or(file_name);
    let digits = stem.bytes().take_while(u8::is_ascii_digit).count();
    if (1..=3).contains(&digits) {
        let rest = &stem[digits..];
        let name = rest.trim_start_matches([' ', '-', '_', '.']);
        if name.len() < rest.len() && !name.trim().is_empty() {
            return name.to_string();
        }
    }
    stem.to_string()
}

/// Orders names the way people count: "2 guest" before "10 guest",
/// letters without regard to case (upstream's `natural_cmp`).
pub fn natural_cmp(a: &str, b: &str) -> std::cmp::Ordering {
    use std::cmp::Ordering;
    let (a, b) = (a.to_lowercase(), b.to_lowercase());
    let (mut x, mut y) = (a.as_bytes(), b.as_bytes());
    loop {
        match (x.first(), y.first()) {
            (None, None) => return Ordering::Equal,
            (None, _) => return Ordering::Less,
            (_, None) => return Ordering::Greater,
            (Some(p), Some(q)) if p.is_ascii_digit() && q.is_ascii_digit() => {
                let n = x.iter().take_while(|c| c.is_ascii_digit()).count();
                let m = y.iter().take_while(|c| c.is_ascii_digit()).count();
                let (dx, dy) = (&x[..n], &y[..m]);
                let tx = dx.iter().skip_while(|&&c| c == b'0').count();
                let ty = dy.iter().skip_while(|&&c| c == b'0').count();
                let o = tx.cmp(&ty).then_with(|| dx[n - tx..].cmp(&dy[m - ty..])).then_with(|| n.cmp(&m));
                if o != Ordering::Equal {
                    return o;
                }
                x = &x[n..];
                y = &y[m..];
            }
            (Some(p), Some(q)) => {
                if p != q {
                    return p.cmp(q);
                }
                x = &x[1..];
                y = &y[1..];
            }
        }
    }
}

fn file_name(p: &Path) -> String {
    p.file_name().map(|n| n.to_string_lossy().to_string()).unwrap_or_default()
}

fn ext_of(p: &Path) -> String {
    p.extension().and_then(|e| e.to_str()).unwrap_or("").to_ascii_lowercase()
}

/// A file the app reads as audio, by its extension.
pub fn is_audio_path(p: &Path) -> bool {
    af2_io::EXTENSIONS.contains(&ext_of(p).as_str())
}

/// A session file (.audfrm, .sesx, ...), by its extension.
pub fn is_session_path(p: &Path) -> bool {
    af2_upstream_app::sessions::is_session_ext(&ext_of(p))
}

/// The audio files among dropped paths, folders searched (up to
/// [`MAX_DEPTH`] deep, at most [`MAX_FILES`]), each folder's files in
/// natural name order, duplicates left out. Sessions are returned apart
/// (upstream's `expand_paths`; `folders` false leaves folders out, for the
/// ghost while dragging: they are searched once they land).
pub fn expand_paths(paths: &[PathBuf], folders: bool) -> (Vec<PathBuf>, Vec<PathBuf>) {
    let mut audio: Vec<PathBuf> = Vec::new();
    let mut sessions = Vec::new();
    fn walk(p: &Path, depth: usize, audio: &mut Vec<PathBuf>, sessions: &mut Vec<PathBuf>) {
        if audio.len() >= MAX_FILES {
            return;
        }
        if p.is_dir() {
            if depth >= MAX_DEPTH {
                return;
            }
            let mut kids: Vec<PathBuf> = std::fs::read_dir(p).into_iter().flatten().flatten().map(|e| e.path()).collect();
            kids.sort_by(|a, b| natural_cmp(&file_name(a), &file_name(b)));
            for k in kids {
                walk(&k, depth + 1, audio, sessions);
            }
            return;
        }
        if is_session_path(p) {
            sessions.push(p.to_path_buf());
        } else if is_audio_path(p) && !audio.iter().any(|a| a == p) {
            audio.push(p.to_path_buf());
        }
    }
    // Loose files in natural order (a file manager hands them over in the
    // order they were picked); folders keep their place after them.
    let mut loose: Vec<&PathBuf> = paths.iter().filter(|p| !p.is_dir()).collect();
    loose.sort_by(|a, b| natural_cmp(&file_name(a), &file_name(b)));
    for p in loose {
        walk(p, 0, &mut audio, &mut sessions);
    }
    if folders {
        for p in paths.iter().filter(|p| p.is_dir()) {
            walk(p, 0, &mut audio, &mut sessions);
        }
    }
    audio.truncate(MAX_FILES);
    (audio, sessions)
}

/// For the C++ side: the audio files and sessions among `paths`.
pub fn drop_expand(paths: &[String], folders: bool) -> ffi::DropFiles {
    let paths: Vec<PathBuf> = paths.iter().map(PathBuf::from).collect();
    let (audio, sessions) = expand_paths(&paths, folders);
    let s = |v: Vec<PathBuf>| v.into_iter().map(|p| p.to_string_lossy().into_owned()).collect();
    ffi::DropFiles { audio: s(audio), sessions: s(sessions) }
}

impl Editor {
    fn track_takes_audio(&self) -> Vec<bool> {
        self.multi
            .project
            .as_ref()
            .map(|p| p.session.tracks.iter().map(|t| t.kind == TrackKind::Audio).collect())
            .unwrap_or_default()
    }

    /// [`layout_drop`] over the open session's tracks; `target` is a track
    /// row (negative or past the last: none).
    pub(crate) fn mt_layout_drop(&self, lengths: &[f64], target: i32, at: f64, alt: bool) -> Vec<ffi::DropPlace> {
        let audio = self.track_takes_audio();
        let target = usize::try_from(target).ok().filter(|&t| t < audio.len());
        layout_drop(lengths, &audio, target, at, alt)
            .into_iter()
            .map(|p| match p.lane {
                Lane::Track(i) => ffi::DropPlace { track: i as i32, new_track: -1, start: p.start },
                Lane::New(k) => ffi::DropPlace { track: -1, new_track: k as i32, start: p.start },
            })
            .collect()
    }

    /// [`split_drop`] over the open session's tracks: where `sessions`
    /// session files go (start 0), and the track row the audio starts on
    /// (-1: new tracks after the sessions' own).
    pub(crate) fn mt_split_drop(&self, sessions: u32, target: i32) -> ffi::DropSplit {
        let audio = self.track_takes_audio();
        let target = usize::try_from(target).ok().filter(|&t| t < audio.len());
        let (lanes, next) = split_drop(sessions as usize, &audio, target);
        ffi::DropSplit {
            sessions: lanes
                .into_iter()
                .map(|l| match l {
                    Lane::Track(i) => ffi::DropPlace { track: i as i32, new_track: -1, start: 0.0 },
                    Lane::New(k) => ffi::DropPlace { track: -1, new_track: k as i32, start: 0.0 },
                })
                .collect(),
            audio_track: next.map_or(-1, |i| i as i32),
        }
    }

    /// Places open files `docs` as [`layout_drop`] lays them out, new
    /// tracks made as needed (named after their first file), as one undo
    /// step (upstream's `place_batch`). False when nothing was placed.
    pub(crate) fn mt_place_docs(&mut self, docs: &[u32], target: i32, at: f64, alt: bool) -> bool {
        // (name, path, duration, rate, channels, id) of each file that has audio.
        let files: Vec<_> = docs
            .iter()
            .filter_map(|&d| self.docs.get(d as usize))
            .map(|d| (d.name.clone(), d.path.clone(), d.duration(), d.rate(), d.channels() as u16, d.id))
            .filter(|f| f.2 > 0.0)
            .collect();
        if files.is_empty() || self.multi.project.is_none() {
            return false;
        }
        let audio = self.track_takes_audio();
        let target = usize::try_from(target).ok().filter(|&t| t < audio.len());
        let lengths: Vec<f64> = files.iter().map(|f| f.2).collect();
        let placements = layout_drop(&lengths, &audio, target, at, alt);
        let p = self.multi.project.as_mut().unwrap();
        let before = p.session.clone();
        let tracks: Vec<_> = p.session.tracks.iter().map(|t| t.id).collect();
        let mut new_tracks = Vec::new();
        let mut last = None;
        for ((name, path, dur, rate, ch, id), pl) in files.iter().zip(placements) {
            let track = match pl.lane {
                Lane::Track(i) => tracks[i],
                Lane::New(k) => {
                    while new_tracks.len() <= k {
                        let t = p.session.add_track_of(TrackKind::Audio);
                        let short = strip_speaker_number(name);
                        if let Some(tr) = p.session.track_mut(t) {
                            if !short.is_empty() {
                                tr.name = short;
                            }
                        }
                        new_tracks.push(t);
                    }
                    new_tracks[k]
                }
            };
            // A file with no path yet gets its own media, linked by document.
            let existing = self.multi.media_docs.iter().find(|(_, d)| **d == *id).map(|(m, _)| *m);
            let media = match (existing, path) {
                (Some(m), None) => m,
                _ => p.media_for(name, path.clone(), *dur, *rate, *ch),
            };
            self.multi.media_docs.insert(media, *id);
            let start = pl.start.max(0.0);
            if let Some(c) = p.session.add_clip(track, media, start) {
                // On top of whatever it lands over.
                if let Some(ti) = p.session.track_index(track) {
                    af2_appcore::overlap::restack(&mut p.session.tracks[ti].clips, c, &[]);
                }
                last = Some(c);
            }
            // A video's picture goes on the video track, its sound here.
            if let Some(path) = path {
                af2_upstream_app::video::glue::take_from_placed(&mut p.session, path, start);
            }
        }
        if last.is_none() && new_tracks.is_empty() {
            return false;
        }
        p.select(last);
        let label = if files.len() == 1 { "Add clip".to_string() } else { format!("Add {} clips", files.len()) };
        p.commit(&label, before);
        self.mt_edited(true)
    }

    /// An open file's sound in `buckets` (min, max) pairs over its whole
    /// length, its channels together, for the ghost of a file dragged
    /// from the Files panel.
    pub(crate) fn mt_doc_peek(&self, doc: u32, buckets: u32) -> Vec<f32> {
        let Some(d) = self.docs.get(doc as usize) else { return Vec::new() };
        let n = buckets.max(1) as usize;
        let frames = d.frames();
        let mut out = Vec::with_capacity(2 * n);
        for i in 0..n {
            let (a, b) = (i * frames / n, ((i + 1) * frames / n).max(i * frames / n + 1).min(frames));
            if a >= b {
                out.extend([f32::NAN, f32::NAN]);
                continue;
            }
            let (mut lo, mut hi) = (f32::MAX, f32::MIN);
            for ch in 0..d.channels() {
                let (l, h) = d.min_max(ch, a, b);
                lo = lo.min(l);
                hi = hi.max(h);
            }
            out.extend([lo, hi]);
        }
        out
    }

    /// The open file read from `path`, or -1.
    pub(crate) fn doc_index_for_path(&self, path: &str) -> i32 {
        let p = Path::new(path);
        self.docs.iter().position(|d| d.path.as_deref() == Some(p)).map_or(-1, |i| i as i32)
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    fn lanes(p: &[Placement]) -> Vec<Lane> {
        p.iter().map(|p| p.lane).collect()
    }

    // Upstream's own tests of layout_drop (sessions.rs), unchanged.
    #[test]
    fn several_files_go_one_per_track_from_the_drop_time() {
        // Tracks: audio, audio, bus, audio. Drop three on track 0 at 5 s.
        let audio = [true, true, false, true];
        let p = layout_drop(&[10.0, 20.0, 30.0], &audio, Some(0), 5.0, false);
        assert_eq!(lanes(&p), [Lane::Track(0), Lane::Track(1), Lane::Track(3)]);
        assert!(p.iter().all(|p| p.start == 5.0));
        // More files than audio tracks below: new tracks after them.
        let p = layout_drop(&[1.0; 5], &audio, Some(1), 0.0, false);
        assert_eq!(lanes(&p), [Lane::Track(1), Lane::Track(3), Lane::New(0), Lane::New(1), Lane::New(2)]);
        // Tracks above the drop are never used.
        let p = layout_drop(&[1.0, 1.0], &audio, Some(3), 2.0, false);
        assert_eq!(lanes(&p), [Lane::Track(3), Lane::New(0)]);
    }

    #[test]
    fn alt_puts_them_one_after_another_on_one_track() {
        let audio = [true, true];
        let p = layout_drop(&[10.0, 20.0, 30.0], &audio, Some(1), 5.0, true);
        assert_eq!(lanes(&p), [Lane::Track(1); 3]);
        let starts: Vec<f64> = p.iter().map(|p| p.start).collect();
        assert_eq!(starts, [5.0, 15.0, 35.0]);
        // Below the last track: one new track.
        let p = layout_drop(&[1.0, 2.0], &audio, None, 0.0, true);
        assert_eq!(lanes(&p), [Lane::New(0); 2]);
        assert_eq!(p[1].start, 1.0);
    }

    #[test]
    fn a_drop_below_the_tracks_or_on_a_bus_makes_new_tracks() {
        let audio = [true, false];
        let p = layout_drop(&[1.0, 1.0], &audio, None, 3.0, false);
        assert_eq!(lanes(&p), [Lane::New(0), Lane::New(1)]);
        let p = layout_drop(&[1.0, 1.0], &audio, Some(1), 3.0, false);
        assert_eq!(lanes(&p), [Lane::New(0), Lane::New(1)]);
        let p = layout_drop(&[1.0, 1.0], &audio, Some(1), 3.0, true);
        assert_eq!(lanes(&p), [Lane::New(0), Lane::New(0)]);
        // One file, either way, lands at the drop point (never before 0).
        for alt in [false, true] {
            let p = layout_drop(&[4.0], &[true], Some(0), -2.0, alt);
            assert_eq!(p, [Placement { lane: Lane::Track(0), start: 0.0 }]);
        }
    }

    #[test]
    fn session_files_take_the_first_lanes_and_audio_follows() {
        // Tracks: audio, bus, audio, audio.
        let audio = [true, false, true, true];
        let (lanes, next) = split_drop(1, &audio, Some(0));
        assert_eq!(lanes, [Lane::Track(0)]);
        assert_eq!(next, Some(2), "the audio starts on the next audio track");
        let (lanes, next) = split_drop(2, &audio, Some(2));
        assert_eq!(lanes, [Lane::Track(2), Lane::Track(3)]);
        assert_eq!(next, None, "then new tracks");
        let (lanes, next) = split_drop(2, &audio, None);
        assert_eq!(lanes, [Lane::New(0), Lane::New(1)]);
        assert_eq!(next, None);
        let (lanes, next) = split_drop(0, &audio, Some(0));
        assert!(lanes.is_empty());
        assert_eq!(next, Some(0), "no sessions: the audio lands as before");
    }

    #[test]
    fn track_names_and_natural_order() {
        assert_eq!(strip_speaker_number("1-name.flac"), "name");
        assert_eq!(strip_speaker_number("02 - Guest.wav"), "Guest");
        assert_eq!(strip_speaker_number("2026-11-19 call.wav"), "2026-11-19 call");
        let mut v = vec!["10 b.wav", "2 a.wav", "1 c.wav"];
        v.sort_by(|a, b| natural_cmp(a, b));
        assert_eq!(v, ["1 c.wav", "2 a.wav", "10 b.wav"]);
    }

    #[test]
    fn expand_sorts_loose_files_and_searches_folders_only_when_asked() {
        let dir = std::env::temp_dir().join(format!("af2_drop_expand_{}", std::process::id()));
        let sub = dir.join("sub");
        std::fs::create_dir_all(&sub).unwrap();
        for f in ["10 b.wav", "2 a.flac", "notes.txt", "s.audfrm"] {
            std::fs::write(dir.join(f), b"x").unwrap();
        }
        std::fs::write(sub.join("in.mp3"), b"x").unwrap();
        let loose: Vec<PathBuf> =
            ["10 b.wav", "2 a.flac", "notes.txt", "s.audfrm"].iter().map(|f| dir.join(f)).chain([sub.clone()]).collect();
        let (audio, sessions) = expand_paths(&loose, false);
        assert_eq!(audio, [dir.join("2 a.flac"), dir.join("10 b.wav")]);
        assert_eq!(sessions, [dir.join("s.audfrm")]);
        let (audio, _) = expand_paths(&loose, true);
        assert_eq!(audio.last(), Some(&sub.join("in.mp3")));
        std::fs::remove_dir_all(&dir).ok();
    }
}
