// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.

//! The C++ side's view of the AudiForm 2 core.
//!
//! `Editor` runs on the Qt UI thread: it holds the audio engine, the open
//! documents (af2_appcore's `Doc`), the clipboard and the background jobs
//! (spectral edits, the spectral audition). The engine hands audio to its
//! own real-time thread; position and meters come back through atomics,
//! so polling them here is cheap.
//!
//! Every per-file call works on the current document; with none open
//! they do nothing and report empty values.

use std::path::{Path, PathBuf};
use std::sync::Arc;
use std::time::Instant;

use af2_appcore::{spectral, Doc};
use af2_core::AudioBuffer;
use af2_engine::Engine;

mod export;
mod extras;
mod multi;
mod multi2;
mod racks;
mod record;
mod midi;
mod midi_in;
mod themes;
mod plugins;
mod stems;
mod native; // --- fx: native (Rust) plug-ins and plug-in device panels
mod prefs;
mod af1;
mod analysis;
mod space;
mod media;
mod repair;
mod spec;
mod prerender;
mod monitor;
mod jingles; // theme start-up jingles (src/chrome/Jingles)
use jingles::{jingle_frames, theme_file_bytes};
mod i18n; // the interface's languages, upstream's translations (src/Translator)
use i18n::{i18n_current, i18n_init, i18n_languages, i18n_system, i18n_tr};
mod live; // live themes: day into night by the sun (src/Theme.cpp, src/chrome/Skin)
// --- drop-ghost: where dragged files will land, and a first look at them
mod drag_peek;
mod drop_layout;
mod props; // File > Session Properties, View > Theme Colors
mod missing; // missing files: replaced or left blank
use drag_peek::{drag_peek_get, drag_peek_peaks, drag_peek_reads, drag_peek_version, drag_peek_want, drop_takes};
use drop_layout::drop_expand;
// --- end drop-ghost
mod session_files; // --- sessions: backups, archives, session clips, .otio, New Multitrack Session
use session_files::file_info; // --- p2-sess: the Inspector's File Info // --- end p2-sess
// --- multi: the Multitrack's 2.4-2.5.2 additions (layers, box, resets, live takes)
mod multi3;
// --- end multi
use live::{theme_live_key, theme_set_sky, theme_sun_elevation};
// --- p2-motion: the user's own place for the sun (Preferences > Appearance > Live themes)
use live::{theme_set_place, theme_sun_place, theme_sun_today};
// --- end p2-motion
// --- shell-guide: the Getting Started guide (src/dialogs/GuideDialog)
mod guide;
use guide::{guide_sections, guide_tour};
// --- end shell-guide
// --- wave: channel speakers (src/views; upstream speakers.rs, waveform.rs)
mod wave;
use wave::{dropouts_poll, speaker_names};
// --- jobs: background tasks, supervised
pub(crate) mod jobs;

fn jobs_list() -> Vec<ffi::JobInfo> {
    jobs::list()
        .into_iter()
        .map(|i| ffi::JobInfo {
            id: i.id,
            label: i.label,
            fraction: i.fraction,
            status: i.status,
            eta: i.eta,
            cancelled: i.cancelled,
            must_finish: i.must_finish,
        })
        .collect()
}

fn job_cancel(id: u64) -> bool {
    jobs::cancel(id)
}

fn jobs_shutdown(wait_ms: u32) -> bool {
    jobs::shutdown(std::time::Duration::from_millis(wait_ms as u64))
}

fn jobs_sweep() -> u32 {
    jobs::sweep_work(&std::env::temp_dir()) as u32
}
// --- end jobs
// --- step2-jobs: a task for tests
/// For tests only: a listed task that counts to `ms` milliseconds (or
/// until cancelled), with progress. Gives its id.
fn jobs_test_spawn(ms: u32) -> u64 {
    jobs::spawn("Test task", jobs::Class::Io, move |ctx| {
        ctx.set_status("Counting");
        let steps = (ms / 10).max(1);
        for i in 0..steps {
            ctx.check()?;
            ctx.set_fraction(i as f32 / steps as f32);
            std::thread::sleep(std::time::Duration::from_millis(10));
        }
        Ok(())
    })
    .id()
}
// --- end step2-jobs
// --- step2-stems: our downloader (models, the engines)
mod download;
use stems::jobs_temp_dir;
// --- end step2-stems
// --- step2-open: files opened in the background (upstream's Job::Load)
mod load;
// --- end step2-open
// --- end wave
// --- shell: keyboard shortcuts (src/dialogs/ShortcutsDialog; upstream keymap.rs)
mod keymap;
use keymap::{
    keymap_audition_taken, keymap_commands, keymap_delete_preset, keymap_read_preset, keymap_upstream_text,
    keymap_user_presets, keymap_write_preset,
};
// --- end shell
// --- mixwin: the Inspector's extras, the Piano Roll's drum rows, snap and tuning
mod mixwin;
use mixwin::{
    piano_key_maps, piano_snap_cycled, piano_snap_default, piano_snap_drawn_step, piano_snap_items, piano_snap_place,
    piano_snap_short, piano_tune_dragged, piano_tune_pos, piano_tune_text,
};
// --- end mixwin
// --- media: the Video panel and video row, the Visualizer (upstream video.rs, visualizer.rs)
mod video;
use video::{video_is_path, video_new, video_scales, Video};
mod viz;
use viz::{viz_looks, viz_new, viz_rates, viz_schemes, Viz};
// --- end media

use props::{theme_hues, theme_set_hues};
use export::{export_bit_depths, export_loudness_presets, export_mp3_kbps, export_rates};
use extras::{
    generator_noise_names, generator_wave_names, marker_kind_names, noise_psd_db, wave_at,
};
use record::rec_sources;
use plugins::{
    plugin_failed, plugin_folders, plugin_list, plugin_main, plugin_scan_start, plugin_scan_state, plugin_scan_stop,
    plugin_set_enabled, plugin_set_user_folders, plugin_user_folders, plugins_init, plugins_supported,
};
use prefs::audio_devices;
use stems::sep_folders;
// --- fx: separation and enhancement (2.5)
use stems::{sep_consent, sep_tabs};
use native::{native_count, native_errors, native_folder, native_init, native_preset_folder, native_presets};
use racks::{fx_is_live, fx_search, fx_take_toast};
use plugins::{plugin_set_show_twins, plugin_show_twins};
// --- end fx
use repair::{diag_defaults, diag_pause_presets, duck_defaults, strip_defaults};
use midi_in::midi_inputs;
use af1::{af1_find, af1_find_in, af1_import_plugins, af1_settings};
use space::{space_layouts, space_speakers, spatialize_modes};
use space::{space_layout_parts, spatialize_start, spatialize_upmix_start}; // --- mixwin
use themes::{theme_apply, theme_import, theme_json, theme_list, theme_save_as};
use midi::{drum_kit_blurbs, drum_kit_shorts, drum_kits, drum_parts, gm_drum_name, synth_params, midi_controllers, midi_note_name, synth_models};
use racks::{fx_catalog, fx_controls, fx_description, fx_menu, fx_name, fx_presets, fx_top_level, rack_preset_names, eq_bands, eq_gain_index, fx_data_clear, fx_data_kind, fx_data_load, fx_data_summary, fx_response, fx_ir_shape, fx_amp_summary, tube_meter};
use spec::{hz_to_u, u_to_hz, SpecState};
// --- chrome: the level knob, the frequency zoom, native plug-ins' own panels
mod level_hud;
mod plugin_editor;
mod spec_zoom;
use level_hud::{hud_prefs, hud_readout, hud_set_prefs, hud_travel};
use spec_zoom::{
    spectral_pan, spectral_settle_floor, spectral_zoom_reset, spectral_zoom_step, spectral_zoom_version,
    spectral_zoom_wheel, spectral_zoomed,
};
// --- end chrome
// --- p2-instr: the Instrument window's model row (src/dialogs/InstrumentDialog)
mod synth_win;
use synth_win::{synth_model_blurbs, synth_model_groups};
// --- end p2-instr
// --- p2-spat: Spatialize to Surround's meters and Preview's listening
// (src/dialogs/SpatializeDialog), the frequency scale's Hertz / Notes
mod spat;
mod spec_notes;
use spat::{spat_meters_new, spat_sides, spatialize_preview_clear, SpatMeters};
use spec_notes::{spectral_notes, spectral_set_notes};
// --- end p2-spat

#[cxx::bridge(namespace = "af2")]
#[allow(clippy::too_many_arguments)]
mod ffi {
    // --- chrome: the level knob (upstream level_hud.rs), the spectrum's
    // frequency zoom (zoom.rs SpecView), native plug-ins' own panels
    // (plugin_editor.rs)
    /// The level knob's saved state: View > Show HUD, the pin, where its
    /// grip moved it from the top centre of the editor (points).
    struct HudState {
        shown: bool,
        pinned: bool,
        x: f32,
        y: f32,
    }

    /// One frame's input to a plug-in's own panel, in its design space
    /// (af2_plugin's EditorInput; values are filled in by the bridge).
    struct PeInput {
        flags: u32,
        pointer_x: f32,
        pointer_y: f32,
        press_x: f32,
        press_y: f32,
        drag_x: f32,
        drag_y: f32,
        wheel_x: f32,
        wheel_y: f32,
        scale: f32,
        time: f64,
        /// The fonts' widths of ' '..='~' at 100 px: 95 proportional,
        /// then 95 monospaced (for the panel's text measuring).
        widths: Vec<f32>,
    }

    /// One drawing operation of a panel's display list, in design units;
    /// colours are 0xAARRGGBB (straight alpha). Kinds: 0 rect fill (f:
    /// rect x0 y0 x1 y1, rounding nw ne sw se), 1 rect stroke (rect,
    /// rounding, width), 2 gradient (rect, then each stop's t; colors per
    /// stop; id 1 horizontal), 3 mesh (f: x y per vertex, colors per
    /// vertex, indices), 4 line (f: width, then x y...; id 1 closed),
    /// 5 circle fill (cx cy r), 6 circle stroke (cx cy r width), 7 arc
    /// (cx cy r from to width), 8 convex (f: width, x y...; colors fill,
    /// stroke), 9 text (x y size; id: h align | v << 8 | mono << 16),
    /// 10 picture upload (id; f: w h; bytes RGBA straight), 11 picture
    /// (id; rect, uv rect; colors tint), 12 clip push (rect), 13 clip pop.
    struct PeOp {
        kind: u8,
        id: u32,
        f: Vec<f32>,
        colors: Vec<u32>,
        indices: Vec<u32>,
        text: String,
        bytes: Vec<u8>,
    }

    struct PeFrame {
        /// Drawn (false: no working panel; `failure` says if it panicked).
        ok: bool,
        failure: String,
        ops: Vec<PeOp>,
        /// "" for none.
        tooltip: String,
        /// af2_plugin's Cursor (0 default ... 7 crosshair), -1 none asked.
        cursor: i32,
        /// Paint again after this many seconds (negative: not asked).
        repaint: f32,
        /// The slot changed (a gesture ended, bypass): tell the views.
        edited: bool,
    }

    extern "Rust" {
        fn hud_prefs() -> HudState;
        fn hud_set_prefs(s: HudState);
        /// "+3.0 dB", "-1.5 dB", "+0 dB".
        fn hud_readout(db: f64) -> String;
        /// The knob's travel in dB: [min, max].
        fn hud_travel() -> Vec<f64>;
        /// Applies a level change to the selection (or the whole file) as
        /// one undo step ("Amplify +3.0 dB"); false when nothing changed.
        fn hud_apply(self: &mut Editor, db: f64) -> bool;
        /// Whether `db` would take the loudest sample over 0 dBFS.
        fn hud_would_clip(self: &Editor, db: f64) -> bool;
        /// Whether the waveform shows the waiting level scaled in.
        fn hud_previews(self: &Editor) -> bool;

        /// The frequency zoom, one for the run, across files: the wheel's
        /// `notches` around `anchor_hz`; the menu's steps (`at_hz` < 0: the
        /// middle); dragging the scale by `d` of a band (down positive).
        fn spectral_zoom_wheel(notches: f64, anchor_hz: f64, nyquist: f64, log_step: u8);
        fn spectral_zoom_step(zoom_in: bool, at_hz: f64, nyquist: f64, log_step: u8);
        fn spectral_pan(d: f64, nyquist: f64, log_step: u8);
        fn spectral_zoom_reset();
        fn spectral_zoomed() -> bool;
        fn spectral_zoom_version() -> u64;
        /// After the scale's bend changed: a zoom below a log scale's floor
        /// starts at it.
        fn spectral_settle_floor(log_step: u8);

        /// A native plug-in slot's own panel: whether it has one that
        /// works, whether the window shows it (Generic Controls off), the
        /// design size [w, h, scale], why it stopped, and one frame.
        fn pe_available(self: &Editor, kind: u8, target: u64, slot: u32) -> bool;
        fn pe_showing(self: &Editor, kind: u8, target: u64, slot: u32) -> bool;
        fn pe_generic(self: &Editor, kind: u8, target: u64, slot: u32) -> bool;
        fn pe_set_generic(self: &Editor, kind: u8, target: u64, slot: u32, on: bool);
        fn pe_size(self: &Editor, kind: u8, target: u64, slot: u32) -> Vec<f32>;
        fn pe_failure(self: &Editor, kind: u8, target: u64, slot: u32) -> String;
        fn pe_forget(self: &Editor, kind: u8, target: u64, slot: u32);
        fn pe_draw(self: &mut Editor, kind: u8, target: u64, slot: u32, input: &PeInput) -> PeFrame;
    }
    // --- end chrome

    /// What was loaded, for the UI.
    struct FileSummary {
        rate: u32,
        channels: u32,
        frames: u64,
        duration: f64,
        /// Decoding notes ("3 damaged packets were skipped"); empty if clean.
        notice: String,
        /// The file was open already: it came to the front instead.
        already_open: bool,
    }

    /// What a save wrote.
    struct SaveReport {
        bytes: u64,
        /// Samples over full scale (clipped in integer formats).
        clipped: u64,
        peak_db: f64,
    }

    /// Output peaks since the last call, linear.
    struct Peaks {
        left: f32,
        right: f32,
    }

    /// The spectral selection's outline: seconds, and the internal
    /// frequency axis (see `hz_to_u`).
    struct SpecBounds {
        valid: bool,
        t0: f64,
        t1: f64,
        u0: f64,
        u1: f64,
    }

    /// The spectral selection drawn for one band of the display.
    struct SpecPicture {
        /// `cols * rows` cells, row 0 at the top: 1 inside.
        mask: Vec<u8>,
        /// Outline segments (x0, y0, x1, y1), 0..1 across and down.
        lines: Vec<f32>,
    }

    /// What finished in the background since the last poll.
    struct JobEvent {
        /// A spectral edit landed: the audio changed.
        applied: bool,
        /// Playback started (a play that waited for the audition).
        started: bool,
        /// Something to tell the user ("" for nothing).
        message: String,
        /// The Multitrack's session changed on its own (written automation
        /// landed when play stopped).
        session_changed: bool,
        /// An export finished and changed the editor (a file saved under a
        /// new name, a mixdown opened).
        exported: bool,
        /// Stems of clips are ready: offer tracks for them (`sep_add_tracks`).
        separated: bool,
    }

    /// The export dialog's choices.
    struct ExportOptions {
        /// 0 WAV, 1 FLAC, 2 MP3.
        container: u8,
        /// 0: keep the source's.
        rate: u32,
        /// 0 keep, 1 mono, 2 stereo.
        channels: u8,
        /// 8, 16, 24 or 32 (float).
        bits: u8,
        dither: bool,
        flac_level: u8,
        mp3_vbr: bool,
        mp3_kbps: u16,
        mp3_quality: u8,
        /// 0 off, 1..=3 the presets, 4 custom (lufs, true_peak).
        loudness: u8,
        lufs: f64,
        true_peak: f64,
    }

    /// A recording source: its saved form, its name, its group in menus.
    struct RecSource {
        line: String,
        label: String,
        group: String,
    }

    /// What an export would do.
    struct ExportPlan {
        paths: Vec<String>,
        /// Of `paths`, those there already (to confirm replacing).
        existing: Vec<String>,
        summary: String,
        /// Nothing to write (no file, no clips, an empty range).
        nothing: bool,
    }

    /// A track's switches.
    struct TrackOptions {
        mono: bool,
        polarity: bool,
        solo_safe: bool,
        /// 0 Read, 1 Write, 2 Latch, 3 Touch.
        automation: u8,
        show_lanes: bool,
        /// Clips playing two-channel files (Swap Stereo applies to them).
        stereo_clips: u32,
    }

    /// The master's controls.
    struct MasterOpts {
        db: f32,
        pan: f32,
        mono: bool,
        invert: bool,
    }

    /// The Clip Properties window's settings.
    #[derive(Default)]
    struct ClipProps {
        name: String,
        has_color: bool,
        color: u32,
        gain_db: f32,
        muted: bool,
        locked: bool,
        reversed: bool,
        inverted: bool,
        fade_in: f64,
        fade_out: f64,
        fade_in_skew: f32,
        fade_out_skew: f32,
        fade_in_bell: bool,
        fade_out_bell: bool,
        /// 0 off, 1 live, 2 rendered.
        stretch_mode: u8,
        /// 0 monophonic, 1 polyphonic, 2 varispeed.
        stretch_kind: u8,
        ratio: f64,
        pitch: f32,
        preserve_formants: bool,
        /// Source Channels set (else the usual map, shown in channel_map).
        has_map: bool,
        /// Per file channel: (left, right) amounts, -1..1.
        channel_map: Vec<f32>,
        file_channels: u32,
        /// On the timeline (read only: follows the stretch ratio).
        length: f64,
    }

    /// One effect in a menu.
    struct FxEntry {
        id: String,
        name: String,
    }

    /// An Effects menu category.
    struct FxCategory {
        name: String,
        entries: Vec<FxEntry>,
    }

    /// One control of an effect.
    struct FxControl {
        /// The value's key (an Audiform effect's), or its name.
        key: String,
        name: String,
        unit: String,
        min: f32,
        max: f32,
        default_value: f32,
        log: bool,
        /// A pick-one control's options (the value is the index).
        choices: Vec<String>,
        toggle: bool,
        hidden: bool,
        group: String,
    }

    /// A mark on the spectral display's frequency scale.
    struct SpecTick {
        hz: f64,
        label: String,
    }

    /// An impulse response file's shape, for the Convolution Reverb's
    /// face (`ok` false: nothing loaded, or `error` says why it won't read).
    struct IrShape {
        ok: bool,
        error: String,
        name: String,
        secs: f64,
        channels: u32,
        file_rate: u32,
        /// 240 points, 0..1 (-60..0 dB against the peak).
        shape: Vec<f32>,
    }

    /// What an Amp Model slot has loaded.
    struct AmpSummary {
        has_model: bool,
        model_name: String,
        model_kind: String,
        /// The capture's rate (0: not given).
        model_rate: f64,
        model_gear: String,
        model_detail: String,
        /// The capture says it has a cabinet in it already.
        model_has_cab: bool,
        has_ir: bool,
        ir_name: String,
        ir_ms: u32,
        ir_rate: u32,
        /// Why a loaded capture will not play ("" when it will).
        problem: String,
    }

    /// A Tube Master's own meter reading.
    struct TubeMeterInfo {
        /// Channels it runs on (0 before it was ever built).
        channels: u32,
        /// Bit `c` set: channel `c` passes untouched (the LFE).
        passed: u32,
        /// Running mid and side (a stereo pair in Mid-Side).
        ms: bool,
        input_db: Vec<f32>,
        gr_db: Vec<f32>,
        lufs: f32,
        peak_db: f32,
    }

    /// One of an effect's own presets.
    struct FxPreset {
        name: String,
        values: Vec<f32>,
    }

    /// One slot of an effects rack.
    struct SlotInfo {
        effect: String,
        name: String,
        bypass: bool,
        values: Vec<f32>,
        /// Takes new values while playing (an Audiform effect).
        live: bool,
    }

    /// A rack's own controls.
    struct RackInfo {
        bypass: bool,
        input_db: f32,
        output_db: f32,
        /// Dry/wet, 0..1.
        mix: f32,
    }

    /// One automation lane.
    struct LaneInfo {
        /// 0 volume, 1 pan, 2 mute, 255 another kind (shown, not edited).
        target: u8,
        label: String,
        enabled: bool,
        min: f64,
        max: f64,
        /// (time, value, curve) triples; curve 0 linear, 1 hold, 2 spline.
        points: Vec<f64>,
        /// What is being written now, (time, value) pairs.
        draft: Vec<f64>,
        /// The control's value now (where an empty lane's line sits).
        value: f64,
    }

    /// One marker of the current file.
    struct MarkerInfo {
        name: String,
        time: f64,
        /// 0 for a point.
        length: f64,
        /// Index into `marker_kind_names()`; past its end: a kind from
        /// another program, kept as it is.
        kind: u8,
    }

    /// Generate Noise's settings (upstream's NoiseUi).
    struct NoiseParams {
        /// White, Pink, Brown, Grey, Blue, Violet.
        color: u8,
        /// Spatial stereo, Independent, Mono, Inverse.
        style: u8,
        delay_ms: f64,
        /// RMS level, dBFS.
        intensity: f64,
        dc: f64,
    }

    /// One end of Generate Tones' settings.
    struct ToneSetParams {
        base: f64,
        mod_depth: f64,
        mod_rate: f64,
        volume: f64,
        /// Five components each: on (0/1), level dB, multiple of the base.
        comp_on: Vec<u8>,
        comp_db: Vec<f64>,
        comp_mult: Vec<f64>,
    }

    /// Generate Tones' settings (upstream's ToneUi).
    struct ToneParams {
        start: ToneSetParams,
        end: ToneSetParams,
        sweep: bool,
        wave: u8,
        /// 1..99, 50 plain.
        shape: f64,
        dc: f64,
        phase: f64,
        channel_phase: f64,
    }

    /// One track of the session, for drawing.
    struct TrackInfo {
        id: u64,
        name: String,
        /// 0 audio, 1 bus, 2 MIDI.
        kind: u8,
        /// 0xRRGGBB.
        color: u32,
        volume_db: f32,
        pan: f32,
        mute: bool,
        solo: bool,
        /// Heard, given every track's mute and solo.
        heard: bool,
        height: f32,
        /// The bus it plays into, or -1 for the master.
        output: i64,
        sends: u32,
        selected: bool,
    }

    /// One clip of the session, for drawing.
    #[derive(Default)]
    struct ClipInfo {
        id: u64,
        /// Track index.
        track: u32,
        name: String,
        start: f64,
        length: f64,
        offset: f64,
        gain_db: f32,
        fade_in: f64,
        fade_out: f64,
        fade_in_skew: f32,
        fade_out_skew: f32,
        muted: bool,
        locked: bool,
        selected: bool,
        /// 0xRRGGBB: its own colour or its track's.
        color: u32,
        channels: u32,
        /// Its file is not open (or could not be found).
        missing: bool,
        /// A MIDI clip (its notes through `mt_midi_notes`).
        midi: bool,
        // --- multi: unfolded layers (upstream layers.rs)
        /// On an unfolded track: its layer (0 the bottom) of `layers`;
        /// `layers` 0 on a folded track.
        layer: u32,
        layers: u32,
        /// Wholly under the clips on top of it: nothing of it shows.
        covered: bool,
        // --- end multi
    }

    /// A note of a MIDI clip, in the clip's own beats.
    struct NoteInfo {
        pitch: u8,
        start: f64,
        length: f64,
        velocity: u8,
        channel: u8,
        /// -1 (left) .. 1 (right).
        pan: f32,
        /// Tuning in cents.
        cents: f32,
    }

    /// Diagnostics' settings (upstream's units: dB, milliseconds; pause
    /// fix 0 delete, 1 turn down, 2 mark).
    struct DiagSettings {
        quiet_db: f32,
        quiet_ms: f32,
        sound_db: f32,
        sound_ms: f32,
        keep_ms: f32,
        turn_down_db: f32,
        pause_fix: u8,
        sensitivity: f32,
        click_ms: f32,
        clip_db: f32,
        clip_ms: f32,
    }

    /// Auto Duck: talking above `threshold_db`, the bed down by
    /// `reduce_db`, fades and bridged gaps in seconds.
    struct DuckParams {
        threshold_db: f32,
        reduce_db: f32,
        fade_down: f64,
        fade_up: f64,
        bridge: f64,
    }

    /// Strip Silence (seconds).
    struct StripParams {
        quiet_db: f32,
        min_quiet: f64,
        sound_db: f32,
        min_sound: f64,
        keep: f64,
        remove: bool,
    }

    struct ChapterExport {
        text: String,
        count: u32,
        warnings: Vec<String>,
    }

    /// Level Statistics of a file, selection or mix (dB; -inf for none).
    #[derive(Default)]
    struct LevelStats {
        valid: bool,
        /// "file", "selection", "mix" or "mix selection".
        what: String,
        integrated: f64,
        true_peak: f64,
        sample_peak: f64,
        rms: f64,
        dc_offset: f64,
        duration: f64,
    }

    /// The live loudness meter (LUFS; -inf until there is enough).
    struct LoudnessInfo {
        momentary: f64,
        short_term: f64,
        integrated: f64,
        range: f64,
        true_peak: f64,
        seconds: f64,
    }

    /// The Phase Wheel: the correlation, and per band [phase, level,
    /// pitch, coherence] one after another.
    struct PhaseInfo {
        correlation: f32,
        bins: Vec<f32>,
    }

    /// The system driver's devices, for Preferences.
    struct DeviceListing {
        driver: String,
        outputs: Vec<String>,
        output_channels: Vec<u16>,
        inputs: Vec<String>,
        default_out: String,
        default_in: String,
        /// Rates the output can run at, and its own rate now (0: unknown).
        rates: Vec<u32>,
        rate: u32,
        /// Buffer sizes it accepts (0, 0: it doesn't say).
        buffer_min: u32,
        buffer_max: u32,
        error: String,
    }

    /// The devices asked for: names "" for the system default, 0 for the
    /// device's own rate or the driver's buffer; the stereo mix's outputs.
    struct DeviceSetup {
        output: String,
        input: String,
        buffer: u32,
        rate: u32,
        left: u16,
        right: u16,
    }

    /// A recovery copy left by a run that ended.
    struct RecoverInfo {
        file: String,
        name: String,
        /// The session's own file ("" for a session never saved).
        path: String,
        /// When it was written (seconds since 1970).
        saved: i64,
    }

    /// A band of the Parametric EQ: indexes of its values (-1 none);
    /// kind 0 high-pass, 1 low shelf, 2 bell, 3 high shelf, 4 low-pass.
    struct EqBandInfo {
        label: String,
        name: String,
        kind: u8,
        on: i32,
        freq: i32,
        gain: i32,
        q: i32,
        slope: i32,
    }

    /// A separation model.
    struct SepModel {
        id: String,
        name: String,
        /// Vocals, Instruments or Denoise.
        tab: String,
        /// What it gives (the list's heading).
        group: String,
        score: String,
        size: String,
        downloaded: bool,
        stems: String,
        author: String,
        licence: String,
        page: String,
        // --- fx: separation and enhancement (2.5)
        /// Runs inside AudiForm 2 (an Enhance model), not in the engine.
        native: bool,
        /// Super-resolution models: the input cutoffs taken, Hz (0, 0: none).
        cutoff_min: f32,
        cutoff_max: f32,
        /// Diffusion models: the step counts offered (the middle one usual).
        steps: Vec<u32>,
        /// Upstream's tip for the model.
        hover: String,
        /// Its file no longer matches the published checksum.
        stale: bool,
        /// A copy is in Audiform's folder.
        shared: bool,
        // --- end fx
    }

    struct SepStatus {
        engine_installed: bool,
        /// The engine exists for this computer.
        available: bool,
        busy: bool,
        title: String,
        status: String,
        fraction: f32,
        indeterminate: bool,
        queued: u32,
        /// What Separate would work on ("" for nothing).
        source: String,
        /// Stems of clips are waiting: offer tracks for them.
        offer_tracks: bool,
        // --- fx: separation and enhancement (2.5)
        engine_version: String,
        engine_size: String,
        /// The downloaded engine is new enough for this version.
        engine_ok: bool,
        /// 0 not checked, 1 up to date, 2 a newer one is published.
        engine_update: u8,
        engine_shared: bool,
        engine_removable: bool,
        /// The graphics card failed: ask to go on with the processor.
        ask_cpu: bool,
        /// The running job's notes.
        notes: String,
        // --- end fx
    }

    /// A scanned plug-in. `id` is its effect id (`vst3:<class id>`).
    struct PluginEntry {
        id: String,
        name: String,
        maker: String,
        category: String,
        instrument: bool,
        enabled: bool,
        has_editor: bool,
        bundle: String,
        // --- fx: formats (2.4/2.5)
        /// VST3, VST2, CLAP or Native.
        format: String,
        /// The menus' group for its category (upstream's menu_group).
        group: String,
        /// Left out of menus: installed in a preferred format too.
        hidden: bool,
        // --- end fx
    }

    /// A plug-in control for the generic window: value 0..1; steps 0
    /// continuous, 1 a switch, more a stepped control.
    // --- fx: the effects search, plug-in device panels
    struct FxSearchHit {
        id: String,
        label: String,
        /// Can be picked here (a rack takes only what runs live).
        ok: bool,
    }

    #[derive(Default)]
    struct FaceGroup {
        /// "" when the list has no sections.
        name: String,
        /// Indices into the panel's params.
        members: Vec<u32>,
    }

    /// A plug-in slot's device panel (upstream's plugin_face.rs).
    #[derive(Default)]
    struct PluginFace {
        name: String,
        maker: String,
        kind: String,
        version: String,
        format: String,
        /// 0 running, 1 starting, 2 stopped, 3 not installed.
        run: u8,
        failure: String,
        /// Its delay in samples (-1 unknown).
        latency: i32,
        has_editor: bool,
        native: bool,
        params: Vec<PluginParam>,
        groups: Vec<FaceGroup>,
    }
    // --- end fx

    struct PluginParam {
        id: u32,
        title: String,
        units: String,
        steps: i32,
        value: f64,
        // --- fx: the device panel
        /// Its name in its section, cut to fit under a knob.
        short_name: String,
        /// The value as the plug-in words it ("" when it doesn't).
        text: String,
        default_value: f64,
        // --- end fx
    }

    #[derive(Default)]
    struct ScanState {
        running: bool,
        done: u32,
        total: u32,
        current: String,
    }

    /// A session's 3D Space: its layout ("" for stereo), monitoring (0
    /// headphones, 1 stereo speakers, 2 speakers each on an output).
    #[derive(Default)]
    struct SpaceInfo {
        layout: String,
        monitor: u8,
        /// Every speaker has an output of its own here.
        speakers_fit: bool,
    }

    /// A speaker and where it stands (x left..right, y back..front, z up).
    struct SpeakerPos {
        name: String,
        x: f32,
        y: f32,
        z: f32,
        /// The LFE has no place in the room.
        placed: bool,
    }

    /// Where a track sits in the room (see af2_core::space::SpacePos).
    #[derive(Default, Clone, Copy)]
    struct SpotInfo {
        placed: bool,
        stereo: bool,
        /// A 3D bus.
        room: bool,
        x: f64,
        y: f64,
        z: f64,
        size: f64,
        width: f64,
        rotation: f64,
        lfe: f64,
        spread: f64,
        spatialize: f64,
        mode: u8,
    }

    /// Spatialize to Surround's upmixing choices (see af2_space::render::Upmix).
    #[derive(Default, Clone, Copy)]
    struct UpmixParams {
        exact: bool,
        divergence: f32,
        dialogue: f32,
        lfe_split: bool,
        lfe_hz: f32,
        ambient_height: f32,
        diffusion: f32,
        // --- mixwin: upstream's other upmix choices
        center_lows: bool,
        keep_center_low: bool,
        rear_hf_db: f32,
        top_hf_db: f32,
        // --- end mixwin
    }

    /// Audiform 1's data on this system.
    #[derive(Default)]
    struct Af1Found {
        found: bool,
        dir: String,
        settings: bool,
        plugins: u32,
        folders: u32,
    }

    // --- shell-guide: Getting Started topics (English; translated in Qt)
    /// A guide topic: title, its picture (upstream's Scene name, such as
    /// "Welcome"), what it is for, and its steps.
    struct GuideTopic {
        title: String,
        scene: String,
        intro: String,
        steps: Vec<String>,
    }

    /// A group of topics in the guide's list.
    struct GuideSection {
        title: String,
        topics: Vec<GuideTopic>,
    }
    // --- end shell-guide

    // --- shell: keyboard shortcuts (upstream keymap.rs)
    /// One of upstream's commands: its name in keymap files ("Save"), its
    /// label and group (English), and its keys as Qt writes them in
    /// AudiForm 2 Default and (when Audition has it) Audition Style.
    struct KeyCommand {
        id: String,
        label: String,
        group: String,
        defaults: Vec<String>,
        audition: Vec<String>,
        in_audition: bool,
    }

    /// A command's keys in a preset.
    struct KeyBinds {
        id: String,
        keys: Vec<String>,
    }

    /// A saved preset: the built-in set it started from ("AudiForm",
    /// "Audition") and every command's keys.
    struct KeyPreset {
        found: bool,
        base: String,
        binds: Vec<KeyBinds>,
    }
    // --- end shell

    // --- p2-motion: a place for the sun (live.rs)
    struct SunPlace {
        lat: f64,
        lon: f64,
        label: String,
    }
    // --- end p2-motion

    /// A language: its code ("de", "pt-BR") and its name in itself.
    struct LangEntry {
        code: String,
        name: String,
    }

    /// A theme in the list: its group ("" for the first, unheaded one).
    struct ThemeEntry {
        name: String,
        author: String,
        group: String,
    }

    /// A theme's colours (0xRRGGBB).
    #[derive(Default)]
    struct ThemeColors {
        found: bool,
        /// The desktop's own colours (Qt's palette as it started).
        system: bool,
        dark: bool,
        background: u32,
        panel: u32,
        panel_raised: u32,
        border: u32,
        text: u32,
        text_dim: u32,
        accent: u32,
        accent_alt: u32,
        wave_peak: u32,
        wave_centre: u32,
        wave_background: u32,
        grid: u32,
        selection: u32,
        selection_alpha: u8,
        playhead: u32,
        marker: u32,
        spectrum: Vec<u32>,
        meter_low: u32,
        meter_mid: u32,
        meter_high: u32,
        track_colors: Vec<u32>,
        font_scale: f32,
        /// The theme's own window-icon picture ("solar", ...), or "".
        icon: String,
        /// A theme file's own icon picture (a file it carries or one beside
        /// it, `"my-icon.png"`): the file's bytes; empty for none.
        icon_data: Vec<u8>,
        /// Animation speed (0: nothing moves on its own), how strongly the
        /// chrome reacts to the music, and the glow (each 0 = off).
        motion: f32,
        reactive: f32,
        glow: f32,
    }

    /// A control of the built-in synth: kind 0 number (min, max, def, log),
    /// 1 whole number, 2 choice (choices; "" for none), 3 toggle.
    struct SynthParam {
        section: String,
        key: String,
        label: String,
        kind: u8,
        min: f64,
        max: f64,
        def: f64,
        log: bool,
        choices: Vec<String>,
    }

    /// A tempo change: the bar (from 1) it takes over at, its tempo and
    /// meter, and the bar a glide into it starts at (-1: immediate).
    struct TempoChangeInfo {
        bar: u32,
        bpm: f64,
        beats_per_bar: u32,
        beat_unit: u32,
        ramp_from: i64,
    }

    #[derive(Default)]
    struct TempoInfo {
        bpm: f64,
        beats_per_bar: u32,
        beat_unit: u32,
        metronome: bool,
    }

    /// A send from a track to a bus.
    struct SendInfo {
        bus: u64,
        level_db: f32,
        pan: f32,
        pre_fader: bool,
        enabled: bool,
    }

    /// File > Session Properties: the session and what it holds.
    #[derive(Default)]
    struct SessionProps {
        name: String,
        rate: u32,
        bit_depth: u16,
        tracks: u32,
        /// Audio and MIDI clips.
        clips: u32,
        /// Files the clips play.
        files: u32,
        markers: u32,
        /// Seconds.
        length: f64,
    }

    /// A line an audio clip shows with Enable Clip Keyframe Editing.
    struct ClipLine {
        /// Its lane, or -1 when it has none yet (mt_add_clip_point makes it).
        lane: i32,
        info: LaneInfo,
    }

    /// Media a session's clips use whose file could not be opened.
    struct MissingMedia {
        media: u64,
        name: String,
        /// Where it was looked for ("" when it never had a file).
        path: String,
        clips: u32,
        duration: f64,
    }

    /// What opening a session found.
    struct SessionSummary {
        name: String,
        tracks: u32,
        missing_media: u32,
        notice: String,
    }

    extern "Rust" {
        type Editor;

        /// Opens the default output device. Never fails: without a device
        /// the editor still loads, draws and edits files, and
        /// `engine_error` says why it cannot play.
        fn new_editor() -> Box<Editor>;

        // --- Output device ---
        fn has_engine(&self) -> bool;
        fn engine_error(&self) -> String;
        fn device_name(&self) -> String;
        fn device_rate(&self) -> u32;
        /// Opens the default device again (after it was lost).
        fn reopen(&mut self) -> bool;

        // --- Open documents ---
        /// Decodes a whole file and opens it in front (a file open
        /// already just comes to the front).
        fn load(&mut self, path: &str) -> Result<FileSummary>;
        /// A new empty file in front, "Untitled n".
        fn new_document(&mut self, rate: u32, channels: u32);
        fn doc_count(&self) -> u32;
        /// The document in front, or -1.
        fn current_doc(&self) -> i32;
        fn set_current_doc(&mut self, index: u32) -> bool;
        fn close_doc(&mut self, index: u32) -> bool;
        fn doc_name(&self, index: u32) -> String;
        fn doc_path(&self, index: u32) -> String;
        fn doc_dirty(&self, index: u32) -> bool;
        /// File `index`'s length in seconds (0 when there is none).
        fn doc_duration(&self, index: u32) -> f64;
        /// Unique for the run; -1 past the end.
        fn doc_id(&self, index: u32) -> i64;

        // --- The document in front ---
        /// Writes the audio and markers to `path`; the container comes
        /// from the extension (wav, flac, mp3). `bits`: 16, 24 or 32 (float).
        fn save_as(&mut self, path: &str, bits: u32) -> Result<SaveReport>;
        fn is_loaded(&self) -> bool;
        fn name(&self) -> String;
        fn path(&self) -> String;
        fn is_dirty(&self) -> bool;
        /// Bumps on every change of the audio or markers.
        fn version(&self) -> u64;
        fn duration(&self) -> f64;
        fn channels(&self) -> u32;
        fn frames(&self) -> u64;
        fn rate(&self) -> u32;

        /// `columns` (min, max) pairs for one channel, column `c` covering
        /// frames `start + c * per_column .. start + (c + 1) * per_column`,
        /// flattened. For drawing zoomed out (per_column >= 1).
        fn overview(&self, channel: u32, start: f64, per_column: f64, columns: u32) -> Vec<f32>;
        /// Raw samples of one channel, for drawing zoomed in.
        fn samples(&self, channel: u32, start: u64, count: u32) -> Vec<f32>;

        // --- Cursor and selection (seconds) ---
        fn cursor(&self) -> f64;
        fn set_cursor(&mut self, t: f64);
        fn has_selection(&self) -> bool;
        fn selection_start(&self) -> f64;
        fn selection_end(&self) -> f64;
        fn set_selection(&mut self, a: f64, b: f64);
        fn clear_selection(&mut self);
        fn select_all(&mut self);

        // --- Edits (each one undo step; false when nothing happened) ---
        fn copy(&mut self) -> bool;
        fn cut(&mut self) -> bool;
        fn paste(&mut self) -> bool;
        fn has_clipboard(&self) -> bool;
        /// --- menus: Edit > Paste to New File (upstream State::paste_to_new):
        /// the clipboard's audio as a new, unsaved file in front.
        fn paste_to_new(&mut self) -> bool;
        /// Edit > Set Current Clipboard (upstream's five clipboards): the
        /// one Copy and Paste use, and each one's length (-1: empty).
        fn clip_slot(&self) -> u32;
        fn set_clip_slot(&mut self, n: u32);
        fn clip_slot_secs(&self) -> Vec<f64>;
        // --- end menus
        fn delete_selection(&mut self) -> bool;
        fn crop(&mut self) -> bool;
        fn silence(&mut self) -> bool;
        fn insert_silence(&mut self, secs: f64) -> bool;
        fn undo(&mut self) -> bool;
        fn redo(&mut self) -> bool;
        fn can_undo(&self) -> bool;
        fn can_redo(&self) -> bool;
        fn undo_label(&self) -> String;
        fn redo_label(&self) -> String;
        /// Undo steps, oldest first.
        fn history_labels(&self) -> Vec<String>;
        /// Redo steps, next first.
        fn redo_labels(&self) -> Vec<String>;

        // --- Channels switched on (heard and edited) ---
        fn channel_on(&self, k: u32) -> bool;
        /// Click: off, or on again (never all off).
        fn toggle_channel(&mut self, k: u32);
        /// Ctrl+click: this one alone, or every one again.
        fn solo_channel(&mut self, k: u32);
        /// "L", "R", "C", "LFE"...
        fn channel_name(&self, k: u32) -> String;
        /// "Left", "Right", "Centre"...
        fn channel_long_name(&self, k: u32) -> String;

        // --- Markers ---
        fn markers(&self) -> Vec<MarkerInfo>;
        /// A marker at `t` of kind `kind`, named after its kind and number.
        fn add_marker(&mut self, t: f64, kind: u8) -> bool;
        fn update_marker(&mut self, index: u32, m: MarkerInfo) -> bool;
        fn remove_marker(&mut self, index: u32) -> bool;
        fn marker_kind_names() -> Vec<String>;

        // --- Spectral selection ---
        /// The analysis size spectral edits and the audition use (the
        /// display's; kept within 512..8192).
        fn set_spectral_fft(&mut self, fft: u32);
        fn spec_is_empty(&self) -> bool;
        /// Changes whenever the selection does.
        fn spec_version(&self) -> u64;
        fn spec_bounds(&self) -> SpecBounds;
        /// Starts a shape (`tool`: 0 Box, 1 Lasso, 2 Brush) at `t`, `u`;
        /// a brush's radius is `rt` seconds by `ru` axis units. Without
        /// `add` it replaces the selection. The time selection clears.
        fn spec_begin(&mut self, tool: u8, t: f64, u: f64, rt: f64, ru: f64, add: bool, harmonics: u64);
        /// The pointer moved on: a box's corner follows, a lasso or
        /// stroke gets another point.
        fn spec_extend(&mut self, t: f64, u: f64);
        /// Done drawing; true when anything is selected.
        fn spec_end(&mut self) -> bool;
        fn spec_clear(&mut self);
        /// Every drawn shape takes the harmonics in `set` again.
        fn spec_set_harmonics(&mut self, set: u64);
        /// Stretching the selection by its outline's edges (log_step:
        /// the display's frequency scale).
        fn spec_stretch_begin(&mut self, l: bool, r: bool, t: bool, b: bool, log_step: u8) -> bool;
        /// The dragged edges to time `tt` and display height `ft`.
        fn spec_stretch(&mut self, tt: f64, ft: f64, min_t: f64);
        fn spec_stretch_end(&mut self);
        fn spec_picture(&self, start: f64, len: f64, cols: u32, rows: u32, log_step: u8) -> SpecPicture;
        /// Starts an edit of the selection in the background: 0 Reduce
        /// 12 dB, 1 Reduce 24 dB, 2 Remove, 3 Repair. Returns why it
        /// could not start, or "".
        fn spec_run(&mut self, action: u8, label: &str, clear_after: bool) -> String;
        /// How far the running spectral edit is, 0..1; negative for none.
        fn spec_progress(&self) -> f32;
        /// Picks up finished background work. Call every tick.
        fn poll_jobs(&mut self) -> JobEvent;
        /// The internal frequency axis spectral selections are kept on.
        fn hz_to_u(hz: f64) -> f64;
        fn u_to_hz(u: f64) -> f64;
        // --- wave: spectral selections and channel speakers (upstream 2.5.2)
        /// The spectral display shown or hidden (a spectral selection
        /// keeps effects to its sounds only while it shows).
        fn set_spectral_shown(&mut self, on: bool);
        /// Whether `t`, `u` lies in the spectral selection.
        fn spec_covers(&self, t: f64, u: f64) -> bool;
        /// Moving the selection by a drag from inside it (false: `t`, `u`
        /// is outside it); it keeps its size in Hz.
        fn spec_move_begin(&mut self, t: f64, u: f64) -> bool;
        fn spec_move(&mut self, t: f64, u: f64);
        fn spec_move_end(&mut self);
        /// The selection's low and high edges in Hz ([] without one), and
        /// typed in.
        fn spec_freq_edges(&self) -> Vec<f64>;
        fn spec_set_freq_edges(&mut self, lo: f64, hi: f64);
        /// The speakers a channel can be given (index = WAV mask bit).
        fn speaker_names() -> Vec<String>;
        /// Whether the open file's channels can be given speakers.
        fn speakers_assignable(&self) -> bool;
        /// The speaker channel `k` is for, or -1.
        fn channel_speaker(&self, k: u32) -> i32;
        /// Channel `k` for speaker `bit` (the channels reorder), one undo step.
        fn assign_speaker(&mut self, k: u32, bit: u32) -> bool;
        /// Dropped sound for the status bar while a burst shows: [label,
        /// meaning, count, ...]; empty otherwise (upstream dropouts.rs).
        fn dropouts_poll() -> Vec<String>;
        // --- end wave

        // --- Generate ---
        /// Generates into the file in front (a new one if none is open):
        /// `place` 0 Replace, 1 Insert, 2 Overlap; `keep[k]` 0 leaves
        /// channel k alone.
        fn generate_noise(&mut self, p: &NoiseParams, secs: f64, place: u8, keep: &[u8]) -> bool;
        fn generate_tones(&mut self, p: &ToneParams, secs: f64, place: u8, keep: &[u8]) -> bool;
        /// Plays what would be generated, without touching the file.
        fn preview_noise(&mut self, p: &NoiseParams, secs: f64);
        fn preview_tones(&mut self, p: &ToneParams, secs: f64);
        fn generator_noise_names() -> Vec<String>;
        fn generator_wave_names() -> Vec<String>;
        /// A noise colour's level at `hz`, dB per hertz against 1 kHz.
        fn noise_psd_db(color: u8, hz: f64) -> f64;
        /// One waveform's value at phase `ph` (0..1), shape 0..1.
        fn wave_at(wave: u8, ph: f64, shape: f64) -> f64;

        // --- Multitrack ---
        /// Switches between the Waveform editor and the Multitrack (a new
        /// session opens the first time).
        fn set_multitrack(&mut self, on: bool);
        fn is_multitrack(&self) -> bool;
        fn has_session(&self) -> bool;
        /// A new empty session (rate 0: the device's).
        fn mt_new_session(&mut self, rate: u32);
        /// Opens `.audfrm` (or `.sesx`, `.aup3`, `.otio`); its files open too.
        fn mt_open_session(&mut self, path: &str) -> Result<SessionSummary>;
        /// Saves as `.audfrm`.
        fn mt_save_session(&mut self, path: &str) -> Result<()>;
        fn mt_session_name(&self) -> String;
        fn mt_session_path(&self) -> String;
        fn mt_dirty(&self) -> bool;
        fn mt_version(&self) -> u64;
        fn mt_rate(&self) -> u32;
        fn mt_props(&self) -> SessionProps;
        /// Name and sample rate, one undo step; false when nothing changed.
        fn mt_apply_props(&mut self, name: &str, rate: u32) -> bool;
        /// The session counts as changed (its storage switches at the next save).
        fn mt_mark_dirty(&mut self);
        /// The media clips use whose file could not be opened.
        fn mt_missing_media(&self) -> Vec<MissingMedia>;
        /// Media `media` plays the file at `path` (other missing files of
        /// the same names in its folder are found too: how many).
        fn mt_replace_media(&mut self, media: u64, path: &str) -> Result<u32>;
        /// Media `media` becomes silence as long as its file was, written
        /// with the session at its next save.
        fn mt_blank_media(&mut self, media: u64) -> Result<()>;
        fn mt_duration(&self) -> f64;
        /// Open file `index` plays in the session.
        fn doc_in_session(&self, index: u32) -> bool;
        fn mt_tracks(&self) -> Vec<TrackInfo>;
        fn mt_clips(&self) -> Vec<ClipInfo>;
        /// (min, max) per column of a clip's channel as heard, over
        /// timeline seconds; NaN outside the clip.
        fn mt_clip_overview(&self, clip: u64, ch: u32, t0: f64, per_col: f64, columns: u32) -> Vec<f32>;
        // --- step3-mtpaint
        /// The same for channels 0..channels one after another; `track` is
        /// the clip's track index (ClipInfo's), where it is looked for first.
        fn mt_clip_overviews(&self, track: u32, clip: u64, channels: u32, t0: f64, per_col: f64, columns: u32)
            -> Vec<f32>;
        // --- end step3-mtpaint
        /// Each track's output peak since the last call (after its fader).
        /// Per track, by index: its rack's input and output peaks, and the
        /// output after the fader (three values each).
        fn mt_track_meters(&self) -> Vec<f32>;
        fn mt_cursor(&self) -> f64;
        fn mt_set_cursor(&mut self, t: f64);
        fn mt_has_selection(&self) -> bool;
        fn mt_selection_start(&self) -> f64;
        fn mt_selection_end(&self) -> f64;
        fn mt_set_selection(&mut self, a: f64, b: f64);
        fn mt_clear_selection(&mut self);
        /// The topmost clip on track `row` at `t`, or -1.
        fn mt_clip_at(&self, row: u32, t: f64) -> i64;
        fn mt_select_clip(&mut self, clip: i64);
        fn mt_toggle_clip(&mut self, clip: u64);
        fn mt_selected_clips(&self) -> Vec<u64>;
        fn mt_select_track(&mut self, track: i64);
        /// Gestures: begin, drag (times in seconds; snapping within `tol`
        /// seconds of edges, or ruler marks `step` apart), end as one
        /// undo step (label "" for the gesture's own).
        fn mt_begin_move(&mut self, clip: u64, t: f64, copy: bool) -> bool;
        fn mt_drag_move(&mut self, t: f64, row: i32, tol: f64, step: f64);
        fn mt_begin_trim(&mut self, clip: u64, left: bool) -> bool;
        fn mt_drag_trim(&mut self, t: f64, tol: f64, step: f64);
        fn mt_begin_fade(&mut self, clip: u64, fade_in: bool) -> bool;
        fn mt_drag_fade(&mut self, t: f64, dy: f32);
        fn mt_begin_gain(&mut self, clip: u64) -> bool;
        fn mt_drag_gain(&mut self, px: f32, fine: bool);
        fn mt_begin_live(&mut self);
        fn mt_end_drag(&mut self, label: &str) -> bool;
        fn mt_cancel_drag(&mut self);
        /// Where the drag snapped (NaN: nowhere).
        fn mt_snap_line(&self) -> f64;
        /// Places open file `doc` on track `row` at `start`.
        fn mt_add_doc_clip(&mut self, doc: u32, row: u32, start: f64) -> bool;
        fn mt_split(&mut self, clip: u64, t: f64) -> bool;
        fn mt_split_at_cursor(&mut self) -> bool;
        fn mt_delete_clips(&mut self) -> bool;
        fn mt_copy(&mut self) -> bool;
        fn mt_cut(&mut self) -> bool;
        fn mt_paste(&mut self) -> bool;
        fn mt_has_clipboard(&self) -> bool;
        fn mt_duplicate(&mut self) -> bool;
        fn mt_set_clip_muted(&mut self, clip: u64, on: bool) -> bool;
        fn mt_set_clip_locked(&mut self, clip: u64, on: bool) -> bool;
        fn mt_set_clip_gain(&mut self, clip: u64, db: f32) -> bool;
        fn mt_rename_clip(&mut self, clip: u64, name: &str) -> bool;
        /// The open file a clip plays, or -1.
        fn mt_clip_doc(&self, clip: u64) -> i32;
        fn mt_add_track(&mut self, bus: bool) -> u64;
        /// A new track (0 audio, 1 bus, 2 MIDI) at `row`, or (-1) right
        /// below the selected track, else at the bottom.
        fn mt_add_track_at(&mut self, kind: u8, row: i32) -> u64;
        fn mt_delete_track(&mut self, track: u64) -> bool;
        fn mt_move_track(&mut self, track: u64, to: u32) -> bool;
        fn mt_duplicate_track(&mut self, track: u64) -> bool;
        fn mt_rename_track(&mut self, track: u64, name: &str) -> bool;
        fn mt_set_track_color(&mut self, track: u64, color: u32) -> bool;
        fn mt_set_mute(&mut self, track: u64, on: bool) -> bool;
        fn mt_set_solo(&mut self, track: u64, on: bool, exclusive: bool) -> bool;
        /// Live (between mt_begin_live and mt_end_drag).
        fn mt_set_volume(&mut self, track: u64, db: f32);
        fn mt_set_pan(&mut self, track: u64, pan: f32);
        fn mt_set_height(&mut self, track: u64, h: f32);
        fn mt_master_db(&self) -> f32;
        fn mt_set_master_db(&mut self, db: f32);
        /// -1: the master. False when it would make a loop.
        fn mt_set_output(&mut self, track: u64, to: i64) -> bool;
        fn mt_sends(&self, track: u64) -> Vec<SendInfo>;
        fn mt_add_send(&mut self, track: u64, bus: u64) -> bool;
        fn mt_remove_send(&mut self, track: u64, index: u32) -> bool;
        fn mt_set_send(&mut self, track: u64, index: u32, s: SendInfo);
        fn mt_markers(&self) -> Vec<MarkerInfo>;
        fn mt_add_marker(&mut self, t: f64, kind: u8) -> bool;
        fn mt_update_marker(&mut self, index: u32, m: MarkerInfo) -> bool;
        fn mt_remove_marker(&mut self, index: u32) -> bool;
        fn mt_undo(&mut self) -> bool;
        fn mt_redo(&mut self) -> bool;
        fn mt_undo_label(&self) -> String;
        fn mt_redo_label(&self) -> String;
        fn mt_history_labels(&self) -> Vec<String>;
        fn mt_redo_labels(&self) -> Vec<String>;
        /// Renders the session (or its time selection) to a file.
        fn mt_mixdown(&mut self, path: &str, bits: u32, selection: bool) -> Result<SaveReport>;

        // --- Multitrack: more commands ---
        fn mt_nudge(&mut self, dt: f64) -> bool;
        fn mt_ripple_delete_clips(&mut self) -> bool;
        /// The time selection out of track `track` (-1: every track).
        fn mt_ripple_delete_time(&mut self, track: i64) -> bool;
        fn mt_ripple_delete_gap(&mut self, track: u64, t: f64) -> bool;
        fn mt_trim_to_cursor(&mut self, clip: u64, start: bool) -> bool;
        fn mt_quick_fade(&mut self, clip: u64, fade_in: bool, on: bool) -> bool;
        /// Swap Stereo Channels / Split Stereo to Center Mono; how many clips.
        fn mt_set_stereo(&mut self, track: u64, swap: bool) -> u32;
        fn mt_delete_empty_tracks(&mut self) -> bool;
        fn mt_track_options(&self, track: u64) -> TrackOptions;
        /// `which`: 0 mono, 1 polarity, 2 solo safe.
        fn mt_set_track_flag(&mut self, track: u64, which: u8, on: bool) -> bool;
        fn mt_master_opts(&self) -> MasterOpts;
        fn mt_set_master_pan(&mut self, pan: f32);
        fn mt_set_master_flag(&mut self, invert: bool, on: bool) -> bool;
        fn mt_clip_props(&self, clip: u64) -> ClipProps;
        fn mt_set_clip_props(&mut self, clip: u64, props: ClipProps) -> bool;
        /// Automation: `owner` a track id, or -1 for the master.
        fn mt_lanes(&self, owner: i64) -> Vec<LaneInfo>;
        fn mt_add_lane(&mut self, owner: i64, target: u8) -> i32;
        /// An audio clip's volume and pan lines (made or not) and any other
        /// lane with points (Enable Clip Keyframe Editing).
        fn mt_clip_lines(&self, clip: u64) -> Vec<ClipLine>;
        /// A point on a clip's volume (0) or pan (1) line, its lane made
        /// first when needed: one undo step. [lane, point] or empty.
        fn mt_add_clip_point(&mut self, clip: u64, target: u8, t: f64, v: f64) -> Vec<i32>;
        fn mt_remove_lane(&mut self, owner: i64, lane: u32) -> bool;
        fn mt_set_lane_enabled(&mut self, owner: i64, lane: u32, on: bool) -> bool;
        fn mt_add_point(&mut self, owner: i64, lane: u32, t: f64, v: f64) -> i32;
        /// Live (between mt_begin_live and mt_end_drag).
        fn mt_move_point(&mut self, owner: i64, lane: u32, index: u32, t: f64, v: f64);
        fn mt_delete_point(&mut self, owner: i64, lane: u32, index: u32) -> bool;
        fn mt_set_point_curve(&mut self, owner: i64, lane: u32, index: u32, curve: u8) -> bool;
        fn mt_clear_lane(&mut self, owner: i64, lane: u32) -> bool;
        fn mt_set_automation_mode(&mut self, track: u64, mode: u8) -> bool;
        fn mt_show_lanes(&mut self, track: u64, on: bool) -> bool;
        /// Track stems into `dir` (extension `ext`); the files written.
        fn mt_export_stems(&mut self, dir: &str, ext: &str, bits: u32) -> Result<Vec<String>>;
        /// The track alone, rendered to `path` and placed on a new track.
        fn mt_bounce_track(&mut self, track: u64, path: &str) -> Result<()>;
        /// The mix opened as a new file in the Waveform editor.
        fn mt_mixdown_to_doc(&mut self, selection: bool) -> Result<()>;
        /// Open sessions: the one in front first.
        fn mt_session_count(&self) -> u32;
        fn mt_session_title(&self, i: u32) -> String;
        fn mt_session_dirty_at(&self, i: u32) -> bool;
        fn mt_switch_session(&mut self, i: u32) -> bool;
        fn mt_close_session(&mut self, i: u32) -> bool;

        // --- Effects ---
        /// The Effects menu: categories of (id, name).
        fn fx_menu() -> Vec<FxCategory>;
        /// What a rack can hold (live effects only).
        fn fx_catalog() -> Vec<FxCategory>;
        /// Invert, Reverse, Silence, Match Loudness.
        fn fx_top_level() -> Vec<FxEntry>;
        fn fx_name(id: &str) -> String;
        fn fx_description(id: &str) -> String;
        fn fx_controls(id: &str) -> Vec<FxControl>;
        fn fx_presets(id: &str) -> Vec<FxPreset>;
        /// Applies an effect to the Waveform editor's selection (one step).
        fn apply_effect(&mut self, id: &str, values: &[f32], data: &str) -> bool;
        /// Plays the selection as the effect would make it.
        fn preview_effect(&mut self, id: &str, values: &[f32], data: &str) -> bool;
        /// What file an effect takes: 0 none, 1 Amp Model, 2 Convolution Reverb.
        fn fx_data_kind(id: &str) -> u8;
        /// The effect's gain in dB at each of `freqs` ([] without a curve).
        fn fx_response(id: &str, values: &[f32], rate: u32, freqs: &[f64]) -> Vec<f64>;
        fn eq_bands() -> Vec<EqBandInfo>;
        /// The Parametric EQ's output gain value index.
        fn eq_gain_index() -> i32;
        fn fx_data_summary(id: &str, data: &str) -> String;
        /// Data with a file loaded: 0 capture (.nam), 1 cabinet, 2 impulse response.
        fn fx_data_load(prev: &str, which: u8, path: &str) -> Result<String>;
        fn fx_data_clear(prev: &str, which: u8) -> String;
        /// The impulse response a Convolution Reverb's data names, read at `rate`.
        fn fx_ir_shape(data: &str, rate: u32) -> IrShape;
        fn fx_amp_summary(data: &str) -> AmpSummary;
        /// Tube Master meter `index`'s reading.
        fn tube_meter(index: u32) -> TubeMeterInfo;
        fn rack_slot_data(&self, kind: u8, id: u64, slot: u32) -> String;
        fn rack_set_slot_data(&mut self, kind: u8, id: u64, slot: u32, data: &str) -> bool;
        /// Racks: `kind` 0 a track (id), 1 the master, 2 a clip (id), 3 the
        /// open file's (heard live in the Waveform editor until applied).
        fn rack_slots(&self, kind: u8, id: u64) -> Vec<SlotInfo>;
        fn rack_info(&self, kind: u8, id: u64) -> RackInfo;
        fn rack_add(&mut self, kind: u8, id: u64, effect: &str) -> i32;
        fn rack_remove(&mut self, kind: u8, id: u64, index: u32) -> bool;
        fn rack_move(&mut self, kind: u8, id: u64, from: u32, to: u32) -> bool;
        /// The slot in each of the rack's sixteen rows (slots keep their
        /// row, so a rack can have gaps), or -1 for an empty row.
        fn rack_rows(&self, kind: u8, id: u64) -> Vec<i32>;
        /// Slot `slot` to row `row`, pushing down what is there and after.
        fn rack_place(&mut self, kind: u8, id: u64, slot: u32, row: u32) -> bool;
        /// Effect `effect` added on row `row` (`replace`: in place of the
        /// slot there); its slot index, or -1.
        fn rack_add_at(&mut self, kind: u8, id: u64, effect: &str, row: u32, replace: bool) -> i32;
        fn rack_set_bypass(&mut self, kind: u8, id: u64, index: u32, off: bool) -> bool;
        /// Live (session racks: between mt_begin_live and mt_end_drag).
        fn rack_set_values(&mut self, kind: u8, id: u64, index: u32, values: &[f32]);
        fn rack_set_rack(&mut self, kind: u8, id: u64, r: RackInfo);
        /// Built-in rack presets, "group/name".
        fn rack_preset_names() -> Vec<String>;
        fn rack_load_preset(&mut self, kind: u8, id: u64, index: u32) -> bool;
        fn rack_chain_json(&self, kind: u8, id: u64) -> String;
        fn rack_set_chain_json(&mut self, kind: u8, id: u64, json: &str) -> bool;
        /// Slot `index` becomes effect `effect` with `values` (its data,
        /// power and row kept), as one undo step.
        fn rack_set_effect(&mut self, kind: u8, id: u64, index: u32, effect: &str, values: &[f32]) -> bool;
        /// Gives a Tube Master slot a meter of its own (its hidden `meter`
        /// value; not an undo step); the meter's number (0: shared).
        fn rack_claim_tube_meter(&mut self, kind: u8, id: u64, index: u32) -> u32;
        /// The file rack into the file, as one step; the rack empties.
        fn rack_apply_file(&mut self) -> bool;
        /// A lane on value `param` of the effect in `slot` (owner -1: master).
        fn mt_add_effect_lane(&mut self, owner: i64, slot: u32, param: u32) -> i32;

        // --- Export ---
        /// The rates offered (0: keep); MP3's own short list.
        fn export_rates(mp3: bool) -> Vec<u32>;
        fn export_mp3_kbps() -> Vec<u16>;
        fn export_loudness_presets() -> Vec<String>;
        /// The bit depths a container holds.
        fn export_bit_depths(container: u8) -> Vec<u8>;
        /// `purpose`: 0 Save As (the open file), 1 Save Selection As,
        /// 2 Multitrack Mixdown (`range`: 0 session, 1 time selection,
        /// 2 selected clips), 3 Track Stems (into `folder`).
        fn export_plan(&self, purpose: u8, range: u8, folder: &str, name: &str, opts: &ExportOptions) -> ExportPlan;
        fn export_start(&mut self, purpose: u8, range: u8, folder: &str, name: &str, opts: &ExportOptions) -> Result<()>;
        /// 0..1, negative when no export is running.
        fn export_progress(&self) -> f32;
        fn export_label(&self) -> String;
        fn export_cancel(&mut self);

        // --- Session media ---
        /// Copy audio from elsewhere into the session's `folder` on save;
        /// where one-file sessions unpack (`cache`).
        fn media_configure(&mut self, copy_on_save: bool, folder: &str, cache: &str);
        /// File > Collect Session Media: [copied, failed].
        fn mt_collect_media(&mut self) -> Result<Vec<u32>>;

        // --- Repair and spoken word ---
        fn diag_defaults() -> DiagSettings;
        /// "name\tquiet dB\tquiet ms\tsound dB\tsound ms\tkeep ms\tfix".
        fn diag_pause_presets() -> Vec<String>;
        /// [start, length, ...] of what a scan (0 pauses, 1 clicks, 2 clipped
        /// peaks, 3 sound) finds in the selection or file.
        fn diag_scan(&self, kind: u8, settings: &DiagSettings) -> Vec<f64>;
        /// Fixes them as one undo step; the audio taken out [at, length, ...].
        fn diag_fix(&mut self, kind: u8, settings: &DiagSettings, items: &[f64]) -> Vec<f64>;
        fn diag_suggest(&self) -> Vec<f32>;
        fn noise_capture(&mut self) -> Result<String>;
        fn noise_print_info(&self) -> String;
        fn noise_reduce(&mut self, reduction_db: f32, sensitivity: f32) -> Result<()>;
        fn duck_defaults() -> DuckParams;
        fn strip_defaults() -> StripParams;
        /// Voices, then -1, then music tracks.
        fn mt_guess_voices(&self) -> Vec<i64>;
        fn mt_auto_duck(&mut self, voices: &[u64], ducked: &[u64], params: &DuckParams) -> u32;
        fn mt_speaker_balance(&mut self, tracks: &[u64], target: f64) -> u32;
        fn mt_strip_silence(&mut self, tracks: &[u64], params: &StripParams) -> u32;
        fn mt_add_podcast_tracks(&mut self);
        /// Chapters (or ad slots) of the markers in front: 0 timestamps,
        /// 1 CSV, 2 podcast JSON.
        fn chapters_export(&self, ads: bool, format: u8) -> ChapterExport;

        // --- Analysis panels ---
        /// `size` / 2 bins in dB, then the rate.
        fn spectrum_now(&self, size: u32) -> Vec<f32>;
        fn phase_now(&self, n: u32, a: u8, b: u8) -> PhaseInfo;
        fn loudness_now(&mut self) -> LoudnessInfo;
        fn loudness_reset(&mut self);
        fn level_stats(&self) -> LevelStats;

        // --- Preferences: devices, autosave and backups ---
        fn audio_devices(output: &str) -> DeviceListing;
        fn device_setup(&self) -> DeviceSetup;
        /// Opens the devices asked for; false (with `engine_error`) when not.
        fn set_devices(&mut self, setup: &DeviceSetup) -> bool;
        fn device_note(&self) -> String;
        fn device_channels(&self) -> u32;
        /// `secs` as bar.beat.tick on the session's tempo.
        fn format_bars(&self, secs: f64) -> String;
        fn set_clip_tails(&mut self, on: bool);
        fn set_crossfade_prefs(&mut self, overlaps: bool, link: bool);
        fn autosave_configure(&mut self, dir: &str, on: bool, minutes: u32, backups: bool, keep: u32);
        fn autosave_now(&mut self) -> u32;
        fn autosave_recoverable(&self) -> Vec<RecoverInfo>;
        fn autosave_recover(&mut self, file: &str) -> Result<SessionSummary>;
        fn autosave_discard(&mut self, file: &str);
        fn autosave_clean_exit(&mut self);

        // --- AI stem separation (the engine and models download only when asked) ---
        /// Where models are looked for (AudiForm 2's folder, Audiform's).
        fn sep_folders() -> Vec<String>;
        fn sep_set_fallback_dir(&mut self, dir: &str);
        fn sep_models(&mut self) -> Vec<SepModel>;
        fn sep_status(&mut self) -> SepStatus;
        /// Err("download") when the engine or model must be downloaded
        /// first and `download` is false.
        // --- fx: separation and enhancement (2.5): cutoff (Hz, <= 0 measured) and steps (0 usual)
        fn sep_separate(
            &mut self,
            id: &str,
            gpu: bool,
            overlap: u32,
            download: bool,
            cutoff_hz: f32,
            steps: u32,
        ) -> Result<()>;
        fn sep_tabs() -> Vec<String>;
        fn sep_consent() -> &'static str;
        fn sep_measured_cutoff(&mut self) -> f32;
        fn sep_download_question(&mut self, id: &str) -> String;
        fn sep_check_engine(&mut self);
        fn sep_check_model(&mut self, id: &str) -> bool;
        fn sep_use_cpu(&mut self, yes: bool);
        fn sep_offer_text(&self) -> String;
        // --- end fx
        fn sep_install_engine(&mut self);
        fn sep_download_model(&mut self, id: &str) -> bool;
        fn sep_remove_model(&mut self, id: &str) -> Result<String>;
        fn sep_remove_engine(&mut self) -> Result<String>;
        fn sep_cancel(&mut self);
        /// Answers the offer of tracks for separated clips.
        fn sep_add_tracks(&mut self, yes: bool) -> bool;
        // --- step2-stems: the running step's task, tests, the temporary folder
        /// The running step's task id (its speed and time left are in
        /// `jobs_list`), 0 when none runs.
        fn sep_job_id(&self) -> u64;
        /// For the interface's tests: queues a step that panics (0) or
        /// runs until cancelled (1).
        fn sep_test_job(&mut self, kind: u8);
        /// The folder for temporary files (made): `work/tmp` in the app's
        /// data folder. main() points TMPDIR (TMP, TEMP) at it first thing.
        fn jobs_temp_dir() -> String;
        // --- end step2-stems

        // --- Plug-ins (VST3 and VST 2, each in a host process) ---
        /// Starts as a plug-in host or scan process when the command line
        /// says so (never returning); -1 for a normal start.
        fn plugin_main(args: Vec<String>) -> i32;
        fn plugins_init(data: &str);
        /// AudiForm 2's plug-in host loads plug-ins on Windows only so far.
        fn plugins_supported() -> bool;
        fn plugin_list() -> Vec<PluginEntry>;
        fn plugin_failed() -> Vec<String>;
        fn plugin_set_enabled(id: &str, on: bool);
        fn plugin_folders() -> Vec<String>;
        fn plugin_user_folders() -> Vec<String>;
        fn plugin_set_user_folders(folders: Vec<String>);
        fn plugin_scan_start(all: bool) -> bool;
        fn plugin_scan_state() -> ScanState;
        fn plugin_scan_stop();
        /// A plug-in slot's own window (false: none, or not a plug-in).
        fn rack_open_plugin_window(&mut self, kind: u8, target: u64, slot: u32, title: &str) -> bool;
        /// A MIDI track's instrument plug-in ("" for the built-in synth).
        fn mt_set_instrument_plugin(&mut self, track: u64, id: &str) -> bool;
        /// A plug-in slot's controls for the generic window.
        fn rack_plugin_params(&self, kind: u8, target: u64, slot: u32) -> Vec<PluginParam>;
        fn rack_plugin_set_param(&mut self, kind: u8, target: u64, slot: u32, id: u32, value: f64) -> bool;
        // --- fx: device panels, native (Rust) plug-ins, the effects search
        fn rack_plugin_face(&self, kind: u8, target: u64, slot: u32) -> PluginFace;
        fn rack_plugin_value_text(&self, kind: u8, target: u64, slot: u32, id: u32, v: f64) -> String;
        /// Starts a crashed plug-in slot again with its saved settings.
        fn rack_plugin_reload(&mut self, kind: u8, target: u64, slot: u32) -> bool;
        fn rack_native_load_preset(&mut self, kind: u8, target: u64, slot: u32, path: &str) -> Result<()>;
        fn rack_native_save_preset(&self, kind: u8, target: u64, slot: u32, path: &str) -> Result<()>;
        /// Loads the native plug-ins folder (`<data>/plugins`); once, at start.
        fn native_init(data: &str);
        fn native_folder() -> String;
        fn native_errors() -> Vec<String>;
        fn native_count() -> u32;
        fn native_presets(effect: &str) -> Vec<String>;
        fn native_preset_folder(effect: &str) -> String;
        /// Loads native plug-ins added or rebuilt; what to tell the user.
        fn native_reload(&mut self, asked: bool) -> String;
        /// Crashes, delay changes, and rebuilt libraries (while not playing).
        fn native_tick(&mut self, playing: bool) -> String;
        fn plugin_show_twins() -> bool;
        fn plugin_set_show_twins(on: bool);
        fn fx_is_live(id: &str) -> bool;
        fn fx_search(query: &str, live: bool) -> Vec<FxSearchHit>;
        /// What the last effect could not do ("" for none), said once.
        fn fx_take_toast() -> String;
        // --- end fx
        fn mt_instrument_plugin(&self, track: u64) -> String;

        // --- 3D Space ---
        fn space_layouts() -> Vec<String>;
        fn spatialize_modes() -> Vec<String>;
        fn space_speakers(layout: &str) -> Vec<SpeakerPos>;
        fn mt_space(&self) -> SpaceInfo;
        fn mt_set_space(&mut self, layout: &str, monitor: u8) -> bool;
        fn mt_spot(&self, track: u64) -> SpotInfo;
        /// Inside `mt_begin_live` .. `mt_end_drag`.
        fn mt_set_spot(&mut self, track: u64, spot: &SpotInfo);
        fn mt_set_room_bus(&mut self, track: u64, on: bool) -> bool;
        /// target 0 the session's layout, 1 binaural, 2 + k layout k.
        fn mt_export_bed(&mut self, path: &str, target: u32, film_order: bool) -> Result<String>;
        /// Spatialize to Surround on the open file (one undo step).
        fn spatialize_file(&mut self, layout: &str, spot: &SpotInfo, up: &UpmixParams) -> bool;
        /// Plays the selection as the result folded to stereo.
        fn spatialize_preview(&mut self, layout: &str, spot: &SpotInfo, up: &UpmixParams) -> bool;
        fn speaker_outputs(&self) -> Vec<i32>;
        fn speakers_out(&self) -> bool;
        fn set_speaker_outputs(&mut self, on: bool, outputs: &[i32]) -> bool;

        // --- Audiform 1 ---
        fn af1_find() -> Af1Found;
        fn af1_find_in(dir: &str) -> Af1Found;
        /// "prefs key\tvalue\tgroup" lines of this app's settings.
        fn af1_settings(dir: &str) -> Vec<String>;
        /// [plug-ins added, folders added].
        fn af1_import_plugins(dir: &str) -> Result<Vec<u32>>;

        // --- Themes (`data` is the app's data folder) ---
        fn theme_list(data: &str) -> Vec<ThemeEntry>;
        /// The theme's colours; the spectral display takes its spectrum.
        fn theme_apply(data: &str, name: &str) -> ThemeColors;
        /// Theme `name` whole, as upstream's theme file JSON (every field:
        /// the chrome's backdrop, glass, pictures, title, splash...); "" for
        /// no such theme.
        fn theme_json(data: &str, name: &str) -> String;
        /// A theme's hues: [main, second, base, saved 1 / own 0]; empty for none.
        fn theme_hues(data: &str, name: &str) -> Vec<f32>;
        /// Saves a theme's hues [main, second, base]; empty: its own again.
        fn theme_set_hues(data: &str, name: &str, hues: &[f32]) -> bool;
        fn theme_save_as(data: &str, name: &str, as_name: &str) -> Result<String>;
        fn theme_import(data: &str, path: &str) -> Result<String>;

        // --- Live themes (live.rs): day into night by the sun ---
        /// The sun's height (degrees) for the Live themes at `unix_secs`, the
        /// clock `offset_min` from UTC, in zone `zone` (IANA) or
        /// `windows_key` (Windows); AF2_LIVE_ELEVATION overrides it.
        fn theme_sun_elevation(unix_secs: f64, offset_min: f64, zone: &str, windows_key: &str) -> f64;
        /// The sky the themes are applied for: the sun's height, and the
        /// phase Mall Pastel '95 is held at ("day", "dusk", "night"...).
        fn theme_set_sky(elevation: f64, phase: &str);
        /// The sun's height theme `name`'s blend would be for (NaN when
        /// it shows as it is): apply again when it changes.
        fn theme_live_key(data: &str, name: &str, elevation: f64, phase: &str) -> f64;
        // --- p2-motion: the user's own place for the sun (upstream's live_place)
        /// Where the Live themes work the sun out for from now on: the
        /// user's coordinates (`on`), else the time zone's place.
        fn theme_set_place(on: bool, lat: f64, lon: f64);
        /// The time zone's place (the user's ignored), with a few words on
        /// where that is ("your time zone (Berlin)").
        fn theme_sun_place(offset_min: f64, zone: &str, windows_key: &str) -> SunPlace;
        /// Upstream's "Today there: sunrise 7:41, sunset 16:12." for the
        /// place at `lat`, `lon`.
        fn theme_sun_today(lat: f64, lon: f64, unix_secs: f64, offset_min: f64) -> String;
        // --- end p2-motion

        // --- Languages: upstream's translations (src/Translator) ---
        /// Sets the data folder and shows `code` ("" = the system's language).
        fn i18n_init(data: &str, code: &str);
        fn i18n_current() -> String;
        fn i18n_system() -> String;
        fn i18n_languages() -> Vec<LangEntry>;
        /// `english` translated; empty when there is no entry.
        fn i18n_tr(english: &str) -> String;

        // --- shell-guide: Getting Started (upstream's guide.rs in place)
        fn guide_sections() -> Vec<GuideSection>;
        fn guide_tour() -> Vec<GuideTopic>;
        // --- end shell-guide

        // --- shell: keyboard shortcuts (upstream keymap.rs; `data` is the data folder)
        fn keymap_commands() -> Vec<KeyCommand>;
        /// Every key Audition Style gives some command.
        fn keymap_audition_taken() -> Vec<String>;
        fn keymap_user_presets(data: &str) -> Vec<String>;
        fn keymap_read_preset(data: &str, name: &str) -> KeyPreset;
        fn keymap_write_preset(data: &str, name: &str, base: &str, binds: Vec<KeyBinds>) -> Result<()>;
        fn keymap_delete_preset(data: &str, name: &str);
        /// Qt's text for a key as upstream writes it ("" for none).
        fn keymap_upstream_text(qt: &str) -> String;
        // --- end shell

        // --- Theme start-up jingles and a theme file's own files (src/chrome) ---
        /// Frames `bytes` decode to as `ext` ("flac", "wav"...): 0 when they
        /// will not.
        fn jingle_frames(bytes: &[u8], ext: &str) -> u64;
        /// Plays a jingle once through the output at `gain_db` (a one-shot
        /// chime over whatever plays); true when it decoded and went to the
        /// engine.
        fn play_jingle(self: &mut Editor, bytes: &[u8], ext: &str, gain_db: f32) -> bool;
        /// Fades the jingle playing out over `secs`.
        fn fade_jingle(self: &mut Editor, secs: f32);
        /// A file theme `theme`'s file brings by name (its "assets", else
        /// beside it in `<data>/themes`); empty for none.
        fn theme_file_bytes(data: &str, theme: &str, name: &str) -> Vec<u8>;

        // --- MIDI ---
        fn synth_models() -> Vec<String>;
        fn drum_kits() -> Vec<String>;
        fn midi_note_name(pitch: u8) -> String;
        fn mt_add_midi_track(&mut self) -> u64;
        /// A new empty clip `bars` long at the bar at or before `t`
        /// (-1 when the track isn't a MIDI track).
        fn mt_add_midi_clip(&mut self, track: u64, t: f64, bars: u32) -> i64;
        fn mt_is_midi_clip(&self, clip: u64) -> bool;
        /// [start secs, end secs, own length in beats, start in session beats].
        fn mt_midi_span(&self, clip: u64) -> Vec<f64>;
        fn mt_midi_notes(&self, clip: u64) -> Vec<NoteInfo>;
        fn mt_midi_secs(&self, clip: u64, beats: f64) -> f64;
        fn mt_midi_beats(&self, clip: u64, secs: f64) -> f64;
        fn mt_add_note(&mut self, clip: u64, pitch: u8, start: f64, length: f64, velocity: u8) -> i64;
        fn mt_delete_notes(&mut self, clip: u64, idx: &[u32]) -> bool;
        /// A notes drag: begin, then drag (0 move, 1 end, 2 start) from
        /// where they were, then `mt_end_drag`.
        fn mt_begin_notes(&mut self, clip: u64) -> bool;
        fn mt_drag_notes(&mut self, idx: &[u32], what: u8, beats: f64, semitones: i32);
        fn mt_set_note_velocity(&mut self, clip: u64, idx: &[u32], velocity: u8);
        fn mt_set_note_pan(&mut self, clip: u64, idx: &[u32], pan: f32);
        fn mt_set_note_cents(&mut self, clip: u64, idx: &[u32], cents: f32);
        /// [beat, value 0..1, ...] of a controller's moves.
        fn mt_midi_controls(&self, clip: u64, controller: u8) -> Vec<f64>;
        fn mt_paint_control(&mut self, clip: u64, controller: u8, from: f64, at: f64, value: f32);
        fn mt_clear_controls(&mut self, clip: u64, controller: u8, a: f64, b: f64) -> bool;
        fn mt_is_drum_track(&self, track: u64) -> bool;
        fn gm_drum_name(key: u8) -> String;
        /// "number\tname" of the controllers offered as lanes.
        fn midi_controllers() -> Vec<String>;
        /// The MIDI inputs present now.
        fn midi_inputs() -> Vec<String>;
        /// A MIDI track's input: "" every input, "none", or an input's name.
        fn mt_midi_input(&self, track: u64) -> String;
        fn mt_set_midi_input(&mut self, track: u64, input: &str) -> bool;
        fn mt_audition_on(&mut self, track: u64, pitch: u8, velocity: u8, pan: f32);
        /// 255: every note.
        fn mt_audition_off(&mut self, pitch: u8);
        /// Copies the notes (all when none given) for Paste; how many.
        fn mt_copy_notes(&mut self, clip: u64, idx: &[u32]) -> u32;
        fn mt_paste_notes(&mut self, clip: u64, at: f64) -> Vec<u32>;
        /// 0 set velocity, 1 scale %, 2 randomize ±, 3 set pan, 4 randomize
        /// pan, 5 set cents, 6 randomize cents, 7 channel, 8 humanize beats.
        fn mt_note_tool(&mut self, clip: u64, idx: &[u32], tool: u8, amount: f64) -> bool;
        fn mt_quantize_notes(&mut self, clip: u64, idx: &[u32], grid: f64, strength: f64, swing: f64) -> bool;
        fn mt_notes_in_box(&self, clip: u64, a: f64, b: f64, lo: i32, hi: i32) -> Vec<u32>;
        /// [synth model, drum kit or -1].
        fn mt_instrument(&self, track: u64) -> Vec<i32>;
        fn mt_set_synth(&mut self, track: u64, model: u32) -> bool;
        fn mt_set_drum_kit(&mut self, track: u64, kit: i32) -> bool;
        fn mt_tempo(&self) -> TempoInfo;
        fn mt_set_tempo(&mut self, bpm: f64, top: u32, unit: u32) -> bool;
        fn mt_set_metronome(&mut self, on: bool) -> bool;
        fn synth_params() -> Vec<SynthParam>;
        fn drum_parts() -> Vec<String>;
        fn mt_synth_get(&self, track: u64, key: &str) -> String;
        /// Inside `mt_begin_live` .. `mt_end_drag`.
        fn mt_synth_set(&mut self, track: u64, key: &str, text: &str) -> bool;
        /// [level dB, tuning semitones].
        fn mt_drum_part(&self, track: u64, part: u32) -> Vec<f32>;
        fn mt_set_drum_part(&mut self, track: u64, part: u32, level_db: f32, tune: f32);
        /// The kit preset's short names and descriptions (AF2 Drums).
        fn drum_kit_shorts() -> Vec<String>;
        fn drum_kit_blurbs() -> Vec<String>;
        /// The kit drum part `part` comes from (-1: not a drum track).
        fn mt_drum_source(&self, track: u64, part: u32) -> i32;
        /// Part `part` from kit `kit`, one undo step ("Drum Pieces").
        fn mt_set_drum_source(&mut self, track: u64, part: u32, kit: u32) -> bool;
        /// Every piece from the kit at its own level and tuning, one undo
        /// step ("Drum Pieces"); false when nothing was set.
        fn mt_reset_drum_pieces(&mut self, track: u64) -> bool;
        /// The key drum part `part`'s pad plays (General MIDI; 0 for none).
        fn mt_drum_pad_key(&self, part: u32) -> u8;
        /// The keys `mt_audition_on` holds (sounding or not), in order.
        fn mt_audition_held(&self) -> Vec<u8>;
        /// The Instrument window's waveform: the synth's sound for a held
        /// A3 at sustain (two cycles of its lowest part), then the same
        /// with the filter wide open, each half the vector.
        fn mt_synth_preview(&self, track: u64) -> Vec<f32>;
        // --- p2-instr: the Instrument window's model row
        /// Each synth model's description, and the heading the model
        /// picker lists it under, in `synth_models` order.
        fn synth_model_blurbs() -> Vec<String>;
        fn synth_model_groups() -> Vec<String>;
        /// Whether the track's synth differs from its model as it comes.
        fn mt_synth_model_edited(&self, track: u64) -> bool;
        // --- end p2-instr
        fn mt_tempo_changes(&self) -> Vec<TempoChangeInfo>;
        fn mt_tempo_add_change(&mut self, bar: u32) -> i32;
        /// Change `i` (-1: the start).
        fn mt_tempo_set_change(&mut self, i: i32, bpm: f64, top: u32, unit: u32) -> bool;
        fn mt_tempo_move_change(&mut self, i: u32, bar: u32) -> bool;
        /// Glides in from bar `from` (-1: immediate).
        fn mt_tempo_set_ramp(&mut self, i: u32, from: i64) -> bool;
        fn mt_tempo_remove_change(&mut self, i: u32) -> bool;
        /// Where bar `bar` (from 0) starts, in seconds.
        fn mt_bar_secs(&self, bar: u32) -> f64;
        fn mt_beat_secs(&self, beats: f64) -> f64;
        fn mt_secs_beat(&self, secs: f64) -> f64;
        fn mt_import_midi(&mut self, path: &str) -> Result<u32>;
        fn mt_export_midi(&self, path: &str) -> Result<()>;

        // --- Recording ---
        /// Every source this computer offers (the default input first).
        fn rec_sources() -> Vec<RecSource>;
        /// The default source (by the Record button), as its saved form.
        fn rec_default_line(&self) -> String;
        fn rec_set_default(&mut self, line: &str) -> bool;
        /// Where take files are kept.
        fn rec_set_dir(&mut self, dir: &str);
        /// A track's own source ("" for the default), saved with the session.
        fn rec_track_line(&self, track: u64) -> String;
        fn rec_set_track_line(&mut self, track: u64, line: &str) -> bool;
        fn mt_set_armed(&mut self, track: u64, on: bool) -> bool;
        fn mt_armed(&self, track: u64) -> bool;
        /// Into the open file at the cursor (Waveform editor), or onto the
        /// armed tracks while the session plays (Multitrack).
        fn record_start(&mut self) -> Result<()>;
        /// Stops; the takes land. What to tell the user ("" for nothing).
        fn record_stop(&mut self) -> String;
        fn is_recording(&self) -> bool;
        fn recording_secs(&self) -> f64;
        fn recording_level(&self) -> f32;

        // --- Transport ---
        /// Plays `from..to` (to <= from: to the end), looping when asked.
        /// With a spectral selection only its sounds play (once they are
        /// rendered: `poll_jobs` then reports the start).
        fn play_range(&mut self, from: f64, to: f64, looping: bool);
        /// --- menus: Skip Selection (upstream PlayMode::Skip): plays from
        /// `from` to the end, jumping over `start..end` (starting inside
        /// it starts at its end).
        fn play_skip(&mut self, from: f64, start: f64, end: f64);
        fn stop(&mut self);
        fn is_playing(&self) -> bool;
        /// --- wave: what plays is a preview (an effect's, a generator's),
        /// not the file or the session.
        fn is_previewing(&self) -> bool;
        /// Seconds into the file.
        fn position(&self) -> f64;
        fn take_peaks(&self) -> Peaks;

        /// Call regularly from the UI (every timer tick): frees finished
        /// programs and returns why the device needs reopening, or "".
        fn tick(&mut self) -> String;

        /// A snapshot of the audio as it is now, for the spectral display
        /// to render on a worker thread (shares the samples, no copy).
        fn spectrum_job(&self) -> Box<SpectrumJob>;
    }

    // --- Spectral display ---
    extern "Rust" {
        type SpectrumJob;
        /// Frames `start..end` of every channel (up to 16) stacked, each
        /// `cols` x `rows_per_channel`, pixels 0xFFRRGGBB row by row.
        /// Safe to call from any thread.
        fn render(
            &self,
            start: u64,
            end: u64,
            cols: u32,
            rows_per_channel: u32,
            fft: u32,
            log_step: u8,
        ) -> Vec<u32>;
        fn job_channels(&self) -> u32;
        /// The frequency scale: Hz at height `pos` (0 bottom, 1 top), and back.
        fn spectral_freq_at(pos: f64, nyquist: f64, log_step: u8) -> f64;
        fn spectral_pos(hz: f64, nyquist: f64, log_step: u8) -> f64;
        /// The scale's marks for a band `px` tall, at least `gap` apart.
        fn spectral_ticks(nyquist: f64, log_step: u8, px: f32, gap: f32) -> Vec<SpecTick>;
    }

    // --- p2-spat: Spatialize to Surround's meters and Preview's listening
    // (upstream spatialize_ui.rs), the frequency scale's Hertz / Notes
    /// The meters' reading: per speaker its level (dB), and how far the
    /// stereo fold is from the original (dB). `ready` false before the
    /// first.
    #[derive(Default, Clone)]
    struct SpatReading {
        ready: bool,
        db: Vec<f32>,
        fold_db: f32,
    }
    extern "Rust" {
        type SpatMeters;
        fn spat_meters_new() -> Box<SpatMeters>;
        /// Each tick while the window is open: measures again (on a
        /// thread) once the settings have rested. True when a new reading
        /// came in.
        fn keep(self: &mut SpatMeters, ed: &Editor, layout: &str, spot: &SpotInfo, up: &UpmixParams) -> bool;
        fn reading(self: &SpatMeters) -> SpatReading;
        /// Settings not yet measured, or a measuring running.
        fn working(self: &SpatMeters) -> bool;
        /// Why the open file cannot be spatialized ("" when it can).
        fn spatialize_refusal(self: &Editor) -> String;
        /// Preview: a stretch heard as the source (0), the upmix on
        /// headphones (1) or the fold (2), from `at` seconds into it.
        fn spatialize_hear(self: &mut Editor, layout: &str, spot: &SpotInfo, up: &UpmixParams, hear: u8, at: f64) -> bool;
        /// The window closed: Preview's audio let go.
        fn spatialize_preview_clear();
        /// A stereo spot's left and right sides in the room: [lx, ly, rx, ry].
        fn spat_sides(spot: &SpotInfo) -> Vec<f32>;
        /// The frequency scale in note names instead of Hertz.
        fn spectral_notes() -> bool;
        fn spectral_set_notes(on: bool);
    }
    // --- end p2-spat

    // --- jobs: background tasks, supervised (src/widgets/TasksButton, quitting)

    /// A running background task, for the Tasks view.
    struct JobInfo {
        id: u64,
        label: String,
        /// 0..1, negative when not known (a busy bar).
        fraction: f32,
        /// The status line, with speed when known.
        status: String,
        /// Seconds left, negative when not known.
        eta: f64,
        /// Asked to stop, not yet stopped.
        cancelled: bool,
        /// Quitting waits for it rather than cancelling it.
        must_finish: bool,
    }

    extern "Rust" {
        /// The running tasks, oldest first.
        fn jobs_list() -> Vec<JobInfo>;
        /// Asks task `id` to stop (false when it is not running).
        fn job_cancel(id: u64) -> bool;
        /// Quitting: cancels what may be cancelled, waits up to `wait_ms`
        /// for everything to stop, stops the separation engine. True when
        /// nothing is left running.
        fn jobs_shutdown(wait_ms: u32) -> bool;
        /// At start: removes work files a run that ended badly left behind.
        fn jobs_sweep() -> u32;
        // --- step2-jobs
        /// For tests only: a task that runs `ms` milliseconds unless
        /// cancelled; gives its id.
        fn jobs_test_spawn(ms: u32) -> u64;
        // --- end step2-jobs
    }
    // --- end jobs

    // --- step2-open: files opened in the background (upstream's Job::Load)

    /// A file that finished reading (`load_poll`).
    struct LoadDone {
        /// The task that read it.
        id: u64,
        path: String,
        /// Opened (or open already): it is in front, as `load` leaves it.
        ok: bool,
        /// The task was cancelled: nothing opened.
        cancelled: bool,
        /// Decoding notes, as `FileSummary::notice`.
        notice: String,
        /// Why it could not be opened (the words `load` gives).
        error: String,
    }

    struct LoadPoll {
        done: Vec<LoadDone>,
        /// Stems of clips are ready now that they opened: offer tracks
        /// (`sep_add_tracks`).
        separated: bool,
    }

    extern "Rust" {
        /// Starts reading `path` in the background (a task in the Tasks
        /// view); `load_poll` opens it when ready. Returns the task, or 0
        /// when the file was open already (it came to the front). A file
        /// being read already gives that task again.
        fn load_async(self: &mut Editor, path: &str) -> u64;
        /// Opens what finished reading, as `load` would. Call every tick.
        fn load_poll(self: &mut Editor) -> LoadPoll;
        /// The names of the files being read, oldest first.
        fn loading_names(self: &Editor) -> Vec<String>;
    }
    // --- end step2-open

    // --- Input monitoring and pre-render (the track headers) ---

    /// A track's Monitor Input and Pre-render states.
    #[derive(Default)]
    struct TrackLive {
        monitor: bool,
        armed: bool,
        prerender: bool,
        /// 0 off, 1 rendered (the render plays), 2 rendering, 3 waiting.
        status: u8,
        /// 0..1 while rendering, else -1.
        progress: f32,
    }

    /// What a tick of the live states brought.
    #[derive(Default)]
    struct LivePoll {
        /// A header's monitor or pre-render state shows differently.
        changed: bool,
        /// The session changed (the feedback guard turned monitoring off).
        session_changed: bool,
        /// What to tell the user ("" for nothing).
        message: String,
    }

    extern "Rust" {
        fn mt_track_live(self: &Editor, track: u64) -> TrackLive;
        /// Monitor Input on or off (`all`: every audio track), one undo step.
        fn mt_set_monitor(self: &mut Editor, track: u64, on: bool, all: bool) -> bool;
        /// Pre-render on or off, one undo step ("Pre-render").
        fn mt_set_prerender(self: &mut Editor, track: u64, on: bool) -> bool;
        /// Where renders are cached.
        fn mt_set_prerender_dir(self: &mut Editor, dir: &str);
        /// Every tick: the inputs to monitor, the feedback guard, renders.
        fn mt_poll_live(self: &mut Editor) -> LivePoll;
    }

    // --- multi: the Multitrack's 2.4-2.5.2 additions (multi3.rs, record.rs)
    /// A take's stretch on a track while recording, in timeline seconds.
    struct LiveTake {
        track: u64,
        take: u32,
        start: f64,
        end: f64,
    }

    extern "Rust" {
        /// Clip drags with the snapping choices (`objects`: clips, markers
        /// and the playhead; `step` > 0: ruler marks); `layer` the band
        /// under the pointer on an unfolded track (-1 elsewhere).
        fn mt_drag_move_snap(self: &mut Editor, t: f64, row: i32, layer: i32, tol: f64, step: f64, objects: bool);
        fn mt_drag_trim_snap(self: &mut Editor, t: f64, tol: f64, step: f64, objects: bool);
        /// The Move tool's box selection.
        fn mt_select_clips(self: &mut Editor, ids: &[u64]);
        /// Double-click on a handle: 0 fade in, 1 fade out, 2 gain.
        fn mt_reset_handle(self: &mut Editor, clip: u64, which: u8) -> bool;
        fn mt_layer_count(self: &Editor, track: u64) -> u32;
        fn mt_unfolded(self: &Editor, track: u64) -> bool;
        fn mt_toggle_layers(self: &mut Editor, track: u64) -> bool;
        /// While recording onto tracks: the takes so far, per track.
        fn mt_live_takes(self: &Editor) -> Vec<LiveTake>;
        fn mt_live_peaks(self: &Editor, take: u32, t0: f64, per_col: f64, columns: u32) -> Vec<f32>;
        /// What the last R punch while recording had to tell ("" nothing).
        fn rec_take_message(self: &mut Editor) -> String;
    }
    // --- end multi

    // --- mixwin: the Inspector and the Piano Roll (mixwin.rs)
    /// A row of the Piano Roll's Drums view.
    struct DrumRowInfo {
        key: u8,
        label: String,
        /// Its drum group (rows of one group sit together).
        group: u8,
    }

    /// How the Piano Roll may show a clip.
    #[derive(Default)]
    struct RollInfo {
        /// Keys or Drums, as picked (a drum track, or a plug-in or SoundFont).
        can_switch: bool,
        /// Its notes are drum hits (opens in the Drums view).
        drum_track: bool,
        /// A plug-in instrument plays it (a key map can be picked).
        plugin: bool,
        /// 0 General MIDI, 1 Addictive Drums 2's map.
        key_map: u8,
    }

    /// One of the Piano Roll's snap values (code 255: a line in the menu).
    struct SnapItem {
        code: u8,
        label: String,
        hint: String,
    }

    /// A MIDI track's SoundFont.
    #[derive(Default)]
    struct SoundFontInfo {
        on: bool,
        path: String,
        bank: u16,
        program: u8,
        preset_name: String,
        gain_db: f32,
        /// Why it can't be read ("" when it can).
        error: String,
    }

    struct SoundFontPreset {
        bank: u16,
        program: u8,
        name: String,
    }

    extern "Rust" {
        fn mt_roll_info(self: &Editor, clip: u64) -> RollInfo;
        /// Bottom row first, by the track's key map.
        fn mt_drum_rows(self: &Editor, clip: u64, hide_unused: bool) -> Vec<DrumRowInfo>;
        /// The 128 keys' names on the clip's track (drums by the key map).
        fn mt_drum_labels(self: &Editor, clip: u64) -> Vec<String>;
        /// A notes drag in the Drums view (inside `mt_begin_notes`).
        fn mt_drag_note_rows(self: &mut Editor, clip: u64, idx: &[u32], beats: f64, rows: i32, hide_unused: bool);
        fn mt_drum_notes_in_box(self: &Editor, clip: u64, a: f64, b: f64, p0: i32, p1: i32, hide_unused: bool) -> Vec<u32>;
        /// One undo step ("Key Map").
        fn mt_set_key_map(self: &mut Editor, clip: u64, map: u8) -> bool;
        /// -1 no plug-in instrument, else whether it shows as drum rows.
        fn mt_drum_roll(self: &Editor, track: u64) -> i8;
        fn mt_flip_drum_roll(self: &mut Editor, track: u64) -> bool;
        /// A plug-in instrument's own window; false when it has none here.
        fn mt_open_instrument_window(self: &mut Editor, track: u64, title: &str) -> bool;
        fn piano_key_maps() -> Vec<String>;
        fn piano_snap_items() -> Vec<SnapItem>;
        fn piano_snap_short(snap: u8, main_on: bool) -> String;
        fn piano_snap_default() -> u8;
        fn piano_snap_cycled(snap: u8, back: bool) -> u8;
        fn piano_snap_place(
            snap: u8,
            b: f64,
            zoom: f32,
            beat: f64,
            bar: f64,
            main_on: bool,
            edges: &[f64],
            down: bool,
            free: bool,
        ) -> f64;
        fn piano_snap_drawn_step(snap: u8, zoom: f32, beat: f64, bar: f64, main_on: bool) -> f64;
        fn piano_tune_pos(cents: f32) -> f32;
        fn piano_tune_dragged(u: f32, from: f32, dy_up: f32, shift: bool, ctrl: bool, alt: bool) -> f32;
        fn piano_tune_text(cents: f32) -> String;
        /// The buses a track can feed (not itself, nor through a loop).
        fn mt_route_buses(self: &Editor, track: u64) -> Vec<u64>;
        /// Spatialize to Surround: upstream's start, and a layout's parts
        /// ([channels, heights, a centre, an LFE]).
        fn spatialize_start() -> SpotInfo;
        fn spatialize_upmix_start() -> UpmixParams;
        fn space_layout_parts(label: &str) -> Vec<u32>;
        fn mt_soundfont(self: &Editor, track: u64) -> SoundFontInfo;
        fn mt_soundfont_presets(self: &Editor, track: u64) -> Vec<SoundFontPreset>;
        /// One undo step; the error, or "".
        fn mt_set_soundfont(self: &mut Editor, track: u64, path: &str) -> String;
        fn mt_set_soundfont_preset(self: &mut Editor, track: u64, bank: u16, program: u8, name: &str) -> bool;
        /// Inside `mt_begin_live` .. `mt_end_drag`.
        fn mt_set_soundfont_gain(self: &mut Editor, track: u64, db: f32);
    }
    // --- end mixwin

    // --- sessions: backups, archives, session clips, the .otio copy, New
    // Multitrack Session (session_files.rs; src/sessions/)
    /// A backup of the session in front, as Restore From Backup lists it.
    struct BackupInfo {
        path: String,
        /// When it was saved over (UTC, "YYYY-MM-DD HH:MM:SS").
        stamp: String,
        size: String,
        /// A one-file session's backup (its session part only).
        pack: bool,
    }

    /// Export Session Audio's choices (upstream archive.rs Options and
    /// AudioOptions).
    #[derive(Default)]
    struct ArchiveChoices {
        trim: bool,
        handles: f64,
        drop_hidden: bool,
        exact_float: bool,
        commit: bool,
        keep_originals: bool,
        bounce_buses: bool,
        include_files: bool,
        media: bool,
        dry: bool,
        wet: bool,
        float_wav: bool,
        archive: bool,
    }

    /// What Export Session Audio counts in the session in front.
    struct ArchiveCounts {
        files: u32,
        tracks: u32,
        renders: u32,
        has_buses: bool,
        /// The archive's file name (without .audarc).
        name: String,
    }

    /// A background export's progress; `finished` once, when it ends.
    #[derive(Default)]
    struct JobState {
        running: bool,
        fraction: f32,
        finished: bool,
        ok: bool,
        cancelled: bool,
        message: String,
        label: String,
    }

    // --- p2-sess: the Inspector's File Info
    /// A file's tags (label, value in turn) and the markers found in it.
    #[derive(Default)]
    struct FileInfoRows {
        rows: Vec<String>,
        cues: u32,
        ranges: u32,
        chapters: u32,
    }
    // --- end p2-sess

    /// What the .otio copy left out or moved.
    struct OtioCounts {
        tracks_left_out: u32,
        clips_without_files: u32,
        clips_on_extra_tracks: u32,
    }

    /// Session clips' renders taken in.
    #[derive(Default)]
    struct LinkedPoll {
        /// Renders still running.
        busy: bool,
        /// The session changed (a clip placed or updated).
        changed: bool,
        toasts: Vec<String>,
        errors: Vec<String>,
    }

    extern "Rust" {
        /// Warnings the last save left (then cleared).
        fn sess_take_notes(self: &mut Editor) -> Vec<String>;
        fn sess_backups(self: &Editor) -> Vec<BackupInfo>;
        /// Opens a backup as a new unsaved session; `notice` is its time.
        fn sess_restore_backup(self: &mut Editor, backup: &str) -> Result<SessionSummary>;
        fn sess_archive_choices(self: &Editor) -> ArchiveChoices;
        fn sess_set_archive_choices(self: &mut Editor, c: &ArchiveChoices);
        fn sess_archive_counts(self: &Editor) -> ArchiveCounts;
        fn sess_export_audio_start(self: &mut Editor, c: &ArchiveChoices, folder: &str) -> Result<()>;
        fn sess_archive_start(self: &mut Editor, c: &ArchiveChoices, out: &str) -> Result<()>;
        /// 0: the export of the session's audio, 1: an archive.
        fn sess_job_poll(self: &mut Editor, kind: u8) -> JobState;
        fn sess_job_cancel(self: &mut Editor, kind: u8);
        /// An .audarc unpacked: the session file to open.
        fn sess_archive_unpack(self: &Editor, path: &str) -> Result<String>;
        fn sess_export_otio(self: &mut Editor, path: &str, markers: bool) -> Result<OtioCounts>;
        /// --- menus: File > Export > Multitrack Session (.sesx) (upstream
        /// export::export_sesx): what was left out, or "".
        fn sess_export_sesx(self: &mut Editor, path: &str) -> Result<String>;
        fn sess_is_session_file(self: &Editor, path: &str) -> bool;
        /// A session's mix as a clip on `track` (0: a new track) at `at`.
        fn sess_linked_insert(self: &mut Editor, path: &str, track: u64, at: f64) -> Result<String>;
        fn sess_clip_session(self: &Editor, clip: u64) -> String;
        fn sess_linked_render_again(self: &mut Editor, clip: u64) -> Result<String>;
        fn sess_linked_check(self: &mut Editor) -> Vec<String>;
        fn sess_linked_poll(self: &mut Editor) -> LinkedPoll;
        fn sess_sample_rates(self: &Editor) -> Vec<u32>;
        fn sess_mix_layouts(self: &Editor) -> Vec<String>;
        fn sess_templates(self: &Editor) -> Vec<String>;
        // --- p2-tmpl: File > Save as Session Template
        /// `<data>/templates`, made if missing.
        fn sess_templates_dir(self: &Editor) -> String;
        /// The session written as a template at `path`; the toast.
        fn sess_save_template(self: &mut Editor, path: &str) -> Result<String>;
        // --- end p2-tmpl
        // --- p2-sess: a set-aside session dragged out of the Files panel
        /// Set-aside session `i` (as mt_session_title counts) as a session
        /// clip on `track` (0: a new track) at `at`; the toast.
        fn sess_linked_insert_parked(self: &mut Editor, i: u32, track: u64, at: f64) -> Result<String>;
        /// Where a drop at `t` lands: snapped (edges when `objects`, ruler
        /// marks `step` apart, within `tol`), then onto the session start.
        fn mt_drop_time(self: &Editor, t: f64, tol: f64, step: f64, objects: bool, px_per_sec: f64) -> f64;
        /// The tags and markers found in the file at `path` (Inspector).
        fn file_info(path: &str, rate: u32) -> FileInfoRows;
        // --- end p2-sess
        fn sess_folder_name(self: &Editor, name: &str) -> String;
        /// Makes the session; the file to save it to (in its new folder).
        fn sess_new_session(
            self: &mut Editor,
            name: &str,
            folder: &str,
            from_template: &str,
            rate: u32,
            bits: u16,
            mix: &str,
            ext: &str,
        ) -> Result<String>;
    }
    // --- end sessions
    // --- media: the Video panel and video row, the Visualizer (upstream video.rs, visualizer.rs)
    /// The session's video track.
    #[derive(Default)]
    struct MtVideo {
        present: bool,
        path: String,
        start: f64,
        shown: bool,
    }
    /// What the Video panel shows now.
    #[derive(Default)]
    struct VideoNow {
        /// There is something to show (a session video, a video file open).
        active: bool,
        path: String,
        /// The time in the video (negative: before it starts).
        time: f64,
        /// Bumped with each new frame.
        version: u64,
        error: String,
        has_frame: bool,
        width: u32,
        height: u32,
        frame_time: f64,
        /// The full-size picture, once known.
        info_known: bool,
        info_width: u32,
        info_height: u32,
        fps: f64,
    }
    struct VideoThumbs {
        step: f64,
        count: u32,
        done: bool,
        error: String,
    }
    #[derive(Default)]
    struct VideoThumb {
        time: f64,
        width: u32,
        height: u32,
    }
    struct VizChoice {
        id: String,
        name: String,
    }
    struct VizPrefsInfo {
        look: String,
        scheme: String,
        sens: f32,
        fps: u32,
        auto_change: bool,
    }
    /// The theme's colours, 0xRRGGBB.
    struct VizColors {
        accent: u32,
        accent_alt: u32,
        wave_background: u32,
    }
    extern "Rust" {
        type Video;
        type Viz;
        fn video_new() -> Box<Video>;
        fn video_is_path(path: &str) -> bool;
        fn video_scales() -> Vec<String>;
        fn scale(self: &Video) -> u8;
        fn set_scale(self: &mut Video, i: u8);
        /// Each tick: what the panel shows at playhead `position`.
        fn follow(self: &mut Video, ed: &Editor, position: f64, playing: bool) -> VideoNow;
        /// The frame `follow` last saw, RGBA.
        fn frame_into(self: &Video, out: &mut [u8]) -> bool;
        fn thumbs(self: &mut Video, path: &str) -> VideoThumbs;
        fn thumb(self: &Video, i: u32) -> VideoThumb;
        fn thumb_into(self: &Video, i: u32, out: &mut [u8]) -> bool;
        fn mt_video(self: &Editor) -> MtVideo;
        /// Inside `mt_begin_live` .. `mt_end_drag("Move Video")`.
        fn mt_set_video_start(self: &mut Editor, start: f64);
        fn mt_remove_video(self: &mut Editor) -> bool;
        fn mt_show_video(self: &mut Editor, on: bool) -> bool;

        fn viz_new() -> Box<Viz>;
        fn viz_looks() -> Vec<VizChoice>;
        fn viz_schemes() -> Vec<VizChoice>;
        fn viz_rates() -> Vec<u32>;
        fn prefs(self: &Viz) -> VizPrefsInfo;
        fn set_look(self: &mut Viz, id: &str);
        fn set_scheme(self: &mut Viz, id: &str);
        fn set_sens(self: &mut Viz, sens: f32);
        fn set_fps(self: &mut Viz, fps: u32);
        fn set_auto(self: &mut Viz, on: bool);
        fn grabbable(self: &Viz) -> bool;
        fn due(self: &Viz) -> bool;
        fn next_in_ms(self: &Viz) -> u32;
        fn area(self: &Viz, colors: &VizColors) -> u32;
        /// The next picture for an area `w` x `h` points; false: too small.
        fn step(
            self: &mut Viz,
            ed: &Editor,
            w: f32,
            h: f32,
            scale: f32,
            px: f32,
            py: f32,
            pointer: bool,
            held: bool,
            colors: &VizColors,
        ) -> bool;
        fn width(self: &Viz) -> u32;
        fn height(self: &Viz) -> u32;
        fn rgb_into(self: &Viz, out: &mut [u8]) -> bool;
    }
    // --- end media

    // --- drop-ghost: files dragged over the Multitrack, shown where they
    // will land (src/multitrack/MultitrackView; drop_layout.rs, drag_peek.rs)
    /// What is known so far of a file being dragged.
    struct DragPeek {
        /// `seconds` is its length (from the header, exact once decoded).
        known: bool,
        seconds: f64,
        /// Not a file that can be read.
        failed: bool,
        /// Nothing more is coming.
        done: bool,
        has_peaks: bool,
    }

    /// The audio files and sessions among dropped paths.
    struct DropFiles {
        audio: Vec<String>,
        sessions: Vec<String>,
    }

    /// Where a dropped file lands: on track row `track`, or (`track` -1)
    /// on the `new_track`-th new track below the last, at `start`.
    struct DropPlace {
        track: i32,
        new_track: i32,
        start: f64,
    }

    /// Where dropped session files go, and the track row the audio
    /// starts on (-1: new tracks after the sessions' own).
    struct DropSplit {
        sessions: Vec<DropPlace>,
        audio_track: i32,
    }

    extern "Rust" {
        /// The files being dragged: read in the background (length, then
        /// a picture of the sound); any other still being read stops.
        fn drag_peek_want(paths: &[String]);
        fn drag_peek_get(path: &str) -> DragPeek;
        /// (min, max) pairs over the whole file, NaN where not read yet.
        fn drag_peek_peaks(path: &str) -> Vec<f32>;
        /// Bumps whenever anything read changes.
        fn drag_peek_version() -> u64;
        fn drag_peek_reads() -> u64;
        /// Audio or a session, by its extension.
        fn drop_takes(path: &str) -> bool;
        /// Loose files in natural order (and folders searched when
        /// `folders`), as upstream's expand_paths.
        fn drop_expand(paths: &[String], folders: bool) -> DropFiles;
        /// Upstream's layout_drop over the session's tracks; `target` a
        /// track row (-1 or past the last: none).
        fn mt_layout_drop(self: &Editor, lengths: &[f64], target: i32, at: f64, alt: bool) -> Vec<DropPlace>;
        /// Places open files as mt_layout_drop lays them out, new tracks
        /// made as needed, as one undo step.
        fn mt_place_docs(self: &mut Editor, docs: &[u32], target: i32, at: f64, alt: bool) -> bool;
        /// Upstream's split_drop over the session's tracks: session files
        /// first, one per track, then the audio from the lane after them.
        fn mt_split_drop(self: &Editor, sessions: u32, target: i32) -> DropSplit;
        /// An open file's sound in `buckets` (min, max) pairs.
        fn mt_doc_peek(self: &Editor, doc: u32, buckets: u32) -> Vec<f32>;
        /// The open file read from `path`, or -1.
        fn doc_index_for_path(self: &Editor, path: &str) -> i32;
    }
    // --- end drop-ghost
}

use ffi::{FileSummary, Peaks, SaveReport};

/// What the engine was last given, so it is only sent again on a change.
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
enum ProgramKey {
    /// The document's audio, with these channels on.
    File { doc: u64, version: u64, on: u64, fx: u64 },
    /// The spectral selection's sounds alone.
    Audition { doc: u64, version: u64, sel: u64, on: u64, fft: usize },
    /// The Multitrack's session (a fingerprint of what the mix plays).
    Mix(u64),
    /// Nothing open: silence.
    Empty,
}

pub struct Editor {
    engine: Option<Engine>,
    /// Stop was sent and nothing has played since. The engine's own
    /// "playing" flag clears only when the audio thread takes the Stop, so
    /// until then it still says playing: code that stops and then moves the
    /// cursor ("restart from there while playing") would start it again.
    stop_sent: bool,
    /// The file's length when it started playing in the Waveform editor:
    /// an edit while playing moves the stop at its end (upstream's
    /// follow_end).
    wave_play_end: Option<f64>,
    engine_error: String,
    docs: Vec<Doc>,
    current: Option<usize>,
    clipboard: Option<AudioBuffer>,
    /// --- menus: the five clipboards (the current one lives in `clipboard`).
    clip_slots: [Option<AudioBuffer>; 5],
    clip_slot: usize,
    /// The next "Untitled n".
    untitled: usize,
    /// Last program sent (None: something else is playing, a preview).
    program: Option<ProgramKey>,
    spec: SpecState,
    /// The Multitrack is in front (else the Waveform editor).
    multitrack: bool,
    multi: multi::Multi,
    file_racks: racks::FileRacks,
    export_job: Option<export::ExportJob>,
    recording: record::Recording,
    separation: stems::Separation,
    /// The devices Preferences asked for (defaults: the system's).
    device_choice: af2_engine::DeviceChoice,
    autosave: prefs::Autosave,
    analysis: analysis::Analysis,
    /// The track and instrument the engine's audition plays (built once).
    audition_key: Option<String>,
    noise_prints: repair::NoisePrints,
    media_prefs: media::MediaPrefs,
    /// Notes copied in the Piano Roll.
    note_clipboard: Vec<af2_core::midi::MidiNote>,
    midi_in: midi_in::MidiIn,
    // --- step2-open: files being opened in the background
    loads: load::Loads,
    // --- end step2-open
}

fn new_editor() -> Box<Editor> {
    af2_appcore::fx::register();
    let (engine, engine_error) = match prefs::open_engine_with_fallback(&af2_engine::DeviceChoice::default()) {
        Ok(e) => (Some(e), String::new()),
        Err(e) => (None, e),
    };
    Box::new(Editor {
        engine,
        engine_error,
        stop_sent: false,
        wave_play_end: None,
        docs: Vec::new(),
        current: None,
        clipboard: None,
        clip_slots: Default::default(),
        clip_slot: 0,
        untitled: 1,
        program: None,
        spec: SpecState::default(),
        multitrack: false,
        multi: multi::Multi::default(),
        file_racks: racks::FileRacks::default(),
        export_job: None,
        recording: record::Recording::default(),
        separation: stems::Separation::default(),
        device_choice: af2_engine::DeviceChoice::default(),
        autosave: prefs::Autosave::default(),
        analysis: analysis::Analysis::default(),
        audition_key: None,
        noise_prints: repair::NoisePrints::default(),
        media_prefs: media::MediaPrefs::default(),
        note_clipboard: Vec::new(),
        midi_in: midi_in::MidiIn::default(),
        loads: load::Loads::default(), // --- step2-open
    })
}

impl Editor {
    pub(crate) fn doc(&self) -> Option<&Doc> {
        self.docs.get(self.current?)
    }

    pub(crate) fn doc_mut(&mut self) -> Option<&mut Doc> {
        self.docs.get_mut(self.current?)
    }

    // --- Output device ---------------------------------------------------

    fn has_engine(&self) -> bool {
        self.engine.is_some()
    }

    fn engine_error(&self) -> String {
        self.engine_error.clone()
    }

    fn device_name(&self) -> String {
        self.engine.as_ref().map(|e| e.device.clone()).unwrap_or_default()
    }

    fn device_rate(&self) -> u32 {
        self.engine.as_ref().map_or(0, |e| e.rate)
    }

    fn reopen(&mut self) -> bool {
        // Drop the old stream before opening the device again.
        self.engine = None;
        match self.open_engine() {
            Ok(e) => {
                self.engine = Some(e);
                self.engine_error.clear();
                self.program = None;
                self.refresh_program();
                true
            }
            Err(err) => {
                self.engine_error = err;
                false
            }
        }
    }

    // --- The program -------------------------------------------------------

    /// What the engine should be playing now. With a spectral selection
    /// that is its sounds alone, rendered in the background: until the
    /// render is there, None (keep what is playing).
    pub(crate) fn wanted_program(&self) -> ProgramKey {
        if self.multitrack {
            return self.mix_key();
        }
        let Some(d) = self.doc() else {
            return ProgramKey::Empty;
        };
        let on = d.chans.on_mask();
        if d.spec_sel.is_empty() {
            ProgramKey::File {
                doc: d.id,
                version: d.version(),
                on,
                fx: self.file_fx_key(),
            }
        } else {
            ProgramKey::Audition {
                doc: d.id,
                version: d.version(),
                sel: d.spec_sel.version,
                on,
                fft: self.spec.fft(),
            }
        }
    }

    /// Sends the engine the program the editor's state calls for, when it
    /// changed. Returns false while an audition is still rendering.
    pub(crate) fn refresh_program(&mut self) -> bool {
        let want = self.wanted_program();
        if self.program == Some(want) {
            return true;
        }
        if let ProgramKey::Mix(_) = want {
            let p = self.mix_program();
            if let Some(e) = &mut self.engine {
                e.set_program(p);
            }
            self.program = Some(want);
            return true;
        }
        let program = match want {
            ProgramKey::Empty | ProgramKey::Mix(_) => Arc::new(AudioBuffer::new(48_000, 2, 0)),
            ProgramKey::File { fx, .. } => {
                let buf = self.doc().map(|d| d.audible()).unwrap();
                if fx != 0 {
                    // Through the file's rack, live.
                    if let Some(p) = self.file_rack_program(buf.clone()) {
                        if let Some(e) = &mut self.engine {
                            e.set_program(p);
                        }
                        self.program = Some(want);
                        return true;
                    }
                }
                buf
            }
            ProgramKey::Audition { .. } => match self.spec.audition_for(want) {
                Some(b) => b,
                None => {
                    self.start_audition(want);
                    return false;
                }
            },
        };
        if let Some(e) = &mut self.engine {
            e.set_program(af2_engine::buffer_program(program));
        }
        self.program = Some(want);
        true
    }

    /// After an edit of the file. Playing carries on, as upstream's: the
    /// engine takes the new audio where it is, and a stop (or a loop of
    /// the whole file) at the old end moves to the new one. A recording,
    /// a preview or an audition still rendering stops, as before.
    pub(crate) fn edited(&mut self, changed: bool) -> bool {
        if changed {
            let keep = !self.multitrack
                && self.is_playing()
                && !self.is_recording()
                && !self.is_previewing()
                && self.spec.pending_play.is_none();
            if !keep {
                self.stop();
                self.refresh_program();
            } else if !self.refresh_program() {
                self.stop();
            } else {
                let len = self.duration();
                if let (Some(old), Some(e)) = (self.wave_play_end.replace(len), &mut self.engine) {
                    e.follow_end(old, len, true);
                }
            }
        }
        changed
    }

    /// Something other than the file plays (a generator preview): the
    /// next play sends the file again.
    pub(crate) fn play_buffer(&mut self, buf: AudioBuffer) {
        self.stop_sent = false;
        let len = buf.duration_secs();
        if let Some(e) = &mut self.engine {
            e.set_program(af2_engine::buffer_program(Arc::new(buf)));
            e.play(0.0, None, false, len);
        }
        self.program = None;
        self.spec.pending_play = None;
    }

    // --- Open documents ----------------------------------------------------

    fn load(&mut self, path: &str) -> Result<FileSummary, String> {
        let p = PathBuf::from(path);
        if let Some(i) = self.docs.iter().position(|d| d.path.as_deref() == Some(&p)) {
            self.switch_to(i);
            let d = &self.docs[i];
            return Ok(summary(d, String::new(), true));
        }
        // --- step2-open: the document made as a background load makes it
        let opened = af2_io::open_file(&p)?;
        Ok(self.open_decoded(p, opened))
        // --- end step2-open
    }

    fn new_document(&mut self, rate: u32, channels: u32) {
        let mut d = Doc::new(None, AudioBuffer::new(rate.max(1), channels.clamp(1, 64) as usize, 0));
        d.name = format!("Untitled {}", self.untitled);
        self.untitled += 1;
        self.docs.push(d);
        self.switch_to(self.docs.len() - 1);
    }

    /// Brings document `i` to the front: playback stops and the engine
    /// gets its audio.
    fn switch_to(&mut self, i: usize) {
        if self.current != Some(i) {
            self.stop();
        }
        self.current = Some(i);
        self.refresh_program();
    }

    fn doc_count(&self) -> u32 {
        self.docs.len() as u32
    }

    fn current_doc(&self) -> i32 {
        self.current.map_or(-1, |i| i as i32)
    }

    fn set_current_doc(&mut self, index: u32) -> bool {
        let i = index as usize;
        if i >= self.docs.len() {
            return false;
        }
        self.switch_to(i);
        true
    }

    fn close_doc(&mut self, index: u32) -> bool {
        let i = index as usize;
        if i >= self.docs.len() {
            return false;
        }
        if self.current == Some(i) && !self.multitrack {
            self.stop();
        }
        let id = self.docs[i].id;
        self.docs.remove(i);
        // Clips of a file closed go silent (missing) in the session.
        self.multi.media_docs.retain(|_, d| *d != id);
        self.spec.forget(id);
        self.current = match self.current {
            _ if self.docs.is_empty() => None,
            Some(c) if c > i => Some(c - 1),
            Some(c) if c == i => Some(i.min(self.docs.len() - 1)),
            c => c,
        };
        self.refresh_program();
        true
    }

    fn doc_name(&self, index: u32) -> String {
        self.docs.get(index as usize).map(|d| d.name.clone()).unwrap_or_default()
    }

    fn doc_path(&self, index: u32) -> String {
        self.docs
            .get(index as usize)
            .and_then(|d| d.path.as_ref())
            .map(|p| p.to_string_lossy().into_owned())
            .unwrap_or_default()
    }

    fn doc_dirty(&self, index: u32) -> bool {
        self.docs.get(index as usize).is_some_and(|d| d.dirty)
    }

    fn doc_duration(&self, index: u32) -> f64 {
        self.docs
            .get(index as usize)
            .map_or(0.0, |d| d.frames() as f64 / f64::from(d.rate().max(1)))
    }

    fn doc_id(&self, index: u32) -> i64 {
        self.docs.get(index as usize).map_or(-1, |d| d.id as i64)
    }

    // --- The document in front -----------------------------------------------

    fn save_as(&mut self, path: &str, bits: u32) -> Result<SaveReport, String> {
        use af2_io::export::{self, Container, Options, SampleFormat};
        let doc = self.doc_mut().ok_or("No file is open.")?;
        let p = Path::new(path);
        let container = Container::from_path(p)
            .ok_or("Save as .wav, .flac or .mp3 (other formats are read-only).")?;
        let format = match bits {
            16 => SampleFormat::I16,
            32 => SampleFormat::F32,
            _ => SampleFormat::I24,
        };
        let opts = Options {
            container,
            format,
            ..Options::default()
        };
        let meta = extras::file_meta(doc);
        let rep = export::export_buffer(p, doc.buf(), &opts, &meta)?;
        doc.mark_saved(p.to_path_buf());
        Ok(SaveReport {
            bytes: rep.bytes,
            clipped: rep.clipped,
            peak_db: rep.peak_db,
        })
    }

    fn is_loaded(&self) -> bool {
        self.doc().is_some()
    }

    fn name(&self) -> String {
        self.doc().map(|d| d.name.clone()).unwrap_or_default()
    }

    fn path(&self) -> String {
        self.doc()
            .and_then(|d| d.path.as_ref())
            .map(|p| p.to_string_lossy().into_owned())
            .unwrap_or_default()
    }

    fn is_dirty(&self) -> bool {
        self.doc().is_some_and(|d| d.dirty)
    }

    fn version(&self) -> u64 {
        self.doc().map_or(0, |d| d.version())
    }

    fn duration(&self) -> f64 {
        self.doc().map_or(0.0, |d| d.duration())
    }

    fn channels(&self) -> u32 {
        self.doc().map_or(0, |d| d.channels() as u32)
    }

    fn frames(&self) -> u64 {
        self.doc().map_or(0, |d| d.frames() as u64)
    }

    fn rate(&self) -> u32 {
        self.doc().map_or(0, |d| d.rate())
    }

    fn overview(&self, channel: u32, start: f64, per_column: f64, columns: u32) -> Vec<f32> {
        let Some(d) = self.doc() else {
            return Vec::new();
        };
        overview(d, channel as usize, start, per_column, columns as usize)
    }

    fn samples(&self, channel: u32, start: u64, count: u32) -> Vec<f32> {
        let Some(data) = self.doc().and_then(|d| d.buf().channels.get(channel as usize)) else {
            return Vec::new();
        };
        let a = (start as usize).min(data.len());
        let b = a.saturating_add(count as usize).min(data.len());
        data[a..b].to_vec()
    }

    // --- Cursor and selection ---------------------------------------------

    fn cursor(&self) -> f64 {
        self.doc().map_or(0.0, |d| d.cursor())
    }

    fn set_cursor(&mut self, t: f64) {
        if let Some(d) = self.doc_mut() {
            d.set_cursor(t);
        }
    }

    fn has_selection(&self) -> bool {
        self.doc().is_some_and(|d| d.selection().is_some())
    }

    fn selection_start(&self) -> f64 {
        self.doc().and_then(|d| d.selection()).map_or(0.0, |s| s.0)
    }

    fn selection_end(&self) -> f64 {
        self.doc().and_then(|d| d.selection()).map_or(0.0, |s| s.1)
    }

    fn set_selection(&mut self, a: f64, b: f64) {
        if let Some(d) = self.doc_mut() {
            d.set_selection(a, b);
        }
    }

    fn clear_selection(&mut self) {
        if let Some(d) = self.doc_mut() {
            d.clear_selection();
        }
    }

    fn select_all(&mut self) {
        if let Some(d) = self.doc_mut() {
            d.select_all();
        }
    }

    // --- Edits -------------------------------------------------------------

    fn copy(&mut self) -> bool {
        match self.doc() {
            Some(d) if d.selection().is_some() => {
                self.clipboard = Some(d.copy());
                true
            }
            _ => false,
        }
    }

    fn cut(&mut self) -> bool {
        let clip = self.doc_mut().and_then(|d| d.cut());
        let changed = clip.is_some();
        if clip.is_some() {
            self.clipboard = clip;
        }
        self.edited(changed)
    }

    fn paste(&mut self) -> bool {
        let Some(c) = self.clipboard.clone() else {
            return false;
        };
        let changed = self.doc_mut().is_some_and(|d| d.paste(&c));
        self.edited(changed)
    }

    fn has_clipboard(&self) -> bool {
        self.clipboard.is_some()
    }

    // --- menus: upstream State::paste_to_new and the five clipboards.
    fn paste_to_new(&mut self) -> bool {
        let Some(c) = self.clipboard.clone() else {
            return false;
        };
        let mut d = Doc::new(None, c);
        d.name = format!("Untitled {}", self.untitled);
        self.untitled += 1;
        d.dirty = true;
        self.docs.push(d);
        self.switch_to(self.docs.len() - 1);
        true
    }

    fn clip_slot(&self) -> u32 {
        self.clip_slot as u32
    }

    fn set_clip_slot(&mut self, n: u32) {
        let n = (n as usize).min(4);
        if n == self.clip_slot {
            return;
        }
        self.clip_slots[self.clip_slot] = self.clipboard.take();
        self.clip_slot = n;
        self.clipboard = self.clip_slots[n].take();
    }

    fn clip_slot_secs(&self) -> Vec<f64> {
        (0..5)
            .map(|i| {
                let b = if i == self.clip_slot { self.clipboard.as_ref() } else { self.clip_slots[i].as_ref() };
                b.map_or(-1.0, |b| b.frames() as f64 / f64::from(b.rate.max(1)))
            })
            .collect()
    }
    // --- end menus

    fn delete_selection(&mut self) -> bool {
        let changed = self.doc_mut().is_some_and(|d| d.delete("Delete"));
        self.edited(changed)
    }

    fn crop(&mut self) -> bool {
        let changed = self.doc_mut().is_some_and(|d| d.crop());
        self.edited(changed)
    }

    fn silence(&mut self) -> bool {
        let changed = self.doc_mut().is_some_and(|d| d.silence());
        self.edited(changed)
    }

    fn insert_silence(&mut self, secs: f64) -> bool {
        let changed = self.doc_mut().is_some_and(|d| d.insert_silence(secs));
        self.edited(changed)
    }

    fn undo(&mut self) -> bool {
        let changed = self.doc_mut().is_some_and(|d| d.undo());
        self.edited(changed)
    }

    fn redo(&mut self) -> bool {
        let changed = self.doc_mut().is_some_and(|d| d.redo());
        self.edited(changed)
    }

    fn can_undo(&self) -> bool {
        self.doc().is_some_and(|d| d.can_undo())
    }

    fn can_redo(&self) -> bool {
        self.doc().is_some_and(|d| d.can_redo())
    }

    fn undo_label(&self) -> String {
        self.doc().and_then(|d| d.undo_label()).unwrap_or_default().to_owned()
    }

    fn redo_label(&self) -> String {
        self.doc().and_then(|d| d.redo_label()).unwrap_or_default().to_owned()
    }

    fn history_labels(&self) -> Vec<String> {
        self.doc().map(|d| d.history_labels()).unwrap_or_default()
    }

    fn redo_labels(&self) -> Vec<String> {
        self.doc().map(|d| d.redo_labels()).unwrap_or_default()
    }

    // --- Transport -----------------------------------------------------------

    fn play_range(&mut self, from: f64, to: f64, looping: bool) {
        let len = if self.multitrack { self.mt_duration() } else { self.duration() };
        if self.engine.is_none() || (!self.multitrack && self.doc().is_none()) {
            return;
        }
        self.stop_sent = false;
        let from = from.clamp(0.0, len);
        let to = (to > from).then_some(to.min(len));
        if !self.refresh_program() {
            // The audition is rendering: play when it is ready.
            self.spec.pending_play = Some((from, to, looping));
            return;
        }
        self.spec.pending_play = None;
        if let Some(e) = &mut self.engine {
            e.play(from, to, looping, len);
        }
        self.wave_play_end = (!self.multitrack).then_some(len);
        if self.multitrack {
            // A restart (the cursor moved while playing) ends the pass so far.
            self.auto_stop();
            self.auto_start(from);
        }
    }

    // --- menus: upstream transport::plan_for's Skip.
    fn play_skip(&mut self, from: f64, start: f64, end: f64) {
        let len = if self.multitrack { self.mt_duration() } else { self.duration() };
        if self.engine.is_none() || (!self.multitrack && self.doc().is_none()) {
            return;
        }
        self.stop_sent = false;
        let from = from.clamp(0.0, len);
        if !self.refresh_program() {
            self.spec.pending_play = Some((from, None, false));
            return;
        }
        self.spec.pending_play = None;
        let plan = af2_engine::transport::Plan::new(len, af2_engine::transport::Region::Skip { start, end });
        if let Some(e) = &mut self.engine {
            e.play_plan(from, plan);
        }
        self.wave_play_end = (!self.multitrack).then_some(len);
        if self.multitrack {
            self.auto_stop();
            self.auto_start(plan.start_at(from));
        }
    }
    // --- end menus

    fn stop(&mut self) {
        self.spec.pending_play = None;
        self.auto_stop();
        if let Some(e) = &mut self.engine {
            e.stop();
            self.stop_sent = true;
        }
    }

    fn is_playing(&self) -> bool {
        self.spec.pending_play.is_some()
            || (!self.stop_sent && self.engine.as_ref().is_some_and(|e| e.is_playing()))
    }

    // --- wave: play_buffer leaves no program of the file's behind.
    fn is_previewing(&self) -> bool {
        !self.multitrack && self.program.is_none() && self.is_playing()
    }

    fn position(&self) -> f64 {
        match self.spec.pending_play {
            Some((from, _, _)) => from,
            None => self.engine.as_ref().map_or(0.0, |e| e.position()),
        }
    }

    fn take_peaks(&self) -> Peaks {
        let (left, right) = self.engine.as_ref().map_or((0.0, 0.0), |e| e.take_peaks());
        self.howl_meter(left, right);
        Peaks { left, right }
    }

    fn tick(&mut self) -> String {
        let Some(e) = &mut self.engine else {
            return String::new();
        };
        e.collect();
        e.check(Instant::now()).unwrap_or_default()
    }
}

/// An editor without an output device, for tests.
#[cfg(test)]
pub(crate) fn new_editor_for_tests() -> Editor {
    Editor {
        engine: None,
        engine_error: String::new(),
        stop_sent: false,
        wave_play_end: None,
        docs: Vec::new(),
        current: None,
        clipboard: None,
        clip_slots: Default::default(),
        clip_slot: 0,
        untitled: 1,
        program: None,
        spec: SpecState::default(),
        multitrack: false,
        multi: multi::Multi::default(),
        file_racks: racks::FileRacks::default(),
        export_job: None,
        recording: record::Recording::default(),
        separation: stems::Separation::default(),
        device_choice: af2_engine::DeviceChoice::default(),
        autosave: prefs::Autosave::default(),
        analysis: analysis::Analysis::default(),
        audition_key: None,
        noise_prints: repair::NoisePrints::default(),
        media_prefs: media::MediaPrefs::default(),
        note_clipboard: Vec::new(),
        midi_in: midi_in::MidiIn::default(),
        loads: load::Loads::default(), // --- step2-open
    }
}

fn summary(d: &Doc, notice: String, already_open: bool) -> FileSummary {
    FileSummary {
        rate: d.rate(),
        channels: d.channels() as u32,
        frames: d.frames() as u64,
        duration: d.duration(),
        notice,
        already_open,
    }
}

// --- Spectral display ---------------------------------------------------------

/// The most channels the spectral display stacks (upstream's limit).
const SPEC_MAX_CH: usize = 16;

pub struct SpectrumJob {
    buf: Option<Arc<AudioBuffer>>,
    // --- chrome: the frequency zoom as it was when the job was made
    range: Option<(f64, f64)>,
    // --- end chrome
}

impl Editor {
    fn spectrum_job(&self) -> Box<SpectrumJob> {
        Box::new(SpectrumJob {
            buf: self.doc().map(|d| Arc::clone(d.buf())),
            range: spec_zoom::scale(0).range, // --- chrome
        })
    }
}

impl SpectrumJob {
    fn render(&self, start: u64, end: u64, cols: u32, rows: u32, fft: u32, log_step: u8) -> Vec<u32> {
        let Some(buf) = &self.buf else {
            return Vec::new();
        };
        spectral::render(
            buf,
            start as usize,
            end as usize,
            cols as usize,
            rows as usize,
            fft as usize,
            spectral::FreqScale { log_step, range: self.range }, // --- chrome: zoomed
            SPEC_MAX_CH,
        )
    }

    fn job_channels(&self) -> u32 {
        self.buf.as_ref().map_or(0, |b| b.num_channels().min(SPEC_MAX_CH) as u32)
    }
}

fn spectral_freq_at(pos: f64, nyquist: f64, log_step: u8) -> f64 {
    spec_zoom::scale(log_step).freq_at(pos, nyquist) // --- chrome: zoomed
}

fn spectral_pos(hz: f64, nyquist: f64, log_step: u8) -> f64 {
    spec_zoom::scale(log_step).pos(hz, nyquist) // --- chrome: zoomed
}

fn spectral_ticks(nyquist: f64, log_step: u8, px: f32, gap: f32) -> Vec<ffi::SpecTick> {
    // --- p2-spat: in Hertz or notes, as the scale is now
    let mut t = spec_notes::labelled(spec_zoom::scale(log_step).view()).ticks(nyquist, px, gap);
    t.sort_by(|a, b| a.0.total_cmp(&b.0));
    // --- end p2-spat
    t.into_iter()
        .map(|(hz, label)| ffi::SpecTick { hz, label })
        .collect()
}

/// (min, max) per column, flattened. Each column spans `per_column`
/// frames (at least one) from `start`; columns past the end are empty
/// (NaN) so the caller can stop drawing there.
fn overview(d: &Doc, ch: usize, start: f64, per_column: f64, columns: usize) -> Vec<f32> {
    let frames = d.frames();
    let per = per_column.max(1.0);
    let mut out = Vec::with_capacity(columns * 2);
    for c in 0..columns {
        let a = (start + c as f64 * per).floor();
        let b = (start + (c + 1) as f64 * per).floor().max(a + 1.0);
        if a < 0.0 || a as usize >= frames {
            out.extend([f32::NAN, f32::NAN]);
            continue;
        }
        let (lo, hi) = d.min_max(ch, a as usize, (b as usize).min(frames));
        out.extend([lo, hi]);
    }
    out
}

#[cfg(test)]
mod tests {
    use super::*;

    fn doc(samples: &[f32]) -> Doc {
        Doc::new(None, AudioBuffer::from_interleaved(10, 1, samples))
    }

    #[test]
    fn overview_min_max_per_column() {
        let d = doc(&[0.0, 1.0, -1.0, 0.5, 0.25, -0.5]);
        assert_eq!(overview(&d, 0, 0.0, 3.0, 2), vec![-1.0, 1.0, -0.5, 0.5]);
    }

    #[test]
    fn overview_marks_columns_outside_the_file() {
        let d = doc(&[0.5, -0.5]);
        let o = overview(&d, 0, -1.0, 1.0, 4);
        assert!(o[0].is_nan() && o[1].is_nan());
        assert_eq!(&o[2..6], &[0.5, 0.5, -0.5, -0.5]);
        assert!(o[6].is_nan());
    }

    #[test]
    fn overview_fractional_columns_cover_every_frame() {
        let d = doc(&[0.0, 0.9, 0.0, 0.0, -0.9]);
        // 2.5 frames per column: [0, 2) and [2, 5).
        assert_eq!(overview(&d, 0, 0.0, 2.5, 2), vec![0.0, 0.9, -0.9, 0.0]);
    }

    fn editor() -> Editor {
        new_editor_for_tests()
    }

    #[test]
    fn documents_open_switch_and_close() {
        let mut e = editor();
        assert_eq!(e.current_doc(), -1);
        e.new_document(48_000, 2);
        e.new_document(44_100, 1);
        assert_eq!(e.doc_count(), 2);
        assert_eq!(e.current_doc(), 1);
        assert_eq!(e.name(), "Untitled 2");
        assert_eq!(e.rate(), 44_100);
        e.set_current_doc(0);
        assert_eq!(e.channels(), 2);
        // Closing the one in front brings the next one forward.
        e.close_doc(0);
        assert_eq!(e.current_doc(), 0);
        assert_eq!(e.name(), "Untitled 2");
        e.close_doc(0);
        assert_eq!(e.current_doc(), -1);
        assert!(!e.is_loaded());
    }

    #[test]
    fn closing_a_document_behind_keeps_the_front_one() {
        let mut e = editor();
        for _ in 0..3 {
            e.new_document(48_000, 2);
        }
        e.set_current_doc(2);
        let front = e.doc_id(2);
        e.close_doc(0);
        assert_eq!(e.current_doc(), 1);
        assert_eq!(e.doc_id(1), front);
    }
}
