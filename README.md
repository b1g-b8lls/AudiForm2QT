# AudiForm2QT

[![CI](https://github.com/b1g-b8lls/AudiForm2QT/actions/workflows/ci.yml/badge.svg)](https://github.com/b1g-b8lls/AudiForm2QT/actions/workflows/ci.yml)

> **Work in progress.** This port is incomplete and not ready for everyday
> use. Expect missing features, rough edges and breaking changes.
> [docs/parity-qt.md](docs/parity-qt.md) lists what works and what's still
> missing compared with AudiForm 2. Plug-ins load only on Windows so far
> (a limit of upstream's plug-in host).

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

Needs Qt ≥ 6.7, CMake ≥ 3.22, Ninja, a Rust toolchain (≥ 1.80) and, on
Linux, the ALSA headers. [Corrosion](https://github.com/corrosion-rs/corrosion)
is fetched at configure time.

```bash
git clone --recursive https://github.com/b1g-b8lls/AudiForm2QT.git
cd AudiForm2QT   # or, in an existing clone: git submodule update --init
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

**Phase 3 (Multitrack):** done.
- Waveform / Multitrack switch (Alt+1 / Alt+2); several sessions open at once
  (Files panel: the one in front, then those set aside), their clips playing
  the files open in the editor (an edit in the Waveform editor is heard in the
  session)
- Tracks and buses: add, delete, duplicate, reorder, rename, colour, resize,
  Delete Empty Tracks; mute, solo (routing-aware), solo safe, mono, polarity,
  volume, pan; outputs to buses and pre/post-fader sends, with loops refused;
  Swap Stereo Channels / Split Stereo to Center Mono
- Clips: drag files from the Files panel (or the desktop) onto a track; Move
  (in time and across tracks, Alt for a copy, several at once), trim, fade
  handles with curve bending, gain handle, Razor, Split at Playhead (Ctrl+K),
  Trim Start / End to Playhead, quick fades, copy / cut / paste / duplicate
  (Ctrl+D) / delete, ripple delete (clips, the time selection on one or every
  track, a gap), nudge (Alt+, / Alt+. ; with Shift five times as far);
  snapping to clip edges, the cursor, markers and ruler marks; overlapping
  clips stack and crossfade as upstream's
- Clip Properties (Alt+Enter): name, colour, gain, mute, lock, reverse,
  polarity, fade lengths / curves / S-curves, stretch and pitch, Source Channels
- Automation: volume and pan lanes over a track's clips, and the master's volume
  in a row of its own; click the line to add a point, drag to move it,
  double-click to delete, right-click for its curve (linear, hold, smooth);
  Read / Write / Latch / Touch record the faders while playing, landing as one
  undo step when play stops
- Mixer dock: a strip per track and bus plus the master (pan, mono, polarity),
  meters, faders on upstream's desk curve, pan, output and sends; moves go to
  the playing mix without rebuilding it, one undo step per gesture
- Sessions: saved as `.audfrm` (Audiform's format, read back losslessly);
  `.sesx`, `.aup3` and `.otio` open too; their files open alongside
- Export Mixdown (whole session or the time selection), Mixdown Session to New
  File, Export Track Stems, Bounce Track to New Track
- The session's own undo history and markers in the History and Markers panels

**Phase 4 (everything else):** done.
- Effects: every effect upstream offers, built-in and Audiform's (35 in all),
  in the Effects menu's categories with Invert, Reverse, Silence and Match
  Loudness at the top. In the Waveform editor an effect opens a window built
  from its controls (with its own presets): Preview plays the selection as it
  would sound, Apply changes it as one undo step, on the channels switched on
- Effects racks, laid out as upstream's Effects panel: Clip Effects / Track
  Effects / Master (Multitrack), presets (built in and your own; save,
  delete), sixteen rows that keep their place (gaps allowed) with a power
  switch, the effect's name (double-click opens it, drag moves it) and an
  arrow menu to add or replace an effect; a MIDI track's instrument heading
  its rack; input and output dials with meters, dry/wet mix and the rack's
  power along the bottom. The open file's rack is heard live in the
  Waveform editor until Apply; in the Multitrack each track's, bus's, the
  master's and each clip's. Audiform effects take new settings while
  playing, without rebuilding the mix
- Automation lanes on any effect value of a track's rack
- The export dialog for Save Audio As, Save Selection As, Export Multitrack
  Mixdown (whole session, time selection or selected clips) and Track Stems:
  WAV / FLAC / MP3, sample rate, channels, bit depth with TPDF dither, MP3
  CBR bitrate or VBR quality, FLAC compression, loudness targets (EBU R128,
  ATSC A/85, ... or your own) with a true-peak ceiling, a summary with the
  size; settings remembered per format; written in the background with
  progress and Cancel, checked by reading back; mixdowns and stems ring out
  past the last clip and the mixdown opens to listen to
- Recording (Shift+Space): into the open file at the cursor (a new file when
  none is open), or in the Multitrack onto every armed track (R) while the
  session plays, each track from its own input or the default (Transport >
  Record Source: the default input, an input device whole or by channel,
  system audio or one application where the system can capture those); the
  takes are kept as files and land as one undo step
- MIDI tracks: Add MIDI Track; double-click empty space on one for a clip on
  the bar (MIDI clips move and trim on whole beats); Instrument picks one of
  upstream's 14 built-in synth models or a drum kit; Tempo and Time
  Signature, Metronome; Import / Export MIDI File
- Piano Roll tab (double-click a MIDI clip): Draw and Select tools, move and
  stretch notes on the grid (Alt leaves it), box select, right-click or Delete
  to remove, Quantize (Q), a velocity lane; every gesture one undo step
- Upstream's window layout: one tools bar (Waveform | Multitrack, the tools,
  the workspace, the name); the editor, Mixer and Piano Roll as tabs in the
  middle with the transport bar under the editor (clock and its format, bars
  and beats, tempo, metre, Stop / Play / Pause / Start / Rewind / Forward /
  End / Record / Loop, amplitude and time zoom); Files and Markers, Effects
  and Properties, History down the left; Phase, Loudness, Spectrum,
  Statistics and 3D Space, AI Stems down the right; Levels and Range along
  the bottom. Every panel is headed by its own closable tab.
- Upstream's track headers: rows come as a track grows (H+ / H- in the
  transport): level and pan dials, instrument, input and polarity, output,
  mono, automation mode and Lanes, sends; the strip over them switches Mix,
  Routing and Effects views and has Metronome and Snapping; a Master header
  with its dials under them. The Waveform editor has the file's overview
  strip over the ruler and dB marks down the waveform's right edge.
- View > Theme: upstream's built-in themes (Zero Point, Studio Lite, the Neon,
  Legacy and Aesthetics groups) and your own `.af2theme` files, applied as the
  app's palette with the theme's waveform, playhead, marker, meter and
  spectrogram colours; Analog (the default) gives upstream's dark and amber
  panel look, System keeps the desktop's; Save
  Current Theme As, Import Theme, Open Themes Folder. (Upstream's animated
  backdrops, pictures and glass are egui drawing and are not carried over.)

- VST3 / VST 2 plug-ins through AudiForm 2's plug-in host: the app starts
  itself again as a host process per maker (`--plugin-host`) and reads each
  bundle in a scan process (`--plugin-scan`), so a crashing plug-in never
  takes the app down. Effects > Audio Plug-in Manager (the plug-ins found,
  on/off, your folders, Scan / Rescan All / Stop, what could not be read);
  plug-ins in every rack's Add Effect > Plug-ins, opening their own window;
  instrument plug-ins on MIDI tracks; their settings saved with the session.
  **Note:** upstream's host loads plug-ins on Windows only so far, so on
  Linux and macOS the manager says so and bundles are listed as unreadable.
- AI Stems dock (Effects > AI Stems): AudiForm 2's separation models in
  Vocals, Instruments and Denoise tabs with their published scores and sizes;
  the separation engine and each model download only when you ask (with
  upstream's notice), and separation runs on this computer (graphics card or
  processor, overlap); Separate works on the file in front (its selection,
  the channels switched on) or the selected clip, the stems open in the Files
  panel, and for a clip new tracks playing them can be added under its track

**Analysis panels** (View menu): Loudness (momentary, short-term, integrated,
range, true peak against a delivery target, the last minute as a line),
Level Statistics (scan the selection, file or mix), Phase Wheel with
correlation, Spectrum, Range (selection and view, editable) and Levels.

**Repair and spoken word**: Diagnostics dock (pauses and dead air, clicks,
clipped peaks, Mark Sound; review, then fix picked or all as one step);
Effects > Capture Noise Print and Reduce Noise with Print; Multitrack >
Spoken Word: Auto Duck, Speaker Balance, Strip Silence, Add Podcast Tracks;
File > Export Chapters (timestamps, CSV or podcast chapters JSON).

**Preferences** (Edit > Preferences, upstream's pages with settings that do
something here): start-up editor; theme; audio devices (output, input,
sample rate, buffer size, the stereo mix's outputs); autosave of sessions
with recovery at the next start, asking before Save overwrites the original
file, and session backups; exclusive solo and clip-effect tails; automatic
and linked crossfades; model and data folders; what Stop does, following
the playhead, stopping at the selection's end, the time and frequency
beside the mouse; the clock's time format (also on the clock's right-click).

**Effects, MIDI and the Multitrack, continued**: the Parametric EQ's graph
(drag band nodes; filters show their curve); file inputs for the Amp Model
(.nam capture, cabinet) and Convolution Reverb (impulse response); generic
controls for plug-ins without a window; the instrument window (every synth
control, drum parts); Piano Roll pan, tuning and controller lanes, drum
names, notes heard as drawn, cut / copy / paste / duplicate and note tools;
MIDI keyboard input on armed MIDI tracks; the tempo map with glides, a
bars-and-beats ruler, the overview strip; clip automation lanes.

**3D Space**: layouts 2.0 to 7.1.4, headphones / stereo fold / speakers
monitoring, the room panel, 3D buses, bed and binaural export, Channel
Routing, and Spatialize to Surround in the Waveform editor.

**Sessions and setup**: one-file sessions (`.audpack`), audio written into
the session's media folder on save, Collect Session Media; workspaces,
favorite effects, keyboard shortcuts; Audiform 1 import.

**Phase 5 (parity check):** done, and the gaps it found are filled:
[docs/parity-qt.md](docs/parity-qt.md) lists what matches upstream and the
little that's still partial (upstream's custom-drawn windows for some
effects use the generic controls window here).

## License

GPL-3.0-or-later (see `COPYING`), the same as AudiForm 2, whose core crates
this links. © The AudiForm 2 contributors for everything under `upstream/`.
