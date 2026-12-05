// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.
// Adapted from AudiForm 2's app/src/theme.rs (readable, over) and
// app/src/mall_life.rs (contrast), © The Audiform2 contributors,
// GPL-3.0-or-later.
#pragma once

#include <QColor>
#include <QList>
#include <algorithm>
#include <cmath>
#include <limits>

// Words drawn straight on a picture (the dB and Hz scales) take the
// first of the theme's colours that reads on what is under them.
namespace Readable {

// The contrast normal text wants against its ground (WCAG AA).
constexpr double kText = 4.5;

inline double luminance(const QColor &c) {
    auto lin = [](double v) { return v <= 0.03928 ? v / 12.92 : std::pow((v + 0.055) / 1.055, 2.4); };
    return 0.2126 * lin(c.redF()) + 0.7152 * lin(c.greenF()) + 0.0722 * lin(c.blueF());
}

// WCAG contrast ratio of two colours (1..21).
inline double contrast(const QColor &a, const QColor &b) {
    const double x = luminance(a), y = luminance(b);
    return (std::max(x, y) + 0.05) / (std::min(x, y) + 0.05);
}

// What `ground` looks like with `c` (and its alpha) painted over it.
inline QColor over(const QColor &ground, const QColor &c) {
    const double a = c.alphaF();
    auto mix = [a](int g, int v) { return std::clamp(int(std::lround(v * a + g * (1 - a))), 0, 255); };
    return QColor(mix(ground.red(), c.red()), mix(ground.green(), c.green()), mix(ground.blue(), c.blue()));
}

// The first of `picks` that reads at least `min`:1 on every one of
// `grounds`; when none does, the one that reads best, taken toward white
// or black (whichever has more room) until it does.
inline QColor pick(const QList<QColor> &grounds, const QList<QColor> &picks, double min = kText) {
    auto worst = [&](const QColor &p) {
        double w = std::numeric_limits<double>::infinity();
        for (const QColor &g : grounds)
            w = std::min(w, contrast(p, g));
        return w;
    };
    QColor best = picks.isEmpty() ? QColor(Qt::black) : picks.first();
    double bestW = -1;
    for (const QColor &p : picks) {
        const double w = worst(p);
        if (w >= min)
            return p;
        if (w > bestW) {
            best = p;
            bestW = w;
        }
    }
    const QColor away = worst(Qt::white) >= worst(Qt::black) ? QColor(Qt::white) : QColor(Qt::black);
    QColor out = best;
    for (int k = 1; k <= 10; ++k) {
        const double t = k / 10.0;
        out = QColor::fromRgbF(best.redF() + (away.redF() - best.redF()) * t,
                               best.greenF() + (away.greenF() - best.greenF()) * t,
                               best.blueF() + (away.blueF() - best.blueF()) * t);
        if (worst(out) >= min)
            break;
    }
    return out;
}

} // namespace Readable
