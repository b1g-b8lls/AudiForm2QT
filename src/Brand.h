// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.
#pragma once

#include <QColor>
#include <QIcon>
#include <QPixmap>
#include <QRectF>
#include <QString>

class QPainter;

// AudiForm 2's own artwork, as upstream draws it: the mark (hud.rs
// logo_mark, the drawing assets/logo/audiform2-mark.svg is made from) and
// the window's icon in the theme's colours (app_icon.rs, from the masks
// and theme pictures in assets/icon, built in under :/af2).
namespace Brand {

// What the artwork takes from the theme.
struct Look {
    bool system = true; // the desktop's own colours: upstream's own icon
    QString icon;       // a theme's own icon picture ("solar", ...), or ""
    QByteArray iconData; // a theme file's own icon picture's bytes, or empty
    QColor background, panel, text, accent, accentAlt;
};

// Paints the mark into the square `r` in `accent` and `accentAlt`.
// `pulse` (0..1, upstream's Fx::pulse) jolts the slices on a beat.
// `reveal` (0..1) builds it up, as the boot sequence shows it: everything
// fades in with it and the laser fires out once it is past 0.3.
void paintMark(QPainter &p, const QRectF &r, const QColor &accent, const QColor &accentAlt, double pulse = 0.0,
               double reveal = 1.0);
// The mark, `px` square, at device pixel ratio `dpr`.
QPixmap mark(int px, const QColor &accent, const QColor &accentAlt, qreal dpr = 1.0);

// Upstream's Fx level follower (hud.rs Fx::update): the output level
// smoothed, and `pulse` jumping to 1 on a transient, then decaying.
struct Beat {
    double level = 0, avg = 0, since = 0, pulse = 0;
    // Advances `dt` seconds with the output's louder side at `peak`
    // (linear), reacting by the theme's `reactive` (0 = not at all).
    void step(double dt, double peak, double reactive);
};

// The window's icon for a theme, at every size upstream draws: the
// theme's own picture, else the masks painted in its colours (the System
// theme: upstream's own Zero Point icon).
QIcon appIcon(const Look &look);
// One size of it (tests).
QImage appIconImage(const Look &look, int size);

} // namespace Brand
