// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.
// Adapted from AudiForm 2's app/src/space.rs and app/src/space_export.rs,
// © The Audiform2 contributors, GPL-3.0-or-later.

//! 3D Space through the bridge: a session's speaker layout and how it is
//! heard (headphones, folded to stereo, or each speaker on its own
//! output), where each track sits in the room, 3D buses, and exporting
//! the speaker bed (any layout, WAV speaker-mask or film order) or a
//! binaural file. The panning is `af2-space`'s; the engine renders it.

use std::path::Path;

use af2_core::space::{Monitor, SpaceLayout, SpatializeMode};
use af2_core::TrackKind;

use crate::ffi::{SpaceInfo, SpeakerPos, SpotInfo};
use crate::Editor;

const MONITORS: [Monitor; 3] = [Monitor::Binaural, Monitor::StereoFold, Monitor::Speakers];
const MODES: [SpatializeMode; 5] = [
    SpatializeMode::SideSpread,
    SpatializeMode::Matrix,
    SpatializeMode::Ambience,
    SpatializeMode::HeightLift,
    SpatializeMode::Steer,
];

/// The layouts' names ("2.0", "5.1", ... "7.1.4").
pub fn space_layouts() -> Vec<String> {
    SpaceLayout::ALL.iter().map(|l| l.label().to_string()).collect()
}

/// Spatialize's modes: their names.
pub fn spatialize_modes() -> Vec<String> {
    MODES.iter().map(|m| m.label().to_string()).collect()
}

/// A layout's speakers and where they stand (the LFE has no place).
pub fn space_speakers(layout: &str) -> Vec<SpeakerPos> {
    let Some(l) = SpaceLayout::from_label(layout) else { return Vec::new() };
    af2_space::pan::speakers(l)
        .iter()
        .map(|s| {
            let at = s.at.unwrap_or([0.0, 0.0, 0.0]);
            SpeakerPos { name: s.name.into(), x: at[0], y: at[1], z: at[2], placed: s.at.is_some() }
        })
        .collect()
}

impl Editor {
    pub(crate) fn mt_space(&self) -> SpaceInfo {
        let Some(p) = self.multi.project.as_ref() else { return SpaceInfo::default() };
        let s = &p.session;
        SpaceInfo {
            layout: s.space.map(|l| l.label().to_string()).unwrap_or_default(),
            monitor: MONITORS.iter().position(|m| *m == s.monitor).unwrap_or(0) as u8,
            speakers_fit: s.space.is_some_and(|l| self.engine.as_ref().is_some_and(|e| e.speakers_fit(l))),
        }
    }

    /// The session's layout ("" for a stereo session) and monitoring.
    pub(crate) fn mt_set_space(&mut self, layout: &str, monitor: u8) -> bool {
        let l = SpaceLayout::from_label(layout);
        let m = *MONITORS.get(monitor as usize).unwrap_or(&Monitor::Binaural);
        let ok = self.multi.project.as_mut().is_some_and(|p| {
            p.edit(if l.is_some() { "3D Space" } else { "Stereo session" }, |s| {
                s.space = l;
                s.monitor = m;
            })
        });
        if let Some(e) = self.engine.as_mut() {
            e.set_layout(l);
        }
        self.mt_edited(ok)
    }

    /// Whether track `t` is placed in the room (it reaches the master or a
    /// 3D bus, and has something to place), and as a pair or one point.
    fn placement(&self, track: u64) -> (bool, bool) {
        let Some(p) = self.multi.project.as_ref() else { return (false, false) };
        let s = &p.session;
        let Some(t) = s.tracks.iter().find(|t| t.id == track) else { return (false, false) };
        let room = |id: u64| s.tracks.iter().any(|b| b.id == id && b.kind == TrackKind::Bus && b.spatial.room);
        let placed = !(t.kind == TrackKind::Bus && t.spatial.room)
            && !(t.kind != TrackKind::Bus && t.clips.is_empty() && t.midi.is_empty())
            && (t.output.filter(|&b| s.tracks.iter().any(|x| x.id == b && x.kind == TrackKind::Bus)).is_none_or(room)
                || t.sends.iter().any(|x| room(x.bus)));
        let stereo = t.spatial.stereo.unwrap_or_else(|| {
            t.kind != TrackKind::Audio
                || t.clips.iter().any(|c| self.media_buffer(c.media).is_some_and(|b| b.num_channels() == 2 || (c.props.fold_channels && b.num_channels() > 2)))
        });
        (placed, stereo)
    }

    pub(crate) fn mt_spot(&self, track: u64) -> SpotInfo {
        let Some(t) = self.multi.project.as_ref().and_then(|p| p.session.tracks.iter().find(|t| t.id == track)) else {
            return SpotInfo::default();
        };
        let (placed, stereo) = self.placement(track);
        // Automated spots (from an Audiform session) follow the playhead.
        let s = if t.spatial.lanes.is_empty() {
            t.pos.tidy()
        } else {
            let at = if self.is_playing() { self.position() } else { self.multi.project.as_ref().map_or(0.0, |p| p.cursor()) };
            t.pos.at_time(&t.spatial.lanes, at).tidy()
        };
        SpotInfo {
            placed,
            stereo,
            room: t.spatial.room,
            x: s.x,
            y: s.y,
            z: s.z,
            size: s.size,
            width: s.width,
            rotation: s.rotation,
            lfe: s.lfe,
            spread: s.spread,
            spatialize: s.spatialize,
            mode: MODES.iter().position(|m| *m == s.spatialize_mode).unwrap_or(0) as u8,
        }
    }

    /// Where a track sits (inside `mt_begin_live` .. `mt_end_drag`).
    pub(crate) fn mt_set_spot(&mut self, track: u64, v: &SpotInfo) {
        if let Some(p) = self.multi.project.as_mut() {
            if let Some(t) = p.session.track_mut(track) {
                let mut s = t.pos;
                s.x = v.x;
                s.y = v.y;
                s.z = v.z;
                s.size = v.size;
                s.width = v.width;
                s.rotation = v.rotation;
                s.lfe = v.lfe;
                s.spread = v.spread;
                s.spatialize = v.spatialize;
                s.spatialize_mode = *MODES.get(v.mode as usize).unwrap_or(&SpatializeMode::SideSpread);
                t.pos = s.tidy();
            }
            p.changed_live();
        }
        self.mt_edited(true);
    }

    /// A bus as a 3D bus: its inputs placed on its own bed.
    pub(crate) fn mt_set_room_bus(&mut self, track: u64, on: bool) -> bool {
        let ok = self.multi.project.as_mut().is_some_and(|p| p.edit_track(track, if on { "3D bus" } else { "Stereo bus" }, |t| t.spatial.room = on));
        self.mt_edited(ok)
    }

    /// Exports the session's 3D mix to `path` (WAV or FLAC, 24-bit):
    /// `target` 0 the session's layout, 1 binaural (two channels), 2 + k
    /// layout k of `space_layouts`; `film_order` puts a 7.x bed's sides
    /// before its rears (no speaker mask then). What was written.
    pub(crate) fn mt_export_bed(&mut self, path: &str, target: u32, film_order: bool) -> Result<String, String> {
        use af2_io::export::{self, Container, Options, SampleFormat};
        self.refresh_media();
        let p = self.multi.project.as_ref().ok_or("No session is open.")?;
        let mut s = p.session.clone();
        let (to, rate) = (p.duration(), s.rate);
        if to <= 1e-6 {
            return Err("There is nothing to export (the session has no clips).".into());
        }
        let layout = match target {
            0 => Some(s.space.unwrap_or(SpaceLayout::Surround51)),
            1 => None,
            k => SpaceLayout::ALL.get(k as usize - 2).copied(),
        };
        let path = Path::new(path);
        let container = Container::from_path(path).unwrap_or(Container::Wav);
        let (bed, mask, order) = match layout {
            None => {
                s.space = s.space.or(Some(SpaceLayout::Surround714));
                s.monitor = Monitor::Binaural;
                (false, None, None)
            }
            Some(l) => {
                if container == Container::Mp3 && af2_space::pan::speakers(l).len() > 2 {
                    return Err(format!("MP3 holds two channels; write {} as WAV or FLAC, or choose Headphones.", l.label()));
                }
                if container == Container::Flac && !af2_space::pan::flac_ok(l) {
                    return Err(format!("FLAC knows the channel order of 2.0, 5.1 and 7.1 only; write {} as WAV.", l.label()));
                }
                s.space = Some(l);
                s.monitor = Monitor::StereoFold;
                let order = af2_space::pan::film_order(l).filter(|_| film_order);
                let mask = if order.is_some() { 0 } else { af2_space::pan::channel_mask(l) };
                (true, Some(mask), order)
            }
        };
        let program = af2_engine::mix_program(&s, &|m| self.media_buffer(m), rate);
        let mut buf = if bed {
            af2_engine::render_bed(program, rate, 0.0, to)
        } else {
            af2_engine::render(program, rate, 0.0, to)
        };
        if let Some(order) = order {
            let old = std::mem::take(&mut buf.channels);
            buf.channels = order.iter().filter_map(|&i| old.get(i).cloned()).collect();
        }
        let opts = Options {
            container,
            format: SampleFormat::I24,
            channel_mask: mask.filter(|m| *m != 0),
            ..Options::default()
        };
        export::export_buffer(path, &buf, &opts, &export::Meta::default()).map_err(|e| e.to_string())?;
        Ok(format!(
            "{} ({} channels)",
            layout.map_or_else(|| "Headphones (binaural)".to_string(), |l| l.label().to_string()),
            buf.num_channels()
        ))
    }

    /// Channel Routing: speaker outputs on, and each of the session
    /// layout's speakers to a device output (0-based), in layout order.
    pub(crate) fn speaker_outputs(&self) -> Vec<i32> {
        let Some(l) = self.multi.project.as_ref().and_then(|p| p.session.space) else { return Vec::new() };
        let m = &self.device_choice.map;
        af2_space::pan::speakers(l)
            .iter()
            .enumerate()
            .map(|(i, s)| m.speakers.get(s.name).map_or(i as i32, |&o| o as i32))
            .collect()
    }

    pub(crate) fn speakers_out(&self) -> bool {
        self.device_choice.map.speakers_out
    }

    /// Sets the speakers' outputs (and whether 3D sessions use them); the
    /// device opens again with them.
    pub(crate) fn set_speaker_outputs(&mut self, on: bool, outputs: &[i32]) -> bool {
        self.device_choice.map.speakers_out = on;
        if let Some(l) = self.multi.project.as_ref().and_then(|p| p.session.space) {
            for (s, &o) in af2_space::pan::speakers(l).iter().zip(outputs) {
                self.device_choice.map.speakers.insert(s.name.to_string(), o.max(0) as u16);
            }
        }
        let ok = self.reopen();
        if let (Some(e), Some(l)) = (self.engine.as_mut(), self.multi.project.as_ref().map(|p| p.session.space)) {
            e.set_layout(l);
        }
        ok
    }
}

/// Spatialize to Surround's spot and upmixing choices.
fn upmix_of(u: &crate::ffi::UpmixParams) -> af2_space::render::Upmix {
    use af2_space::render::{LfeMode, Upmix};
    Upmix {
        exact: u.exact,
        divergence: u.divergence.clamp(0.0, 1.0),
        dialogue: u.dialogue.clamp(0.0, 1.0),
        lfe_mode: if u.lfe_split { LfeMode::Split } else { LfeMode::Copy },
        lfe_hz: u.lfe_hz.clamp(40.0, 250.0),
        ambient_height: u.ambient_height.clamp(0.0, 1.0),
        diffusion: u.diffusion.clamp(0.0, 1.0),
        // --- mixwin: the rest of upstream's choices (spatialize_ui.rs)
        center_lows: u.center_lows,
        keep_center_low: u.keep_center_low,
        rear_hf_db: u.rear_hf_db.clamp(-12.0, 0.0),
        top_hf_db: u.top_hf_db.clamp(-12.0, 0.0),
        // --- end mixwin
    }
}

// --- mixwin: Spatialize to Surround's starting point and layouts
/// Upstream's starting spot (spatialize_ui::start_pos): front centre,
/// Place Elements at 75%.
pub fn spatialize_start() -> SpotInfo {
    let p = af2_core::space::SpacePos {
        spatialize: 0.75,
        spatialize_mode: SpatializeMode::Steer,
        ..Default::default()
    };
    SpotInfo {
        placed: true,
        stereo: true,
        room: false,
        x: p.x,
        y: p.y,
        z: p.z,
        size: p.size,
        width: p.width,
        rotation: p.rotation,
        lfe: p.lfe,
        spread: p.spread,
        spatialize: p.spatialize,
        mode: MODES.iter().position(|m| *m == p.spatialize_mode).unwrap_or(0) as u8,
    }
}

/// Every upmix choice off (upstream's `Upmix::default`).
pub fn spatialize_upmix_start() -> crate::ffi::UpmixParams {
    let u = af2_space::render::Upmix::default();
    crate::ffi::UpmixParams {
        exact: u.exact,
        divergence: u.divergence,
        dialogue: u.dialogue,
        lfe_split: u.lfe_mode == af2_space::render::LfeMode::Split,
        lfe_hz: u.lfe_hz,
        ambient_height: u.ambient_height,
        diffusion: u.diffusion,
        center_lows: u.center_lows,
        keep_center_low: u.keep_center_low,
        rear_hf_db: u.rear_hf_db,
        top_hf_db: u.top_hf_db,
    }
}

/// What layout `label` has: [channels, heights, a centre, an LFE] (1/0).
pub fn space_layout_parts(label: &str) -> Vec<u32> {
    let Some(l) = SpaceLayout::from_label(label) else { return vec![0, 0, 0, 0] };
    vec![
        af2_space::speakers(l).len() as u32,
        af2_space::render::has_heights(l) as u32,
        af2_space::render::center_channel(l).is_some() as u32,
        af2_space::lfe_channel(l).is_some() as u32,
    ]
}
// --- end mixwin

fn pos_of(v: &SpotInfo) -> af2_core::space::SpacePos {
    af2_core::space::SpacePos {
        x: v.x,
        y: v.y,
        z: v.z,
        size: v.size,
        width: v.width,
        rotation: v.rotation,
        lfe: v.lfe,
        spread: v.spread,
        spatialize: v.spatialize,
        spatialize_mode: *MODES.get(v.mode as usize).unwrap_or(&SpatializeMode::SideSpread),
    }
    .tidy()
}

impl Editor {
    /// The open file (or its selection, at most 30 s, for Preview) put into
    /// the room: one channel per speaker of `layout`.
    fn spatialized(&self, layout: &str, spot: &SpotInfo, up: &crate::ffi::UpmixParams, preview: bool) -> Option<(SpaceLayout, af2_core::AudioBuffer)> {
        let l = SpaceLayout::from_label(layout)?;
        let d = self.doc()?;
        if d.channels() > 2 {
            return None;
        }
        let mut r = if preview { d.target() } else { af2_core::Range::new(0, d.frames()) };
        if preview {
            r.end = r.end.min(r.start + 30 * d.rate() as usize);
        }
        let seg = d.buf().slice(r);
        let channels = af2_space::render::spatialize_with(l, &pos_of(spot), &upmix_of(up), seg.rate, &seg.channels);
        Some((l, af2_core::AudioBuffer { rate: seg.rate, channels }))
    }

    /// Spatialize to Surround: the file gains a channel per speaker, as one
    /// undo step (Undo takes them away). False for a file of more than two
    /// channels.
    pub(crate) fn spatialize_file(&mut self, layout: &str, spot: &SpotInfo, up: &crate::ffi::UpmixParams) -> bool {
        let Some((l, out)) = self.spatialized(layout, spot, up, false) else { return false };
        let Some(i) = self.current else { return false };
        let d = &mut self.docs[i];
        // --- mixwin: its history label translated, as upstream 2.5.2's
        d.set_buffer(&af2_upstream_app::i18n::fill(af2_upstream_app::i18n::tr("Spatialize to {0}"), &[&l.label()]), out);
        d.channel_mask = Some(af2_space::pan::channel_mask(l));
        d.chans = af2_appcore::ChannelSet::all(d.channels());
        self.edited(true)
    }

    /// Plays the selection as the result folded back to stereo (what the
    /// stereo listening mix of it sounds like).
    pub(crate) fn spatialize_preview(&mut self, layout: &str, spot: &SpotInfo, up: &crate::ffi::UpmixParams) -> bool {
        let Some((l, bed)) = self.spatialized(layout, spot, up, true) else { return false };
        let (left, right) = af2_space::render::downmix(l, &bed.channels);
        self.play_buffer(af2_core::AudioBuffer { rate: bed.rate, channels: vec![left, right] });
        true
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    use af2_core::AudioBuffer;

    #[test]
    fn a_session_goes_3d_places_tracks_and_exports_its_bed() {
        let mut e = crate::new_editor_for_tests();
        let mut b = AudioBuffer::new(8000, 1, 8000);
        b.channels[0].iter_mut().enumerate().for_each(|(i, v)| *v = ((i % 40) as f32 / 40.0 - 0.5) * 0.5);
        e.docs.push(af2_appcore::Doc::new(None, b));
        e.current = Some(0);
        e.set_multitrack(true);
        assert!(e.mt_add_doc_clip(0, 0, 0.0));
        assert_eq!(space_layouts().len(), 7);
        assert!(e.mt_space().layout.is_empty());
        assert!(e.mt_set_space("5.1", 1));
        assert_eq!(e.mt_space().layout, "5.1");
        assert_eq!(e.mt_space().monitor, 1);
        let t = e.mt_tracks()[0].id;
        let spot = e.mt_spot(t);
        assert!(spot.placed && !spot.stereo, "a mono clip on a track to the master: one point");
        e.mt_begin_live();
        e.mt_set_spot(t, &SpotInfo { x: -1.0, y: -1.0, ..spot });
        e.mt_end_drag("Move in the room");
        assert_eq!((e.mt_spot(t).x, e.mt_spot(t).y), (-1.0, -1.0));
        assert_eq!(e.mt_undo_label(), "Move in the room");
        // Its bed: six channels, the sound in the rear left.
        let dir = std::env::temp_dir().join(format!("af2qt-bed-{}", std::process::id()));
        std::fs::create_dir_all(&dir).unwrap();
        let wav = dir.join("bed.wav");
        let what = e.mt_export_bed(wav.to_str().unwrap(), 0, false).unwrap();
        assert!(what.contains("6 channels"), "{what}");
        let back = af2_io::open_file(&wav).unwrap().buf;
        assert_eq!(back.num_channels(), 6);
        let rms = |c: &Vec<f32>| (c.iter().map(|x| x * x).sum::<f32>() / c.len() as f32).sqrt();
        let bl = rms(&back.channels[4]);
        let fl = rms(&back.channels[0]);
        assert!(bl > fl * 2.0, "rear left {bl} over front left {fl}");
        assert!(e.mt_export_bed(dir.join("x.mp3").to_str().unwrap(), 0, false).is_err());
        let bin = e.mt_export_bed(dir.join("bin.wav").to_str().unwrap(), 1, false).unwrap();
        assert!(bin.contains("2 channels"));
        assert!(space_speakers("7.1.4").iter().filter(|s| s.placed).count() == 11);
        let _ = std::fs::remove_dir_all(&dir);
    }

    #[test]
    fn spatialize_gives_the_file_its_speakers_and_undo_takes_them_away() {
        let mut e = crate::new_editor_for_tests();
        let mut b = AudioBuffer::new(8000, 2, 8000);
        b.channels[0].iter_mut().enumerate().for_each(|(i, v)| *v = ((i % 30) as f32 / 30.0 - 0.5) * 0.4);
        e.docs.push(af2_appcore::Doc::new(None, b));
        e.current = Some(0);
        let up = crate::ffi::UpmixParams { lfe_hz: 120.0, ..Default::default() };
        let spot = SpotInfo { y: 1.0, width: 1.0, ..Default::default() };
        assert!(e.spatialize_file("7.1.4", &spot, &up));
        assert_eq!(e.doc().unwrap().channels(), 12);
        assert!(e.doc().unwrap().channel_mask.is_some());
        assert_eq!(e.undo_label(), "Spatialize to 7.1.4");
        e.undo();
        assert_eq!(e.doc().unwrap().channels(), 2);
        assert!(!e.spatialize_file("9.9", &spot, &up));
    }
}
