// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.
#include "chrome/HudPictures.h"

#include <QFile>
#include <QHash>
#include <QJsonObject>
#include <QPainter>

#include <algorithm>
#include <cmath>
#include <vector>

#include "Theme.h"
#include "af2_bridge_cxx/lib.h" // theme_file_bytes

namespace HudPictures {
namespace {

// A plain file name ending in one of the picture extensions.
bool plainFile(const QString &name) {
    if (name.isEmpty() || name.contains(QLatin1Char('/')) || name.contains(QLatin1Char('\\')) ||
        name.contains(QLatin1Char(':')) || name.startsWith(QLatin1Char('.')))
        return false;
    const QString l = name.toLower();
    for (const char *e : {".png", ".jpg", ".jpeg", ".webp"})
        if (l.endsWith(QLatin1String(e)))
            return true;
    return false;
}

QImage load(const QString &name) {
    for (const char *ext : {".jpg", ".png"}) {
        const QString res = QStringLiteral(":/af2/themes/") + name + QLatin1String(ext);
        if (QFile::exists(res))
            return QImage(res);
    }
    // A theme file's own: carried in its assets, or beside it.
    const QString file = plainFile(name) ? name : name + QStringLiteral(".png");
    if (!plainFile(file))
        return {};
    const QJsonObject assets = Theme::instance()->look().value(QLatin1String("assets")).toObject();
    if (assets.contains(file)) {
        QString text = assets.value(file).toString();
        const qsizetype at = text.indexOf(QLatin1String(";base64,"));
        if (at >= 0)
            text = text.mid(at + 8);
        QImage img;
        img.loadFromData(QByteArray::fromBase64(text.trimmed().toLatin1()));
        if (!img.isNull())
            return img;
    }
    // The theme file's assets as the core reads them (theme_json doesn't
    // carry them), then the file beside it.
    const QByteArray data = Theme::dataDir().toUtf8(), th = Theme::instance()->current().toUtf8(),
                     nb = file.toUtf8();
    const rust::Vec<uint8_t> b = af2::theme_file_bytes(rust::Str(data.constData(), size_t(data.size())),
                                                       rust::Str(th.constData(), size_t(th.size())),
                                                       rust::Str(nb.constData(), size_t(nb.size())));
    QImage img;
    if (!b.empty() && img.loadFromData(b.data(), int(b.size())))
        return img;
    return QImage(Theme::dataDir() + QStringLiteral("/themes/") + file);
}

double h(quint32 i) {
    quint32 x = i * 0x9E3779B9u ^ 0x85EBCA6Bu;
    x ^= x >> 15;
    x *= 0x2C1B3C6Du;
    x ^= x >> 12;
    return double(x & 0xFFFF) / 65535.0;
}

} // namespace

QImage picture(const QString &name) {
    static QHash<QString, QImage> cache;
    if (name.isEmpty())
        return {};
    // Keyed by theme too: theme files can share picture names.
    const QString key = Theme::instance()->current() + QLatin1Char('\n') + name;
    auto it = cache.find(key);
    if (it == cache.end())
        it = cache.insert(key, load(name).convertToFormat(QImage::Format_ARGB32_Premultiplied));
    return *it;
}

double valueNoise(double x, double y, quint32 seed) {
    const double x0 = std::floor(x), y0 = std::floor(y);
    auto s = [](double t) { return t * t * (3 - 2 * t); };
    const double sx = s(x - x0), sy = s(y - y0);
    auto g = [seed](int i, int j) {
        const quint32 k = quint32(i) * 0x8DA6B343u ^ quint32(j) * 0xD8163841u ^ seed * 0xCB1AB31Fu;
        return h(k) * 2 - 1;
    };
    const int i = int(x0), j = int(y0);
    const double a = g(i, j) + (g(i + 1, j) - g(i, j)) * sx;
    const double b = g(i, j + 1) + (g(i + 1, j + 1) - g(i, j + 1)) * sx;
    return a + (b - a) * sy;
}

namespace {
// A box blur of `src` (w x h, 3 floats a pixel) with radius `r`, both ways,
// twice (close to a Gaussian).
std::vector<float> blur(const std::vector<float> &src, int w, int h, int r) {
    std::vector<float> a = src, b(a.size());
    const float n = float(2 * r + 1);
    for (int pass = 0; pass < 2; ++pass) {
        for (int y = 0; y < h; ++y)
            for (int c = 0; c < 3; ++c) {
                auto at = [&](int x) { return a[size_t((y * w + std::clamp(x, 0, w - 1)) * 3 + c)]; };
                float s = 0;
                for (int k = -r; k <= r; ++k)
                    s += at(k);
                for (int x = 0; x < w; ++x) {
                    b[size_t((y * w + x) * 3 + c)] = s / n;
                    s += at(x + r + 1) - at(x - r);
                }
            }
        for (int x = 0; x < w; ++x)
            for (int c = 0; c < 3; ++c) {
                auto at = [&](int y) { return b[size_t((std::clamp(y, 0, h - 1) * w + x) * 3 + c)]; };
                float s = 0;
                for (int k = -r; k <= r; ++k)
                    s += at(k);
                for (int y = 0; y < h; ++y) {
                    a[size_t((y * w + x) * 3 + c)] = s / n;
                    s += at(y + r + 1) - at(y - r);
                }
            }
    }
    return a;
}
} // namespace

void Wind::clear() {
    m_canopy = m_tips = {};
}

void Wind::prepare(const QImage &source, int width) {
    clear();
    if (source.isNull())
        return;
    const QImage img = (source.width() > width ? source.scaledToWidth(width, Qt::SmoothTransformation) : source)
                           .convertToFormat(QImage::Format_RGB32);
    m_scale = double(img.width()) / source.width();
    const int w = img.width(), hgt = img.height();
    std::vector<float> px(size_t(w * hgt * 3));
    for (int y = 0; y < hgt; ++y) {
        const auto *line = reinterpret_cast<const QRgb *>(img.constScanLine(y));
        for (int x = 0; x < w; ++x) {
            const size_t i = size_t((y * w + x) * 3);
            px[i] = float(qRed(line[x])) / 255.f;
            px[i + 1] = float(qGreen(line[x])) / 255.f;
            px[i + 2] = float(qBlue(line[x])) / 255.f;
        }
    }
    // Sprig-sized detail: what stands out from its surroundings a few
    // pixels across.
    const std::vector<float> soft = blur(px, w, hgt, std::max(2, w / 320));
    m_canopy = QImage(w, hgt, QImage::Format_ARGB32_Premultiplied);
    m_tips = QImage(w, hgt, QImage::Format_ARGB32_Premultiplied);
    auto to8 = [](float v) { return int(std::clamp(v, 0.f, 1.f) * 255); };
    for (int y = 0; y < hgt; ++y) {
        auto *cl = reinterpret_cast<QRgb *>(m_canopy.scanLine(y));
        auto *tl = reinterpret_cast<QRgb *>(m_tips.scanLine(y));
        for (int x = 0; x < w; ++x) {
            const size_t i = size_t((y * w + x) * 3);
            const float *c = &px[i], *s = &soft[i];
            const float l = 0.3f * c[0] + 0.59f * c[1] + 0.11f * c[2];
            const float ls = 0.3f * s[0] + 0.59f * s[1] + 0.11f * s[2];
            // Brighter than around it: a tip catching the light.
            float k = std::clamp((l - ls - 0.01f) / 0.07f, 0.f, 1.f);
            k = k * k * (3 - 2 * k);
            cl[x] = qRgb(to8(c[0] + (s[0] - c[0]) * k), to8(c[1] + (s[1] - c[1]) * k), to8(c[2] + (s[2] - c[2]) * k));
            tl[x] = qRgba(to8(c[0] * k), to8(c[1] * k), to8(c[2] * k), to8(k));
        }
    }
}

void Wind::drawTips(QPainter &p, const QRectF &target, const QRectF &source, double wind, double t) const {
    if (m_tips.isNull() || target.isEmpty())
        return;
    t = std::fmod(t, 10000.0);
    wind = std::clamp(wind, 0.0, 2.0);
    // Gusts: the breeze rises and falls over a few seconds.
    const double gust = 0.6 + 0.4 * valueNoise(t * 0.25, 3.7, 901);
    const double aspect = target.width() / std::max(1.0, target.height());
    // Movement in picture terms: a few pixels at most.
    const double amp = 0.005 * wind * gust;
    const double f = 55.0 / std::max(0.1, aspect);
    // Patches of tips, each moving its own way (upstream moves a fine mesh's
    // corners; here, small tiles).
    const int nx = 64, ny = std::clamp(int(64 / aspect), 24, 80);
    const QRectF src(source.x() * m_scale, source.y() * m_scale, source.width() * m_scale, source.height() * m_scale);
    const double tw = target.width() / nx, th = target.height() / ny;
    const double sw = src.width() / nx, sh = src.height() / ny;
    p.save();
    p.setRenderHint(QPainter::SmoothPixmapTransform);
    for (int j = 0; j < ny; ++j) {
        for (int i = 0; i < nx; ++i) {
            const double u = (i + 0.5) / nx, v = (j + 0.5) / ny;
            const double x = u * aspect * f, y = v * f;
            // A steady jostle, and a quicker flick on top.
            const double du = 0.55 * valueNoise(x + t * 1.9, y - t * 0.6, 911) +
                              0.25 * valueNoise(x * 0.9 - t * 1.6, y * 0.9 + t * 1.3, 912) +
                              0.35 * valueNoise(x * 1.3 + t * 4.2, y * 1.3, 918);
            const double dv = 0.55 * valueNoise(x - t * 1.8, y + t * 0.7, 914) +
                              0.25 * valueNoise(x * 0.9 + t * 1.5, y * 0.9 - t * 1.2, 915) +
                              0.35 * valueNoise(x * 1.3, y * 1.3 - t * 4.0, 919);
            // The tips turn in and out of the light, more so in a gust.
            const double glint =
                std::clamp(0.8 + 0.7 * wind * gust * valueNoise(x * 1.1 + t * 2.6, y * 1.1 - t * 2.0, 917), 0.15, 1.6);
            const QRectF s(src.left() + i * sw + du * amp * src.width(), src.top() + j * sh + dv * amp * aspect * src.height(),
                           sw, sh);
            p.setOpacity(std::min(1.0, glint));
            p.drawImage(QRectF(target.left() + i * tw, target.top() + j * th, tw + 0.5, th + 0.5), m_tips, s);
        }
    }
    p.restore();
}

} // namespace HudPictures
