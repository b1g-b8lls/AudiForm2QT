// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.

//! Live themes through the bridge (upstream's mall_life Live): the sun's
//! height for the Live themes now, and the height and Mall Pastel '95
//! phase the themes are shown for (`themes.rs` blends a live theme into
//! its night by them when it is applied). The Qt side (src/Theme.cpp)
//! checks now and then and applies the theme again when the sky moved.

use std::sync::Mutex;

use af2_appcore::{live, sun};
use af2_appcore::theme::{load_all, user_dir, Theme};

/// The sun's height and the held phase's key the themes show for.
static SKY: Mutex<(f64, String)> = Mutex::new((90.0, String::new()));

fn phase_of(key: &str) -> Option<f64> {
    live::phase_elevation(key)
}

/// The sun's height (degrees) for the Live themes at `unix` seconds, the
/// clock `offset_min` from UTC, in time zone `zone` (IANA name) or
/// `windows_key` (its Windows zone); `AF2_LIVE_ELEVATION` overrides.
/// At the user's place when they set one (`theme_set_place`).
pub fn theme_sun_elevation(unix_secs: f64, offset_min: f64, zone: &str, windows_key: &str) -> f64 {
    let user = PLACE.lock().map(|p| *p).unwrap_or(None);
    live::elevation_now(unix_secs, offset_min, zone, windows_key, user)
}

/// The user's coordinates for the sun (upstream's `live_place`), if set.
static PLACE: Mutex<Option<[f64; 2]>> = Mutex::new(None);

/// Works the sun out at `lat`, `lon` (`on`), else where the time zone is.
pub fn theme_set_place(on: bool, lat: f64, lon: f64) {
    let p = (on && lat.is_finite() && lon.is_finite()).then(|| [lat.clamp(-90.0, 90.0), lon.clamp(-180.0, 180.0)]);
    if let Ok(mut s) = PLACE.lock() {
        *s = p;
    }
}

/// The time zone's place, for Preferences ("Follow the sun where ...").
pub fn theme_sun_place(offset_min: f64, zone: &str, windows_key: &str) -> crate::ffi::SunPlace {
    let (lat, lon, label) = sun::place(None, offset_min, zone, windows_key);
    crate::ffi::SunPlace { lat, lon, label }
}

/// Today's sunrise and sunset at `lat`, `lon`, in upstream's words.
pub fn theme_sun_today(lat: f64, lon: f64, unix_secs: f64, offset_min: f64) -> String {
    match sun::rise_and_set(lat, lon, unix_secs, offset_min) {
        (Some(r), Some(s)) => {
            format!("Today there: sunrise {}, sunset {}.", sun::clock_text(r), sun::clock_text(s))
        }
        (None, None) if sun::elevation(lat, lon, unix_secs) > 0.0 => "Today there: the sun doesn't set.".into(),
        (None, None) => "Today there: the sun doesn't rise.".into(),
        (Some(r), None) => format!("Today there: sunrise {}, no sunset.", sun::clock_text(r)),
        (None, Some(s)) => format!("Today there: no sunrise, sunset {}.", sun::clock_text(s)),
    }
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

    // --- p2-motion
    #[test]
    fn the_users_place_moves_the_sun() {
        if std::env::var_os("AF2_LIVE_ELEVATION").is_some() {
            return;
        }
        // Midsummer noon (UTC): day near the North Pole, night near the South.
        let noon = 1_782_043_200.0;
        theme_set_place(true, 89.0, 0.0);
        assert!(theme_sun_elevation(noon, 0.0, "Europe/London", "") > 20.0);
        theme_set_place(true, -89.0, 0.0);
        assert!(theme_sun_elevation(noon, 0.0, "Europe/London", "") < -20.0);
        theme_set_place(false, 0.0, 0.0);
        let zone = theme_sun_place(0.0, "Europe/London", "");
        assert!(zone.label.starts_with("your "), "{}", zone.label);
        assert_eq!(theme_sun_today(89.0, 0.0, noon, 0.0), "Today there: the sun doesn't set.");
        assert_eq!(theme_sun_today(-89.0, 0.0, noon, 0.0), "Today there: the sun doesn't rise.");
        assert!(theme_sun_today(39.74, -104.99, noon, -360.0).starts_with("Today there: sunrise "));
    }
    // --- end p2-motion
}
