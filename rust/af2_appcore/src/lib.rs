// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.
// Adapted from AudiForm 2's app/src/state.rs (Doc and the Waveform
// editor's edits), © The Audiform2 contributors, GPL-3.0-or-later.

//! The editor's model, with no UI in it: what upstream keeps inside its
//! egui app crate, separated so the Qt frontend (through the bridge) and
//! the tests share one implementation.

pub mod autosave;
pub mod backups; // --- sessions: one-file backups, Restore From Backup (upstream sessions.rs)
pub mod channels;
pub mod chapters;
pub mod fx;
pub mod plugin_face; // --- fx: the device panel's layout (upstream plugin_face.rs)
pub mod keymap; // --- shell: keyboard shortcut presets (upstream keymap.rs)
pub mod layers; // --- multi: unfolded layers (upstream layers.rs)
pub mod diagnostics;
mod doc;
pub mod peaks; // the waveform's min/max pyramid, updated in part after an edit
pub mod overlap;
pub mod project;
pub mod project_midi;
pub mod project_ops;
pub mod rack_presets;
pub mod record;
pub mod separate;
pub mod session_pack;
pub mod spec_sel;
pub mod speakers;
pub mod spoken;
pub mod synth_params;
pub mod spectral;
pub mod classic_themes;
pub mod theme;
// --- chrome: the level knob over the Waveform (upstream level_hud.rs)
pub mod level_hud;
// --- end chrome
pub mod live; // live themes: day into night by the sun (src/chrome/LiveTheme)
pub mod sun;

pub use channels::ChannelSet;
pub use doc::{Doc, Place, Snapshot};
pub use project::{ClipBoard, Project, Snap};
