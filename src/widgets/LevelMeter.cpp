// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.
#include "widgets/LevelMeter.h"

#include <QPainter>
#include <algorithm>
#include <cmath>

namespace {
constexpr double kFloorDb = -60.0;
constexpr double kFallPerTick = 1.2; // dB per ~16 ms tick, ~75 dB/s
constexpr int kHoldTicks = 60;       // ~1 s

double toDb(float linear) { return linear > 1e-6f ? 20.0 * std::log10(linear) : -120.0; }
double fraction(double db) { return std::clamp((db - kFloorDb) / -kFloorDb, 0.0, 1.0); }
} // namespace

LevelMeter::LevelMeter(QWidget *parent) : QWidget(parent) {
    setToolTip(tr("Output peak level"));
}

void LevelMeter::feed(Channel &c, float linear) {
    const double db = toDb(linear);
    c.db = std::max(db, c.db - kFallPerTick);
    if (db >= c.holdDb) {
        c.holdDb = db;
        c.holdTicks = kHoldTicks;
    } else if (--c.holdTicks <= 0) {
        c.holdDb = std::max(c.db, c.holdDb - kFallPerTick);
    }
}

void LevelMeter::setLevels(float left, float right) {
    const double before[2] = {m_ch[0].db, m_ch[1].db};
    feed(m_ch[0], left);
    feed(m_ch[1], right);
    if (before[0] > -120.0 || before[1] > -120.0 || m_ch[0].db > -120.0 || m_ch[1].db > -120.0)
        update();
}

void LevelMeter::paintEvent(QPaintEvent *) {
    QPainter p(this);
    const QPalette &pal = palette();
    const QRectF r = QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5);
    p.fillRect(r, pal.color(QPalette::Base));
    p.setPen(pal.color(QPalette::Mid));
    p.drawRect(r);

    const double barH = (r.height() - 3) / 2.0;
    for (int i = 0; i < 2; ++i) {
        const Channel &c = m_ch[i];
        const QRectF lane(r.left() + 1, r.top() + 1 + i * (barH + 1), r.width() - 2, barH);
        const double f = fraction(c.db);
        QColor fill = c.db > -0.1 ? QColor(220, 50, 47)
                    : c.db > -6.0 ? QColor(230, 170, 30)
                                  : pal.color(QPalette::Highlight);
        p.fillRect(QRectF(lane.left(), lane.top(), lane.width() * f, lane.height()), fill);
        if (c.holdDb > kFloorDb) {
            const double hx = lane.left() + lane.width() * fraction(c.holdDb);
            p.fillRect(QRectF(hx - 1, lane.top(), 2, lane.height()), pal.color(QPalette::Text));
        }
    }
}
