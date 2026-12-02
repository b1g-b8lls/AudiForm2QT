// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.
// Ported from AudiForm 2's app/src/fx_windows (band_eq.rs) and the band
// math of crates/af2-fx/src/effects/band_eq.rs and biquad.rs,
// © The Audiform2 contributors, GPL-3.0-or-later.
//
// The Band EQ window, after the lead's Audiform Band EQ window: tabs for
// 10, 20 or 30 bands (a new count keeps the curve's shape, as one undo
// step); the response graph across the top (20 Hz to 20 kHz, 100, 1k and
// 10k marked); then, in a dark recess, the dB scale on the left, one
// upright slider per band with its level above and its centre below,
// lines every 5 dB and a 0 dB line across them, and the Output slider on
// the right with its value box. At the bottom, how to use it and Flat
// (every band back to 0 dB).
//
// Drag a slider (Shift for fine steps) or turn the wheel over it;
// double-click it for 0 dB. Alt+drag across the sliders, or drag across
// the graph, to draw a shape: the band under the pointer takes the
// pointer's level. Every gesture is one undo step.
//
// The curve is worked out with the effect's own sections (the cookbook
// peaks it runs, ported below), so what is drawn is what is heard.
#include "fx/panels/Panels.h"

#include <QHBoxLayout>
#include <QHelpEvent>
#include <QLabel>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QToolTip>
#include <QVBoxLayout>
#include <QWheelEvent>

#include <algorithm>
#include <array>
#include <cmath>
#include <functional>
#include <numbers>
#include <utility>
#include <vector>

#include "fx/FxModel.h"
#include "fx/FxParts.h"
#include "fx/FxWidgets.h"

namespace Fx::Panels {

namespace {

// ---- The effect's bands (af2-fx band_eq.rs)

constexpr int kMaxBands = 30;
// The band counts, in the order of the `bands` control's options.
constexpr std::array<int, 3> kCounts{10, 20, 30};
// Each band's gain range, in dB.
constexpr double kRange = 15.0;

QString gainKey(int i) { return QStringLiteral("g%1").arg(i + 1, 2, 10, QLatin1Char('0')); }

// The band count for the `bands` control's value.
int countOf(int index) { return kCounts[std::clamp(index, 0, 2)]; }

// The centre of each band, in Hz, lowest first, for `n` bands.
std::array<double, kMaxBands> centres(int n) {
    static constexpr double octaves[10] = {31.5, 63, 125, 250, 500, 1000, 2000, 4000, 8000, 16000};
    static constexpr double thirds[30] = {25,   31.5, 40,   50,   63,   80,   100,  125,   160,   200,
                                          250,  315,  400,  500,  630,  800,  1000, 1250,  1600,  2000,
                                          2500, 3150, 4000, 5000, 6300, 8000, 10000, 12500, 16000, 20000};
    std::array<double, kMaxBands> out{};
    if (n == 10)
        std::copy(std::begin(octaves), std::end(octaves), out.begin());
    else if (n == 20)
        for (int k = 0; k < 20; ++k) // half-octaves from 31.5 Hz
            out[k] = 31.5 * std::pow(2.0, k / 2.0);
    else
        std::copy(std::begin(thirds), std::end(thirds), out.begin());
    return out;
}

// The Q of a peaking band one band-spacing wide.
double qFor(int n) {
    const double b = n == 10 ? 1.0 : n == 20 ? 0.5 : 1.0 / 3.0;
    const double r = std::pow(2.0, b);
    return std::sqrt(r) / (r - 1.0);
}

// A cookbook peak's gain at `hz` (biquad.rs Coeffs::new(Peak) and
// response_db).
double peakDb(int rate, double freq, double q, double gainDb, double hz) {
    const double fs = std::max(1, rate);
    const double f = std::clamp(freq, 1e-3, fs * 0.475);
    const double w0 = 2.0 * std::numbers::pi * f / fs;
    const double sw = std::sin(w0), cw = std::cos(w0);
    const double al = sw / (2.0 * q);
    const double a = std::pow(10.0, gainDb / 40.0);
    const double a0 = 1.0 + al / a;
    const double b0 = (1.0 + al * a) / a0, b1 = -2.0 * cw / a0, b2 = (1.0 - al * a) / a0;
    const double a1 = -2.0 * cw / a0, a2 = (1.0 - al / a) / a0;
    const double w = 2.0 * std::numbers::pi * hz / fs;
    const double s1 = std::sin(w), c1 = std::cos(w), s2 = std::sin(2 * w), c2 = std::cos(2 * w);
    const double nr = b0 + b1 * c1 + b2 * c2, ni = -(b1 * s1 + b2 * s2);
    const double dr = 1.0 + a1 * c1 + a2 * c2, di = -(a1 * s1 + a2 * s2);
    const double mag2 = (nr * nr + ni * ni) / std::max(dr * dr + di * di, 1e-300);
    return 10.0 * std::log10(std::max(mag2, 1e-300));
}

// The EQ's gain at `hz`, in dB: every band's section, plus Output. Bands
// above 0.45 of the rate, or at 0 dB, are flat.
double responseDb(int n, const std::array<double, kMaxBands> &gains, double outDb, int rate, double hz) {
    const auto fc = centres(n);
    const double q = qFor(n);
    double sum = outDb;
    for (int i = 0; i < n; ++i)
        if (fc[i] < rate * 0.45 && std::abs(gains[i]) >= 1e-3)
            sum += peakDb(rate, fc[i], q, gains[i], hz);
    return sum;
}

// The gains for `to` bands that keep the shape of `gains` (for `from`
// bands): each new band takes the level the old bands have at its
// centre, read between the two nearest evenly in octaves (and the end
// bands' levels beyond them), rounded to 0.1 dB and kept in range.
std::array<double, kMaxBands> carry(int from, const std::array<double, kMaxBands> &gains, int to) {
    const auto fc = centres(from);
    auto at = [&](double hz) {
        if (hz <= fc[0])
            return gains[0];
        if (hz >= fc[from - 1])
            return gains[from - 1];
        for (int i = 0; i + 1 < from; ++i)
            if (hz <= fc[i + 1]) {
                const double t = std::log(hz / fc[i]) / std::log(fc[i + 1] / fc[i]);
                return gains[i] + (gains[i + 1] - gains[i]) * t;
            }
        return gains[from - 1];
    };
    const auto tc = centres(to);
    std::array<double, kMaxBands> out{};
    for (int i = 0; i < to; ++i) {
        const double v = std::round(at(tc[i]) * 10) / 10;
        out[i] = std::abs(v) < 1e-9 ? 0.0 : std::clamp(v, -kRange, kRange);
    }
    return out;
}

// ---- The face

// The graph's height and the sliders' height.
constexpr int kGraphH = 110, kFaderH = 180;
// The Output column's width, the dB scale's, and the recess's margin.
constexpr int kOutW = 60, kScaleW = 26, kPadR = 8;
// The graph's dB range.
constexpr double kGraphDb = 24.0;
// A level or frequency line's height above and below the sliders.
constexpr int kLabelH = 16;

// A column per band, narrower as the count rises.
int colW(int n) { return n == 10 ? 46 : n == 20 ? 30 : 24; }
int faceW(int n) { return kPadR + kScaleW + colW(n) * n + 9 + kOutW + kPadR; }

// A centre as a short label: "31.5", "125", "1k", "1.25k", "12.5k".
QString shortHz(double f, int n) {
    auto trim = [](QString s) {
        if (s.contains('.')) {
            while (s.endsWith('0'))
                s.chop(1);
            if (s.endsWith('.'))
                s.chop(1);
        }
        return s;
    };
    if (f >= 1000) {
        const double k = f / 1000;
        // Half-octave centres are not round numbers: one decimal is
        // enough to tell them apart.
        const int digits = n == 20 || k >= 10 ? 1 : 2;
        return trim(QString::number(k, 'f', digits)) + 'k';
    }
    if (f < 100 && std::abs(f - std::round(f)) > 0.05)
        return trim(QString::number(f, 'f', 1));
    return QString::number(f, 'f', 0);
}

QString hzText(double f) {
    return f >= 1000 ? QString::number(f / 1000, 'f', 2) + QStringLiteral(" kHz")
                     : QString::number(f, 'f', 0) + QStringLiteral(" Hz");
}

QString signedDb(double v) {
    if (std::abs(v) < 0.05)
        return QStringLiteral("0.0");
    return (v > 0 ? QStringLiteral("+") : QString()) + QString::number(v, 'f', 1);
}

QFont px(const QFont &base, double size) {
    QFont f = base;
    f.setPixelSize(std::max(7, static_cast<int>(std::lround(size))));
    return f;
}

void text(QPainter &p, const QPointF &at, Qt::Alignment align, const QString &s) {
    const QFontMetricsF fm(p.font());
    const double w = fm.horizontalAdvance(s), h = fm.height();
    double x = at.x(), y = at.y();
    if (align & Qt::AlignHCenter)
        x -= w / 2;
    else if (align & Qt::AlignRight)
        x -= w;
    if (align & Qt::AlignVCenter)
        y -= h / 2;
    else if (align & Qt::AlignBottom)
        y -= h;
    p.drawText(QRectF(x, y, w + 1, h), Qt::AlignLeft | Qt::AlignTop, s);
}

// The band count shown and each band's gain.
struct State {
    int n;
    std::array<double, kMaxBands> gains;
};
State state(const FxModel *m) {
    State s{countOf(static_cast<int>(std::lround(std::max(0.0, m->get("bands"))))), {}};
    for (int i = 0; i < kMaxBands; ++i)
        s.gains[i] = m->get(gainKey(i));
    return s;
}

// Values set as one gesture (one undo step): all live, then released.
void setMany(FxModel *m, const QList<std::pair<QString, double>> &vals) {
    int last = -1;
    for (const auto &[key, v] : vals) {
        last = m->k(key);
        m->setAt(last, v, false);
    }
    if (last >= 0)
        m->release(last);
}

// The response graph: 20 Hz to 20 kHz evenly in pitch, ±24 dB, a line at
// each frequency of each decade (100, 1k and 10k stronger and labelled).
// Dragging across it draws a shape.
class Graph : public QWidget {
public:
    explicit Graph(FxModel *m, QWidget *parent) : QWidget(parent), m_model(m) {
        setFixedHeight(kGraphH + 13);
        setMouseTracking(true);
        connect(m, &FxModel::edited, this, [this] { update(); });
    }

protected:
    Plot plot() const {
        Plot pl;
        pl.rect = QRectF(0.5, 0.5, width() - 1.0, kGraphH);
        pl.yLo = -kGraphDb;
        pl.yHi = kGraphDb;
        return pl;
    }
    int nearest(double x) const {
        const State s = state(m_model);
        const auto fc = centres(s.n);
        const double hz = plot().hz(x);
        int best = 0;
        for (int i = 1; i < s.n; ++i)
            if (std::abs(std::log(fc[i] / hz)) < std::abs(std::log(fc[best] / hz)))
                best = i;
        return best;
    }
    void drawAt(const QPointF &pos) {
        const double v = std::round(std::clamp(plot().value(pos.y()), -kRange, kRange) * 10) / 10;
        m_model->setLive(gainKey(nearest(pos.x())), v);
    }

    void paintEvent(QPaintEvent *) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        const Colors c = Colors::of(palette());
        const Plot pl = plot();
        const QRectF r = pl.rect;
        backdrop(p, r, c);
        const QPen faint(alpha(c.grid, 55), 1), strong(alpha(c.grid, 150), 1);
        p.setFont(px(font(), 9));
        for (double decade : {10.0, 100.0, 1000.0, 10000.0})
            for (int k = 1; k <= 9; ++k) {
                const double f = decade * k;
                if (f < 20 || f > 20000)
                    continue;
                const double x = pl.x(f);
                const bool major = k == 1 && decade >= 100;
                p.setPen(major ? strong : faint);
                p.drawLine(QPointF(x, r.top()), QPointF(x, r.bottom()));
                if (major) {
                    p.setPen(c.dim);
                    text(p, QPointF(x, r.bottom() + 1), Qt::AlignHCenter | Qt::AlignTop,
                         f >= 1000 ? QString::number(f / 1000) + 'k' : QString::number(f));
                }
            }
        p.setPen(faint);
        for (double db : {-12.0, 12.0})
            p.drawLine(QPointF(r.left(), pl.y(db)), QPointF(r.right(), pl.y(db)));
        p.setPen(strong);
        p.drawLine(QPointF(r.left(), pl.y(0)), QPointF(r.right(), pl.y(0)));

        const State s = state(m_model);
        const double out = m_model->get("output");
        const int rate = std::max(8000, m_model->rate);
        const int steps = std::max(60, static_cast<int>(r.width() / 2));
        QPainterPath line;
        for (int i = 0; i <= steps; ++i) {
            const double x = r.left() + r.width() * i / steps;
            const double hz = pl.hz(x);
            const QPointF q(x, pl.y(responseDb(s.n, s.gains, out, rate, hz)));
            i ? line.lineTo(q) : line.moveTo(q);
        }
        p.setBrush(Qt::NoBrush);
        p.setPen(QPen(c.accent, 1.5, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        p.drawPath(line);
        if (m_hot >= 0 && m_hot < s.n) {
            const auto fc = centres(s.n);
            const QPointF at(pl.x(fc[m_hot]), pl.y(s.gains[m_hot]));
            p.setPen(Qt::NoPen);
            p.setBrush(c.accent);
            p.drawEllipse(at, 3.5, 3.5);
            tag(p, at, hzText(fc[m_hot]) + QStringLiteral(" · ") + signedDb(s.gains[m_hot]) + QStringLiteral(" dB"),
                c, r);
        }
    }

    void mousePressEvent(QMouseEvent *e) override {
        if (e->button() != Qt::LeftButton)
            return;
        m_drag = true;
        drawAt(e->position());
    }
    void mouseMoveEvent(QMouseEvent *e) override {
        if (m_drag)
            drawAt(e->position());
        const int h = nearest(e->position().x());
        if (h != m_hot) {
            m_hot = h;
            setCursor(Qt::SizeVerCursor);
            update();
        }
    }
    void mouseReleaseEvent(QMouseEvent *e) override {
        if (!m_drag)
            return;
        m_drag = false;
        m_model->release(m_model->k(gainKey(nearest(e->position().x()))));
    }
    void mouseDoubleClickEvent(QMouseEvent *e) override { mousePressEvent(e); }
    void leaveEvent(QEvent *) override {
        m_hot = -1;
        update();
    }

private:
    FxModel *m_model;
    int m_hot = -1;
    bool m_drag = false;
};

// The recess with the dB scale, a slider per band and Output.
class Sliders : public QWidget {
public:
    explicit Sliders(FxModel *m, QWidget *parent) : QWidget(parent), m_model(m) {
        setMouseTracking(true);
        connect(m, &FxModel::edited, this, [this] { update(); });
        const FxCtl *out = m->ctl("output");
        m_box = new ValueBox(out ? out->min : -kRange, out ? out->max : kRange, false,
                             [](double v) { return QString::number(v, 'f', 1) + QStringLiteral(" dB"); }, this);
        m_box->setObjectName("Box:output");
        m_box->setBoxWidth(kOutW);
        m_box->setValue(m->get("output"));
        const int k = m->k("output");
        connect(m_box, &ValueBox::edited, m, [m, k](double v, bool final) {
            m->setAt(k, std::round(v * 10) / 10, final);
        });
        connect(m, &FxModel::edited, m_box, [this, m, k](int which, bool) {
            if (which == k || which < 0)
                m_box->setValue(m->values()[k]);
        });
        relayout();
    }

    // The count changed: new widths.
    void relayout() {
        m_n = state(m_model).n;
        const int w = faceW(m_n);
        setFixedSize(w, kPadR + kLabelH + kFaderH + kLabelH + kPadR);
        m_box->move(outLeft(), kPadR + kLabelH + kFaderH - 4 + 2);
        update();
    }

protected:
    int left() const { return kPadR + kScaleW; }
    int right() const { return left() + colW(m_n) * m_n; }
    int outLeft() const { return right() + 9; }
    // Band `i`'s slider, and the Output slider.
    QRectF fader(int i) const {
        const int cw = colW(m_n);
        const double fw = std::min(cw - 6, 18);
        return {left() + cw * i + (cw - fw) / 2, double(kPadR + kLabelH), fw, double(kFaderH)};
    }
    QRectF outFader() const {
        return {outLeft() + (kOutW - 18) / 2.0, double(kPadR + kLabelH), 18, double(kFaderH - 4)};
    }
    static QRectF travelOf(const QRectF &r) { return r.adjusted(0, 5, 0, -5); }
    // The level at height `y` on a slider whose thumb travels `travel`.
    static double levelAt(const QRectF &travel, double y) {
        const double t = std::clamp((travel.bottom() - y) / travel.height(), 0.0, 1.0);
        return std::round((t * 2 - 1) * kRange * 10) / 10;
    }
    // Which slider is at `pos` (-1 none, n Output).
    int at(const QPointF &pos) const {
        if (outFader().contains(pos))
            return m_n;
        for (int i = 0; i < m_n; ++i)
            if (fader(i).contains(pos))
                return i;
        return -1;
    }
    QString keyOf(int i) const { return i == m_n ? QStringLiteral("output") : gainKey(i); }

    void paintEvent(QPaintEvent *) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        const Colors c = Colors::of(palette());
        const QRectF frame = QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5);
        const int cw = colW(m_n);
        // Behind: the recess, the lines every 5 dB, the scale, the divider.
        p.setBrush(QColor(0, 0, 0, c.dark ? 77 : 22));
        p.setPen(QPen(alpha(c.border, 160), 1));
        p.drawRoundedRect(frame, 3, 3);
        const QRectF travel = travelOf(fader(0));
        p.setFont(px(font(), 9));
        for (int d : {15, 10, 5, 0, -5, -10, -15}) {
            const double y = travel.bottom() - travel.height() * (d + kRange) / (2 * kRange);
            p.setPen(QPen(alpha(c.text, d == 0 ? 52 : 15), 1));
            p.drawLine(QPointF(left(), y), QPointF(right(), y));
            p.setPen(c.dim);
            text(p, QPointF(left() - 4, y), Qt::AlignRight | Qt::AlignVCenter,
                 d > 0 ? QStringLiteral("+%1").arg(d) : QString::number(d));
        }
        p.setPen(QPen(alpha(c.border, 160), 1));
        p.drawLine(QPointF(right() + 4.5, kPadR), QPointF(right() + 4.5, height() - kPadR));

        // The bands: level, slider, centre.
        const State s = state(m_model);
        const auto fc = centres(m_n);
        const QColor lit = alpha(c.accent, 160);
        p.setFont(px(font(), m_n >= 30 ? 8.5 : 9.5));
        for (int i = 0; i < m_n; ++i) {
            const double v = s.gains[i];
            const double x0 = left() + cw * i;
            p.setPen(std::abs(v) < 0.05 ? c.dim : c.text);
            p.drawText(QRectF(x0, kPadR, cw, kLabelH), Qt::AlignCenter, signedDb(v));
            drawFader(p, c, fader(i), v, lit, m_hot == i || m_drag == i);
            p.setPen(c.dim);
            p.drawText(QRectF(x0, kPadR + kLabelH + kFaderH, cw, kLabelH), Qt::AlignCenter, shortHz(fc[i], m_n));
        }
        // Output.
        p.setFont(px(font(), 9.5));
        p.setPen(c.dim);
        p.drawText(QRectF(outLeft(), kPadR, kOutW, kLabelH), Qt::AlignCenter, QObject::tr("Output"));
        drawOut(p, c, outFader(), m_model->get("output"), m_hot == m_n || m_drag == m_n);
    }

    // A band's slider (parts.rs vfader): a groove lit from 0 dB to the
    // value, a cap with a lit line.
    static void drawFader(QPainter &p, const Colors &c, const QRectF &r, double v, const QColor &lit, bool hot) {
        const QRectF travel = travelOf(r);
        auto y = [&](double x) { return travel.bottom() - travel.height() * (x + kRange) / (2 * kRange); };
        const QRectF groove(r.center().x() - 2, travel.top() - 2, 4, travel.height() + 4);
        p.setBrush(c.well);
        p.setPen(QPen(alpha(c.border, 200), 1));
        p.drawRoundedRect(groove, 2, 2);
        const double ya = y(0), yb = y(v);
        if (std::abs(ya - yb) > 0.5) {
            p.setPen(Qt::NoPen);
            p.setBrush(lit);
            p.drawRoundedRect(QRectF(groove.left() + 1, std::min(ya, yb), groove.width() - 2, std::abs(ya - yb)), 1, 1);
        }
        const QRectF cap(r.left() + 1, yb - 4.5, r.width() - 2, 9);
        p.setPen(Qt::NoPen);
        p.setBrush(QColor(0, 0, 0, 80));
        p.drawRoundedRect(cap.translated(0, 1.5), 2, 2);
        p.setBrush(mix(c.raised, c.text, hot ? 0.30 : 0.18));
        p.setPen(QPen(alpha(c.border, 230), 1));
        p.drawRoundedRect(cap, 2, 2);
        p.setPen(QPen(lit, 1.5));
        p.drawLine(QPointF(cap.left() + 3, cap.center().y()), QPointF(cap.right() - 3, cap.center().y()));
    }

    // The Output slider: lit from the bottom up to the thumb.
    static void drawOut(QPainter &p, const Colors &c, const QRectF &r, double v, bool hot) {
        const QRectF travel = travelOf(r);
        const double y = travel.bottom() - travel.height() * (v + kRange) / (2 * kRange);
        const QRectF groove(r.center().x() - 3, travel.top() - 2, 6, travel.height() + 4);
        p.setPen(Qt::NoPen);
        p.setBrush(c.well);
        p.drawRoundedRect(groove, 3, 3);
        p.setBrush(alpha(c.accent, 190));
        p.drawRoundedRect(QRectF(QPointF(groove.left() + 1, y), QPointF(groove.right() - 1, groove.bottom() - 1)), 2, 2);
        p.setBrush(Qt::NoBrush);
        p.setPen(QPen(alpha(c.border, 200), 1));
        p.drawRoundedRect(groove, 3, 3);
        const QRectF cap(r.left(), y - 5, r.width(), 10);
        p.setPen(Qt::NoPen);
        p.setBrush(QColor(0, 0, 0, 80));
        p.drawRoundedRect(cap.translated(0, 1.5), 2, 2);
        p.setBrush(mix(c.raised, c.text, hot ? 0.85 : 0.7));
        p.drawRoundedRect(cap, 2, 2);
        p.setPen(QPen(QColor(0, 0, 0, 140), 1));
        p.drawLine(QPointF(cap.left() + 3, cap.center().y()), QPointF(cap.right() - 3, cap.center().y()));
    }

    void mousePressEvent(QMouseEvent *e) override {
        if (e->button() != Qt::LeftButton)
            return;
        const QPointF pos = e->position();
        // Alt+drag across the sliders draws a shape.
        const QRectF area(QPointF(left(), fader(0).top()), QPointF(right(), fader(0).bottom()));
        if ((e->modifiers() & Qt::AltModifier) && area.contains(pos)) {
            m_drawing = true;
            drawAt(pos);
            return;
        }
        m_drag = at(pos);
        m_lastY = pos.y();
        update();
    }
    void mouseMoveEvent(QMouseEvent *e) override {
        const QPointF pos = e->position();
        if (m_drawing) {
            drawAt(pos);
            return;
        }
        if (m_drag >= 0) {
            const bool out = m_drag == m_n;
            const QRectF r = out ? outFader() : fader(m_drag);
            const double fine = (e->modifiers() & Qt::ShiftModifier) ? 0.1 : 1.0;
            const double dy = (pos.y() - m_lastY) * fine;
            m_lastY = pos.y();
            const QString key = keyOf(m_drag);
            // Kept unrounded while dragging; the value set is rounded.
            m_held = std::clamp((m_heldFor == m_drag ? m_held : m_model->get(key)) -
                                    dy / (r.height() - 10) * 2 * kRange,
                                -kRange, kRange);
            m_heldFor = m_drag;
            m_model->setLive(key, std::round(m_held * 10) / 10);
            return;
        }
        const int h = at(pos);
        if (h != m_hot) {
            m_hot = h;
            setCursor(h >= 0 ? Qt::SizeVerCursor : Qt::ArrowCursor);
            update();
        }
    }
    void mouseReleaseEvent(QMouseEvent *e) override {
        if (m_drawing) {
            m_drawing = false;
            const int cw = colW(m_n);
            const int i = std::clamp(static_cast<int>(std::floor((e->position().x() - left()) / cw)), 0, m_n - 1);
            m_model->release(m_model->k(gainKey(i)));
        } else if (m_drag >= 0) {
            m_model->release(m_model->k(keyOf(m_drag)));
        }
        m_drag = -1;
        m_heldFor = -1;
        update();
    }
    void mouseDoubleClickEvent(QMouseEvent *e) override {
        const int i = at(e->position());
        m_drag = -1;
        if (i >= 0)
            m_model->set(keyOf(i), 0.0);
    }
    void wheelEvent(QWheelEvent *e) override {
        const int i = at(e->position());
        const int dy = e->angleDelta().y();
        if (i < 0 || dy == 0) {
            e->ignore();
            return;
        }
        e->accept();
        // Output steps by half a dB; a band by a hundredth of its span.
        const double step = i == m_n ? 0.5 : 2 * kRange / 100;
        const QString key = keyOf(i);
        m_model->set(key, std::round(std::clamp(m_model->get(key) + (dy > 0 ? step : -step), -kRange, kRange) * 10) / 10);
    }
    void leaveEvent(QEvent *) override {
        m_hot = -1;
        update();
    }
    bool event(QEvent *e) override {
        if (e->type() == QEvent::ToolTip) {
            auto *h = static_cast<QHelpEvent *>(e);
            const int i = at(h->pos());
            QString t;
            if (i == m_n)
                t = QObject::tr("Output level. Double-click for 0 dB.");
            else if (i >= 0)
                t = QObject::tr("%1: %2 dB. Drag (Shift: fine) or wheel; double-click for 0 dB.")
                        .arg(hzText(centres(m_n)[i]), signedDb(m_model->get(gainKey(i))));
            if (t.isEmpty())
                QToolTip::hideText();
            else
                QToolTip::showText(h->globalPos(), t, this);
            return true;
        }
        return QWidget::event(e);
    }

private:
    void drawAt(const QPointF &pos) {
        const int cw = colW(m_n);
        const int i = std::clamp(static_cast<int>(std::floor((pos.x() - left()) / cw)), 0, m_n - 1);
        m_model->setLive(gainKey(i), levelAt(travelOf(fader(0)), pos.y()));
    }

    FxModel *m_model;
    ValueBox *m_box;
    int m_n = 10;
    int m_hot = -1, m_drag = -1, m_heldFor = -1;
    bool m_drawing = false;
    double m_lastY = 0, m_held = 0;
};

// A small lit button (upstream's widgets::button: a one-item stepped
// switch).
class Button : public QWidget {
public:
    Button(const QString &label, QWidget *parent) : QWidget(parent), m_label(label) {
        const QFontMetrics fm(px(font(), 11.5));
        setFixedSize(fm.horizontalAdvance(label) + 18, 22);
    }
    std::function<void()> clicked;

protected:
    void paintEvent(QPaintEvent *) override {
        QPainter p(this);
        const Colors c = Colors::of(palette());
        const QRect r = rect().adjusted(0, 0, -1, -1);
        p.fillRect(r, underMouse() && isEnabled() ? mix(c.raised, c.text, 0.10) : c.well);
        p.setPen(alpha(c.border, 220));
        p.drawRect(r);
        p.setFont(px(font(), 11.5));
        p.setPen(isEnabled() ? c.text : c.dim);
        p.drawText(r, Qt::AlignCenter, m_label);
    }
    void mousePressEvent(QMouseEvent *e) override {
        if (e->button() == Qt::LeftButton && clicked)
            clicked();
    }
    void enterEvent(QEnterEvent *) override { update(); }
    void leaveEvent(QEvent *) override { update(); }

private:
    QString m_label;
};

} // namespace

QWidget *bandEq(FxModel *m, QWidget *parent) {
    if (!m->has("bands") || !m->has("output") || !m->has(gainKey(kMaxBands - 1)))
        return nullptr;
    auto *face = new QWidget(parent);
    face->setObjectName("BandEqFace");
    auto *v = new QVBoxLayout(face);
    v->setContentsMargins(0, 0, 0, 0);
    v->setSpacing(kGapS);

    // The band count tabs: a new count keeps the curve's shape.
    auto *tabs = new Segmented({QObject::tr("10 Bands"), QObject::tr("20 Bands"), QObject::tr("30 Bands")},
                               {QObject::tr("Ten bands an octave apart"), QObject::tr("Twenty bands a half-octave apart"),
                                QObject::tr("Thirty bands a third-octave apart")},
                               face);
    tabs->setObjectName("Pick:bands");
    QObject::connect(tabs, &Segmented::picked, m, [m](int pick) {
        const State s = state(m);
        const int to = countOf(pick);
        if (to == s.n)
            return;
        const auto next = carry(s.n, s.gains, to);
        QList<std::pair<QString, double>> vals{{QStringLiteral("bands"), double(pick)}};
        for (int i = 0; i < kMaxBands; ++i)
            vals.push_back({gainKey(i), next[i]});
        setMany(m, vals);
    });
    v->addWidget(tabs, 0, Qt::AlignLeft);

    auto *graph = new Graph(m, face);
    graph->setObjectName("BandEqGraph");
    v->addWidget(graph);
    auto *sliders = new Sliders(m, face);
    sliders->setObjectName("BandEqSliders");
    v->addWidget(sliders, 0, Qt::AlignLeft);

    // How to use it, and Flat.
    auto *bottom = new QWidget(face);
    auto *bh = new QHBoxLayout(bottom);
    bh->setContentsMargins(0, 0, 0, 0);
    auto *how = new QLabel(QObject::tr("Alt+drag across the sliders to draw a shape. Double-click a slider for 0 dB."),
                           bottom);
    QFont f = how->font();
    f.setPixelSize(11);
    how->setFont(f);
    how->setForegroundRole(QPalette::PlaceholderText);
    bh->addWidget(how);
    bh->addStretch(1);
    auto *flat = new Button(QObject::tr("Flat"), bottom);
    flat->setObjectName("BandEqFlat");
    flat->setToolTip(QObject::tr("Every band back to 0 dB"));
    flat->clicked = [m] {
        QList<std::pair<QString, double>> vals;
        for (int i = 0; i < kMaxBands; ++i)
            vals.push_back({gainKey(i), 0.0});
        setMany(m, vals);
    };
    bh->addWidget(flat);
    v->addWidget(bottom);

    // Everything follows the band count (and Flat is there only when
    // something is not flat).
    auto sync = [m, tabs, graph, sliders, bottom, flat, face](int, bool) {
        const State s = state(m);
        tabs->setCurrent(static_cast<int>(std::lround(m->get("bands"))));
        bool isFlat = true;
        for (int i = 0; i < s.n; ++i)
            isFlat = isFlat && std::abs(s.gains[i]) < 1e-6;
        flat->setEnabled(!isFlat);
        const int w = faceW(s.n);
        if (graph->width() != w || sliders->width() != w) {
            graph->setFixedWidth(w);
            bottom->setFixedWidth(w);
            sliders->relayout();
            face->setMinimumWidth(w);
        }
    };
    QObject::connect(m, &FxModel::edited, face, sync);
    sync(-1, true);
    return face;
}

} // namespace Fx::Panels
