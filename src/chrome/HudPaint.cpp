// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.
#include "chrome/HudPaint.h"

#include <QFontDatabase>
#include <QImage>
#include <QLinearGradient>
#include <QPainter>
#include <QPainterPath>
#include <QRadialGradient>

#include <algorithm>
#include <cmath>

#include "chrome/ChromeFx.h"

namespace HudPaint {
namespace {

double fract(double x) { return x - std::floor(x); }

// Draws with additive light until destroyed.
struct Additive {
    explicit Additive(QPainter &p) : m_p(p) {
        m_p.save();
        m_p.setCompositionMode(QPainter::CompositionMode_Plus);
    }
    ~Additive() { m_p.restore(); }
    QPainter &m_p;
};

void line(QPainter &p, QPointF a, QPointF b, double width, const QColor &c) {
    p.setPen(QPen(c, width, Qt::SolidLine, Qt::FlatCap));
    p.drawLine(a, b);
}

// A soft round light, brightest in the middle (additive).
void blob(QPainter &p, QPointF centre, double radius, const QColor &rgb, double k) {
    if (k <= 0.002 || radius < 1.0)
        return;
    QRadialGradient g(centre, radius);
    g.setColorAt(0, light(rgb, k));
    g.setColorAt(1, light(rgb, 0));
    Additive add(p);
    p.setPen(Qt::NoPen);
    p.setBrush(g);
    p.drawEllipse(centre, radius, radius);
}

// Extra light near the pointer, so the grid wakes up where you look.
double nearPointer(const Fx &fx, QPointF q) {
    if (!fx.hasPointer)
        return 0;
    const double d = std::hypot(fx.pointer.x() - q.x(), fx.pointer.y() - q.y());
    const double k = std::max(0.0, 1.0 - d / 180.0);
    return k * k;
}

void perspectiveGrid(QPainter &p, const QRectF &rect, const Hud::Look &th, const Fx &fx) {
    const double horizon = rect.top() + rect.height() * 0.46;
    const double cx = rect.center().x();
    const QColor col = th.gridGlow;
    const double k = 0.22 * th.gridStrength;
    Additive add(p);
    // The floor and the ceiling: lines run to a vanishing point.
    for (const auto &[yFar, yNear, dir] : {std::tuple{horizon, rect.bottom(), 1.0}, std::tuple{horizon, rect.top(), -1.0}}) {
        const double depth = std::abs(yNear - yFar);
        const int n = 22;
        const double spread = rect.width() * 1.6;
        const double half = dir < 0 ? 0.5 : 1.0;
        for (int i = -n; i <= n; ++i) {
            const double f = double(i) / n;
            const double s = k * (0.55 + 0.45 * (1.0 - std::abs(f))) * half;
            line(p, QPointF(cx + f * rect.width() * 0.08, yFar), QPointF(cx + f * spread, yNear), 1.0, light(col, s));
        }
        // Cross lines rush towards you, faster when it is loud.
        const int rows = 16;
        const double phase = fract(fx.t * (0.25 + fx.level * 0.6));
        for (int r = 0; r < rows; ++r) {
            const double z = (r + phase) / rows;
            const double d = z * z;
            const double y = yFar + dir * depth * d;
            const double s = k * std::sqrt(d) * half;
            const double boost = nearPointer(fx, QPointF(fx.hasPointer ? fx.pointer.x() : cx, y)) * 0.5;
            line(p, QPointF(rect.left(), y), QPointF(rect.right(), y), 1.0, light(col, s + boost * k));
        }
    }
    // The horizon burns, and flares on a beat.
    const double flare = 0.35 + fx.level * 0.4 + fx.pulse * 0.5;
    for (const auto &[w, a] : {std::pair{9.0, 0.06}, std::pair{4.0, 0.14}, std::pair{1.2, 0.5}})
        line(p, QPointF(rect.left(), horizon), QPointF(rect.right(), horizon), w,
             light(th.accent, a * flare * th.gridStrength));
}

void hexGrid(QPainter &p, const QRectF &rect, const Hud::Look &th, const Fx &fx) {
    const double size = 26.0;
    const double w = size * std::sqrt(3.0);
    const double hstep = size * 1.5;
    const double drift = std::fmod(fx.t * 6.0, hstep);
    const double base = 0.07 * th.gridStrength;
    const int cols = int(rect.width() / w) + 3;
    const int rows = int(rect.height() / hstep) + 3;
    QPointF corner[6];
    for (int i = 0; i < 6; ++i) {
        const double a = M_PI / 6 + i * M_PI / 3;
        corner[i] = QPointF(std::cos(a), std::sin(a)) * (size - 2.0);
    }
    Additive add(p);
    p.setBrush(Qt::NoBrush);
    for (int r = -1; r < rows; ++r) {
        for (int q = -1; q < cols; ++q) {
            const double cx = rect.left() + q * w + (r % 2 == 0 ? 0.0 : w / 2);
            const double cy = rect.top() + r * hstep - drift;
            const QPointF c(cx, cy);
            const double wave = 0.5 + 0.5 * std::sin((cx * 0.004 + cy * 0.006) - fx.t * 0.8);
            const double s = base * (0.4 + 0.6 * wave) + nearPointer(fx, c) * 0.35 + fx.pulse * 0.05;
            if (s < 0.01)
                continue;
            QPointF pts[6];
            for (int i = 0; i < 6; ++i)
                pts[i] = c + corner[i];
            p.setPen(QPen(light(th.gridGlow, s), 1.0));
            p.drawPolygon(pts, 6);
        }
    }
}

void dotGrid(QPainter &p, const QRectF &rect, const Hud::Look &th, const Fx &fx) {
    const double step = 22.0;
    const double base = 0.25 * th.gridStrength;
    Additive add(p);
    p.setPen(Qt::NoPen);
    for (double y = rect.top() + std::fmod(fx.t * 4.0, step); y < rect.bottom(); y += step) {
        for (double x = rect.left() + 6.0; x < rect.right(); x += step) {
            const QPointF q(x, y);
            const double wave = 0.5 + 0.5 * std::sin(x * 0.01 - fx.t * 1.3 + std::sin(y * 0.013) * 2.0);
            const double s = base * (0.25 + 0.75 * wave * wave * wave) + nearPointer(fx, q) * 0.6;
            if (s > 0.02) {
                p.setBrush(light(th.gridGlow, s));
                p.drawEllipse(q, 1.1, 1.1);
            }
        }
    }
}

void lineGrid(QPainter &p, const QRectF &rect, const Hud::Look &th, const Fx &fx) {
    const double step = 32.0;
    const QColor c = light(th.gridGlow, 0.1 * th.gridStrength);
    const double off = std::fmod(fx.t * 8.0, step);
    Additive add(p);
    for (double x = rect.left() - off; x < rect.right(); x += step)
        line(p, QPointF(x, rect.top()), QPointF(x, rect.bottom()), 1.0, c);
    for (double y = rect.top() - off; y < rect.bottom(); y += step)
        line(p, QPointF(rect.left(), y), QPointF(rect.right(), y), 1.0, c);
}

// A short bright segment that travels round a closed outline.
void runningLight(QPainter &p, const QPolygonF &pts, const Hud::Look &th, const Fx &fx) {
    const int n = int(pts.size());
    QList<double> lens(n);
    double total = 0;
    for (int i = 0; i < n; ++i) {
        const QPointF d = pts[(i + 1) % n] - pts[i];
        lens[i] = std::hypot(d.x(), d.y());
        total += lens[i];
    }
    if (total < 10.0)
        return;
    const double seg = std::min(90.0, total * 0.2);
    const double head = fract(fx.t * 0.22) * total;
    auto at = [&](double d) {
        d = std::fmod(d, total);
        if (d < 0)
            d += total;
        for (int i = 0; i < n; ++i) {
            if (d <= lens[i])
                return pts[i] + (pts[(i + 1) % n] - pts[i]) * (d / std::max(lens[i], 1e-3));
            d -= lens[i];
        }
        return pts[0];
    };
    Additive add(p);
    const int steps = 14;
    for (int k = 0; k < steps; ++k) {
        const QPointF a = at(head - seg * k / steps), b = at(head - seg * (k + 1) / steps);
        const double fade = 1.0 - double(k) / steps;
        line(p, a, b, 2.0, light(th.accent, 0.9 * fade));
        line(p, a, b, 6.0, light(th.accent, 0.15 * fade * th.glow));
    }
}

// Mall Pastel '95's stand-in for the serial: a floor-directory sign.
QString mallSign(int serial) {
    static const char *const shops[] = {
        "インフォメーション", "フードコート", "エスカレーター", "ミュージック", "ゲームセンター",
        "ギフトショップ",     "カフェ",       "セール",         "ショッピング", "ようこそ",
    };
    return QStringLiteral("%1F %2").arg(serial).arg(QString::fromUtf8(shops[(serial - 1) % 10]));
}

} // namespace

Fx currentFx(const QPointF &origin) {
    const ChromeFx *c = ChromeFx::instance();
    Fx fx;
    fx.t = c->t();
    fx.level = c->level();
    fx.pulse = c->pulse();
    fx.clock = c->clock();
    fx.hasPointer = c->pointerKnown();
    fx.pointer = c->pointer() - origin;
    return fx;
}

QColor light(const QColor &c, double k) {
    QColor o = c;
    o.setAlphaF(float(std::clamp(k, 0.0, 1.0)));
    return o;
}

QColor mix(const QColor &a, const QColor &b, double t) {
    t = std::clamp(t, 0.0, 1.0);
    return QColor::fromRgbF(float(a.redF() + (b.redF() - a.redF()) * t), float(a.greenF() + (b.greenF() - a.greenF()) * t),
                            float(a.blueF() + (b.blueF() - a.blueF()) * t));
}

QColor withAlpha(const QColor &c, int a) {
    QColor o = c;
    o.setAlpha(std::clamp(a, 0, 255));
    return o;
}

QPolygonF chamfer(const QRectF &r, double cut) {
    const double c = std::max(0.0, std::min({cut, r.width() * 0.25, r.height() * 0.25}));
    if (c < 0.5)
        return QPolygonF({r.topLeft(), r.topRight(), r.bottomRight(), r.bottomLeft()});
    return QPolygonF({r.topLeft(), QPointF(r.right() - c, r.top()), QPointF(r.right(), r.top() + c), r.bottomRight(),
                      QPointF(r.left() + c, r.bottom()), QPointF(r.left(), r.bottom() - c)});
}

QRectF coverSource(const QRectF &rect, const QSizeF &size) {
    const double ra = rect.width() / std::max(1.0, rect.height());
    const double pa = size.width() / std::max(1.0, size.height());
    if (ra > pa) {
        const double v = pa / ra;
        return QRectF(0, size.height() * (1 - v) / 2, size.width(), size.height() * v);
    }
    const double u = ra / pa;
    return QRectF(size.width() * (1 - u) / 2, 0, size.width() * u, size.height());
}

void veil(QPainter &p, const QRectF &rect, const Hud::Look &th) {
    if (th.pictureVeil <= 0)
        return;
    const int a = int(std::clamp(th.pictureVeil, 0.0, 1.0) * 255);
    QLinearGradient g(rect.topLeft(), rect.bottomLeft());
    g.setColorAt(0, withAlpha(th.top, a));
    g.setColorAt(1, withAlpha(th.bottom, a));
    p.fillRect(rect, g);
}

void backdropBase(QPainter &p, const QRectF &rect, const Hud::Look &th, const QImage *picture, bool withVeil) {
    // Deep gradient (three stops, the middle a little above half way).
    QLinearGradient g(rect.topLeft(), rect.bottomLeft());
    g.setColorAt(0, th.top);
    if (th.mid.isValid())
        g.setColorAt(0.45, th.mid);
    g.setColorAt(1, th.bottom);
    p.fillRect(rect, g);
    // The theme's picture, then its gradient veiled over it.
    if (!picture || picture->isNull())
        return;
    p.save();
    p.setRenderHint(QPainter::SmoothPixmapTransform);
    if (th.pictureTile > 0) {
        const double w = th.pictureTile;
        const double h = w * picture->height() / std::max(1, picture->width());
        const qreal dpr = p.device()->devicePixelRatioF();
        QPixmap tile = QPixmap::fromImage(picture->scaled(QSize(std::max(1, int(std::lround(w * dpr))),
                                                                std::max(1, int(std::lround(h * dpr)))),
                                                          Qt::IgnoreAspectRatio, Qt::SmoothTransformation));
        tile.setDevicePixelRatio(dpr);
        p.drawTiledPixmap(rect, tile);
    } else {
        p.drawImage(rect, *picture, coverSource(rect, picture->size()));
    }
    p.restore();
    if (withVeil)
        veil(p, rect, th);
}

void backdropLive(QPainter &p, const QRectF &rect, const Hud::Look &th, const Fx &fx) {
    // Drifting aurora light, swelling with the music.
    const double t = fx.t, w = rect.width(), h = rect.height();
    const double g = std::max(0.0, th.glow);
    const double swell = 1.0 + fx.level * 0.8 + fx.pulse * 0.6;
    blob(p, QPointF(rect.left() + w * (0.25 + 0.08 * std::sin(t * 0.07)), rect.top() + h * 0.3), std::max(w, h) * 0.45,
         th.accent, 0.07 * g * swell);
    blob(p, QPointF(rect.left() + w * (0.78 + 0.06 * std::cos(t * 0.05 + 2.0)), rect.top() + h * 0.75),
         std::max(w, h) * 0.4, th.accentAlt, 0.06 * g * swell);
    p.save();
    p.setRenderHint(QPainter::Antialiasing);
    if (th.gridStyle == QLatin1String("perspective"))
        perspectiveGrid(p, rect, th, fx);
    else if (th.gridStyle == QLatin1String("hex"))
        hexGrid(p, rect, th, fx);
    else if (th.gridStyle == QLatin1String("dots"))
        dotGrid(p, rect, th, fx);
    else if (th.gridStyle == QLatin1String("lines"))
        lineGrid(p, rect, th, fx);
    p.restore();
}

void vignette(QPainter &p, const QRectF &r, const Hud::Look &th) {
    if (th.vignette <= 0)
        return;
    const QColor dark(0, 0, 0, int(150 * std::min(1.0, th.vignette)));
    const QColor clear(0, 0, 0, 0);
    const double edge = std::max(40.0, std::min(r.width(), r.height()) * 0.18);
    auto side = [&](QPointF from, QPointF to, const QRectF &band) {
        QLinearGradient g(from, to);
        g.setColorAt(0, dark);
        g.setColorAt(1, clear);
        p.fillRect(band, g);
    };
    side(r.topLeft(), r.topLeft() + QPointF(0, edge), QRectF(r.left(), r.top(), r.width(), edge));
    side(r.bottomLeft(), r.bottomLeft() - QPointF(0, edge), QRectF(r.left(), r.bottom() - edge, r.width(), edge));
    side(r.topLeft(), r.topLeft() + QPointF(edge, 0), QRectF(r.left(), r.top(), edge, r.height()));
    side(r.topRight(), r.topRight() - QPointF(edge, 0), QRectF(r.right() - edge, r.top(), edge, r.height()));
}

void glass(QPainter &p, const QRectF &rect, const Hud::Look &th) {
    const QPolygonF pts = chamfer(rect, th.chamfer);
    const int a = int(std::clamp(th.glass, 0.0, 1.0) * 255);
    QLinearGradient g(rect.topLeft(), rect.bottomLeft());
    g.setColorAt(0, withAlpha(mix(th.panel, th.panelRaised, 0.55), a));
    g.setColorAt(1, withAlpha(th.panel, a));
    p.save();
    p.setRenderHint(QPainter::Antialiasing);
    p.setPen(Qt::NoPen);
    p.setBrush(g);
    p.drawPolygon(pts);
    p.restore();
}

void frame(QPainter &p, const QRectF &rect, const Hud::Look &th, const Fx &fx, bool focused, int serial) {
    p.save();
    p.setRenderHint(QPainter::Antialiasing);
    if (th.bevel) {
        // The skin draws a bevelled theme's panels; the mall's sign is ours.
        // --- p2-look: and their hard one-point shadow, right and below
        // (upstream's skin::panel), outside the bevel the style sheet draws.
        if (th.bevelShadow.isValid() && !rect.isEmpty()) {
            const QRect r = rect.toAlignedRect();
            p.fillRect(QRect(r.left() + r.width(), r.top() + 1, 1, r.height()), th.bevelShadow);
            p.fillRect(QRect(r.left() + 1, r.top() + r.height(), r.width(), 1), th.bevelShadow);
        }
        // --- end p2-look
        if (th.mall && serial > 0 && rect.width() > 160 && rect.height() > 80) {
            QFont f = p.font();
            f.setPixelSize(9);
            p.setFont(f);
            p.setPen(withAlpha(th.textDim, 120));
            p.drawText(rect.adjusted(0, 0, -9, -5), Qt::AlignRight | Qt::AlignBottom, mallSign(serial));
        }
        p.restore();
        return;
    }
    // Lines on pixel centres, so a 1 px edge stays crisp.
    const QRectF r = rect.adjusted(0.5, 0.5, -0.5, -0.5);
    const QPolygonF pts = chamfer(r, th.chamfer);
    p.setBrush(Qt::NoBrush);
    p.setPen(QPen(focused ? withAlpha(th.accent, 150) : withAlpha(th.border, 200), 1.0));
    p.drawPolygon(pts);
    if (focused && th.glow > 0) {
        Additive add(p);
        p.setPen(QPen(light(th.accent, 0.12 * th.glow), 4.0));
        p.drawPolygon(pts);
    }
    if (th.brackets) {
        const double len = std::min(12.0, rect.width() * 0.2);
        p.setPen(QPen(focused ? th.accent : withAlpha(th.accent, 110), 2.0, Qt::SolidLine, Qt::FlatCap, Qt::MiterJoin));
        const QPointF tl = rect.topLeft() + QPointF(-1.5, -1.5);
        p.drawPolyline(QPolygonF({tl + QPointF(0, len), tl, tl + QPointF(len, 0)}));
        const QPointF br = rect.bottomRight() + QPointF(1.5, 1.5);
        p.drawPolyline(QPolygonF({br - QPointF(0, len), br, br - QPointF(len, 0)}));
        // A serial number etched in the corner (0: none, for a card whose
        // picture reaches its corner).
        if (serial > 0 && rect.width() > 160 && rect.height() > 80) {
            QFont f = QFontDatabase::systemFont(QFontDatabase::FixedFont);
            f.setPixelSize(8);
            p.setFont(f);
            p.setPen(withAlpha(th.textDim, 70));
            p.drawText(rect.adjusted(0, 0, -8, -4), Qt::AlignRight | Qt::AlignBottom,
                       QStringLiteral("AF2-%1").arg(serial, 2, 10, QLatin1Char('0')));
        }
    }
    if (focused && th.motion > 0)
        runningLight(p, pts, th, fx);
    p.restore();
}

void tabLight(QPainter &p, const QRectF &rect, const Hud::Look &th, const Fx &fx, bool focused) {
    const double y = rect.bottom() - 1.0;
    const double k = focused ? 1.0 : 0.55;
    const double breathe = 0.85 + 0.15 * std::sin(fx.t * 2.0) + fx.pulse * 0.3;
    Additive add(p);
    p.setRenderHint(QPainter::Antialiasing);
    line(p, QPointF(rect.left() + 2, y), QPointF(rect.right() - 2, y), 2.0, light(th.accent, k * breathe));
    if (th.glow > 0) {
        // A glow rising from the underline.
        const double h = rect.height() * 0.9;
        QLinearGradient g(QPointF(0, y), QPointF(0, y - h));
        g.setColorAt(0, light(th.accent, 0.16 * k * th.glow * breathe));
        g.setColorAt(1, light(th.accent, 0));
        p.fillRect(QRectF(rect.left(), y - h, rect.width(), h), g);
    }
}

QRectF scanBand(const QRectF &rect, const Hud::Look &, const Fx &fx) {
    const double band = fract(fx.t / 7.0) * (rect.height() + 200.0) - 100.0 + rect.top();
    return QRectF(rect.left(), band - 60.0, rect.width(), 64.0);
}

void scanlines(QPainter &p, const QRectF &rect, const QRectF &clip, const Hud::Look &th, const Fx &fx) {
    if (th.scanlines <= 0)
        return;
    const QColor dark(0, 0, 0, std::clamp(int(th.scanlines * 70), 0, 255));
    const double first = rect.top() + std::max(0.0, std::floor((clip.top() - rect.top()) / 3.0)) * 3.0;
    for (double y = first; y < std::min(rect.bottom(), clip.bottom() + 1); y += 3.0)
        p.fillRect(QRectF(clip.left(), y, clip.width(), 1.0), dark);
    // A band of light rolls down the screen every few seconds.
    const QRectF band = scanBand(rect, th, fx);
    if (!band.intersects(clip))
        return;
    const QColor glow = light(th.accent, 0.05 * th.scanlines * 4.0);
    QLinearGradient g(QPointF(0, band.top()), QPointF(0, band.bottom()));
    g.setColorAt(0, light(th.accent, 0));
    g.setColorAt(60.0 / 64.0, glow);
    g.setColorAt(1, light(th.accent, 0));
    Additive add(p);
    p.fillRect(band.intersected(clip), g);
}

void laser(QPainter &p, double x, double top, double bottom, const Hud::Look &th, const Fx &fx) {
    const QColor col = th.playhead;
    const double g = std::max(0.0, th.glow);
    p.save();
    p.setRenderHint(QPainter::Antialiasing);
    if (g > 0) {
        Additive add(p);
        for (const auto &[w, k] : {std::pair{14.0, 0.05}, std::pair{7.0, 0.12}, std::pair{3.0, 0.35}})
            line(p, QPointF(x, top), QPointF(x, bottom), w, light(col, k * g * (1.0 + fx.pulse * 0.5)));
    }
    line(p, QPointF(x, top), QPointF(x, bottom), 1.0, mix(col, Qt::white, 0.6));
    if (th.motion > 0 && g > 0) {
        const double span = std::max(1.0, bottom - top);
        blob(p, QPointF(x, top + fract(fx.t * 0.6) * span), 10.0, col, 0.5 * g);
    }
    // The head: a diamond with a glow.
    const QPointF head(x, top + 5.0);
    const double d = 6.0;
    if (g > 0)
        blob(p, head, 16.0, col, 0.5 * g);
    p.setPen(QPen(Qt::white, 1.0));
    p.setBrush(col);
    p.drawPolygon(QPolygonF({head + QPointF(0, -d), head + QPointF(d, 0), head + QPointF(0, d), head + QPointF(-d, 0)}));
    p.restore();
}

} // namespace HudPaint
