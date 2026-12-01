// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.
// Adapted from AudiForm 2's app/src/sessions.rs (recovery copies, locks,
// backups), © The Audiform2 contributors, GPL-3.0-or-later.

//! Recovery copies and backups of sessions.
//!
//! Every few minutes each session with unsaved changes is written to
//! `<autosave dir>/<key>.audfrm`, with a note beside it (its name, its own
//! file, the run that wrote it). A running app keeps a lock file fresh, so
//! another copy of the app never offers to recover what it is still
//! working on; a clean exit removes its copies. What is left from a run
//! that ended is offered at the next start. Saving a session over its
//! file first copies the old file into `Backups` beside it, keeping the
//! newest few.

use std::path::{Path, PathBuf};
use std::time::{SystemTime, UNIX_EPOCH};

use af2_core::Session;
use serde::{Deserialize, Serialize};

/// A lock not touched for this long belongs to a run that is over.
pub const LOCK_STALE_SECS: i64 = 150;

/// What sits beside each recovery copy.
#[derive(Debug, Clone, PartialEq, Serialize, Deserialize)]
pub struct AutosaveNote {
    pub key: u64,
    pub name: String,
    /// The session's own file, if it had one.
    pub path: Option<PathBuf>,
    pub pid: u32,
}

#[derive(Debug, Clone, PartialEq)]
pub struct Recoverable {
    pub file: PathBuf,
    pub note: Option<AutosaveNote>,
}

pub fn now_secs() -> i64 {
    SystemTime::now().duration_since(UNIX_EPOCH).map(|d| d.as_secs() as i64).unwrap_or(0)
}

fn lock_file(dir: &Path, pid: u32) -> PathBuf {
    dir.join(format!("running-{pid}.lock"))
}

/// A lock touched at `touched` is still held at `now`.
pub fn lock_fresh(touched: i64, now: i64) -> bool {
    now - touched < LOCK_STALE_SECS
}

/// Marks this run as alive.
pub fn touch_lock(dir: &Path) {
    let _ = std::fs::create_dir_all(dir);
    let _ = std::fs::write(lock_file(dir, std::process::id()), now_secs().to_string());
}

fn lock_held(dir: &Path, pid: u32) -> bool {
    if pid == std::process::id() {
        return true;
    }
    std::fs::read_to_string(lock_file(dir, pid))
        .ok()
        .and_then(|s| s.trim().parse::<i64>().ok())
        .is_some_and(|t| lock_fresh(t, now_secs()))
}

pub fn autosave_file(dir: &Path, key: u64) -> PathBuf {
    dir.join(format!("{key:016x}.audfrm"))
}

/// Writes a recovery copy of `session` (whose own file is `path`).
pub fn write_autosave(
    dir: &Path,
    key: u64,
    session: &Session,
    base: Option<&serde_json::Value>,
    path: Option<&Path>,
) -> Result<(), String> {
    let f = autosave_file(dir, key);
    std::fs::create_dir_all(dir).map_err(|e| e.to_string())?;
    // Relative media paths stay as they are from the session's own file.
    let mut s = session.clone();
    af2_interop::audfrm::save_relative_to(&mut s, base, &f, path.and_then(Path::parent))?;
    let note = AutosaveNote { key, name: session.name.clone(), path: path.map(Path::to_path_buf), pid: std::process::id() };
    let text = serde_json::to_string_pretty(&note).map_err(|e| e.to_string())?;
    std::fs::write(f.with_extension("json"), text).map_err(|e| e.to_string())
}

pub fn delete_autosave(dir: &Path, key: u64) {
    let f = autosave_file(dir, key);
    let _ = std::fs::remove_file(&f);
    let _ = std::fs::remove_file(f.with_extension("json"));
}

/// Removes a recovery copy found at the start (recovered or discarded).
pub fn delete_recoverable(file: &Path) {
    let _ = std::fs::remove_file(file);
    let _ = std::fs::remove_file(file.with_extension("json"));
}

/// Recovery copies whose run is over.
pub fn find_recoverable(dir: &Path) -> Vec<Recoverable> {
    let mut out = Vec::new();
    for e in std::fs::read_dir(dir).into_iter().flatten().flatten() {
        let p = e.path();
        if p.extension().and_then(|x| x.to_str()) != Some("audfrm") {
            continue;
        }
        let note: Option<AutosaveNote> = std::fs::read_to_string(p.with_extension("json"))
            .ok()
            .and_then(|s| serde_json::from_str(&s).ok());
        if note.as_ref().is_some_and(|n| lock_held(dir, n.pid)) {
            continue;
        }
        out.push(Recoverable { file: p, note });
    }
    out.sort_by(|a, b| a.file.cmp(&b.file));
    out
}

/// Removes this run's recovery copies and lock (a clean exit).
pub fn clean_exit(dir: &Path) {
    let pid = std::process::id();
    for e in std::fs::read_dir(dir).into_iter().flatten().flatten() {
        let p = e.path();
        if p.extension().and_then(|x| x.to_str()) != Some("json") {
            continue;
        }
        let mine = std::fs::read_to_string(&p)
            .ok()
            .and_then(|s| serde_json::from_str::<AutosaveNote>(&s).ok())
            .is_some_and(|n| n.pid == pid);
        if mine {
            let _ = std::fs::remove_file(p.with_extension("audfrm"));
            let _ = std::fs::remove_file(&p);
        }
    }
    let _ = std::fs::remove_file(lock_file(dir, pid));
}

// --- Backups ---------------------------------------------------------------

/// Seconds since the epoch as "YYYY-MM-DD HH-MM-SS" (UTC): sorts in time
/// order and is allowed in file names everywhere.
pub fn stamp(secs: i64) -> String {
    let days = secs.div_euclid(86_400);
    let rem = secs.rem_euclid(86_400);
    // Civil from days (Howard Hinnant's public-domain algorithm).
    let z = days + 719_468;
    let era = z.div_euclid(146_097);
    let doe = z - era * 146_097;
    let yoe = (doe - doe / 1460 + doe / 36_524 - doe / 146_096) / 365;
    let doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
    let mp = (5 * doy + 2) / 153;
    let d = doy - (153 * mp + 2) / 5 + 1;
    let m = if mp < 10 { mp + 3 } else { mp - 9 };
    let y = yoe + era * 400 + i64::from(m <= 2);
    format!("{y:04}-{m:02}-{d:02} {:02}-{:02}-{:02}", rem / 3600, (rem / 60) % 60, rem % 60)
}

/// The backup file name for a session called `stem` saved at `secs`.
pub fn backup_name(stem: &str, secs: i64) -> String {
    format!("{stem} {}.audfrm", stamp(secs))
}

/// The time stamp of a backup of `stem`, if `name` is one of ours.
pub fn backup_stamp<'a>(name: &'a str, stem: &str) -> Option<&'a str> {
    let s = name.strip_prefix(stem)?.strip_prefix(' ')?;
    let s = s.strip_suffix(".audfrm")?;
    let b = s.as_bytes();
    let ok = b.len() == 19
        && b.iter().enumerate().all(|(i, c)| match i {
            4 | 7 | 13 | 16 => *c == b'-',
            10 => *c == b' ',
            _ => c.is_ascii_digit(),
        });
    ok.then_some(s)
}

/// Which of `names` (a Backups folder) to delete to keep the newest `keep`
/// backups of `stem`; files that are not our backups of it never are.
pub fn backups_to_prune(names: &[String], stem: &str, keep: usize) -> Vec<String> {
    let mut ours: Vec<(&str, &String)> = names.iter().filter_map(|n| backup_stamp(n, stem).map(|s| (s, n))).collect();
    ours.sort();
    let extra = ours.len().saturating_sub(keep.max(1));
    ours[..extra].iter().map(|(_, n)| (*n).clone()).collect()
}

/// Copies the session file as it is now into `Backups` beside it, then
/// prunes old backups. Nothing to do when the file does not exist yet.
pub fn back_up(file: &Path, keep: usize) -> Result<(), String> {
    back_up_at(file, keep, now_secs())
}

fn back_up_at(file: &Path, keep: usize, secs: i64) -> Result<(), String> {
    if !file.is_file() {
        return Ok(());
    }
    let dir = file.parent().unwrap_or(Path::new(".")).join("Backups");
    let stem = file.file_stem().map(|s| s.to_string_lossy().to_string()).unwrap_or_else(|| "Session".into());
    std::fs::create_dir_all(&dir).map_err(|e| e.to_string())?;
    std::fs::copy(file, dir.join(backup_name(&stem, secs))).map_err(|e| e.to_string())?;
    let names: Vec<String> = std::fs::read_dir(&dir)
        .into_iter()
        .flatten()
        .flatten()
        .map(|e| e.file_name().to_string_lossy().to_string())
        .collect();
    for n in backups_to_prune(&names, &stem, keep) {
        let _ = std::fs::remove_file(dir.join(n));
    }
    Ok(())
}

#[cfg(test)]
mod tests {
    use super::*;

    fn tmp(name: &str) -> PathBuf {
        let d = std::env::temp_dir().join(format!("af2qt-auto-{name}-{}", std::process::id()));
        let _ = std::fs::remove_dir_all(&d);
        d
    }

    #[test]
    fn stamps_sort_and_backups_keep_the_newest() {
        assert_eq!(stamp(0), "1970-01-01 00-00-00");
        assert_eq!(stamp(1_700_000_000), "2023-11-14 22-13-20");
        assert_eq!(backup_stamp("Show 2023-11-14 22-13-20.audfrm", "Show"), Some("2023-11-14 22-13-20"));
        assert!(backup_stamp("Show copy.audfrm", "Show").is_none());
        let dir = tmp("backups");
        std::fs::create_dir_all(&dir).unwrap();
        let file = dir.join("Show.audfrm");
        assert!(back_up(&file, 2).is_ok(), "nothing to back up yet");
        for k in 0..4 {
            std::fs::write(&file, format!("v{k}")).unwrap();
            back_up_at(&file, 2, 1_700_000_000 + k).unwrap();
        }
        std::fs::write(dir.join("Backups").join("notes.txt"), "mine").unwrap();
        let mut left: Vec<String> = std::fs::read_dir(dir.join("Backups"))
            .unwrap()
            .flatten()
            .map(|e| e.file_name().to_string_lossy().into_owned())
            .collect();
        left.sort();
        assert_eq!(left, ["Show 2023-11-14 22-13-22.audfrm", "Show 2023-11-14 22-13-23.audfrm", "notes.txt"]);
        let _ = std::fs::remove_dir_all(&dir);
    }

    #[test]
    fn recovery_copies_are_offered_only_when_their_run_is_over() {
        let dir = tmp("recover");
        let s = Session::new("Mine", 48_000, 2);
        write_autosave(&dir, 7, &s, None, None).unwrap();
        // Ours, and we are running: not offered.
        assert!(find_recoverable(&dir).is_empty());
        // Another run that is over (no lock): offered.
        let f = autosave_file(&dir, 7);
        let mut note: AutosaveNote = serde_json::from_str(&std::fs::read_to_string(f.with_extension("json")).unwrap()).unwrap();
        note.pid = u32::MAX - 1;
        std::fs::write(f.with_extension("json"), serde_json::to_string(&note).unwrap()).unwrap();
        let found = find_recoverable(&dir);
        assert_eq!(found.len(), 1);
        assert_eq!(found[0].note.as_ref().unwrap().name, "Mine");
        // Its lock is fresh: still running elsewhere.
        std::fs::write(lock_file(&dir, note.pid), now_secs().to_string()).unwrap();
        assert!(find_recoverable(&dir).is_empty());
        std::fs::write(lock_file(&dir, note.pid), (now_secs() - LOCK_STALE_SECS - 1).to_string()).unwrap();
        assert_eq!(find_recoverable(&dir).len(), 1);
        delete_recoverable(&found[0].file);
        assert!(find_recoverable(&dir).is_empty());
        // A clean exit removes this run's copies and lock.
        write_autosave(&dir, 8, &s, None, None).unwrap();
        touch_lock(&dir);
        clean_exit(&dir);
        assert!(!autosave_file(&dir, 8).exists());
        assert!(!lock_file(&dir, std::process::id()).exists());
        let _ = std::fs::remove_dir_all(&dir);
    }
}
