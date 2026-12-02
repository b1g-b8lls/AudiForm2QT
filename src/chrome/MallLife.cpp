// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.
// Adapted from AudiForm 2's app/src/mall_life.rs (the neon sign), © The
// Audiform2 contributors, GPL-3.0-or-later.
#include "chrome/MallLife.h"

#include <QPolygonF>

#include <QPainter>

#include <algorithm>
#include <cmath>

namespace {
quint64 hash(quint64 a, quint64 b) {
    quint64 x = a * 0x9E3779B97F4A7C15ull ^ b * 0xC2B2AE3D27D4EB4Full;
    x ^= x >> 31;
    x *= 0xBF58476D1CE4E5B9ull;
    x ^= x >> 29;
    return x;
}
// 0..1 from two integers.
float h01(quint64 a, quint64 b) { return static_cast<float>(hash(a, b) >> 40) / static_cast<float>(1ull << 24); }
float lerp(float a, float b, float t) { return a + (b - a) * t; }
float smooth(float a, float b, float x) {
    const float t = std::clamp((x - a) / (b - a), 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}
} // namespace

namespace MallLife {

std::array<float, 8> letterLevels(double t, float life) {
    std::array<float, 8> out;
    out.fill(1.0f);
    if (life <= 0.0f)
        return out;
    life = std::min(life, 1.0f);
    const float low = lerp(0.55f, 0.05f, life);
    const double slotLen = lerp(40.0f, 11.0f, life);
    // This slot's event, and the one before (a long one may run over).
    const qint64 nowSlot = static_cast<qint64>(std::floor(t / slotLen));
    for (qint64 slot : {nowSlot - 1, nowSlot}) {
        const quint64 s = static_cast<quint64>(slot);
        if (h01(s, 0) > 0.35f + 0.55f * life)
            continue;
        const double start = slot * slotLen + h01(s, 1) * slotLen * 0.5;
        const float dt = static_cast<float>(t - start);
        if (dt < 0.0f)
            continue;
        const size_t letter = 1 + static_cast<size_t>(std::min(h01(s, 3) * 7.0f, 6.0f));
        const float r = h01(s, 2);
        // A quick on and off, 14 times a second.
        auto stutter = [&](float d) { return h01(s ^ 0xABCD, static_cast<quint64>(d * 14.0f)) < 0.5f ? low : 1.0f; };
        if (r < 0.07f * life) {
            // The whole sign stutters.
            if (dt < 0.7f) {
                const float v = stutter(dt);
                for (float &x : out)
                    x = std::min(x, v);
            }
        } else if (r < 0.07f * life + 0.35f * life) {
            // A letter dies a while, then buzzes back.
            const float dead = 1.5f + 3.0f * h01(s, 4);
            float v = 1.0f;
            if (dt < 0.4f)
                v = stutter(dt);
            else if (dt < 0.4f + dead)
                v = low;
            else if (dt < 0.75f + dead)
                v = stutter(dt);
            out[letter] = std::min(out[letter], v);
        } else {
            const float len = 0.3f + 0.35f * h01(s, 5);
            if (dt < len)
                out[letter] = std::min(out[letter], stutter(dt));
        }
    }
    return out;
}

float hum(double t, float life) {
    const float tf = static_cast<float>(t);
    const float breath = 0.5f + 0.5f * std::sin(tf * 1.7f) * std::cos(tf * 0.43f);
    const float buzz = h01(0x5151, static_cast<quint64>(tf * 30.0f));
    return 1.0f - (0.04f + 0.06f * life) * breath - 0.035f * life * buzz;
}

bool Sign::load(const QString &name) {
    m_name = name;
    m_rgba = {};
    QImage img(QStringLiteral(":/af2/themes/%1.png").arg(name));
    const QImage map = QImage(QStringLiteral(":/af2/themes/mall-neon-letters.png")).convertToFormat(QImage::Format_Grayscale8);
    if (img.isNull() || map.isNull() || img.size() != map.size())
        return false;
    img = img.convertToFormat(QImage::Format_RGBA8888);
    const int w = img.width(), h = img.height();
    // One channel per part, box-blurred a few pixels each way, so a dark
    // letter's glow fades into its lit neighbour's.
    constexpr int R = 14;
    std::vector<std::array<float, 8>> ch(static_cast<size_t>(w) * h, std::array<float, 8>{});
    for (int y = 0; y < h; ++y) {
        const uchar *row = map.constScanLine(y);
        for (int x = 0; x < w; ++x)
            ch[static_cast<size_t>(y) * w + x][std::min<int>(row[x], 7)] = 1.0f;
    }
    auto pass = [&](const std::vector<std::array<float, 8>> &src, bool horiz) {
        std::vector<std::array<float, 8>> out(src.size(), std::array<float, 8>{});
        for (int y = 0; y < h; ++y)
            for (int x = 0; x < w; ++x) {
                std::array<float, 8> acc{};
                float n = 0;
                for (int d = -R; d <= R; ++d) {
                    const int xx = horiz ? x + d : x, yy = horiz ? y : y + d;
                    if (xx < 0 || yy < 0 || xx >= w || yy >= h)
                        continue;
                    const auto &s = src[static_cast<size_t>(yy) * w + xx];
                    for (int k = 0; k < 8; ++k)
                        acc[k] += s[k];
                    n += 1;
                }
                auto &o = out[static_cast<size_t>(y) * w + x];
                for (int k = 0; k < 8; ++k)
                    o[k] = acc[k] / n;
            }
        return out;
    };
    ch = pass(pass(ch, true), false);
    m_weight.assign(ch.size(), std::array<quint8, 8>{});
    for (size_t i = 0; i < ch.size(); ++i) {
        float sum = 0;
        for (float v : ch[i])
            sum += v;
        sum = std::max(sum, 1e-6f);
        for (int k = 0; k < 8; ++k)
            m_weight[i][k] = static_cast<quint8>(std::lround(ch[i][k] / sum * 255.0f));
    }
    m_rgba = img;
    m_out = img;
    m_shown.fill(1.0f);
    return true;
}

const QImage &Sign::image(const std::array<float, 8> &levels) {
    if (m_rgba.isNull() || levels == m_shown)
        return m_out;
    m_shown = levels;
    QImage out = m_rgba.copy();
    const int w = out.width(), h = out.height();
    for (int y = 0; y < h; ++y) {
        uchar *row = out.scanLine(y);
        for (int x = 0; x < w; ++x) {
            const auto &wt = m_weight[static_cast<size_t>(y) * w + x];
            float k = 0;
            for (int p = 0; p < 8; ++p)
                k += wt[p] / 255.0f * levels[p];
            if (k >= 0.999f)
                continue;
            uchar *px = row + x * 4;
            const float a0 = px[3] / 255.0f;
            const float tube = smooth(0.75f, 0.97f, a0);
            const float shade = 0.28f + 0.72f * k;
            for (int c = 0; c < 3; ++c)
                px[c] = static_cast<uchar>(std::lround(px[c] * shade));
            px[3] = static_cast<uchar>(std::lround(a0 * (k + (1.0f - k) * tube * 0.85f) * 255.0f));
        }
    }
    m_out = out;
    return m_out;
}

// ---- Confetti and fountain light (upstream's mall_life.rs)

namespace {
quint64 mixHash(quint64 a, quint64 b) {
    quint64 x = (a * 0x9E3779B97F4A7C15ull) ^ (b * 0xC2B2AE3D27D4EB4Full);
    x ^= x >> 31;
    x *= 0xBF58476D1CE4E5B9ull;
    x ^= x >> 29;
    return x;
}
float h01(quint64 a, quint64 b) { return float(mixHash(a, b) >> 40) / float(1ull << 24); }
double wrap(double v, double m) { return v - std::floor(v / m) * m; }
} // namespace

void confetti(QPainter &p, const QRectF &rect, const QList<QColor> &colors, bool dark, double tt, double amount) {
    if (amount <= 0 || colors.isEmpty() || rect.width() < 100)
        return;
    p.save();
    p.setClipRect(rect, Qt::IntersectClip);
    p.setRenderHint(QPainter::Antialiasing);
    const float t = float(tt);
    const int n = int(std::lround(5.0 + 15.0 * std::min(amount, 1.0)));
    const double margin = 40, w = rect.width() + 2 * margin, h = rect.height() + 2 * margin;
    const double alpha = (dark ? 0.45 : 0.9) * std::max(std::min(amount, 1.0), 0.4);
    constexpr float tau = 6.28318530718f, pi = 3.14159265359f;
    for (int i = 0; i < n; ++i) {
        auto r = [&](quint64 k) { return h01(quint64(i) + 77, k); };
        const float size = 9.0f + 15.0f * r(0);
        QColor col = colors[int(r(1) * colors.size()) % colors.size()];
        col.setAlphaF(alpha);
        const float vx = (r(2) - 0.5f) * 16.0f, vy = 3.0f + 7.0f * r(3);
        const double x = wrap(r(4) * w + vx * t, w) - margin + rect.left();
        const double y = wrap(r(5) * h + vy * t, h) - margin + rect.top() +
                         std::sin(t * (0.5f + 0.5f * r(6)) + r(7) * 6.3f) * 4.0;
        const float angle = r(8) * tau + (r(9) - 0.5f) * 0.7f * t;
        const float sn = std::sin(angle), cs = std::cos(angle);
        auto at = [&](float vx2, float vy2) { return QPointF(x + vx2 * cs - vy2 * sn, y + vx2 * sn + vy2 * cs); };
        QPen line(col, std::max(size * 0.14f, 1.6f));
        switch (i % 5) {
        case 0: { // a squiggle
            QPolygonF pts;
            for (int k = 0; k <= 12; ++k) {
                const float u = k / 12.0f;
                pts << at((u - 0.5f) * size * 1.8f, std::sin(u * tau * 1.5f) * size * 0.22f);
            }
            p.setPen(line);
            p.setBrush(Qt::NoBrush);
            p.drawPolyline(pts);
            break;
        }
        case 1: { // a triangle
            QPolygonF pts;
            for (int k = 0; k < 3; ++k) {
                const float a = k * tau / 3.0f - pi / 2;
                pts << at(std::cos(a) * size * 0.6f, std::sin(a) * size * 0.6f);
            }
            p.setPen(Qt::NoPen);
            p.setBrush(col);
            p.drawPolygon(pts);
            break;
        }
        case 2: // a ring
            p.setPen(line);
            p.setBrush(Qt::NoBrush);
            p.drawEllipse(QPointF(x, y), size * 0.42, size * 0.42);
            break;
        case 3: { // a grid of dots
            p.setPen(Qt::NoPen);
            p.setBrush(col);
            const double dr = std::max(size * 0.07, 1.2);
            for (int gx = -1; gx <= 1; ++gx)
                for (int gy = -1; gy <= 1; ++gy)
                    p.drawEllipse(at(gx * size * 0.32f, gy * size * 0.32f), dr, dr);
            break;
        }
        default: { // a half moon
            QPolygonF pts;
            for (int k = 0; k <= 10; ++k) {
                const float a = k / 10.0f * pi;
                pts << at(std::cos(a) * size * 0.55f, -std::sin(a) * size * 0.55f);
            }
            p.setPen(Qt::NoPen);
            p.setBrush(col);
            p.drawPolygon(pts);
        }
        }
    }
    p.restore();
}

float fountainLight(float x, float y, float t) {
    const float u = x * 0.05f, v = y * 0.11f;
    const float a = std::sin(u * 1.7f + t * 0.9f + std::sin(v * 2.3f - t * 0.7f));
    const float b = std::sin(v * 1.9f - t * 1.1f + std::sin(u * 1.3f + t * 0.5f));
    const float c = std::sin((u + v) * 1.2f + t * 0.6f);
    const float q = std::abs((a + b + c) / 3.0f);
    return std::pow(std::max(1.0f - q, 0.0f), 9.0f);
}

void fountain(QPainter &p, const QRectF &rect, double t, double amount) {
    if (amount <= 0 || rect.width() < 2 || rect.height() < 2)
        return;
    const double step = 2.0;
    const int iw = std::clamp(int(std::ceil(rect.width() / step)), 1, 1600);
    const int ih = std::clamp(int(std::ceil(rect.height() / step)), 1, 64);
    const float tf = float(t), k = float(std::min(amount, 1.0));
    QImage img(iw, ih, QImage::Format_RGB32);
    for (int j = 0; j < ih; ++j) {
        QRgb *row = reinterpret_cast<QRgb *>(img.scanLine(j));
        for (int i = 0; i < iw; ++i) {
            const float l = fountainLight(float(i * step), float(j * step), tf) * k;
            auto c = [&](float x) { return std::min(int(x * l * 255.0f), 255); };
            row[i] = qRgb(c(0.82f), c(0.98f), c(1.0f)); // pale aqua, added as light
        }
    }
    p.save();
    p.setCompositionMode(QPainter::CompositionMode_Plus);
    p.setRenderHint(QPainter::SmoothPixmapTransform);
    p.drawImage(rect, img);
    // A glint or two: a small four-point star that swells and fades.
    const auto slot = quint64(std::floor(t / 1.6));
    for (quint64 g = 0; g < 2; ++g) {
        const quint64 s = mixHash(slot, g);
        if (h01(s, 0) > 0.6f)
            continue;
        const double frac = t / 1.6 - std::floor(t / 1.6);
        const double phase = std::clamp(frac - h01(s, 1) * 0.4, 0.0, 0.6) / 0.6;
        const double e = std::sin(phase * 3.14159265359) * k;
        if (e <= 0.01)
            continue;
        const QPointF at(rect.left() + h01(s, 2) * rect.width(), rect.top() + (0.2 + 0.6 * h01(s, 3)) * rect.height());
        const double r = 2.0 + 4.0 * e;
        const QColor col(int(230 * e), int(250 * e), int(255 * e));
        p.setPen(QPen(col, 1.2));
        p.drawLine(at - QPointF(r, 0), at + QPointF(r, 0));
        p.drawLine(at - QPointF(0, r), at + QPointF(0, r));
        p.setPen(Qt::NoPen);
        p.setBrush(col);
        p.drawEllipse(at, 1.2, 1.2);
    }
    p.restore();
}

} // namespace MallLife
