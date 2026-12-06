// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.
// Adapted from AudiForm 2's app/src/marker.rs (and hud.rs's marker
// transport and mode buttons), © The Audiform2 contributors,
// GPL-3.0-or-later.
#pragma once

#include <QColor>
#include <QRectF>
#include <QString>

class QPainter;

// The `marker` chrome (a theme file's `"chrome": "marker"`; the namespace
// is MarkerChrome, as `Marker` is a file's marker): buttons drawn with
// felt-tip pens on paper. A button is a slightly crooked box,
// coloured in with diagonal pen strokes, its outline gone over by hand
// (the line swelling and thinning, its corners overshooting a little).
// Off, it's the paper colour with a dark outline; on, it's coloured in
// with the theme's accent (a transport button in its own colour) and its
// label in the paper colour, like hand-lettered signs. Each button keeps
// its own wobble (seeded by where it is), so nothing jitters.
namespace MarkerChrome {

// The current theme's chrome is `marker`.
bool on();

// A felt-tip box over `rect`: coloured in with `fill` (invalid: paper
// only) and outlined by hand in `ink`; `hover` 0 to 1 shades it.
void penBox(QPainter &p, const QRectF &rect, const QColor &fill, const QColor &paper, const QColor &ink, double hover);

// The style sheet for the rest in paper and ink (upstream's
// marker::visuals): flat paper fields and frames with a dark edge, square
// corners, selections in the accent with paper text. Empty unless the
// chrome is on. While it is, push buttons, tool buttons that show a box
// (the transport, the Waveform | Multitrack switch, checked ones) are
// drawn as pen boxes.
QString styleSheet();

} // namespace MarkerChrome
