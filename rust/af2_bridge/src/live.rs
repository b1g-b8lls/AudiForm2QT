// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.

//! Live themes through the bridge (upstream's mall_life Live): the sun's
//! height for the Live themes now, and the height and Mall Pastel '95
//! phase the themes are shown for (`themes.rs` blends a live theme into
//! its night by them when it is applied). The Qt side (src/Theme.cpp)
//! checks now and then and applies the theme again when the sky moved.

use std::sync::Mutex;

use af2_appcore::live;
use af2_appcore::theme::{load_all, user_dir, Theme};

/// The sun's height and the held phase's key the themes show for.
static SKY: Mutex<(f64, String)> = Mutex::new((90.0, String::new()));

fn phase_of(key: &str) -> Option<f64> {
    live::phase_elevation(key)
}

/// The sun's height (degrees) for the Live themes at `unix` seconds, the
/// clock `offset_min` from UTC, in time zone `zone` (IANA name) or
/// `windows_key` (its Windows zone); `AF2_LIVE_ELEVATION` overrides.
pub fn theme_sun_elevation(unix_secs: f64, offset_min: f64, zone: &str, windows_key: &str) -> f64 {
    live::elevation_now(unix_secs, offset_min, zone, windows_key, None)
}

/// Shows the themes for the sun `elevation` degrees up, and Mall Pastel
/// '95 held at `phase` ("day", "dusk", "night"... as upstream saves it).
pub fn theme_set_sky(elevation: f64, phase: &str) {
    if let Ok(mut s) = SKY.lock() {
        *s = (elevation, phase.to_string());
    }
}

/// What theme `name` shows as with the sun `elevation` up and `phase`:
/// the sun's height its blend is for (to a quarter degree: apply
/// again when it changes), or NaN when it shows as it is.
pub fn theme_live_key(data: &str, name: &str, elevation: f64, phase: &str) -> f64 {
    let all = load_all(&user_dir(std::path::Path::new(data)));
    let Some(t) = all.iter().find(|t| t.name == name) else { return f64::NAN };
    let held = phase_of(phase).filter(|_| live::takes_phase(&t.name));
    if held.is_none() && (t.live.is_empty() || live::takes_phase(&t.name)) {
        return f64::NAN;
    }
    // Quarter degrees: the whole app is restyled each time it changes, so
    // not for every twentieth (a few minutes apart at dusk).
    let h = held.unwrap_or_else(|| live::linger(elevation)).clamp(-13.0, 16.0);
    (h * 4.0).round() / 4.0
}

/// Theme `t` (from the list `all`) as it shows now: a live theme (or Mall
/// Pastel '95 held at a phase) blended for the sky set by `theme_set_sky`.
pub fn as_shown(t: Theme, all: &[Theme]) -> Theme {
    let (h, phase) = SKY.lock().map(|s| s.clone()).unwrap_or((90.0, String::new()));
    live::shown(&t, all, h, phase_of(&phase)).unwrap_or(t)
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn live_keys_follow_the_sun_and_the_phase() {
        let data = std::env::temp_dir().join(format!("af2qt-live-{}", std::process::id()));
        let data = data.to_string_lossy();
        let live_name = Theme::mall_pastel_95_live().name;
        let day_name = Theme::mall_pastel_95().name;
        assert!(theme_live_key(&data, "Analog", -5.0, "night").is_nan());
        assert!(theme_live_key(&data, &day_name, -5.0, "day").is_nan());
        assert_eq!(theme_live_key(&data, &day_name, 40.0, "night"), -13.0);
        assert_eq!(theme_live_key(&data, &live_name, 40.0, "night"), 16.0);
        let all = Theme::builtins();
        let night = Theme::mall_pastel_95_night();
        theme_set_sky(40.0, "night");
        let held = as_shown(Theme::mall_pastel_95(), &all);
        assert_eq!(held.panel, night.panel);
        assert!(held.live_blended);
        theme_set_sky(90.0, "");
    }
}
