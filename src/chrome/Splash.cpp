// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.
// After AudiForm 2's app/src/splash.rs (the Mall, Undercurrent and letter
// pop splashes, their timings, colours, noise and water); © The Audiform2
// contributors, GPL-3.0-or-later.
#include "chrome/Splash.h"

#include "Prefs.h"
#include "Theme.h"
#include "chrome/HudCaustics.h" // --- p2-motion: caustics and wind in the splashes
#include "chrome/HudPictures.h" // --- end p2-motion
#include "rust/cxx.h"
#include "af2_bridge_cxx/lib.h"

#include <QBuffer>
#include <QFile>
#include <QFontMetricsF>
#include <QHash>
#include <QImageReader>
#include <QJsonArray>
#include <QLinearGradient>
#include <QPaintDevice>
#include <QPainter>
#include <QRadialGradient>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <functional>
#include <thread>
#include <vector>

namespace Splash {

namespace {

using Rgb = std::array<int, 3>;
constexpr double kTau = 6.283185307179586;

Rgb rgbOf(const QJsonObject &look, const char *key, Rgb fallback) {
    const QJsonArray a = look.value(QLatin1String(key)).toArray();
    if (a.size() < 3)
        return fallback;
    return {a[0].toInt(), a[1].toInt(), a[2].toInt()};
}

QColor rgba(Rgb c, double a) { return QColor(c[0], c[1], c[2], int(std::clamp(a, 0.0, 1.0) * 255.0)); }

Rgb mix(Rgb a, Rgb b, double t) {
    t = std::clamp(t, 0.0, 1.0);
    auto m = [t](int x, int y) { return int(x + (y - x) * t); };
    return {m(a[0], b[0]), m(a[1], b[1]), m(a[2], b[2])};
}

double ease(double t) {
    t = std::clamp(t, 0.0, 1.0);
    return 1.0 - std::pow(1.0 - t, 3.0);
}

// A small deterministic hash for scattering stars and bubbles.
float h(uint32_t i) {
    uint32_t x = (i * 0x9E3779B9u) ^ 0x85EBCA6Bu;
    x ^= x >> 15;
    x *= 0x2C1B3C6Du;
    x ^= x >> 12;
    return float(x & 0xFFFF) / 65535.0f;
}

// Smooth value noise in -1..1.
float valueNoise(float x, float y, uint32_t seed) {
    const float x0 = std::floor(x), y0 = std::floor(y);
    const float fx = x - x0, fy = y - y0;
    auto s = [](float t) { return t * t * (3.0f - 2.0f * t); };
    const float sx = s(fx), sy = s(fy);
    auto g = [seed](int i, int j) {
        const uint32_t k = (uint32_t(i) * 0x8DA6B343u) ^ (uint32_t(j) * 0xD8163841u) ^ (seed * 0xCB1AB31Fu);
        return h(k) * 2.0f - 1.0f;
    };
    const int i = int(x0), j = int(y0);
    const float a = g(i, j) + (g(i + 1, j) - g(i, j)) * sx;
    const float b = g(i, j + 1) + (g(i + 1, j + 1) - g(i, j + 1)) * sx;
    return a + (b - a) * sy;
}

void vgradient(QPainter &p, const QRectF &r, std::initializer_list<std::pair<double, Rgb>> stops, double a) {
    QLinearGradient g(r.topLeft(), r.bottomLeft());
    for (const auto &[f, c] : stops)
        g.setColorAt(f, rgba(c, a));
    p.fillRect(r, g);
}

// Bilinear in an RGB32/ARGB32 picture at (u, v) in 0..1, the edges held.
inline void sampleRgb(const QImage &img, float u, float v, float out[3]) {
    const int w = img.width(), hh = img.height();
    const float x = std::clamp(u * float(w - 1), 0.0f, float(w - 2));
    const float y = std::clamp(v * float(hh - 1), 0.0f, float(hh - 2));
    const int x0 = int(x), y0 = int(y);
    const float fx = x - x0, fy = y - y0;
    const auto *r0 = reinterpret_cast<const QRgb *>(img.constScanLine(y0));
    const auto *r1 = reinterpret_cast<const QRgb *>(img.constScanLine(y0 + 1));
    const QRgb a = r0[x0], b = r0[x0 + 1], c = r1[x0], d = r1[x0 + 1];
    auto ch = [&](int (*f)(QRgb)) {
        const float top = f(a) * (1 - fx) + f(b) * fx;
        const float bot = f(c) * (1 - fx) + f(d) * fx;
        return (top * (1 - fy) + bot * fy) / 255.0f;
    };
    out[0] = ch(qRed);
    out[1] = ch(qGreen);
    out[2] = ch(qBlue);
}

// Runs rows 0..n of `f` on a few cores.
void parallelRows(int n, const std::function<void(int, int)> &f) {
    const int threads = std::clamp(int(std::thread::hardware_concurrency()), 1, 8);
    const int band = std::max(1, (n + threads - 1) / threads);
    std::vector<std::thread> pool;
    for (int from = 0; from < n; from += band)
        pool.emplace_back(f, from, std::min(n, from + band));
    for (std::thread &t : pool)
        t.join();
}

// `src` warped onto an image `out` big: the picture point shown at each
// node of an nx x ny grid is uv(u, v) (u, v 0..1 across), blended between
// nodes as a textured mesh would; scaled by `gain` (light pictures).
QImage warp(const QImage &src, QSize out, int nx, int ny, const std::function<QPointF(double, double)> &uv,
            double gain = 1.0) {
    std::vector<QPointF> nodes(size_t((nx + 1) * (ny + 1)));
    for (int j = 0; j <= ny; ++j)
        for (int i = 0; i <= nx; ++i)
            nodes[size_t(j * (nx + 1) + i)] = uv(double(i) / nx, double(j) / ny);
    QImage img(out, QImage::Format_RGB32);
    const int ow = out.width(), oh = out.height();
    parallelRows(oh, [&](int from, int to) {
        for (int y = from; y < to; ++y) {
            auto *row = reinterpret_cast<QRgb *>(img.scanLine(y));
            const double gy = (y + 0.5) / oh * ny;
            const int j = std::min(int(gy), ny - 1);
            const double fy = gy - j;
            for (int x = 0; x < ow; ++x) {
                const double gx = (x + 0.5) / ow * nx;
                const int i = std::min(int(gx), nx - 1);
                const double fx = gx - i;
                const QPointF &a = nodes[size_t(j * (nx + 1) + i)], &b = nodes[size_t(j * (nx + 1) + i + 1)];
                const QPointF &c = nodes[size_t((j + 1) * (nx + 1) + i)], &d = nodes[size_t((j + 1) * (nx + 1) + i + 1)];
                const QPointF top = a + (b - a) * fx, bot = c + (d - c) * fx;
                const QPointF q = top + (bot - top) * fy;
                float px[3];
                sampleRgb(src, float(q.x()), float(q.y()), px);
                auto c8 = [gain](float v) { return std::clamp(int(v * 255.0f * float(gain)), 0, 255); };
                row[x] = qRgb(c8(px[0]), c8(px[1]), c8(px[2]));
            }
        }
    });
    return img;
}

// --- p2-motion: the caustic light for `job`, worked out a band per core
// (upstream's caustics::paint for the splash's slot); the last kept, for
// still water.
const QImage &causticLight(const HudCaustics::Job &job) {
    static HudCaustics::Job last;
    static QImage img;
    if (img.isNull() || !(last == job)) {
        img = QImage(job.size, QImage::Format_ARGB32_Premultiplied);
        parallelRows(job.size.height(), [&](int from, int to) { HudCaustics::renderRows(job, from, to, img); });
        last = job;
    }
    return img;
}
// --- end p2-motion

// The output's pixels per point.
double dprOf(QPainter &p) { return p.device() ? p.device()->devicePixelRatioF() : 1.0; }

QString themeName(const QJsonObject &look) { return look.value(QLatin1String("name")).toString(); }

QImage loadPicture(const QString &name, const QString &theme, int maxWidth) {
    static QHash<QString, QImage> cache;
    const QString key = theme + QLatin1Char('\x1f') + name + QLatin1Char('\x1f') + QString::number(maxWidth);
    if (auto it = cache.constFind(key); it != cache.constEnd())
        return *it;
    auto read = [maxWidth](QImageReader &r) {
        const QSize s = r.size();
        if (maxWidth > 0 && s.width() > maxWidth)
            r.setScaledSize(QSize(maxWidth, std::max(1, int(std::lround(double(s.height()) * maxWidth / s.width())))));
        return r.read();
    };
    QImage img;
    QStringList built;
    if (name.contains(QLatin1Char('.')))
        built << name;
    else
        built << name + QStringLiteral(".png") << name + QStringLiteral(".jpg");
    for (const QString &b : built) {
        if (b.contains(QLatin1Char('/')) || !QFile::exists(QStringLiteral(":/af2/themes/") + b))
            continue;
        QImageReader r(QStringLiteral(":/af2/themes/") + b);
        img = read(r);
        if (!img.isNull())
            break;
    }
    if (img.isNull() && !name.isEmpty()) {
        // A theme file's own, by its file name (or a made-up name + .png).
        const QByteArray data = Theme::dataDir().toUtf8(), th = theme.toUtf8();
        for (const QString &n : {name, name.contains(QLatin1Char('.')) ? QString() : name + QStringLiteral(".png")}) {
            if (n.isEmpty())
                continue;
            const QByteArray nb = n.toUtf8();
            const rust::Vec<uint8_t> b = af2::theme_file_bytes(rust::Str(data.constData(), size_t(data.size())),
                                                               rust::Str(th.constData(), size_t(th.size())),
                                                               rust::Str(nb.constData(), size_t(nb.size())));
            if (b.empty())
                continue;
            QByteArray bytes(reinterpret_cast<const char *>(b.data()), qsizetype(b.size()));
            QBuffer buf(&bytes);
            buf.open(QIODevice::ReadOnly);
            QImageReader r(&buf);
            img = read(r);
            if (!img.isNull())
                break;
        }
    }
    if (!img.isNull())
        img = img.convertToFormat(img.hasAlphaChannel() ? QImage::Format_ARGB32_Premultiplied : QImage::Format_RGB32);
    cache.insert(key, img);
    return img;
}

// A brush that tiles `img` over `origin`, one copy `w` x `h`.
QBrush tiled(const QImage &img, QPointF origin, double w, double hgt) {
    QBrush b(img);
    QTransform t;
    t.translate(origin.x(), origin.y());
    t.scale(w / img.width(), hgt / img.height());
    b.setTransform(t);
    return b;
}

} // namespace

QImage picture(const QString &name, const QString &theme) { return loadPicture(name, theme, 0); }

bool themed(const QString &splash) {
    return splash == QLatin1String("mall-day") || splash == QLatin1String("mall-night") ||
           splash == QLatin1String("undercurrent") || splash.startsWith(QLatin1String("pop:")) ||
           splash.startsWith(QLatin1String("scribble:"));
}

void paint(QPainter &p, const QRectF &screen, const QJsonObject &look, double t, double fade) {
    const QString s = look.value(QLatin1String("splash")).toString();
    if (s == QLatin1String("undercurrent"))
        undercurrent(p, screen, look, t, fade);
    else if (s.startsWith(QLatin1String("pop:")))
        pop(p, screen, look, t, fade, s.mid(4), false);
    else if (s.startsWith(QLatin1String("scribble:")))
        pop(p, screen, look, t, fade, s.mid(9), true);
    else
        mall(p, screen, look, t, fade, s == QLatin1String("mall-night"));
}

// --- Mall ----------------------------------------------------------------------

void mall(QPainter &p, const QRectF &screen, const QJsonObject &look, double t, double fade, bool night) {
    p.save();
    p.setRenderHints(QPainter::Antialiasing | QPainter::SmoothPixmapTransform);
    const double a = fade;
    const double horizon = screen.top() + screen.height() * 0.62;
    const QRectF sky(screen.topLeft(), QPointF(screen.right(), horizon));
    const QRectF floor(QPointF(screen.left(), horizon), screen.bottomRight());
    if (night) {
        vgradient(p, sky, {{0.0, {12, 8, 30}}, {0.55, {42, 24, 70}}, {1.0, {120, 50, 120}}}, a);
        vgradient(p, floor, {{0.0, {30, 14, 52}}, {1.0, {8, 20, 28}}}, a);
        // Stars twinkle in.
        p.setPen(Qt::NoPen);
        for (uint32_t i = 0; i < 140; ++i) {
            const double x = screen.left() + h(i) * screen.width();
            const double y = sky.top() + h(i + 999) * sky.height() * 0.9;
            const double tw = 0.5 + 0.5 * std::sin(t * (2.0 + h(i + 7) * 4.0) + h(i + 3) * 6.0);
            const double on = std::clamp((t - h(i + 11) * 0.8) / 0.4, 0.0, 1.0);
            const double r = 0.6 + h(i + 5) * 1.3;
            p.setBrush(rgba({230, 220, 255}, a * on * (0.35 + 0.65 * tw)));
            p.drawEllipse(QPointF(x, y), r, r);
        }
    } else {
        vgradient(p, sky, {{0.0, {255, 190, 222}}, {0.45, {255, 214, 196}}, {0.8, {255, 232, 214}}, {1.0, {255, 200, 230}}},
                  a);
        vgradient(p, floor, {{0.0, {232, 214, 255}}, {1.0, {190, 240, 226}}}, a);
    }

    // The sun (or moon) rises out of the horizon, striped below its middle.
    const double rise = ease(t / 1.3);
    const double r = std::min(screen.height(), screen.width()) * 0.26;
    const QPointF c(screen.center().x(), horizon + r * 0.35 - rise * r * 0.7);
    const Rgb top = night ? Rgb{236, 232, 255} : Rgb{255, 196, 107};
    const Rgb mid = night ? Rgb{200, 170, 255} : Rgb{255, 143, 199};
    const Rgb bottom = night ? Rgb{255, 143, 199} : Rgb{179, 156, 255};
    p.setPen(Qt::NoPen);
    if (night) {
        p.setBrush(rgba({255, 143, 199}, 0.08 * a));
        p.drawEllipse(c, r * 1.35, r * 1.35);
    }
    const double step = 2.0;
    p.setRenderHint(QPainter::Antialiasing, false);
    for (double y = c.y() - r; y < std::min(c.y() + r, horizon); y += step) {
        const double f = (y - (c.y() - r)) / (2.0 * r);
        // The gaps widen towards the bottom, as on a 1980s record sleeve.
        bool gap = false;
        if (f > 0.5) {
            const double v = (f - 0.5) * 12.0;
            gap = v - std::floor(v) < 0.12 + (f - 0.5) * 0.9;
        }
        if (gap)
            continue;
        const double dy = y + step * 0.5 - c.y();
        const double w = std::sqrt(std::max(r * r - dy * dy, 0.0));
        const Rgb col = f < 0.5 ? mix(top, mid, f * 2.0) : mix(mid, bottom, (f - 0.5) * 2.0);
        p.fillRect(QRectF(QPointF(c.x() - w, y), QPointF(c.x() + w, std::min(y + step, horizon))), rgba(col, a));
    }
    p.setRenderHint(QPainter::Antialiasing, true);

    // The grid floor, running towards you.
    const Rgb grid = night ? Rgb{255, 120, 200} : Rgb{190, 120, 255};
    const double gt = ease((t - 0.2) / 0.8);
    const QPointF vanish(screen.center().x(), horizon);
    p.setPen(QPen(rgba(grid, 0.55 * a), 1.2));
    for (int i = -16; i <= 16; ++i) {
        const QPointF end(screen.center().x() + i * screen.width() / 10.0, screen.bottom());
        p.drawLine(vanish, vanish + (end - vanish) * gt);
    }
    const double scroll = t * 0.9 - std::floor(t * 0.9);
    for (int k = 0; k < 14; ++k) {
        const double z = (k + scroll) / 14.0;
        const double yy = horizon + (screen.bottom() - horizon) * z * z;
        p.setPen(QPen(rgba(grid, (0.15 + 0.5 * z) * a * gt), 1.0 + z * 1.5));
        p.drawLine(QPointF(screen.left(), yy), QPointF(screen.right(), yy));
    }
    p.setPen(QPen(rgba(grid, 0.9 * a), 2.0));
    p.drawLine(QPointF(screen.left(), horizon), QPointF(screen.right(), horizon));

    // Marble columns slide in from the edges.
    const QString columns = look.value(QLatin1String("columns")).toString();
    const QString theme = themeName(look);
    QString set = columns.isEmpty() ? QStringLiteral("mall-day") : columns;
    if (look.value(QLatin1String("realistic")).toBool(true))
        set += QStringLiteral("-real");
    const double ch = screen.height() * 0.78;
    const double cw = ch * 26.0 / 220.0;
    const double slide = ease((t - 0.1) / 0.9);
    const QImage shaftImg = picture(set + QStringLiteral("-shaft"), theme);
    const QImage capImg = picture(set + QStringLiteral("-capital"), theme);
    const QImage baseImg = picture(set + QStringLiteral("-base"), theme);
    p.setPen(Qt::NoPen);
    p.setOpacity(std::clamp(a, 0.0, 1.0));
    for (bool left : {true, false}) {
        const double x = left ? screen.left() + screen.width() * 0.08 - (1.0 - slide) * screen.width() * 0.3
                              : screen.right() - screen.width() * 0.08 - cw + (1.0 - slide) * screen.width() * 0.3;
        const QRectF rc(QPointF(x, horizon + screen.height() * 0.08 - ch), QSizeF(cw, ch));
        const QRectF cap(rc.topLeft(), QSizeF(cw, cw * 30.0 / 26.0));
        const QRectF base(QPointF(rc.left(), rc.bottom() - cw * 24.0 / 26.0), rc.bottomRight());
        const QRectF shaft(QPointF(rc.left(), cap.bottom()), QPointF(rc.right(), base.top()));
        if (!shaftImg.isNull())
            p.fillRect(shaft, tiled(shaftImg, shaft.topLeft(), cw, cw * 12.0 / 26.0));
        if (!capImg.isNull())
            p.drawImage(cap, capImg);
        if (!baseImg.isNull())
            p.drawImage(base, baseImg);
    }

    // A row of glazed tiles along the bottom.
    const QImage tiles = picture(columns + QStringLiteral("-tiles"), theme);
    const double tileH = 28.0;
    const QRectF tr(QPointF(screen.left(), screen.bottom() - tileH), screen.bottomRight());
    const double wipe = ease((t - 0.5) / 0.7);
    const QRectF shown(tr.topLeft(), QPointF(tr.left() + tr.width() * wipe, tr.bottom()));
    if (!tiles.isNull() && shown.width() > 0)
        p.fillRect(shown, tiled(tiles, tr.topLeft(), tileH * 8.0, tileH));

    // The neon sign from the menu bar, larger: it flickers on, then holds.
    const double tt = ease((t - 0.55) / 0.6);
    const double size = std::clamp(screen.width() / 14.0, 36.0, 92.0);
    const QPointF at(screen.center().x(), screen.top() + screen.height() * 0.12);
    const QImage sign = picture(night ? QStringLiteral("mall-night-neon-big") : QStringLiteral("mall-day-neon-big"));
    if (!sign.isNull()) {
        const double width = std::clamp(screen.width() * 0.42, 320.0, 900.0);
        const QSizeF sz(width, width * sign.height() / std::max(1, sign.width()));
        const QRectF sr(at + QPointF(0, size * 0.45) - QPointF(sz.width() / 2, sz.height() / 2), sz);
        // A neon strike: on, off, on, before it settles.
        const double x = t - 0.55;
        const double strike = x < 0.0 ? 0.0 : x < 0.08 ? 1.0 : x < 0.16 ? 0.25 : x < 0.24 ? 1.0 : x < 0.3 ? 0.5 : 1.0;
        const double k = std::clamp(a * strike * std::max(tt, 0.6), 0.0, 1.0);
        if (k > 0) {
            p.setOpacity(k);
            p.drawImage(sr, sign);
        }
    }
    p.setOpacity(1.0);

    // The Japanese lines type themselves out.
    const QStringList lines =
        night ? QStringList{QStringLiteral("オーディオフォーム ・ ２"), QStringLiteral("ショッピングモール ・ ナイト")}
              : QStringList{QStringLiteral("オーディオフォーム ・ ２"),
                            QStringLiteral("ショッピングモール ・ ａｅｓｔｈｅｔｉｃ")};
    const Rgb sub = night ? Rgb{255, 154, 213} : Rgb{106, 79, 179};
    QFont font = p.font();
    font.setPixelSize(std::max(1, int(std::lround(size * 0.3))));
    p.setFont(font);
    const QFontMetricsF fm(font);
    p.setPen(rgba(sub, a));
    for (int i = 0; i < lines.size(); ++i) {
        const QString &line = lines[i];
        const double start = 0.95 + i * 0.35;
        const int n = int(line.size());
        const int k = int(std::clamp((t - start) / 0.5, 0.0, 1.0) * n);
        const double y = at.y() + size * 1.95 + i * size * 0.42;
        const double x = screen.center().x() - fm.horizontalAdvance(line) * 0.5;
        p.drawText(QRectF(x, y - fm.height(), screen.width(), fm.height() * 2), Qt::AlignLeft | Qt::AlignVCenter,
                   line.left(k));
    }
    p.restore();
}

// --- Undercurrent --------------------------------------------------------------

namespace {

// The splash title's letters: how much of the water behind them they
// hide, how many times over the water under them is added again, and a
// little of their pale colour on top.
constexpr float kCover = 0.04f, kExpose = 1.6f, kLift = 0.16f;
// The title (and its shadow) tilted this many degrees counterclockwise.
constexpr float kTilt = 5.0f;
// How far the title follows the water's swell.
constexpr float kRide = 0.5f;

// The gentle swell over the water at screen point (u, v), as an offset
// into the picture (its x; y takes 0.7 of it).
float waterSwell(float u, float v, float t) { return 0.006f * std::sin(v * 11.0f + t * 1.3f) + 0.004f * std::cos(u * 17.0f - t * 1.1f); }

// A finer, uneven ripple over the water (x in screen heights), -1..1.
float waterRipple(float x, float y, float t) {
    return 0.65f * valueNoise(x * 9.0f + t * 0.6f, y * 9.0f - t * 0.4f, 71) +
           0.35f * valueNoise(x * 23.0f - t * 0.9f, y * 23.0f + t * 0.7f, 72);
}

// Where in the painted water the splash shows at screen point (u, v): a
// vortex winding tighter near the middle, the swell and a ripple over it.
QPointF waterUv(float u, float v, float t, float aspect) {
    const float dx = (u - 0.5f) * aspect, dy = v - 0.5f;
    const float r = std::sqrt(dx * dx + dy * dy);
    const float ang = (0.15f + 0.22f * t) * std::exp(-r * 2.4f) + 0.04f * std::sin(t * 0.7f + r * 6.0f);
    const float s = std::sin(ang), c = std::cos(ang);
    const float rx = dx * c - dy * s, ry = dx * s + dy * c;
    const float swell = waterSwell(u, v, t) + waterRipple(u * aspect, v, t) * 0.0035f;
    return {0.5 + rx / aspect * 0.86 + swell, 0.5 + ry * 0.86 + swell * 0.7};
}

// The waves of the rendered logo at point (x, y) of the title, scaled to
// its letters' height `lh`.
void logoWaves(float x, float y, float lh, float t, float ph, float &dx, float &dy) {
    const float u = x / lh, v = y / lh;
    const uint32_t seed = uint32_t(ph * 1000.0f);
    const float fine = lh * 0.022f, swell = lh * 0.055f;
    auto n = [seed](float sx, float sy, uint32_t k) { return valueNoise(sx, sy, seed + k); };
    dx = fine * n(u * 4.0f + t * 0.35f, v * 4.0f - t * 0.2f, 1) + swell * n(u - t * 0.12f, v + t * 0.08f, 2);
    dy = fine * n(u * 4.0f - t * 0.3f, v * 4.0f + t * 0.25f, 3) + swell * 1.3f * n(u + t * 0.1f, v - t * 0.1f, 4);
}

// The colour streaks under the splash, made once: noise swirled through
// itself, lit along a few thin bands (black elsewhere, added as light).
const QImage &flareTexture() {
    static const QImage tex = [] {
        const int w = 320, hh = 200; // upstream's 640 x 400 at half: soft anyway
        QImage img(w, hh, QImage::Format_RGB32);
        struct Band {
            float centre, width, col[3];
        };
        const Band bands[3] = {{0.30f, 0.055f, {235, 105, 35}}, {0.50f, 0.045f, {60, 205, 235}}, {0.70f, 0.060f, {175, 235, 55}}};
        parallelRows(hh, [&](int from, int to) {
            for (int y = from; y < to; ++y) {
                auto *row = reinterpret_cast<QRgb *>(img.scanLine(y));
                for (int x = 0; x < w; ++x) {
                    const float u = float(x) / hh * 2.2f, v = float(y) / hh * 2.2f;
                    const float q0 = valueNoise(u, v, 11), q1 = valueNoise(u + 5.2f, v + 1.3f, 12);
                    const float r0 = valueNoise(u + 3.0f * q0 + 1.7f, v + 3.0f * q1 + 9.2f, 13);
                    const float r1 = valueNoise(u + 3.0f * q0 + 8.3f, v + 3.0f * q1 + 2.8f, 14);
                    float f = 0.5f + 0.5f * valueNoise(u * 1.6f + 3.5f * r0, v * 1.6f + 3.5f * r1, 15);
                    f += 0.012f * valueNoise(u * 40.0f, v * 40.0f, 16);
                    const float patch = std::clamp(valueNoise(u * 0.7f + 4.0f, v * 0.7f + 7.0f, 17) * 1.4f - 0.15f, 0.0f, 1.0f);
                    float c[3] = {0, 0, 0};
                    for (const Band &b : bands) {
                        const float d = (f - b.centre) / b.width;
                        const float k = std::exp(-d * d) * patch;
                        for (int i = 0; i < 3; ++i)
                            c[i] += b.col[i] * k;
                    }
                    row[x] = qRgb(int(std::min(c[0], 255.0f)), int(std::min(c[1], 255.0f)), int(std::min(c[2], 255.0f)));
                }
            }
        });
        return img;
    }();
    return tex;
}

// The title on the water, made this frame (upstream's water_title): the
// letters ride the water's swell (bent too while still rising), and their
// shadow is a second copy the water moves on its own; the letters are
// see-through, raising the exposure of the water under them. Drawn into
// `r` as a shadow layer (darkening) and a light layer (added).
void waterTitle(QPainter &p, const QRectF &screen, const QRectF &r, float t, float bend, const QImage &mask, Rgb fillRgb,
                float alpha, const QImage &water) {
    const float aspect = float(screen.width() / std::max(1.0, screen.height()));
    const QPointF centre = screen.center();
    const float reach = float(std::max(screen.width(), screen.height()) * 0.75);
    const int ow = int(std::clamp(r.width() * dprOf(p), 64.0, 900.0));
    const int oh = std::max(16, int(ow * r.height() / r.width()));
    const float sw = float(std::max(1.0, screen.width())), sh = float(std::max(1.0, screen.height()));
    const float rw = float(r.width()), rh = float(r.height());
    const int mw = mask.width(), mh = mask.height();
    const float fill[3] = {float(fillRgb[0]), float(fillRgb[1]), float(fillRgb[2])};
    const float dark[3] = {6.0f, 12.0f, 40.0f};
    const float letterH = rh * 0.674f;
    const float tiltS = std::sin(kTilt * float(kTau) / 360.0f), tiltC = std::cos(kTilt * float(kTau) / 360.0f);
    constexpr int GRID = 8;
    const int gw = ow / GRID + 2, gh = oh / GRID + 2;
    std::vector<std::array<float, 7>> nodes(size_t(gw * gh));
    for (int gy = 0; gy < gh; ++gy)
        for (int gx = 0; gx < gw; ++gx) {
            const float u = float(gx * GRID) / ow, v = float(gy * GRID) / oh;
            const float x = float(r.left()) + u * rw, y = float(r.top()) + v * rh;
            const float su = (x - float(screen.left())) / sw, sv = (y - float(screen.top())) / sh;
            const float s = waterSwell(su, sv, t);
            float wx, wy, wx2, wy2;
            logoWaves(u * rw, v * rh, letterH, t, 0.0f, wx, wy);
            const float lx = bend * std::sin(v * 8.0f + t * 2.6f + u * 3.0f) - kRide * s / 0.86f * sw + wx;
            const float ly = bend * 0.5f * std::cos(u * 6.5f + t * 2.1f) - kRide * s * 0.7f / 0.86f * sh + wy;
            const float s2 = waterSwell(su + 0.13f, sv + 0.07f, t + 0.9f);
            const float pushX = rh * 0.030f * (1.0f + 0.9f * std::sin(u * 5.1f + 0.7f + t * 0.4f));
            const float pushY = rh * 0.028f * (1.0f + 0.8f * std::cos(u * 3.7f + v * 2.0f + 1.3f - t * 0.3f));
            const float fine = rh * 0.004f;
            logoWaves(u * rw, v * rh, letterH, t, 2.3f, wx2, wy2);
            const float sx = pushX - kRide * s2 / 0.86f * sw * 1.3f + fine * std::sin(v * 23.0f + u * 9.0f + t * 3.1f) + wx2 * 1.1f;
            const float sy = pushY - kRide * s2 * 0.7f / 0.86f * sh * 1.3f + fine * std::cos(u * 19.0f - v * 7.0f + t * 2.7f) +
                             wy2 * 1.1f;
            const QPointF wuv = waterUv(su, sv, t, aspect);
            const float d = float(std::hypot(x - centre.x(), y - centre.y())) / reach;
            const float depth = (1.0f - 0.85f * std::min(d, 1.0f)) * 0.75f * 235.0f / 255.0f;
            nodes[size_t(gy * gw + gx)] = {lx, ly, sx, sy, float(wuv.x()), float(wuv.y()), depth};
        }
    auto maskAt = [&](float x, float y) -> float {
        if (x < 0 || y < 0 || x >= float(mw - 1) || y >= float(mh - 1))
            return 0.0f;
        const int x0 = int(x), y0 = int(y);
        const float fx = x - x0, fy = y - y0;
        const uchar *r0 = mask.constScanLine(y0) + x0, *r1 = mask.constScanLine(y0 + 1) + x0;
        const float top = r0[0] * (1 - fx) + r0[1] * fx, bot = r1[0] * (1 - fx) + r1[1] * fx;
        return (top * (1 - fy) + bot * fy) / 255.0f;
    };
    QImage shade(ow, oh, QImage::Format_ARGB32_Premultiplied); // darkening: black at the cover
    QImage lit(ow, oh, QImage::Format_RGB32);                  // added light
    parallelRows(oh, [&](int from, int to) {
        for (int oy = from; oy < to; ++oy) {
            auto *srow = reinterpret_cast<QRgb *>(shade.scanLine(oy));
            auto *lrow = reinterpret_cast<QRgb *>(lit.scanLine(oy));
            const float v = float(oy) / oh;
            const int gy = oy / GRID;
            const float fy = float(oy % GRID) / GRID;
            for (int ox = 0; ox < ow; ++ox) {
                srow[ox] = 0;
                lrow[ox] = qRgb(0, 0, 0);
                const float u = float(ox) / ow;
                const int gx = ox / GRID;
                const float fx = float(ox % GRID) / GRID;
                const auto &n00 = nodes[size_t(gy * gw + gx)], &n10 = nodes[size_t(gy * gw + gx + 1)];
                const auto &n01 = nodes[size_t((gy + 1) * gw + gx)], &n11 = nodes[size_t((gy + 1) * gw + gx + 1)];
                float q[7];
                for (int k = 0; k < 7; ++k) {
                    const float top = n00[size_t(k)] + (n10[size_t(k)] - n00[size_t(k)]) * fx;
                    const float bot = n01[size_t(k)] + (n11[size_t(k)] - n01[size_t(k)]) * fx;
                    q[k] = top + (bot - top) * fy;
                }
                const float ox_ = (u - 0.5f) * rw, oy_ = (v - 0.5f) * rh;
                const float tu = 0.5f + (ox_ * tiltC - oy_ * tiltS) / rw;
                const float tv = 0.5f + (ox_ * tiltS + oy_ * tiltC) / rh;
                const float aL = maskAt((tu - q[0] / rw) * mw, (tv - q[1] / rh) * mh);
                const float aS = maskAt((tu - q[2] / rw) * mw, (tv - q[3] / rh) * mh) * (1.0f - aL);
                const float l = aL * alpha;
                const float as = aS * 0.62f * alpha;
                if (l + as <= 0.002f)
                    continue;
                float under[3] = {0, 0, 0};
                if (!water.isNull()) {
                    sampleRgb(water, q[4], q[5], under);
                    for (float &c : under)
                        c *= q[6] * 255.0f;
                }
                const float cover = std::clamp(aL * kCover * alpha + as, 0.0f, 1.0f);
                srow[ox] = qRgba(0, 0, 0, int(cover * 255.0f));
                auto ch = [&](int k) { return std::clamp(int(under[k] * kExpose * l + fill[k] * kLift * l + dark[k] * as), 0, 255); };
                lrow[ox] = qRgb(ch(0), ch(1), ch(2));
            }
        }
    });
    p.drawImage(r, shade);
    p.save();
    p.setCompositionMode(QPainter::CompositionMode_Plus);
    p.drawImage(r, lit);
    p.restore();
}

// --- p2-motion: a title without a mask (`src`, premultiplied) bent and
// riding the swell as upstream's warped mesh does: the picture point (u, v)
// moves to r's point plus a bend while it rises and the water's swell.
// Worked out per pixel (each output pixel finds the point that lands on
// it), into an image for `out` (r with room for the movement).
QImage bendTitle(const QImage &src, const QRectF &screen, const QRectF &r, float t, float bend, double dpr, QRectF &out) {
    const double sw = screen.width(), sh = screen.height();
    const double room = bend + 0.012 * std::max(sw, sh) / 0.86 + 2.0;
    out = r.adjusted(-room, -room, room, room);
    const double scale = std::min(dpr, 1600.0 / std::max(1.0, out.width()));
    const QSize size(std::max(1, int(std::ceil(out.width() * scale))), std::max(1, int(std::ceil(out.height() * scale))));
    QImage img(size, QImage::Format_ARGB32_Premultiplied);
    img.bits(); // detached before the bands write to it
    const int iw = src.width(), ih = src.height();
    if (iw < 2 || ih < 2) {
        img.fill(Qt::transparent);
        return img;
    }
    // Where picture point (u, v) is moved by (upstream's undercurrent mesh).
    auto moved = [&](double u, double v, double &dx, double &dy) {
        const double x = r.left() + u * r.width(), y = r.top() + v * r.height();
        const float s = waterSwell(float((x - screen.left()) / sw), float((y - screen.top()) / sh), t);
        dx = bend * std::sin(v * 8.0 + t * 2.6 + u * 3.0) - s / 0.86 * sw;
        dy = bend * 0.5 * std::cos(u * 6.5 + t * 2.1) - s * 0.7 / 0.86 * sh;
    };
    parallelRows(size.height(), [&](int from, int to) {
        for (int py = from; py < to; ++py) {
            auto *line = reinterpret_cast<QRgb *>(img.scanLine(py));
            const double y = out.top() + (py + 0.5) / scale;
            for (int px = 0; px < size.width(); ++px) {
                const double x = out.left() + (px + 0.5) / scale;
                double u = (x - r.left()) / r.width(), v = (y - r.top()) / r.height();
                // The point landing here: a few steps settle it (the bend
                // changes slowly across the title).
                for (int k = 0; k < 3; ++k) {
                    double dx, dy;
                    moved(u, v, dx, dy);
                    u = (x - dx - r.left()) / r.width();
                    v = (y - dy - r.top()) / r.height();
                }
                const double fx = u * iw - 0.5, fy = v * ih - 0.5;
                const int x0 = int(std::floor(fx)), y0 = int(std::floor(fy));
                if (x0 < -1 || y0 < -1 || x0 >= iw || y0 >= ih) {
                    line[px] = 0;
                    continue;
                }
                const double ax = fx - x0, ay = fy - y0;
                auto at = [&](int xx, int yy) -> QRgb {
                    return (xx < 0 || yy < 0 || xx >= iw || yy >= ih) ? 0 : reinterpret_cast<const QRgb *>(src.constScanLine(yy))[xx];
                };
                const QRgb c00 = at(x0, y0), c10 = at(x0 + 1, y0), c01 = at(x0, y0 + 1), c11 = at(x0 + 1, y0 + 1);
                auto ch = [&](int (*f)(QRgb)) {
                    const double top = f(c00) * (1 - ax) + f(c10) * ax, bot = f(c01) * (1 - ax) + f(c11) * ax;
                    return std::clamp(int(top * (1 - ay) + bot * ay + 0.5), 0, 255);
                };
                line[px] = qRgba(ch(qRed), ch(qGreen), ch(qBlue), ch(qAlpha));
            }
        }
    });
    return img;
}
// --- end p2-motion

} // namespace

void undercurrent(QPainter &p, const QRectF &screen, const QJsonObject &look, double t, double fade) {
    p.save();
    p.setRenderHints(QPainter::Antialiasing | QPainter::SmoothPixmapTransform);
    const double a = fade;
    const QString theme = themeName(look);
    // --- p2-motion: with light playing through the water (upstream's
    // caustics, none in Lite) the water is drawn into a layer first, for
    // the light to be laid over it by multiplying, as upstream's shader
    // does: lighting the bright, shallow parts and fading over the deep.
    const double caustics = Prefs::liteEffects() ? 0.0 : look.value(QLatin1String("caustics")).toDouble();
    const bool lit = caustics > 0 && a > 0;
    QImage layer;
    QPainter layerPainter;
    if (lit) {
        const double scale = std::min(dprOf(p), 1920.0 / std::max(1.0, screen.width()));
        layer = QImage(std::max(1, int(std::ceil(screen.width() * scale))), std::max(1, int(std::ceil(screen.height() * scale))),
                       QImage::Format_ARGB32_Premultiplied);
        layer.fill(Qt::transparent);
        layerPainter.begin(&layer);
        layerPainter.setRenderHints(QPainter::Antialiasing | QPainter::SmoothPixmapTransform);
        layerPainter.scale(layer.width() / screen.width(), layer.height() / screen.height());
        layerPainter.translate(-screen.topLeft());
    }
    QPainter &wp = lit ? layerPainter : p;
    // --- end p2-motion
    wp.fillRect(screen, rgba({2, 5, 20}, a));
    const float aspect = float(screen.width() / std::max(1.0, screen.height()));
    const float tf = float(t);
    // Worked out at about half the screen's points (soft, moving water).
    const QSize low(std::clamp(int(screen.width() / 2), 16, 800),
                    std::clamp(int(screen.width() / 2 * screen.height() / std::max(1.0, screen.width())), 16, 500));
    // The painted water, turning slowly about the middle.
    const QImage water = loadPicture(look.value(QLatin1String("picture")).toString(), theme, 960);
    if (!water.isNull()) {
        const QImage w = warp(water, low, 128, 80, [&](double u, double v) { return waterUv(float(u), float(v), tf, aspect); });
        wp.setOpacity(std::clamp(a * 235.0 / 255.0, 0.0, 1.0));
        wp.drawImage(screen, w);
        wp.setOpacity(1.0);
    }
    // Depth: the water darkens away from the middle, as if very deep.
    const QPointF c = screen.center();
    const double rr = std::max(screen.width(), screen.height()) * 0.75;
    QRadialGradient depth(c, rr);
    depth.setColorAt(0.0, rgba({1, 3, 16}, 0.0));
    depth.setColorAt(1.0, rgba({1, 3, 16}, 0.85 * a));
    wp.fillRect(screen, depth);
    wp.fillRect(screen, rgba({2, 6, 28}, 0.25 * a));
    // Colour flaring through the water, drifting with the swell; light.
    {
        const QSize fl(std::max(16, low.width() / 2), std::max(16, low.height() / 2));
        const QImage f = warp(flareTexture(), fl, 96, 60,
                              [&](double u, double v) {
                                  const float s = waterSwell(float(u), float(v), tf) +
                                                  waterRipple(float(u) * aspect, float(v), tf + 3.0f) * 0.004f;
                                  return QPointF(0.08 + u * 0.84 + s * 1.6 + t * 0.012, 0.08 + v * 0.84 + s * 1.1 - t * 0.008);
                              },
                              a * 120.0 / 255.0);
        wp.save();
        wp.setCompositionMode(QPainter::CompositionMode_Plus);
        wp.drawImage(screen, f);
        wp.restore();
    }
    // --- p2-motion: the light, under the title (held still when the theme
    // has no motion).
    if (lit) {
        layerPainter.end();
        const bool pixel = look.value(QLatin1String("pixel")).toBool();
        const double chunk = pixel ? 4.0 : 3.0;
        HudCaustics::Job job;
        job.size = QSize(std::max(1, int(std::ceil(screen.width() / chunk))), std::max(1, int(std::ceil(screen.height() / chunk))));
        job.stepX = screen.width() / job.size.width();
        job.stepY = screen.height() / job.size.height();
        job.t = look.value(QLatin1String("motion")).toDouble() > 0 ? t * 0.5 : 0.0;
        // Softer than on the backdrop (no glass lies over it here), and
        // stronger for being multiplied, as upstream's.
        job.strength = std::min(caustics * a * 0.55 * 2.6, 4.0);
        const Rgb ca = rgbOf(look, "accent", {0, 200, 220}), cb = rgbOf(look, "accent_alt", {255, 200, 80});
        job.a = QColor(ca[0], ca[1], ca[2]);
        job.b = QColor(cb[0], cb[1], cb[2]);
        const QImage &light = causticLight(job);
        // Each pixel of the water plus itself times the light over it.
        const int lw = layer.width(), lh = layer.height(), cw = light.width(), ch = light.height();
        parallelRows(lh, [&](int from, int to) {
            for (int y = from; y < to; ++y) {
                auto *row = reinterpret_cast<QRgb *>(layer.scanLine(y));
                const auto *src = reinterpret_cast<const QRgb *>(light.constScanLine(std::min(ch - 1, y * ch / lh)));
                for (int x = 0; x < lw; ++x) {
                    const QRgb l = src[std::min(cw - 1, x * cw / lw)], d = row[x];
                    auto add = [](int dc, int lc) { return std::min(255, dc + dc * lc / 255); };
                    row[x] = qRgba(add(qRed(d), qRed(l)), add(qGreen(d), qGreen(l)), add(qBlue(d), qBlue(l)), qAlpha(d));
                }
            }
        });
        p.drawImage(screen, layer);
    }
    // --- end p2-motion

    // The title rises from the deep: dim, blue and bent by the water at
    // first, clearing and steadying as it reaches the surface. A theme
    // with a letter mask for its title (`<title>-mask`) has it built each
    // frame on the water, its shadow moving on its own.
    const QString title = look.value(QLatin1String("title_picture")).toString();
    const QImage tex = picture(title, theme);
    if (!tex.isNull()) {
        static QHash<QString, QImage> masks;
        if (!masks.contains(title)) {
            const QImage m = picture(title + QStringLiteral("-mask"), theme);
            masks.insert(title, m.isNull() ? QImage() : m.convertToFormat(QImage::Format_Grayscale8));
        }
        const QImage mask = masks.value(title);
        const double tw = mask.isNull() ? tex.width() : mask.width();
        const double tht = mask.isNull() ? tex.height() : mask.height();
        const double rise = ease((t - 0.15) / 1.9);
        const double w = std::min(screen.width() * 0.44, tw * 1.7) * (0.82 + 0.18 * rise);
        const double hgt = w * tht / tw;
        const QRectF r(c - QPointF(0, 20) - QPointF(w / 2, hgt / 2), QSizeF(w, hgt));
        const double bend = 14.0 * std::pow(1.0 - rise, 1.3);
        const Rgb col = mix({40, 110, 160}, {255, 255, 255}, rise);
        const double alpha = std::clamp(std::pow(rise, 1.4) * a, 0.0, 1.0);
        if (!mask.isNull()) {
            // Pale cyan light, as the cover's letters.
            waterTitle(p, screen, r, tf, float(bend), mask, mix(col, {150, 215, 240}, 0.55), float(alpha), water);
        } else if (alpha > 0) {
            // A theme file's title without a mask: bent, riding the swell.
            QImage tinted = tex.convertToFormat(QImage::Format_ARGB32_Premultiplied);
            {
                QPainter tp(&tinted);
                tp.setCompositionMode(QPainter::CompositionMode_Multiply);
                tp.fillRect(tinted.rect(), rgba(col, 1.0));
                tp.setCompositionMode(QPainter::CompositionMode_DestinationIn);
                tp.drawImage(0, 0, tex);
            }
            // --- p2-motion: bent smoothly, each pixel where upstream's 60 x 20
            // mesh puts it.
            const double dpr = dprOf(p);
            QRectF out;
            const QImage bent = bendTitle(tinted, screen, r, tf, float(bend), dpr, out);
            p.setOpacity(alpha);
            p.drawImage(out, bent);
            p.setOpacity(1.0);
            // --- end p2-motion
        }
    }
    p.restore();
}

// --- Letter pop ----------------------------------------------------------------

namespace {

// Which drawn frame of picture `name` shows at `t` (8 a second): `name`
// itself, then `name~2.png`, `name~3.png`... as far as they exist.
QString cel(const QString &name, const QString &theme, double t) {
    const int dot = int(name.lastIndexOf(QLatin1Char('.')));
    const QString stem = dot < 0 ? name : name.left(dot), ext = dot < 0 ? QString() : name.mid(dot + 1);
    auto frame = [&](int k) { return k == 0 ? name : QStringLiteral("%1~%2.%3").arg(stem).arg(k + 1).arg(ext); };
    int n = 1;
    while (n < 8 && !picture(frame(n), theme).isNull())
        ++n;
    return frame(int(t * 8.0) % n);
}

// Where a letter sits on its picture (0..1 across and down).
QPointF letterCentre(const QString &key, const QImage &img) {
    static QHash<QString, QPointF> centres;
    if (auto it = centres.constFind(key); it != centres.constEnd())
        return *it;
    int x0 = img.width(), y0 = img.height(), x1 = 0, y1 = 0;
    for (int y = 0; y < img.height(); ++y) {
        const auto *row = reinterpret_cast<const QRgb *>(img.constScanLine(y));
        for (int x = 0; x < img.width(); ++x)
            if (qAlpha(row[x]) > 200) {
                x0 = std::min(x0, x), y0 = std::min(y0, y), x1 = std::max(x1, x), y1 = std::max(y1, y);
            }
    }
    const QPointF c = x1 < x0 ? QPointF(0.5, 0.5)
                              : QPointF((x0 + x1) / 2.0 / img.width(), (y0 + y1) / 2.0 / img.height());
    centres.insert(key, c);
    return c;
}

// --- p2-motion: the wind's layers of theme `theme`'s picture `name` (made
// once and kept; upstream's wind::layers), or null when there is none.
const HudPictures::Wind *windFor(const QString &name, const QString &theme) {
    static QHash<QString, HudPictures::Wind> made;
    const QString key = theme + QLatin1Char('/') + name;
    auto it = made.find(key);
    if (it == made.end()) {
        HudPictures::Wind w;
        w.prepare(picture(name, theme), 1280);
        it = made.insert(key, w);
    }
    return it->ready() ? &*it : nullptr;
}
// --- end p2-motion

// Its size through a pop: from nothing past full size, back, settling.
double popScale(double s, double d) {
    if (s <= 0.0)
        return 0.0;
    const double x = std::min(s / d, 1.0);
    if (x >= 1.0)
        return 1.0;
    return 1.0 - std::exp(-6.5 * x) * std::cos(x * 10.5) * std::pow(1.0 - x, 0.3);
}

} // namespace

void pop(QPainter &p, const QRectF &screen, const QJsonObject &look, double t, double fade, const QString &prefix,
         bool scribble) {
    p.save();
    p.setRenderHints(QPainter::Antialiasing | QPainter::SmoothPixmapTransform);
    const double a = fade;
    const QString theme = themeName(look);
    p.fillRect(screen, rgba(rgbOf(look, "backdrop_bottom", {0, 0, 0}), a));
    // The theme's picture, covering the window and creeping closer.
    const QString pic = look.value(QLatin1String("picture")).toString();
    QImage back = picture(scribble ? cel(pic, theme, t) : pic, theme);
    if (back.isNull())
        back = picture(pic, theme);
    if (!back.isNull()) {
        const double ra = screen.width() / std::max(1.0, screen.height());
        const double pa = double(back.width()) / std::max(1, back.height());
        const double zoom = 1.0 / (1.0 + 0.04 * ease(t / kLen));
        double uw = ra > pa ? 1.0 : ra / pa, vh = ra > pa ? pa / ra : 1.0;
        uw *= zoom;
        vh *= zoom;
        const QRectF src((0.5 - uw / 2) * back.width(), (0.5 - vh / 2) * back.height(), uw * back.width(),
                         vh * back.height());
        p.setOpacity(std::clamp(a, 0.0, 1.0));
        // The hedge in the breeze, as behind the app (none in Lite).
        const double wind = Prefs::liteEffects() ? 0.0 : look.value(QLatin1String("wind")).toDouble();
        const HudPictures::Wind *breeze = wind > 0 ? windFor(pic, theme) : nullptr;
        if (breeze) {
            const QImage plain = picture(pic, theme);
            const QRectF from((0.5 - uw / 2) * plain.width(), (0.5 - vh / 2) * plain.height(), uw * plain.width(),
                              vh * plain.height());
            const double k = double(breeze->canopy().width()) / std::max(1, plain.width());
            p.drawImage(screen, breeze->canopy(), QRectF(from.topLeft() * k, from.size() * k));
            breeze->drawTips(p, screen, from, wind, t);
        } else {
            p.drawImage(screen, back, src);
        }
        p.setOpacity(1.0);
        p.fillRect(screen, rgba(rgbOf(look, "backdrop_top", {0, 0, 0}), 0.35 * a));
    }
    QStringList letters;
    for (int i = 1; i <= 24; ++i) {
        const QString n = QStringLiteral("%1-%2.png").arg(prefix).arg(i);
        if (picture(n, theme).isNull())
            break;
        letters << n;
    }
    if (letters.isEmpty()) {
        p.restore();
        return;
    }
    const QImage first = picture(letters.first(), theme);
    const double lw = first.width(), lh = first.height();
    const double share = scribble ? 0.46 : 0.62, tall = scribble ? 0.6 : 0.78;
    const double w = std::min(screen.width() * share, screen.height() * tall * lw / std::max(1.0, lh));
    const QSizeF wsz(w, w * lh / std::max(1.0, lw));
    const QRectF word(screen.center() - QPointF(wsz.width() / 2, wsz.height() / 2), wsz);
    const double start = 0.25, step = 0.12, dur = 0.55;
    const Rgb accent = rgbOf(look, "accent", {255, 255, 255});
    for (int i = 0; i < letters.size(); ++i) {
        const QString &name = letters[i];
        const double s = t - start - step * i;
        const double k = popScale(s, dur);
        if (k <= 0.0)
            continue;
        QImage img = picture(scribble ? cel(name, theme, t) : name, theme);
        if (img.isNull())
            img = picture(name, theme);
        if (img.isNull())
            continue;
        const QPointF c = letterCentre(theme + QLatin1Char('/') + name, picture(name, theme));
        const QPointF pivot(word.left() + c.x() * word.width(), word.top() + c.y() * word.height());
        const QRectF r(pivot + (word.topLeft() - pivot) * k, pivot + (word.bottomRight() - pivot) * k);
        const double alpha = std::clamp(s / 0.08, 0.0, 1.0) * a;
        p.setOpacity(std::clamp(alpha, 0.0, 1.0));
        if (scribble) {
            // The letter "boils": bent a little differently 8 times a second,
            // here band by band (upstream bends it on a 40 x 10 mesh).
            const uint32_t frame = uint32_t(t * 8.0) * 31 + uint32_t(i) * 7;
            auto ph = [frame](uint32_t k) { return h(frame * 97 + k) * kTau; };
            const double a0 = ph(1), a1 = ph(2), a2 = ph(3), a3 = ph(4);
            const double amp = word.width() * 0.0035, aspect = r.width() / std::max(1.0, r.height());
            const int bands = 10;
            for (int j = 0; j < bands; ++j) {
                const double v = (j + 0.5) / bands, x = 0.5 * aspect;
                const double dx = (std::sin(x * 9.0 + a0) + std::sin(v * 7.0 + a1) * 0.7 + std::sin((x + v) * 17.0 + a2) * 0.4) / 2.1;
                const double dy = (std::sin(x * 8.0 + a2) + std::sin(v * 6.0 + a3) * 0.7 + std::sin((x - v) * 15.0 + a0) * 0.4) / 2.1;
                const QRectF src(0, double(j) / bands * img.height(), img.width(), double(img.height()) / bands);
                // A little over its band, so no seam shows between bands.
                const QRectF dst(r.left() + dx * amp, r.top() + double(j) / bands * r.height() + dy * amp - 0.5, r.width(),
                                 r.height() / bands + 1.0);
                p.drawImage(dst, img, src);
            }
            continue;
        }
        p.drawImage(r, img);
        p.setOpacity(1.0);
        // The bubble bursting: specks fly out and fade.
        const double burst = s / 0.35;
        if (burst >= 0.0 && burst < 1.0) {
            const double rad = word.height() * (0.06 + 0.22 * ease(burst));
            p.setPen(Qt::NoPen);
            p.setBrush(rgba(accent, (1.0 - burst) * a));
            for (uint32_t j = 0; j < 6; ++j) {
                const double ang = j / 6.0 * kTau + h(uint32_t(i) * 7 + j) * 0.8;
                const double d = rad * (1.15 + 0.25 * h(uint32_t(i) * 13 + j));
                const double rs = 2.5 * (1.0 - burst);
                p.drawEllipse(pivot + QPointF(std::cos(ang), std::sin(ang)) * d, rs, rs);
            }
        }
    }
    p.setOpacity(1.0);
    if (!scribble) {
        // Once the word is whole, a shine sweeps across it.
        const double whole = start + step * (letters.size() - 1.0) + dur;
        const double k = (t - whole + 0.1) / 0.9;
        if (k >= 0.0 && k < 1.0) {
            static QHash<QString, QImage> whites;
            const QString key = theme + QLatin1Char('/') + letters.first();
            if (!whites.contains(key)) {
                // The letters together (their shapes) at half size.
                QImage out;
                for (const QString &n : letters) {
                    const QImage l = picture(n, theme);
                    const QImage half = l.scaled(std::max(1, l.width() / 2), std::max(1, l.height() / 2), Qt::IgnoreAspectRatio,
                                                 Qt::SmoothTransformation)
                                            .convertToFormat(QImage::Format_ARGB32);
                    if (out.isNull()) {
                        out = QImage(half.size(), QImage::Format_ARGB32);
                        out.fill(0);
                    }
                    if (out.size() != half.size())
                        continue;
                    for (int y = 0; y < out.height(); ++y) {
                        auto *d = reinterpret_cast<QRgb *>(out.scanLine(y));
                        const auto *sr = reinterpret_cast<const QRgb *>(half.constScanLine(y));
                        for (int x = 0; x < out.width(); ++x)
                            d[x] = qRgba(255, 255, 255, std::max(qAlpha(d[x]), qAlpha(sr[x])));
                    }
                }
                whites.insert(key, out);
            }
            const QImage white = whites.value(key);
            if (!white.isNull()) {
                // A soft, slanted band of light: only the letters catch it.
                const double pos = -0.4 + k * 1.8;
                QImage shine(white.size(), QImage::Format_ARGB32_Premultiplied);
                for (int y = 0; y < white.height(); ++y) {
                    const auto *sr = reinterpret_cast<const QRgb *>(white.constScanLine(y));
                    auto *d = reinterpret_cast<QRgb *>(shine.scanLine(y));
                    const double v = (y + 0.5) / white.height();
                    for (int x = 0; x < white.width(); ++x) {
                        const double u = (x + 0.5) / white.width();
                        const double dd = (u + (1.0 - v) * 0.35 - 0.175 - pos) / 0.09;
                        const double glow = std::exp(-dd * dd) * 0.38 * a;
                        const int al = std::clamp(int(glow * qAlpha(sr[x])), 0, 255);
                        d[x] = qRgba(al, al, al, al);
                    }
                }
                p.drawImage(word, shine);
            }
        }
    }
    p.restore();
}

} // namespace Splash
