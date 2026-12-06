// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.

//! Opening files without holding up the window (upstream's `Job::Load`).
//!
//! [`Editor::load_async`] decodes a file on a task of its own (listed in
//! the Tasks view as "Opening <name>"); [`Editor::load_poll`], every tick,
//! opens what finished exactly as [`Editor::load`] does: the same
//! document, its markers, brought to the front. A file already open just
//! comes to the front; one already being read is not read twice.
//! Cancelling the task drops what it read.
//!
//! Decoding is a [`jobs::Class::Io`] task: a WAV is mostly reading the
//! disk, and while a compressed file (MP3, FLAC) keeps a core busy, a
//! file being opened must not wait behind a separation or an export for
//! a heavy turn. As upstream, a few decode at once ([`decode_turn`]):
//! dozens at a time ran slower and left the memory scattered.
//!
//! Also here: [`Editor::open_many`], a session's media files decoded side
//! by side (still waited for, but not one after another).

use std::collections::HashMap;
use std::path::{Path, PathBuf};
use std::sync::{Condvar, Mutex, OnceLock};
use std::time::Duration;

use crate::{ffi, jobs, Doc, Editor};

/// What runs once a set of loads has landed (succeeded or not): true when
/// stems of clips are ready to be offered tracks.
pub(crate) type Then = Box<dyn FnOnce(&mut Editor) -> bool>;

struct Pending {
    path: PathBuf,
    handle: jobs::Handle<af2_io::Opened>,
}

struct Waiting {
    ids: Vec<jobs::JobId>,
    then: Then,
}

/// The files being opened.
#[derive(Default)]
pub(crate) struct Loads {
    pending: Vec<Pending>,
    waiting: Vec<Waiting>,
}

fn file_name(p: &Path) -> String {
    p.file_name().map_or_else(|| p.display().to_string(), |n| n.to_string_lossy().into_owned())
}

/// A decoding turn, held until dropped.
pub(crate) struct DecodeTurn(());

impl Drop for DecodeTurn {
    fn drop(&mut self) {
        let (m, cv) = gate();
        let mut busy = m.lock().unwrap_or_else(|e| e.into_inner());
        *busy = busy.saturating_sub(1);
        cv.notify_one();
    }
}

fn gate() -> &'static (Mutex<usize>, Condvar) {
    static G: OnceLock<(Mutex<usize>, Condvar)> = OnceLock::new();
    G.get_or_init(|| (Mutex::new(0), Condvar::new()))
}

/// How many files decode at once (upstream's: the cores, two to six).
fn decode_slots() -> usize {
    std::thread::available_parallelism().map_or(2, |n| n.get()).clamp(2, 6)
}

/// Waits for one of a few decoding turns (upstream's `decode_turn`);
/// `cancelled` gives up waiting.
pub(crate) fn decode_turn(cancelled: &dyn Fn() -> bool) -> Option<DecodeTurn> {
    let (m, cv) = gate();
    let most = decode_slots();
    let mut busy = m.lock().unwrap_or_else(|e| e.into_inner());
    while *busy >= most {
        if cancelled() {
            return None;
        }
        busy = cv.wait_timeout(busy, Duration::from_millis(200)).unwrap_or_else(|e| e.into_inner()).0;
    }
    *busy += 1;
    Some(DecodeTurn(()))
}

impl Editor {
    /// A decoded file opened as a document and brought to the front (what
    /// [`Editor::load`] does once the file is read).
    pub(crate) fn open_decoded(&mut self, p: PathBuf, opened: af2_io::Opened) -> ffi::FileSummary {
        let notice = opened.notice().unwrap_or_default();
        let rate = opened.buf.rate;
        let mut doc = Doc::new(Some(p.clone()), opened.buf);
        doc.set_file_markers(crate::extras::file_markers(&p, rate, doc.duration()));
        let s = crate::summary(&doc, notice, false);
        self.docs.push(doc);
        self.switch_to(self.docs.len() - 1);
        s
    }

    /// Starts reading `path` in the background; it opens when ready
    /// ([`Editor::load_poll`]). Returns the task, or 0 when the file was
    /// open already (it came to the front now). A file being read already
    /// gives that task again.
    pub(crate) fn load_async(&mut self, path: &str) -> u64 {
        let p = PathBuf::from(path);
        if let Some(i) = self.docs.iter().position(|d| d.path.as_deref() == Some(&p)) {
            self.switch_to(i);
            return 0;
        }
        if let Some(j) = self.loads.pending.iter().find(|j| j.path == p) {
            return j.handle.id();
        }
        let q = p.clone();
        let handle = jobs::spawn(format!("Opening {}", file_name(&p)), jobs::Class::Io, move |ctx| {
            let _turn = decode_turn(&|| ctx.cancelled()).ok_or(jobs::CANCELLED)?;
            ctx.check()?;
            ctx.set_status("Reading");
            af2_io::open_file(&q)
        });
        let id = handle.id();
        self.loads.pending.push(Pending { path: p, handle });
        id
    }

    /// Runs `then` once every load in `ids` has landed (0s, files open
    /// already, are skipped): what needs the documents there, such as
    /// offering tracks for stems.
    pub(crate) fn after_loads(&mut self, ids: Vec<u64>, then: Then) {
        let ids: Vec<u64> = ids.into_iter().filter(|&id| id != 0).collect();
        self.loads.waiting.push(Waiting { ids, then });
    }

    /// The names of the files being read, oldest first.
    pub(crate) fn loading_names(&self) -> Vec<String> {
        self.loads.pending.iter().map(|j| file_name(&j.path)).collect()
    }

    /// Opens the files that finished reading, as [`Editor::load`] would
    /// have; a cancelled one is dropped. Call every tick.
    pub(crate) fn load_poll(&mut self) -> ffi::LoadPoll {
        let mut out = ffi::LoadPoll { done: Vec::new(), separated: false };
        let mut k = 0;
        while k < self.loads.pending.len() {
            let j = &mut self.loads.pending[k];
            let r = if j.handle.ctx().cancelled() {
                // Dropped at once: the thread's result goes nowhere, and
                // the file may be opened again.
                Some(Err(jobs::CANCELLED.to_string()))
            } else {
                j.handle.try_take()
            };
            let Some(r) = r else {
                k += 1;
                continue;
            };
            let j = self.loads.pending.remove(k);
            let mut done = ffi::LoadDone {
                id: j.handle.id(),
                path: j.path.to_string_lossy().into_owned(),
                ok: false,
                cancelled: false,
                notice: String::new(),
                error: String::new(),
            };
            match r {
                Ok(opened) => {
                    done.ok = true;
                    // Opened another way meanwhile: it just comes forward.
                    if let Some(i) = self.docs.iter().position(|d| d.path.as_deref() == Some(&j.path)) {
                        self.switch_to(i);
                    } else {
                        done.notice = self.open_decoded(j.path, opened).notice;
                    }
                }
                Err(e) if e == jobs::CANCELLED => done.cancelled = true,
                Err(e) => done.error = e,
            }
            out.done.push(done);
        }
        if !out.done.is_empty() {
            let pending: Vec<u64> = self.loads.pending.iter().map(|j| j.handle.id()).collect();
            let (ready, wait): (Vec<Waiting>, Vec<Waiting>) = std::mem::take(&mut self.loads.waiting)
                .into_iter()
                .partition(|w| w.ids.iter().all(|id| !pending.contains(id)));
            self.loads.waiting = wait;
            for w in ready {
                out.separated |= (w.then)(self);
            }
        } else if self.loads.waiting.iter().any(|w| w.ids.is_empty()) {
            // Nothing to wait for (every file was open already).
            let (ready, wait): (Vec<Waiting>, Vec<Waiting>) =
                std::mem::take(&mut self.loads.waiting).into_iter().partition(|w| w.ids.is_empty());
            self.loads.waiting = wait;
            for w in ready {
                out.separated |= (w.then)(self);
            }
        }
        out
    }

    /// Decodes the files of `paths` that are not open yet side by side (a
    /// few at once), and opens them as documents in the background of the
    /// Files list. Returns why each one that failed could not be opened.
    pub(crate) fn open_many(&mut self, paths: &[PathBuf]) -> HashMap<PathBuf, String> {
        let mut todo: Vec<PathBuf> = Vec::new();
        for p in paths {
            if !self.docs.iter().any(|d| d.path.as_deref() == Some(p.as_path())) && !todo.contains(p) {
                todo.push(p.clone());
            }
        }
        let mut errors = HashMap::new();
        if todo.is_empty() {
            return errors;
        }
        let results: Vec<Result<af2_io::Opened, String>> = if todo.len() == 1 {
            vec![af2_io::open_file(&todo[0])]
        } else {
            let next = std::sync::atomic::AtomicUsize::new(0);
            let slots: Vec<Mutex<Option<Result<af2_io::Opened, String>>>> = todo.iter().map(|_| Mutex::new(None)).collect();
            std::thread::scope(|s| {
                for _ in 0..decode_slots().min(todo.len()) {
                    s.spawn(|| loop {
                        let i = next.fetch_add(1, std::sync::atomic::Ordering::Relaxed);
                        let Some(p) = todo.get(i) else { break };
                        let r = std::panic::catch_unwind(|| af2_io::open_file(p))
                            .unwrap_or_else(|_| Err(format!("Could not read {}.", p.display())));
                        *slots[i].lock().unwrap_or_else(|e| e.into_inner()) = Some(r);
                    });
                }
            });
            slots
                .into_iter()
                .map(|m| m.into_inner().unwrap_or_else(|e| e.into_inner()).unwrap_or_else(|| Err("Not read.".into())))
                .collect()
        };
        for (p, r) in todo.into_iter().zip(results) {
            match r {
                Ok(opened) => {
                    let rate = opened.buf.rate;
                    let mut doc = Doc::new(Some(p.clone()), opened.buf);
                    doc.set_file_markers(crate::extras::file_markers(&p, rate, doc.duration()));
                    self.docs.push(doc);
                    if self.current.is_none() {
                        self.current = Some(self.docs.len() - 1);
                    }
                }
                Err(e) => {
                    errors.insert(p, e);
                }
            }
        }
        errors
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    use af2_core::AudioBuffer;
    use std::time::Instant;

    fn dir(tag: &str) -> PathBuf {
        let d = std::env::temp_dir().join(format!("af2qt-load-{tag}-{}", std::process::id()));
        std::fs::create_dir_all(&d).unwrap();
        d
    }

    fn wav(path: &Path, secs: f64) {
        let rate = 48_000;
        let n = (secs * rate as f64) as usize;
        let l: Vec<f32> = (0..n).map(|i| ((i as f32) * 0.01).sin() * 0.5).collect();
        let buf = AudioBuffer { rate, channels: vec![l.clone(), l] };
        af2_io::write_wav(path, &buf, af2_io::WavFormat::Pcm16).unwrap();
    }

    /// An error without the addresses ffmpeg prints (they differ a run).
    fn no_addresses(e: &str) -> String {
        e.split(' ').filter(|w| !w.starts_with("0x")).collect::<Vec<_>>().join(" ")
    }

    fn poll_until(e: &mut Editor, pred: impl Fn(&ffi::LoadPoll) -> bool) -> ffi::LoadPoll {
        let t0 = Instant::now();
        loop {
            let r = e.load_poll();
            if pred(&r) {
                return r;
            }
            assert!(t0.elapsed() < Duration::from_secs(30), "the load never landed");
            std::thread::sleep(Duration::from_millis(5));
        }
    }

    #[test]
    fn a_file_opened_in_the_background_lands_as_load_would() {
        let d = dir("ok");
        let p = d.join("tone.wav");
        wav(&p, 3.0);
        let mut e = crate::new_editor_for_tests();
        let id = e.load_async(&p.to_string_lossy());
        assert!(id != 0);
        assert_eq!(e.load_async(&p.to_string_lossy()), id, "read once");
        assert_eq!(e.loading_names(), vec!["tone.wav".to_string()]);
        assert!(jobs::list().iter().any(|i| i.id == id && i.label == "Opening tone.wav") || e.docs.is_empty());
        let r = poll_until(&mut e, |r| !r.done.is_empty());
        assert_eq!(r.done.len(), 1);
        assert!(r.done[0].ok && r.done[0].error.is_empty());
        assert_eq!(e.docs.len(), 1);
        assert_eq!(e.current, Some(0));
        assert!((e.docs[0].duration() - 3.0).abs() < 1e-3);
        assert!(e.loading_names().is_empty());
        // Open now: it comes forward, nothing is read.
        assert_eq!(e.load_async(&p.to_string_lossy()), 0);
        let _ = std::fs::remove_dir_all(&d);
    }

    #[test]
    fn a_bad_file_gives_the_same_error_as_load() {
        let d = dir("bad");
        let p = d.join("junk.wav");
        std::fs::write(&p, b"this is not audio at all, not even close").unwrap();
        let mut e = crate::new_editor_for_tests();
        let sync = e.load(&p.to_string_lossy()).err().expect("an error");
        e.load_async(&p.to_string_lossy());
        let r = poll_until(&mut e, |r| !r.done.is_empty());
        assert!(!r.done[0].ok && !r.done[0].cancelled);
        assert_eq!(no_addresses(&r.done[0].error), no_addresses(&sync));
        assert!(e.docs.is_empty());
        // A missing file too.
        let missing = d.join("missing.wav");
        let sync = e.load(&missing.to_string_lossy()).err().expect("an error");
        e.load_async(&missing.to_string_lossy());
        let r = poll_until(&mut e, |r| !r.done.is_empty());
        assert_eq!(r.done[0].error, sync);
        let _ = std::fs::remove_dir_all(&d);
    }

    #[test]
    fn cancelling_drops_the_result() {
        let d = dir("cancel");
        let p = d.join("long.wav");
        wav(&p, 60.0);
        let mut e = crate::new_editor_for_tests();
        let id = e.load_async(&p.to_string_lossy());
        assert!(jobs::cancel(id) || e.load_poll().done.iter().any(|x| x.id == id));
        let r = poll_until(&mut e, |r| !r.done.is_empty());
        assert!(r.done[0].cancelled && !r.done[0].ok);
        assert!(e.docs.is_empty() && e.loading_names().is_empty());
        // Nothing lands later either.
        std::thread::sleep(Duration::from_millis(300));
        assert!(e.load_poll().done.is_empty());
        assert!(e.docs.is_empty());
        let _ = std::fs::remove_dir_all(&d);
    }

    #[test]
    fn what_waits_on_loads_runs_once_they_land() {
        let d = dir("then");
        let (a, b) = (d.join("a.wav"), d.join("b.wav"));
        wav(&a, 1.0);
        wav(&b, 1.0);
        let mut e = crate::new_editor_for_tests();
        let ids = vec![e.load_async(&a.to_string_lossy()), e.load_async(&b.to_string_lossy())];
        e.after_loads(ids, Box::new(|e: &mut Editor| e.docs.len() == 2));
        let r = poll_until(&mut e, |r| r.separated);
        assert!(r.separated);
        // Every file open already: it runs at the next poll.
        let ids = vec![e.load_async(&a.to_string_lossy())];
        e.after_loads(ids, Box::new(|_| true));
        assert!(e.load_poll().separated);
        let _ = std::fs::remove_dir_all(&d);
    }

    #[test]
    fn a_sessions_files_decode_side_by_side() {
        let d = dir("many");
        let paths: Vec<PathBuf> = (0..5).map(|i| d.join(format!("t{i}.wav"))).collect();
        for p in &paths {
            wav(p, 0.5);
        }
        let mut with_bad = paths.clone();
        with_bad.push(d.join("missing.wav"));
        let mut e = crate::new_editor_for_tests();
        let errors = e.open_many(&with_bad);
        assert_eq!(errors.len(), 1);
        assert!(errors.contains_key(&d.join("missing.wav")));
        assert_eq!(e.docs.len(), 5);
        for (doc, p) in e.docs.iter().zip(&paths) {
            assert_eq!(doc.path.as_deref(), Some(p.as_path()), "kept in order");
        }
        assert!(e.open_many(&paths).is_empty() && e.docs.len() == 5, "open ones are not read again");
        let _ = std::fs::remove_dir_all(&d);
    }
}
