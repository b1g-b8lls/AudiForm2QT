// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.
// Ported from AudiForm 2's app/src/fx_windows (filters.rs),
// © The Audiform2 contributors, GPL-3.0-or-later.
//
// The filters' faces.
//
// The Curve EQ, Precision Filter and Hum Cut: their response curve, 20 Hz
// to 20 kHz evenly in pitch, over the dial columns. The level range is
// ±24 dB, opened out to fit the effect's gain controls and deep cuts.
// The Curve EQ's eight points sit on the curve: drag one left and right
// for its frequency, up and down for its gain.
//
// The Notch Filter: its response with a numbered marker per notch. Drag
// a marker left and right for its frequency, up and down for its depth;
// double-click it to switch that notch on or off. Below, a column per
// notch (frequency, depth and its switch), then the width all the
// notches share. Every drag is one undo step.
//
// The curves are worked out from the effects' own sections (the bridge's
// fx_response), so what is drawn is what is heard, and only again when a
// value changes.
#include "fx/panels/Panels.h"

#include <QGraphicsOpacityEffect>
#include <QHBoxLayout>
#include <QHelpEvent>
#include <QLabel>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QToolTip>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>
#include <functional>
#include <utility>
#include <vector>

#include "af2_bridge_cxx/lib.h"
#include "fx/FxFaces.h"
#include "fx/FxModel.h"
#include "fx/FxParts.h"
#include "fx/FxWidgets.h"
#include "rust/cxx.h"

namespace Fx::Panels {

namespace {

constexpr double kLow = 20.0, kHigh = 20000.0;

QFont px(const QFont &base, double size) {
    QFont f = base;
    f.setPixelSize(std::max(7, static_cast<int>(std::lround(size))));
    return f;
}

// Text placed by one of its corners, edges or its centre at `at`.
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

// "940 Hz", "1.25 kHz", "12.5 kHz".
QString hzText(double hz) {
    if (hz >= 1000) {
        QString s = QString::number(hz / 1000, 'f', hz >= 10000 ? 1 : 2);
        while (s.endsWith('0'))
            s.chop(1);
        if (s.endsWith('.'))
            s.chop(1);
        return s + QStringLiteral(" kHz");
    }
    return QString::number(std::round(hz)) + QStringLiteral(" Hz");
}

QString notchKey(int i, const char *what) { return QStringLiteral("n%1_%2").arg(i + 1).arg(QLatin1String(what)); }
constexpr int kNotches = 6;

// The frequencies of the notches the effect cuts, if any.
std::vector<double> centres(const FxModel *m) {
    std::vector<double> out;
    if (m->id() == QLatin1String("af.hum_cut")) {
        const double base = std::lround(m->get("mains")) == 1 ? 50.0 : 60.0;
        const int n = std::max(1, static_cast<int>(std::lround(m->get("harmonics"))));
        for (int k = 1; k <= n; ++k)
            if (base * k <= kHigh)
                out.push_back(base * k);
    } else if (m->id() == QLatin1String("af.notch")) {
        for (int i = 0; i < kNotches; ++i)
            if (m->on(notchKey(i, "on")))
                out.push_back(m->get(notchKey(i, "freq")));
    }
    return out;
}

// The effect's response at `n` frequencies evenly in pitch (and on each
// notch's own frequency, so a narrow one shows its full depth), kept
// until a value changes.
class Response {
public:
    const std::vector<std::pair<double, double>> &at(const FxModel *m, int n) {
        if (m_n == n && m_rate == m->rate && m_vals == m->values())
            return m_pts;
        m_n = n;
        m_rate = m->rate;
        m_vals = m->values();
        std::vector<double> freqs;
        freqs.reserve(n + kNotches * 2);
        for (int i = 0; i < n; ++i)
            freqs.push_back(kLow * std::pow(kHigh / kLow, i / double(n - 1)));
        for (double f : centres(m))
            freqs.push_back(f);
        std::sort(freqs.begin(), freqs.end());
        const std::vector<float> v(m_vals.begin(), m_vals.end());
        const QByteArray id = m->id().toUtf8();
        const rust::Vec<double> r = af2::fx_response(rust::Str(id.constData(), static_cast<size_t>(id.size())),
                                                     rust::Slice<const float>(v.data(), v.size()),
                                                     static_cast<uint32_t>(std::max(8000, m->rate)),
                                                     rust::Slice<const double>(freqs.data(), freqs.size()));
        m_pts.clear();
        if (r.size() == freqs.size())
            for (size_t i = 0; i < freqs.size(); ++i)
                m_pts.emplace_back(freqs[i], std::clamp(r[i], -120.0, 40.0));
        return m_pts;
    }

private:
    int m_n = 0, m_rate = 0;
    QList<float> m_vals;
    std::vector<std::pair<double, double>> m_pts;
};

// A small lit button (upstream's widgets::button: a one-item stepped
// switch).
class Button : public QWidget {
public:
    Button(const QString &label, QWidget *parent) : QWidget(parent), m_label(label) {
        const QFontMetrics fm(px(font(), 11.5));
        setFixedSize(fm.horizontalAdvance(label) + 18, 22);
        setCursor(Qt::PointingHandCursor);
    }
    void setLit(bool on) {
        if (on != m_on) {
            m_on = on;
            update();
        }
    }
    std::function<void()> clicked;

protected:
    void paintEvent(QPaintEvent *) override {
        QPainter p(this);
        const Colors c = Colors::of(palette());
        const QRect r = rect().adjusted(0, 0, -1, -1);
        const bool on = m_on && isEnabled();
        p.fillRect(r, on ? alpha(c.accent, 55) : underMouse() && isEnabled() ? mix(c.raised, c.text, 0.10) : c.well);
        p.setPen(on ? c.accent : alpha(c.border, 220));
        p.drawRect(r);
        if (on) {
            p.setPen(QPen(c.accent, 2));
            p.drawLine(r.left() + 4, r.bottom() - 2, r.right() - 4, r.bottom() - 2);
        }
        p.setFont(px(font(), 11.5));
        p.setPen(!isEnabled() ? c.dim : on ? c.accent : c.text);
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
    bool m_on = false;
};

// A value box for control `key`, following it and setting it.
ValueBox *boundBox(FxModel *m, const QString &key, int width, QWidget *parent) {
    const int k = m->k(key);
    if (k < 0)
        return nullptr;
    const FxCtl c = m->ctls()[k];
    const QString unit = c.unit;
    auto *box = new ValueBox(
        c.min, c.max, c.log, [unit](double v) { return unit == QLatin1String("Hz") ? hzText(v) : fmtUnit(v, unit); },
        parent);
    box->setObjectName(QStringLiteral("Box:") + key);
    box->setBoxWidth(width);
    box->setValue(m->values()[k]);
    QObject::connect(box, &ValueBox::edited, m, [m, k](double v, bool final) { m->setAt(k, v, final); });
    QObject::connect(m, &FxModel::edited, box, [m, k, box](int which, bool) {
        if (which == k || which < 0)
            box->setValue(m->values()[k]);
    });
    return box;
}

// A muted line of text.
QLabel *dimLabel(const QString &s, double size, QWidget *parent) {
    auto *l = new QLabel(s, parent);
    l->setFont(px(l->font(), size));
    l->setForegroundRole(QPalette::PlaceholderText);
    return l;
}

// ------------------------------------------------------------ response graph

// The response graph's height, plot plus the frequency labels under it.
constexpr int kRespH = 170;
// Room under the plot for the frequency labels.
constexpr int kRespLabels = 13;
// How many points the drawn curve is sampled at.
constexpr int kRespPoints = 360;
// The level range before anything widens it.
constexpr double kSpanDb = 24.0;
// How far the effect's own controls may open the range.
constexpr double kCeilDb = 40.0, kFloorDb = -60.0;

// The level range (bottom, top) in dB for this effect and curve.
std::pair<double, double> levelSpan(const FxModel *m, const std::vector<std::pair<double, double>> &curve) {
    double top = kSpanDb, bottom = -kSpanDb;
    for (const FxCtl &c : m->ctls()) {
        if (c.hidden || c.unit != QLatin1String("dB"))
            continue;
        top = std::max(top, std::min(std::max(c.max, c.min), kCeilDb));
        bottom = std::min(bottom, std::max(std::min(c.min, c.max), kFloorDb));
    }
    double deepest = 0.0;
    for (const auto &pt : curve)
        deepest = std::min(deepest, pt.second);
    bottom = std::min(bottom, std::max(deepest, kFloorDb));
    return {std::floor(bottom / 6.0) * 6.0, top};
}

// The response curve over the dial columns, with a handle per point on
// the Curve EQ.
class ResponseGraph : public QWidget {
public:
    ResponseGraph(FxModel *m, QWidget *parent)
        : QWidget(parent), m_model(m), m_points(m->id() == QLatin1String("af.curve_eq")) {
        setMinimumWidth(kMinW);
        setFixedHeight(kRespH);
        setMouseTracking(true);
        connect(m, &FxModel::edited, this, [this] { update(); });
    }

protected:
    Plot plot() {
        const auto span = levelSpan(m_model, m_resp.at(m_model, kRespPoints));
        Plot pl;
        pl.rect = QRectF(0.5, 0.5, width() - 1.0, height() - kRespLabels - 0.5);
        pl.yLo = span.first;
        pl.yHi = span.second;
        return pl;
    }
    static QString freqKey(int n) { return QStringLiteral("p%1_freq").arg(n + 1); }
    static QString gainKey(int n) { return QStringLiteral("p%1_gain").arg(n + 1); }
    QPointF spot(const Plot &pl, int n) const {
        return {pl.x(m_model->get(freqKey(n))), pl.y(m_model->get(gainKey(n)))};
    }
    int hit(const QPointF &pos) {
        if (!m_points)
            return -1;
        const Plot pl = plot();
        for (int n = 7; n >= 0; --n) {
            const QPointF d = pos - spot(pl, n);
            if (std::abs(d.x()) <= 8 && std::abs(d.y()) <= 8)
                return n;
        }
        return -1;
    }

    void paintEvent(QPaintEvent *) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        const Colors c = Colors::of(palette());
        const Plot pl = plot();
        const QRectF r = pl.rect;
        backdrop(p, r, c);
        const QPen faint(alpha(c.grid, 60), 1), strong(alpha(c.grid, 150), 1);
        p.setFont(px(font(), 9));
        for (double hz : {100.0, 1000.0, 10000.0}) {
            const double x = pl.x(hz);
            p.setPen(faint);
            p.drawLine(QPointF(x, r.top()), QPointF(x, r.bottom()));
            p.setPen(c.dim);
            text(p, QPointF(x, r.bottom() + 2), Qt::AlignHCenter | Qt::AlignTop,
                 hz >= 1000 ? QString::number(hz / 1000) + 'k' : QString::number(hz));
        }
        for (double db : {pl.yHi, 12.0, 0.0, -12.0, pl.yLo}) {
            const double y = pl.y(db);
            p.setPen(db == 0.0 ? strong : faint);
            p.drawLine(QPointF(r.left(), y), QPointF(r.right(), y));
        }
        const auto &resp = m_resp.at(m_model, kRespPoints);
        if (resp.size() > 1) {
            QPainterPath line;
            for (size_t i = 0; i < resp.size(); ++i) {
                const QPointF q(pl.x(resp[i].first), pl.y(resp[i].second));
                i ? line.lineTo(q) : line.moveTo(q);
            }
            p.setBrush(Qt::NoBrush);
            p.setPen(QPen(c.accent, 2, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
            p.drawPath(line);
        }
        if (!m_points)
            return;
        for (int n = 0; n < 8; ++n) {
            const QPointF s = spot(pl, n);
            if (m_grabbed == n) {
                p.setBrush(c.accent);
                p.setPen(QPen(QColor(0, 0, 0, 170), 1));
                p.drawEllipse(s, 5.5, 5.5);
            } else {
                p.setBrush(c.well);
                p.setPen(QPen(m_pointed == n ? c.accent : c.text, 1.5));
                p.drawEllipse(s, 4.5, 4.5);
            }
        }
        const int n = m_grabbed >= 0 ? m_grabbed : m_pointed;
        if (n >= 0) {
            const double hz = m_model->get(freqKey(n)), db = m_model->get(gainKey(n));
            const QString t = QStringLiteral("Point %1 · %2 · %3 dB")
                                  .arg(n + 1)
                                  .arg(hzText(hz), (db >= 0 ? QStringLiteral("+") : QString()) +
                                                       QString::number(db, 'f', 1));
            tag(p, spot(pl, n), t, c, r);
        }
    }

    void mousePressEvent(QMouseEvent *e) override {
        if (e->button() != Qt::LeftButton)
            return;
        m_grabbed = hit(e->position());
        if (m_grabbed >= 0) {
            setCursor(Qt::ClosedHandCursor);
            update();
        }
    }
    void mouseMoveEvent(QMouseEvent *e) override {
        if (m_grabbed >= 0 && (e->buttons() & Qt::LeftButton)) {
            const Plot pl = plot();
            const double hz = std::round(pl.hz(e->position().x()));
            const double db = std::round(pl.value(e->position().y()) * 10) / 10;
            m_model->setLive(freqKey(m_grabbed), hz);
            m_model->setLive(gainKey(m_grabbed), db);
            return;
        }
        const int n = hit(e->position());
        if (n != m_pointed) {
            m_pointed = n;
            setCursor(n >= 0 ? Qt::OpenHandCursor : Qt::ArrowCursor);
            update();
        }
    }
    void mouseReleaseEvent(QMouseEvent *e) override {
        if (m_grabbed < 0)
            return;
        m_model->release(m_model->k(gainKey(m_grabbed)));
        m_grabbed = -1;
        m_pointed = hit(e->position());
        setCursor(m_pointed >= 0 ? Qt::OpenHandCursor : Qt::ArrowCursor);
        update();
    }
    void mouseDoubleClickEvent(QMouseEvent *e) override { mousePressEvent(e); }
    void leaveEvent(QEvent *) override {
        if (m_pointed >= 0) {
            m_pointed = -1;
            update();
        }
    }

private:
    FxModel *m_model;
    bool m_points;
    Response m_resp;
    int m_grabbed = -1, m_pointed = -1;
};

QWidget *graphed(FxModel *m, QWidget *parent) {
    auto *face = new QWidget(parent);
    face->setObjectName("FilterFace");
    auto *v = new QVBoxLayout(face);
    v->setContentsMargins(0, 0, 0, 0);
    v->setSpacing(kGapS);
    auto *g = new ResponseGraph(m, face);
    g->setObjectName("FilterResponse");
    v->addWidget(g);
    v->addWidget(columns(m, face));
    return face;
}

// ------------------------------------------------------------ Notch Filter

struct Tick {
    double f;
    QString label; // empty: none
    bool major;
};

// The frequency ruler's lines: every 1 to 9 step of each decade, with a
// label where there is room; 100 Hz, 1 kHz and 10 kHz are major.
QList<Tick> freqTicks(double width) {
    QList<Tick> out;
    double last = -1e9;
    for (double decade : {10.0, 100.0, 1000.0, 10000.0}) {
        for (int k = 1; k <= 9; ++k) {
            const double f = decade * k;
            if (f < kLow || f > kHigh)
                continue;
            const double x = std::log(f / kLow) / std::log(kHigh / kLow) * width;
            const bool major = k == 1 && decade >= 100.0;
            const QString t = f == kLow ? QStringLiteral("Hz")
                              : f >= 1000 ? QString::number(f / 1000) + 'k'
                                          : QString::number(f);
            const bool ends = f == kLow || f == kHigh;
            const double room = major || ends ? 0.0 : 20.0 + t.size() * 2.0;
            const bool fits = x <= width - 14.0 + (f == kHigh ? 14.0 : 0.0);
            QString label;
            if (x - last >= room && fits) {
                label = t;
                last = x;
            }
            out.push_back({f, label, major});
        }
    }
    return out;
}

constexpr int kNotchW = 520, kNotchH = 220;
constexpr double kNotchTop = 6.0, kNotchBottom = -66.0;

class NotchGraph : public QWidget {
public:
    explicit NotchGraph(FxModel *m, QWidget *parent) : QWidget(parent), m_model(m) {
        setFixedSize(kNotchW, kNotchH);
        setMouseTracking(true);
        connect(m, &FxModel::edited, this, [this] { update(); });
    }

protected:
    Plot plot() const {
        Plot pl;
        pl.rect = QRectF(6, 10, kNotchW - 6 - 34, kNotchH - 10 - 18);
        pl.yLo = kNotchBottom;
        pl.yHi = kNotchTop;
        return pl;
    }
    QPointF at(const Plot &pl, int i) const {
        const bool on = m_model->on(notchKey(i, "on"));
        return {pl.x(m_model->get(notchKey(i, "freq"))), pl.y(on ? m_model->get(notchKey(i, "depth")) : 0.0)};
    }
    int hit(const QPointF &pos) const {
        const Plot pl = plot();
        for (int i = kNotches - 1; i >= 0; --i) {
            const QPointF d = pos - at(pl, i);
            if (std::abs(d.x()) <= 10 && std::abs(d.y()) <= 10)
                return i;
        }
        return -1;
    }

    void paintEvent(QPaintEvent *) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        const Colors c = Colors::of(palette());
        const Plot pl = plot();
        const QRectF r = pl.rect, all(rect());
        backdrop(p, r, c);
        const QPen faint(alpha(c.grid, 40), 1), major(alpha(c.grid, 90), 1), zero(alpha(c.grid, 190), 1);
        const QColor faintText = mix(c.panel, c.dim, 0.75);
        p.setFont(px(font(), 9));
        for (const Tick &t : freqTicks(r.width())) {
            const double x = pl.x(t.f);
            p.setPen(t.major ? major : faint);
            p.drawLine(QPointF(x, r.top()), QPointF(x, r.bottom()));
            if (t.label.isEmpty())
                continue;
            const Qt::Alignment a = t.f == kLow    ? Qt::AlignLeft
                                    : t.f == kHigh ? Qt::AlignRight
                                                   : Qt::AlignHCenter;
            p.setPen(t.major ? c.dim : faintText);
            text(p, QPointF(x, all.bottom() - 3), a | Qt::AlignBottom, t.label);
        }
        for (double d : {0.0, -12.0, -24.0, -36.0, -48.0, -60.0}) {
            p.setPen(d == 0.0 ? zero : faint);
            p.drawLine(QPointF(r.left(), pl.y(d)), QPointF(r.right(), pl.y(d)));
            p.setPen(faintText);
            text(p, QPointF(r.right() + 4, pl.y(d)), Qt::AlignLeft | Qt::AlignVCenter, QString::number(d));
        }
        text(p, QPointF(r.right() + 4, all.bottom() - 3), Qt::AlignLeft | Qt::AlignBottom, QStringLiteral("dB"));

        const auto &resp = m_resp.at(m_model, 400);
        if (resp.size() > 1) {
            QPainterPath line;
            for (size_t i = 0; i < resp.size(); ++i) {
                const QPointF q(pl.x(resp[i].first), pl.y(resp[i].second));
                i ? line.lineTo(q) : line.moveTo(q);
            }
            p.save();
            p.setClipRect(r);
            p.setBrush(Qt::NoBrush);
            p.setPen(QPen(c.accent, 2, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
            p.drawPath(line);
            p.restore();
        }
        const int active = m_drag ? m_active : -1;
        const int hot = active >= 0 ? active : m_hover;
        for (int i = 0; i < kNotches; ++i) {
            const bool on = m_model->on(notchKey(i, "on"));
            const QPointF q = at(pl, i);
            if (on) {
                QPen dash(alpha(c.text, 50), 1);
                dash.setDashPattern({2, 2});
                p.setPen(dash);
                p.drawLine(QPointF(q.x(), pl.y(0)), q);
            }
            const QRectF sq(q.x() - 5, q.y() - 5, 10, 10);
            p.setRenderHint(QPainter::Antialiasing, false);
            if (on) {
                p.setBrush(active == i ? c.accent : mix(c.raised, c.text, 0.95));
                p.setPen(QPen(QColor(0, 0, 0, 200), 1));
            } else {
                p.setBrush(Qt::NoBrush);
                p.setPen(QPen(alpha(c.text, 150), 1));
            }
            p.drawRect(sq);
            p.setRenderHint(QPainter::Antialiasing, true);
            p.setFont(px(font(), 10));
            p.setPen(c.text);
            text(p, q + QPointF(0, 7), Qt::AlignHCenter | Qt::AlignTop, QString::number(i + 1));
        }
        if (hot >= 0) {
            QStringList parts{QStringLiteral("Notch %1").arg(hot + 1), hzText(m_model->get(notchKey(hot, "freq"))),
                              QString::number(m_model->get(notchKey(hot, "depth")), 'f', 1) + QStringLiteral(" dB")};
            if (!m_model->on(notchKey(hot, "on")))
                parts << QStringLiteral("off");
            tag(p, at(pl, hot), parts.join(QStringLiteral(" · ")), c, all);
        }
    }

    void mousePressEvent(QMouseEvent *e) override {
        if (e->button() != Qt::LeftButton)
            return;
        m_active = hit(e->position());
        m_press = e->position();
        m_drag = false;
    }
    void mouseMoveEvent(QMouseEvent *e) override {
        if (m_active >= 0 && (e->buttons() & Qt::LeftButton)) {
            if (!m_drag && QLineF(m_press, e->position()).length() < 2)
                return;
            m_drag = true;
            const Plot pl = plot();
            const double hz = std::round(pl.hz(e->position().x()));
            const double db = std::round(pl.value(e->position().y()) * 2) / 2;
            m_model->setLive(notchKey(m_active, "freq"), hz);
            m_model->setLive(notchKey(m_active, "depth"), db);
            return;
        }
        const int h = hit(e->position());
        if (h != m_hover) {
            m_hover = h;
            setCursor(h >= 0 ? Qt::SizeAllCursor : Qt::ArrowCursor);
            update();
        }
    }
    void mouseReleaseEvent(QMouseEvent *) override {
        if (m_drag)
            m_model->release(m_model->k(notchKey(m_active, "depth")));
        m_drag = false;
        m_active = -1;
        update();
    }
    void mouseDoubleClickEvent(QMouseEvent *e) override {
        m_drag = false;
        m_active = -1;
        const int i = hit(e->position());
        if (i >= 0) {
            const QString key = notchKey(i, "on");
            m_model->set(key, m_model->on(key) ? 0.0 : 1.0);
        }
    }
    void leaveEvent(QEvent *) override {
        if (m_hover >= 0) {
            m_hover = -1;
            update();
        }
    }

private:
    FxModel *m_model;
    Response m_resp;
    int m_active = -1, m_hover = -1;
    bool m_drag = false;
    QPointF m_press;
};

// A thin line across the face.
class Rule : public QWidget {
public:
    Rule(int w, QWidget *parent) : QWidget(parent) { setFixedSize(w, 1); }

protected:
    void paintEvent(QPaintEvent *) override {
        QPainter p(this);
        p.fillRect(rect(), alpha(Colors::of(palette()).border, 230));
    }
};

} // namespace

QWidget *curveEq(FxModel *m, QWidget *parent) { return graphed(m, parent); }

QWidget *precision(FxModel *m, QWidget *parent) { return graphed(m, parent); }

QWidget *hum(FxModel *m, QWidget *parent) { return graphed(m, parent); }

QWidget *notch(FxModel *m, QWidget *parent) {
    if (!m->has("width") || !m->has(notchKey(0, "freq")))
        return nullptr;
    auto *face = new QWidget(parent);
    face->setObjectName("NotchFace");
    auto *v = new QVBoxLayout(face);
    v->setContentsMargins(0, 0, 0, 0);
    v->setSpacing(0);
    auto *graph = new NotchGraph(m, face);
    graph->setObjectName("NotchGraph");
    v->addWidget(graph);
    v->addSpacing(kGapS);

    // The table: a column per notch.
    constexpr int head = 74, gap = 2;
    const int col = (kNotchW - head - gap * kNotches) / kNotches;
    const char *rows[3] = {"Frequency", "Depth", "Notch"};
    for (int row = 0; row < 3; ++row) {
        auto *h = new QHBoxLayout;
        h->setContentsMargins(0, 0, 0, 0);
        h->setSpacing(gap);
        QLabel *name = dimLabel(QObject::tr(rows[row]), 11, face);
        name->setFixedSize(head, 22);
        name->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
        name->setContentsMargins(0, 0, 6, 0);
        h->addWidget(name);
        for (int i = 0; i < kNotches; ++i) {
            const QString on = notchKey(i, "on");
            const int kOn = m->k(on);
            auto *cell = new QWidget(face);
            cell->setFixedSize(col, 22);
            auto *ch = new QHBoxLayout(cell);
            ch->setContentsMargins(0, 0, 0, 0);
            if (row < 2) {
                ValueBox *box = boundBox(m, notchKey(i, row == 0 ? "freq" : "depth"), col, cell);
                ch->addWidget(box, 0, Qt::AlignCenter);
                // A notch that is off: its values dimmed (still there to set).
                auto *fade = new QGraphicsOpacityEffect(box);
                box->setGraphicsEffect(fade);
                auto sync = [m, kOn, fade](int which, bool) {
                    if (which == kOn || which < 0)
                        fade->setOpacity(m->values()[kOn] >= 0.5f ? 1.0 : 0.45);
                };
                QObject::connect(m, &FxModel::edited, fade, sync);
                sync(-1, true);
            } else {
                auto *b = new Button(QString::number(i + 1), cell);
                b->setObjectName(QStringLiteral("NotchOn:%1").arg(i + 1));
                ch->addWidget(b, 0, Qt::AlignCenter);
                b->clicked = [m, on] { m->set(on, m->on(on) ? 0.0 : 1.0); };
                auto sync = [m, kOn, b, i](int which, bool) {
                    if (which == kOn || which < 0) {
                        const bool lit = m->values()[kOn] >= 0.5f;
                        b->setLit(lit);
                        b->setToolTip(QStringLiteral("Notch %1: %2").arg(i + 1).arg(lit ? QObject::tr("on")
                                                                                       : QObject::tr("off")));
                    }
                };
                QObject::connect(m, &FxModel::edited, b, sync);
                sync(-1, true);
            }
            h->addWidget(cell);
        }
        h->addStretch(1);
        v->addLayout(h);
        if (row < 2)
            v->addSpacing(4);
    }

    // The width all of them share.
    v->addSpacing(kGapS / 2);
    v->addWidget(new Rule(kNotchW, face));
    v->addSpacing(6);
    auto *wrow = new QWidget(face);
    wrow->setFixedWidth(kNotchW);
    auto *wh = new QHBoxLayout(wrow);
    wh->setContentsMargins(0, 0, 0, 0);
    wh->setSpacing(8);
    wh->addStretch(1);
    wh->addWidget(dimLabel(QObject::tr("Width (Q), all notches:"), 11, wrow));
    wh->addWidget(boundBox(m, QStringLiteral("width"), 80, wrow));
    wh->addWidget(dimLabel(QObject::tr("Higher is narrower."), 11, wrow));
    wh->addStretch(1);
    v->addWidget(wrow);
    return face;
}

} // namespace Fx::Panels
