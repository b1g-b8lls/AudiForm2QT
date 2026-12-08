// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.

//! Missing files (AudiForm2QT's own; AudiForm 2 only labels such clips
//! "Missing: <path>"): the media a session's clips use whose file could
//! not be opened, each either replaced by another file or left blank:
//! silence as long as the file was, written out with the session at its
//! next save so it opens found from then on.

use std::path::{Path, PathBuf};

use af2_appcore::Doc;
use af2_core::{AudioBuffer, MediaId};

use crate::ffi::MissingMedia;
use crate::Editor;

impl Editor {
    /// The media clips use that has no open file to play.
    pub(crate) fn mt_missing_media(&self) -> Vec<MissingMedia> {
        let Some(p) = self.multi.project.as_ref() else { return Vec::new() };
        let s = &p.session;
        s.media
            .iter()
            .filter(|m| !self.multi.media_docs.contains_key(&m.id))
            .filter_map(|m| {
                let clips = s.tracks.iter().flat_map(|t| &t.clips).filter(|c| c.media == m.id).count();
                (clips > 0).then(|| MissingMedia {
                    media: m.id,
                    name: m.name.clone(),
                    path: m.path.as_ref().map(|p| p.to_string_lossy().into_owned()).unwrap_or_default(),
                    clips: clips as u32,
                    duration: m.duration,
                })
            })
            .collect()
    }

    /// Media `media` plays the file at `path` from now on. Other missing
    /// media whose file of the same name sits in that folder are found
    /// too: how many of those.
    pub(crate) fn mt_replace_media(&mut self, media: u64, path: &str) -> Result<u32, String> {
        let path = PathBuf::from(path);
        self.relink(media, &path)?;
        let dir = path.parent().map(Path::to_path_buf);
        let mut more = 0;
        if let Some(dir) = dir {
            for m in self.mt_missing_media() {
                let Some(name) = Path::new(&m.path).file_name() else { continue };
                let there = dir.join(name);
                if there.is_file() && self.relink(m.media, &there).is_ok() {
                    more += 1;
                }
            }
        }
        Ok(more)
    }

    fn relink(&mut self, media: MediaId, path: &Path) -> Result<(), String> {
        let missing = self.multi.project.as_ref().is_some_and(|p| p.session.media(media).is_some())
            && !self.multi.media_docs.contains_key(&media);
        if !missing {
            return Err("That file is not missing.".into());
        }
        let doc = self.doc_for_path(path)?;
        let p = self.multi.project.as_mut().ok_or("No session is open.")?;
        if let Some(item) = p.session.media.iter_mut().find(|x| x.id == media) {
            item.path = Some(path.to_path_buf());
        }
        p.dirty = true;
        self.multi.media_docs.insert(media, doc);
        self.mt_edited(true);
        Ok(())
    }

    /// Media `media` becomes silence as long as its file was (an unsaved
    /// file in the Files list, written with the session when it saves).
    pub(crate) fn mt_blank_media(&mut self, media: u64) -> Result<(), String> {
        if self.multi.media_docs.contains_key(&media) {
            return Err("That file is not missing.".into());
        }
        let p = self.multi.project.as_mut().ok_or("No session is open.")?;
        let item = p.session.media.iter_mut().find(|x| x.id == media).ok_or("No such media.")?;
        let rate = if item.rate > 0 { item.rate } else { p.session.rate.max(1) };
        let channels = item.channels.clamp(1, 64) as usize;
        let frames = (item.duration.max(0.0) * rate as f64).round() as usize;
        let mut d = Doc::new(None, AudioBuffer::new(rate, channels, frames));
        d.name = format!("{} (blank)", item.name);
        d.dirty = false;
        item.path = None;
        p.dirty = true;
        let id = d.id;
        self.docs.push(d);
        if self.current.is_none() {
            self.current = Some(self.docs.len() - 1);
        }
        self.multi.media_docs.insert(media, id);
        self.mt_edited(true);
        Ok(())
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    fn tone(path: &Path, secs: f64) {
        let rate = 48_000;
        let mut b = AudioBuffer::new(rate, 1, (secs * rate as f64) as usize);
        for (i, s) in b.channels[0].iter_mut().enumerate() {
            *s = (i as f32 * 0.05).sin() * 0.3;
        }
        af2_io::export::export_buffer(path, &b, &Default::default(), &Default::default()).unwrap();
    }

    fn temp(tag: &str) -> PathBuf {
        let d = std::env::temp_dir().join(format!("af2qt-missing-{tag}-{}", std::process::id()));
        let _ = std::fs::remove_dir_all(&d);
        std::fs::create_dir_all(&d).unwrap();
        d
    }

    fn editor(d: &Path) -> Editor {
        let mut e = crate::new_editor_for_tests();
        e.media_configure(false, "Audio", d.join("cache").to_str().unwrap());
        e
    }

    /// A saved session whose two files then went to another folder.
    fn moved_session(d: &Path) -> (Editor, PathBuf) {
        let (a, b) = (d.join("a.wav"), d.join("b.wav"));
        tone(&a, 1.0);
        tone(&b, 2.0);
        let mut e = editor(d);
        e.set_multitrack(true);
        for (i, f) in [&a, &b].iter().enumerate() {
            let id = e.doc_for_path(f).unwrap();
            let doc = e.docs.iter().position(|x| x.id == id).unwrap() as u32;
            assert!(e.mt_add_doc_clip(doc, 0, i as f64 * 3.0));
        }
        let sess = d.join("s.audfrm");
        e.mt_save_session(sess.to_str().unwrap()).unwrap();
        let moved = d.join("moved");
        std::fs::create_dir_all(&moved).unwrap();
        std::fs::rename(&a, moved.join("a.wav")).unwrap();
        std::fs::rename(&b, moved.join("b.wav")).unwrap();
        let mut e = editor(d);
        let sum = e.mt_open_session(sess.to_str().unwrap()).unwrap();
        assert_eq!(sum.missing_media, 2, "{}", sum.notice);
        (e, moved)
    }

    #[test]
    fn replacing_one_missing_file_finds_the_rest_in_its_folder() {
        let d = temp("replace");
        let (mut e, moved) = moved_session(&d);
        let gone = e.mt_missing_media();
        assert_eq!(gone.len(), 2);
        assert!(gone.iter().all(|m| m.clips == 1));
        let more = e.mt_replace_media(gone[0].media, &moved.join("a.wav").to_string_lossy()).unwrap();
        assert_eq!(more, 1, "b.wav sits beside it");
        assert!(e.mt_missing_media().is_empty());
        assert!(e.media_buffer(gone[1].media).is_some());
        assert!(e.multi.project.as_ref().unwrap().dirty);
        // Not missing any more: nothing to replace.
        assert!(e.mt_replace_media(gone[0].media, &moved.join("b.wav").to_string_lossy()).is_err());
        let _ = std::fs::remove_dir_all(&d);
    }

    #[test]
    fn a_missing_file_left_blank_is_silence_saved_with_the_session() {
        let d = temp("blank");
        let (mut e, _) = moved_session(&d);
        let gone = e.mt_missing_media();
        let m = gone.iter().find(|m| m.name.starts_with('b')).unwrap();
        e.mt_blank_media(m.media).unwrap();
        let buf = e.media_buffer(m.media).unwrap();
        assert!((buf.frames() as f64 / buf.rate as f64 - m.duration).abs() < 0.01);
        assert!(buf.channels.iter().flatten().all(|s| *s == 0.0));
        assert_eq!(e.mt_missing_media().len(), 1);
        // Saved: the silence gets a file, and the session opens with it found.
        let sess = d.join("s2.audfrm");
        e.mt_save_session(&sess.to_string_lossy()).unwrap();
        let mut again = editor(&d);
        assert_eq!(again.mt_open_session(sess.to_str().unwrap()).unwrap().missing_media, 1);
        let _ = std::fs::remove_dir_all(&d);
    }
}
