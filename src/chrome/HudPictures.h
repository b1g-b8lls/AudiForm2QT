// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.
#pragma once

#include <QImage>
#include <QRectF>
#include <QString>

class QPainter;

// The pictures a theme puts behind everything (upstream's pictures.rs) and
// the wind in them (wind.rs).
namespace HudPictures {

// Picture `name`: a built-in one (":/af2/themes/<name>.jpg|.png"), one the
// theme file carries in its `assets`, or a file beside the user's themes.
// Decoded once and kept. Null when there is none.
QImage picture(const QString &name);

// Wind in a picture: the picture split once into the still canopy (its
// small bright details softened away) and the tips (just those details),
// which flutter a few pixels and twinkle in patches.
class Wind {
public:
    // Makes the layers for `source` (scaled to at most `width` wide).
    void prepare(const QImage &source, int width);
    bool ready() const { return !m_canopy.isNull(); }
    const QImage &canopy() const { return m_canopy; }
    // The tips over `target`, showing `source` (a rectangle of the
    // picture, in its own pixels), in a wind of `wind` at `t` seconds.
    void drawTips(QPainter &p, const QRectF &target, const QRectF &source, double wind, double t) const;
    void clear();

private:
    QImage m_canopy, m_tips;
    double m_scale = 1; // layer pixels per source picture pixel
};

// Smooth value noise in -1..1 (upstream's splash::value_noise).
double valueNoise(double x, double y, quint32 seed);

} // namespace HudPictures
