// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.
// From AudiForm 2's app/src/separation.rs (add_separated_tracks),
// © The Audiform2 contributors, GPL-3.0-or-later.

//! Stems of separated clips as tracks of their own.

use std::path::PathBuf;

use af2_core::{ClipId, MediaId, Session};

/// Adds, under each track holding one of `clips`, one new track per result
/// in `outputs`: a copy of that track (effects, levels, routing, sends)
/// whose clips are copies of the selected ones playing the result file.
/// New media items are made for the results (they are at the source's
/// rate and exact length). Returns the media made, with their files.
pub fn add_separated_tracks(
    s: &mut Session,
    clips: &[ClipId],
    source_media: MediaId,
    outputs: &[(String, PathBuf)],
) -> Vec<(MediaId, PathBuf)> {
    let Some(src) = s.media(source_media).cloned() else {
        return Vec::new();
    };
    let media: Vec<(MediaId, PathBuf)> = outputs
        .iter()
        .map(|(_, path)| {
            let id = s.alloc_id();
            s.media.push(af2_core::session::MediaItem {
                id,
                name: path
                    .file_name()
                    .map(|n| n.to_string_lossy().to_string())
                    .unwrap_or_default(),
                path: Some(path.clone()),
                duration: src.duration,
                rate: src.rate,
                channels: src.channels.max(1),
                ext_id: None,
            });
            (id, path.clone())
        })
        .collect();
    // Track indexes holding the clips, bottom first so the ones above
    // keep their places.
    let mut tracks: Vec<usize> = clips
        .iter()
        .filter_map(|&id| s.find_clip(id).map(|(ti, _)| ti))
        .collect();
    tracks.sort_unstable();
    tracks.dedup();
    for &ti in tracks.iter().rev() {
        let original = s.tracks[ti].clone();
        let picked: Vec<_> = original
            .clips
            .iter()
            .filter(|c| clips.contains(&c.id) && c.media == source_media)
            .cloned()
            .collect();
        if picked.is_empty() {
            continue;
        }
        for (k, ((stem, _), (mid, _))) in outputs.iter().zip(&media).enumerate() {
            let mut t = original.clone();
            t.id = s.alloc_id();
            t.name = format!("{} {}", original.name, stem);
            t.solo = false;
            t.armed = false;
            t.ext_id = None;
            t.midi.clear();
            for send in &mut t.sends {
                send.ext_id = None;
            }
            for slot in &mut t.chain {
                slot.ext_id = None;
            }
            t.clips = picked
                .iter()
                .map(|c| {
                    let mut c = c.clone();
                    c.id = s.alloc_id();
                    c.media = *mid;
                    c.ext_id = None;
                    c.renew_chain_ids();
                    c
                })
                .collect();
            s.tracks.insert(ti + 1 + k, t);
        }
    }
    media
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn stems_land_as_copies_of_the_track_under_it() {
        let mut s = Session::new("T", 48_000, 2);
        let media = s.alloc_id();
        s.media.push(af2_core::session::MediaItem {
            id: media,
            name: "song.wav".into(),
            path: None,
            duration: 4.0,
            rate: 48_000,
            channels: 2,
            ext_id: None,
        });
        let t0 = s.tracks[0].id;
        let clip = s.add_clip(t0, media, 1.0).unwrap();
        s.tracks[0].volume_db = -3.0;
        let outs = vec![
            ("Vocals".to_string(), PathBuf::from("/x/song (Vocals).wav")),
            ("Instrumental".to_string(), PathBuf::from("/x/song (Instrumental).wav")),
        ];
        let made = add_separated_tracks(&mut s, &[clip], media, &outs);
        assert_eq!(made.len(), 2);
        assert_eq!(s.tracks.len(), 4);
        assert!(s.tracks[1].name.ends_with("Vocals"));
        assert!(s.tracks[2].name.ends_with("Instrumental"));
        assert_eq!(s.tracks[1].volume_db, -3.0, "the track's settings come along");
        assert_eq!(s.tracks[1].clips[0].media, made[0].0);
        assert_eq!(s.tracks[1].clips[0].start, 1.0);
    }
}
