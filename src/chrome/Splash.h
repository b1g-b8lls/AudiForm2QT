// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.
#pragma once

#include <QImage>
#include <QJsonObject>
#include <QRectF>
#include <QString>

class QPainter;

// Splash screens that belong to a theme (upstream's splash.rs, the
// theme's `splash`), shown in place of the standard boot sequence: a
// vaporwave sunset for the Mall themes ("mall-day", "mall-night"), deep
// water for Undercurrent ("undercurrent"), and for theme files lettering
// that pops up ("pop:<name>") or boils as hand-drawn lines do
// ("scribble:<name>"). Each runs `kLen` seconds. Everything draws at a
// given moment `t`, so a frame can be drawn without waiting for it.
namespace Splash {

constexpr double kLen = 2.8;

// Whether `splash` names one of these (else: the standard boot).
bool themed(const QString &splash);
// Draws theme `look`'s splash over `screen` at `t` seconds, at `fade`.
void paint(QPainter &p, const QRectF &screen, const QJsonObject &look, double t, double fade);

void mall(QPainter &p, const QRectF &screen, const QJsonObject &look, double t, double fade, bool night);
void undercurrent(QPainter &p, const QRectF &screen, const QJsonObject &look, double t, double fade);
void pop(QPainter &p, const QRectF &screen, const QJsonObject &look, double t, double fade, const QString &prefix,
         bool scribble);

// A theme picture by upstream's name ("water", "mall-day-shaft",
// "title-audiform"; built in under :/af2/themes), or a theme file's own
// ("letters-1.png", or a made-up name plus ".png") from theme `theme`'s
// file or the themes folder. Null when there is none. Kept once loaded.
QImage picture(const QString &name, const QString &theme = {});

} // namespace Splash
