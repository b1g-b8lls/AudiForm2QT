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
// --- sessions: one-file sessions, New dialogs' choices, session archives
// (.audarc) and session clips, in place. What their State glue did is in
// the *_glue.rs files beside this one (af2_bridge's session_files.rs
// drives them); `sessions` stands in for the two helpers they take from
// upstream's sessions.rs.
pub mod sessions {
    //! The bits of upstream's app/src/sessions.rs the in-place files call
    //! (copied: that file leans on upstream's app state throughout).
    use std::time::{SystemTime, UNIX_EPOCH};

    /// A fresh number for a session (upstream's `new_key`).
    pub fn new_key() -> u64 {
        use std::sync::atomic::{AtomicU64, Ordering};
        static N: AtomicU64 = AtomicU64::new(0);
        let t = SystemTime::now().duration_since(UNIX_EPOCH).map(|d| d.as_nanos() as u64).unwrap_or(0);
        let mut z = t ^ N.fetch_add(0x9e37_79b9_7f4a_7c15, Ordering::Relaxed) ^ u64::from(std::process::id()) << 40;
        z = (z ^ (z >> 30)).wrapping_mul(0xbf58_476d_1ce4_e5b9);
        z = (z ^ (z >> 27)).wrapping_mul(0x94d0_49bb_1331_11eb);
        z ^ (z >> 31)
    }

    /// A session file's extension (upstream's `is_session_ext`).
    pub fn is_session_ext(ext: &str) -> bool {
        ext.eq_ignore_ascii_case("af2")
            || ext.eq_ignore_ascii_case("af27")
            || ext.eq_ignore_ascii_case(crate::session_pack::EXT)
            || af2_interop::is_session_ext(ext)
    }
}
#[allow(clippy::all, dead_code, unused_imports, unused_macros)]
pub mod session_pack {
    include!(concat!(env!("OUT_DIR"), "/session_pack.rs"));
    /// A member name that stays inside the pack (upstream's crate-wide `safe_name`).
    pub fn is_safe_name(n: &str) -> bool {
        safe_name(n)
    }
}
#[allow(clippy::all, dead_code, unused_imports, unused_macros)]
pub mod new_dialogs {
    include!(concat!(env!("OUT_DIR"), "/new_dialogs.rs"));
    /// The sample rates New Multitrack Session offers (upstream's `RATES`).
    pub const SAMPLE_RATES: [u32; 10] = RATES;
    /// A session name made safe for a folder (upstream's `clean_name`).
    pub fn session_folder_name(s: &str) -> String {
        clean_name(s)
    }
}
#[allow(clippy::all, dead_code, unused_imports, unused_macros)]
pub mod archive {
    include!(concat!(env!("OUT_DIR"), "/archive.rs"));
    include!("archive_glue.rs");
}
#[allow(clippy::all, dead_code, unused_imports, unused_macros)]
pub mod linked {
    include!(concat!(env!("OUT_DIR"), "/linked.rs"));
    include!("linked_glue.rs");
}
// --- end sessions
// --- media: the Video panel's decoding (video.rs) and the Visualizer
// (visualizer.rs with viz_ragdoll.rs), in place over a stand-in for the
// few egui types they carry (ui_stub.rs) and the theme colours they read
// (theme.rs). What their panels did besides drawing is in video/glue.rs
// and visualizer/glue.rs; af2_bridge's video.rs and viz.rs drive them.
pub mod theme;
pub mod ui_stub;
#[allow(clippy::all, dead_code, unused_imports, unused_macros)]
pub mod video {
    use crate::ui_stub;
    include!(concat!(env!("OUT_DIR"), "/video.rs"));
    #[warn(clippy::all, dead_code, unused_imports)]
    pub mod glue;
}
#[allow(clippy::all, dead_code, unused_imports, unused_macros)]
pub mod visualizer {
    use crate::state::data_dir;
    use crate::ui_stub;
    use crate::ui_stub::Color32;
    include!(concat!(env!("OUT_DIR"), "/visualizer.rs"));
    /// Upstream's `#[path = "viz_ragdoll.rs"] mod ragdoll;`.
    mod ragdoll {
        include!(concat!(env!("OUT_DIR"), "/viz_ragdoll.rs"));
    }
    #[warn(clippy::all, dead_code, unused_imports)]
    pub mod glue;
}
// --- end media
// --- mixwin: the Piano Roll's snap (drum rows and tuning lane above)
upstream!(piano_snap, "piano_snap.rs");
// --- end mixwin
// --- chrome: the spectrum's frequency view and the wheel rules (SpecView)
upstream!(zoom, "zoom.rs");
// --- end chrome
