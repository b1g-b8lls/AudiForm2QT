# Qt port parity check

Phase 5: the Qt frontend against AudiForm 2 (the `upstream/` submodule).
Measured against what upstream **has built**: everything marked ✅ or 🟡
in `upstream/docs/parity.md`, plus features upstream's app has that the
checklist doesn't list yet (it still marks VST3 and automation as not
built, for example). Checked 2026-12-01 at commit `c11cbcf`, against
upstream 2.3.0 (`5b8e589`).

Brought level with upstream **2.5.2** on 2026-12-05 (core and interface;
`docs/upstream-ui-base`). What 2.4–2.5.2 added is under
[New in 2.4–2.5.2](#new-in-24252); everything else upstream had is under
[The rest of upstream](#the-rest-of-upstream-ported-2026-12-05); what still differs is listed
there too. See [upstream-sync.md](upstream-sync.md) for how releases are
taken in.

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
  metronome, tempo and time signature; several sessions open at once;
  every audio clip's volume and pan lines (Enable Clip Keyframe Editing),
  MIDI notes' velocities on their clips (View > MIDI Velocity on Clips);
  Session Properties (name, sample rate, what it holds, audio in its
  folder or in one file)
- **Recording**: into a file or onto armed tracks, per-track inputs (device
  channels, system audio, applications), takes saved in the background
- **Plug-ins**: VST3 / VST 2 through upstream's out-of-process host,
  manager, rack slots, plug-in windows, instrument plug-ins, state saved
  (upstream's host loads plug-ins on Windows only, so this is the same there)
- **Themes**: upstream's built-in themes and `.af2theme` files, as the Qt
  palette and view colours; your own hues for a theme (View > Theme Colors)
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
  panels (Window menu); while stopped in the Multitrack they show the mix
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
- ✅ **Instrument window**: every control of the built-in synth laid out
  as upstream's synth window (<!-- p2-instr -->upstream's model picker,
  grouped, with "edited" and Revert; three bands of numbered sections of
  dials: Oscillators, Tone, Waveform / Filter, Amp, Envelopes / LFO,
  Voice, Effects, with upstream's labels, ranges, defaults, readouts and
  stepped switches, the Voices and Unison dials included; dials drag,
  wheel, double-click or Delete to reset, arrow keys step, and the value
  box takes typing<!-- end p2-instr -->) and, for a drum kit, upstream's row per piece
  group: a pad to hear it (its name beside a little light, lit while held;
  pressing plays the part's General MIDI key through the kit at velocity
  110 until let go), its level and tuning and a reset to its own; with
  upstream's drawings: the live Waveform (the synth engine's own sound for
  a held A3 at sustain, two cycles, the sound before the filter as a
  ghost), the filter's response beside its controls (cutoff marked, low
  cut included) and both envelopes on one time scale (the filter's dashed
  when it moves something), redrawn as controls change. The waveform is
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

- ✅ **The glass HUD look** (`hud.rs`, `caustics.rs`, `pictures.rs`,
  `wind.rs`; `src/chrome/Hud*`): the drawn themes' living backdrop behind
  the panels (gradient, the theme's picture covered or tiled under its
  veil, wind in it, caustic light over it, drifting aurora, perspective /
  hex / dot / line grids that scroll with Motion, rush when it is loud and
  wake near the pointer, the vignette), the panels as chamfered glass,
  each framed with HUD brackets and an `AF2-0n` serial (the Mall themes'
  directory sign), a light running round the focused one, the light under
  the active tabs, CRT scan lines with their rolling band over it all, and
  the laser playhead. Caustics are upstream's CPU copy (no wgpu shader);
  wind moves small tiles of the picture's bright tips instead of a fine mesh

- ✅ **The skin** (`skin.rs`, `mall_life.rs`, `sun.rs`; `src/chrome/Skin`,
  `MallLife`, `LiveTheme`, `af2_appcore` `live.rs` / `sun.rs`): the
  Mall Pastel '95 themes' marble columns down the window's edges (real
  marble when `realistic`, `column_width`, `bars_full_width`), the
  checkerboard or glazed tile strip over the menu bar, the Greek key band
  under it, the menu, tool and status bars and the tab strips on marble,
  bevelled buttons and panels, the sunken clock face, a transport button's
  `button_on` face, the active tab's colour, the theme's title in the menu
  bar (the neon sign that hums and stutters letter by letter with
  `neon_life`, a title picture, or title text with its `neon` halo), its
  line in the status bar, the sun and palm (or moon) faint behind the
  Waveform and Multitrack lanes with pastel confetti drifting over it
  (`confetti`; it moves in the Multitrack, and holds still in the Waveform
  editor, whose lanes are drawn once and kept), light off a fountain
  playing on the glazed tiles (`fountain`), and the Waveform selection
  shown inverted (`invert_selection`). Live themes follow the clock: blended into their
  night by the sun's height where the time zone is (through golden hour,
  sunset, blue hour and twilight, with day and night pictures
  cross-fading), checked twice a minute; Mall Pastel '95 can be held at a
  phase (View > Theme > Phase, as upstream's Settings > Appearance >
  Phase). <!-- p2-motion -->The sun is worked out where the time zone is,
  or at the user's own coordinates (Preferences > Appearance > Live
  themes, upstream's group: Follow the sun where my time zone (…) / at
  these coordinates, Latitude and Longitude, today's sunrise and sunset
  there).<!-- end p2-motion --> <!-- p2-look -->A theme file's own pictures (its columns'
  capital, shaft and base, lane art, bar marble: carried in its `assets` or
  beside it); each panel's one-point hard shadow right and below in the
  bevel's third colour; the light under the active tab on the bevelled
  themes too; the time display drawn as upstream's readout (a `clock`
  theme's sunken face, its digits haloed in the theme's `neon`; otherwise
  a chamfered glass box with ghost segments behind digits glowing in the
  accent, the second accent while recording); a marker theme's lane art
  only while the editor is empty, as upstream; the Mixer's strips on the
  glass (the picture shows through, as upstream's Mixer has no ground of
  its own; the editors, meters, room and piano grid keep upstream's solid
  ground)<!-- end p2-look -->

- ✅ **Start-up and pointers** (`hud.rs` boot, `splash.rs`, `jingles.rs`,
  `pointers.rs`, `hwcursor.rs`; `src/chrome/Boot`, `Splash`, `Jingles`,
  `Pointers`): the boot sequence over the whole window for its first
  moments (rings, the grid drawing in, the mark building up, AUDIFORM 2
  decoding, the light bar and tagline), or the theme's own splash in its
  place: the Mall's vaporwave sunset by day or night (columns sliding in,
  the grid floor, the neon sign striking on, the Japanese lines typing
  out), Undercurrent's deep water with the title rising out of it (built
  each frame from its letter mask on the swirling water, its shadow moving
  on its own), and a theme file's `pop:` / `scribble:` lettering. Any key
  or click skips it with a short fade; shown when the theme's `intro` is
  on. The theme's jingle plays with it through the engine's output as a
  one-shot chime (built-in FLACs, or a theme file's own sound), faded when
  the splash is skipped; Preferences > General > Start-up turns splash
  screens and jingles off and sets the jingle's level (with Play to hear
  it). The theme's own mouse pointers (glass, phosphor, mall) replace every
  standard cursor app-wide as real cursors at the screen's scale, with
  upstream's hotspots (View > Theme Pointers turns them off).
  <!-- p2-motion -->Undercurrent's light playing through the water under
  the title (its caustics, multiplied over the water as upstream's shader
  lays them, still when the theme has no motion), wind in a `pop:` /
  `scribble:` splash's picture, and a title without a letter mask bent
  smoothly pixel by pixel as upstream's mesh bends it; none of the
  caustics or wind in Lite.<!-- end p2-motion --> Not yet: hand-drawn boil
  bent in bands rather than on a fine mesh; trim-left/right pointers (no
  cursor asks for them, as upstream)

- ✅ **The retro chrome** (`retro.rs`, `backlit.rs`, `skin.rs` fonts,
  `phasewheel.rs` pixel; `src/chrome/Retro`, `Backlit`, `Fonts`): Grey
  Desktop '95's `win95` chrome as a style of its own over Fusion: flat
  grey windows with two-pixel bevels on the teal desktop, each panel a
  window (a caption with the shown tab's title, navy into blue on the
  panel last clicked or focused, greys on the rest, with its three
  caption buttons for show; the tabs as raised tabs under it, the chosen
  one joined to its page; a raised border round the lot), bevelled push
  buttons (Waveform | Multitrack side by side, the current one held
  down), flat tool buttons that rise under the pointer and turn navy
  when chosen, sunken white fields, spin boxes and drop-downs, grey
  lists, etched group boxes and separators, solid scroll bars with a
  raised thumb, raised menus with navy highlights, a raised tool bar, the
  status line in a sunken field, yellow tooltips, tab titles as written
  (not spaced capitals) and the wordmark as plain black "AudiForm 2". The
  theme `font` `ms-sans-serif`: Microsoft Sans Serif (then Tahoma) read
  from the system, else a plain sans standing in, at the 1995 size.
  Analog's `backlit` transport as illuminated plastic caps (lit from
  behind in their colour when on or held, light thrown round them) and
  its other buttons in the same smoky plastic; a `pixel` theme's Phase
  Wheel drawn coarse, three screen pixels to a drawn one. Switching to
  another theme puts the style, font and style sheet back.
  <!-- p2-motion -->Every word on a navy row white, a list row's own
  widgets too (the Files list's name, status, length and close cross),
  and a disabled widget greyed as egui greys it (black text, ticks and
  arrows to grey 96, a white field or check box to 223; upstream draws
  no etched text).<!-- end p2-motion -->

## New in 2.4–2.5.2

- ✅ **Waveform and spectral**: right-click a channel's name to choose its
  speaker (channels move into WAV order to match, one undo step), Alt+click
  solos a channel; spectral selections move when dragged from inside
  (keeping their size in Hz), reach behind the frequency scale, Alt with the
  brush erases and the wheel sizes it, right-click plays the selection or
  types its edges in Hz, Delete removes the selected area, and edits touch
  only the channels switched on; effects, the rack, Noise Reduction (print)
  and separation change only the selected sounds while the spectrum shows;
  Box Select stays on beside the time selection; the dB and Hz scales draw
  nothing behind them, flush right, each word in a colour that reads on
  what is under it; the History panel shows the file as opened, each step
  and the redo steps dimmed, click to go to any; dropouts (CPU, PLUG, REC,
  DISK with a count) on the status bar; undo keeps only what an edit
  changed (upstream's `undo_audio.rs` in place), trimmed past 2 GB
- ✅ **Multitrack and recording**: unfolded layers (the Layers key, Unfold
  Layers, drag between bands restacks), the Move tool's box select,
  double-click resets fades and clip gain, covered clips hidden; snapping
  options (ruler marks / clips, markers and playhead / strength) on the
  Snapping button and the ruler's menu; track headers with M/S/R letters in
  the theme's key colours, "P" pre-render, cut-short names, mini dials one
  row high; punch in/out with R while recording (a track on another input
  joins the take), takes drawn as they record, no freeze on Stop, the
  feedback trip removed as upstream did
- ✅ **Effects, plug-ins and AI**: one effect list with search in the Effects
  menu and every rack menu (CLAP/VST3/VST2, Native (Rust), Plug-In
  Manager), what can't run live greyed in racks; native (Rust) plug-ins
  load from the plug-ins folder, play live, reload when rebuilt and keep
  presets (`.af2preset`); upstream's device panel for plug-in windows
  (sections, Find, knobs/switches/steps, crash reload); the Plug-In
  Manager's format filter, duplicates toggle and native folder; separation
  and Enhance with the new models (native ones run inside the program),
  input cutoff, Detail steps, CPU fallback, the engine card and its update
  check
- ✅ **Window and settings**: Keyboard Shortcuts with upstream's commands,
  names and both presets compiled in place from `keymap.rs`, and its window
  (keyboard picture with drag-to-bind, user presets, clash prompt, Undo,
  Clear, Reset, Copy; Alt+K); the Getting Started guide and first-run tour
  (`guide.rs` in place); the Help menu (Getting Started, Report a Problem,
  Join the Discord, About), the Discord button, the new zoom buttons,
  Preferences renamed Settings; Interface Size (after a restart); the
  one-file backup note and Show Backups Folder; workspaces as 2.5 lays them
  out; several files picked at once in the Files panel
- ✅ **Languages**: Settings › Appearance › Language with upstream's own
  translation files (its `i18n.rs` in place); strings worded as upstream's
  are translated (`scripts/upstream-sync strings` lists the rest)
- ✅ **Pan readouts** say C, L50 or R50 everywhere (track headers and their
  mini dials too, where upstream writes a plain number; the mixer's tooltip)
<!-- --- p2-hdr -->
- ✅ **Track headers move by dragging**: a header's name or empty part
  dragged up or down moves the track (a line where it lands, the header
  following, scrolling near the edges, Escape drops it; one "Move track"
  step, upstream's op; upstream drags the colour tab)
- ✅ **Typed volume and pan**: a click on a header's level or pan readout,
  or on a mixer strip's level, opens an edit: "-6", "+3.5", "-inf"; "50",
  "R50", "L20", "-20", "C" (clamped; Enter or clicking away sets it,
  Escape leaves it; one "Track settings" / "Mixer" step)
<!-- --- end p2-hdr -->

## The rest of upstream (ported 2026-12-05)

Features upstream had that the port had not carried over, all in now:

- ✅ **Sessions**: session backups (one-file packs too) and File › Restore
  From Backup (`sessions.rs`, `session_pack.rs` in place); Export Session
  Audio and session archives (`.audarc`), written and opened (`archive.rs`
  in place); session clips: Multitrack › Insert Session as Clip or a session
  dropped on the lanes, the Linked Sessions folder, re-rendered when their
  session changes, Open Session / Render Session Again (`linked.rs` in
  place); Export Timeline for Video Editors (`.otio`); the New Multitrack
  Session dialog (name, folder, template, rate, bits, mix; `new_dialogs.rs`
  in place)
- ✅ **Inspector** (`inspector.rs`): View › Inspector, a dock hidden at first
  (upstream's is a window): the selected track's name, level, pan, Mono,
  polarity, Solo safe, automation mode, output, sends, 3D position and MIDI
  instrument (synth, AF2 Drums, SoundFont presets), or the master
- ✅ **Piano Roll** on upstream's own `piano_snap.rs`, `drum_roll.rs` and
  `piano_tune.rs` in place: its 16 snap values (Main follows Snapping,
  Events, Ctrl+G), Keys / Drums view with Hide unused and GM / AD2 key maps,
  the tuning lane's drag rules; SoundFont (.sf2) instruments, the Native
  (Rust) group, Drum Roll, Show Instrument Window
- ✅ **Windows as 2.5.2**: Spatialize to Surround with upstream's sections and
  choices (Exact, Link, centre lows, heights, rear and height highs, Reset);
  Clip Properties worded as upstream
- ✅ **Level knob over the Waveform** (`level_hud.rs`): drag, wheel or type;
  the change shows before release and applies as one "Amplify" step; red
  when it would clip; pin; View › Show HUD
- ✅ **Frequency zoom** in the spectral view (`zoom.rs` in place): wheel over
  the picture or scale, drag the scale to pan, Zoom In / Out / Reset
  (Frequency)
- ✅ **Four-corner dragging** where panel dividers meet (`corners.rs`)
- ✅ **The `marker` chrome** (`marker.rs`): felt-tip pen buttons and a
  paper-and-ink look for themes that ask for it
- ✅ **Native plug-ins' own panels** (`plugin_editor.rs`): drawn with QPainter,
  undoable gestures, a Generic Controls switch, the generic controls back
  if a panel stops
- ✅ **Video** (`video.rs` in place): a video file in a session becomes its
  video track, thumbnails under the ruler (drag to move, × to remove, the
  strip's film button hides it); the Video panel (behind History) shows the
  frame at the playhead at 1x / 0.5x / 0.25x; frames come from ffmpeg on
  Linux, as upstream
- ✅ **Visualizer** (`visualizer.rs`, `viz_ragdoll.rs` in place): Lava Lamp,
  Bars, Waves, Plasma, Ripples, Starfield, Radial, TV Dancer and Ragdoll,
  colour sets, reaction, 15 / 30 / 60 pictures a second, "Change every 30
  seconds"; beside the Phase Wheel
- Snapping on a Settings page: nothing to port (upstream keeps it on the
  ruler and the Snapping button, as the port does)
- ✅ **Save as Session Template** (`sessions.rs` save_template): File › Save
  as Session Template... writes the session (tracks, levels, clips, markers)
  as an .audfrm in `<data>/templates`, upstream's place and format; File ›
  New Session from Template lists them ("No templates yet: ...", Open
  Templates Folder), as does the New Session dialog <!-- p2-tmpl -->
- ✅ **Native plug-in panels and instruments** (`plugin_editor.rs`,
  `native_plugins.rs` windows, `instruments.rs` open_editor): a panel's
  meshes are shaded as egui's (each corner its colour, blended across the
  triangle); the panel hears Shift / Ctrl / Alt / Command going down and
  up while the pointer is over it, wherever the focus is, and every key
  still goes on to the app's shortcuts (upstream gives plug-ins no other
  keys); a native instrument opens AudiForm's window from the track
  header's instrument button, the Inspector and Show Instrument Window:
  its own panel (Generic Controls beside it) or its controls, one window
  per track, reloading a crashed one first <!-- p2-plug -->
- ✅ **Spatialize to Surround's room and meters, Source / Upmix / Fold**
  (`spatialize_ui.rs` room, meters, play_preview): the room from above
  with each speaker glowing by its level and the spot to drag, a meter per
  speaker and how faithful the stereo fold is, measured on a thread once
  the settings rest, only while the window is open; Preview plays up to 12
  seconds as the Source, the Upmix on headphones or the Fold, switching in
  place <!-- p2-spat -->
- ✅ **Frequency scale in Hertz or Notes** (`waveform.rs` spectral menu,
  zoom.rs ticks): Hertz / Notes in the spectral display's right-click menu
  after the frequency zooms; Notes labels the scale by note name (every C,
  every note once there is room) under a "Note" heading; kept for the run
  of the program, as upstream <!-- p2-spat -->
- ✅ **Return to Start on Stop, Pause** (`transport.rs` stop_position,
  `state.rs` play / finish / toggle_pause): Stop, playback running to its
  end and stopping a recording onto tracks go back to where playback began
  (its start marker), kept through a restart while playing and Loop
  toggled; Pause holds the playhead and the start marker, Pause or Play
  continues, Stop while paused ends there; in the Waveform editor and the
  Multitrack <!-- p2-trans -->
- ✅ **Punch-in on the default input** falls back to the sound server's own
  devices as starting a recording does (Linux) <!-- p2-trans -->
- ✅ **Undo names** as upstream's (wording and capitals), translated in the
  Edit menu as in the History panel <!-- p2-trans -->
- ✅ **Session clips from the Files panel** (`files_panel.rs` DragSession,
  `linked.rs` insert_parked, `multitrack.rs` file_drop): a set-aside
  session drags onto the lanes; its mix as it is here (unsaved edits
  included) goes in on the audio track under the pointer (else a new
  track) as one "Insert Session as Clip" step; a session never saved asks
  to be saved first. Every drop on the lanes now lands as upstream's:
  snapped as a dragged edge, and onto the start within 18 px of it
  <!-- p2-sess -->
- ✅ **The Inspector's FILE INFO** (`inspector.rs` file_info): in the
  Waveform view, the open file's tags (Title, Artist, Album, Year, Genre,
  Comment, Cover art, BWF fields) and "From the file: 2 cues, 1 chapter",
  folding, open at first <!-- p2-sess -->
- ✅ **The .otio copy in Save As** (`session_save.rs`): Save Session As
  lists "OpenTimelineIO (*.otio), a copy" with the session's own formats;
  File › Export Timeline for Video Editors (.otio) opens it with that
  picked; the session keeps its file <!-- p2-sess -->
- ✅ **Phase Wheel colours** (right-click the wheel > Colors...: Low notes,
  High notes, Reset to the theme's colors; kept in `phase_wheel.json` as
  upstream), the dots running from one to the other up the colour wheel
  (else the theme's `phase_low` / `phase_high`, else red to magenta), and
  the Visualizer's Theme colors taking them first <!-- p2-look -->
- Still differs: VST3/VST2/CLAP still load on Windows
  only, as upstream

### Deliberately not carried over
- The in-app updater and egui-specific renderer options

## Not built upstream either
Pitch shift / time stretch, batch processing, macros, metadata
editor, OMF / AAF, latency compensation: all ⬜ in upstream's own
checklist.

## The Qt port's own, beyond upstream
- **Missing files** (`src/dialogs/MissingFilesDialog`,
  `rust/af2_bridge/src/missing.rs`): AudiForm 2 only labels a clip whose
  file is gone "Missing: <path>". Here a session that opens (or is
  restored or recovered) with files it can't find lists them, each
  **replaced** by a file you choose (others of the same names in that
  folder are found with it) or **left blank** (silence as long as the
  file was, written into the session's folder at its next save). A
  missing clip's menu has Replace Missing File… to bring the list back.
- **More effects** (`rust/af2_fx_more`, on AudiForm 2's own effect
  framework, so each runs live in a rack, applies to a file, keeps its
  presets and saves in sessions like AudiForm 2's): **Mastering** (low
  shelf, bell and high shelf; an exciter in Retro, Tape or Tube; a
  widener; a touch of room; a true-peak loudness maximizer; 18 presets),
  **Multiband Compressor** (four Linkwitz-Riley bands that sum back flat,
  each with threshold, ratio, attack, release, makeup, solo and bypass,
  then a brickwall limiter; 15 presets), **Distortion** (Soft Clip, Hard
  Clip, Tube, Fuzz, Foldback, Rectifier and Bit Crusher, 4x oversampled;
  16 presets) and **Doppler Shifter** (a source passing on a straight line
  or circling, with pitch, level, pan and air following it; 15 presets).
  Their ids start `qt.`; AudiForm 2 keeps such slots in a session it
  opens, silent there.
