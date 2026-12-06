// SPDX-License-Identifier: GPL-3.0-or-later
//! Prepares upstream interface files for use in place (see src/lib.rs).
//!
//! Each file named in `FILES` is read from `upstream/app/src`, has its
//! inner doc comments and inner attributes taken out (a file brought in
//! with `include!` can't have them), and loses every top-level item that
//! mentions egui (a helper drawing with it, say), then is written to
//! OUT_DIR for src/lib.rs to include. Nothing else changes: when upstream
//! changes the file, the next build has the change.
//!
//! The built-in translations are packed the way upstream's app/build.rs
//! packs them, for `i18n`.

use std::path::{Path, PathBuf};

/// Upstream app files used in place: keep in step with src/lib.rs.
const FILES: &[&str] = &[
    "i18n.rs", "chapters.rs", "sun.rs", "transport.rs", "dropouts.rs", "piano_tune.rs", "drum_roll.rs",
    "undo_audio.rs", // wave: undo keeps only what an edit changed
    "guide.rs",      // shell-guide: the Getting Started topics and tour
    "keymap.rs",     // shell: the shortcut commands, their keys and presets' format
    "plugin_view.rs", // fx: plug-in twins across formats and instrument groups
    "zoom.rs", // chrome: the spectrum's frequency view (SpecView) and the wheel rules
    // --- sessions: one-file sessions, archives, session clips, New dialogs
    "session_pack.rs", "new_dialogs.rs", "archive.rs", "linked.rs",
    // --- end sessions
    // --- media: the Video panel's decoding and the Visualizer's looks
    "video.rs", "visualizer.rs", "viz_ragdoll.rs",
    // --- end media
    "piano_snap.rs", // mixwin: the Piano Roll's snap values
];

// --- shell-guide: items dropped by word
/// Words (whole identifiers) whose top-level items a file also loses, for
/// files whose data is usable but whose glue needs upstream's app state:
/// guide.rs keeps its topics and tour, not the window that shows them.
fn dropped_words(file: &str) -> &'static [&'static str] {
    match file {
        "guide.rs" => &["State", "Theme"],
        // --- shell: the commands and key sets, not the live Keymap (its
        // methods read egui's input; af2_appcore::keymap ports what's needed).
        "keymap.rs" => &["Keymap"],
        // --- end shell
        // --- wave: undo_audio.rs's tests of upstream's Doc (its unit
        // tests of the audio kept stay; see inner_tests below).
        "undo_audio.rs" => &["Doc"],
        // --- end wave
        // --- fx: its tests lean on upstream's test helpers
        "plugin_view.rs" => &["feature_tests"],
        // --- end fx
        // --- chrome: without what needs upstream's time View (the Qt views
        // keep their own); the frequency view and the wheel rules stay.
        "zoom.rs" => &["View", "NOTCH"],
        // --- end chrome
        // --- sessions: their State glue goes (the Qt side has its own); the
        // tests that need upstream's effect registry or rack go too.
        "new_dialogs.rs" => &["State", "theme"],
        "archive.rs" => &["State", "fx", "export_audio_tests"],
        "linked.rs" => &["State"],
        // --- end sessions
        // --- media: the panels' egui drawing goes by word (see egui_kept)
        "video.rs" => &["State", "TextureHandle", "VideoUi", "ca"],
        "visualizer.rs" => &["State", "RichText"],
        // --- end media
        // --- mixwin: its test of the saved choice needs upstream's Prefs
        "piano_snap.rs" => &["settings"],
        // --- end mixwin
        _ => &[],
    }
}
// --- end shell-guide

fn main() {
    let root = PathBuf::from(std::env::var("CARGO_MANIFEST_DIR").unwrap()).join("../../upstream/app");
    let out = PathBuf::from(std::env::var("OUT_DIR").unwrap());
    println!("cargo:rerun-if-changed=build.rs");
    for f in FILES {
        let src = root.join("src").join(f);
        println!("cargo:rerun-if-changed={}", src.display());
        let text = std::fs::read_to_string(&src).unwrap_or_else(|e| panic!("{}: {e}", src.display()));
        // --- media: files whose few egui types are stood in for
        let text = if egui_kept(f) { text.replace("egui", "ui_stub") } else { text };
        // --- end media
        std::fs::write(out.join(f), prepare(&text, dropped_words(f))).unwrap();
    }
    pack_languages(&root.join("lang"), &out);
}

// --- media: egui stood in for
/// Files that keep their items that mention egui, over src/ui_stub.rs (a
/// stand-in for the few egui types their workings carry: a repaint
/// handle, a colour, an image); their drawing goes by word instead.
fn egui_kept(file: &str) -> bool {
    matches!(file, "video.rs" | "visualizer.rs")
}
// --- end media

/// Every `lang/<code>.lang` but English, deflated to `<code>.lang.z`.
fn pack_languages(dir: &Path, out: &Path) {
    println!("cargo:rerun-if-changed={}", dir.display());
    for e in std::fs::read_dir(dir).unwrap_or_else(|e| panic!("{}: {e}", dir.display())) {
        let p = e.unwrap().path();
        let Some(name) = p.file_name().and_then(|n| n.to_str()) else { continue };
        if !name.ends_with(".lang") || name == "en.lang" {
            continue;
        }
        println!("cargo:rerun-if-changed={}", p.display());
        let packed = miniz_oxide::deflate::compress_to_vec(&std::fs::read(&p).unwrap(), 10);
        std::fs::write(out.join(format!("{name}.z")), packed).unwrap();
    }
}

/// The file without inner docs/attributes and without top-level items
/// that mention egui (or one of `words`) or are out-of-line modules.
fn prepare(text: &str, words: &[&str]) -> String {
    let mut out = String::new();
    for item in items(text) {
        // An out-of-line `mod x;` would look for x.rs beside the copy in
        // OUT_DIR; those are upstream's own test suites over its whole app.
        let out_of_line_mod = item.lines().any(|l| {
            let t = l.trim();
            (t.starts_with("mod ") || t.starts_with("pub mod ")) && t.ends_with(';')
        });
        // --- wave: an inline test module loses only its tests that use a
        // dropped word, not all of them.
        let item = inner_tests(item, words);
        // --- end wave
        if item.contains("egui") || out_of_line_mod || words.iter().any(|w| mentions(&item, w)) {
            continue;
        }
        for line in item.lines() {
            let t = line.trim_start();
            if t.starts_with("//!") || t.starts_with("#![") {
                continue;
            }
            out.push_str(line);
            out.push('\n');
        }
    }
    out
}

// --- wave: test modules filtered inside
/// An inline `mod tests { ... }` without the items in it that mention one
/// of `words` (they use upstream's app state); any other item as it is.
fn inner_tests(item: String, words: &[&str]) -> String {
    if words.is_empty() || !item.contains("#[cfg(test)]") || !words.iter().any(|w| mentions(&item, w)) {
        return item;
    }
    let (Some(open), Some(close)) = (item.find("mod tests {").map(|i| i + "mod tests {".len()), item.rfind('}'))
    else {
        return item;
    };
    if close <= open {
        return item;
    }
    let kept: String = items(&item[open..close])
        .into_iter()
        .filter(|i| !words.iter().any(|w| mentions(i, w)))
        .collect();
    format!("{}{}\n{}", &item[..open], kept, &item[close..])
}
// --- end wave

/// Whether `item` uses `word` as a whole identifier.
fn mentions(item: &str, word: &str) -> bool {
    let ident = |c: char| c.is_ascii_alphanumeric() || c == '_';
    item.match_indices(word).any(|(at, _)| {
        let before = item[..at].chars().next_back();
        let after = item[at + word.len()..].chars().next();
        !before.is_some_and(ident) && !after.is_some_and(ident)
    })
}

/// Splits Rust source into top-level items, each with the comments and
/// attributes above it. Tracks braces outside strings, chars and comments.
fn items(text: &str) -> Vec<String> {
    let b = text.as_bytes();
    let (mut items, mut start, mut depth, mut i) = (Vec::new(), 0usize, 0i32, 0usize);
    let mut seen_code = false; // the current item has started (not only comments)
    while i < b.len() {
        let c = b[i];
        if c == b'/' && b.get(i + 1) == Some(&b'/') {
            while i < b.len() && b[i] != b'\n' {
                i += 1;
            }
            continue;
        }
        if c == b'/' && b.get(i + 1) == Some(&b'*') {
            let mut n = 1;
            i += 2;
            while i < b.len() && n > 0 {
                if b[i] == b'/' && b.get(i + 1) == Some(&b'*') {
                    n += 1;
                    i += 1;
                } else if b[i] == b'*' && b.get(i + 1) == Some(&b'/') {
                    n -= 1;
                    i += 1;
                }
                i += 1;
            }
            continue;
        }
        if c == b'r' && (b.get(i + 1) == Some(&b'"') || b.get(i + 1) == Some(&b'#'))
            && (i == 0 || !(b[i - 1].is_ascii_alphanumeric() || b[i - 1] == b'_'))
        {
            let mut j = i + 1;
            let mut hashes = 0;
            while b.get(j) == Some(&b'#') {
                hashes += 1;
                j += 1;
            }
            if b.get(j) == Some(&b'"') {
                j += 1;
                loop {
                    if j >= b.len() {
                        break;
                    }
                    if b[j] == b'"' && b[j + 1..].iter().take(hashes).filter(|&&h| h == b'#').count() == hashes {
                        j += 1 + hashes;
                        break;
                    }
                    j += 1;
                }
                i = j;
                seen_code = true;
                continue;
            }
        }
        if c == b'"' {
            i += 1;
            while i < b.len() && b[i] != b'"' {
                if b[i] == b'\\' {
                    i += 1;
                }
                i += 1;
            }
            i += 1;
            seen_code = true;
            continue;
        }
        if c == b'\'' {
            // A char literal ('x', '\n', '\u{..}', '{'), not a lifetime.
            if b.get(i + 1) == Some(&b'\\') {
                let mut j = i + 2;
                while j < b.len() && b[j] != b'\'' {
                    j += 1;
                }
                i = j + 1;
                continue;
            }
            let ch_len = text[i + 1..].chars().next().map_or(1, |c| c.len_utf8());
            if b.get(i + 1 + ch_len) == Some(&b'\'') {
                i += 2 + ch_len;
                continue;
            }
        }
        if !c.is_ascii_whitespace() && c != b'#' {
            seen_code = true;
        }
        match c {
            b'{' | b'(' | b'[' => depth += 1,
            b'}' | b')' | b']' => {
                depth -= 1;
                if depth == 0 && c == b'}' && seen_code && !next_is_continuation(&b[i + 1..]) {
                    let end = line_end(b, i);
                    items.push(text[start..end].to_string());
                    start = end;
                    i = end;
                    seen_code = false;
                    continue;
                }
            }
            b';' if depth == 0 => {
                let end = line_end(b, i);
                items.push(text[start..end].to_string());
                start = end;
                i = end;
                seen_code = false;
                continue;
            }
            _ => {}
        }
        i += 1;
    }
    if start < text.len() {
        items.push(text[start..].to_string());
    }
    items
}

/// After a top-level `}`: does the item go on (`} else`, `};`, `},`)?
fn next_is_continuation(rest: &[u8]) -> bool {
    let t = rest.iter().position(|c| !c.is_ascii_whitespace()).map(|p| &rest[p..]).unwrap_or(&[]);
    t.starts_with(b";") || t.starts_with(b",") || t.starts_with(b"else") || t.starts_with(b")")
}

/// Index just past the end of the line holding `i`.
fn line_end(b: &[u8], i: usize) -> usize {
    let mut j = i;
    while j < b.len() && b[j] != b'\n' {
        j += 1;
    }
    (j + 1).min(b.len())
}
