// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.
// After AudiForm 2's app/src/sessions.rs (unsaved media written on save,
// new media copied in, Collect Session Media, one-file sessions),
// © The Audiform2 contributors, GPL-3.0-or-later.

//! A session's audio on disk. On save, audio the clips use that has no
//! file yet (a recording, a new or generated file) is written into the
//! session's media folder; with "copy new audio on save", files that came
//! in this run from elsewhere are copied there too. Collect Session Media
//! copies everything in as one undo step. A one-file session (`.audpack`)
//! holds the session and its audio in a single file.

use std::collections::HashSet;
use std::path::{Path, PathBuf};

use af2_appcore::session_pack::{self, Member};
use af2_core::MediaId;

use crate::Editor;

pub struct MediaPrefs {
    /// Copy audio that came from elsewhere into the media folder on save.
    pub copy_on_save: bool,
    /// The media folder's name beside the session file.
    pub folder: String,
    /// Where one-file sessions unpack their audio.
    pub cache: Option<PathBuf>,
}

impl Default for MediaPrefs {
    fn default() -> Self {
        MediaPrefs { copy_on_save: true, folder: "Audio".into(), cache: None }
    }
}

/// A file name not taken yet in `dir`: `name`, else `stem 2.ext`...
fn free_name(dir: &Path, name: &str) -> PathBuf {
    let p = Path::new(name);
    let stem = p.file_stem().map_or_else(|| "audio".into(), |s| s.to_string_lossy().into_owned());
    let ext = p.extension().map(|e| format!(".{}", e.to_string_lossy())).unwrap_or_default();
    let first = dir.join(format!("{stem}{ext}"));
    if !first.exists() {
        return first;
    }
    (2..).map(|n| dir.join(format!("{stem} {n}{ext}"))).find(|p| !p.exists()).unwrap()
}

fn clean(name: &str) -> String {
    let s: String = name.chars().map(|c| if c.is_alphanumeric() || " -_().".contains(c) { c } else { '_' }).collect();
    let s = s.trim().trim_matches('.').to_string();
    if s.is_empty() { "audio".into() } else { s }
}

fn inside(p: &Path, dir: &Path) -> bool {
    let canon = |x: &Path| std::fs::canonicalize(x).unwrap_or_else(|_| x.to_path_buf());
    canon(p).starts_with(canon(dir))
}

impl Editor {
    pub(crate) fn media_configure(&mut self, copy_on_save: bool, folder: &str, cache: &str) {
        self.media_prefs.copy_on_save = copy_on_save;
        self.media_prefs.folder = if folder.trim().is_empty() { "Audio".into() } else { folder.trim().to_string() };
        self.media_prefs.cache = (!cache.is_empty()).then(|| PathBuf::from(cache));
    }

    /// The media the front session's clips play.
    fn used_media(&self) -> Vec<MediaId> {
        let Some(p) = self.multi.project.as_ref() else { return Vec::new() };
        let used: HashSet<MediaId> = p.session.tracks.iter().flat_map(|t| t.clips.iter().map(|c| c.media)).collect();
        p.session.media.iter().map(|m| m.id).filter(|m| used.contains(m)).collect()
    }

    /// Writes audio the clips use that has no file yet into `dir`: FLAC
    /// (24-bit), or 32-bit float WAV for audio over full scale. How many.
    pub(crate) fn write_unsaved_media(&mut self, dir: &Path) -> Result<usize, String> {
        use af2_io::export::{self, Container, Options, SampleFormat};
        let mut n = 0;
        for m in self.used_media() {
            if self.media_path(m).is_some() {
                continue;
            }
            let Some(doc_id) = self.multi.media_docs.get(&m).copied() else { continue };
            let Some(d) = self.docs.iter().find(|d| d.id == doc_id) else { continue };
            std::fs::create_dir_all(dir).map_err(|e| format!("Could not make {}: {e}", dir.display()))?;
            let buf = d.buf().clone();
            let over = buf.channels.iter().flatten().any(|s| s.abs() > 1.0);
            let path = free_name(dir, &format!("{}.{}", clean(&d.name), if over { "wav" } else { "flac" }));
            let opts = Options {
                container: if over { Container::Wav } else { Container::Flac },
                format: if over { SampleFormat::F32 } else { SampleFormat::I24 },
                dither: false,
                ..Options::default()
            };
            export::export_buffer(&path, &buf, &opts, &export::Meta::default())
                .map_err(|e| format!("Could not write {}: {e}", path.display()))?;
            if let Some(d) = self.docs.iter_mut().find(|d| d.id == doc_id) {
                d.path = Some(path);
                d.dirty = false;
            }
            n += 1;
        }
        Ok(n)
    }

    /// Copies media `ids` that sit outside `session_dir` into `media_dir`,
    /// the session (and the open files) then pointing at the copies.
    fn copy_in(&mut self, ids: &[MediaId], session_dir: &Path, media_dir: &Path) -> (usize, usize) {
        let (mut n, mut failed) = (0, 0);
        for &m in ids {
            let Some(from) = self.media_path(m).filter(|p| p.is_file()) else { continue };
            if inside(&from, session_dir) {
                continue;
            }
            if std::fs::create_dir_all(media_dir).is_err() {
                failed += 1;
                continue;
            }
            let name = from.file_name().map_or_else(|| "audio".into(), |s| s.to_string_lossy().into_owned());
            let to = free_name(media_dir, &name);
            if std::fs::copy(&from, &to).is_err() {
                failed += 1;
                continue;
            }
            if let Some(id) = self.multi.media_docs.get(&m).copied() {
                if let Some(d) = self.docs.iter_mut().find(|d| d.id == id) {
                    d.path = Some(to.clone());
                }
            }
            if let Some(item) = self.multi.project.as_mut().and_then(|p| p.session.media.iter_mut().find(|x| x.id == m)) {
                item.path = Some(to);
            }
            n += 1;
        }
        (n, failed)
    }

    /// On save: files that came into the session this run from elsewhere
    /// (not in the file as it was read) are copied into its media folder.
    pub(crate) fn copy_new_media_on_save(&mut self, session_file: &Path) -> usize {
        if !self.media_prefs.copy_on_save {
            return 0;
        }
        let Some(dir) = session_file.parent() else { return 0 };
        let saved: HashSet<String> = self
            .multi
            .project
            .as_ref()
            .and_then(|p| p.base.as_ref())
            .and_then(|b| b["media"].as_array().cloned())
            .into_iter()
            .flatten()
            .filter_map(|m| m["id"].as_str().map(str::to_string))
            .collect();
        let new: Vec<MediaId> = self
            .multi
            .project
            .as_ref()
            .map(|p| p.session.media.iter().filter(|m| !m.ext_id.as_ref().is_some_and(|e| saved.contains(e))).map(|m| m.id).collect())
            .unwrap_or_default();
        let media_dir = dir.join(&self.media_prefs.folder);
        self.copy_in(&new, dir, &media_dir).0
    }

    /// File > Collect Session Media: every file the session uses copied
    /// into its media folder, as one undo step. (copied, failed).
    pub(crate) fn mt_collect_media(&mut self) -> Result<Vec<u32>, String> {
        let path = self.multi.project.as_ref().and_then(|p| p.path.clone()).ok_or("Save the session first: its media folder sits beside the session file.")?;
        if session_pack::is_pack_path(&path) {
            return Err("This session keeps its audio in its file: everything it uses goes in each time it is saved.".into());
        }
        let dir = path.parent().map(Path::to_path_buf).unwrap_or_default();
        let before = self.multi.project.as_ref().unwrap().session.clone();
        let ids: Vec<MediaId> = before.media.iter().map(|m| m.id).collect();
        let media_dir = dir.join(&self.media_prefs.folder);
        let (n, failed) = self.copy_in(&ids, &dir, &media_dir);
        if n > 0 {
            if let Some(p) = self.multi.project.as_mut() {
                p.commit("Collect Session Media", before);
            }
        }
        Ok(vec![n as u32, failed as u32])
    }

    /// Saves the front session as a one-file session: the document and
    /// every file its clips play.
    pub(crate) fn save_pack(&mut self, path: &Path) -> Result<(), String> {
        let tmp = self.media_prefs.cache.clone().unwrap_or_else(std::env::temp_dir).join(format!("pack-{}", std::process::id()));
        self.write_unsaved_media(&tmp)?;
        let used: HashSet<MediaId> = self.used_media().into_iter().collect();
        let mut members = Vec::new();
        let mut names = HashSet::new();
        let mut s = self.multi.project.as_ref().ok_or("No session is open.")?.session.clone();
        for m in &mut s.media {
            let Some(src) = self.media_path(m.id) else { continue };
            if !used.contains(&m.id) {
                continue;
            }
            let file = src.file_name().map_or_else(|| "audio".into(), |s| s.to_string_lossy().into_owned());
            let (stem, ext) = match file.rsplit_once('.') {
                Some((a, b)) => (a.to_string(), format!(".{b}")),
                None => (file.clone(), String::new()),
            };
            let mut name = format!("Audio/{file}");
            let mut k = 2;
            while !names.insert(name.to_ascii_lowercase()) {
                name = format!("Audio/{stem} {k}{ext}");
                k += 1;
            }
            members.push(Member { name: name.clone(), src });
            m.path = Some(PathBuf::from(name));
        }
        let base = self.multi.project.as_ref().unwrap().base.clone();
        let mut doc = af2_interop::audfrm::export(&mut s, base.as_ref());
        // --- sessions: the member names are the relative paths too (as
        // upstream's pack_members), not a stale one from an earlier save.
        let names: HashSet<String> = members.iter().map(|m| m.name.clone()).collect();
        if let Some(list) = doc.get_mut("media").and_then(|m| m.as_array_mut()) {
            for m in list {
                if let Some(p) = m["path"].as_str().filter(|p| names.contains(*p)).map(str::to_string) {
                    m["relative_path"] = serde_json::json!(p);
                }
            }
        }
        // --- end sessions
        let text = serde_json::to_string_pretty(&doc).map_err(|e| e.to_string())? + "\n";
        // --- sessions: one-file backups (upstream sessions.rs): the session
        // part as it was, and audio a kept backup needs saved as the new
        // pack replaces the old.
        let keep = self.backups_keep();
        let job = match af2_appcore::backups::back_up_pack(path, keep) {
            Ok(j) => j,
            Err(e) => {
                crate::session_files::note(format!("Could not back up the session first: {e}"));
                None
            }
        };
        let mut media_err = None;
        session_pack::write_then(path, &text, &members, |new| {
            if let Some(j) = &job {
                media_err = j.keep_media(new).err();
            }
        })?;
        if let Some(e) = media_err {
            crate::session_files::note(format!("Could not keep the audio a backup needs: {e}"));
        }
        af2_appcore::backups::prune_media_store(path);
        // --- end sessions
        let _ = std::fs::remove_dir_all(&tmp);
        Ok(())
    }

    /// Unpacks a one-file session; the session document's path inside the
    /// unpacked folder (its media paths are relative to it).
    pub(crate) fn unpack(&self, path: &Path) -> Result<PathBuf, String> {
        let stamp = std::time::SystemTime::now().duration_since(std::time::UNIX_EPOCH).map_or(0, |d| d.as_nanos());
        let into = self.media_prefs.cache.clone().unwrap_or_else(std::env::temp_dir).join(format!("unpacked-{stamp:x}"));
        let text = session_pack::read(path, &into)?;
        let doc = into.join(session_pack::SESSION);
        std::fs::write(&doc, text).map_err(|e| e.to_string())?;
        Ok(doc)
    }
}

#[cfg(test)]
mod tests {
    use af2_core::AudioBuffer;

    #[test]
    fn unsaved_audio_is_written_on_save_and_packs_round_trip() {
        let dir = std::env::temp_dir().join(format!("af2qt-media-{}", std::process::id()));
        let _ = std::fs::remove_dir_all(&dir);
        std::fs::create_dir_all(&dir).unwrap();
        let mut e = crate::new_editor_for_tests();
        e.media_configure(true, "Audio", dir.join("cache").to_str().unwrap());
        // A new file (never saved) on a track.
        let mut b = AudioBuffer::new(8000, 1, 8000);
        b.channels[0][100] = 0.5;
        let mut d = af2_appcore::Doc::new(None, b);
        d.name = "Take 1".into();
        e.docs.push(d);
        e.set_multitrack(true);
        assert!(e.mt_add_doc_clip(0, 0, 0.0));
        let show = dir.join("Show.audfrm");
        e.mt_save_session(show.to_str().unwrap()).unwrap();
        assert!(dir.join("Audio/Take 1.flac").exists(), "written into the media folder");
        assert!(e.docs[0].path.is_some());
        // A one-file session holds it.
        let pack = dir.join("Show.audpack");
        e.mt_save_session(pack.to_str().unwrap()).unwrap();
        let mut f = crate::new_editor_for_tests();
        f.media_configure(true, "Audio", dir.join("cache").to_str().unwrap());
        let s = f.mt_open_session(pack.to_str().unwrap()).unwrap();
        assert_eq!(s.missing_media, 0, "{}", s.notice);
        assert_eq!(f.mt_clips().len(), 1);
        assert!(f.mt_session_path().ends_with(".audpack"));
        // Collect: nothing outside the folder now.
        assert!(e.mt_collect_media().unwrap_err().contains("its file"));
        let _ = std::fs::remove_dir_all(&dir);
    }
}
