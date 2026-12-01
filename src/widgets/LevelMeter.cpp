// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.
#include "widgets/LevelMeter.h"

#include "Theme.h"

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

void LevelMeter::paintScaled(QPainter &p) {
    const QPalette &pal = palette();
    const Theme::Colors &tc = Theme::instance()->colors();
    constexpr int kLabelW = 16, kClipW = 6, kScaleH = 16;
    const QRectF all(rect());
    const double laneH = std::max(4.0, (all.height() - kScaleH - 4) / 2.0);
    const double x0 = kLabelW, x1 = all.width() - kClipW - 6;
    QFont small = font();
    small.setPointSizeF(std::max(6.5, small.pointSizeF() * 0.72));
    p.setFont(small);
    for (int i = 0; i < 2; ++i) {
        const Channel &c = m_ch[i];
        const double top = i == 0 ? 2 : 2 + laneH + kScaleH;
        const QRectF lane(x0, top, x1 - x0, laneH);
        p.setPen(pal.color(QPalette::PlaceholderText));
        p.drawText(QRectF(0, top, kLabelW, laneH), Qt::AlignCenter, i == 0 ? QStringLiteral("L") : QStringLiteral("R"));
        p.fillRect(lane, pal.color(QPalette::Base).darker(130));
        p.setPen(pal.color(QPalette::Midlight));
        p.drawRect(lane.adjusted(-0.5, -0.5, 0.5, 0.5));
        const double f = fraction(c.db);
        const QColor fill = c.db > -0.1 ? tc.meterHigh : c.db > -6.0 ? tc.meterMid : tc.meterLow;
        p.fillRect(QRectF(lane.left(), lane.top(), lane.width() * f, lane.height()), fill);
        if (c.holdDb > kFloorDb) {
            const double hx = lane.left() + lane.width() * fraction(c.holdDb);
            p.fillRect(QRectF(hx - 1, lane.top(), 2, lane.height()), pal.color(QPalette::Text));
        }
        // The clip light: lit while a peak at full scale is held.
        QColor clip = tc.meterHigh;
        if (c.holdDb < -0.1)
            clip.setAlphaF(0.45);
        p.fillRect(QRectF(x1 + 4, lane.top(), kClipW, lane.height()), clip);
    }
    // The scale between the bars.
    const double sy = 2 + laneH;
    p.setPen(pal.color(QPalette::PlaceholderText));
    for (int db = -60; db <= 0; db += 3) {
        const double x = x0 + (x1 - x0) * fraction(db);
        p.drawLine(QPointF(x, sy + 1), QPointF(x, sy + 4));
        const QString t = QString::number(db);
        const double tw = p.fontMetrics().horizontalAdvance(t);
        p.drawText(QPointF(std::clamp(x - tw / 2, x0, x1 - tw), sy + kScaleH - 3), t);
    }
}

void LevelMeter::paintEvent(QPaintEvent *) {
    QPainter p(this);
    if (m_scaled) {
        paintScaled(p);
        return;
    }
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
        const Theme::Colors &tc = Theme::instance()->colors();
        QColor fill = c.db > -0.1 ? tc.meterHigh : c.db > -6.0 ? tc.meterMid : tc.meterLow;
        p.fillRect(QRectF(lane.left(), lane.top(), lane.width() * f, lane.height()), fill);
        if (c.holdDb > kFloorDb) {
            const double hx = lane.left() + lane.width() * fraction(c.holdDb);
            p.fillRect(QRectF(hx - 1, lane.top(), 2, lane.height()), pal.color(QPalette::Text));
        }
    }
}
