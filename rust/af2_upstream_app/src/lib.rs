// SPDX-License-Identifier: GPL-3.0-or-later
//! AudiForm 2's own interface code, used in place.
//!
//! These modules are upstream's `app/src` files, compiled from the
//! submodule (prepared by build.rs: inner docs and any egui helper taken
//! out, nothing else). They hold the parts of the interface that don't
//! draw: the translations, chapter files, the transport's rules, dropout
//! codes, the piano roll's tuning lane and drum names, the Getting Started guide's
//! topics. Moving the submodule
//! brings their changes with it, as for the core crates; their own tests
//! run with ours (`cargo test -p af2_upstream_app`).
//!
//! To use another upstream file in place: add it to `FILES` in build.rs and
//! a module here, and mark it `=` in docs/upstream-map.tsv. It can use the
//! core crates and std, but not upstream's app state (`crate::state` and
//! the like); a file that needs that stays ported by hand.

/// What upstream's files ask of its app state, given by this program.
pub mod state {
    use std::path::PathBuf;
    use std::sync::OnceLock;

    static DATA: OnceLock<PathBuf> = OnceLock::new();

    /// Sets the program's data folder (Qt's AppDataLocation); once, at start.
    pub fn set_data_dir(dir: PathBuf) {
        let _ = DATA.set(dir);
    }

    /// The program's data folder; a temporary one until it is set (tests).
    pub fn data_dir() -> PathBuf {
        DATA.get_or_init(|| std::env::temp_dir().join("af2qt-test-profile").join(std::process::id().to_string()))
            .clone()
    }
}

macro_rules! upstream {
    ($name:ident, $file:literal) => {
        #[allow(clippy::all, dead_code, unused_imports, unused_macros)]
        pub mod $name {
            include!(concat!(env!("OUT_DIR"), "/", $file));
        }
    };
}

upstream!(i18n, "i18n.rs");
upstream!(chapters, "chapters.rs");
upstream!(sun, "sun.rs");
upstream!(transport, "transport.rs");
upstream!(dropouts, "dropouts.rs");
upstream!(piano_tune, "piano_tune.rs");
upstream!(drum_roll, "drum_roll.rs");
// --- shell-guide: the Getting Started topics and tour
upstream!(guide, "guide.rs"); // its own topic test runs here too
// --- end shell-guide
// --- shell: keyboard shortcuts. Upstream's keymap.rs over a stand-in for
// egui's Key and Modifiers (egui_key.rs): its commands, labels, groups and
// default and Audition Style keys.
pub mod egui_key;
#[allow(clippy::all, dead_code, unused_imports, unused_macros)]
pub mod keymap {
    use crate::egui_key::{Key, Modifiers};
    include!(concat!(env!("OUT_DIR"), "/keymap.rs"));
}
// --- end shell
upstream!(undo_audio, "undo_audio.rs"); // wave: undo keeps only what an edit changed
upstream!(plugin_view, "plugin_view.rs"); // fx: plug-in twins across formats, menus' hidden copies
