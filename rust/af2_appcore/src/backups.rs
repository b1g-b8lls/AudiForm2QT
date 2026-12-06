// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.
// Adapted from AudiForm 2's app/src/sessions.rs (one-file session backups,
// the list File > Restore From Backup shows, a one-file backup's audio
// gathered again), © The Audiform2 contributors, GPL-3.0-or-later.

//! Backups of sessions, beyond the plain copies in [`crate::autosave`].
//!
//! A one-file session's backup is only its session part (a few KB): its
//! audio is found again in the pack by CRC-32 and size, and audio a later
//! save drops from the pack is kept in `Backups/<name> media/` while a
//! kept backup still needs it (see [`back_up_pack`]). File > Restore From
//! Backup lists both kinds ([`list_backups`]) and opens one as a new
//! unsaved session ([`unpack_pack_backup`] for a one-file one).

use std::path::{Path, PathBuf};

use serde::{Deserialize, Serialize};

use crate::autosave::{backup_stamp, now_secs, stamp};
use crate::session_pack as pack;

/// A one-file session's backup: `<name> <UTC time>.audpack-session`.
pub const PACK_BACKUP_EXT: &str = "audpack-session";
const PACK_BACKUP_FORMAT: &str = "audiform-pack-backup";

/// The Backups folder beside a session file.
pub fn backups_dir(file: &Path) -> PathBuf {
    file.parent().unwrap_or(Path::new(".")).join("Backups")
}

fn session_stem(file: &Path) -> String {
    file.file_stem().map(|s| s.to_string_lossy().to_string()).unwrap_or_else(|| "Session".into())
}

fn file_name(p: &Path) -> String {
    p.file_name().map(|s| s.to_string_lossy().to_string()).unwrap_or_default()
}

fn dir_names(dir: &Path) -> Vec<String> {
    std::fs::read_dir(dir)
        .into_iter()
        .flatten()
        .flatten()
        .map(|e| e.file_name().to_string_lossy().to_string())
        .collect()
}

/// [`backup_stamp`] for backups ending `.{ext}`.
fn backup_stamp_ext<'a>(name: &'a str, stem: &str, ext: &str) -> Option<&'a str> {
    let s = name.strip_prefix(stem)?.strip_prefix(' ')?;
    let s = s.strip_suffix(ext)?.strip_suffix('.')?;
    let b = s.as_bytes();
    let ok = b.len() == 19
        && b.iter().enumerate().all(|(i, c)| match i {
            4 | 7 | 13 | 16 => *c == b'-',
            10 => *c == b' ',
            _ => c.is_ascii_digit(),
        });
    ok.then_some(s)
}

fn backups_to_prune_ext(names: &[String], stem: &str, keep: usize, ext: &str) -> Vec<String> {
    let mut ours: Vec<(&str, &String)> =
        names.iter().filter_map(|n| backup_stamp_ext(n, stem, ext).map(|s| (s, n))).collect();
    ours.sort();
    let extra = ours.len().saturating_sub(keep.max(1));
    ours[..extra].iter().map(|(_, n)| (*n).clone()).collect()
}

#[cfg(test)]
thread_local! {
    /// Tests set the time backups are named with.
    static BACKUP_CLOCK: std::cell::Cell<Option<i64>> = const { std::cell::Cell::new(None) };
}

fn backup_now() -> i64 {
    #[cfg(test)]
    if let Some(t) = BACKUP_CLOCK.with(|c| c.get()) {
        return t;
    }
    now_secs()
}

/// The backup name of a one-file session called `stem` saved at `secs`.
pub fn pack_backup_name(stem: &str, secs: i64) -> String {
    format!("{stem} {}.{PACK_BACKUP_EXT}", stamp(secs))
}

/// What a one-file session's backup holds: the pack's session part as it
/// was, and the entries of the audio it needs. An entry's CRC-32 and size
/// find the same audio in the pack at restore time (whatever its name
/// there), or, if a later save dropped or rewrote it, in the media store
/// beside the backups.
#[derive(Debug, Clone, Serialize, Deserialize)]
pub struct PackBackup {
    pub format: String,
    pub version: u64,
    /// The pack's file name (in the folder above Backups).
    pub pack: String,
    pub saved: i64,
    /// The pack's `pack.json`.
    pub manifest: String,
    pub members: Vec<pack::Entry>,
    /// The pack's `session.audfrm`, as it was.
    pub session: String,
}

/// `Backups/<name> media/`: audio kept backups need that the pack no
/// longer has.
pub fn media_store(backups: &Path, stem: &str) -> PathBuf {
    backups.join(format!("{stem} media"))
}

/// A stored member's file: named by its audio, so two backups needing the
/// same audio share it.
fn store_name(e: &pack::Entry) -> String {
    let ext = Path::new(&e.name).extension().map(|x| format!(".{}", x.to_string_lossy())).unwrap_or_default();
    format!("{:08x}-{}{ext}", e.crc32, e.size)
}

/// The one-file backups of `stem` in `backups` that are kept, read.
fn kept_pack_backups(backups: &Path, stem: &str) -> Vec<PackBackup> {
    dir_names(backups)
        .into_iter()
        .filter(|n| backup_stamp_ext(n, stem, PACK_BACKUP_EXT).is_some())
        .filter_map(|n| read_pack_backup(&backups.join(n)).ok())
        .collect()
}

pub fn read_pack_backup(path: &Path) -> Result<PackBackup, String> {
    let text = std::fs::read_to_string(path).map_err(|e| format!("Could not read {}: {e}", path.display()))?;
    let b: PackBackup =
        serde_json::from_str(&text).map_err(|_| format!("{} isn't a session backup.", path.display()))?;
    if b.format != PACK_BACKUP_FORMAT {
        return Err(format!("{} isn't a session backup.", path.display()));
    }
    Ok(b)
}

/// The rest of a one-file session's backup, done as the new pack is
/// written (see [`back_up_pack`]).
pub struct PackBackupJob {
    backups: PathBuf,
    stem: String,
    /// The pack as it was, still in place until the new one replaces it.
    old: PathBuf,
    old_members: Vec<pack::Entry>,
    /// The audio the kept backups need.
    needed: Vec<pack::Entry>,
}

/// Before a one-file session at `file` is saved over: with `keep`, its
/// session part as it is now goes into `Backups` as a small file and the
/// oldest are pruned to `keep`. Either way (backups already made stay
/// usable when they are turned off) the job returned saves, just before
/// the new pack replaces the old, any audio a kept backup needs that the
/// new pack no longer has ([`PackBackupJob::keep_media`]). None when there
/// is nothing to do. Reads no audio.
pub fn back_up_pack(file: &Path, keep: Option<usize>) -> Result<Option<PackBackupJob>, String> {
    if !file.is_file() {
        return Ok(None);
    }
    let backups = backups_dir(file);
    let stem = session_stem(file);
    if keep.is_none() && !backups.is_dir() {
        return Ok(None);
    }
    let index = pack::read_index(file)?;
    if let Some(keep) = keep {
        let b = PackBackup {
            format: PACK_BACKUP_FORMAT.into(),
            version: 1,
            pack: file_name(file),
            saved: backup_now(),
            manifest: index.manifest.clone(),
            members: index.members.clone(),
            session: index.session.clone(),
        };
        let text = serde_json::to_string_pretty(&b).map_err(|e| e.to_string())?;
        std::fs::create_dir_all(&backups).map_err(|e| e.to_string())?;
        std::fs::write(backups.join(pack_backup_name(&stem, b.saved)), text).map_err(|e| e.to_string())?;
        for n in backups_to_prune_ext(&dir_names(&backups), &stem, keep, PACK_BACKUP_EXT) {
            let _ = std::fs::remove_file(backups.join(n));
        }
    }
    let mut needed: Vec<pack::Entry> = Vec::new();
    for b in kept_pack_backups(&backups, &stem) {
        for e in b.members {
            if !needed.iter().any(|n| n.same_audio(&e)) {
                needed.push(e);
            }
        }
    }
    if needed.is_empty() {
        return Ok(None);
    }
    Ok(Some(PackBackupJob { backups, stem, old: file.to_path_buf(), old_members: index.members, needed }))
}

impl PackBackupJob {
    /// With the new pack written (`new_pack`, not yet in place): audio the
    /// kept backups need that it lacks is copied out of the old pack into
    /// the media store. Only that audio is read.
    pub fn keep_media(&self, new_pack: &Path) -> Result<(), String> {
        let new = pack::read_index(new_pack)?.members;
        let store = media_store(&self.backups, &self.stem);
        let mut failed = Vec::new();
        for e in &self.needed {
            if new.iter().any(|n| n.same_audio(e)) {
                continue;
            }
            let to = store.join(store_name(e));
            if to.is_file() {
                continue;
            }
            if let Some(src) = self.old_members.iter().find(|o| o.same_audio(e)) {
                if let Err(x) = pack::extract(&self.old, &src.name, &to) {
                    failed.push(x);
                }
            }
        }
        if failed.is_empty() {
            Ok(())
        } else {
            Err(failed.join("; "))
        }
    }
}

/// After a one-file session is saved: the media store keeps only audio a
/// kept backup needs that the pack no longer has, and goes when empty.
pub fn prune_media_store(file: &Path) {
    let backups = backups_dir(file);
    let stem = session_stem(file);
    let store = media_store(&backups, &stem);
    if !store.is_dir() {
        return;
    }
    // Unreadable: keep everything rather than guess.
    let Ok(current) = pack::read_index(file).map(|i| i.members) else {
        return;
    };
    let wanted: std::collections::HashSet<String> = kept_pack_backups(&backups, &stem)
        .into_iter()
        .flat_map(|b| b.members)
        .filter(|e| !current.iter().any(|c| c.same_audio(e)))
        .map(|e| store_name(&e))
        .collect();
    for n in dir_names(&store) {
        if !wanted.contains(&n) {
            let _ = std::fs::remove_file(store.join(n));
        }
    }
    let _ = std::fs::remove_dir(&store);
}

/// A backup of the session in front, as Restore From Backup lists it.
#[derive(Debug, Clone)]
pub struct BackupEntry {
    pub path: PathBuf,
    /// When the session was saved over (UTC, "YYYY-MM-DD HH-MM-SS").
    pub stamp: String,
    pub size: u64,
    /// A one-file session's backup (its session part).
    pub pack: bool,
}

/// The backups of the session saved at `file`, newest first: copies of the
/// file as it was and, for a one-file session, its session parts.
pub fn list_backups(file: &Path) -> Vec<BackupEntry> {
    let dir = backups_dir(file);
    let stem = session_stem(file);
    let mut v: Vec<BackupEntry> = dir_names(&dir)
        .into_iter()
        .filter_map(|n| {
            let (st, pack) = match backup_stamp_ext(&n, &stem, PACK_BACKUP_EXT) {
                Some(s) => (s.to_string(), true),
                None => (backup_stamp(&n, &stem)?.to_string(), false),
            };
            let path = dir.join(&n);
            let size = std::fs::metadata(&path).map(|m| m.len()).unwrap_or(0);
            Some(BackupEntry { path, stamp: st, size, pack })
        })
        .collect();
    v.sort_by(|a, b| b.stamp.cmp(&a.stamp));
    v
}

/// "2026-11-19 14-03-22" as "2026-11-19 14:03:22".
pub fn stamp_shown(s: &str) -> String {
    match s.split_once(' ') {
        Some((d, t)) => format!("{d} {}", t.replace('-', ":")),
        None => s.to_string(),
    }
}

/// A file size as "812 bytes", "14.2 KB", "3.1 MB".
pub fn size_shown(n: u64) -> String {
    let f = n as f64;
    if n < 1024 {
        format!("{n} bytes")
    } else if f < 1024.0 * 1024.0 {
        format!("{:.1} KB", f / 1024.0)
    } else if f < 1024.0 * 1024.0 * 1024.0 {
        format!("{:.1} MB", f / (1024.0 * 1024.0))
    } else {
        format!("{:.2} GB", f / (1024.0 * 1024.0 * 1024.0))
    }
}

/// The time stamp in a backup's file name.
pub fn backup_stamp_of(backup: &Path) -> Option<String> {
    let n = file_name(backup);
    let (rest, _) = n.rsplit_once('.')?;
    let s = rest.get(rest.len().checked_sub(19)?..)?;
    let b = s.as_bytes();
    let ok = b.iter().enumerate().all(|(i, c)| match i {
        4 | 7 | 13 | 16 => *c == b'-',
        10 => *c == b' ',
        _ => c.is_ascii_digit(),
    });
    ok.then(|| s.to_string())
}

/// A one-file backup's audio, gathered into the new folder `into` from the
/// pack beside its Backups folder (by CRC-32 and size) or the media store.
/// Returns the session document and how many files could not be found.
pub fn unpack_pack_backup(backup: &Path, into: &Path) -> Result<(String, usize), String> {
    let b = read_pack_backup(backup)?;
    let backups = backup.parent().unwrap_or(Path::new("."));
    let home = backups.parent().unwrap_or(Path::new("."));
    let pack_file = home.join(&b.pack);
    let current = pack::read_index(&pack_file).map(|i| i.members).unwrap_or_default();
    let stem = session_stem(Path::new(&b.pack));
    let store = media_store(backups, &stem);
    std::fs::create_dir_all(into).map_err(|e| format!("Could not make {}: {e}", into.display()))?;
    let mut missing = 0;
    for e in &b.members {
        if !pack::is_safe_name(&e.name) {
            missing += 1;
            continue;
        }
        let to = into.join(&e.name);
        let in_pack = current
            .iter()
            .find(|c| c.name == e.name && c.same_audio(e))
            .or_else(|| current.iter().find(|c| c.same_audio(e)));
        let mut got = in_pack.is_some_and(|c| pack::extract(&pack_file, &c.name, &to).is_ok());
        if !got {
            let s = store.join(store_name(e));
            got = s.is_file()
                && to.parent().is_some_and(|p| std::fs::create_dir_all(p).is_ok())
                && std::fs::copy(&s, &to).is_ok();
        }
        if !got {
            missing += 1;
        }
    }
    Ok((b.session, missing))
}

#[cfg(test)]
mod tests {
    use super::*;

    fn tmp(name: &str) -> PathBuf {
        let d = std::env::temp_dir().join(format!("af2qt-backups-{name}-{}", std::process::id()));
        let _ = std::fs::remove_dir_all(&d);
        std::fs::create_dir_all(&d).unwrap();
        d
    }

    fn write_pack(p: &Path, session: &str, audio: &[(&str, &[u8])]) {
        let dir = p.parent().unwrap().join("src");
        std::fs::create_dir_all(&dir).unwrap();
        let members: Vec<pack::Member> = audio
            .iter()
            .map(|(n, bytes)| {
                let src = dir.join(n);
                std::fs::write(&src, bytes).unwrap();
                pack::Member { name: format!("Audio/{n}"), src }
            })
            .collect();
        pack::write_then(p, session, &members, |_| {}).unwrap();
    }

    #[test]
    fn a_one_file_backup_keeps_the_session_part_and_finds_its_audio_again() {
        let d = tmp("pack");
        let p = d.join("Show.audpack");
        write_pack(&p, "{\"v\":1}\n", &[("a.flac", b"first take"), ("b.flac", b"second take")]);
        // Saved over: a small backup of the session part.
        BACKUP_CLOCK.with(|c| c.set(Some(1_700_000_000)));
        let job = back_up_pack(&p, Some(3)).unwrap().expect("audio to keep");
        let list = list_backups(&p);
        assert_eq!(list.len(), 1);
        assert!(list[0].pack);
        assert_eq!(stamp_shown(&list[0].stamp), "2023-11-14 22:13:20");
        // The new pack drops b.flac: it is kept beside the backups.
        let src = d.join("src");
        std::fs::write(src.join("a.flac"), b"first take").unwrap();
        let members = vec![pack::Member { name: "Audio/a.flac".into(), src: src.join("a.flac") }];
        let mut err = None;
        pack::write_then(&p, "{\"v\":2}\n", &members, |new| err = job.keep_media(new).err()).unwrap();
        assert!(err.is_none(), "{err:?}");
        prune_media_store(&p);
        let store = media_store(&backups_dir(&p), "Show");
        assert_eq!(dir_names(&store).len(), 1, "only what the pack lost");
        // Restored: both files, one from the pack and one from the store.
        let out = d.join("restored");
        let (text, missing) = unpack_pack_backup(&list[0].path, &out).unwrap();
        assert_eq!(text, "{\"v\":1}\n");
        assert_eq!(missing, 0);
        assert_eq!(std::fs::read(out.join("Audio/b.flac")).unwrap(), b"second take");
        assert_eq!(backup_stamp_of(&list[0].path).as_deref(), Some("2023-11-14 22-13-20"));
        BACKUP_CLOCK.with(|c| c.set(None));
        let _ = std::fs::remove_dir_all(&d);
    }

    #[test]
    fn sizes_read_plainly() {
        assert_eq!(size_shown(812), "812 bytes");
        assert_eq!(size_shown(14_540), "14.2 KB");
        assert_eq!(size_shown(3_250_586), "3.1 MB");
    }
}
