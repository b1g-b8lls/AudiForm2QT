// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.
// The safety rules (HTTPS only, the allowed sites, the checksum, the move
// into place when complete) are AudiForm 2's af2-separation `download`,
// © The Audiform2 contributors, GPL-3.0-or-later.

//! Downloads of the separation engine, the enhancement engine and models,
//! with the system `curl` (as upstream), made to cope with real networks:
//!
//! - the file grows in `<dest>.part`, kept across attempts, cancels and
//!   restarts, and continued with `curl -C -` (only for files with a
//!   published checksum, so a wrong continuation is always caught);
//! - a connection that cannot be made, or stalls, gives up after a while
//!   instead of waiting forever, and is tried again three times (after 2,
//!   6 and 15 seconds), though not when the file is gone (404) or the
//!   download did not match its checksum;
//! - free space is checked before starting, when the size is known;
//! - curl's errors are told in plain words.
//!
//! Progress goes to the task's [`Ctx`] in bytes (speed and time left are
//! worked out there).

use std::ffi::OsString;
use std::io::Read;
use std::path::{Path, PathBuf};
use std::process::{Command, Stdio};
use std::time::Duration;

use crate::jobs::{self, Ctx};

/// Waits before each try again.
const WAITS: [Duration; 3] = [Duration::from_secs(2), Duration::from_secs(6), Duration::from_secs(15)];

/// What a cancelled download says (the part stays for next time).
pub const CANCELLED_KEPT: &str = "Download cancelled. What was downloaded is kept: Download again to go on from there.";

/// Whether `url` may be downloaded from: upstream's allowed sites (HTTPS
/// on github.com or huggingface.co); `file://` too in tests only.
fn permitted(url: &str) -> bool {
    af2_separation::allowed(url) || (cfg!(test) && url.starts_with("file://"))
}

/// Where `dest` grows while it downloads.
pub fn part_path(dest: &Path) -> PathBuf {
    let name = dest.file_name().map_or_else(|| "download".into(), |n| n.to_string_lossy().into_owned());
    dest.with_file_name(format!("{name}.part"))
}

fn curl_program() -> PathBuf {
    if cfg!(windows) {
        std::env::var_os("SystemRoot")
            .map(|r| PathBuf::from(r).join("System32").join("curl.exe"))
            .filter(|p| p.is_file())
            .unwrap_or_else(|| PathBuf::from("curl"))
    } else {
        PathBuf::from("curl")
    }
}

/// curl's arguments for one attempt; `resume` continues `part`.
fn curl_args(url: &str, part: &Path, resume: bool) -> Vec<OsString> {
    let proto = if cfg!(test) && url.starts_with("file://") { "=file" } else { "=https" };
    let mut a: Vec<OsString> = [
        "--location",
        "--fail",
        "--silent",
        "--show-error",
        "--proto",
        proto,
        "--proto-redir",
        proto,
        // A server that cannot be reached, or a download that stalls
        // (under 1 KB/s for a minute), ends the attempt.
        "--connect-timeout",
        "20",
        "--speed-limit",
        "1024",
        "--speed-time",
        "60",
    ]
    .iter()
    .map(OsString::from)
    .collect();
    if resume {
        a.push("--continue-at".into());
        a.push("-".into());
    }
    a.push("--output".into());
    a.push(part.as_os_str().to_owned());
    a.push(url.into());
    a
}

/// The HTTP status in curl's error ("The requested URL returned error: 404").
fn http_status(stderr: &str) -> Option<u16> {
    let at = stderr.find("returned error:")?;
    stderr[at + "returned error:".len()..].split_whitespace().next()?.trim_end_matches(|c: char| !c.is_ascii_digit()).parse().ok()
}

/// curl's exit code and error in plain words. `disk_full`: the disk being
/// written to is (nearly) full.
pub fn curl_message(code: i32, stderr: &str, disk_full: bool) -> String {
    if disk_full || code == 23 {
        return "The download could not be written to the disk. Is it full?".into();
    }
    match code {
        6 => "Could not find the download server. Is this computer offline?".into(),
        7 => "Could not connect to the download server.".into(),
        28 => "The download timed out or stalled.".into(),
        22 => match http_status(stderr) {
            Some(404) => "The file is no longer at its download address (404).".into(),
            Some(s) => format!("The download server answered with an error (HTTP {s})."),
            None => "The download server answered with an error.".into(),
        },
        35 => "A secure connection to the download server could not be made.".into(),
        60 => "The download server's certificate could not be checked. Is this computer's date and time right?".into(),
        18 | 52 | 56 => "The connection was lost during the download.".into(),
        _ => {
            let e = stderr.trim().trim_start_matches("curl: ");
            if e.is_empty() {
                format!("Download failed (curl error {code}).")
            } else {
                format!("Download failed: {e}")
            }
        }
    }
}

/// Whether an attempt that ended with `code` is worth trying again.
pub fn worth_retrying(code: i32, stderr: &str) -> bool {
    match code {
        // An HTTP error: the server's trouble (5xx, too busy), not a file
        // that is gone or refused.
        22 => http_status(stderr).is_none_or(|s| s >= 500 || s == 408 || s == 429),
        // Can't resolve, can't connect, timed out, the connection or TLS
        // broke off.
        5 | 6 | 7 | 16 | 18 | 28 | 35 | 52 | 55 | 56 | 92 => true,
        _ => false,
    }
}

/// The server cannot continue from where the part stops (no ranges, or
/// the part is already the whole file): start again from nothing.
fn cannot_resume(code: i32, stderr: &str) -> bool {
    code == 33 || code == 36 || (code == 22 && http_status(stderr) == Some(416))
}

fn size_text(b: u64) -> String {
    af2_separation::size_text(b)
}

fn len(p: &Path) -> u64 {
    std::fs::metadata(p).map_or(0, |m| m.len())
}

/// Waits `d`, giving up when cancelled.
fn pause(ctx: &Ctx, d: Duration) -> Result<(), String> {
    let until = std::time::Instant::now() + d;
    while std::time::Instant::now() < until {
        if ctx.cancelled() {
            return Err(CANCELLED_KEPT.into());
        }
        std::thread::sleep(Duration::from_millis(100));
    }
    Ok(())
}

enum Attempt {
    Done,
    Failed { code: i32, stderr: String },
}

/// One run of curl, reporting the part's growth.
fn attempt(ctx: &Ctx, url: &str, part: &Path, resume: bool, total: u64) -> Result<Attempt, String> {
    let mut cmd = Command::new(curl_program());
    cmd.args(curl_args(url, part, resume)).stdin(Stdio::null()).stdout(Stdio::null()).stderr(Stdio::piped());
    #[cfg(windows)]
    {
        use std::os::windows::process::CommandExt;
        cmd.creation_flags(0x0800_0000);
    }
    let mut child = cmd
        .spawn()
        .map_err(|e| format!("Could not start the download ({e}). The system curl program is needed."))?;
    // Read as it comes, so a chatty curl never blocks on a full pipe.
    let mut err_pipe = child.stderr.take();
    let reader = std::thread::spawn(move || {
        let mut s = String::new();
        if let Some(p) = err_pipe.as_mut() {
            let _ = p.read_to_string(&mut s);
        }
        s
    });
    let resumed_at = if resume { len(part) } else { 0 };
    ctx.restart_clock();
    loop {
        if ctx.cancelled() {
            let _ = child.kill();
            let _ = child.wait();
            let _ = reader.join();
            return Err(CANCELLED_KEPT.into());
        }
        let got = len(part);
        ctx.set_bytes(got, total);
        let mut status = if total > 0 { format!("{} of {}", size_text(got), size_text(total)) } else { size_text(got) };
        if resumed_at > 0 {
            status = format!("{status} (resumed at {})", size_text(resumed_at));
        }
        ctx.set_status(status);
        match child.try_wait().map_err(|e| e.to_string())? {
            Some(s) if s.success() => {
                let _ = reader.join();
                return Ok(Attempt::Done);
            }
            Some(s) => {
                let stderr = reader.join().unwrap_or_default();
                return Ok(Attempt::Failed { code: s.code().unwrap_or(-1), stderr });
            }
            None => std::thread::sleep(Duration::from_millis(250)),
        }
    }
}

/// Downloads `url` to `dest`: checked against `sha256` (hex; "" for none)
/// and moved into place only when complete and correct. `total` is the
/// expected size (0: not known), for the free-space check and progress.
pub fn fetch(ctx: &Ctx, url: &str, dest: &Path, sha256: &str, total: u64) -> Result<(), String> {
    fetch_with(ctx, url, dest, sha256, total, &WAITS)
}

fn fetch_with(ctx: &Ctx, url: &str, dest: &Path, sha256: &str, total: u64, waits: &[Duration]) -> Result<(), String> {
    // A file that does not resume (no checksum) keeps nothing.
    fetch_inner(ctx, url, dest, sha256, total, waits).map_err(|e| {
        if sha256.is_empty() && e == CANCELLED_KEPT {
            let _ = std::fs::remove_file(part_path(dest));
            "Download cancelled.".into()
        } else {
            e
        }
    })
}

fn fetch_inner(ctx: &Ctx, url: &str, dest: &Path, sha256: &str, total: u64, waits: &[Duration]) -> Result<(), String> {
    if !permitted(url) {
        return Err("That download is not from an allowed site.".into());
    }
    let dir = dest.parent().unwrap_or(Path::new("."));
    std::fs::create_dir_all(dir).map_err(|e| format!("Could not make the folder {}: {e}", dir.display()))?;
    let part = part_path(dest);
    // Without a checksum a continued part could not be told from a wrong
    // one: such (small) files start afresh.
    let resumable = !sha256.is_empty();
    if !resumable {
        let _ = std::fs::remove_file(&part);
    }
    let have = len(&part);
    if total > 0 {
        jobs::ensure_space(dir, total.saturating_sub(have), "this download")?;
    }
    let mut tries = 0usize;
    let mut restarted = false;
    loop {
        ctx.check().map_err(|_| CANCELLED_KEPT.to_string())?;
        // A part that is already the whole file goes straight to the check.
        let have = len(&part);
        if resumable && total > 0 && have >= total {
            break;
        }
        match attempt(ctx, url, &part, resumable && have > 0, total)? {
            Attempt::Done => break,
            Attempt::Failed { code, stderr } => {
                if cannot_resume(code, &stderr) && !restarted {
                    restarted = true;
                    let _ = std::fs::remove_file(&part);
                    continue;
                }
                let full = jobs::free_bytes(dir).is_some_and(|f| f < (1 << 20));
                let why = curl_message(code, &stderr, full);
                if full || !worth_retrying(code, &stderr) || tries >= waits.len() {
                    if !resumable {
                        let _ = std::fs::remove_file(&part);
                    }
                    let kept = resumable && len(&part) > 0 && worth_retrying(code, &stderr);
                    return Err(if kept { format!("{why} Download again to go on from where it stopped.") } else { why });
                }
                let wait = waits[tries];
                tries += 1;
                ctx.set_status(format!(
                    "{why} Trying again in {} s (try {} of {}).",
                    wait.as_secs().max(1),
                    tries,
                    waits.len()
                ));
                pause(ctx, wait)?;
            }
        }
    }
    if !sha256.is_empty() {
        ctx.set_status("Checking the download");
        ctx.set_fraction(-1.0);
        let actual = af2_separation::sha256_file(&part)?;
        if !actual.eq_ignore_ascii_case(sha256.trim()) {
            let _ = std::fs::remove_file(&part);
            return Err("The download did not match its expected checksum, so it was discarded.".into());
        }
    }
    std::fs::rename(&part, dest).map_err(|e| format!("Could not put the download in place at {}: {e}", dest.display()))
}

#[cfg(test)]
mod tests {
    use super::*;

    fn sha(b: &[u8]) -> String {
        let dir = std::env::temp_dir().join(format!("af2qt-dl-sha-{}", std::process::id()));
        std::fs::create_dir_all(&dir).unwrap();
        let p = dir.join("x");
        std::fs::write(&p, b).unwrap();
        let s = af2_separation::sha256_file(&p).unwrap();
        let _ = std::fs::remove_dir_all(&dir);
        s
    }

    #[test]
    fn curl_errors_in_plain_words() {
        assert!(curl_message(6, "curl: (6) Could not resolve host: github.com", false).contains("offline"));
        assert!(curl_message(7, "", false).contains("connect"));
        assert!(curl_message(28, "", false).contains("stalled"));
        assert!(curl_message(22, "curl: (22) The requested URL returned error: 404", false).contains("(404)"));
        assert!(curl_message(22, "curl: (22) The requested URL returned error: 503", false).contains("HTTP 503"));
        assert!(curl_message(23, "", false).contains("full"));
        assert!(curl_message(56, "", true).contains("full"), "a full disk wins");
        assert!(curl_message(35, "", false).contains("secure"));
        assert!(curl_message(60, "", false).contains("date and time"));
        assert_eq!(curl_message(99, "curl: (99) odd", false), "Download failed: (99) odd");
        assert_eq!(curl_message(99, "", false), "Download failed (curl error 99).");
    }

    #[test]
    fn what_is_tried_again() {
        assert!(!worth_retrying(22, "The requested URL returned error: 404"));
        assert!(!worth_retrying(22, "The requested URL returned error: 403"));
        assert!(worth_retrying(22, "The requested URL returned error: 502"));
        assert!(worth_retrying(22, "The requested URL returned error: 429"));
        for c in [6, 7, 18, 28, 35, 56] {
            assert!(worth_retrying(c, ""), "{c}");
        }
        for c in [23, 37, 60, 2] {
            assert!(!worth_retrying(c, ""), "{c}");
        }
        assert!(cannot_resume(33, ""));
        assert!(cannot_resume(22, "The requested URL returned error: 416"));
        assert!(!cannot_resume(22, "The requested URL returned error: 404"));
    }

    #[test]
    fn resume_arguments_and_safety() {
        let part = Path::new("/x/m.ckpt.part");
        let a: Vec<String> = curl_args("https://github.com/a", part, true).iter().map(|s| s.to_string_lossy().into()).collect();
        let at = a.iter().position(|s| s == "--continue-at").unwrap();
        assert_eq!(a[at + 1], "-");
        for (k, v) in [("--connect-timeout", "20"), ("--speed-limit", "1024"), ("--speed-time", "60"), ("--proto", "=https")] {
            let i = a.iter().position(|s| s == k).unwrap();
            assert_eq!(a[i + 1], v);
        }
        let fresh: Vec<String> = curl_args("https://github.com/a", part, false).iter().map(|s| s.to_string_lossy().into()).collect();
        assert!(!fresh.iter().any(|s| s == "--continue-at"));
        assert_eq!(part_path(Path::new("/x/m.ckpt")), part);
        assert!(!permitted("http://github.com/a"));
        assert!(!permitted("https://example.com/a"));
        assert!(af2_separation::allowed("https://huggingface.co/a"));
    }

    #[test]
    fn resumes_a_part_checks_it_and_discards_a_wrong_one() {
        let dir = std::env::temp_dir().join(format!("af2qt-dl-{}", std::process::id()));
        let _ = std::fs::remove_dir_all(&dir);
        std::fs::create_dir_all(&dir).unwrap();
        let data: Vec<u8> = (0..300_000u32).map(|i| (i * 7 % 251) as u8).collect();
        let src = dir.join("src.bin");
        std::fs::write(&src, &data).unwrap();
        let url = format!("file://{}", src.display());
        let dest = dir.join("out").join("m.ckpt");
        std::fs::create_dir_all(dest.parent().unwrap()).unwrap();
        // Left from an earlier try: a third of it.
        std::fs::write(part_path(&dest), &data[..100_000]).unwrap();
        let ctx = Ctx::detached("dl");
        fetch_with(&ctx, &url, &dest, &sha(&data), data.len() as u64, &[]).unwrap();
        assert_eq!(std::fs::read(&dest).unwrap(), data);
        assert!(!part_path(&dest).exists());
        // A wrong checksum: refused, the part gone, nothing in place.
        let dest2 = dir.join("out").join("n.ckpt");
        let e = fetch_with(&ctx, &url, &dest2, &"0".repeat(64), 0, &[]).unwrap_err();
        assert!(e.contains("checksum"), "{e}");
        assert!(!dest2.exists() && !part_path(&dest2).exists());
        // A missing file: a plain error, not tried again.
        let e = fetch_with(&ctx, &format!("file://{}/nothing", dir.display()), &dest2, "", 0, &[]).unwrap_err();
        assert!(e.starts_with("Download failed"), "{e}");
        let _ = std::fs::remove_dir_all(&dir);
    }

    #[test]
    fn cancelled_keeps_the_part() {
        let dir = std::env::temp_dir().join(format!("af2qt-dl-c-{}", std::process::id()));
        std::fs::create_dir_all(&dir).unwrap();
        let dest = dir.join("m.ckpt");
        std::fs::write(part_path(&dest), b"half").unwrap();
        let ctx = Ctx::detached("dl");
        ctx.cancel_flag().store(true, std::sync::atomic::Ordering::SeqCst);
        let e = fetch_with(&ctx, "file:///nowhere", &dest, &"0".repeat(64), 0, &[]).unwrap_err();
        assert_eq!(e, CANCELLED_KEPT);
        assert_eq!(std::fs::read(part_path(&dest)).unwrap(), b"half");
        let _ = std::fs::remove_dir_all(&dir);
    }
}
