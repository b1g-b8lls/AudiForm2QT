// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.
#pragma once

#include <QImage>
#include <QRectF>
#include <QList>
#include <QColor>
#include <QString>
#include <array>
#include <vector>

// The small lives of the Mall Pastel '95 themes (upstream's mall_life.rs):
// the neon sign (`neon_life`) hums, and now and then a letter stutters
// dark, or dies for a few seconds and buzzes back, as old signs do. Each
// letter's glow comes from `mall-neon-letters.png`; while a letter's level
// changes the sign is rebuilt (a small picture) with its letters dimmed.
// (The confetti and the fountain light are the HUD's.)
class QPainter;

namespace MallLife {

// How lit each part of the sign is at `t` seconds: swooshes, A, u, d,
// i-f, o, r, m. `life` 0..1: how often and how deep it stutters.
std::array<float, 8> letterLevels(double t, float life);

// The hum: a slow breath and a faint buzz (multiplies the whole sign).
float hum(double t, float life);

// A neon sign picture with its letters lit by levels.
class Sign {
public:
    // Loads sign `picture` (":/af2/themes/<name>.png") and the letter map;
    // false when either is missing or they differ in size.
    bool load(const QString &name);
    bool loaded() const { return !m_rgba.isNull(); }
    const QString &name() const { return m_name; }
    // The sign with its parts lit as `levels` say (rebuilt only when they
    // change). Unlit, the glow goes but the glass tube stays, dim.
    const QImage &image(const std::array<float, 8> &levels);

private:
    QString m_name;
    QImage m_rgba, m_out;
    std::vector<std::array<quint8, 8>> m_weight;
    std::array<float, 8> m_shown{};
};

// Pastel shapes (squiggles, triangles, rings, dot grids, half moons)
// drifting over `rect` at `t` seconds, `amount` 0..1, in the theme's
// track colours (upstream's mall_life::confetti).
void confetti(QPainter &p, const QRectF &rect, const QList<QColor> &colors, bool dark, double t, double amount);

// How bright the fountain's light is at (x, y) at `t` seconds.
float fountainLight(float x, float y, float t);
// Light off a fountain playing over `rect` (the glazed tiles), `amount`
// 0..1, with a glint or two (upstream's mall_life::fountain).
void fountain(QPainter &p, const QRectF &rect, double t, double amount);

} // namespace MallLife
