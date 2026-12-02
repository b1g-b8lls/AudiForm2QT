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
- **Artwork**: upstream's mark, painted as upstream paints it in the app
  (`hud::logo_mark`, the drawing `assets/logo`'s SVGs are made from) in
  the theme's two accents, in the tools bar's wordmark and the About box;
  the window's icon in the theme's colours (`app_icon.rs`: the
  `assets/icon` masks painted in its palette, or the theme's own icon
  picture; the System theme gets the Zero Point icon), built in from the
  submodule; a theme file's own icon picture (carried in its `assets` or
  beside it) is used as upstream uses it. The wordmark moves as upstream's:
  the mark's slices jolt on a beat in the output (by the theme's
  reactive) and light passes across AUDIFORM (by its motion)

## Gaps: upstream has these, the Qt port doesn't yet

Roughly by how much they'd matter to a user.

### Analysis and metering
- ✅ Loudness, Level Statistics, Phase Wheel, Spectrum, Range and Levels
  panels (View menu); while stopped in the Multitrack they show the mix
  just before the cursor (made in the background, without plug-ins)

### Repair and spoken word
- ✅ Diagnostics (pauses, clicks, clipped peaks, Mark Sound; fix picked or
  all, presets, suggested levels), noise print (Capture, Reduce with Print),
  Auto Duck, Speaker Balance, Strip Silence, Add Podcast Tracks, chapter
  and ad lists (timestamps, CSV, podcast JSON)

### Effects
- ✅ The Parametric EQ's graph (drag band nodes for frequency and gain,
  wheel or Alt-drag for Q, double-click to switch a band), response curves
  for the filters, file inputs for the Amp Model (.nam capture, cabinet IR)
  and Convolution Reverb (impulse response), in Apply and in racks
- ✅ Upstream's effect faces: the dial columns for every effect, and the
  faces of their own (Vox Strip, Opto Leveler, Tube Preamp, Amp Model,
  Limiter, Reverb with its kinds, Convolution Reverb, Studio Reverb,
  Delay and Echo, Modulation, Curve EQ, Precision Filter, Notch, Hum Cut,
  Band EQ, Phase Curve, Center Extractor, Channel Mixer, Stereo Width,
  Tube Master, the Parametric EQ editor), with upstream's presets row;
  the Reverb's tabs turn the slot into the Convolution Reverb and back
  (one undo step), the Convolution Reverb draws the loaded response, the
  Amp Model shows its capture and cabinet with upstream's warnings, the
  Parametric EQ draws what plays behind its curve, and Tube Master reads
  its own meters
- ✅ Generic controls window for plug-ins without a window of their own
  (or when it can't open)

### Multitrack and MIDI
- ✅ **3D Space sessions**: layouts 2.0 to 7.1.4, headphones / stereo fold
  / speakers monitoring, the room panel (spots, height, size, width, turn,
  LFE, spread, Spatialize), 3D buses, bed and binaural export, Channel
  Routing for speaker outputs
- ✅ Spatialize to Surround in the Waveform editor (spot, upmixing choices,
  Preview folded to stereo); automated spots from Audiform sessions follow
  the playhead in the room (as upstream, they are not edited here)
- ✅ **Piano Roll**:
  - Draw / Select, move / stretch / box select / delete, Quantize (with
    strength and swing), cut / copy / paste / duplicate, Tools (set, scale
    or randomize velocity, pan and tuning; channel; humanize) ✅
  - also built: pan, tuning and controller lanes (mod wheel, sustain, pitch
    bend and more), drum names on drum-kit tracks, notes heard as they are
    drawn and moved and the keys when clicked ✅
  - MIDI keyboard input ✅: armed MIDI tracks listen to every input or one,
    the first armed track's instrument plays what is heard, and Record turns
    what each heard into a bar-aligned clip (untested here: no MIDI device)
- ✅ **Instrument window**: every control of the built-in synth (upstream's
  sections and ranges) and, for a drum kit, upstream's row per piece
  group: a pad to hear it (its name beside a little light, lit while held;
  pressing plays the part's General MIDI key through the kit at velocity
  110 until let go), its level and tuning and a reset to its own; with
  upstream's drawings: the live Waveform (the synth engine's own sound for
  a held A3 at sustain, two cycles, the sound before the filter as a
  ghost), the filter's response beside its controls (cutoff marked, low
  cut included) and both envelopes on one time scale (the filter's dashed
  when it moves something), redrawn as controls change. The sections stay
  stacked rather than upstream's three bands of dials; the waveform is
  rendered at once rather than on a worker thread (well under a
  millisecond), and the line's glow is drawn on any dark theme. Every
  control follows undo, redo and edits from elsewhere. The drum window's kit
  preset row (picking a kit takes every piece from it, levels and tuning
  staying; "mixed" and Use whole kit when pieces come from other kits),
  each piece's FROM KIT choice and Reset All Pieces, each one undo step as
  upstream's ("Drum Kit", "Drum Pieces"); level and tuning are spin boxes
  rather than sliders
- ✅ **Tempo**: the tempo map (changes at bars, glides), a bars-and-beats
  ruler and clock
- ✅ Clip automation lanes: volume, pan and the clip's own effect values,
  drawn over the clip (right-click > Clip Automation), moving with it
- ✅ **Input monitoring** (the header's dot-with-waves key, beside the
  input): an armed audio track with it on hears its input live through its
  effects, fader and pan, stopped, playing or recording (takes stay dry);
  lit when heard, outlined while it waits for the arm; Ctrl+Shift+click
  switches every audio track as one step; a one-time warning about
  speakers feeding back; the feedback guard (full scale or a ringing tone
  for half a second) turns monitoring off as an undo step. Untested by ear
  here (no working audio output on the dev machine); the engine side is
  upstream's own. Upstream's `'I'` is the header's internal click code, not
  a keyboard shortcut, so there is none here either
- ✅ **Pre-render** (the header's "R" by polarity; a MIDI track's alone on
  its input row): renders the track's clips or notes through its
  instrument and effects in the background, cached on disk by fingerprint
  (24-bit chunked FLAC, streamed while playing); playback and mixdowns
  use the render while it is current, fader, pan, sends and output staying
  live; any change to the sound goes back to the live track until the new
  render is ready, and undo finds the earlier render in the cache. Grey
  waiting, filling amber while rendering (the tooltip gives the
  percentage), green once it plays; switching it is one undo step
  ("Pre-render"). The lane says so too (upstream's chip at its top left, "Rendered" /
  "Rendering…" / "Pre-render waiting", and a line along its top with a
  light running while it renders), and Track Options has it as upstream's
  track menu does

### Recording and setup
- ✅ **Preferences**: audio devices, autosave with recovery, backups,
  playback, time display, solo, crossfades, clip tails, start-up editor
- ✅ Session Media and Channel Routing pages
- ✅ Workspaces (upstream's five and your own), Favorite Effects (menu and
  bar), Keyboard Shortcuts for every menu command
- ✅ The Multitrack's overview strip (`overview.rs`)
- ✅ One-file sessions (`.audpack`), audio with no file written into the
  session's media folder on save, new audio copied in, Collect Session Media
- ✅ Audiform 1 import: the settings this app has a place for and the
  plug-in scan (Preferences > General, and offered once at a first start)

### Deliberately not carried over
- Upstream's animated theme chrome (glass, backdrops, pictures, scan lines,
  boot splash, jingles, custom pointers): this is egui drawing; the Qt port
  applies themes as a native palette instead
- The in-app updater and egui-specific renderer options

## Not built upstream either
Pitch shift / time stretch, punch-in, batch processing, macros, metadata
editor, OMF / AAF, CLAP, latency compensation: all ⬜ in upstream's own
checklist.
