// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.
#pragma once

#include <QByteArray>
#include <QString>

namespace af2 {
class Editor;
}

// Start-up jingles (upstream's jingles.rs): each theme names one (its
// `jingle`), played once as its splash or boot sequence starts, through
// the engine's output as a one-shot chime. Built-in ones are upstream's
// FLACs (:/af2/jingles); a theme file can bring its own ("x.flac", .wav,
// .ogg, .mp3) in its "assets" or beside it in the themes folder. A
// skipped splash fades it out in `kSkipFade`.
namespace Jingles {

// How quickly a skipped splash (and its jingle) fades out (seconds).
constexpr double kSkipFade = 0.15;
// The jingle volume's default (dB), as upstream's.
constexpr double kDefaultDb = -22.5;

struct Sound {
    QByteArray bytes;
    QString ext; // "flac", "wav", "ogg", "mp3"
};
// Jingle `name`'s encoded bytes: a built-in one, or theme `theme`'s own
// file (empty bytes for none).
Sound sound(const QString &name, const QString &theme);
// Frames it decodes to (0: none, or it will not decode).
quint64 frames(const QString &name, const QString &theme);

// The preferences (Edit > Preferences > General > Start-up): splash
// screens at start-up, the jingle with them, and its level.
bool splashesOn();
bool jingleOn();
double jingleDb();

// Whether a jingle plays at start-up: splash screens and jingles both on,
// the theme has one, and this is not a self-screenshot run.
bool shouldPlay(bool splashes, bool jingle, const QString &themeJingle, bool screenshot);
// Whether this is a self-screenshot run (`--screenshot`, AF2_SCREENSHOT),
// which stays silent.
bool screenshotRun();
void setScreenshotRun(bool on);

// The current theme's jingle name ("system" for the System theme).
QString currentName();
// Plays the current theme's jingle at start-up if it is to play; true
// when it went to the engine.
bool playStartup(af2::Editor &editor);
// Plays jingle `name` (theme `theme`'s) at `db` now, whatever the
// preferences (Preferences' Play button); true when it went to the engine.
bool play(af2::Editor &editor, const QString &name, const QString &theme, double db);
// Fades the jingle playing (a skipped splash).
void fade(af2::Editor &editor, double secs = kSkipFade);

} // namespace Jingles
