// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.
// Included in `linked` (upstream's app/src/linked.rs in place): the work
// its `spawn` ran on a thread, and the names its State glue used.
// af2_bridge's session_files.rs keeps the jobs and places the clips.

/// The folder beside a session its session clips go in.
pub const LINKED_FOLDER: &str = FOLDER;

/// Where a session's mix is written in `dir` (the same file each time).
pub fn mix_file(dir: &Path, session: &Path) -> PathBuf {
    file_for(dir, session)
}

/// The same file (upstream's `same`).
pub fn same_file(a: &Path, b: &Path) -> bool {
    same(a, b)
}

/// The name a session clip goes by.
pub fn session_name(path: &Path) -> String {
    display_name(path)
}

/// A finished render (upstream's `Rendered`).
pub struct Mix {
    pub buf: AudioBuffer,
    pub file: PathBuf,
    pub stamp: String,
    pub name: String,
    pub notes: Vec<String>,
}

/// Renders `path`'s mix into `file`: from the file, or from `open` (that
/// session open here with its audio, as it is). What upstream's `spawn`
/// runs on its thread.
pub fn render_mix(
    path: &Path,
    open: Option<(Session, HashMap<MediaId, Arc<AudioBuffer>>)>,
    file: PathBuf,
) -> Result<Mix, String> {
    let stamp = stamp(path).unwrap_or_default();
    let (s, media, notes) = match open {
        Some((s, m)) => (s, m, Vec::new()),
        None => load(path)?,
    };
    let buf = render(&s, &media, &file)?;
    Ok(Mix { buf, file, stamp, name: display_name(path), notes })
}
