# Qt port parity check

Phase 5: the Qt frontend against AudiForm 2 (the `upstream/` submodule).
Measured against what upstream **has built**: everything marked ✅ or 🟡
in `upstream/docs/parity.md`, plus features upstream's app has that the
checklist doesn't list yet (it still marks VST3 and automation as not
built, for example). Checked 2026-12-01 at commit `c11cbcf`.

✅ in the Qt port · 🟡 partly · ⬜ not yet · — upstream hasn't built it either

## At parity

- **Editors**: Waveform editor, Multitrack editor, spectral display stacked
  per channel, channel switches (on/off, solo), zoom at the pointer / in /
  out / full / to selection
- **Panels**: Files (with sessions), Markers, History, File Info, Effects
  Rack, Mixer, Piano Roll, AI Stems, Plug-in Manager; docks drag, tab,
  float and their layout is saved
- **Formats**: every format af2-io reads; WAV / FLAC / MP3 writing with
  tags and markers; `.audfrm` read and write, `.sesx` / `.aup3` / `.otio`
  import; MIDI file import / export
- **Export**: the full export dialog (rate, channels, depth, dither, FLAC
  level, MP3 CBR / VBR, loudness targets with true-peak ceiling, read-back
  check); mixdown (session, time selection, selected clips), stems, bounce
  to track, mixdown to new file
- **Editing**: cut, copy, paste, crop, delete, silence, insert silence;
  spectral Box / Lasso / Brush selection, Harmonics, Spot Repair, spectral
  Reduce / Remove / Repair; Move, Razor, time selection, split, trim, fade
  handles, gain handle, ripple delete, nudge, snapping (clip edges, cursor,
  markers, ruler)
- **Effects**: every built-in and Audiform effect in upstream's catalogue,
  with their controls and presets, Preview / Apply in the Waveform editor;
  16-slot racks on files, tracks, buses, master and clips, live in playback;
  rack presets
- **Multitrack**: audio tracks, buses, sends, outputs, mute / solo / solo
  safe / mono / polarity / volume / pan, arm; automation lanes (volume, pan,
  effect values) with Read / Write / Latch / Touch; clip properties (gain,
  fades and curves, mute, lock, colour, reverse, polarity, stretch, pitch,
  Source Channels); MIDI tracks with built-in synths and drum kits;
  metronome, tempo and time signature; several sessions open at once
- **Recording**: into a file or onto armed tracks, per-track inputs (device
  channels, system audio, applications), takes saved in the background
- **Plug-ins**: VST3 / VST 2 through upstream's out-of-process host,
  manager, rack slots, plug-in windows, instrument plug-ins, state saved
  (upstream's host loads plug-ins on Windows only, so this is the same there)
- **Themes**: upstream's built-in themes and `.af2theme` files, as the Qt
  palette and view colours

## Gaps: upstream has these, the Qt port doesn't yet

Roughly by how much they'd matter to a user.

### Analysis and metering
- ⬜ **Loudness meter** panel (live momentary, short-term, integrated, LRA,
  true peak), upstream `loudness_meter.rs`
- ⬜ **Level Statistics** (integrated loudness, true peak, sample peak, RMS,
  DC offset for a file or selection)
- ⬜ **Phase Wheel** with correlation (`phasewheel.rs`)
- ⬜ **Spectrum at the playhead** (analyzer panel)
- ⬜ **Range** panel (selection and view start / end / length, editable)
- 🟡 Level meters: status-bar and mixer meters with hold ✅; upstream's
  Levels panel ⬜

### Repair and spoken word
- ⬜ **Diagnostics** (repair scanner: pauses, clicks, clipping, sound;
  Strip Silence; Mark Sound), upstream `diagnostics.rs`
- ⬜ **Noise print**: Capture Noise Print, then Reduce Noise with Print
  (`noise_print.rs`)
- ⬜ **Spoken-word tools**: Auto Duck, Speaker Balance (`podcast_tools.rs`),
  chapter export (`chapters.rs`)

### Effects
- 🟡 **Effect windows**: every effect gets a generic window built from its
  controls ✅. Upstream's custom windows ⬜, which include:
  - the parametric EQ graph editor (`eq_editor.rs`)
  - file inputs: neural amp models (`.nam`) for the amp sim, impulse
    responses for the convolution reverb. Without these, those two effects
    run only on their defaults.
- ⬜ Generic controls window for plug-ins without their own (`plugin_view.rs`)

### Multitrack and MIDI
- ⬜ **3D Space sessions** (speaker beds, binaural / fold monitoring, bed
  export), upstream `space.rs`, `space_export.rs`, `spatialize_ui.rs`
- 🟡 **Piano Roll**:
  - built: Draw / Select, move / stretch / box select / delete, Quantize,
    a velocity lane ✅
  - not yet ⬜: pan, pitch and controller lanes, note tuning, the drum
    roll, playing notes as they're drawn, MIDI keyboard input (`midi_in.rs`)
- ⬜ **Synth and drum editors** (`synth_ui.rs`, `drums_ui.rs`): the built-in
  synth models and kits can be picked but not edited
- 🟡 **Tempo**: one tempo and time signature ✅; tempo changes and ramps ⬜
  (`tempo.rs`); bars-and-beats ruler ⬜
- ⬜ Clip automation lanes (track lanes are done) (`clip_lanes.rs`)

### Recording and setup
- ✅ **Preferences**: audio devices, autosave with recovery, backups,
  playback, time display, solo, crossfades, clip tails, start-up editor
- ⬜ Session Media and Channel Routing pages (they come with collect files
  and 3D Space)
- ⬜ Named workspaces (`workspace.rs`), favourites, key customization
  (`keymap.rs`)
- ⬜ Overview navigator over the waveform (`overview.rs`)
- ⬜ Collect files / session pack (`session_pack.rs`)
- ⬜ Audiform 1 import (`af1_import.rs`)

### Deliberately not carried over
- Upstream's animated theme chrome (glass, backdrops, pictures, scan lines,
  boot splash, jingles, custom pointers): this is egui drawing; the Qt port
  applies themes as a native palette instead
- The in-app updater and egui-specific renderer options

## Not built upstream either
Pitch shift / time stretch, punch-in, batch processing, macros, metadata
editor, OMF / AAF, CLAP, latency compensation: all ⬜ in upstream's own
checklist.
