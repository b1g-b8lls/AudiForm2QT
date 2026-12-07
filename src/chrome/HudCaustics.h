// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.
#pragma once

#include <QColor>
#include <QImage>
#include <QSize>
#include <QVector>

// Caustics (upstream's caustics.rs, its CPU copy): the moving light on the
// floor of shallow water, over the theme's picture. Two cellular (Voronoi)
// nets drift different ways; their edges, the junctions where three cells
// meet and the places the nets cross add to one heat, masked so lone lines
// drop out, in four hard steps, coloured through a ramp from the theme's two
// colours. Worked out in chunky pixels a few rows a tick, then stretched over
// the window and added.
class HudCaustics {
public:
    struct Job {
        QSize size;
        double stepX = 1, stepY = 1, t = 0, strength = 0;
        QColor a, b;
        bool operator==(const Job &o) const {
            return size == o.size && stepX == o.stepX && stepY == o.stepY && t == o.t && strength == o.strength &&
                   a == o.a && b == o.b;
        }
    };

    // Asks for the light over an `area` (logical pixels) at time `t`;
    // works out up to `budget` pixels of it. True when a new image is in.
    bool advance(QSizeF area, double t, double strength, const QColor &a, const QColor &b, bool pixel, int budget);
    // The last finished image (premultiplied, to be added), or null.
    const QImage &image() const { return m_image; }
    void clear();

    // One whole image at once (tests).
    static QImage render(const Job &job);
    // --- p2-motion: rows from..to of `job`'s image into `out` (its size),
    // for drawing it a band per core (the splash).
    static void renderRows(const Job &job, int from, int to, QImage &out) { rows(job, from, to, out); }
    // --- end p2-motion

private:
    static void rows(const Job &job, int from, int to, QImage &out);
    QImage m_image, m_pending;
    Job m_shown, m_job;
    bool m_hasShown = false, m_busy = false;
    int m_row = 0;
};
