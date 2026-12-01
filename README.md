# AudiForm2QT

A Qt 6 (Widgets) frontend for [AudiForm 2](https://github.com/AudiFormer/AudiForm2).

AudiForm 2's engine, DSP, effects and file I/O are kept as-is: they are
egui-free Rust crates, used in place from the `upstream/` submodule.
Only the UI is rewritten, in C++ with Qt Widgets, and it talks to the Rust core
through a small [cxx](https://cxx.rs) bridge (`rust/af2_bridge`).

```
upstream/            AudiForm 2 (git submodule): core crates used in place
rust/af2_appcore/    UI-free editor model (Doc, edits, undo, spectrogram),
                     adapted from upstream's app crate, with unit tests
rust/af2_bridge/     cxx bridge: the C++ side's view of the core
src/                 Qt Widgets frontend
  Session            owns the Rust editor; polled state -> Qt signals
  views/             TimeView (zoom/scroll), ruler, waveform, spectrogram
  widgets/           meters, dock panels (File Info, History)
tests/               GUI tests (QtTest, offscreen)
```

## Build

Needs Qt ≥ 6.5, CMake ≥ 3.22, Ninja, a Rust toolchain (≥ 1.80) and, on
Linux, the ALSA headers. [Corrosion](https://github.com/corrosion-rs/corrosion)
is fetched at configure time.

```bash
git submodule update --init
cmake -S . -B build -G Ninja
cmake --build build
./build/audiform2qt [file]
```

On Linux with PipeWire, audio output goes through ALSA, so you need the
`pipewire-alsa` package. Without it the device won't open: "No audio output" in
the status bar.

Tests: `cargo test -p af2_appcore -p af2_bridge` (model) and
`ctest --test-dir build` (GUI, offscreen; `AF2QT_TEST_SHOTS=<dir>` saves
pictures). Window snapshot: `audiform2qt --screenshot out.png file.wav`.

## Status

**Phase 1 (skeleton):** done.

**Phase 2 (Waveform editor):** done.
- Zoom and scroll (keys, Ctrl+wheel at the pointer, scrollbar, zoom to selection,
  stops at 32 px/sample) and an amplitude zoom
- Time ruler; click to set the cursor, drag to select, Shift+click to extend
- Cut, copy, paste (matched to the file's rate and channels), delete, crop,
  silence, insert silence
- Undo/redo, plus a History panel that jumps to any step
- Save / Save As to WAV, FLAC or MP3 (16/24-bit, 32-bit float), with markers;
  unsaved-changes prompts
- Spectral display under the waveform: stacked per channel, rendered off the UI
  thread, upstream's frequency scale (right-click for scale and FFT size)
- Spectral selections: Box, Lasso and Brush Select (Shift adds), Harmonics,
  stretching by the outline's edges, Spot Repair; Reduce 12/24 dB, Remove and
  Repair run in the background as one undo step; Play Selected Area plays only
  the selected sounds
- Markers: M or right-click the ruler to add, a Markers panel to rename, retime,
  change kind or remove; they move with edits, undo with them, and are read
  from and saved to the file
- Channel switches: click a channel's name to switch it off (silent, and edits
  pass it by), Ctrl+click to solo it
- Effects > Generate > Noise / Tones, with upstream's presets (and your own),
  Replace / Insert / Overlap, per-channel, Preview
- Several files open at once: a Files panel, File > New Audio File, Close; each
  file keeps its own view, selection, markers and history
- Play the selection, Loop Playback

## License

GPL-3.0-or-later (see `COPYING`), the same as AudiForm 2, whose core crates
this links. © The AudiForm 2 contributors for everything under `upstream/`.
