// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.

//! Background work, supervised in one place.
//!
//! Every long task the app runs off the interface thread (exports, stem
//! downloads and separations, pre-renders, archives, take saves, scans)
//! goes through [`spawn`]:
//!
//! - a panic in the task is caught and reported as an error, so whoever
//!   waits for the result is never left waiting forever;
//! - the task gets a [`Ctx`]: a cancel flag, and progress (a fraction or
//!   bytes, a status line) from which speed and time left are worked out;
//! - [`Class::Heavy`] tasks (those that keep processor cores busy) take
//!   turns: at most half the cores' worth run at once, so a separation,
//!   an export and pre-renders together don't starve playback;
//! - every running task is listed ([`list`]) for the Tasks view and for
//!   quitting: [`shutdown`] cancels those that may be cancelled, waits a
//!   while for them to stop, and stops the separation engine.
//!
//! Also here: what tasks writing files share ([`staging_path`],
//! [`free_bytes`], [`ensure_space`]).

use std::any::Any;
use std::panic::{catch_unwind, AssertUnwindSafe};
use std::path::{Path, PathBuf};
use std::sync::atomic::{AtomicBool, AtomicU64, Ordering};
use std::sync::mpsc::{channel, Receiver, TryRecvError};
use std::sync::{Arc, Condvar, Mutex, OnceLock};
use std::time::{Duration, Instant};

pub type JobId = u64;

/// How a task shares the computer.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Class {
    /// Keeps processor cores busy (rendering, separating, encoding): takes
    /// a turn ([`heavy_turn`]).
    Heavy,
    /// Waits on the disk or the network (downloads, copies): runs at once.
    Io,
    /// Short work for a picture (a scope mix): runs at once; the caller
    /// keeps only the newest.
    Light,
}

/// What quitting does with a task still running.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum OnQuit {
    /// Cancel it (it cleans up after itself).
    Cancel,
    /// Let it finish: stopping it would lose work (a recorded take being
    /// written). Quitting waits for it.
    Finish,
}

/// A task's progress, as the Tasks view shows it.
#[derive(Debug, Default)]
struct Progress {
    /// 0..1, or negative when not known (a busy bar).
    fraction: f32,
    status: String,
    /// Bytes done and in all (downloads), when counted in bytes.
    bytes: Option<(u64, u64)>,
    /// When the fraction or bytes began to move (for speed and time left).
    moving_since: Option<(Instant, f64)>,
}

struct Shared {
    id: JobId,
    label: String,
    on_quit: OnQuit,
    cancel: Arc<AtomicBool>,
    progress: Mutex<Progress>,
    /// Waiting for a heavy turn.
    waiting: AtomicBool,
}

/// What a running task is given.
#[derive(Clone)]
pub struct Ctx {
    shared: Arc<Shared>,
}

impl Ctx {
    /// A context not listed anywhere (tests, and code that only takes one).
    #[cfg_attr(not(test), allow(dead_code))]
    pub fn detached(label: &str) -> Ctx {
        Ctx { shared: new_shared(0, label.to_string(), OnQuit::Cancel, Arc::new(AtomicBool::new(false))) }
    }

    /// The flag cancelling sets, for code that polls an `AtomicBool`.
    pub fn cancel_flag(&self) -> &Arc<AtomicBool> {
        &self.shared.cancel
    }

    pub fn cancelled(&self) -> bool {
        self.shared.cancel.load(Ordering::Relaxed)
    }

    /// `Err("Cancelled.")` once cancelled, for `?` in a loop.
    pub fn check(&self) -> Result<(), String> {
        if self.cancelled() {
            Err(CANCELLED.into())
        } else {
            Ok(())
        }
    }

    fn with(&self, f: impl FnOnce(&mut Progress)) {
        let mut g = self.shared.progress.lock().unwrap_or_else(|e| e.into_inner());
        f(&mut g);
    }

    /// How far along, 0..1 (negative: not known).
    pub fn set_fraction(&self, f: f32) {
        self.with(|g| {
            g.fraction = f;
            if f > 0.0 && g.moving_since.is_none() {
                g.moving_since = Some((Instant::now(), f as f64));
            }
        });
    }

    pub fn set_status(&self, s: impl Into<String>) {
        let s = s.into();
        self.with(|g| g.status = s);
    }

    /// Bytes done of `total` (0: not known); sets the fraction too.
    pub fn set_bytes(&self, done: u64, total: u64) {
        self.with(|g| {
            g.bytes = Some((done, total));
            g.fraction = if total > 0 { (done as f64 / total as f64).min(1.0) as f32 } else { -1.0 };
            if done > 0 && g.moving_since.is_none() {
                g.moving_since = Some((Instant::now(), done as f64));
            }
        });
    }

    /// Starts speed and time left afresh (a new phase, a resumed download).
    pub fn restart_clock(&self) {
        self.with(|g| g.moving_since = None);
    }
}

/// The error a cancelled task returns.
pub const CANCELLED: &str = "Cancelled.";

/// A task's result, waited for without blocking.
pub struct Handle<T> {
    id: JobId,
    rx: Receiver<Result<T, String>>,
    ctx: Ctx,
    done: Option<Result<T, String>>,
}

impl<T> Handle<T> {
    pub fn id(&self) -> JobId {
        self.id
    }

    pub fn ctx(&self) -> &Ctx {
        &self.ctx
    }

    pub fn cancel(&self) {
        self.ctx.shared.cancel.store(true, Ordering::SeqCst);
    }

    /// The result once there is one (taken: later calls return None).
    pub fn try_take(&mut self) -> Option<Result<T, String>> {
        if self.done.is_none() {
            match self.rx.try_recv() {
                Ok(r) => self.done = Some(r),
                Err(TryRecvError::Empty) => return None,
                // The thread went without a word (it cannot, but never
                // leave anyone waiting).
                Err(TryRecvError::Disconnected) => self.done = Some(Err(stopped(None))),
            }
        }
        self.done.take()
    }

    /// Waits for the result (tests; never on the interface thread).
    #[cfg_attr(not(test), allow(dead_code))]
    pub fn wait(mut self) -> Result<T, String> {
        if let Some(r) = self.done.take() {
            return r;
        }
        self.rx.recv().unwrap_or_else(|_| Err(stopped(None)))
    }

    /// How far along, 0..1 (negative: not known).
    pub fn fraction(&self) -> f32 {
        self.ctx.shared.progress.lock().map_or(-1.0, |g| g.fraction)
    }

    pub fn status(&self) -> String {
        self.ctx.shared.progress.lock().map_or_else(|_| String::new(), |g| g.status.clone())
    }
}

/// The running tasks.
fn registry() -> &'static (Mutex<Vec<Arc<Shared>>>, Condvar) {
    static R: OnceLock<(Mutex<Vec<Arc<Shared>>>, Condvar)> = OnceLock::new();
    R.get_or_init(|| (Mutex::new(Vec::new()), Condvar::new()))
}

fn new_shared(id: JobId, label: String, on_quit: OnQuit, cancel: Arc<AtomicBool>) -> Arc<Shared> {
    Arc::new(Shared {
        id,
        label,
        on_quit,
        cancel,
        progress: Mutex::new(Progress { fraction: -1.0, ..Default::default() }),
        waiting: AtomicBool::new(false),
    })
}

fn panic_text(p: &(dyn Any + Send)) -> Option<String> {
    p.downcast_ref::<&str>().map(|s| s.to_string()).or_else(|| p.downcast_ref::<String>().cloned())
}

fn stopped(why: Option<String>) -> String {
    match why {
        Some(w) => format!("The task stopped unexpectedly ({w})."),
        None => "The task stopped unexpectedly.".into(),
    }
}

/// Runs `work` on a thread of its own, supervised (see the module).
pub fn spawn<T: Send + 'static>(
    label: impl Into<String>,
    class: Class,
    work: impl FnOnce(&Ctx) -> Result<T, String> + Send + 'static,
) -> Handle<T> {
    spawn_with(label, class, OnQuit::Cancel, None, work)
}

/// [`spawn`] with what quitting does, and an existing cancel flag to use
/// (for code that already hands one out).
pub fn spawn_with<T: Send + 'static>(
    label: impl Into<String>,
    class: Class,
    on_quit: OnQuit,
    cancel: Option<Arc<AtomicBool>>,
    work: impl FnOnce(&Ctx) -> Result<T, String> + Send + 'static,
) -> Handle<T> {
    static NEXT: AtomicU64 = AtomicU64::new(1);
    let id = NEXT.fetch_add(1, Ordering::Relaxed);
    let shared = new_shared(id, label.into(), on_quit, cancel.unwrap_or_default());
    let ctx = Ctx { shared: shared.clone() };
    if class != Class::Light {
        registry().0.lock().unwrap_or_else(|e| e.into_inner()).push(shared.clone());
    }
    let (tx, rx) = channel();
    let c2 = ctx.clone();
    let spawned = std::thread::Builder::new().name(format!("af2-job-{id}")).spawn(move || {
        let r = catch_unwind(AssertUnwindSafe(|| {
            let _turn = if class == Class::Heavy { Some(heavy_turn(&c2)?) } else { None };
            work(&c2)
        }));
        let r = r.unwrap_or_else(|p| Err(stopped(panic_text(p.as_ref()))));
        // Off the list before the result is seen, so a caller that gets
        // it never finds the task still listed.
        unlist(c2.shared.id);
        let _ = tx.send(r);
    });
    if let Err(e) = spawned {
        unlist(id);
        let (tx, rx2) = channel();
        let _ = tx.send(Err(format!("Could not start the task ({e}).")));
        return Handle { id, rx: rx2, ctx, done: None };
    }
    Handle { id, rx, ctx, done: None }
}

fn unlist(id: JobId) {
    let (m, cv) = registry();
    m.lock().unwrap_or_else(|e| e.into_inner()).retain(|s| s.id != id);
    cv.notify_all();
}

/// How many heavy tasks run at once: half the cores, one to four (as
/// pre-renders always did).
pub fn heavy_slots() -> usize {
    std::thread::available_parallelism().map_or(2, |n| n.get() / 2).clamp(1, 4)
}

fn gate() -> &'static (Mutex<usize>, Condvar) {
    static G: OnceLock<(Mutex<usize>, Condvar)> = OnceLock::new();
    G.get_or_init(|| (Mutex::new(0), Condvar::new()))
}

/// A heavy turn, held until dropped.
pub struct Turn(());

impl Drop for Turn {
    fn drop(&mut self) {
        let (m, cv) = gate();
        let mut busy = m.lock().unwrap_or_else(|e| e.into_inner());
        *busy = busy.saturating_sub(1);
        cv.notify_all();
    }
}

/// Waits for a heavy turn (cancelling while waiting gives up).
pub fn heavy_turn(ctx: &Ctx) -> Result<Turn, String> {
    let (m, cv) = gate();
    let most = heavy_slots();
    let mut busy = m.lock().unwrap_or_else(|e| e.into_inner());
    let mut said = false;
    while *busy >= most {
        if ctx.cancelled() {
            return Err(CANCELLED.into());
        }
        if !said {
            ctx.shared.waiting.store(true, Ordering::Relaxed);
            said = true;
        }
        busy = cv.wait_timeout(busy, Duration::from_millis(200)).unwrap_or_else(|e| e.into_inner()).0;
    }
    *busy += 1;
    ctx.shared.waiting.store(false, Ordering::Relaxed);
    Ok(Turn(()))
}

/// A running task, as listed.
#[derive(Clone, Debug)]
pub struct Info {
    pub id: JobId,
    pub label: String,
    /// 0..1, negative when not known.
    pub fraction: f32,
    /// The status line, with speed and time left when they are known.
    pub status: String,
    /// Seconds left, negative when not known.
    pub eta: f64,
    pub cancelled: bool,
    /// Quitting waits for it to finish instead of cancelling it.
    pub must_finish: bool,
}

fn bytes_text(b: f64) -> String {
    af2_separation::size_text(b.max(0.0) as u64)
}

fn info(s: &Shared) -> Info {
    let g = s.progress.lock().unwrap_or_else(|e| e.into_inner());
    let mut status = g.status.clone();
    let mut eta = -1.0;
    if let Some((t0, at0)) = g.moving_since {
        let secs = t0.elapsed().as_secs_f64();
        if secs > 1.5 {
            match g.bytes {
                Some((done, total)) => {
                    let rate = (done as f64 - at0) / secs;
                    if rate > 0.0 {
                        let speed = format!("{}/s", bytes_text(rate));
                        status = if status.is_empty() { speed } else { format!("{status} · {speed}") };
                        if total > done {
                            eta = (total - done) as f64 / rate;
                        }
                    }
                }
                None if g.fraction > 0.0 => {
                    let rate = (g.fraction as f64 - at0) / secs;
                    if rate > 0.0 {
                        eta = (1.0 - g.fraction as f64).max(0.0) / rate;
                    }
                }
                None => {}
            }
        }
    }
    let waiting = s.waiting.load(Ordering::Relaxed);
    if waiting {
        status = "Waiting for another task to finish".into();
    }
    Info {
        id: s.id,
        label: s.label.clone(),
        fraction: g.fraction,
        status,
        eta,
        cancelled: s.cancel.load(Ordering::Relaxed),
        must_finish: s.on_quit == OnQuit::Finish,
    }
}

/// The running tasks, oldest first (light ones are not listed).
pub fn list() -> Vec<Info> {
    let g = registry().0.lock().unwrap_or_else(|e| e.into_inner());
    let mut v: Vec<Info> = g.iter().map(|s| info(s)).collect();
    v.sort_by_key(|i| i.id);
    v
}

/// Cancels a listed task (false when it is not running).
pub fn cancel(id: JobId) -> bool {
    let g = registry().0.lock().unwrap_or_else(|e| e.into_inner());
    match g.iter().find(|s| s.id == id) {
        Some(s) => {
            s.cancel.store(true, Ordering::SeqCst);
            true
        }
        None => false,
    }
}

/// Quitting: cancels every task that may be cancelled, waits up to
/// `wait` for them all to stop (those that must finish too), then stops
/// the separation engine. True when nothing is left running.
pub fn shutdown(wait: Duration) -> bool {
    let (m, cv) = registry();
    let deadline = Instant::now() + wait;
    let mut g = m.lock().unwrap_or_else(|e| e.into_inner());
    for s in g.iter().filter(|s| s.on_quit == OnQuit::Cancel) {
        s.cancel.store(true, Ordering::SeqCst);
    }
    while !g.is_empty() {
        let now = Instant::now();
        if now >= deadline {
            break;
        }
        g = cv.wait_timeout(g, deadline - now).unwrap_or_else(|e| e.into_inner()).0;
    }
    let clear = g.is_empty();
    drop(g);
    // Not upstream's stop_engine directly: it waits for a running (or
    // hung) separation to let go of the engine, which would hang quitting.
    crate::stems::stop_engine_now();
    clear
}

// --- Files -----------------------------------------------------------------

/// Where `target` is written before it is renamed into place: a hidden
/// file in the same folder (so the rename stays on one disk) that keeps
/// the extension (formats are read from it).
pub fn staging_path(target: &Path) -> PathBuf {
    let name = target.file_name().map_or_else(|| "file".into(), |n| n.to_string_lossy().into_owned());
    let ext = target.extension().map(|e| format!(".{}", e.to_string_lossy())).unwrap_or_default();
    target.with_file_name(format!(".{name}.saving-{}{ext}", std::process::id()))
}

/// Writes through `write` to a staging file beside `target`, then renames
/// it into place: on an error (or a panic) `target` is left as it was and
/// the staging file is removed. Errors name `target`, not the staging file.
pub fn write_atomically<T>(target: &Path, write: impl FnOnce(&Path) -> Result<T, String>) -> Result<T, String> {
    let tmp = staging_path(target);
    let r = catch_unwind(AssertUnwindSafe(|| write(&tmp))).unwrap_or_else(|p| Err(stopped(panic_text(p.as_ref()))));
    let r = r.and_then(|v| {
        std::fs::rename(&tmp, target).map_err(|e| format!("Could not replace {}: {e}", target.display()))?;
        Ok(v)
    });
    r.map_err(|e| {
        let _ = std::fs::remove_file(&tmp);
        e.replace(&tmp.display().to_string(), &target.display().to_string())
    })
}

/// The app's folder for work files (`<data>/work`), on the same disk as
/// its other files rather than in a small temporary folder held in memory.
pub fn work_root() -> PathBuf {
    af2_separation::app_dir().join("work")
}

/// Runs blocking `work` on a scoped thread of its own and calls `tick`
/// about every 100 ms until it is done (to pass progress or a cancel on to
/// code that only counts in its own atomics). A panic in `work` is passed
/// on to the caller (whose task reports it).
pub fn watch_while<T: Send>(work: impl FnOnce() -> T + Send, mut tick: impl FnMut()) -> T {
    std::thread::scope(|scope| {
        let h = scope.spawn(work);
        while !h.is_finished() {
            tick();
            std::thread::sleep(Duration::from_millis(100));
        }
        tick();
        h.join().unwrap_or_else(|p| std::panic::resume_unwind(p))
    })
}

/// Removes work folders left by runs that are no longer running (a
/// crash, a forced quit), and `af2-separate-*`/`af2-enhance*` folders the
/// separation left in `temp` (the system's temporary folder by default).
pub fn sweep_work(temp: &Path) -> usize {
    let mut n = 0;
    let pid_of = |name: &str| -> Option<u32> {
        // `<tag>-<pid>-<n>` or `af2-separate-<pid>...`
        name.split('-').filter_map(|p| p.parse::<u32>().ok()).next()
    };
    let alive = |pid: u32| pid == std::process::id() || process_alive(pid);
    if let Ok(rd) = std::fs::read_dir(work_root()) {
        for e in rd.flatten() {
            let name = e.file_name().to_string_lossy().into_owned();
            if pid_of(&name).is_some_and(|p| !alive(p)) && std::fs::remove_dir_all(e.path()).is_ok() {
                n += 1;
            }
        }
    }
    if let Ok(rd) = std::fs::read_dir(temp) {
        for e in rd.flatten() {
            let name = e.file_name().to_string_lossy().into_owned();
            if name.starts_with("af2-separate-") && pid_of(&name).is_some_and(|p| !alive(p)) && std::fs::remove_dir_all(e.path()).is_ok() {
                n += 1;
            }
        }
    }
    n
}

#[cfg(unix)]
fn process_alive(pid: u32) -> bool {
    Path::new(&format!("/proc/{pid}")).exists() || !Path::new("/proc/self").exists()
}

#[cfg(not(unix))]
fn process_alive(_pid: u32) -> bool {
    // Without a cheap check, a folder is kept (it is only space).
    true
}

/// Free space on the disk holding `path` (or its nearest existing
/// parent), in bytes; None when it cannot be told.
pub fn free_bytes(path: &Path) -> Option<u64> {
    let mut p = path.to_path_buf();
    while !p.exists() {
        p = p.parent()?.to_path_buf();
    }
    free_bytes_at(&p)
}

#[cfg(unix)]
fn free_bytes_at(p: &Path) -> Option<u64> {
    // `df` is everywhere on Unix and needs no bindings: -P for one line a
    // disk, -k for kilobytes.
    let out = std::process::Command::new("df").arg("-Pk").arg(p).output().ok()?;
    let text = String::from_utf8_lossy(&out.stdout);
    let line = text.lines().nth(1)?;
    let kb: u64 = line.split_whitespace().nth(3)?.parse().ok()?;
    Some(kb * 1024)
}

#[cfg(windows)]
fn free_bytes_at(p: &Path) -> Option<u64> {
    use std::os::windows::ffi::OsStrExt;
    #[link(name = "kernel32")]
    extern "system" {
        fn GetDiskFreeSpaceExW(dir: *const u16, avail: *mut u64, total: *mut u64, free: *mut u64) -> i32;
    }
    let wide: Vec<u16> = p.as_os_str().encode_wide().chain(std::iter::once(0)).collect();
    let mut avail = 0u64;
    // SAFETY: `wide` is a NUL-terminated path; the out pointers are valid.
    let ok = unsafe { GetDiskFreeSpaceExW(wide.as_ptr(), &mut avail, std::ptr::null_mut(), std::ptr::null_mut()) };
    (ok != 0).then_some(avail)
}

#[cfg(not(any(unix, windows)))]
fn free_bytes_at(_p: &Path) -> Option<u64> {
    None
}

/// `Err` with a plain message when the disk holding `path` has less than
/// `need` bytes free (and a margin); Ok when it has, or cannot be told.
pub fn ensure_space(path: &Path, need: u64, what: &str) -> Result<(), String> {
    const MARGIN: u64 = 200 << 20;
    match free_bytes(path) {
        Some(free) if free < need.saturating_add(MARGIN) => Err(format!(
            "There is not enough free space for {what}: it needs about {}, and {} is free on the disk holding {}.",
            bytes_text(need as f64),
            bytes_text(free as f64),
            path.display()
        )),
        _ => Ok(()),
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn a_panicking_task_reports_an_error_and_leaves_the_list() {
        let h = spawn("boom", Class::Io, |_| -> Result<(), String> { panic!("index out of bounds") });
        let id = h.id();
        let e = h.wait().unwrap_err();
        assert!(e.contains("stopped unexpectedly") && e.contains("index out of bounds"), "{e}");
        assert!(list().iter().all(|i| i.id != id));
    }

    #[test]
    fn cancel_reaches_the_task_and_progress_shows() {
        let mut h = spawn("count", Class::Io, |ctx| {
            ctx.set_status("Counting");
            for i in 0..1000 {
                ctx.check()?;
                ctx.set_fraction(i as f32 / 1000.0);
                std::thread::sleep(Duration::from_millis(2));
            }
            Ok(1)
        });
        std::thread::sleep(Duration::from_millis(30));
        assert!(list().iter().any(|i| i.id == h.id() && i.status.starts_with("Counting")));
        assert!(cancel(h.id()));
        let r = loop {
            if let Some(r) = h.try_take() {
                break r;
            }
            std::thread::sleep(Duration::from_millis(5));
        };
        assert_eq!(r.unwrap_err(), CANCELLED);
    }

    #[test]
    fn heavy_tasks_take_turns() {
        let running = Arc::new(AtomicU64::new(0));
        let most = Arc::new(AtomicU64::new(0));
        let hs: Vec<_> = (0..heavy_slots() + 3)
            .map(|_| {
                let (r, m) = (running.clone(), most.clone());
                spawn("heavy", Class::Heavy, move |_| {
                    let now = r.fetch_add(1, Ordering::SeqCst) + 1;
                    m.fetch_max(now, Ordering::SeqCst);
                    std::thread::sleep(Duration::from_millis(30));
                    r.fetch_sub(1, Ordering::SeqCst);
                    Ok(())
                })
            })
            .collect();
        for h in hs {
            h.wait().unwrap();
        }
        assert!(most.load(Ordering::SeqCst) as usize <= heavy_slots());
    }

    #[test]
    fn writing_atomically_keeps_the_old_file_on_failure() {
        let dir = std::env::temp_dir().join(format!("af2qt-jobs-{}", std::process::id()));
        std::fs::create_dir_all(&dir).unwrap();
        let t = dir.join("a.wav");
        std::fs::write(&t, b"old").unwrap();
        let e = write_atomically(&t, |p| {
            std::fs::write(p, b"half").unwrap();
            Err::<(), _>(format!("disk full writing {}", p.display()))
        })
        .unwrap_err();
        assert!(e.contains("a.wav") && !e.contains(".saving-"), "{e}");
        assert_eq!(std::fs::read(&t).unwrap(), b"old");
        write_atomically(&t, |p| std::fs::write(p, b"new").map_err(|e| e.to_string())).unwrap();
        assert_eq!(std::fs::read(&t).unwrap(), b"new");
        assert_eq!(std::fs::read_dir(&dir).unwrap().count(), 1);
        let _ = std::fs::remove_dir_all(&dir);
    }

    #[test]
    fn free_space_is_told_and_too_little_is_refused() {
        let tmp = std::env::temp_dir();
        assert!(free_bytes(&tmp.join("not/made/yet")).is_some_and(|b| b > 0));
        assert!(ensure_space(&tmp, u64::MAX / 4, "the test").unwrap_err().contains("not enough free space"));
        assert!(ensure_space(&tmp, 1, "the test").is_ok());
    }
}
