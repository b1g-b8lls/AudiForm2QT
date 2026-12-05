// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.
// Adapted from AudiForm 2's app/src/guide.rs (the pictures), © The Audiform2
// contributors, GPL-3.0-or-later: the Getting Started pages' small moving
// pictures, drawn with QPainter as upstream draws them with egui.
#pragma once

#include <QColor>
#include <QList>
#include <QRectF>
#include <QString>
#include <QStringList>

class QPainter;

namespace GuideScenes {

// The theme's colours the pictures use (upstream's Theme fields).
struct Colors {
    QColor background, panel, panelRaised, border, text, textDim, accent, accentAlt;
    QColor wavePeak, waveBackground, grid, selection, playhead;
    int selectionAlpha = 60;
    QColor meterMid;
    QList<QColor> trackColors;
    // Track keys (Mute, Solo, Record), as theme.rs's mute_key/solo_key/arm_key.
    QColor muteKey, soloKey, armKey;
    double motion = 1.0;
    // The current theme's (Theme::instance()), or the palette's for System.
    static Colors current();
    // Words on an accent-filled button (theme.rs's on_accent).
    QColor onAccent() const;
};

// Every scene's name, as upstream's Scene enum spells it ("Welcome"...).
QStringList names();

// Draws scene `name` in `r` at time `t` (seconds; 0 holds a still frame).
// `tr` translates the few words the pictures carry.
void draw(QPainter &p, const QRectF &r, const QString &name, const Colors &th, double t);

} // namespace GuideScenes
