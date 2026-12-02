// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.
#include "chrome/HudCaustics.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <vector>

namespace {

// Points per cell of the two patterns (aqua, gold).
constexpr double kScale[2] = {85.0, 62.0};
// How far each pattern drifts, in cells per unit of animation time.
constexpr double kDrift[2][2] = {{0.46, 0.18}, {-0.30, -0.40}};
// How fast each pattern's points sway, and where they start.
constexpr double kSway[2][2] = {{0.6, 0.0}, {0.75, 3.0}};
constexpr uint32_t kSeed[2] = {1, 2};
// The patterns repeat every this many cells.
constexpr int kPeriod = 32;
// The highlight where both nets cross: near-white aqua.
constexpr std::array<float, 3> kHighlight = {214 / 255.f, 250 / 255.f, 244 / 255.f};

using V3 = std::array<float, 3>;

std::array<float, 2> hash2(int cx, int cy, uint32_t seed) {
    uint32_t h = uint32_t(cx) * 1597334673u ^ uint32_t(cy) * 3812015801u ^ seed * 2654435761u;
    h ^= h >> 16;
    h *= 2246822519u;
    h ^= h >> 13;
    h *= 3266489917u;
    h ^= h >> 16;
    uint32_t g = h * 747796405u + 2891336453u;
    g ^= g >> 16;
    return {float(h & 0xffff) / 65535.f, float((g >> 8) & 0xffff) / 65535.f};
}

// One cellular pattern at one moment, repeating every kPeriod cells.
struct Layer {
    std::array<std::array<float, 2>, kPeriod * kPeriod> pts;
    Layer(uint32_t seed, float phase) {
        const float tau = float(2 * M_PI);
        for (int cy = 0; cy < kPeriod; ++cy)
            for (int cx = 0; cx < kPeriod; ++cx) {
                const auto h = hash2(cx, cy, seed);
                pts[size_t(cy * kPeriod + cx)] = {0.5f + 0.38f * std::sin(phase + tau * h[0]),
                                                  0.5f + 0.38f * std::sin(phase * 0.8f + tau * h[1])};
            }
    }
    // (F2 - F1, F3 - F1) at (x, y) in cells.
    std::array<float, 2> edges(float x, float y) const {
        const float fx0 = std::floor(x), fy0 = std::floor(y);
        const float fx = x - fx0, fy = y - fy0;
        const int ix = int(fx0), iy = int(fy0);
        float d1 = 8, d2 = 8, d3 = 8;
        for (int j = -1; j <= 1; ++j) {
            const int cy = ((iy + j) % kPeriod + kPeriod) % kPeriod;
            for (int i = -1; i <= 1; ++i) {
                const int cx = ((ix + i) % kPeriod + kPeriod) % kPeriod;
                const auto &o = pts[size_t(cy * kPeriod + cx)];
                const float rx = float(i) + o[0] - fx, ry = float(j) + o[1] - fy;
                const float d = rx * rx + ry * ry;
                if (d < d1) {
                    d3 = d2;
                    d2 = d1;
                    d1 = d;
                } else if (d < d2) {
                    d3 = d2;
                    d2 = d;
                } else if (d < d3) {
                    d3 = d;
                }
            }
        }
        const float s1 = std::sqrt(d1);
        return {std::sqrt(d2) - s1, std::sqrt(d3) - s1};
    }
};

float smoothstep(float a, float b, float x) {
    const float t = std::clamp((x - a) / (b - a), 0.f, 1.f);
    return t * t * (3 - 2 * t);
}
float lineK(float e, float fw) { return 1 - smoothstep(0.5f * fw, 1.5f * fw, e) + 0.25f / (1 + e * e * 250); }
float junction(float e3) { return 1 / (1 + e3 * e3 * 110); }
float energy(float la, float lb, float ja, float jb) {
    const float cross = smoothstep(0.15f, 0.55f, la * lb);
    return 0.42f * la + 0.38f * lb + 0.7f * (ja + jb) + 0.7f * cross;
}
float masked(float e) {
    const float m = std::max(0.f, e - 0.6f) * 1.8f;
    return std::floor(m * 4 + 0.5f) / 4;
}
V3 mix3(V3 x, V3 y, float t) { return {x[0] + (y[0] - x[0]) * t, x[1] + (y[1] - x[1]) * t, x[2] + (y[2] - x[2]) * t}; }
V3 scale(V3 v, float k) { return {v[0] * k, v[1] * k, v[2] * k}; }

V3 ramp(float e, V3 a, V3 b) {
    const V3 deep = {a[0] * 0.35f * 0.55f, a[1] * 0.55f * 0.55f, a[2] * 0.55f};
    const V3 mid = scale(a, 0.8f);
    const V3 warm = mix3(b, kHighlight, 0.4f);
    const V3 hot = scale(mix3(kHighlight, {1, 1, 1}, 0.5f), 1.15f);
    if (e < 0.35f)
        return scale(deep, std::max(0.f, e / 0.35f));
    if (e < 0.75f)
        return mix3(deep, mid, (e - 0.35f) / 0.4f);
    if (e < 1.2f)
        return mix3(mid, warm, (e - 0.75f) / 0.45f);
    return mix3(warm, hot, std::min(1.f, (e - 1.2f) / 0.8f));
}

V3 rgbf(const QColor &c) { return {float(c.redF()), float(c.greenF()), float(c.blueF())}; }

} // namespace

void HudCaustics::rows(const Job &job, int from, int to, QImage &out) {
    const float t = float(job.t);
    const Layer layers[2] = {Layer(kSeed[0], t * float(kSway[0][0]) + float(kSway[0][1])),
                             Layer(kSeed[1], t * float(kSway[1][0]) + float(kSway[1][1]))};
    const float n = float(kPeriod);
    auto wrap = [n](float v) { return std::fmod(std::fmod(v, n) + n, n); };
    const float off[2][2] = {{wrap(float(kDrift[0][0]) * t), wrap(float(kDrift[0][1]) * t)},
                             {wrap(float(kDrift[1][0]) * t + 17), wrap(float(kDrift[1][1]) * t + 5)}};
    const float stepX = float(job.stepX), stepY = float(job.stepY);
    const float pix = std::max(stepX, stepY);
    const float fw[2] = {2.8f * pix / float(kScale[0]), 2.8f * pix / float(kScale[1])};
    const float cover = std::clamp(1.1f / pix, 0.1f, 1.f);
    const int w = job.size.width();
    std::vector<float> warpY(static_cast<size_t>(w));
    for (int x = 0; x < w; ++x)
        warpY[size_t(x)] = 6 * std::cos(((float(x) + 0.5f) * stepX) * 0.026f - t * 0.7f);
    const V3 ca = rgbf(job.a), cb = rgbf(job.b);
    const float strength = float(job.strength);
    for (int y = from; y < to; ++y) {
        auto *line = reinterpret_cast<QRgb *>(out.scanLine(y));
        const float qy = (float(y) + 0.5f) * stepY;
        const float wx = 6 * std::sin(qy * 0.032f + t * 0.9f);
        for (int x = 0; x < w; ++x) {
            const float px = (float(x) + 0.5f) * stepX + wx, py = qy + warpY[size_t(x)];
            const auto ea = layers[0].edges(px / float(kScale[0]) + off[0][0], py / float(kScale[0]) + off[0][1]);
            const auto eb = layers[1].edges(px / float(kScale[1]) + off[1][0], py / float(kScale[1]) + off[1][1]);
            const float e = masked(energy(lineK(ea[0], fw[0]), lineK(eb[0], fw[1]), junction(ea[1]), junction(eb[1])));
            const float k = std::min(1.f, cover * (1 + 2 * smoothstep(0.75f, 1.6f, e)));
            const V3 c = ramp(e, ca, cb);
            auto to8 = [&](float v) { return int(std::min(1.f, v * k * strength) * 255); };
            const int r = to8(c[0]), g = to8(c[1]), b = to8(c[2]);
            // Premultiplied, opaque as much as its brightest channel: added
            // (CompositionMode_Plus), it lights what is beneath.
            line[x] = qRgba(r, g, b, std::max({r, g, b}));
        }
    }
}

QImage HudCaustics::render(const Job &job) {
    QImage out(job.size, QImage::Format_ARGB32_Premultiplied);
    rows(job, 0, job.size.height(), out);
    return out;
}

void HudCaustics::clear() {
    m_image = {};
    m_pending = {};
    m_hasShown = m_busy = false;
    m_row = 0;
}

bool HudCaustics::advance(QSizeF area, double t, double strength, const QColor &a, const QColor &b, bool pixel,
                          int budget) {
    if (strength <= 0 || area.width() < 1 || area.height() < 1)
        return false;
    // Chunky pixels always: finer than the pixel themes' own.
    const double s = pixel ? 4.0 : 3.0;
    Job want;
    want.size = QSize(std::max(1, int(std::ceil(area.width() / s))), std::max(1, int(std::ceil(area.height() / s))));
    want.stepX = area.width() / want.size.width();
    want.stepY = area.height() / want.size.height();
    want.t = t;
    want.strength = strength;
    want.a = a;
    want.b = b;
    const bool busy = m_busy && m_job.size == want.size;
    if (!busy && !(m_hasShown && m_shown == want)) {
        m_job = want;
        m_busy = true;
        m_row = 0;
        m_pending = QImage(want.size, QImage::Format_ARGB32_Premultiplied);
    }
    if (!m_busy)
        return false;
    const int end = std::min(m_job.size.height(), m_row + std::max(1, budget / std::max(1, m_job.size.width())));
    rows(m_job, m_row, end, m_pending);
    m_row = end;
    if (end < m_job.size.height())
        return false;
    m_image = m_pending;
    m_shown = m_job;
    m_hasShown = true;
    m_busy = false;
    m_row = 0;
    return true;
}
