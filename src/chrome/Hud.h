// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.
#pragma once

#include <QColor>
#include <QString>

class QMainWindow;
class QPainter;

// Upstream's glass HUD (hud.rs): the drawn themes' default look. A living
// backdrop behind everything (the theme's gradient, its picture with wind
// and caustic light, drifting aurora, a perspective / hex / dot / line grid
// that wakes near the pointer, the vignette), the panels as chamfered glass
// over it, each framed with HUD brackets and a serial (a light running round
// the focused one), the light under the active tabs, CRT scanlines over it
// all, and the laser playhead. Nothing for the System theme, nor for the
// Grey Desktop '95 chrome.
namespace Hud {

// The theme's look as the HUD draws it (from Theme::look()).
struct Look {
    bool on = false;      // a drawn theme, not win95
    QColor background, panel, panelRaised, border, text, textDim, accent, accentAlt, playhead;
    QColor top, mid, bottom, gridGlow; // mid invalid: two stops
    QString gridStyle, picture;
    double gridStrength = 0, glass = 1, chamfer = 0, scanlines = 0, motion = 0, reactive = 0;
    double pictureTile = 0, pictureVeil = 0, vignette = 0, caustics = 0, wind = 0, glow = 0;
    bool brackets = false;
    bool bevel = false; // a skinned (bevelled) theme: its panels are the skin's
    QColor bevelShadow; // --- p2-look: its panels' one-point hard shadow
    bool mall = false;  // Mall Pastel '95: a directory sign for the serial
    bool pixel = false;
};
const Look &look();

// True while the HUD draws (a drawn theme that is not win95).
bool on();

// The style sheet rules that turn the panels to glass (appended to
// Chrome::styleSheet; empty when the HUD is off).
QString styleSheet();

// Puts the backdrop under and the frames and scanlines over a main
// window's panels. Call once after its docks exist.
void install(QMainWindow *window);

// The laser playhead at `x` from `top` to `bottom`; false when the HUD is
// off (draw a plain line then).
bool laser(QPainter &p, double x, double top, double bottom);

} // namespace Hud
