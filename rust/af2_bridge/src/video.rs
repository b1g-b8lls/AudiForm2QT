// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.
// Adapted from AudiForm 2's app/src/video.rs (the Video panel, the
// session's video track and its row in the Multitrack), © The Audiform2
// contributors, GPL-3.0-or-later.

//! Video for the Qt interface: the decoder that follows the playhead and
//! the thumbnails along a video (upstream's own code, in place in
//! af2_upstream_app::video), and the session's video track: moved along
//! the timeline, shown or hidden, taken out.

use std::path::{Path, PathBuf};
use std::sync::Arc;

use af2_upstream_app::video::glue::Frame;
use af2_upstream_app::video::glue::{self, ThumbStrips, VideoPanel, SCALES};
use af2_upstream_app::video::is_video_path;

use crate::ffi::{MtVideo, VideoNow, VideoThumb, VideoThumbs};
use crate::Editor;

pub fn video_is_path(path: &str) -> bool {
    is_video_path(Path::new(path))
}

/// The decoding scales' labels: "1x", "0.5x", "0.25x".
pub fn video_scales() -> Vec<String> {
    SCALES.iter().map(|s| glue::scale_label(*s).to_string()).collect()
}

/// One Video panel's decoder, or one video row's thumbnails.
#[derive(Default)]
pub struct Video {
    panel: VideoPanel,
    frame: Option<Arc<Frame>>,
    strips: ThumbStrips,
    pics: Vec<(f64, Arc<Frame>)>,
}

pub fn video_new() -> Box<Video> {
    Box::default()
}

fn copy_rgba(f: &Frame, out: &mut [u8]) -> bool {
    if out.len() != f.rgba.len() {
        return false;
    }
    out.copy_from_slice(&f.rgba);
    true
}

impl Video {
    pub fn scale(&self) -> u8 {
        SCALES.iter().position(|s| *s == self.panel.scale()).unwrap_or(1) as u8
    }

    pub fn set_scale(&mut self, i: u8) {
        if let Some(s) = SCALES.get(i as usize) {
            self.panel.set_scale(*s);
        }
    }

    /// Each tick: what the panel shows now (the session's video in the
    /// Multitrack, a video file open in the Waveform editor) at the
    /// playhead `position`; tells the decoder.
    pub fn follow(&mut self, ed: &Editor, position: f64, playing: bool) -> VideoNow {
        let video = if ed.multitrack { ed.multi.project.as_ref().and_then(|p| p.session.video.clone()) } else { None };
        let doc_path: Option<PathBuf> = if ed.multitrack { None } else { ed.doc().and_then(|d| d.path.clone()) };
        let cur = glue::current(ed.multitrack, video.as_ref(), doc_path.as_deref(), position);
        self.panel.follow(cur.clone(), playing);
        let mut now = VideoNow::default();
        let Some((path, t)) = cur else {
            self.frame = None;
            return now;
        };
        now.active = true;
        now.path = path.to_string_lossy().into_owned();
        now.time = t;
        let shown = self.panel.shown();
        now.version = shown.version;
        now.error = shown.error.unwrap_or_default();
        if let Some(i) = self.panel.info(&path) {
            now.info_known = true;
            now.info_width = i.width;
            now.info_height = i.height;
            now.fps = i.fps;
        }
        if let Some(f) = &shown.frame {
            now.has_frame = true;
            now.width = f.width;
            now.height = f.height;
            now.frame_time = f.time;
        }
        self.frame = shown.frame;
        now
    }

    /// The frame `follow` last saw, as RGBA (4 x width x height bytes).
    pub fn frame_into(&self, out: &mut [u8]) -> bool {
        self.frame.as_ref().is_some_and(|f| copy_rgba(f, out))
    }

    /// `path`'s thumbnails so far (decoding them the first time asked);
    /// any other video's stop.
    pub fn thumbs(&mut self, path: &str) -> VideoThumbs {
        let p = Path::new(path);
        self.strips.keep_only(Some(p));
        let t = self.strips.of(p);
        self.pics = t.pics;
        VideoThumbs { step: t.step, count: self.pics.len() as u32, done: t.done, error: t.error.unwrap_or_default() }
    }

    /// Thumbnail `i` of those `thumbs` last gave.
    pub fn thumb(&self, i: u32) -> VideoThumb {
        self.pics.get(i as usize).map_or_else(VideoThumb::default, |(t, f)| VideoThumb {
            time: *t,
            width: f.width,
            height: f.height,
        })
    }

    pub fn thumb_into(&self, i: u32, out: &mut [u8]) -> bool {
        self.pics.get(i as usize).is_some_and(|(_, f)| copy_rgba(f, out))
    }
}

impl Editor {
    /// The session's video track.
    pub(crate) fn mt_video(&self) -> MtVideo {
        match self.multi.project.as_ref().and_then(|p| p.session.video.as_ref()) {
            Some(v) => MtVideo {
                present: true,
                path: v.path.to_string_lossy().into_owned(),
                start: v.start,
                shown: v.shown,
            },
            None => MtVideo::default(),
        }
    }

    /// Live, between `mt_begin_live` and `mt_end_drag("Move Video")`: the
    /// video starts at `start` (never before 0).
    pub(crate) fn mt_set_video_start(&mut self, start: f64) {
        if let Some(p) = self.multi.project.as_mut() {
            if let Some(v) = &mut p.session.video {
                v.start = start.max(0.0);
                p.changed_live();
            }
        }
    }

    /// Takes the video out of the session (its sound stays), one undo step.
    pub(crate) fn mt_remove_video(&mut self) -> bool {
        let ok = self.multi.project.as_mut().is_some_and(|p| p.edit("Remove Video", |s| s.video = None));
        self.mt_edited(ok)
    }

    /// Shows or hides the video row (the Video panel plays it either way).
    pub(crate) fn mt_show_video(&mut self, on: bool) -> bool {
        let label = if on { "Show Video Track" } else { "Hide Video Track" };
        let ok = self.multi.project.as_mut().is_some_and(|p| {
            p.edit(label, |s| {
                if let Some(v) = &mut s.video {
                    v.shown = on;
                }
            })
        });
        self.mt_edited(ok)
    }
}
