// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.
// Adapted from AudiForm 2's app/src/guide.rs (draw_scene and the pictures
// under it), © The Audiform2 contributors, GPL-3.0-or-later.
#include "GuideScenes.h"

#include <QApplication>
#include <QCoreApplication>
#include <QFontMetricsF>
#include <QHash>
#include <QJsonArray>
#include <QPainter>
#include <QPainterPath>
#include <QPalette>
#include <QPolygonF>
#include <QtMath>

#include <algorithm>
#include <array>
#include <cmath>
#include <optional>
#include <tuple>

#include "Theme.h"

namespace GuideScenes {
namespace {

QString T(const char *s) { return QCoreApplication::translate("GuideDialog", s); }

QColor ca(const QColor &c, int a) {
    QColor o = c;
    o.setAlpha(std::clamp(a, 0, 255));
    return o;
}

double lum(const QColor &c) {
    auto ch = [](double v) { return v <= 0.03928 ? v / 12.92 : std::pow((v + 0.055) / 1.055, 2.4); };
    return 0.2126 * ch(c.redF()) + 0.7152 * ch(c.greenF()) + 0.0722 * ch(c.blueF());
}

double contrast(const QColor &a, const QColor &b) {
    double x = lum(a), y = lum(b);
    if (x < y)
        std::swap(x, y);
    return (x + 0.05) / (y + 0.05);
}

QColor lerp(const QColor &a, const QColor &b, double t) {
    t = std::clamp(t, 0.0, 1.0);
    auto m = [t](int x, int y) { return static_cast<int>(std::round(x + (y - x) * t)); };
    return QColor(m(a.red(), b.red()), m(a.green(), b.green()), m(a.blue(), b.blue()));
}

// theme.rs's readable: the first pick that reads on every ground, else the
// best taken toward white or black until it does.
QColor readable(const QList<QColor> &grounds, const QList<QColor> &picks, double min) {
    auto worst = [&](const QColor &p) {
        double w = 1e9;
        for (const QColor &g : grounds)
            w = std::min(w, contrast(p, g));
        return w;
    };
    QColor best = picks.isEmpty() ? QColor(0, 0, 0) : picks.first();
    double bw = -1;
    for (const QColor &p : picks) {
        const double w = worst(p);
        if (w >= min)
            return p;
        if (w > bw) {
            bw = w;
            best = p;
        }
    }
    const QColor away = worst(Qt::white) >= worst(Qt::black) ? QColor(Qt::white) : QColor(Qt::black);
    QColor out = best;
    for (int k = 1; k <= 10; ++k) {
        out = lerp(best, away, k / 10.0);
        if (worst(out) >= min)
            break;
    }
    return out;
}

// A smooth 0..1..0 swing with period `secs`.
double swing(double t, double secs) { return 0.5 - 0.5 * std::cos(t / secs * 2 * M_PI); }
// 0..1 through each `secs`.
double phase(double t, double secs) {
    const double x = t / secs;
    return x - std::floor(x);
}

enum class HA { Left, Center, Right };
enum class VA { Top, Center, Bottom };

QFont font(double size) {
    QFont f = QApplication::font();
    f.setPixelSize(std::max(1, static_cast<int>(std::round(size))));
    return f;
}

void label(QPainter &p, QPointF at, HA h, VA v, const QString &text, double size, const QColor &col) {
    const QFont f = font(size);
    const QFontMetricsF fm(f);
    const double w = fm.horizontalAdvance(text), ht = fm.height();
    double x = at.x(), y = at.y();
    if (h == HA::Center)
        x -= w / 2;
    else if (h == HA::Right)
        x -= w;
    if (v == VA::Center)
        y -= ht / 2;
    else if (v == VA::Bottom)
        y -= ht;
    p.setFont(f);
    p.setPen(col);
    p.drawText(QPointF(x, y + fm.ascent()), text);
}

void fill(QPainter &p, const QRectF &r, double round, const QColor &col) {
    p.setPen(Qt::NoPen);
    p.setBrush(col);
    if (round > 0)
        p.drawRoundedRect(r, round, round);
    else
        p.drawRect(r);
}

void stroke(QPainter &p, const QRectF &r, double round, double w, const QColor &col) {
    p.setPen(QPen(col, w));
    p.setBrush(Qt::NoBrush);
    p.drawRoundedRect(r, round, round);
}

void line(QPainter &p, QPointF a, QPointF b, double w, const QColor &col) {
    p.setPen(QPen(col, w, Qt::SolidLine, Qt::FlatCap));
    p.drawLine(a, b);
}

void polyline(QPainter &p, const QPolygonF &pts, double w, const QColor &col) {
    p.setPen(QPen(col, w, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    p.setBrush(Qt::NoBrush);
    p.drawPolyline(pts);
}

void circle(QPainter &p, QPointF c, double r, const QColor &col) {
    p.setPen(Qt::NoPen);
    p.setBrush(col);
    p.drawEllipse(c, r, r);
}

void ring(QPainter &p, QPointF c, double r, double w, const QColor &col) {
    p.setPen(QPen(col, w));
    p.setBrush(Qt::NoBrush);
    p.drawEllipse(c, r, r);
}

QRectF centered(QPointF c, double w, double h) { return {c.x() - w / 2, c.y() - h / 2, w, h}; }

QColor trackColor(const Colors &th, int k, const QColor &fallback) {
    return k < th.trackColors.size() ? th.trackColors[k] : fallback;
}

// A made-up but musical-looking wave: its height at 0..1 across.
double waveAt(double x, double seed) {
    const double a = std::sin(x * 37.0 + seed) * 0.5 + std::sin(x * 91.0 + seed * 2.0) * 0.3;
    const double env = 0.35 + 0.65 * (std::sin(x * 5.0 + seed) * 0.5 + 0.5);
    return std::min(std::abs(a * env), 1.0);
}

void drawWave(QPainter &p, const QRectF &r, const QColor &col, double seed) {
    const int n = static_cast<int>(std::max(r.width() / 2.0, 2.0));
    for (int k = 0; k < n; ++k) {
        const double f = double(k) / n;
        const double x = r.left() + f * r.width();
        const double h = waveAt(f, seed) * r.height() * 0.48;
        line(p, {x, r.center().y() - h}, {x, r.center().y() + h}, 1.5, col);
    }
}

// A clip: a coloured block with a title bar and its wave.
void drawClip(QPainter &p, const QRectF &r, const QColor &col, const QString &name, const Colors &th, double seed) {
    fill(p, r, 3, ca(col, 70));
    const QRectF bar(r.topLeft(), QSizeF(r.width(), 13));
    fill(p, bar, 3, ca(col, 170));
    label(p, {bar.left() + 4, bar.center().y()}, HA::Left, VA::Center, name, 9.5, th.background);
    drawWave(p, QRectF(QPointF(r.left() + 2, bar.bottom() + 2), QPointF(r.right() - 2, r.bottom() - 2)), col, seed);
    stroke(p, r, 3, 1, ca(col, 220));
}

// The mouse pointer at `at`.
void pointer(QPainter &p, QPointF at, const Colors &th) {
    const QPolygonF pts{at,
                        at + QPointF(0, 16),
                        at + QPointF(4.5, 12),
                        at + QPointF(8, 18.5),
                        at + QPointF(10.5, 17),
                        at + QPointF(7, 11),
                        at + QPointF(12, 11)};
    p.setPen(Qt::NoPen);
    p.setBrush(th.text);
    p.drawPolygon(QPolygonF{pts[0], pts[1], pts[6]});
    p.setPen(QPen(th.background, 1.2));
    p.setBrush(Qt::NoBrush);
    p.drawPolygon(pts);
}

// track_views.rs's key_letter: the letter, a little bolder for one capital.
void keyLetter(QPainter &p, const QRectF &r, const QString &l, const QColor &ink) {
    const bool one = l.size() == 1;
    const double size = one ? std::clamp(r.height() * 0.7, 9.0, 14.0) : 10.0;
    const QPointF at = r.center() + QPointF(0, 0.5);
    label(p, at, HA::Center, VA::Center, l, size, ink);
    if (one && l.at(0).isUpper())
        label(p, at + QPointF(0.45, 0), HA::Center, VA::Center, l, size, ink);
}

// A letter key as a track header draws it.
void key(QPainter &p, const QRectF &r, const QString &l, bool on, const QColor &col, const Colors &th) {
    fill(p, r, 3, on ? col : ca(th.background, 160));
    stroke(p, r, 3, 1, ca(th.textDim, 160));
    keyLetter(p, r, l, on ? th.background : th.text);
}

// A small dial at `ctr` turned to `f` (0..1).
void knob(QPainter &p, QPointF ctr, double rad, double f, const Colors &th) {
    const double a0 = M_PI * 0.75, sweep = M_PI * 1.5;
    circle(p, ctr, rad, th.panelRaised);
    QPolygonF pts;
    for (int k = 0; k <= 24; ++k) {
        const double a = a0 + sweep * f * k / 24.0;
        pts << ctr + QPointF(std::cos(a), std::sin(a)) * (rad + 2);
    }
    polyline(p, pts, 2, th.accent);
    const double a = a0 + sweep * f;
    line(p, ctr, ctr + QPointF(std::cos(a), std::sin(a)) * rad, 2, th.text);
}

void welcome(QPainter &p, const QRectF &r, const Colors &th, double t) {
    const bool lit = phase(t, 6.0) < 0.5;
    const double half = (r.width() - 20) / 2;
    const QString names[2] = {T("Waveform"), T("Multitrack")};
    for (int k = 0; k < 2; ++k) {
        const QRectF card(r.left() + k * (half + 20), r.top(), half, r.height());
        const bool on = (k == 0) == lit;
        fill(p, card, 6, ca(th.panelRaised, on ? 255 : 150));
        stroke(p, card, 6, on ? 2 : 1, on ? th.accent : ca(th.border, 200));
        label(p, {card.center().x(), card.top() + 16}, HA::Center, VA::Center, names[k], 15, th.text);
        const QRectF body(card.topLeft() + QPointF(14, 34), card.bottomRight() - QPointF(14, 12));
        if (k == 0) {
            drawWave(p, body, th.wavePeak, 1.0);
        } else {
            const double laneH = body.height() / 3;
            const double x0s[3] = {0.0, 0.3, 0.12}, ws[3] = {0.5, 0.55, 0.7};
            for (int j = 0; j < 3; ++j) {
                const double y = body.top() + j * laneH;
                drawClip(p, QRectF(body.left() + x0s[j] * body.width(), y + 2, ws[j] * body.width(), laneH - 4),
                         trackColor(th, j, th.accent), QString(), th, j * 2.0);
            }
        }
    }
}

void waveform(QPainter &p, const QRectF &r, const Colors &th, double t) {
    const QRectF lane(r.topLeft() + QPointF(0, 6), r.bottomRight() - QPointF(0, 6));
    drawWave(p, lane, th.wavePeak, 3.0);
    // A selection dragged out, then played through.
    const double f = phase(t, 5.0);
    const double a = 0.3, b = a + 0.4 * std::min(f / 0.4, 1.0);
    const QRectF sel(QPointF(lane.left() + a * lane.width(), lane.top()),
                     QPointF(lane.left() + b * lane.width(), lane.bottom()));
    fill(p, sel, 0, ca(th.selection, std::max(th.selectionAlpha, 60)));
    if (f < 0.4) {
        pointer(p, {sel.right(), lane.center().y() + 20}, th);
    } else {
        const double x = sel.left() + sel.width() * ((f - 0.4) / 0.6);
        line(p, {x, lane.top()}, {x, lane.bottom()}, 2, th.playhead);
    }
}

void multitrack(QPainter &p, const QRectF &r, const Colors &th, double t) {
    const double headW = 90, laneH = r.height() / 3;
    const QString names[3] = {T("Vocals"), T("Guitar"), T("Drums")};
    const double drag = swing(t, 4.0);
    for (int j = 0; j < 3; ++j) {
        const double y = r.top() + j * laneH;
        const QRectF head(r.left(), y + 2, headW - 6, laneH - 4);
        fill(p, head, 3, th.panelRaised);
        const QColor col = trackColor(th, j, th.accent);
        fill(p, QRectF(head.topLeft(), QSizeF(4, head.height())), 0, col);
        label(p, {head.left() + 10, head.center().y()}, HA::Left, VA::Center, names[j], 11, th.text);
        const double lanesW = r.width() - headW;
        double x0 = 0, w = 0.85;
        if (j == 0) {
            x0 = 0.05 + 0.3 * drag;
            w = 0.4;
        } else if (j == 1) {
            x0 = 0.25;
            w = 0.5;
        }
        const QRectF clip(r.left() + headW + x0 * lanesW, y + 3, w * lanesW, laneH - 6);
        drawClip(p, clip, col, names[j], th, j * 1.7);
        if (j == 0)
            pointer(p, clip.center(), th);
    }
}

void trackKeys(QPainter &p, const QRectF &r, const Colors &th, double t) {
    const QRectF head = centered(r.center(), 300, 120);
    fill(p, head, 4, th.panelRaised);
    fill(p, QRectF(head.topLeft(), QSizeF(5, head.height())), 0, th.accent);
    label(p, head.topLeft() + QPointF(16, 18), HA::Left, VA::Center, T("Vocals"), 14, th.text);
    // M, S, R light in turn, each named below.
    const int step = static_cast<int>(phase(t, 6.0) * 3);
    const std::array<std::tuple<QString, QString, QColor>, 3> keys{
        {{QStringLiteral("M"), T("Mute"), th.muteKey}, {QStringLiteral("S"), T("Solo"), th.soloKey}, {QStringLiteral("R"), T("Record"), th.armKey}}};
    for (int k = 0; k < 3; ++k) {
        const auto &[l, name, col] = keys[k];
        const QRectF kr(head.right() - 96 + k * 30, head.top() + 8, 24, 22);
        const bool on = step == k;
        key(p, kr, l, on, col, th);
        if (on)
            label(p, {kr.center().x(), kr.bottom() + 12}, HA::Center, VA::Center, name, 11, col);
    }
    // Volume and pan dials turning.
    const double y = head.top() + 70;
    knob(p, {head.left() + 34, y}, 11, 0.3 + 0.4 * swing(t, 5.0), th);
    label(p, {head.left() + 52, y}, HA::Left, VA::Center, T("Volume"), 11, th.textDim);
    knob(p, {head.left() + 150, y}, 11, 0.5 + 0.35 * (swing(t, 3.5) - 0.5), th);
    label(p, {head.left() + 168, y}, HA::Left, VA::Center, T("Pan"), 11, th.textDim);
    // The input row.
    const QRectF input(head.left() + 16, head.bottom() - 26, head.width() - 32, 18);
    stroke(p, input, 3, 1, ca(th.textDim, 150));
    label(p, {input.left() + 6, input.center().y()}, HA::Left, VA::Center, T("In: Microphone"), 10, th.text);
}

void headers(QPainter &p, const QRectF &r, const Colors &th, double t) {
    // A header narrowing and widening: the name gives way first.
    const double f = swing(t, 6.0);
    const double w = 140 + 220 * f;
    const QRectF head(r.left() + 10, r.center().y() - 34, w, 68);
    fill(p, head, 4, th.panelRaised);
    fill(p, QRectF(head.topLeft(), QSizeF(5, head.height())), 0, th.accent);
    const double keysW = 3 * 22.0;
    const double nameW = std::max(w - keysW - 24, 10.0);
    const QString full = T("Lead Vocal, second verse");
    const QFontMetricsF fm(font(12));
    QString shown = full;
    if (fm.horizontalAdvance(full) > nameW) {
        qsizetype n = full.size();
        while (n > 1 && fm.horizontalAdvance(full.left(n) + QChar(0x2026)) > nameW)
            --n;
        shown = full.left(n) + QChar(0x2026);
    }
    label(p, head.topLeft() + QPointF(12, 16), HA::Left, VA::Center, shown, 12, th.text);
    const std::array<std::pair<QString, QColor>, 3> keys{
        {{QStringLiteral("M"), th.muteKey}, {QStringLiteral("S"), th.soloKey}, {QStringLiteral("R"), th.armKey}}};
    for (int k = 0; k < 3; ++k)
        key(p, QRectF(head.right() - keysW - 4 + k * 22, head.top() + 6, 19, 18), keys[k].first, false, keys[k].second, th);
    const double y = head.top() + 48;
    knob(p, {head.left() + 22, y}, 9, 0.5, th);
    knob(p, {head.left() + 50, y}, 9, 0.5, th);
    if (w > 220)
        label(p, {head.left() + 64, y}, HA::Left, VA::Center, QStringLiteral("+0  0"), 11, th.accent);
    // The line being dragged, with the pointer on it.
    line(p, {head.right() + 4, r.top()}, {head.right() + 4, r.bottom()}, 2, ca(th.accent, 200));
    pointer(p, {head.right() + 2, r.center().y() + 40}, th);
}

void layers(QPainter &p, const QRectF &r, const Colors &th, double t) {
    // Folded for the first half, unfolded for the second: the clip under
    // the other one comes out into a band of its own.
    const double f = phase(t, 6.0);
    double open = std::clamp((f - 0.4) / 0.2, 0.0, 1.0);
    open = open * open * (3 - 2 * open);
    const QRectF lane(r.topLeft() + QPointF(140, 24), QSizeF(r.width() - 160, 70 + 70 * open));
    fill(p, lane, 3, ca(th.panel, 120));
    const QColor col = trackColor(th, 0, th.accent);
    const QColor col2 = trackColor(th, 2, th.accentAlt);
    const double band = lane.height() / (1 + open);
    const QRectF low(lane.left() + 10, lane.top() + band * open + 4, lane.width() * 0.62, band - 8);
    const QRectF up(lane.left() + lane.width() * 0.4, lane.top() + 4, lane.width() * 0.5, band - 8);
    drawClip(p, low, col, T("Verse"), th, 2.0);
    if (open < 0.5)
        fill(p, up, 3, th.panel); // folded: the clip on top hides what lies under it
    drawClip(p, up, col2, T("Fix"), th, 6.0);
    if (open > 0) {
        const double ly = lane.top() + band;
        line(p, {lane.left(), ly}, {lane.right(), ly}, 1, ca(th.grid, static_cast<int>(200 * open)));
    }
    // The track's header, with the Layers key at the end of its dial row.
    const QRectF head(QPointF(r.left() + 10, lane.top()), QPointF(lane.left() - 6, lane.bottom()));
    fill(p, head, 4, th.panelRaised);
    label(p, head.topLeft() + QPointF(8, 12), HA::Left, VA::Center, T("Vocals"), 11, th.text);
    const bool lit = open > 0.5;
    const QRectF k(head.right() - 28, head.top() + 32, 22, 17);
    fill(p, k, 3, lit ? th.accent : th.panel);
    stroke(p, k, 3, 1, ca(th.border, 220));
    for (int j = 0; j < 3; ++j)
        fill(p, QRectF(k.left() + 4 + j * 3.0, k.top() + 3.5 + j * 3.6, k.width() - 14, 2.6), 1,
             lit ? th.background : th.text);
    if (f < 0.4)
        pointer(p, k.center() + QPointF(4, 3), th);
}

void record(QPainter &p, const QRectF &r, const Colors &th, double t) {
    const QRectF head(r.topLeft() + QPointF(0, 40), QSizeF(110, 80));
    fill(p, head, 4, th.panelRaised);
    label(p, head.topLeft() + QPointF(10, 14), HA::Left, VA::Center, T("Vocals"), 12, th.text);
    key(p, QRectF(head.topLeft() + QPointF(10, 30), QSizeF(24, 22)), QStringLiteral("R"), true, th.armKey, th);
    const QRectF lane(QPointF(head.right() + 8, head.top()), QPointF(r.right(), head.bottom()));
    fill(p, lane, 3, ca(th.panel, 120));
    const double f = phase(t, 6.0);
    const QRectF rec(QPointF(lane.left() + 10, lane.top() + 4),
                     QPointF(lane.left() + 10 + (lane.width() - 20) * f, lane.bottom() - 4));
    if (rec.width() > 2)
        drawClip(p, rec, th.armKey, QString(), th, 4.0);
    line(p, {rec.right(), lane.top() - 6}, {rec.right(), lane.bottom() + 6}, 2, th.playhead);
    // A blinking REC light.
    if (phase(t, 1.0) < 0.6)
        circle(p, {r.left() + 10, r.top() + 12}, 6, th.armKey);
    label(p, {r.left() + 22, r.top() + 12}, HA::Left, VA::Center, T("Recording"), 12, th.text);
    label(p, {r.right(), r.top() + 12}, HA::Right, VA::Center, QStringLiteral("Shift+Space"), 12, th.textDim);
}

void effects(QPainter &p, const QRectF &r, const Colors &th, double t) {
    const QString names[3] = {T("EQ"), T("Compressor"), T("Reverb")};
    const double y = r.top() + 40;
    const double bw = (r.width() - 4 * 30.0) / 3;
    for (int k = 0; k < 3; ++k) {
        const QRectF b(r.left() + 30 + k * (bw + 30), y - 18, bw, 36);
        fill(p, b, 5, th.panelRaised);
        stroke(p, b, 5, 1, ca(th.accent, 180));
        label(p, b.center(), HA::Center, VA::Center, names[k], 12, th.text);
    }
    line(p, {r.left(), y}, {r.right(), y}, 1, ca(th.textDim, 120));
    // The sound moving through the chain.
    circle(p, {r.left() + r.width() * phase(t, 3.0), y}, 5, th.accent);
    // Before and after.
    const QRectF low(QPointF(r.left(), r.top() + 80), QPointF(r.center().x() - 10, r.bottom()));
    const QRectF high(QPointF(r.center().x() + 10, r.top() + 80), r.bottomRight());
    drawWave(p, low, ca(th.textDim, 200), 5.0);
    drawWave(p, centered(high.center(), high.width(), high.height() * 0.7), th.wavePeak, 5.0);
    label(p, {low.center().x(), low.top()}, HA::Center, VA::Top, T("Before"), 10, th.textDim);
    label(p, {high.center().x(), high.top()}, HA::Center, VA::Top, T("After"), 10, th.textDim);
}

void speakers(QPainter &p, QPointF ctr, double rad, const Colors &th) {
    for (double deg : {-30.0, 0.0, 30.0, -110.0, 110.0}) {
        const double a = qDegreesToRadians(deg - 90);
        const QRectF sr = centered(ctr + QPointF(std::cos(a) * rad * 1.25, std::sin(a) * rad), 10, 12);
        fill(p, sr, 2, th.panelRaised);
        stroke(p, sr, 2, 1, th.textDim);
    }
}

void space(QPainter &p, const QRectF &r, const Colors &th, double t) {
    const double side = r.height();
    const QRectF roomR = centered(r.center(), side * 1.3, side);
    stroke(p, roomR, 6, 1, ca(th.border, 220));
    const QPointF ctr = roomR.center();
    // The listener's head, nose forward.
    circle(p, ctr, 10, th.textDim);
    p.setPen(Qt::NoPen);
    p.setBrush(th.textDim);
    p.drawPolygon(QPolygonF{ctr + QPointF(-4, -9), ctr + QPointF(0, -15), ctr + QPointF(4, -9)});
    const double rad = side * 0.4;
    speakers(p, ctr, rad, th);
    // A track moving around the listener, with its name.
    const double a = t * 0.8;
    const QPointF at = ctr + QPointF(std::cos(a) * rad * 0.9, std::sin(a) * rad * 0.7);
    circle(p, at, 7, th.accent);
    label(p, at + QPointF(10, -10), HA::Left, VA::Center, T("Vocals"), 11, th.text);
    const double b = a + 2.6;
    const QPointF at2 = ctr + QPointF(std::cos(b) * rad * 0.6, std::sin(b) * rad * 0.5);
    circle(p, at2, 6, trackColor(th, 2, th.accentAlt));
    label(p, at2 + QPointF(10, -10), HA::Left, VA::Center, T("Drums"), 11, th.text);
}

void done(QPainter &p, const QRectF &r, const Colors &th, double t) {
    const QPointF ctr = r.center() - QPointF(0, 14);
    const double grow = swing(t, 3.0) * 0.08 + 0.92;
    circle(p, ctr, 46 * grow, ca(th.accent, 50));
    ring(p, ctr, 46 * grow, 2, th.accent);
    polyline(p, QPolygonF{ctr + QPointF(-20, 0), ctr + QPointF(-6, 15), ctr + QPointF(22, -16)}, 5, th.accent);
    label(p, {r.center().x(), r.bottom() - 10}, HA::Center, VA::Center,
          QStringLiteral("%1 > %2").arg(T("Help"), T("Getting Started")), 13, th.text);
}

// A button as the pictures draw one, lit when `on`.
void button(QPainter &p, const QRectF &r, const QString &text, bool on, const Colors &th) {
    fill(p, r, 4, on ? th.accent : th.panelRaised);
    stroke(p, r, 4, 1, ca(th.border, 220));
    label(p, r.center(), HA::Center, VA::Center, text, 11, on ? th.onAccent() : th.text);
}

void effectWindow(QPainter &p, const QRectF &r, const Colors &th, double t) {
    // The recording, part of it selected.
    const QRectF lane(r.topLeft(), QPointF(r.left() + r.width() * 0.55, r.bottom()));
    const double f = phase(t, 6.0);
    const bool applied = f > 0.7;
    const double a = 0.3, b = 0.75;
    const int n = static_cast<int>(lane.width() / 2);
    for (int k = 0; k < n; ++k) {
        const double x = double(k) / n;
        const bool inside = x > a && x < b;
        const double h = waveAt(x, 7.0) * lane.height() * 0.45 * (inside && applied ? 0.45 : 1.0);
        const double px = lane.left() + x * lane.width();
        line(p, {px, lane.center().y() - h}, {px, lane.center().y() + h}, 1.5, th.wavePeak);
    }
    const QRectF sel(QPointF(lane.left() + a * lane.width(), lane.top()),
                     QPointF(lane.left() + b * lane.width(), lane.bottom()));
    fill(p, sel, 0, ca(th.selection, std::max(th.selectionAlpha, 50)));
    // Preview plays the selection through the effect.
    const bool previewing = f >= 0.3 && f < 0.7;
    if (previewing) {
        const double x = sel.left() + sel.width() * ((f - 0.3) / 0.4);
        line(p, {x, lane.top()}, {x, lane.bottom()}, 2, th.playhead);
    }
    // The effect's window.
    const QRectF win(QPointF(lane.right() + 20, r.top()), r.bottomRight());
    fill(p, win, 6, th.panel);
    stroke(p, win, 6, 1, ca(th.border, 220));
    label(p, {win.center().x(), win.top() + 14}, HA::Center, VA::Center, T("Compressor"), 13, th.text);
    for (int k = 0; k < 3; ++k) {
        const double x = win.left() + win.width() * (0.22 + 0.28 * k);
        knob(p, {x, win.top() + 60}, 12, 0.3 + 0.4 * swing(t + k, 4.0), th);
    }
    const double bw = (win.width() - 30) / 2;
    const QRectF prev(win.left() + 10, win.bottom() - 36, bw, 24);
    const QRectF apply(prev.right() + 10, prev.top(), bw, 24);
    button(p, prev, T("Preview"), previewing, th);
    button(p, apply, T("Apply"), f >= 0.7 && f < 0.8, th);
    pointer(p, f < 0.7 ? prev.center() : apply.center(), th);
}

// A MIDI clip: a block of little note bars.
void midiClip(QPainter &p, const QRectF &r, const QColor &col, const Colors &th, unsigned seed) {
    fill(p, r, 3, ca(col, 60));
    stroke(p, r, 3, 1, ca(col, 220));
    const unsigned n = static_cast<unsigned>(std::max(r.width() / 14.0, 1.0));
    for (unsigned k = 0; k < n; ++k) {
        const double pitch = double((k * 7 + seed * 3) % 9) / 9.0;
        const double x = r.left() + 4 + k * (r.width() - 8) / n;
        const double y = r.bottom() - 6 - pitch * (r.height() - 12);
        fill(p, QRectF(x, y - 2, (r.width() - 8) / n * 0.8, 4), 1, th.text);
    }
}

void midiTrack(QPainter &p, const QRectF &r, const Colors &th, double t) {
    const QColor col = trackColor(th, 3, th.accent);
    const QRectF head(r.topLeft() + QPointF(0, 30), QSizeF(150, 90));
    fill(p, head, 4, th.panelRaised);
    fill(p, QRectF(head.topLeft(), QSizeF(5, head.height())), 0, col);
    label(p, head.topLeft() + QPointF(14, 16), HA::Left, VA::Center, QStringLiteral("MIDI 1"), 12, th.text);
    const QRectF inst(head.topLeft() + QPointF(12, 50), QSizeF(head.width() - 24, 22));
    const bool lit = phase(t, 6.0) < 0.35;
    fill(p, inst, 3, lit ? ca(th.accent, 70) : ca(th.background, 150));
    label(p, {inst.left() + 6, inst.center().y()}, HA::Left, VA::Center,
          QStringLiteral("♪ %1 ▾").arg(T("Synth")), 11, th.text);
    const QRectF lane(QPointF(head.right() + 8, head.top()), QPointF(r.right(), head.bottom()));
    fill(p, lane, 3, ca(th.panel, 120));
    midiClip(p, QRectF(lane.topLeft() + QPointF(10, 6), QSizeF(lane.width() * 0.35, lane.height() - 12)), col, th, 1);
    // A double-click on empty space makes a new clip.
    const double f = phase(t, 6.0);
    const QPointF spot(lane.left() + lane.width() * 0.7, lane.center().y());
    if (f > 0.35) {
        const double grow = std::min((f - 0.35) / 0.15, 1.0);
        midiClip(p, QRectF(lane.left() + lane.width() * 0.55, lane.top() + 6, lane.width() * 0.35 * grow, lane.height() - 12),
                 col, th, 4);
    } else if (f > 0.25) {
        const double k = (f - 0.25) / 0.1;
        ring(p, spot, 6 + 14 * k, 2, ca(th.accent, static_cast<int>(255 * (1 - k))));
    }
    pointer(p, f < 0.35 ? spot : inst.center() + QPointF(30, 0), th);
}

// A keyboard's keys in `r`, `rows` of them, the `lit` one pressed.
void pianoKeys(QPainter &p, const QRectF &r, int rows, std::optional<int> lit, const Colors &th) {
    const double h = r.height() / rows;
    for (int k = 0; k < rows; ++k) {
        const int m = k % 12;
        const bool black = m == 1 || m == 3 || m == 6 || m == 8 || m == 10;
        const QRectF row(r.left(), r.bottom() - (k + 1) * h, r.width(), h);
        const QColor fillc = lit == k ? th.accent : black ? QColor(40, 40, 40) : QColor(235, 235, 235);
        fill(p, row.adjusted(0, 0.5, 0, -0.5), 0, fillc);
    }
}

void pianoRoll(QPainter &p, const QRectF &r, const Colors &th, double t) {
    const double velH = 34;
    const QRectF keys(r.topLeft(), QPointF(r.left() + 30, r.bottom() - velH - 6));
    const QRectF grid(QPointF(keys.right() + 2, r.top()), QPointF(r.right(), keys.bottom()));
    const int rows = 16;
    const double rh = grid.height() / rows;
    fill(p, grid, 0, ca(th.panel, 120));
    for (int k = 0; k <= 16; ++k) {
        const double x = grid.left() + grid.width() * k / 16.0;
        line(p, {x, grid.top()}, {x, grid.bottom()}, k % 4 == 0 ? 1.0 : 0.5, ca(th.grid, 160));
    }
    const int notes[5][3] = {{0, 3, 4}, {4, 3, 6}, {8, 2, 9}, {10, 2, 7}, {12, 4, 4}};
    const double vels[5] = {0.9, 0.6, 0.75, 0.5, 0.8};
    const double f = phase(t, 6.0);
    // The last note is drawn in and stretched out.
    const int shown = f < 0.3 ? 4 : 5;
    std::optional<int> lit;
    const double step = grid.width() / 16;
    for (int k = 0; k < shown; ++k) {
        const int at = notes[k][0], row = notes[k][2];
        const double len = k == 4 ? 1.0 + (notes[k][1] - 1.0) * std::clamp((f - 0.3) / 0.3, 0.0, 1.0) : notes[k][1];
        const QRectF nr(grid.left() + at * step + 1, grid.bottom() - (row + 1) * rh + 1, len * step - 2, rh - 2);
        fill(p, nr, 2, th.accent);
        if (k == 4) {
            lit = row;
            pointer(p, QPointF(nr.right() - 2, nr.center().y()), th);
        }
        // Velocity below.
        const double vx = nr.left() + 3, vb = r.bottom();
        line(p, {vx, vb}, {vx, vb - velH * vels[k]}, 3, th.accent);
        circle(p, {vx, vb - velH * vels[k]}, 3, th.accent);
    }
    if (shown < 5)
        pointer(p, {grid.left() + 12 * step + 4, grid.bottom() - 4.5 * rh}, th);
    pianoKeys(p, keys, rows, lit, th);
    label(p, {keys.left(), r.bottom() - velH / 2}, HA::Left, VA::Center, T("Velocity"), 9, th.textDim);
}

void midiRecord(QPainter &p, const QRectF &r, const Colors &th, double t) {
    const QColor col = trackColor(th, 3, th.accent);
    // The track, its clip filling with notes as they are played.
    const QRectF lane(r.topLeft() + QPointF(40, 0), QSizeF(r.width() - 40, 70));
    fill(p, lane, 3, ca(th.panel, 120));
    key(p, QRectF(r.left(), lane.top() + 24, 24, 22), QStringLiteral("R"), true, th.armKey, th);
    const double f = phase(t, 8.0);
    const QRectF clip(lane.topLeft() + QPointF(4, 6), QPointF(lane.left() + 4 + (lane.width() - 8) * f, lane.bottom() - 6));
    fill(p, clip, 3, ca(th.armKey, 60));
    const int pitches[12] = {3, 7, 5, 9, 4, 8, 6, 10, 2, 7, 5, 9};
    const int played = static_cast<int>(f * 12);
    for (int k = 0; k < played && k < 12; ++k) {
        const double x = lane.left() + 8 + k * (lane.width() - 16) / 12;
        const double y = clip.bottom() - 4 - pitches[k] * (clip.height() - 8) / 12;
        fill(p, QRectF(x, y - 2, 10, 4), 1, col);
    }
    line(p, {clip.right(), lane.top() - 4}, {clip.right(), lane.bottom() + 4}, 2, th.playhead);
    // The keyboard being played.
    const QRectF kb(QPointF(r.left() + 40, lane.bottom() + 16), r.bottomRight());
    const int white = 21;
    const double w = kb.width() / white;
    const int now = played > 0 ? pitches[std::min(played - 1, 11)] : -1;
    for (int k = 0; k < white; ++k) {
        const bool on = now >= 0 && (now * 2 + 1) % white == k;
        fill(p, QRectF(kb.left() + k * w, kb.top(), w - 1, kb.height()), 2, on ? th.accent : QColor(235, 235, 235));
    }
    for (int k = 0; k < white - 1; ++k) {
        if (k % 7 == 2 || k % 7 == 6)
            continue;
        fill(p, QRectF(kb.left() + (k + 0.65) * w, kb.top(), w * 0.7, kb.height() * 0.6), 1, QColor(40, 40, 40));
    }
}

// The room from above with its speakers and the listener's head; its
// centre and radius.
std::pair<QPointF, double> room(QPainter &p, const QRectF &r, const Colors &th) {
    const double side = r.height();
    const QRectF roomR = centered(r.center(), side * 1.3, side);
    stroke(p, roomR, 6, 1, ca(th.border, 220));
    const QPointF ctr = roomR.center();
    circle(p, ctr, 9, th.textDim);
    const double rad = side * 0.4;
    speakers(p, ctr, rad, th);
    return {ctr, rad};
}

void spacePlace(QPainter &p, const QRectF &r, const Colors &th, double t) {
    const auto [ctr, rad] = room(p, r, th);
    // A stereo track: a diamond with L and R either side, dragged round
    // and widened.
    const double a = qDegreesToRadians(-90.0 + 50.0 * (swing(t, 7.0) - 0.5));
    const QPointF at = ctr + QPointF(std::cos(a) * rad * 0.75, std::sin(a) * rad * 0.75);
    const double width = 14 + 34 * swing(t, 3.0);
    const double d = 7;
    p.setPen(Qt::NoPen);
    p.setBrush(th.accent);
    p.drawPolygon(QPolygonF{at + QPointF(0, -d), at + QPointF(d, 0), at + QPointF(0, d), at + QPointF(-d, 0)});
    for (const auto &[side, name] : {std::pair{-1.0, "L"}, std::pair{1.0, "R"}}) {
        const QPointF q = at + QPointF(side * width, 0);
        line(p, at, q, 1, ca(th.accent, 160));
        circle(p, q, 8, th.accent);
        label(p, q, HA::Center, VA::Center, QString::fromLatin1(name), 10, th.onAccent());
    }
    label(p, at + QPointF(0, 20), HA::Center, VA::Center, T("Vocals"), 11, th.text);
    pointer(p, at, th);
    // A mono track rising and falling (the wheel).
    const double h = swing(t, 4.0);
    const QPointF m = ctr + QPointF(rad * 0.7, rad * 0.4);
    circle(p, m, 6 + 4 * h, trackColor(th, 2, th.accentAlt));
    label(p, m + QPointF(14, 0), HA::Left, VA::Center, T("Drums"), 11, th.text);
}

void spaceListen(QPainter &p, const QRectF &r, const Colors &th, double t) {
    const int pick = static_cast<int>(phase(t, 6.0) * 3);
    const double w = r.width() / 3;
    const QString names[3] = {T("Stereo"), T("Headphones"), T("Speakers")};
    for (int k = 0; k < 3; ++k) {
        const QRectF cell(r.left() + k * w, r.top(), w - 10, r.height());
        const bool on = k == pick;
        fill(p, cell, 6, on ? ca(th.accent, 50) : th.panelRaised);
        stroke(p, cell, 6, on ? 2 : 1, on ? th.accent : ca(th.border, 200));
        const QPointF m = cell.center() - QPointF(0, 12);
        const QColor ink = on ? th.accent : th.textDim;
        if (k == 0) {
            for (double dx : {-26.0, 26.0}) {
                stroke(p, centered(m + QPointF(dx, 0), 18, 28), 2, 2, ink);
                ring(p, m + QPointF(dx, 4), 5, 2, ink);
            }
        } else if (k == 1) {
            QPolygonF pts;
            for (int j = 0; j <= 16; ++j) {
                const double an = M_PI * (1.0 + j / 16.0);
                pts << m + QPointF(22 * std::cos(an), 4 + 24 * std::sin(an));
            }
            polyline(p, pts, 2, ink);
            for (double dx : {-26.0, 18.0})
                fill(p, QRectF(m + QPointF(dx, 0), QSizeF(8, 16)), 2, ink);
        } else {
            for (int j = 0; j < 7; ++j) {
                const double an = 2 * M_PI * j / 7.0;
                stroke(p, centered(m + QPointF(std::cos(an) * 26, std::sin(an) * 20), 8, 9), 1, 2, ink);
            }
            circle(p, m, 5, ink);
        }
        label(p, {cell.center().x(), cell.bottom() - 18}, HA::Center, VA::Center, names[k], 12, th.text);
    }
}

void stems(QPainter &p, const QRectF &r, const Colors &th, double t) {
    const QRectF mix(r.topLeft() + QPointF(0, r.height() * 0.3), QSizeF(r.width() * 0.3, r.height() * 0.4));
    drawWave(p, mix, th.wavePeak, 2.0);
    label(p, {mix.center().x(), mix.top() - 6}, HA::Center, VA::Bottom, T("Mix"), 11, th.textDim);
    const QString names[4] = {T("Vocals"), T("Drums"), T("Bass"), T("Other")};
    const double f = phase(t, 6.0);
    const double left = mix.right() + 50;
    const double h = r.height() / 4;
    for (int k = 0; k < 4; ++k) {
        const QRectF row(QPointF(left, r.top() + k * h + 3), QPointF(r.right(), r.top() + (k + 1) * h - 3));
        const QColor col = trackColor(th, k, th.accent);
        // Each stem comes out in turn.
        const double grow = std::clamp((f * 1.6 - k * 0.2) / 0.4, 0.0, 1.0);
        line(p, {mix.right() + 6, mix.center().y()}, {row.left(), row.center().y()}, 1, ca(col, static_cast<int>(200 * grow)));
        fill(p, row, 3, ca(col, static_cast<int>(60 * grow)));
        const QRectF wave(row.topLeft() + QPointF(64, 2), QPointF(row.left() + 64 + (row.width() - 66) * grow, row.bottom() - 2));
        if (wave.width() > 2)
            drawWave(p, wave, col, 3.0 + k * 2.3);
        label(p, {row.left() + 6, row.center().y()}, HA::Left, VA::Center, names[k], 11, th.text);
    }
}

void stemTracks(QPainter &p, const QRectF &r, const Colors &th, double t) {
    const double f = phase(t, 6.0);
    const QString names[5] = {T("Song"), T("Vocals"), T("Drums"), T("Bass"), T("Other")};
    const double h = r.height() / 5;
    const double headW = 100;
    for (int k = 0; k < 5; ++k) {
        // The new tracks slide in under the clip's track.
        const double show = k == 0 ? 1.0 : std::clamp((f * 1.8 - k * 0.18) / 0.3, 0.0, 1.0);
        if (show <= 0)
            continue;
        const double y = r.top() + k * h;
        const QColor col = trackColor(th, k, th.accent);
        const int alpha = static_cast<int>(255 * show);
        const QRectF head(r.left() - (1 - show) * 40, y + 2, headW - 6, h - 4);
        fill(p, head, 3, ca(th.panelRaised, alpha));
        fill(p, QRectF(head.topLeft(), QSizeF(4, head.height())), 0, ca(col, alpha));
        label(p, {head.left() + 10, head.center().y()}, HA::Left, VA::Center, names[k], 11, ca(th.text, alpha));
        const QRectF clip(r.left() + headW + 20, y + 3, (r.width() - headW - 40) * show, h - 6);
        if (clip.width() > 4)
            drawClip(p, clip, col, QString(), th, k * 2.1);
    }
}

} // namespace

Colors Colors::current() {
    Colors c;
    const Theme *t = Theme::instance();
    const QPalette pal = QApplication::palette();
    auto pick = [t](const char *key, const QColor &fallback) {
        const QColor v = t->lookColor(key);
        return v.isValid() ? v : fallback;
    };
    c.background = pick("background", pal.color(QPalette::Window).darker(115));
    c.panel = pick("panel", pal.color(QPalette::Window));
    c.panelRaised = pick("panel_raised", pal.color(QPalette::Button));
    c.border = pick("border", pal.color(QPalette::Mid));
    c.text = pick("text", pal.color(QPalette::WindowText));
    c.textDim = pick("text_dim", pal.color(QPalette::PlaceholderText));
    c.accent = pick("accent", pal.color(QPalette::Highlight));
    c.accentAlt = pick("accent_alt", pal.color(QPalette::Link));
    const Theme::Colors &tc = t->colors();
    c.wavePeak = pick("wave_peak", tc.wave.isValid() ? tc.wave : c.accent);
    c.waveBackground = pick("wave_background", pal.color(QPalette::Base));
    c.grid = pick("grid", tc.grid.isValid() ? tc.grid : c.border);
    c.selection = pick("selection", tc.selection.isValid() ? tc.selection : c.accent);
    c.playhead = pick("playhead", tc.playhead.isValid() ? tc.playhead : c.accent);
    c.meterMid = pick("meter_mid", tc.meterMid.isValid() ? tc.meterMid : QColor(230, 200, 60));
    const double alpha = t->lookNumber("selection_alpha", 60);
    c.selectionAlpha = static_cast<int>(alpha);
    c.trackColors = tc.trackColors;
    if (c.trackColors.isEmpty())
        c.trackColors = {QColor(80, 160, 230), QColor(230, 120, 80), QColor(120, 200, 110), QColor(200, 110, 220)};
    // theme.rs: track_keys when the theme gives them, else the meter's
    // middle colour, the accent and the second accent.
    c.muteKey = c.meterMid;
    c.soloKey = c.accent;
    c.armKey = c.accentAlt;
    const QJsonArray keys = t->look().value(QStringLiteral("track_keys")).toArray();
    if (keys.size() == 3) {
        QColor *out[3] = {&c.muteKey, &c.soloKey, &c.armKey};
        for (int k = 0; k < 3; ++k) {
            const QJsonArray rgb = keys[k].toArray();
            if (rgb.size() >= 3)
                *out[k] = QColor(rgb[0].toInt(), rgb[1].toInt(), rgb[2].toInt());
        }
    }
    c.motion = t->look().isEmpty() ? 1.0 : t->lookNumber("motion", 1.0);
    return c;
}

QColor Colors::onAccent() const { return readable({accent}, {background, text, panel}, 4.5); }

QStringList names() {
    return {QStringLiteral("Welcome"),     QStringLiteral("Waveform"),     QStringLiteral("Multitrack"),
            QStringLiteral("TrackKeys"),   QStringLiteral("Headers"),      QStringLiteral("Record"),
            QStringLiteral("Effects"),     QStringLiteral("Space"),        QStringLiteral("Done"),
            QStringLiteral("Layers"),      QStringLiteral("EffectWindow"), QStringLiteral("MidiTrack"),
            QStringLiteral("PianoRoll"),   QStringLiteral("MidiRecord"),   QStringLiteral("SpacePlace"),
            QStringLiteral("SpaceListen"), QStringLiteral("Stems"),        QStringLiteral("StemTracks")};
}

void draw(QPainter &p, const QRectF &outer, const QString &name, const Colors &th, double t) {
    p.save();
    p.setRenderHint(QPainter::Antialiasing);
    p.setRenderHint(QPainter::TextAntialiasing);
    QPainterPath clip;
    clip.addRoundedRect(outer, 8, 8);
    p.setClipPath(clip);
    fill(p, outer, 8, th.waveBackground);
    stroke(p, outer.adjusted(0.5, 0.5, -0.5, -0.5), 8, 1, ca(th.border, 200));
    const QRectF r = outer.adjusted(14, 14, -14, -14);
    using Fn = void (*)(QPainter &, const QRectF &, const Colors &, double);
    static const QHash<QString, Fn> scenes = {
        {QStringLiteral("Welcome"), welcome},         {QStringLiteral("Waveform"), waveform},
        {QStringLiteral("Multitrack"), multitrack},   {QStringLiteral("TrackKeys"), trackKeys},
        {QStringLiteral("Headers"), headers},         {QStringLiteral("Record"), record},
        {QStringLiteral("Effects"), effects},         {QStringLiteral("Space"), space},
        {QStringLiteral("Done"), done},               {QStringLiteral("Layers"), layers},
        {QStringLiteral("EffectWindow"), effectWindow}, {QStringLiteral("MidiTrack"), midiTrack},
        {QStringLiteral("PianoRoll"), pianoRoll},     {QStringLiteral("MidiRecord"), midiRecord},
        {QStringLiteral("SpacePlace"), spacePlace},   {QStringLiteral("SpaceListen"), spaceListen},
        {QStringLiteral("Stems"), stems},             {QStringLiteral("StemTracks"), stemTracks},
    };
    if (Fn f = scenes.value(name))
        f(p, r, th, t);
    p.restore();
}

} // namespace GuideScenes
