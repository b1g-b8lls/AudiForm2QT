// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.
#pragma once

#include <QColor>
#include <QList>
#include <QPair>
#include <QString>

class QMainWindow;
class QPainter;
class QRectF;
class QWidget;

// Theme styling beyond colours (upstream's skin.rs): what made the Mall
// Pastel '95 themes themselves, driven by the theme's fields so a theme
// file can use any of it.
//
// - columns down both edges of the window (`columns`, `column_width`,
//   `bars_full_width`, `realistic` marble)
// - a checkerboard strip over the menu bar (`checker`; glazed ceramic
//   tiles when `realistic`), a Greek key band under it (`meander_bg`,
//   `band_height`)
// - bars and tab strips on marble (`bar_picture`)
// - raised bevelled panels and buttons (`bevel`), the time display's own
//   face (`clock`), a transport button that is on (`button_on`), the
//   active tab's text (`tab_active`)
// - the sun and palm (or the moon) behind the editor's lanes (`lane_art`)
// - the theme's own title in the menu bar (`title_picture`, a neon sign
//   that hums and stutters by `neon_life`; or `title_text` with a `neon`
//   halo) and its line in the status bar (`status_text`)
// - the Waveform editor's selection shown inverted (`invert_selection`)
//
// A live theme's pictures cross-fade from day to night (`layers`).
namespace Skin {

// The theme scatters confetti over the lane art (the Mall themes).
bool confettiOn();

// The style sheet rules for the skin's bevels, bars, clock and tabs
// (appended to Chrome::styleSheet; empty when the theme has none).
QString styleSheet();

// Puts the columns, bands, title and status line on a main window. Call
// once after its menus, bars and docks exist.
void install(QMainWindow *window);

// Picture `name` as a live theme shows it now: its day and night versions
// with how much of each (`opaque` pictures keep the day one whole under
// the night's). Not a live theme: just `name`.
QList<QPair<QString, double>> layers(const QString &name, bool opaque);

// The theme's art behind the editor's lanes, painted into `view` (a part
// of the Waveform editor) just after its ground: top right of the editor,
// faint. `empty`: nothing open.
void paintLaneArt(QPainter &p, QWidget *view, bool empty);

// The Waveform editor shows the selection inverted.
bool invertSelection();

// A two-tone bevel round `rect` (light above and left, dark below and
// right; sunken swaps them), 2 px wide; nothing when the theme has none.
bool bevel(QPainter &p, const QRectF &rect, bool sunken);

} // namespace Skin
