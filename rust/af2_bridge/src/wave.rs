// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.
// Adapted from AudiForm 2's app/src/waveform.rs (a channel name's
// right-click menu) and app/src/speakers.rs, © The Audiform2
// contributors, GPL-3.0-or-later.

//! The Waveform editor's channel names: which speaker each channel of a
//! surround file is for, set from its right-click menu. And the status
//! bar's note of dropped sound (upstream's dropouts.rs, used in place).

use std::sync::Mutex;
use std::time::Instant;

use af2_appcore::speakers;
use af2_upstream_app::dropouts::{self, Watch};

use crate::Editor;

/// The speakers a channel can be given, in the menu's order, by name.
pub(crate) fn speaker_names() -> Vec<String> {
    speakers::SPEAKERS.iter().map(|(_, n)| (*n).to_owned()).collect()
}

static DROPOUTS: Mutex<Option<Watch>> = Mutex::new(None);

/// Dropped sound for the status bar (upstream's ui.rs status row): looks
/// at the engine's counters and returns, while a burst shows (five
/// seconds after the last), [label, meaning, count, meaning, count...]
/// ("⚠ CPU ×3"); empty otherwise.
pub(crate) fn dropouts_poll() -> Vec<String> {
    let now = Instant::now();
    let mut w = DROPOUTS.lock().unwrap_or_else(|e| e.into_inner());
    let w = w.get_or_insert_with(Watch::default);
    w.poll(now);
    let Some((list, _)) = w.showing(now) else {
        return Vec::new();
    };
    let mut out = vec![dropouts::label(&list)];
    for (c, n) in list {
        out.push(c.meaning().to_owned());
        out.push(n.to_string());
    }
    out
}

impl Editor {
    /// Whether the open file's channels can be given speakers (three or
    /// more channels).
    pub(crate) fn speakers_assignable(&self) -> bool {
        self.doc().is_some_and(|d| speakers::assignable(d.channels()))
    }

    /// The speaker channel `k` is for (an index into speaker_names), or
    /// -1 without one.
    pub(crate) fn channel_speaker(&self, k: u32) -> i32 {
        self.doc()
            .filter(|d| speakers::assignable(d.channels()))
            .and_then(|d| speakers::bits_of(d).get(k as usize).copied())
            .map_or(-1, |b| b as i32)
    }

    /// Gives channel `k` speaker `bit`, reordering the channels into WAV
    /// order, as one undo step ("Assign Channel 1 to Centre").
    pub(crate) fn assign_speaker(&mut self, k: u32, bit: u32) -> bool {
        let changed = self.doc_mut().is_some_and(|d| d.assign_speaker(k as usize, bit));
        self.edited(changed)
    }
}

#[cfg(test)]
mod tests {
    use af2_core::AudioBuffer;

    #[test]
    fn no_dropouts_before_any_are_seen() {
        assert!(super::dropouts_poll().is_empty());
        assert!(super::dropouts_poll().is_empty());
    }

    #[test]
    fn a_surround_channel_takes_a_speaker_and_its_name_follows() {
        let mut e = crate::new_editor_for_tests();
        let mut buf = AudioBuffer::new(48_000, 6, 4);
        for (k, ch) in buf.channels.iter_mut().enumerate() {
            ch.fill(k as f32);
        }
        e.docs.push(af2_appcore::Doc::new(None, buf));
        e.current = Some(0);
        assert!(e.speakers_assignable());
        assert_eq!(e.channel_speaker(2), 2);
        assert_eq!(e.channel_name(0), "L");
        assert!(e.assign_speaker(0, 2));
        assert_eq!(e.undo_label(), "Assign Channel 1 to Centre");
        assert_eq!(e.doc().unwrap().buf().channels[0][0], 2.0);
        // Back pair as sides: the names follow the layout.
        assert!(e.assign_speaker(4, 9));
        assert_eq!(e.channel_long_name(5), "Left surround");
        assert_eq!(e.channel_long_name(4), "Right back");
        assert_eq!(super::speaker_names().len(), 18);
        e.docs[0] = af2_appcore::Doc::new(None, AudioBuffer::new(48_000, 2, 4));
        assert!(!e.speakers_assignable());
        assert_eq!(e.channel_speaker(0), -1);
    }
}
