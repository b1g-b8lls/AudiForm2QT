// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.
// Adapted from AudiForm 2's app/src/video.rs (`VideoUi`, `current`,
// `frame`, `take_from_placed`, `row_shown` and the thumbnails kept per
// file), © The Audiform2 contributors, GPL-3.0-or-later.

//! The Video panel's and the video row's workings without their egui
//! drawing: which file and time the panel shows, telling the decoder
//! where the playhead is, the decoding scale (kept in `video_scale.txt`
//! in the data folder, as upstream), and the thumbnails along a video.
//! The decoding itself is upstream's own (the system's decoders, else an
//! installed ffmpeg), on its own threads.

use std::collections::HashMap;
use std::path::{Path, PathBuf};
use std::sync::{Arc, Mutex};

use af2_core::session::VideoTrack;
pub use af2_osdecode::video::{Frame, VideoInfo};

use super::{is_video_path, scale_path, thumbnails, Player, Scale, Thumbs, Want};
use crate::ui_stub::Context;

/// The scales offered, in order, with their labels ("1x", "0.5x", "0.25x").
pub const SCALES: [Scale; 3] = [Scale::Full, Scale::Half, Scale::Quarter];

pub fn scale_label(s: Scale) -> &'static str {
    s.label()
}

/// What the panel shows: the file and the time in it. In the Multitrack,
/// the session's video at the playhead (less where it starts); in the
/// Waveform editor, the open file when it is a video's sound.
pub fn current(
    multitrack: bool,
    video: Option<&VideoTrack>,
    doc_path: Option<&Path>,
    position: f64,
) -> Option<(PathBuf, f64)> {
    if multitrack {
        video.map(|v| (v.path.clone(), position - v.start))
    } else {
        let p = doc_path.filter(|p| is_video_path(p))?;
        Some((p.to_path_buf(), position))
    }
}

/// A video file just placed on a track becomes the session's video (as
/// Audition does), at the clip's start, when it has none yet.
pub fn take_from_placed(session: &mut af2_core::Session, path: &Path, at: f64) {
    if session.video.is_none() && is_video_path(path) {
        session.video = Some(VideoTrack { path: path.to_path_buf(), start: at, shown: true });
    }
}

/// Whether the session's video row shows in the Multitrack.
pub fn row_shown(session: &af2_core::Session) -> bool {
    session.video.as_ref().is_some_and(|v| v.shown)
}

/// The newest frame decoded, how many have come, and why there is none.
pub struct Shown {
    pub frame: Option<Arc<Frame>>,
    pub version: u64,
    pub error: Option<String>,
}

/// The Video panel's state: the decoder (started when first needed), the
/// scale, and the full-size picture's size of what's showing, once known.
pub struct VideoPanel {
    player: Option<Player>,
    scale: Scale,
    shown: Option<(PathBuf, VideoInfo)>,
}

impl Default for VideoPanel {
    fn default() -> Self {
        let scale = match std::fs::read_to_string(scale_path()).unwrap_or_default().trim() {
            "1x" => Scale::Full,
            "0.25x" => Scale::Quarter,
            _ => Scale::Half,
        };
        VideoPanel { player: None, scale, shown: None }
    }
}

impl VideoPanel {
    pub fn scale(&self) -> Scale {
        self.scale
    }

    /// A new scale, kept for the next run.
    pub fn set_scale(&mut self, s: Scale) {
        self.scale = s;
        let _ = std::fs::create_dir_all(crate::state::data_dir());
        let _ = std::fs::write(scale_path(), s.label());
    }

    /// The full-size picture of `path`, once known.
    pub fn info(&self, path: &Path) -> Option<VideoInfo> {
        self.shown.as_ref().filter(|(p, _)| p == path).map(|(_, i)| *i)
    }

    /// Each tick: tells the decoder where the playhead is (`cur` from
    /// [`current`]), as upstream's `frame`.
    pub fn follow(&mut self, cur: Option<(PathBuf, f64)>, playing: bool) {
        if cur.is_none() && self.player.is_none() {
            return;
        }
        let info = self
            .shown
            .as_ref()
            .filter(|(p, _)| cur.as_ref().is_some_and(|(c, _)| c == p))
            .map(|(_, i)| *i);
        let scale = self.scale;
        let player = self.player.get_or_insert_with(|| Player::start(Context::default()));
        let want = cur.as_ref().map(|(p, _)| Want {
            path: p.clone(),
            width: match (scale, info) {
                (Scale::Full, _) => None,
                (s, Some(i)) => Some((i.width as f64 * s.factor()).round() as u32),
                // Not known yet: a guess the first frames settle.
                (s, None) => Some((1920.0 * s.factor()) as u32),
            },
        });
        player.set(want, cur.as_ref().map_or(0.0, |(_, t)| *t), playing);
        if let Some((p, _)) = &cur {
            let g = player.shared.0.lock().unwrap_or_else(|e| e.into_inner());
            if let Some(Ok(i)) = &g.info {
                let i = *i;
                drop(g);
                if self.shown.as_ref().map(|(sp, _)| sp) != Some(p) {
                    self.shown = Some((p.clone(), i));
                }
            }
        }
    }

    /// The frame to show now.
    pub fn shown(&self) -> Shown {
        let Some(player) = &self.player else { return Shown { frame: None, version: 0, error: None } };
        let g = player.shared.0.lock().unwrap_or_else(|e| e.into_inner());
        Shown {
            frame: g.frame.clone(),
            version: g.version,
            error: g.info.as_ref().and_then(|i| i.as_ref().err()).cloned(),
        }
    }
}

/// Small pictures along each video, decoded on their own threads, filled
/// in as they come. A video's thread stops when its strip is dropped.
#[derive(Default)]
pub struct ThumbStrips {
    strips: HashMap<PathBuf, Arc<Mutex<Thumbs>>>,
}

/// One video's thumbnails so far.
pub struct ThumbsNow {
    /// Their spacing, seconds.
    pub step: f64,
    pub pics: Vec<(f64, Arc<Frame>)>,
    pub done: bool,
    pub error: Option<String>,
}

impl ThumbStrips {
    /// `path`'s thumbnails so far (starting them the first time).
    pub fn of(&mut self, path: &Path) -> ThumbsNow {
        let t = self
            .strips
            .entry(path.to_path_buf())
            .or_insert_with(|| {
                let t = Arc::new(Mutex::new(Thumbs::default()));
                thumbnails(path.to_path_buf(), t.clone(), Context::default());
                t
            })
            .clone();
        let g = t.lock().unwrap_or_else(|e| e.into_inner());
        ThumbsNow { step: g.step, pics: g.pics.clone(), done: g.done, error: g.error.clone() }
    }

    /// Stops and forgets every video but `keep`.
    pub fn keep_only(&mut self, keep: Option<&Path>) {
        self.strips.retain(|p, _| Some(p.as_path()) == keep);
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn a_placed_video_becomes_the_session_video_once() {
        let mut s = af2_core::Session::new("T", 48_000, 2);
        take_from_placed(&mut s, Path::new("/v/first.mp4"), 2.0);
        take_from_placed(&mut s, Path::new("/v/second.mov"), 5.0);
        take_from_placed(&mut s, Path::new("/v/song.wav"), 0.0);
        let v = s.video.as_ref().unwrap();
        assert_eq!((v.path.as_path(), v.start), (Path::new("/v/first.mp4"), 2.0));
        assert!(row_shown(&s));
    }

    #[test]
    fn the_panel_shows_the_session_video_at_the_playhead_or_a_video_file_open() {
        let mut s = af2_core::Session::new("T", 48_000, 2);
        assert!(current(true, s.video.as_ref(), None, 5.0).is_none());
        take_from_placed(&mut s, Path::new("/v/film.mp4"), 2.0);
        assert_eq!(current(true, s.video.as_ref(), None, 5.0), Some((PathBuf::from("/v/film.mp4"), 3.0)));
        // Before the video starts: a time before its first picture.
        assert_eq!(current(true, s.video.as_ref(), None, 1.0).unwrap().1, -1.0);
        // The row hidden: no row, but the panel still follows it.
        s.video.as_mut().unwrap().shown = false;
        assert!(!row_shown(&s));
        assert!(current(true, s.video.as_ref(), None, 1.0).is_some());
        // The Waveform editor: the open file, when it is a video's sound.
        let film = Path::new("/v/film.mp4");
        assert_eq!(current(false, None, Some(film), 4.0), Some((film.to_path_buf(), 4.0)));
        assert!(current(false, s.video.as_ref(), Some(Path::new("/v/song.wav")), 4.0).is_none());
    }

    #[test]
    fn a_missing_file_says_why_and_has_no_frame() {
        let mut p = VideoPanel::default();
        let path = PathBuf::from("/no/such/film.mp4");
        for _ in 0..300 {
            p.follow(Some((path.clone(), 1.0)), false);
            if p.shown().error.is_some() {
                break;
            }
            std::thread::sleep(std::time::Duration::from_millis(10));
        }
        let s = p.shown();
        assert!(s.frame.is_none());
        assert!(s.error.is_some_and(|e| !e.is_empty()));
    }
}
