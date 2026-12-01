// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.
// Adapted from AudiForm 2's app/src/record_input.rs (fitting takes,
// one-sided stereo, many inputs spread out, a take into the open file),
// (c) The Audiform2 contributors, GPL-3.0-or-later.

//! What becomes of a recorded take: fitted to the file it goes into, kept
//! mono when a stereo input only carried one signal, spread left to right
//! when it is many plain inputs, and recorded over the open file from the
//! cursor (running on past its end).

use af2_core::AudioBuffer;

use crate::Doc;

/// Below this peak a channel counts as silent (-66 dBFS: an unplugged
/// input's hiss, well under any real signal).
const SILENT_PEAK: f32 = 0.0005;

/// A two-channel take that holds one signal, as one channel: one side
/// silent while the other has sound (that side is kept), or both sides
/// the same. None when it really is stereo (or silent, or not two
/// channels).
pub fn mono_if_one_sided(buf: &AudioBuffer) -> Option<AudioBuffer> {
    if buf.num_channels() != 2 || buf.frames() == 0 {
        return None;
    }
    let peak = |c: &[f32]| c.iter().fold(0.0f32, |m, x| m.max(x.abs()));
    let (l, r) = (&buf.channels[0], &buf.channels[1]);
    let (pl, pr) = (peak(l), peak(r));
    let keep = if pl.max(pr) < SILENT_PEAK {
        return None;
    } else if pr < SILENT_PEAK {
        l
    } else if pl < SILENT_PEAK {
        r
    } else if l.iter().zip(r).all(|(a, b)| (a - b).abs() <= 1e-6) {
        l
    } else {
        return None;
    };
    Some(AudioBuffer {
        rate: buf.rate,
        channels: vec![keep.clone()],
    })
}

/// `buf` with `channels` channels at `rate`: resampled, and channels
/// shared out (mono to every channel, several averaged into mono, the rest
/// taken in order with the last repeated).
pub fn fit_take(buf: AudioBuffer, rate: u32, channels: usize) -> AudioBuffer {
    let mut buf = if buf.rate != rate && rate > 0 && buf.frames() > 0 {
        af2_dsp::resample::resample(&buf, rate)
    } else {
        buf
    };
    let have = buf.num_channels();
    let channels = channels.max(1);
    if have == channels || have == 0 {
        return buf;
    }
    let frames = buf.frames();
    let chans: Vec<Vec<f32>> = if channels == 1 {
        let mut m = vec![0.0f32; frames];
        for c in &buf.channels {
            for (o, s) in m.iter_mut().zip(c) {
                *o += s / have as f32;
            }
        }
        vec![m]
    } else {
        (0..channels)
            .map(|k| buf.channels[k.min(have - 1)].clone())
            .collect()
    };
    buf.channels = chans;
    buf
}

/// Source Channels for a take of `n` plain inputs: input 1 on the left,
/// the last on the right, the rest spread between at equal power, scaled
/// so the inputs together are about as loud as a stereo pair.
pub fn inputs_map(n: usize) -> Vec<af2_core::session::ChannelSend> {
    let g = (2.0 / n.max(1) as f32).sqrt();
    (0..n)
        .map(|k| {
            let p = if n > 1 { k as f32 / (n - 1) as f32 } else { 0.5 };
            let a = p * std::f32::consts::FRAC_PI_2;
            af2_core::session::ChannelSend {
                left: a.cos() * g,
                right: a.sin() * g,
            }
        })
        .collect()
}

// ----------------------------------------------------------------- UI

/// At most `n` characters, with an ellipsis when cut.

impl Doc {
    /// The take into this file from `at` seconds: an empty file takes it
    /// whole, otherwise it records over what is there and runs on past the
    /// end. One undo step ("Record").
    pub fn record_into(&mut self, at: f64, take: AudioBuffer) -> bool {
        if take.frames() == 0 {
            return false;
        }
        let take = fit_take(take, self.rate(), self.channels());
        if self.frames() == 0 {
            self.set_buffer("Record", take);
            return true;
        }
        let rate = self.rate() as f64;
        let start = ((at.max(0.0) * rate).round() as usize).min(self.frames());
        let mut b = (**self.buf()).clone();
        let end = start + take.frames();
        for (c, src) in b.channels.iter_mut().zip(&take.channels) {
            if c.len() < end {
                c.resize(end, 0.0);
            }
            c[start..end].copy_from_slice(src);
        }
        self.set_buffer("Record", b);
        self.set_selection(start as f64 / rate, end as f64 / rate);
        true
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn takes_fit_and_one_sided_stereo_goes_mono() {
        let b = AudioBuffer { rate: 8000, channels: vec![vec![0.5; 8000], vec![0.0; 8000]] };
        let m = mono_if_one_sided(&b).unwrap();
        assert_eq!(m.num_channels(), 1);
        let both = AudioBuffer { rate: 8000, channels: vec![vec![0.5; 10], vec![-0.2; 10]] };
        assert!(mono_if_one_sided(&both).is_none());
        let f = fit_take(m, 16_000, 2);
        assert_eq!((f.rate, f.num_channels()), (16_000, 2));
        assert!((f.frames() as i64 - 16_000).abs() < 4);
        let spread = inputs_map(4);
        assert_eq!(spread.len(), 4);
        assert!(spread[0].left > spread[0].right && spread[3].right > spread[3].left);
    }

    #[test]
    fn a_take_records_over_the_file_and_runs_on() {
        let mut d = Doc::new(None, AudioBuffer::new(10, 2, 10));
        let take = AudioBuffer { rate: 10, channels: vec![vec![1.0; 5]] };
        assert!(d.record_into(0.8, take));
        assert_eq!(d.frames(), 13, "ran on past the end");
        assert_eq!(d.buf().channels[1][9], 1.0, "mono to both channels");
        assert_eq!(d.buf().channels[0][7], 0.0);
        assert_eq!(d.undo_label(), Some("Record"));
        let mut empty = Doc::new(None, AudioBuffer::new(10, 1, 0));
        empty.record_into(3.0, AudioBuffer { rate: 20, channels: vec![vec![0.3; 20]] });
        assert!((empty.duration() - 1.0).abs() < 0.2, "an empty file takes it whole");
    }
}
