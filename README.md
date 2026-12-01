# AudiForm2QT

A Qt 6 (Widgets) frontend for [AudiForm 2](https://github.com/AudiFormer/AudiForm2).

AudiForm 2's engine, DSP, effects and file I/O are kept as-is: they are
egui-free Rust crates, used in place from the `upstream/` submodule.
Only the UI is rewritten, in C++ with Qt Widgets, and it talks to the Rust core
through a small [cxx](https://cxx.rs) bridge (`rust/af2_bridge`).

```
upstream/            AudiForm 2 (git submodule): core crates used in place
rust/af2_bridge/     cxx bridge: the C++ side's view of the core
src/                 Qt Widgets frontend
  Session            owns the Rust player; polled state -> Qt signals
  views/             custom-painted editors (WaveformView, …)
  widgets/           meters, dock panels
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

Rust-side tests: `cargo test -p af2_bridge`.
Window snapshot for testing: `audiform2qt --screenshot out.png file.wav`.

## Status

**Phase 1 (skeleton):** open a file (any format AudiForm 2 decodes), see every
channel's waveform, set the cursor, and play/stop with a playhead and peak meter.
The File Info panel is a dock.

Next up is **Phase 2, the Waveform editor**: zoom, selection, spectral display,
cut/copy/paste and undo.

## License

GPL-3.0-or-later (see `COPYING`), the same as AudiForm 2, whose core crates
this links. © The AudiForm 2 contributors for everything under `upstream/`.
