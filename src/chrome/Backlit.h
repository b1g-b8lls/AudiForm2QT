// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.
#pragma once

#include <QColor>
#include <QPointF>
#include <QRectF>
#include <QString>

class QPainter;
class QWidget;

// The `backlit` chrome (the Analog theme's buttons), after upstream's
// backlit.rs: the illuminated plastic push-buttons of 1970s studio gear.
// Each is a translucent, smoky cap in a dark bezel with a gloss across its
// top; off, a faint warm glow; on (or held down), lit from behind in its
// colour, casting a little light around it.
namespace Backlit {

// The current theme's chrome is `backlit`.
bool on();

// One cap in `rect`. `lit` is the colour it glows (invalid: off), `hover`
// 0 to 1 warms an unlit cap, `down` sinks it, `tint` is the theme's accent.
// Returns the legend's colour; `centre` gets where the legend goes.
QColor paintCap(QPainter &p, const QRectF &rect, const QColor &lit, double hover, bool down, const QColor &tint,
                QPointF *centre = nullptr);

// The style sheet for the other buttons in the same plastic (upstream's
// backlit::visuals): a smoky cap, warmer on hover, lit while pressed or
// on. Empty unless the chrome is on.
QString styleSheet();

// Draws transport button `button` (a QToolButton) as a cap from now on,
// while the chrome is on; it lights, when on, in the theme's colour
// `litKey` ("accent", "accent_alt" or "text", as upstream's transport).
void adopt(QWidget *button, const char *litKey);

} // namespace Backlit
