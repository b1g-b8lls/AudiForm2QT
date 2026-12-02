// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.
// The mark follows AudiForm 2's app/src/hud.rs (logo_mark) and the icon
// app/src/app_icon.rs (Palette, composite, build); © The Audiform2
// contributors, GPL-3.0-or-later.
#include "Brand.h"

#include <QImage>
#include <QPainter>
#include <QPainterPath>
#include <QPolygonF>
#include <algorithm>
#include <array>
#include <cmath>

namespace Brand {

namespace {

// Upstream's light(): `c` scaled by `k`, added to what is beneath.
void lightOn(QPainter &p) { p.setCompositionMode(QPainter::CompositionMode_Plus); }
QColor light(const QColor &c, double k) {
    k = std::clamp(k, 0.0, 1.0);
    return QColor(int(c.red() * k), int(c.green() * k), int(c.blue() * k));
}

} // namespace

void paintMark(QPainter &p, const QRectF &rect, const QColor &accent, const QColor &accentAlt, double pulse,
               double reveal) {
    reveal = std::clamp(reveal, 0.0, 1.0);
    if (reveal <= 0.0)
        return; // not begun building up
    p.save();
    p.setRenderHint(QPainter::Antialiasing);
    const double s = rect.width() / 512.0;
    auto at = [&](double x, double y) { return QPointF(rect.left() + x * s, rect.top() + y * s); };
    const QColor white(242, 248, 255);
    auto fade = [reveal](QColor c, double k) {
        c.setAlphaF(std::clamp(k * reveal, 0.0, 1.0));
        return c;
    };
    auto pen = [](const QColor &c, double w) {
        QPen pn(c, w);
        pn.setCapStyle(Qt::FlatCap);
        pn.setJoinStyle(Qt::MiterJoin);
        return pn;
    };
    const double w = std::max(2.0 * s, 1.0);

    // The frame, broken where the laser leaves it.
    const double barY = 304.0;
    const std::array<QPointF, 6> tile{QPointF(60, 60), QPointF(404, 60), QPointF(452, 108),
                                      QPointF(452, 452), QPointF(108, 452), QPointF(60, 404)};
    p.setPen(pen(fade(white, 0.9), w * 1.2));
    for (size_t k = 0; k < tile.size(); ++k) {
        const QPointF a = tile[k], b = tile[(k + 1) % tile.size()];
        const double lo = std::min(a.y(), b.y()), hi = std::max(a.y(), b.y());
        if (std::abs(a.x() - b.x()) < 0.1 && barY >= lo && barY < hi) {
            const double gap = 16.0;
            p.drawLine(at(a.x(), lo), at(a.x(), barY - gap));
            p.drawLine(at(a.x(), barY + gap), at(a.x(), hi));
        } else {
            p.drawLine(at(a.x(), a.y()), at(b.x(), b.y()));
        }
    }
    // The corner brackets.
    p.setPen(pen(fade(accent, 1.0), w * 1.5));
    p.drawPolyline(QPolygonF{at(48, 84), at(48, 48), at(84, 48)});
    p.drawPolyline(QPolygonF{at(464, 428), at(464, 464), at(428, 464)});

    // The 2, outlined, in the two colours, a little apart.
    auto two = [&](double dx, double dy) {
        QPolygonF pts;
        const double cx = 362.0, cy = 214.0, r = 54.0;
        for (int k = 0; k <= 24; ++k) {
            const double ang = M_PI + k / 24.0 * M_PI * 1.25;
            pts << at(cx + r * std::cos(ang) + dx, cy + r * std::sin(ang) + dy);
        }
        pts << at(318 + dx, 372 + dy) << at(426 + dx, 372 + dy);
        return pts;
    };
    const double tw = std::max(11.0 * s, 1.5);
    lightOn(p);
    p.setPen(pen(light(accentAlt, 0.9 * reveal), tw));
    p.drawPolyline(two(6, 4));
    p.setPen(pen(light(accent, 0.95 * reveal), tw));
    p.drawPolyline(two(-3, -2));

    // The A: one solid leg, one in knocked-aside slices.
    const double apexY = 104, footY = 404, apexX = 256, lf = 146, rf = 366, half = 27;
    auto cl = [&](double y) { return apexX - (y - apexY) * (apexX - lf) / (footY - apexY); };
    auto cr = [&](double y) { return apexX + (y - apexY) * (rf - apexX) / (footY - apexY); };
    auto left = [&](double dx) {
        return QPolygonF{at(apexX - 22 + dx, apexY), at(apexX + 22 + dx, apexY), at(cl(footY) + half + dx, footY),
                         at(cl(footY) - half + dx, footY)};
    };
    const std::array<double, 8> offsets{0, 10, -7, 18, -12, 4, 26, -4};
    const double jolt = pulse * 14.0;
    auto slices = [&](double dx) {
        QList<QPolygonF> out;
        double y = apexY + 14;
        for (size_t k = 0; k < offsets.size(); ++k) {
            if (y >= footY)
                break;
            const double y0 = y, y1 = std::min(y + 31, footY);
            const double o = offsets[k] + dx + (k % 2 == 0 ? jolt : -jolt);
            out << QPolygonF{at(cr(y0) - half + o, y0), at(cr(y0) + half + o, y0), at(cr(y1) + half + o, y1),
                             at(cr(y1) - half + o, y1)};
            y += 37;
        }
        return out;
    };
    p.setPen(Qt::NoPen);
    for (const auto &[c, dx] : {std::pair{accentAlt, 4.0}, std::pair{accent, -4.0}}) {
        p.setBrush(light(c, 0.7 * reveal));
        p.drawPolygon(left(dx));
        for (const QPolygonF &sl : slices(dx))
            p.drawPolygon(sl);
    }
    p.setCompositionMode(QPainter::CompositionMode_SourceOver);
    p.setBrush(fade(white, 1.0));
    p.drawPolygon(left(0));
    for (const QPolygonF &sl : slices(0))
        p.drawPolygon(sl);

    // The laser crossbar fires out through the frame.
    const double reach = 24.0 + (476.0 - 24.0) * std::clamp((reveal - 0.3) / 0.7, 0.0, 1.0);
    if (reach <= 30.0) {
        p.restore();
        return;
    }
    lightOn(p);
    p.setPen(pen(light(accentAlt, 0.25 * (1.0 + pulse * 0.6)), 14.0 * s));
    p.drawLine(at(24, barY), at(reach, barY));
    p.setCompositionMode(QPainter::CompositionMode_SourceOver);
    p.setPen(pen(accentAlt, 5.0 * s));
    p.drawLine(at(24, barY), at(reach, barY));
    p.setPen(pen(Qt::white, std::max(1.5 * s, 1.0)));
    p.drawLine(at(24, barY), at(reach, barY));
    const double d = 12.0;
    p.setPen(pen(Qt::white, w));
    p.setBrush(accentAlt);
    p.drawPolygon(QPolygonF{at(reach + 12, barY), at(reach, barY - d), at(reach - 12, barY), at(reach, barY + d)});
    p.restore();
}

void Beat::step(double dt, double peak, double reactive) {
    const double target = std::clamp(std::log10(std::max(peak, 1e-6)) * 20.0 + 48.0, 0.0, 48.0) / 48.0 * reactive;
    const double k = target > level ? 0.5 : std::min(dt * 3.0, 1.0);
    level += (target - level) * k;
    avg += (level - avg) * std::min(dt * 1.5, 1.0);
    since += dt;
    if (level > 0.25 && level > avg * 1.25 + 0.04 && since > 0.18) {
        pulse = 1.0;
        since = 0.0;
    }
    pulse = std::max(0.0, pulse - dt * 2.5);
}

QPixmap mark(int px, const QColor &accent, const QColor &accentAlt, qreal dpr) {
    QPixmap pm(QSize(px, px) * dpr);
    pm.setDevicePixelRatio(dpr);
    pm.fill(Qt::transparent);
    QPainter p(&pm);
    paintMark(p, QRectF(0, 0, px, px), accent, accentAlt);
    return pm;
}

// --- The window's icon ---------------------------------------------------------

namespace {

constexpr std::array<int, 9> kSizes{16, 20, 24, 32, 40, 48, 64, 128, 256};
const char *const kPictures[] = {"pastel", "pastel-night", "undercurrent", "solar",     "abyss",   "sunset",
                                 "studio", "analog",       "aero",         "desktop95", "phosphor", "prism"};

using F3 = std::array<double, 3>;
F3 f3(const QColor &c) { return {double(c.red()), double(c.green()), double(c.blue())}; }
F3 mix(const F3 &a, const F3 &b, double t) {
    return {a[0] + (b[0] - a[0]) * t, a[1] + (b[1] - a[1]) * t, a[2] + (b[2] - a[2]) * t};
}
double lum(const F3 &c) {
    auto ch = [](double v) {
        v /= 255.0;
        return v <= 0.04045 ? v / 12.92 : std::pow((v + 0.055) / 1.055, 2.4);
    };
    return 0.2126 * ch(c[0]) + 0.7152 * ch(c[1]) + 0.0722 * ch(c[2]);
}
double contrast(const F3 &a, const F3 &b) {
    const double la = lum(a), lb = lum(b);
    return (std::max(la, lb) + 0.05) / (std::min(la, lb) + 0.05);
}
// `c` pushed toward white (dark tile) or black (light tile) until it
// stands out from the tile by `want`.
F3 legible(const F3 &c, const F3 &tile, double want) {
    const F3 target = lum(tile) < 0.18 ? F3{255, 255, 255} : F3{0, 0, 0};
    for (int i = 0; i <= 20; ++i) {
        const F3 m = mix(c, target, i / 20.0);
        if (contrast(m, tile) >= want)
            return m;
    }
    return target;
}

struct Palette {
    F3 tile, ink, main, second, rim, halo;
    bool dark;
};

Palette paletteFor(const Look &l) {
    Palette p;
    p.dark = lum(f3(l.background)) < 0.18;
    if (p.dark) {
        F3 tile = f3(l.background);
        if (lum(tile) > 0.03)
            tile = mix(tile, {0, 0, 0}, 0.4);
        const F3 text = f3(l.text);
        p.tile = tile;
        p.ink = contrast(text, tile) >= 7.0 ? text : F3{242, 248, 255};
        p.main = legible(f3(l.accent), tile, 3.0);
        p.second = legible(f3(l.accentAlt), tile, 3.0);
        p.rim = mix(p.main, {255, 255, 255}, 0.35);
        p.halo = p.main;
    } else {
        p.tile = f3(l.panel);
        p.ink = f3(l.text);
        p.main = legible(f3(l.accent), p.tile, 3.0);
        p.second = legible(f3(l.accentAlt), p.tile, 3.0);
        p.rim = mix(p.tile, p.ink, 0.55);
        p.halo = p.ink;
    }
    return p;
}

// Paints one size's masks in the palette's colours (make_icon.py's
// composite): mask R/G = the two lights, B = ink, A = tile; fx R/G = the
// lights' glow, B = the tile's rim light, A = the halo.
QImage composite(const QImage &maskIn, const QImage &fxIn, const Palette &p) {
    const QImage mask = maskIn.convertToFormat(QImage::Format_RGBA8888);
    const QImage fx = fxIn.convertToFormat(QImage::Format_RGBA8888);
    const double glowK = p.dark ? 0.55 : 0.25, haloK = p.dark ? 0.6 : 0.35;
    QImage out(mask.size(), QImage::Format_RGBA8888);
    for (int y = 0; y < mask.height(); ++y) {
        const uchar *m = mask.constScanLine(y);
        const uchar *f = y < fx.height() ? fx.constScanLine(y) : nullptr;
        uchar *o = out.scanLine(y);
        for (int x = 0; x < mask.width(); ++x) {
            const double m0 = m[4 * x] / 255.0, m1 = m[4 * x + 1] / 255.0, m2 = m[4 * x + 2] / 255.0,
                         m3 = m[4 * x + 3] / 255.0;
            double f0 = 0, f1 = 0, f2 = 0, f3a = 0;
            if (f && x < fx.width()) {
                f0 = f[4 * x] / 255.0;
                f1 = f[4 * x + 1] / 255.0;
                f2 = f[4 * x + 2] / 255.0;
                f3a = f[4 * x + 3] / 255.0;
            }
            F3 tile = mix(p.tile, p.main, f0 * glowK);
            tile = mix(tile, p.second, f1 * glowK);
            tile = mix(tile, p.rim, f2 * 0.6);
            // Premultiplied "over", bottom to top.
            F3 rgb{0, 0, 0};
            double a = 0;
            auto over = [&](const F3 &col, double cov) {
                for (int i = 0; i < 3; ++i)
                    rgb[i] = col[i] * cov + rgb[i] * (1.0 - cov);
                a = cov + a * (1.0 - cov);
            };
            over(p.halo, f3a * haloK);
            over(tile, m3);
            over(p.second, m1);
            over(p.main, m0);
            over(p.ink, m2);
            auto q = [](double v) { return uchar(std::clamp(std::lround(v), 0L, 255L)); };
            for (int i = 0; i < 3; ++i)
                o[4 * x + i] = a > 0 ? q(rgb[i] / a) : 0;
            o[4 * x + 3] = q(a * 255.0);
        }
    }
    return out;
}

// The drawing made for `size`, or the next larger one.
int sourceSize(int size) {
    for (int s : kSizes)
        if (s >= size)
            return s;
    return kSizes.back();
}

} // namespace

QImage appIconImage(const Look &look, int size) {
    const int src = sourceSize(size);
    QImage img;
    if (look.system) {
        img = QImage(QStringLiteral(":/af2/icon/audiform2-%1.png").arg(src));
    } else if (QImage own; !look.iconData.isEmpty() && own.loadFromData(look.iconData)) {
        // A theme file's own picture: its middle square, scaled to each size.
        const int side = std::min(own.width(), own.height());
        img = own.copy((own.width() - side) / 2, (own.height() - side) / 2, side, side)
                  .convertToFormat(QImage::Format_RGBA8888);
    } else if (std::any_of(std::begin(kPictures), std::end(kPictures),
                           [&](const char *n) { return look.icon == QLatin1String(n); })) {
        img = QImage(QStringLiteral(":/af2/icon/pictures/%1-%2.png").arg(look.icon).arg(src));
    } else {
        img = composite(QImage(QStringLiteral(":/af2/icon/masks/mask-%1.png").arg(src)),
                        QImage(QStringLiteral(":/af2/icon/masks/fx-%1.png").arg(src)), paletteFor(look));
    }
    if (!img.isNull() && img.width() != size)
        img = img.scaled(size, size, Qt::KeepAspectRatio, Qt::SmoothTransformation);
    return img;
}

QIcon appIcon(const Look &look) {
    QIcon icon;
    for (int s : kSizes)
        icon.addPixmap(QPixmap::fromImage(appIconImage(look, s)));
    return icon;
}

} // namespace Brand
