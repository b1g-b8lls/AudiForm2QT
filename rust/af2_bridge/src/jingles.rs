// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.

//! Start-up jingles through the bridge (after AudiForm 2's
//! app/src/jingles.rs): a theme's jingle, handed over as its encoded
//! bytes (a built-in FLAC from Qt's resources, or a theme file's own
//! sound), decoded here and played once through the engine's output as a
//! one-shot chime (`Engine::play_chime`), whatever the transport does.
//! Also finds a theme file's own files (its jingle, the letters of a
//! `pop:` splash) the way upstream's pictures `theme_file` does.

use std::path::Path;

use af2_core::AudioBuffer;
use af2_appcore::theme::user_dir;

use crate::Editor;

/// The level from the jingle volume setting (dB), as upstream's
/// `jingles::gain`.
fn gain(db: f32) -> f32 {
    10f32.powf(db.clamp(-60.0, 6.0) / 20.0)
}

/// `bytes` decoded as `ext` ("flac", "wav", "ogg", "mp3"), or None for
/// nothing that will decode (or nothing at all).
fn decode(bytes: &[u8], ext: &str) -> Option<AudioBuffer> {
    if bytes.is_empty() {
        return None;
    }
    let buf = af2_io::decode_bytes(bytes, ext).ok()?;
    (buf.frames() > 0).then_some(buf)
}

/// How many frames `bytes` decode to as `ext` (0: it will not decode).
pub fn jingle_frames(bytes: &[u8], ext: &str) -> u64 {
    decode(bytes, ext).map_or(0, |b| b.frames() as u64)
}

/// A file a theme file brings by name (`"x.flac"`, `"letters-1.png"`):
/// carried in its `"assets"` (a `data:` URI or plain base64), else beside
/// it in the themes folder. Plain file names only; empty for none.
pub fn theme_file_bytes(data: &str, theme: &str, name: &str) -> Vec<u8> {
    let plain = !name.is_empty() && !name.contains(['/', '\\', ':']) && !name.starts_with('.');
    if !plain {
        return Vec::new();
    }
    let dir = user_dir(Path::new(data));
    if let Ok(rd) = std::fs::read_dir(&dir) {
        for p in rd.flatten().map(|e| e.path()) {
            if !p.extension().is_some_and(|e| e == "af2theme" || e == "af27theme") {
                continue;
            }
            let Some(v) = std::fs::read_to_string(&p)
                .ok()
                .and_then(|s| serde_json::from_str::<serde_json::Value>(&s).ok())
            else {
                continue;
            };
            if v.get("name").and_then(|n| n.as_str()) != Some(theme) {
                continue;
            }
            if let Some(text) = v.get("assets").and_then(|a| a.get(name)).and_then(|x| x.as_str()) {
                let b64 = text.split_once(";base64,").map_or(text, |(_, d)| d);
                if let Some(bytes) = af2_vst3::protocol::base64_decode(b64.trim()) {
                    return bytes;
                }
            }
        }
    }
    std::fs::read(dir.join(name)).unwrap_or_default()
}

impl Editor {
    /// Plays the jingle once at `gain_db`; true when it decoded and went
    /// to the engine (which drops it when no output is open).
    pub(crate) fn play_jingle(&mut self, bytes: &[u8], ext: &str, gain_db: f32) -> bool {
        let Some(buf) = decode(bytes, ext) else { return false };
        match self.engine.as_mut() {
            Some(e) => {
                e.play_chime(&buf, gain(gain_db));
                true
            }
            None => false,
        }
    }

    /// Fades the jingle playing (if any) out over `secs`.
    pub(crate) fn fade_jingle(&mut self, secs: f32) {
        if let Some(e) = self.engine.as_mut() {
            e.fade_chime(secs);
        }
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn built_in_jingles_decode_and_junk_does_not() {
        let b = std::fs::read(concat!(env!("CARGO_MANIFEST_DIR"), "/../../upstream/assets/jingles/zero-point.flac"))
            .unwrap();
        let n = jingle_frames(&b, "flac");
        assert!((48_000..=4 * 48_000).contains(&n), "{n} frames");
        assert_eq!(jingle_frames(b"not audio", "flac"), 0);
        assert_eq!(jingle_frames(&[], "flac"), 0);
        assert!((gain(-20.0) - 0.1).abs() < 1e-4);
    }

    #[test]
    fn a_theme_files_own_file_comes_from_its_assets_or_beside_it() {
        let dir = std::env::temp_dir().join(format!("af2qt-jingle-{}", std::process::id()));
        let themes = dir.join("themes");
        std::fs::create_dir_all(&themes).unwrap();
        std::fs::write(
            themes.join("mine.af2theme"),
            r#"{"name":"Mine","assets":{"own.wav":"data:audio/wav;base64,AQID"}}"#,
        )
        .unwrap();
        std::fs::write(themes.join("beside.flac"), [9u8, 8]).unwrap();
        let data = dir.to_str().unwrap();
        assert_eq!(theme_file_bytes(data, "Mine", "own.wav"), vec![1, 2, 3]);
        assert_eq!(theme_file_bytes(data, "Mine", "beside.flac"), vec![9, 8]);
        assert!(theme_file_bytes(data, "Mine", "../x.wav").is_empty());
        assert!(theme_file_bytes(data, "Other", "own.wav").is_empty());
        let _ = std::fs::remove_dir_all(&dir);
    }
}
