// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.

//! One-file sessions (`.audpack`): the session and its audio in a single
//! file. Upstream's app/src/session_pack.rs, compiled in place by
//! af2_upstream_app (its pack format, safe writing, and the index and
//! member reads one-file backups use).

pub use af2_upstream_app::session_pack::*;
