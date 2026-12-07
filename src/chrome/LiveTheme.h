// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.
#pragma once

#include <QList>
#include <QPointF>
#include <QPair>
#include <QString>
#include <optional>

class Theme;

// Themes that follow the clock (upstream's mall_life Live and sun.rs):
// a theme with a `live` night (Mall Pastel '95 Live) turns into it at
// dusk and back at dawn, as the sun sets and rises where the user is
// (their coordinates, else the time zone's place), through the sky's stages; Mall Pastel '95 can
// be held at one of those phases instead (View > Theme > Phase). The
// blend itself is the Rust core's (af2_appcore live.rs): this works out
// the sun's height by the computer's clock and has the theme applied
// again whenever the look it shows moves on.
namespace LiveTheme {

// The sun's height (degrees) here and now; AF2_LIVE_ELEVATION overrides.
double elevation();

// Where the sun is worked out for (upstream's live_place, set in
// Preferences > Appearance > Live themes): the user's coordinates
// (latitude, longitude; north and east positive), or none for the time
// zone's place. Saved as "prefs/livePlace"; setting it applies a live
// theme again.
std::optional<QPointF> place();
void setPlace(std::optional<QPointF> latLon);
// The time zone's place and a few words on where it is ("your time zone
// (Berlin)"), whatever the user set.
QPointF zonePlace(QString *label = nullptr);
// "Today there: sunrise 7:41, sunset 16:12." at `latLon`.
QString todayThere(QPointF latLon);

// The phase Mall Pastel '95 is held at: its saved key ("day" for none).
QString phase();
void setPhase(const QString &key);
// Every phase: key and name, day first.
QList<QPair<QString, QString>> phases();
QString phaseName(const QString &key);
// Mall Pastel '95, the theme the phases apply to.
QString phaseTheme();
// True when theme `name` takes a phase.
bool takesPhase(const QString &name);

// The theme to apply for `name`: Mall Pastel '95 Night is Mall Pastel
// '95's Night phase (the phase is set as it is resolved). Then sets the
// sky in the core for applying it.
QString prepare(const QString &name);

// Checks the sky about twice a minute and applies the theme again when
// its look moved on (never mid-gesture: then on the next check).
void install(Theme *theme);

} // namespace LiveTheme
