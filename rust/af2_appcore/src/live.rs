// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.
// Adapted from AudiForm 2's app/src/mall_life.rs (the Live part), © The
// Audiform2 contributors, GPL-3.0-or-later: the blend of a live theme into
// its night by the sun's height, the sky's stages on the way, the phases
// Mall Pastel '95 can be held at, and which picture shows how much.
// The neon sign, confetti and fountain light are drawn by the Qt app.

//! **Live** (`live`): the day theme turns into the night one at dusk and
//! back at dawn, as the sun sets and rises where the user is, on the date
//! (`sun.rs`). On the way it passes through the sky's own stages
//! (`sky_tint`), from the sun 15 degrees up to 12 below: golden hour (warm
//! gold as the sun gets low), sunset (rosy orange), blue hour
//! (purple-blue), twilight (deep indigo), then night; mirrored at dawn.
//! Day turns into night underneath from 6 up to 11 below, so the length of
//! it all follows the latitude and the season. The pictures cross-fade
//! (`layers`), the sun sinking and the moon rising.
//! `AF2_LIVE_ELEVATION=<degrees>` shows the sun at that height (for
//! previews and screenshots).

use crate::sun;
use crate::theme::Theme;

fn lerp(a: f32, b: f32, t: f32) -> f32 {
    a + (b - a) * t
}

/// The sun's height (degrees) for the Live themes at `unix` seconds, where
/// the local clock is `offset_min` from UTC, at the place (the user's, or
/// the time zone's: see [`sun::place`]); or `AF2_LIVE_ELEVATION`, to
/// preview the sky at a given height.
pub fn elevation_now(unix: f64, offset_min: f64, zone: &str, windows_key: &str, user: Option<[f64; 2]>) -> f64 {
    if let Some(h) = std::env::var("AF2_LIVE_ELEVATION")
        .ok()
        .and_then(|v| v.trim().parse::<f64>().ok())
        .filter(|h| h.is_finite())
    {
        return h.clamp(-90.0, 90.0);
    }
    let local = (unix / 60.0 + offset_min).rem_euclid(1440.0);
    let at = sun::moment(unix, local);
    let (lat, lon, _) = sun::place(user, offset_min, zone, windows_key);
    sun::elevation(lat, lon, at)
}

/// What theme `chosen` shows with the sun `h` degrees up (`phase`: Mall
/// Pastel '95 held at a phase, the sun's height for it), from the theme
/// list `themes` (where its night is found): None when it shows as it is
/// (not a live theme, or Mall Pastel '95 by day).
pub fn shown(chosen: &Theme, themes: &[Theme], h: f64, phase: Option<f64>) -> Option<Theme> {
    let held = phase.filter(|_| takes_phase(&chosen.name));
    if held.is_none() && (chosen.live.is_empty() || takes_phase(&chosen.name)) {
        return None;
    }
    // The sun's height in twentieths of a degree, held still past the
    // sky's stages (full day, full night).
    let h = held.unwrap_or_else(|| linger(h)).clamp(-13.0, 16.0);
    let h = (h * 20.0).round() / 20.0;
    let night_name = if held.is_some() { Theme::mall_pastel_95_night().name } else { chosen.live.clone() };
    let night = themes.iter().find(|t| t.name == night_name)?;
    let mut out = blend_at(chosen, night, h);
    if held.is_some() {
        // Blended, it carries the night's name in `live`, so its pictures
        // cross-fade as the Live theme's do.
        out.live = night.name.clone();
    }
    Some(out)
}

/// Mixes two themes: colours and amounts in between, words and switches
/// from whichever side `m` is nearer.
fn mix_value(a: &serde_json::Value, b: &serde_json::Value, m: f32) -> serde_json::Value {
    use serde_json::Value;
    match (a, b) {
        (Value::Number(x), Value::Number(y)) => {
            let (fx, fy) = (x.as_f64().unwrap_or(0.0), y.as_f64().unwrap_or(0.0));
            let v = fx + (fy - fx) * f64::from(m);
            if x.is_u64() && y.is_u64() {
                Value::from(v.round().max(0.0) as u64)
            } else if x.is_i64() && y.is_i64() {
                Value::from(v.round() as i64)
            } else {
                Value::from(v)
            }
        }
        (Value::Array(x), Value::Array(y)) if x.len() == y.len() => {
            Value::Array(x.iter().zip(y).map(|(p, q)| mix_value(p, q, m)).collect())
        }
        (Value::Object(x), Value::Object(y)) => {
            let mut out = serde_json::Map::new();
            for (k, v) in x {
                out.insert(
                    k.clone(),
                    match y.get(k) {
                        Some(w) => mix_value(v, w, m),
                        None if m < 0.5 => v.clone(),
                        None => continue,
                    },
                );
            }
            for (k, w) in y {
                if !x.contains_key(k) && m >= 0.5 {
                    out.insert(k.clone(), w.clone());
                }
            }
            Value::Object(out)
        }
        _ => {
            if m < 0.5 {
                a.clone()
            } else {
                b.clone()
            }
        }
    }
}

/// `day` turned `m` of the way into `night`, with the sky's colour for
/// the sun's height that gives `m` (see [`blend_at`]).
pub fn blend(day: &Theme, night: &Theme, m: f32) -> Theme {
    let m = m.clamp(0.0, 1.0);
    let tint = if m > 0.0 && m < 1.0 {
        sky_tint(elevation_for_mix(m))
    } else {
        None
    };
    blend_with(day, night, m, tint)
}

/// The live theme with the sun `h` degrees up (negative below the
/// horizon): day into night as `sun::night_mix` says, tinted by the sky's
/// stage there (`sky_tint`).
pub fn blend_at(day: &Theme, night: &Theme, h: f64) -> Theme {
    blend_with(day, night, sun::night_mix(h), sky_tint(h))
}

/// What the live theme `day` (turning into `night`) looks like with the
/// sun `h` degrees up: for previews and tests.
pub fn preview(day: &Theme, night: &Theme, h: f64) -> Theme {
    blend_at(day, night, h)
}

/// A spectrum's stops darkest first: a light theme lists its own pale to
/// dark, a dark one dark to bright, and blending the two stop by stop
/// would mix the ends together into grey.
fn dark_first(stops: &mut [[u8; 3]]) {
    if stops.len() >= 2 && rel_lum(stops[0]) > rel_lum(stops[stops.len() - 1]) {
        stops.reverse();
    }
}

fn blend_with(day: &Theme, night: &Theme, m: f32, tint: Option<([u8; 3], f32)>) -> Theme {
    let (mut day_s, mut night_s) = (day.clone(), night.clone());
    dark_first(&mut day_s.spectrum);
    dark_first(&mut night_s.spectrum);
    let (day_ref, night_ref) = (day, night);
    let (day, night) = (&day_s, &night_s);
    let mut out = match (serde_json::to_value(day), serde_json::to_value(night)) {
        (Ok(a), Ok(b)) => {
            serde_json::from_value(mix_value(&a, &b, m)).unwrap_or_else(|_| day.clone())
        }
        _ => day.clone(),
    };
    if m <= 0.0 {
        out.spectrum = day_ref.spectrum.clone();
    } else if m >= 1.0 {
        out.spectrum = night_ref.spectrum.clone();
    }
    if let Some(tint) = tint {
        dusk(&mut out, day, night, tint);
    }
    out.name = day.name.clone();
    out.live = day.live.clone();
    out.live_mix = m;
    out.live_blended = true;
    out
}

/// The sun's height (degrees) at which `sun::night_mix` gives `m`.
fn elevation_for_mix(m: f32) -> f64 {
    let (mut hi, mut lo) = (20.0f64, -20.0f64);
    for _ in 0..40 {
        let mid = 0.5 * (hi + lo);
        if sun::night_mix(mid) < m {
            hi = mid;
        } else {
            lo = mid;
        }
    }
    0.5 * (hi + lo)
}

/// The sky's stages by the sun's height (degrees): its colour and how
/// strongly it tints the grounds. Golden hour as the sun gets low, sunset
/// round the horizon, blue hour and twilight below it; none in full day
/// (15 up) or full night (12 below). The same at dawn.
const SKY: [(f64, [u8; 3], f32); 8] = [
    (15.0, [255, 196, 104], 0.0),
    // Golden hour: warm gold.
    (8.0, [255, 190, 96], 0.42),
    // The sun low: amber going orange.
    (2.5, [255, 146, 84], 0.42),
    // Sunset: rosy orange.
    (-1.0, [246, 112, 128], 0.46),
    // After it: mauve.
    (-4.0, [184, 100, 172], 0.42),
    // Blue hour: purple-blue.
    (-7.0, [100, 100, 206], 0.42),
    // Twilight: deep indigo going into night.
    (-10.0, [62, 52, 146], 0.26),
    (-12.0, [40, 32, 100], 0.0),
];

/// The sky's colour and strength with the sun `h` degrees up, or None in
/// full day and full night.
pub fn sky_tint(h: f64) -> Option<([u8; 3], f32)> {
    if !h.is_finite() || h >= SKY[0].0 || h <= SKY[SKY.len() - 1].0 {
        return None;
    }
    let i = SKY
        .iter()
        .position(|s| s.0 <= h)
        .unwrap_or(SKY.len() - 1)
        .max(1);
    let (h0, c0, s0) = SKY[i - 1];
    let (h1, c1, s1) = SKY[i];
    let t = ((h0 - h) / (h0 - h1)).clamp(0.0, 1.0) as f32;
    let mut c = [0u8; 3];
    for k in 0..3 {
        c[k] = lerp(f32::from(c0[k]), f32::from(c1[k]), t).round() as u8;
    }
    let strength = lerp(s0, s1, t);
    (strength > 0.0).then_some((c, strength))
}

/// WCAG relative luminance of an sRGB colour.
fn rel_lum(c: [u8; 3]) -> f32 {
    let ch = |v: u8| {
        let v = f32::from(v) / 255.0;
        if v <= 0.040_45 {
            v / 12.92
        } else {
            ((v + 0.055) / 1.055).powf(2.4)
        }
    };
    0.2126 * ch(c[0]) + 0.7152 * ch(c[1]) + 0.0722 * ch(c[2])
}

/// WCAG contrast ratio of two colours (1..21).
pub fn contrast(a: [u8; 3], b: [u8; 3]) -> f32 {
    let (x, y) = (rel_lum(a), rel_lum(b));
    (x.max(y) + 0.05) / (x.min(y) + 0.05)
}

/// The least contrast the words keep against the grounds while the live
/// theme blends.
pub const LIVE_MIN_CONTRAST: f32 = 4.5;

/// Between day and night: the grounds take the sky's colour (`tint`)
/// rather than going grey, and the words take whichever side's colours
/// read against them (half-way colours would vanish into the half-way
/// ground); a ground that still reads too close to them is eased away
/// from them, keeping its hue.
fn dusk(out: &mut Theme, day: &Theme, night: &Theme, tint: ([u8; 3], f32)) {
    let (sky, glow) = tint;
    let warm = |c: &mut [u8; 3]| {
        for k in 0..3 {
            c[k] = lerp(f32::from(c[k]), f32::from(sky[k]), glow).round() as u8;
        }
    };
    for c in [
        &mut out.background,
        &mut out.panel,
        &mut out.panel_raised,
        &mut out.wave_background,
        &mut out.grid,
        &mut out.backdrop_top,
        &mut out.backdrop_bottom,
    ] {
        warm(c);
    }
    if let Some(c) = out.backdrop_mid.as_mut() {
        warm(c);
    }
    if let Some(c) = out.meander_bg.as_mut() {
        warm(c);
    }
    // The side whose words read better against the panel.
    let light = contrast(day.text, out.panel) >= contrast(night.text, out.panel);
    let words = if light { day } else { night };
    out.text = words.text;
    out.text_dim = words.text_dim;
    out.title_color = words.title_color;
    out.status_color = words.status_color;
    out.tab_active = words.tab_active;
    out.dark = !light;
    // Lighter under dark words, darker under light ones, until they read.
    let away: [u8; 3] = if light { [255, 255, 255] } else { [0, 0, 0] };
    let text = out.text;
    for c in [
        &mut out.background,
        &mut out.panel,
        &mut out.panel_raised,
        &mut out.wave_background,
    ] {
        let base = *c;
        let mut k = 0.0f32;
        while contrast(text, *c) < LIVE_MIN_CONTRAST && k < 1.0 {
            k = (k + 0.04).min(1.0);
            for i in 0..3 {
                c[i] = lerp(f32::from(base[i]), f32::from(away[i]), k).round() as u8;
            }
        }
    }
    // Dim words, values and links (the accents) and the waveform keep
    // their hue but go darker under dark words (lighter under light ones)
    // until they read against their ground.
    let toward: [u8; 3] = if light { [0, 0, 0] } else { [255, 255, 255] };
    // The waveform keeps one side's own colour (day violet and night mint
    // mixed would be grey), deepened toward a dark violet under dark words.
    let wave_side = if light { day } else { night };
    out.wave_peak = wave_side.wave_peak;
    out.wave_centre = wave_side.wave_centre;
    let wave_toward: [u8; 3] = if light { [58, 26, 150] } else { [255, 255, 255] };
    let (panel, raised, wave_bg) = (out.panel, out.panel_raised, out.wave_background);
    for (c, grounds, min) in [
        (&mut out.text_dim, vec![panel, raised], LIVE_DIM_CONTRAST),
        (&mut out.accent, vec![panel, raised], LIVE_ACCENT_CONTRAST),
        (&mut out.accent_alt, vec![panel, raised], LIVE_ACCENT_CONTRAST),
    ] {
        ease_until(c, &grounds, min, toward);
    }
    for c in [&mut out.wave_peak, &mut out.wave_centre] {
        ease_until(c, &[wave_bg], LIVE_WAVE_CONTRAST, wave_toward);
    }
}

/// The least contrast dim words keep at dusk.
pub const LIVE_DIM_CONTRAST: f32 = 3.5;
/// The least contrast accents (values, links, picked tabs) keep at dusk.
pub const LIVE_ACCENT_CONTRAST: f32 = 3.0;
/// The least contrast the waveform keeps against its ground at dusk.
pub const LIVE_WAVE_CONTRAST: f32 = 3.0;

/// `c` moved toward `toward` (black or white) until it has `min` contrast
/// against every ground, or as far as it goes.
fn ease_until(c: &mut [u8; 3], grounds: &[[u8; 3]], min: f32, toward: [u8; 3]) {
    let base = *c;
    let mut k = 0.0f32;
    while grounds.iter().any(|g| contrast(*c, *g) < min) && k < 1.0 {
        k = (k + 0.03).min(1.0);
        for i in 0..3 {
            c[i] = lerp(f32::from(base[i]), f32::from(toward[i]), k).round() as u8;
        }
    }
}

/// The sun's height (degrees) of the dusk the Live theme lingers at: rose
/// going mauve, just after sunset.
pub const DUSK_ELEVATION: f64 = -2.5;

/// The phases Mall Pastel '95 can be held at (Settings > Appearance >
/// Phase): saved key, name, and the sun's height (degrees) the Live theme
/// shows that look at.
pub const PHASES: [(&str, &str, f64); 9] = [
    ("day", "Day", 20.0),
    ("golden", "Golden Hour", 8.0),
    ("low", "Low Sun", 2.5),
    ("sunset", "Sunset", -1.0),
    ("dusk", "Dusk", DUSK_ELEVATION),
    ("mauve", "Mauve", -4.0),
    ("blue", "Blue Hour", -7.0),
    ("twilight", "Twilight", -10.0),
    ("night", "Night", -15.0),
];

/// The sun's height for a saved phase; None for day (the theme as it is)
/// or an unknown key.
pub fn phase_elevation(key: &str) -> Option<f64> {
    PHASES
        .iter()
        .find(|p| p.0 == key && p.0 != "day")
        .map(|p| p.2)
}

/// The phase's name for a saved key.
pub fn phase_name(key: &str) -> &'static str {
    PHASES.iter().find(|p| p.0 == key).map_or("Day", |p| p.1)
}

/// Whether `name` is the theme a phase applies to (plain Mall Pastel '95,
/// not Live, not Night).
pub fn takes_phase(name: &str) -> bool {
    name == Theme::mall_pastel_95().name
}

/// The sun's height as the Live theme shows it: within 10 degrees of
/// [`DUSK_ELEVATION`] it is drawn toward it, so the rose-and-mauve dusk
/// lasts longer than the sky's other stages; further out it is as it is.
pub fn linger(h: f64) -> f64 {
    const SPAN: f64 = 10.0;
    let d = h - DUSK_ELEVATION;
    if !d.is_finite() || d.abs() >= SPAN {
        return h;
    }
    DUSK_ELEVATION + d * (d.abs() / SPAN).powf(0.6)
}

/// The picture `name` as the live theme shows it now: its day and night
/// versions with how much of each (`opaque` pictures keep the day one
/// whole beneath; others fade it out). Not a live theme: just `name`.
pub fn layers(th: &Theme, name: &str, opaque: bool) -> Vec<(String, f32)> {
    let m = th.live_mix;
    if th.live.is_empty() || name.is_empty() {
        return vec![(name.to_string(), 1.0)];
    }
    let day = name.replace("night", "day").replace("moon", "sun");
    let night = name.replace("day", "night").replace("sun", "moon");
    if m <= 0.002 {
        vec![(day, 1.0)]
    } else if m >= 0.998 {
        vec![(night, 1.0)]
    } else {
        vec![(day, if opaque { 1.0 } else { 1.0 - m }), (night, m)]
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn dim_words_accents_and_the_wave_read_all_through_dusk() {
        let day = Theme::mall_pastel_95_live();
        let night = Theme::mall_pastel_95_night();
        let mut h = 15.0;
        while h > -12.5 {
            let t = blend_at(&day, &night, h);
            if sky_tint(h).is_some() {
                for g in [t.panel, t.panel_raised] {
                    assert!(contrast(t.text_dim, g) >= LIVE_DIM_CONTRAST - 0.05, "dim at {h}");
                    assert!(contrast(t.accent, g) >= LIVE_ACCENT_CONTRAST - 0.05, "accent at {h}");
                }
                assert!(
                    contrast(t.wave_peak, t.wave_background) >= LIVE_WAVE_CONTRAST - 0.05,
                    "wave at {h}"
                );
            }
            h -= 0.5;
        }
    }

    #[test]
    fn the_live_theme_lingers_at_dusk() {
        assert_eq!(linger(DUSK_ELEVATION), DUSK_ELEVATION);
        assert_eq!(linger(20.0), 20.0);
        assert_eq!(linger(-13.0), -13.0);
        // Rising all the way, with no jump at the edges of the span.
        let mut last = linger(-20.0);
        let mut h = -20.0;
        while h < 20.0 {
            h += 0.05;
            let v = linger(h);
            assert!(v >= last - 1e-9, "{h}");
            assert!((v - last).abs() < 0.2, "jump at {h}");
            last = v;
        }
        // Two degrees past sunset still looks like the dusk's middle.
        assert!((linger(DUSK_ELEVATION + 2.0) - DUSK_ELEVATION).abs() < 1.0);
    }

    #[test]
    fn the_live_theme_blends_its_colours_and_keeps_its_name() {
        let day = Theme::mall_pastel_95_live();
        let night = Theme::mall_pastel_95_night();
        let half = blend(&day, &night, 0.5);
        assert_eq!(half.name, day.name);
        assert_eq!(half.live, day.live);
        for k in 0..3 {
            let (a, b, m) = (
                day.selection[k] as i32,
                night.selection[k] as i32,
                half.selection[k] as i32,
            );
            assert!((m - (a + b) / 2).abs() <= 1, "{a} {b} {m}");
        }
        // The words read: they are one side's, not half-way.
        assert!(half.text == day.text || half.text == night.text);
        assert_eq!(blend(&day, &night, 0.0).background, day.background);
        assert_eq!(blend(&day, &night, 1.0).background, night.background);
    }

    fn dist(a: [u8; 3], b: [u8; 3]) -> f32 {
        (0..3)
            .map(|k| (f32::from(a[k]) - f32::from(b[k])).powi(2))
            .sum::<f32>()
            .sqrt()
    }

    #[test]
    fn dusk_passes_through_golden_hour_sunset_blue_hour_and_twilight() {
        let day = Theme::mall_pastel_95_live();
        let night = Theme::mall_pastel_95_night();
        let at = |h: f64| preview(&day, &night, h);
        // Full day and full night are the themes as they are.
        assert_eq!(at(30.0).background, day.background);
        assert_eq!(at(16.0).panel, day.panel);
        assert_eq!(at(-30.0).background, night.background);
        assert_eq!(at(-13.0).panel, night.panel);
        let stages = [
            (10.0, "golden hour"),
            (2.0, "sun low"),
            (-3.0, "sunset"),
            (-8.0, "blue hour"),
        ];
        let looks: Vec<Theme> = stages.iter().map(|(h, _)| at(*h)).collect();
        // Each stage clearly differs from the others and from day and night,
        // in the grounds (background and panels).
        let key = |t: &Theme| [t.background, t.panel, t.backdrop_top];
        let far = |a: &Theme, b: &Theme| {
            key(a)
                .iter()
                .zip(key(b).iter())
                .map(|(x, y)| dist(*x, *y))
                .fold(0.0f32, f32::max)
        };
        for (i, (h, name)) in stages.iter().enumerate() {
            assert!(
                far(&looks[i], &day) > 30.0,
                "{name} ({h}) vs day: {}",
                far(&looks[i], &day)
            );
            assert!(
                far(&looks[i], &night) > 30.0,
                "{name} ({h}) vs night: {}",
                far(&looks[i], &night)
            );
            for (j, (h2, name2)) in stages.iter().enumerate().skip(i + 1) {
                let d = far(&looks[i], &looks[j]);
                assert!(d > 30.0, "{name} ({h}) vs {name2} ({h2}): {d}");
            }
        }
        // And they have the sky's colours: warm gold, then orange, rosy at
        // sunset, purple-blue after.
        let bg = |t: &Theme| t.backdrop_top;
        let gold = bg(&looks[0]);
        assert!(gold[0] > gold[2] + 20, "golden hour is warm: {gold:?}");
        let tint = |h: f64| sky_tint(h).unwrap().0;
        assert!(tint(10.0)[1] > tint(2.0)[1], "gold, then more orange");
        let sunset = tint(-1.5);
        assert!(
            sunset[0] > sunset[1] + 80 && sunset[0] > sunset[2] + 60,
            "{sunset:?}"
        );
        let blue = tint(-8.0);
        assert!(blue[2] > blue[0] + 60 && blue[2] > blue[1] + 60, "{blue:?}");
        let blue_hour = bg(&looks[3]);
        assert!(
            blue_hour[2] > blue_hour[0],
            "blue hour is blue: {blue_hour:?}"
        );
        assert!(sky_tint(15.5).is_none() && sky_tint(-12.5).is_none());
    }

    #[test]
    fn the_words_read_all_through_dusk() {
        let day = Theme::mall_pastel_95_live();
        let night = Theme::mall_pastel_95_night();
        let mut h = 20.0;
        while h > -20.0 {
            let t = preview(&day, &night, h);
            for (what, g) in [
                ("panel", t.panel),
                ("background", t.background),
                ("raised", t.panel_raised),
            ] {
                let c = contrast(t.text, g);
                assert!(
                    c >= LIVE_MIN_CONTRAST - 0.01,
                    "at {h}: text on {what} {c:.2}"
                );
            }
            assert!(t.text == day.text || t.text == night.text, "{h}");
            h -= 0.25;
        }
    }

    #[test]
    fn the_blend_by_mix_matches_the_blend_by_height() {
        let day = Theme::mall_pastel_95_live();
        let night = Theme::mall_pastel_95_night();
        for h in [5.0, 0.0, -3.0, -8.0] {
            let m = sun::night_mix(h);
            let a = blend(&day, &night, m);
            let b = blend_at(&day, &night, h);
            assert!(dist(a.background, b.background) <= 2.0, "{h}");
        }
    }

    #[test]
    fn layers_cross_fade_day_and_night_pictures() {
        let mut th = Theme::mall_pastel_95_live();
        th.live_mix = 0.25;
        let l = layers(&th, "mall-day-neon", false);
        assert_eq!(l[0], ("mall-day-neon".to_string(), 0.75));
        assert_eq!(l[1], ("mall-night-neon".to_string(), 0.25));
        assert_eq!(layers(&th, "mall-sun", true)[1].0, "mall-moon");
        let plain = Theme::mall_pastel_95();
        assert_eq!(
            layers(&plain, "mall-day-neon", false),
            vec![("mall-day-neon".to_string(), 1.0)]
        );
    }

    #[test]
    fn shown_blends_live_themes_and_holds_phases() {
        let themes = Theme::builtins();
        let live = Theme::mall_pastel_95_live();
        let night = Theme::mall_pastel_95_night();
        let day = shown(&live, &themes, 30.0, None).unwrap();
        assert!(day.live_blended && day.live_mix < 0.01);
        assert_eq!(day.panel, live.panel);
        let dark = shown(&live, &themes, -30.0, None).unwrap();
        assert!(dark.live_mix > 0.99);
        assert_eq!(dark.panel, night.panel);
        assert_eq!(dark.name, live.name);
        // Mall Pastel '95 shows as it is by day, and held at a phase it
        // blends (and its pictures cross-fade, through `live`).
        let plain = Theme::mall_pastel_95();
        assert!(shown(&plain, &themes, -30.0, None).is_none());
        let held = shown(&plain, &themes, 30.0, phase_elevation("night")).unwrap();
        assert_eq!(held.panel, night.panel);
        assert_eq!(held.live, night.name);
        assert_eq!(layers(&held, &plain.columns, true)[0].0, "mall-night");
        assert!(shown(&Theme::analog(), &themes, -30.0, phase_elevation("night")).is_none());
        for (key, _, h) in PHASES {
            let t = blend_at(&plain, &night, h);
            assert!(contrast(t.text, t.panel) >= LIVE_MIN_CONTRAST - 0.01, "{key}");
        }
        assert_eq!(phase_elevation("day"), None);
        assert_eq!(phase_name("blue"), "Blue Hour");
    }
}
