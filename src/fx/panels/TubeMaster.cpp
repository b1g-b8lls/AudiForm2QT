// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.
// Ported from AudiForm 2's app/src/fx_windows (tube_master_ui.rs),
// © The Audiform2 contributors, GPL-3.0-or-later.
//
// Tube Master's window: a hardware-style panel with one row of large
// stepped knobs (the circuit every channel runs), a lit needle meter
// beside them (input level and gain reduction, two needles on one face)
// with a channel strip, and below a row of smaller knobs, the switches
// and a loudness and peak bar. The grid follows the shared effect-window
// spacing (fx_windows::layout). While the meters move it repaints,
// otherwise it waits.
#include "fx/panels/Panels.h"

#include <QElapsedTimer>
#include <QHash>
#include <QHelpEvent>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QTimer>
#include <QToolTip>
#include <QWheelEvent>

#include <algorithm>
#include <array>
#include <cmath>
#include <numbers>

#include "Theme.h"
#include "fx/FxModel.h"
#include "fx/FxParts.h"
#include "fx/FxWidgets.h"

namespace Fx::Panels {

namespace {

// ---- geometry
//
// One balanced grid: an outer margin, then two columns (the circuit on
// the left, the meters on the right) a group gap apart, each with a main
// plate on top and a lower plate beneath, a row gap between.

// The outer margin (room for the screws).
constexpr double M = kGapL + kPad;
// The circuit column: six knob cells.
constexpr double CELL = 92;
constexpr double LEFT_W = CELL * 6;
// The meter column.
constexpr double RIGHT_W = 304;
constexpr double W = M * 2 + LEFT_W + kGap + RIGHT_W;
constexpr double HEAD_H = 40;
constexpr double TOP_Y = HEAD_H + 4;
constexpr double TOP_H = 180;
constexpr double BOT_Y = TOP_Y + TOP_H + kGap;
constexpr double BOT_H = 132;
constexpr double H = BOT_Y + BOT_H + M - 4;
constexpr double BIG_R = 26;
constexpr double SMALL_R = 17;
// The lower circuit plate: five small knob cells, then the switches.
constexpr double SMALL_CELL = 72;
constexpr int SWITCHES = 5;

constexpr double leftX = M;
constexpr double rightX = M + LEFT_W + kGap;

QRectF shrink(const QRectF &r, double d) { return r.adjusted(d, d, -d, -d); }
QRectF centred(QPointF c, double w, double h) { return {c.x() - w / 2, c.y() - h / 2, w, h}; }

const QRectF topLeft(leftX, TOP_Y, LEFT_W, TOP_H);
const QRectF topRight(rightX, TOP_Y, RIGHT_W, TOP_H);
const QRectF botLeft(leftX, BOT_Y, LEFT_W, BOT_H);
const QRectF botRight(rightX, BOT_Y, RIGHT_W, BOT_H);

// A big knob's centre, column `k`.
QPointF bigCentre(int k) { return {leftX + CELL * (k + 0.5), TOP_Y + 96}; }
QPointF smallCentre(int k) { return {leftX + SMALL_CELL * (k + 0.5), BOT_Y + BOT_H / 2 + 4}; }

// The switch column: the left edge of its labels and the switches.
constexpr double switchLabelX = leftX + SMALL_CELL * 5 + kGap;

QRectF switchRect(int k) {
    const double step = (BOT_H - 2.0 * kPad) / SWITCHES;
    const double y = BOT_Y + kPad + step * (k + 0.5);
    return centred({switchLabelX + 104, y}, 36, 14);
}

// The needle meter's housing, and the channel strip beside it.
QRectF vuRect() {
    const QRectF r = shrink(topRight, kPad);
    return {r.topLeft(), QSizeF(184, r.height())};
}
QRectF stripRect() {
    const QRectF r = shrink(topRight, kPad);
    return QRectF(QPointF(vuRect().right() + kGapS, r.top()), r.bottomRight());
}
QRectF loudRect() { return shrink(botRight, kPad); }

// ---- the circuit's steps (af2-fx tube_master.rs)

constexpr std::array<double, 5> INPUT_DB{0, 3, 6, 9, 12};
constexpr std::array<double, 11> THRESHOLD_DB{-30, -27, -24, -21, -18, -15, -12, -9, -6, -3, 0};
constexpr std::array<double, 5> ATTACK_MS{60, 30, 12, 4, 1};
constexpr std::array<double, 5> RELEASE_S{1.2, 0.6, 0.3, 0.15, 0.08};
// The most channels a meter reports (7.1.4 has 12).
constexpr int MAX_CH = 16;

// The names of `n` channels (af2-dsp wide.rs labels): the usual speaker
// names for the known layouts, numbers otherwise.
QStringList channelLabels(int n) {
    static const QHash<int, QStringList> named{
        {1, {"M"}},
        {2, {"L", "R"}},
        {3, {"L", "R", "C"}},
        {4, {"L", "R", "Ls", "Rs"}},
        {5, {"L", "R", "C", "Ls", "Rs"}},
        {6, {"L", "R", "C", "LFE", "Ls", "Rs"}},
        {7, {"L", "R", "C", "LFE", "Cs", "Ls", "Rs"}},
        {8, {"L", "R", "C", "LFE", "Lrs", "Rrs", "Lss", "Rss"}},
        {10, {"L", "R", "C", "LFE", "Ls", "Rs", "Ltf", "Rtf", "Ltr", "Rtr"}},
        {12, {"L", "R", "C", "LFE", "Lrs", "Rrs", "Lss", "Rss", "Ltf", "Rtf", "Ltr", "Rtr"}},
    };
    if (named.contains(n))
        return named.value(n);
    QStringList out;
    for (int k = 1; k <= n; ++k)
        out << QString::number(k);
    return out;
}

// What a layout of `n` channels is called.
QString layoutName(int n) {
    switch (n) {
    case 1: return "MONO";
    case 2: return "STEREO";
    case 3: return "3.0";
    case 4: return "QUAD";
    case 5: return "5.0";
    case 6: return "5.1";
    case 7: return "6.1";
    case 8: return "7.1";
    case 10: return "7.1.2";
    case 12: return "7.1.4";
    default: return QStringLiteral("%1 CH").arg(n);
    }
}

// ---- the knobs

// What a big stepped knob shows: its value, title, the label at each
// step (empty for a plain tick), and its readout.
struct Big {
    const char *key, *title;
    int steps;
    QStringList labels;
    std::function<QString(int)> read;
};

const std::array<Big, 6> &bigs() {
    static const std::array<Big, 6> b{{
        {"in", "INPUT", 5, {"1", "2", "3", "4", "5"},
         [](int s) { return QStringLiteral("+%1 dB").arg(INPUT_DB[s], 0, 'f', 0); }},
        {"thr", "THRESHOLD", 11, {"-30", "", "-24", "", "-18", "", "-12", "", "-6", "", "0"},
         [](int s) { return QStringLiteral("%1 dB").arg(THRESHOLD_DB[s], 0, 'f', 0); }},
        {"att", "ATTACK", 5, {"SLOW", "", "MED", "", "FAST"},
         [](int s) { return QStringLiteral("%1 ms").arg(ATTACK_MS[s], 0, 'f', 0); }},
        {"rel", "RELEASE", 5, {"SLOW", "", "MED", "", "FAST"},
         [](int s) { return QStringLiteral("%1 s").arg(RELEASE_S[s], 0, 'f', 2); }},
        {"ratio", "RATIO", 9, {"1.5", "2", "3", "4", "6", "10", "20", "LIM", "NEG"},
         [](int s) {
             static const QStringList r{"1.5:1", "2:1", "3:1", "4:1", "6:1", "10:1", "20:1", "Limit", "Negative"};
             return r[s];
         }},
        {"out", "OUTPUT", 25, {},
         [](int s) {
             const int d = s - 12;
             return (d > 0 ? QStringLiteral("+%1 dB") : QStringLiteral("%1 dB")).arg(d);
         }},
    }};
    return b;
}

QString bigLabel(const Big &b, int s) {
    if (!b.labels.isEmpty())
        return b.labels.value(s);
    switch (s) { // Output: -12 to +12 in whole dB
    case 0: return "-12";
    case 6: return "-6";
    case 12: return "0";
    case 18: return "+6";
    case 24: return "+12";
    default: return {};
    }
}

// A small continuous knob in the lower row.
struct Small {
    const char *key, *title;
    double min, max, step;
    QList<QPair<double, QString>> ticks;
    std::function<QString(double)> read;
};

const std::array<Small, 5> &smalls() {
    static const std::array<Small, 5> s{{
        {"mix", "MIX", 0, 100, 1, {{0, "DRY"}, {50, "50"}, {100, "WET"}},
         [](double v) { return QStringLiteral("%1 %").arg(v, 0, 'f', 0); }},
        {"headroom", "HEADROOM", 4, 24, 1, {{4, "4"}, {8, ""}, {12, "12"}, {16, ""}, {20, ""}, {24, "24"}},
         [](double v) { return QStringLiteral("%1 dB").arg(v, 0, 'f', 0); }},
        {"fold", "MONO FOLD", 0, 200, 5, {{0, "OFF"}, {50, ""}, {100, "100"}, {150, ""}, {200, "200"}},
         [](double v) { return v < 10 ? QStringLiteral("Off") : QStringLiteral("%1 Hz").arg(v, 0, 'f', 0); }},
        {"gain", "GAIN", -12, 12, 0.1, {{-12, "-12"}, {-6, ""}, {0, "0"}, {6, ""}, {12, "+12"}},
         [](double v) {
             const QString n = QString::number(v, 'f', 1);
             return (v >= 0 ? "+" + n : n) + " dB";
         }},
        {"shape", "SHAPE", 0, 100, 1, {{0, "0"}, {50, ""}, {100, "100"}},
         [](double v) { return QStringLiteral("%1 %").arg(v, 0, 'f', 0); }},
    }};
    return s;
}

// The switch column: key, label, the off and on words.
struct SwitchRow {
    const char *key, *name, *off, *on;
};
constexpr std::array<SwitchRow, SWITCHES> SWITCH_ROWS{{
    {"sc", "SC FILTER", "OFF", "HPF"},
    {"sat", "SATURATOR", "OFF", "ON"},
    {"detect", "DETECTION", "IND", "LINK"},
    {"ms", "STEREO", "L-R", "M-S"},
    {"os", "OVERSAMPLE", "2x", "4x"},
}};

// The angle (radians clockwise from straight up) for a knob at `t` (0..1).
double angle(double t) { return (std::clamp(t, 0.0, 1.0) - 0.5) * 1.5 * std::numbers::pi; }

QPointF polar(QPointF c, double r, double a) { return c + QPointF(std::sin(a), -std::cos(a)) * r; }

// ---- the meter

// The needle meter's scale: -20 to +3, a VU's spread.
double vuT(double db) {
    const double lo = std::pow(10.0, -20.0 / 20), hi = std::pow(10.0, 3.0 / 20);
    return std::clamp((std::pow(10.0, std::clamp(db, -40.0, 3.0) / 20) - lo) / (hi - lo), -0.03, 1.0);
}
QRectF vuFace(const QRectF &r) { return shrink(r, 7); }
QPointF vuPivot(const QRectF &r) {
    const QRectF f = vuFace(r);
    return {f.center().x(), f.bottom() + 6};
}
double vuRadius(const QRectF &r) { return vuFace(r).height() * 0.86; }
double vuAngle(double t) { return (t - 0.5) * 1.4; }

// ---- painting helpers

QFont sized(const QFont &base, double size) {
    QFont f = base;
    f.setPixelSize(std::max(7, static_cast<int>(std::lround(size))));
    return f;
}

// Text at `at`: its centre (centre) or its top left corner.
QSizeF put(QPainter &p, const QString &s, double size, const QColor &col, QPointF at, bool centre = false) {
    p.setFont(sized(p.font(), size));
    const QFontMetricsF fm(p.font());
    const QSizeF sz(fm.horizontalAdvance(s), fm.height());
    if (centre)
        at -= QPointF(sz.width() / 2, sz.height() / 2);
    p.setPen(col);
    p.drawText(QRectF(at, sz + QSizeF(1, 0)), Qt::AlignLeft | Qt::AlignTop, s);
    return sz;
}

QSizeF measure(const QPainter &p, const QString &s, double size) {
    const QFontMetricsF fm(sized(p.font(), size));
    return {fm.horizontalAdvance(s), fm.height()};
}

void line(QPainter &p, QPointF a, QPointF b, double w, const QColor &col) {
    p.setPen(QPen(col, w, Qt::SolidLine, Qt::RoundCap));
    p.drawLine(a, b);
}

void disc(QPainter &p, QPointF c, double r, const QColor &col) {
    p.setPen(Qt::NoPen);
    p.setBrush(col);
    p.drawEllipse(c, r, r);
}

void ring(QPainter &p, QPointF c, double r, double w, const QColor &col) {
    p.setPen(QPen(col, w));
    p.setBrush(Qt::NoBrush);
    p.drawEllipse(c, r, r);
}

void box(QPainter &p, const QRectF &r, double rad, const QColor &fill, double w = 0, const QColor &stroke = {}) {
    p.setPen(w > 0 ? QPen(stroke, w) : QPen(Qt::NoPen));
    p.setBrush(fill.isValid() ? QBrush(fill) : QBrush(Qt::NoBrush));
    p.drawRoundedRect(r, rad, rad);
}

void screw(QPainter &p, QPointF at, const Colors &c) {
    disc(p, at, 5, mix(c.raised, c.text, 0.25));
    ring(p, at, 5, 1, c.background);
    line(p, at + QPointF(-3, 2), at + QPointF(3, -2), 1.2, c.background);
}

void plate(QPainter &p, const QRectF &r, const Colors &c) { box(p, r, 6, alpha(c.raised, 200), 1, alpha(c.border, 160)); }

void knobBody(QPainter &p, QPointF cen, double r, const Colors &c) {
    disc(p, cen + QPointF(0, 2), r + 1, alpha(c.background, 160));
    disc(p, cen, r, mix(c.raised, c.background, 0.55));
    ring(p, cen, r, 1.5, mix(c.border, c.text, 0.25));
    disc(p, cen, r - r * 0.24, mix(c.raised, c.text, 0.10));
}

void knobPointer(QPainter &p, QPointF cen, double r, double t, const Colors &c) {
    const double a = angle(t);
    line(p, polar(cen, r * 0.25, a), polar(cen, r - 2, a), 3, c.accent);
    disc(p, polar(cen, r - 3, a), 2.2, c.accent);
}

double loudRowY(const QRectF &lr, int k) { return lr.top() + 18 + k * 38; }
double barX(const QRectF &lr, double db) {
    const double x0 = lr.left() + 56, x1 = lr.right() - 46;
    return x0 + (x1 - x0) * ((std::clamp(db, -40.0, 0.0) + 40) / 40);
}

// What the pointer is on.
struct Target {
    enum Kind { None, BigKnob, SmallKnob, Switch } kind = None;
    int k = -1;
    bool operator==(const Target &o) const { return kind == o.kind && k == o.k; }
};

// The panel: everything drawn, the knobs and switches handled here; the
// small knobs' value boxes are children placed under them.
class TubePanel : public QWidget {
public:
    TubePanel(FxModel *m, QWidget *parent) : QWidget(parent), m_model(m) {
        setFixedSize(static_cast<int>(W), static_cast<int>(H));
        setMouseTracking(true);
        connect(m, &FxModel::edited, this, [this] { update(); });
        connect(m, &FxModel::levelsChanged, this, [this] { update(); });
        // The value under each small knob, in a box: double-click it to type.
        for (int k = 0; k < 5; ++k) {
            const Small &s = smalls()[k];
            const int i = m->k(s.key);
            if (i < 0)
                continue;
            auto *vb = new ValueBox(s.min, s.max, false, s.read, this);
            vb->setBoxWidth(62);
            const QPointF at = smallCentre(k) + QPointF(0, SMALL_R + 20);
            vb->move(static_cast<int>(at.x() - 31), static_cast<int>(at.y() - 9));
            vb->setValue(m->values()[i]);
            const double step = s.step, lo = s.min, hi = s.max;
            connect(vb, &ValueBox::edited, m, [m, i, step, lo, hi](double v, bool final) {
                m->setAt(i, std::clamp(std::round(v / step) * step, lo, hi), final);
            });
            connect(m, &FxModel::edited, vb, [m, i, vb](int which, bool) {
                if (which == i || which < 0)
                    vb->setValue(m->values()[i]);
            });
        }
        m_clock.start();
        auto *t = new QTimer(this);
        t->setInterval(16);
        connect(t, &QTimer::timeout, this, &TubePanel::tick);
        t->start();
    }

protected:
    double val(const char *key) const { return m_model->get(QString::fromLatin1(key)); }
    double def(const char *key) const {
        const FxCtl *c = m_model->ctl(QString::fromLatin1(key));
        return c ? c->def : 0;
    }

    // Where the stepped knob `k` stands (0..steps-1).
    int bigPos(int k) const {
        const Big &b = bigs()[k];
        const double v = val(b.key);
        if (QLatin1String(b.key) == QLatin1String("out"))
            return std::clamp(static_cast<int>(std::lround(v)) + 12, 0, 24);
        return std::clamp(static_cast<int>(std::lround(std::max(0.0, v))), 0, b.steps - 1);
    }
    void setBig(int k, int pos, bool final) {
        const Big &b = bigs()[k];
        pos = std::clamp(pos, 0, b.steps - 1);
        const bool out = QLatin1String(b.key) == QLatin1String("out");
        m_model->setAt(m_model->k(b.key), out ? pos - 12 : pos, final);
    }
    void setSmall(int k, double v, bool final) {
        const Small &s = smalls()[k];
        v = std::clamp(std::round(v / s.step) * s.step, s.min, s.max);
        m_model->setAt(m_model->k(s.key), v, final);
    }

    // Mid-Side needs a stereo pair.
    bool live(int k) const { return QLatin1String(SWITCH_ROWS[k].key) != QLatin1String("ms") || m_channels == 2; }

    Target at(QPointF p) const {
        for (int k = 0; k < 6; ++k)
            if (centred(bigCentre(k), BIG_R * 2.4, BIG_R * 2.4).contains(p))
                return {Target::BigKnob, k};
        for (int k = 0; k < 5; ++k)
            if (centred(smallCentre(k), SMALL_R * 2.6, SMALL_R * 2.6).contains(p))
                return {Target::SmallKnob, k};
        for (int k = 0; k < SWITCHES; ++k)
            if (switchRect(k).adjusted(-4, -4, 4, 4).contains(p))
                return {Target::Switch, k};
        return {};
    }

    // ---- the meters: the effect's own reading, with ballistics

    // The loudest worked channel's input level, and the most gain
    // reduction on any channel (dB).
    bool worked(int c) const { return c >= 32 || !(m_reading.passed & (1u << c)); }
    double loudestInput() const {
        double v = -120;
        for (int c = 0; c < std::min(m_reading.channels, MAX_CH); ++c)
            if (worked(c))
                v = std::max(v, static_cast<double>(m_reading.inputDb.value(c, -120)));
        return v;
    }
    double mostGr() const {
        double v = 0;
        for (int c = 0; c < std::min(m_reading.channels, MAX_CH); ++c)
            if (worked(c))
                v = std::max(v, static_cast<double>(m_reading.grDb.value(c, 0)));
        return v;
    }

    void tick() {
        const double now = m_clock.elapsed() / 1000.0;
        const double dt = std::clamp(now - m_last, 0.001, 0.1);
        m_last = now;
        if (m_model->tubeMeter)
            m_reading = m_model->tubeMeter();
        // Not built yet: a stereo track is the likeliest.
        m_channels = m_reading.channels == 0 ? 2 : m_reading.channels;
        // No readings while the sound is stopped.
        const bool running = m_model->playing && m_reading.channels > 0;
        bool moving = false;
        const double kNeedle = 1 - std::exp(-dt / 0.09);
        // 0 on the meter is -18 dBFS (RMS) at the input; gain reduction
        // rests at 0 and swings down the scale.
        const double targets[2] = {running ? loudestInput() + 18 : -60, running ? -mostGr() : 0.0};
        for (int n = 0; n < 2; ++n) {
            const double target = vuT(targets[n]);
            const double before = m_needle[n];
            m_needle[n] += (target - m_needle[n]) * kNeedle;
            if (std::abs(m_needle[n] - before) > 0.0005 || std::abs(target - m_needle[n]) > 0.002)
                moving = true;
        }
        const double kBar = 1 - std::exp(-dt / 0.07);
        for (int c = 0; c < std::min(m_channels, MAX_CH); ++c) {
            const double t = running ? m_reading.grDb.value(c, 0) : 0.0;
            const double b = m_bars[c];
            m_bars[c] += (t - b) * kBar;
            if (std::abs(m_bars[c] - b) > 0.01)
                moving = true;
        }
        // The loudness and the peak with its hold.
        const double lufsT = running ? m_reading.lufs : -70, peakT = running ? m_reading.peakDb : -70;
        const double kl = 1 - std::exp(-dt / 0.12);
        const double lb = m_lufs, pb = m_peak;
        m_lufs += (std::max(lufsT, -70.0) - m_lufs) * kl;
        m_peak = std::max(peakT > m_peak ? peakT : m_peak - 24 * dt, -70.0);
        if (m_peak >= m_hold || now - m_holdAt > 1.5) {
            m_hold = m_peak;
            m_holdAt = now;
        }
        if (std::abs(m_lufs - lb) > 0.01 || std::abs(m_peak - pb) > 0.01 || m_hold > -69)
            moving = true;
        m_running = running;
        if ((moving || running) && isVisible())
            update();
    }

    // ---- painting

    void paintEvent(QPaintEvent *) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        const Colors c = Colors::of(palette());
        paintStatic(p, c);
        paintBadge(p, c);
        // The big knobs.
        for (int k = 0; k < 6; ++k) {
            const Big &b = bigs()[k];
            const QPointF cen = bigCentre(k);
            const int pos = bigPos(k);
            if (m_hover == Target{Target::BigKnob, k} || m_drag == Target{Target::BigKnob, k})
                ring(p, cen, BIG_R + 1.5, 1, alpha(c.accent, 120));
            knobPointer(p, cen, BIG_R, pos / double(b.steps - 1), c);
            const QString r = b.read(pos);
            put(p, r, 10, c.text, cen + QPointF(-measure(p, r, 10).width() / 2, BIG_R + 26));
        }
        // The small knobs.
        for (int k = 0; k < 5; ++k) {
            const Small &s = smalls()[k];
            const QPointF cen = smallCentre(k);
            if (m_hover == Target{Target::SmallKnob, k} || m_drag == Target{Target::SmallKnob, k})
                ring(p, cen, SMALL_R + 1.5, 1, alpha(c.accent, 120));
            const double v = std::clamp(val(s.key), s.min, s.max);
            knobPointer(p, cen, SMALL_R, (v - s.min) / (s.max - s.min), c);
        }
        // The switches.
        for (int k = 0; k < SWITCHES; ++k)
            paintSwitch(p, c, k);
        paintNeedles(p, c);
        paintStrip(p, c);
        paintLoudness(p, c);
    }

    // Everything that does not move.
    void paintStatic(QPainter &p, const Colors &c) {
        const QRectF full(0, 0, W, H);
        box(p, full, 8, mix(c.panel, c.background, 0.3));
        // Brushed bands across the face.
        constexpr int bands = 20;
        p.setPen(Qt::NoPen);
        for (int i = 0; i < bands; ++i) {
            const double bh = H / bands;
            p.fillRect(QRectF(6, i * bh, W - 12, bh), alpha(c.text, i % 2 == 0 ? 10 : 4));
        }
        box(p, shrink(full, 1), 8, QColor(), 2, c.border);
        for (QPointF s : {QPointF(12, 12), QPointF(W - 12, 12), QPointF(12, H - 12), QPointF(W - 12, H - 12)})
            screw(p, s, c);
        // The name plate.
        const QSizeF g = measure(p, "TUBE  MASTER", 18);
        const double gy = (HEAD_H - g.height()) / 2 + 2;
        put(p, "TUBE  MASTER", 18, c.text, {M, gy});
        const QSizeF sub = measure(p, tr("multichannel valve mastering compressor"), 11);
        put(p, tr("multichannel valve mastering compressor"), 11, c.dim,
            {M + g.width() + kGap, gy + (g.height() - sub.height()) / 2 + 1});
        for (const QRectF &r : {topLeft, topRight, botLeft, botRight})
            plate(p, r, c);
        // The circuit: six big knobs.
        for (int k = 0; k < 6; ++k) {
            const Big &b = bigs()[k];
            const QPointF cen = bigCentre(k);
            put(p, b.title, 10, c.dim, cen + QPointF(0, -BIG_R - 40), true);
            for (int s = 0; s < b.steps; ++s) {
                const double a = angle(s / double(b.steps - 1));
                const QString lab = bigLabel(b, s);
                const double r0 = lab.isEmpty() ? BIG_R + 4 : BIG_R + 3, r1 = lab.isEmpty() ? BIG_R + 7 : BIG_R + 8;
                line(p, polar(cen, r0, a), polar(cen, r1, a), lab.isEmpty() ? 1.0 : 1.6, c.dim);
                if (!lab.isEmpty()) {
                    const double size = lab.size() > 3 ? 8 : 9;
                    const double rr = BIG_R + 16 + (lab.size() > 2 ? 3 : 0);
                    put(p, lab, size, c.dim, polar(cen, rr, a), true);
                }
            }
            knobBody(p, cen, BIG_R, c);
        }
        // The lower circuit plate: small knobs and switches.
        for (int k = 0; k < 5; ++k) {
            const Small &s = smalls()[k];
            const QPointF cen = smallCentre(k);
            put(p, s.title, 9, c.dim, cen + QPointF(0, -SMALL_R - 26), true);
            for (const auto &[v, lab] : s.ticks) {
                const double a = angle((v - s.min) / (s.max - s.min));
                line(p, polar(cen, SMALL_R + 3, a), polar(cen, SMALL_R + 6, a), 1.2, c.dim);
                if (!lab.isEmpty())
                    put(p, lab, 8, c.dim, polar(cen, SMALL_R + 14, a), true);
            }
            knobBody(p, cen, SMALL_R, c);
        }
        // A rule between the knobs and the switches.
        const double rx = switchLabelX - kGap / 2.0;
        line(p, {rx, BOT_Y + kPad + 4}, {rx, BOT_Y + BOT_H - kPad - 4}, 1, alpha(c.border, 140));
        for (int k = 0; k < SWITCHES; ++k) {
            const QRectF s = switchRect(k);
            const QSizeF g2 = measure(p, SWITCH_ROWS[k].name, 8.5);
            put(p, SWITCH_ROWS[k].name, 8.5, c.dim, {switchLabelX + 2, s.center().y() - g2.height() / 2});
        }
        // The needle meter's face.
        const QRectF vr = vuRect();
        box(p, vr, 5, c.background, 1.5, mix(c.border, c.text, 0.2));
        const QRectF face = vuFace(vr);
        const QColor marker = Theme::instance()->colors().marker;
        box(p, face, 3, mix(marker, QColor(255, 246, 222), 0.62));
        // A soft glow from below, as if lit from behind.
        for (int i = 0; i < 5; ++i) {
            const double f = i / 5.0;
            box(p, QRectF(QPointF(face.left(), face.bottom() - face.height() * (0.25 + 0.15 * f)), face.bottomRight()), 3,
                alpha(marker, 14));
        }
        const QColor ink(40, 32, 24), red(190, 40, 30);
        const QPointF piv = vuPivot(vr);
        const double arcR = vuRadius(vr) - 30;
        QPainterPath arc, redArc;
        bool redStarted = false;
        for (int i = 0; i <= 48; ++i) {
            const double db = -20 + 23.0 * i / 48;
            const QPointF q = polar(piv, arcR, vuAngle(vuT(db)));
            if (db >= 0) {
                redStarted ? redArc.lineTo(q) : redArc.moveTo(q);
                redStarted = true;
            }
            i ? arc.lineTo(q) : arc.moveTo(q);
        }
        p.setBrush(Qt::NoBrush);
        p.setPen(QPen(ink, 1));
        p.drawPath(arc);
        p.setPen(QPen(red, 3));
        p.drawPath(redArc);
        const QList<QPair<double, QString>> scale{{-20, "20"}, {-10, "10"}, {-7, "7"}, {-5, "5"}, {-3, "3"}, {-2, ""},
                                                  {-1, ""},    {0, "0"},    {1, ""},   {2, ""},   {3, "+3"}};
        for (const auto &[db, lab] : scale) {
            const double a = vuAngle(vuT(db));
            const QColor col = db > 0 ? red : ink;
            line(p, polar(piv, arcR, a), polar(piv, arcR + 8, a), 1.2, col);
            if (!lab.isEmpty())
                put(p, lab, 9.5, col, polar(piv, arcR + 17, a), true);
        }
        // The legend: which needle is which.
        put(p, "IN", 10, ink, face.topLeft() + QPointF(8, 6));
        put(p, "GR", 10, red, {face.right() - 8 - measure(p, "GR", 10).width(), face.top() + 6});
        // The strip's well and the loudness box.
        for (const QRectF &r : {stripRect(), loudRect()})
            box(p, r, 4, c.background, 1, c.border);
        const QRectF lr = loudRect();
        const char *names[2] = {"LUFS M", "PEAK"};
        for (int k = 0; k < 2; ++k) {
            const double y = loudRowY(lr, k);
            put(p, names[k], 9, c.dim, {lr.left() + 8, y - 6});
            // Scale -40..0.
            for (int db : {-40, -30, -20, -14, -9, -6, -3, 0}) {
                const double x = barX(lr, db);
                line(p, {x, y + 9}, {x, y + 12}, 1, c.dim);
                if (k == 1 || db % 10 == 0 || db == -14)
                    put(p, QString::number(std::abs(db)), 7.5, alpha(c.dim, 200), {x, y + 18}, true);
            }
        }
    }

    // The header badge: what it runs on.
    void paintBadge(QPainter &p, const Colors &c) {
        const bool linked = val("detect") >= 0.5;
        int worked = 0;
        for (int ch = 0; ch < m_channels; ++ch)
            if (ch >= 32 || !(m_reading.passed & (1u << ch)))
                ++worked;
        QString s = layoutName(m_channels);
        if (m_channels > 2)
            s += QStringLiteral("  ·  %1 CIRCUITS").arg(worked);
        else if (m_channels == 2)
            s += QStringLiteral("  ·  2 CIRCUITS");
        else
            s += QStringLiteral("  ·  1 CIRCUIT");
        s += QStringLiteral("  ·  ") + (linked ? QStringLiteral("LINKED") : QStringLiteral("INDEPENDENT"));
        const QSizeF g = measure(p, s, 9.5);
        const QSizeF pad(8, 4);
        const QRectF r(QPointF(W - M - g.width() - pad.width() * 2, (HEAD_H - g.height()) / 2 - 2),
                       g + pad * 2);
        box(p, r, 4, alpha(c.accent, 30), 1, alpha(c.accent, 90));
        put(p, s, 9.5, c.accent, r.topLeft() + QPointF(pad.width(), pad.height()));
    }

    // A lit toggle: the left label when off, the right label when on;
    // greyed out when it does nothing here.
    void paintSwitch(QPainter &p, const Colors &c, int k) {
        const QRectF r = switchRect(k);
        const bool on = val(SWITCH_ROWS[k].key) >= 0.5;
        const bool isLive = live(k);
        const bool hot = m_hover == Target{Target::Switch, k} && isLive;
        const double rr = r.height() / 2;
        box(p, r, rr, c.background, 1, hot ? c.accent : c.border);
        const QRectF kn = on ? QRectF(r.right() - r.height(), r.top(), r.height(), r.height())
                             : QRectF(r.topLeft(), QSizeF(r.height(), r.height()));
        disc(p, kn.center(), r.height() / 2 - 1.5, mix(c.raised, c.text, isLive ? 0.45 : 0.15));
        // The lamp.
        const bool lit = on && isLive;
        const QPointF lamp(r.right() + 9, r.center().y());
        if (lit)
            disc(p, lamp, 6, alpha(c.accent, 50));
        disc(p, lamp, 3.5, lit ? c.accent : alpha(c.accent, 35));
        const QString lab = !isLive ? QStringLiteral("n/a") : QString::fromLatin1(on ? SWITCH_ROWS[k].on : SWITCH_ROWS[k].off);
        const QSizeF g = measure(p, lab, 8.5);
        put(p, lab, 8.5, lit ? c.text : c.dim, {lamp.x() + 8, r.center().y() - g.height() / 2});
    }

    void paintNeedles(QPainter &p, const Colors &c) {
        const QRectF vr = vuRect(), face = vuFace(vr);
        const QPointF piv = vuPivot(vr);
        const double rad = vuRadius(vr);
        const QColor cols[2] = {QColor(28, 22, 18), QColor(178, 34, 26)};
        p.save();
        p.setClipRect(face);
        // GR first, so the input needle sits on top.
        for (int n : {1, 0}) {
            const double a = vuAngle(m_needle[n]);
            line(p, polar(piv, 18, a), polar(piv, rad - 12, a), n == 0 ? 1.8 : 1.5, cols[n]);
        }
        p.restore();
        // The bezel's lower lip hides the pivot.
        p.fillRect(QRectF(QPointF(face.left(), face.bottom() - 8), face.bottomRight()), alpha(c.background, 110));
    }

    // The names the strip shows (mid and side when a stereo pair runs in
    // Mid-Side).
    QStringList channelNames() const {
        const int n = std::max(1, m_channels);
        if (m_reading.ms && n == 2)
            return {"M", "S"};
        return channelLabels(n);
    }

    // The per-channel strip.
    void paintStrip(QPainter &p, const Colors &c) {
        const QRectF inner = shrink(stripRect(), 6);
        const QStringList names = channelNames();
        const int n = std::min(m_channels, MAX_CH);
        if (n <= 2) {
            // One or two channels: readouts, big enough to read across
            // the room.
            put(p, "IN  /  GR", 8.5, c.dim, inner.topLeft());
            const int rows = std::max(1, n);
            const double rh = (inner.height() - 14) / rows;
            for (int ch = 0; ch < rows; ++ch) {
                const double y = inner.top() + 14 + rh * ch;
                const QString name = names.value(ch, "M");
                const QSizeF g = measure(p, name, 15);
                put(p, name, 15, c.accent, {inner.left(), y + (rh - g.height()) / 2});
                const QString input = m_running
                                          ? QString::number(std::max<double>(m_reading.inputDb.value(ch, -120), -99.0), 'f', 1)
                                          : QStringLiteral("--");
                const QSizeF gin = measure(p, input, 11);
                put(p, input, 11, c.text, {inner.right() - gin.width(), y + rh / 2 - gin.height() - 1});
                const QString gr =
                    m_bars[ch] < 0.05 ? QStringLiteral("0.0") : QStringLiteral("-%1").arg(m_bars[ch], 0, 'f', 1);
                put(p, gr, 11, QColor(214, 70, 52), {inner.right() - measure(p, gr, 11).width(), y + rh / 2 + 1});
            }
            return;
        }
        // A bed: one gain-reduction bar per channel, 0 to 20 dB.
        put(p, "GR  dB", 8.5, c.dim, inner.topLeft());
        const double top = inner.top() + 14;
        const double rh = std::min((inner.bottom() - top) / n, 18.0);
        constexpr double labW = 26;
        for (int ch = 0; ch < n; ++ch) {
            const double y = top + rh * ch;
            const QString name = names.value(ch, "?");
            const double size = std::clamp(rh * 0.62, 7.0, 9.5);
            const QSizeF g = measure(p, name, size);
            put(p, name, size, c.dim, {inner.left(), y + (rh - g.height()) / 2});
            const QRectF track(QPointF(inner.left() + labW, y + rh * 0.22), QPointF(inner.right(), y + rh * 0.78));
            box(p, track, 1.5, alpha(c.raised, 220));
            if (ch < 32 && (m_reading.passed & (1u << ch))) {
                const double ts = std::clamp(rh * 0.55, 6.5, 8.5);
                const QSizeF tg = measure(p, "thru", ts);
                put(p, "thru", ts, alpha(c.dim, 160), {track.left() + 3, track.center().y() - tg.height() / 2});
                continue;
            }
            const double f = std::clamp(m_bars[ch] / 20, 0.0, 1.0);
            if (f > 0.002)
                box(p, QRectF(track.topLeft(), QPointF(track.left() + track.width() * f, track.bottom())), 1.5,
                    mix(c.meterMid, c.meterHigh, f));
        }
    }

    void paintLoudness(QPainter &p, const Colors &c) {
        const QRectF lr = loudRect();
        const double vals[2] = {m_lufs, m_peak};
        for (int k = 0; k < 2; ++k) {
            const double v = vals[k];
            const double y = loudRowY(lr, k);
            const QRectF track(QPointF(barX(lr, -40), y - 4), QPointF(barX(lr, 0), y + 6));
            box(p, track, 2, alpha(c.raised, 220));
            if (v > -40) {
                const double t = (v + 40) / 40;
                const QColor col = v > -3      ? c.meterHigh
                                   : t > 0.65 ? mix(c.meterLow, c.meterMid, std::min(1.0, (t - 0.65) / 0.25))
                                              : c.meterLow;
                box(p, QRectF(track.topLeft(), QPointF(barX(lr, v), track.bottom())), 2, col);
            }
            if (k == 1 && m_hold > -40) {
                const double hx = barX(lr, m_hold);
                p.setPen(QPen(c.text, 2));
                p.drawLine(QPointF(hx, track.top()), QPointF(hx, track.bottom()));
            }
            const double shown = k == 0 ? v : m_hold;
            const QString s = shown <= -69 ? QStringLiteral("-inf") : QString::number(shown, 'f', 1);
            put(p, s, 11, c.text, {lr.right() - 8 - measure(p, s, 11).width(), y - 6});
        }
        // The most gain reduction, as a number.
        put(p, QStringLiteral("MAX GR  %1 dB").arg(m_running ? mostGr() : 0.0, 0, 'f', 1), 9, c.dim,
            {lr.left() + 8, lr.bottom() - 18});
    }

    // ---- gestures: drag up or right to turn, scroll to step,
    // double-click for the default

    void mousePressEvent(QMouseEvent *e) override {
        if (e->button() != Qt::LeftButton)
            return;
        const Target t = at(e->position());
        if (t.kind == Target::Switch) {
            if (live(t.k)) {
                const char *key = SWITCH_ROWS[t.k].key;
                m_model->set(key, val(key) >= 0.5 ? 0.0 : 1.0);
            }
            return;
        }
        if (t.kind == Target::None)
            return;
        m_drag = t;
        m_lastPos = e->position();
        m_acc = 0;
        m_moved = false;
        if (t.kind == Target::SmallKnob)
            m_raw = std::clamp(val(smalls()[t.k].key), smalls()[t.k].min, smalls()[t.k].max);
        update();
    }

    void mouseMoveEvent(QMouseEvent *e) override {
        if (m_drag.kind == Target::None) {
            const Target t = at(e->position());
            if (!(t == m_hover)) {
                m_hover = t;
                setCursor(t.kind == Target::None ? Qt::ArrowCursor
                          : t.kind == Target::Switch ? Qt::PointingHandCursor
                                                     : Qt::SizeVerCursor);
                update();
            }
            return;
        }
        const QPointF dd = e->position() - m_lastPos;
        m_lastPos = e->position();
        const double fine = (e->modifiers() & Qt::ShiftModifier) ? 0.2 : 1.0;
        const double d = (dd.x() - dd.y()) * fine;
        if (d == 0)
            return;
        if (m_drag.kind == Target::BigKnob) {
            // Pixels per step: stepped knobs click over every few pixels.
            const double per = std::clamp(160.0 / bigs()[m_drag.k].steps, 6.0, 22.0);
            m_acc += d / per;
            const double whole = std::trunc(m_acc);
            m_acc -= whole;
            if (whole != 0) {
                const int pos = bigPos(m_drag.k);
                const int to = std::clamp(pos + static_cast<int>(whole), 0, bigs()[m_drag.k].steps - 1);
                if (to != pos) {
                    setBig(m_drag.k, to, false);
                    m_moved = true;
                }
            }
        } else {
            // Continuous knobs move 1/200 of their range per pixel.
            const Small &s = smalls()[m_drag.k];
            m_raw = std::clamp(m_raw + d * (s.max - s.min) / 200, s.min, s.max);
            setSmall(m_drag.k, m_raw, false);
            m_moved = true;
        }
    }

    void mouseReleaseEvent(QMouseEvent *) override {
        if (m_drag.kind == Target::None)
            return;
        if (m_moved)
            m_model->release(m_model->k(m_drag.kind == Target::BigKnob ? bigs()[m_drag.k].key : smalls()[m_drag.k].key));
        m_drag = {};
        update();
    }

    void mouseDoubleClickEvent(QMouseEvent *e) override {
        const Target t = at(e->position());
        if (t.kind == Target::BigKnob) {
            m_drag = {};
            const Big &b = bigs()[t.k];
            m_model->set(b.key, def(b.key));
        } else if (t.kind == Target::SmallKnob) {
            m_drag = {};
            m_model->set(smalls()[t.k].key, def(smalls()[t.k].key));
        } else {
            mousePressEvent(e);
        }
    }

    void wheelEvent(QWheelEvent *e) override {
        const Target t = at(e->position());
        const int dir = e->angleDelta().y() > 0 ? 1 : e->angleDelta().y() < 0 ? -1 : 0;
        if (dir == 0 || (t.kind != Target::BigKnob && t.kind != Target::SmallKnob)) {
            e->ignore();
            return;
        }
        e->accept();
        if (t.kind == Target::BigKnob) {
            setBig(t.k, bigPos(t.k) + dir, true);
        } else {
            // The wheel moves one step (five on a fine knob).
            const Small &s = smalls()[t.k];
            const double steps = std::max(1.0, (s.max - s.min) / s.step);
            setSmall(t.k, val(s.key) + s.step * dir * (steps > 60 ? 5 : 1), true);
        }
    }

    void leaveEvent(QEvent *) override {
        m_hover = {};
        update();
    }

    bool event(QEvent *e) override {
        if (e->type() == QEvent::ToolTip) {
            auto *h = static_cast<QHelpEvent *>(e);
            const Target t = at(h->pos());
            QString tip;
            if (t.kind == Target::Switch) {
                const QLatin1String key(SWITCH_ROWS[t.k].key);
                if (key == QLatin1String("sc"))
                    tip = tr("Sidechain filter: the detector ignores the deep bass, so it does not pump");
                else if (key == QLatin1String("sat"))
                    tip = tr("An extra soft clipper after the gain cell (Shape sets its drive)");
                else if (key == QLatin1String("detect"))
                    tip = tr("Independent: each channel compresses on its own.\nLinked: every channel follows the "
                             "loudest, so the image holds still");
                else if (key == QLatin1String("ms"))
                    tip = live(t.k) ? tr("Run the two circuits on the mid and side of the stereo pair")
                                    : tr("Mid-Side works on a stereo pair only");
                else
                    tip = tr("Oversampling for the valve and saturator (changes the latency)");
            }
            if (tip.isEmpty())
                QToolTip::hideText();
            else
                QToolTip::showText(h->globalPos(), tip, this);
            return true;
        }
        return QWidget::event(e);
    }

private:
    FxModel *m_model;
    Target m_hover, m_drag;
    QPointF m_lastPos;
    double m_acc = 0, m_raw = 0;
    bool m_moved = false;
    // The meters and their ballistics.
    QElapsedTimer m_clock;
    double m_last = 0;
    double m_needle[2] = {vuT(-60), vuT(0)};
    double m_bars[MAX_CH] = {};
    FxTubeReading m_reading;
    int m_channels = 2;
    double m_lufs = -70, m_peak = -70, m_hold = -70, m_holdAt = 0;
    bool m_running = false;
};

} // namespace

QWidget *tubeMaster(FxModel *m, QWidget *parent) {
    for (const char *key : {"in", "thr", "att", "rel", "ratio", "out", "sc", "detect", "ms", "mix", "headroom", "fold",
                            "gain", "sat", "shape", "os"})
        if (!m->has(QString::fromLatin1(key)))
            return nullptr;
    return new TubePanel(m, parent);
}

} // namespace Fx::Panels
