// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.
#pragma once

#include <QCursor>
#include <QPoint>
#include <QString>
#include <optional>

// A theme's own mouse pointers (upstream's pointers.rs / hwcursor.rs: the
// `pointers` field, "glass", "phosphor" or "mall"), as real cursors.
//
// Once installed, every standard cursor a widget asks for (setCursor with
// a Qt::CursorShape, including Qt's own widgets: text fields, splitters,
// headers) is swapped app-wide for the theme's picture of that kind, and
// windows get the theme's arrow. A theme without pointers, or View >
// Theme Pointers turned off, puts the standard shapes back. Code that
// shows a cursor without a widget (an override cursor) asks `cursor()`.
namespace Pointers {

// What the pointer is showing (upstream's Kind).
enum class Kind { Arrow, Text, Ew, Ns, Nwse, Nesw, Grab, Grabbing, Busy, Move, TrimLeft, TrimRight };

// Watches the theme and every widget's cursor (once; later calls do nothing).
void install();
// The set the current theme brings and is in use ("" for none, or off).
QString activeSet();
// View > Theme Pointers: on unless turned off; saved between runs.
bool enabled();
void setEnabled(bool on);

// The kind upstream shows for a standard cursor shape (nullopt: the
// shape is left alone, as a blank or a picture of a widget's own).
std::optional<Kind> kindFor(Qt::CursorShape shape);
// Whether set `set` has a picture of `kind` (else it shows its arrow).
bool has(const QString &set, Kind kind);
// The kind's hotspot in the 1x picture's pixels (its arrow's when the
// set lacks it); (-1, -1) for no such set.
QPoint hotspot(const QString &set, Kind kind);
// Set `set`'s cursor for `kind`, at device pixel ratio `dpr`.
QCursor themed(const QString &set, Kind kind, qreal dpr);
// The cursor to show for `shape` now: the theme's, or the standard one.
QCursor cursor(Qt::CursorShape shape);

} // namespace Pointers
