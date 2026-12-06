// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.
#pragma once

#include <QColor>
#include <QPointF>
#include <QPolygonF>
#include <QRectF>
#include <QString>

#include "chrome/Hud.h"

class QImage;
class QPainter;
class QSizeF;

// The HUD's drawing, piece by piece, after upstream's hud.rs. Light is
// drawn additively (CompositionMode_Plus), as upstream's alpha-0 colours.
namespace HudPaint {

// The chrome's clock and the music, as one frame sees them.
struct Fx {
    double t = 0, level = 0, pulse = 0, clock = 0;
    bool hasPointer = false;
    QPointF pointer; // in the painted widget's coordinates
};
Fx currentFx(const QPointF &origin = {}); // ChromeFx now, pointer relative to `origin` (global)

// `c` at strength `k` (0..1), to be drawn with CompositionMode_Plus.
QColor light(const QColor &c, double k);
QColor mix(const QColor &a, const QColor &b, double t);
QColor withAlpha(const QColor &c, int a);

// The card outline: top-right and bottom-left corners cut by `cut`.
QPolygonF chamfer(const QRectF &r, double cut);

// The backdrop's still part: the gradient, then the picture (cover or
// tiled) and (`withVeil`) its veil. `picture` may be null.
void backdropBase(QPainter &p, const QRectF &rect, const Hud::Look &th, const QImage *picture, bool withVeil);
// The theme's gradient veiled over its picture.
void veil(QPainter &p, const QRectF &rect, const Hud::Look &th);
// The moving part over it: aurora, the grid.
void backdropLive(QPainter &p, const QRectF &rect, const Hud::Look &th, const Fx &fx);
// How fast the aurora's light moves at most, in the window's larger side
// per second of the theme's clock (its widest sway, 0.08, at 0.07 rad/s).
constexpr double kAuroraSpeed = 0.08 * 0.07;
// The vignette: edges falling into the dark.
void vignette(QPainter &p, const QRectF &rect, const Hud::Look &th);
// Where the theme's picture shows in `rect` (cover: cropped to fill), as a
// source rectangle of an image `size`.
QRectF coverSource(const QRectF &rect, const QSizeF &size);

// A card's glass, under its contents.
void glass(QPainter &p, const QRectF &rect, const Hud::Look &th);
// A card's edge, brackets, serial (0: none) and, focused, running light.
void frame(QPainter &p, const QRectF &rect, const Hud::Look &th, const Fx &fx, bool focused, int serial);
// How far outside its card a frame draws.
constexpr double kFrameReach = 4.0;
// The light under an active tab.
void tabLight(QPainter &p, const QRectF &rect, const Hud::Look &th, const Fx &fx, bool focused);
// CRT scan lines over `rect` (only `clip` of it painted) and the band of
// light rolling down; the band's rows in `band` (for updates).
void scanlines(QPainter &p, const QRectF &rect, const QRectF &clip, const Hud::Look &th, const Fx &fx);
QRectF scanBand(const QRectF &rect, const Hud::Look &th, const Fx &fx);
// The playhead laser.
void laser(QPainter &p, double x, double top, double bottom, const Hud::Look &th, const Fx &fx);

} // namespace HudPaint
