# AudiForm2QT

[![CI](https://github.com/b1g-b8lls/AudiForm2QT/actions/workflows/ci.yml/badge.svg)](https://github.com/b1g-b8lls/AudiForm2QT/actions/workflows/ci.yml)

**AudiForm 2, rebuilt with a native Qt interface.**

[AudiForm 2](https://github.com/AudiFormer/AudiForm2) is a free audio editor
for recording, editing, mixing and repairing sound. AudiForm2QT keeps its
engine and effects as they are and gives it a new interface built with
[Qt](https://www.qt.io), the toolkit behind many desktop apps.

> **Work in progress.** AudiForm2QT does nearly everything AudiForm 2 does,
> but it's young and not yet battle-tested. Expect rough edges, and keep
> backups of anything important. [What's not finished](#whats-not-finished)
> lists the known gaps, and [docs/parity-qt.md](docs/parity-qt.md) compares
> it with AudiForm 2 feature by feature.

---

## What you can do with it

**Edit audio**
- Open WAV, FLAC, MP3 and every other format AudiForm 2 reads; save as WAV,
  FLAC or MP3.
- Cut, copy, paste, trim, fade, silence and undo any step.
- A spectral view under the waveform to see sounds and paint them away: clicks,
  coughs, hums.
- Markers, several files open at once, and a full undo history.
- A level knob over the waveform, and zoom into the frequencies.

**Mix in a multitrack session**
- Tracks, buses, sends, faders and a mixer.
- Clips you can move, trim, fade, split and crossfade.
- Automation for volume, pan and any effect setting.
- An Inspector for the selected track, session clips (another session's
  mix as one clip), and a video track to work to.
- Automatic session backups, and session archives that carry all the audio
  in one file; timeline export for video editors (OTIO).
- Export a mixdown or separate track stems, with loudness targets for
  streaming or broadcast.

**Record**
- Record into a file or onto several tracks at once, each with its own input.
- Monitor your input live through the track's effects.

**Effects and repair**
- All 35 of AudiForm 2's effects, each with its own window and presets: EQs,
  compressors, reverbs, delays, an amp model, tube tools and more.
- An effects rack on every clip, track and the master.
- Diagnostics that find clicks, clipped peaks and dead air, plus noise
  reduction from a noise print.
- Spoken-word tools: auto ducking, speaker balance, strip silence and podcast
  chapters.
- AI stem separation (vocals, instruments, denoise), run on your own computer.

**MIDI and instruments**
- MIDI tracks with a piano roll, a built-in synth (14 models) and drum kits.
- Tempo maps, a metronome, MIDI keyboard input, and MIDI file import and
  export.

**Surround and 3D**
- 3D Space sessions from stereo up to 7.1.4, with headphone (binaural)
  monitoring and export.

**Analysis**
- Loudness, level statistics, phase wheel, spectrum and level meters, and a
  Visualizer that moves with the music.

**Make it yours**
- All of AudiForm 2's themes, with their full look: Zero Point's glass panels
  and moving grid, Mall Pastel '95's neon and marble (it even follows the
  sunset), Grey Desktop '95's classic windows and more.
- Start-up splash screens and jingles, themed mouse pointers.
- Your own theme files, workspaces, favorite effects and keyboard shortcuts.

---

## Getting it

There are no ready-made downloads yet, so for now you build it from source (see
below). It's developed and tested on Linux.

### Building from source

You'll need:

- **Qt 6.7 or newer**
- **CMake 3.22 or newer** and **Ninja**
- **Rust 1.80 or newer** ([rustup.rs](https://rustup.rs))
- On Linux, the **ALSA development headers** (`libasound2-dev` on
  Debian/Ubuntu, `alsa-lib` on Arch)

Then:

```bash
git clone --recursive https://github.com/b1g-b8lls/AudiForm2QT.git
cd AudiForm2QT
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build
./build/audiform2qt
```

You can also pass audio files to open: `./build/audiform2qt song.wav`.

> **No sound on Linux?** If the status bar says "No audio output" and your
> system uses PipeWire, install the `pipewire-alsa` package and restart the
> app.

---

## What's not finished

All of AudiForm 2's features are in, but a few details still differ:

- **Plug-ins (CLAP / VST3 / VST 2) load on Windows only.** Native (Rust)
  plug-ins work everywhere. This limit comes from
  AudiForm 2's own plug-in host. On Linux and macOS the plug-in manager says
  so.
- **No installers or packages yet**, only building from source.
- **The Instrument window** lays its controls out in a simple column instead of
  AudiForm 2's panels of dials.
- **Small visual differences:**
  - some effect windows and theme effects are close approximations;
  - on themes with a background picture, a few panels still paint a solid
    background over it;
  - Japanese text in the Mall themes needs a Japanese font installed.
- **Less tested:** live input monitoring, MIDI keyboards, and jingles haven't
  been checked by ear on real hardware yet.
- **Not in AudiForm 2 either:** pitch shift and time stretch,
  batch processing, macros, a metadata editor, OMF/AAF and latency
  compensation.

The full, detailed list is in [docs/parity-qt.md](docs/parity-qt.md). Bug
reports and feedback are welcome in
[Issues](https://github.com/b1g-b8lls/AudiForm2QT/issues).

---

## For developers

### How it's put together

AudiForm 2's engine, DSP, effects and file handling are Rust crates that don't
depend on its egui interface. AudiForm2QT uses them **as they are**, from the
`upstream/` git submodule, and replaces only the interface. That way fixes to
AudiForm 2's engine carry straight over.

```
upstream/            AudiForm 2 (git submodule): the Rust core, used in place
rust/af2_appcore/    UI-free editor model (documents, edits, undo, themes,
                     the sun for live themes), adapted from upstream's app crate
rust/af2_upstream_app/  upstream's own interface code that doesn't draw
                     (translations, chapters, transport rules...), compiled
                     in place from the submodule
rust/af2_bridge/     cxx bridge: everything the C++ side calls into Rust
src/                 the Qt Widgets interface (C++)
  Session, Project   own the Rust editor; turn its state into Qt signals
  views/             Waveform editor: time view, ruler, waveform, spectral
  multitrack/        Multitrack: lanes, track headers, mixer, piano roll
  fx/                effect windows (one face per effect under fx/panels/)
  dialogs/           export, preferences, instruments, plug-ins...
  widgets/           panels, meters, the window chrome and style sheet
  chrome/            theme drawing: glass HUD, skins, retro, splash, pointers
tests/               GUI tests (QtTest, run offscreen)
docs/parity-qt.md    feature-by-feature comparison with AudiForm 2
docs/upstream-sync.md  how AudiForm 2 updates are taken in
scripts/upstream-sync  status, bump, report: the tool for that
```

The C++ side talks to Rust through a [cxx](https://cxx.rs) bridge
(`rust/af2_bridge/src/lib.rs`), built into the app with
[Corrosion](https://github.com/corrosion-rs/corrosion), which CMake fetches at
configure time.

### Following AudiForm 2

A new AudiForm 2 release reaches the core by moving the submodule
(`scripts/upstream-sync bump --qt` does it and runs every test); its
interface changes are ported by hand, from the checklist
`scripts/upstream-sync report` writes (each upstream file changed, with the
Qt files that carry it). A daily CI job tries each new release, opens a
pull request that updates only the core when everything passes, and opens an
issue to notify you. The process is in
[docs/upstream-sync.md](docs/upstream-sync.md).

### Tests

```bash
# Rust: the model and the bridge
cargo test -p af2_appcore -p af2_bridge -p af2_upstream_app
cargo clippy --all-targets -- -D warnings

# GUI tests, offscreen
ctest --test-dir build --output-on-failure
```

Useful extras:

- `AF2QT_TEST_SHOTS=<dir>` makes the GUI tests save screenshots.
- `audiform2qt --screenshot out.png file.wav` saves a picture of the window
  and quits.
- `AF2_NO_BOOT=1` skips the start-up splash.

CI builds and tests every push on Ubuntu with Qt 6.8, so please avoid Qt
APIs newer than 6.8.

### Contributing

Pull requests are welcome. Keep the Rust core untouched where you can: changes
to AudiForm 2's engine belong upstream. The interface should match AudiForm
2's behaviour; [docs/parity-qt.md](docs/parity-qt.md) says where it does and
doesn't yet.

---

## License

GPL-3.0-or-later (see [COPYING](COPYING)), the same as AudiForm 2, whose core
it uses. Everything under `upstream/` is © The AudiForm 2 contributors.
