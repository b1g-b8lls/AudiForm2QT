// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.
// From AudiForm 2's app/src/session_pack.rs, © The Audiform2 contributors,
// GPL-3.0-or-later.

//! One-file sessions (`.audpack`): the session and its audio in a single
//! file.
//!
//! A pack is a zip whose first member is `mimetype`, stored uncompressed,
//! holding [`MIME`] (the way OpenDocument files mark themselves), so the
//! file names its own kind in its first bytes. Then `pack.json` (what made
//! it, the format version), `session.audfrm` (the session document, the
//! same JSON an `.audfrm` holds, its media paths naming members), and the
//! audio under `Audio/`, each file stored as it is (FLAC and WAV, MP3 and
//! the rest are not compressed again, so saving is a copy, not an encode).
//!
//! Audiform 1 never sees one as a session: the extension is not one it
//! opens, and if a pack is renamed to `.audfrm` it is not text, so its
//! JSON reader stops at the first byte.
//!
//! Writing goes to `<name>.audpack.part` beside the file, is flushed to
//! disk, then renamed over the old file: a save cut short leaves the last
//! good file as it was.

use std::io::{Read, Write};
use std::path::{Path, PathBuf};

pub const EXT: &str = "audpack";
pub const MIME: &str = "application/x-audiform-session-pack";
const MIMETYPE: &str = "mimetype";
const MANIFEST: &str = "pack.json";
pub const SESSION: &str = "session.audfrm";
const FORMAT: &str = "audiform-session-pack";
const VERSION: u64 = 1;

/// The file's extension says it is a one-file session.
pub fn is_pack_path(p: &Path) -> bool {
    p.extension().is_some_and(|e| e.eq_ignore_ascii_case(EXT))
}

/// A file to put in the pack, under `name` (forward slashes, relative).
#[derive(Debug, Clone)]
pub struct Member {
    pub name: String,
    pub src: PathBuf,
}

/// A member name that stays inside the pack.
fn safe_name(n: &str) -> bool {
    !n.is_empty()
        && !n.starts_with('/')
        && !n.contains('\\')
        && !n.contains(':')
        && n.split('/').all(|p| !p.is_empty() && p != "." && p != "..")
        && n != MIMETYPE
        && n != MANIFEST
        && n != SESSION
}

/// Writes a pack to `path`: the session document and `members`, through a
/// temporary file renamed into place once it is all on disk. Returns the
/// pack's size.
pub fn write(path: &Path, session_json: &str, members: &[Member]) -> Result<u64, String> {
    let mut part = path.file_name().unwrap_or_default().to_os_string();
    part.push(".part");
    let tmp = path.with_file_name(part);
    let r = write_to(&tmp, session_json, members).and_then(|_| {
        std::fs::rename(&tmp, path).map_err(|e| format!("Could not save {}: {e}", path.display()))
    });
    if r.is_err() {
        let _ = std::fs::remove_file(&tmp);
    }
    r?;
    Ok(std::fs::metadata(path).map(|m| m.len()).unwrap_or(0))
}

fn write_to(tmp: &Path, session_json: &str, members: &[Member]) -> Result<(), String> {
    let err = |e: &dyn std::fmt::Display| format!("Could not save {}: {e}", tmp.display());
    let f = std::fs::File::create(tmp).map_err(|e| err(&e))?;
    let mut z = zip::ZipWriter::new(std::io::BufWriter::new(f));
    let stored =
        zip::write::SimpleFileOptions::default().compression_method(zip::CompressionMethod::Stored);
    let big = stored.large_file(true);
    let deflate = zip::write::SimpleFileOptions::default()
        .compression_method(zip::CompressionMethod::Deflated);
    z.start_file(MIMETYPE, stored).map_err(|e| err(&e))?;
    z.write_all(MIME.as_bytes()).map_err(|e| err(&e))?;
    let manifest = serde_json::json!({
        "format": FORMAT,
        "version": VERSION,
        "session": SESSION,
        "made_by": format!("AudiForm2QT {}", env!("CARGO_PKG_VERSION")),
    });
    z.start_file(MANIFEST, deflate).map_err(|e| err(&e))?;
    z.write_all(
        serde_json::to_string_pretty(&manifest)
            .unwrap_or_default()
            .as_bytes(),
    )
    .map_err(|e| err(&e))?;
    z.start_file(SESSION, deflate.large_file(true))
        .map_err(|e| err(&e))?;
    z.write_all(session_json.as_bytes()).map_err(|e| err(&e))?;
    let mut seen = std::collections::HashSet::new();
    for m in members {
        if !safe_name(&m.name) {
            return Err(format!("Could not save: {} is not a usable name.", m.name));
        }
        if !seen.insert(m.name.to_ascii_lowercase()) {
            continue;
        }
        let mut src = std::fs::File::open(&m.src)
            .map_err(|e| format!("Could not read {}: {e}", m.src.display()))?;
        z.start_file(m.name.as_str(), big).map_err(|e| err(&e))?;
        std::io::copy(&mut src, &mut z).map_err(|e| err(&e))?;
    }
    let w = z.finish().map_err(|e| err(&e))?;
    let f = w.into_inner().map_err(|e| err(e.error()))?;
    f.sync_all().map_err(|e| err(&e))?;
    Ok(())
}

/// The file is a pack (by its contents, whatever its name).
pub fn is_pack_file(path: &Path) -> bool {
    let Ok(f) = std::fs::File::open(path) else {
        return false;
    };
    let Ok(mut z) = zip::ZipArchive::new(f) else {
        return false;
    };
    let mut s = String::new();
    z.by_name(MIMETYPE)
        .ok()
        .and_then(|mut e| e.read_to_string(&mut s).ok())
        .is_some()
        && s == MIME
}

/// Unpacks a pack's audio into `into` (which should be empty) and returns
/// the session document's text. Member paths never leave `into`.
pub fn read(path: &Path, into: &Path) -> Result<String, String> {
    let name = path.display();
    let f = std::fs::File::open(path).map_err(|e| format!("Could not open {name}: {e}"))?;
    let not = || format!("{name} isn't an AudiForm one-file session.");
    let mut z = zip::ZipArchive::new(f).map_err(|_| not())?;
    let mut mime = String::new();
    z.by_name(MIMETYPE)
        .map_err(|_| not())?
        .read_to_string(&mut mime)
        .map_err(|_| not())?;
    if mime != MIME {
        return Err(not());
    }
    let mut m = String::new();
    if let Ok(mut e) = z.by_name(MANIFEST) {
        let _ = e.read_to_string(&mut m);
    }
    let manifest: serde_json::Value = serde_json::from_str(&m).unwrap_or_default();
    if manifest["version"].as_u64().unwrap_or(1) > VERSION {
        return Err(format!(
            "{name} was saved by a newer AudiForm 2: update to open it."
        ));
    }
    let mut text = String::new();
    z.by_name(SESSION)
        .map_err(|_| format!("{name} has no session in it."))?
        .read_to_string(&mut text)
        .map_err(|e| format!("Could not read {name}: {e}"))?;
    std::fs::create_dir_all(into).map_err(|e| format!("Could not unpack {name}: {e}"))?;
    for i in 0..z.len() {
        let mut e = z
            .by_index(i)
            .map_err(|e| format!("Could not read {name}: {e}"))?;
        let n = e.name().to_string();
        if n == MIMETYPE || n == MANIFEST || n == SESSION || e.is_dir() {
            continue;
        }
        let Some(rel) = e.enclosed_name() else {
            continue;
        };
        let to = into.join(rel);
        if let Some(p) = to.parent() {
            std::fs::create_dir_all(p).map_err(|e| format!("Could not unpack {name}: {e}"))?;
        }
        let mut out =
            std::fs::File::create(&to).map_err(|e| format!("Could not unpack {name}: {e}"))?;
        std::io::copy(&mut e, &mut out).map_err(|e| format!("Could not unpack {name}: {e}"))?;
    }
    Ok(text)
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn a_pack_round_trips_and_names_stay_inside() {
        let d = std::env::temp_dir().join(format!("af2qt-pack-{}", std::process::id()));
        let _ = std::fs::remove_dir_all(&d);
        std::fs::create_dir_all(&d).unwrap();
        let a = d.join("a.wav");
        std::fs::write(&a, b"RIFFdata").unwrap();
        let pack = d.join("Show.audpack");
        write(&pack, "{\"x\":1}", &[Member { name: "Audio/a.wav".into(), src: a.clone() }]).unwrap();
        assert!(is_pack_file(&pack) && is_pack_path(&pack));
        let into = d.join("out");
        assert_eq!(read(&pack, &into).unwrap(), "{\"x\":1}");
        assert_eq!(std::fs::read(into.join("Audio/a.wav")).unwrap(), b"RIFFdata");
        assert!(write(&pack, "{}", &[Member { name: "../evil".into(), src: a }]).is_err());
        assert!(read(&d.join("a.wav"), &into).is_err());
        let _ = std::fs::remove_dir_all(&d);
    }
}
