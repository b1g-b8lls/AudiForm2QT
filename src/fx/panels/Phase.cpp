// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.
// Ported from AudiForm 2's app/src/fx_windows (phase.rs) and the curve of
// crates/af2-fx/src/effects/phase_curve.rs (curve_at),
// © The Audiform2 contributors, GPL-3.0-or-later.
//
// The Phase Curve's graph editor, after the lead's Audiform window:
// frequency across (logarithmic or linear, 20 Hz to 20 kHz), the phase
// turn up and down (±180° or ±360°). Drag a point to move it; click the
// curve or empty space to add one (up to sixteen); right-click or
// double-click a point to remove it (two always stay). Below: Spline,
// Reset, the scale, range, channel and FFT size. Each change is one undo
// step.
//
// The curve is worked out with the effect's own curve_at (ported below),
// so what is drawn is what is heard.
#include "fx/panels/Panels.h"

#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QMouseEvent>
#include <QPainter>
#include <QSettings>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>
#include <functional>
#include <utility>
#include <vector>

#include "fx/FxModel.h"
#include "fx/FxParts.h"
#include "fx/FxWidgets.h"

namespace Fx::Panels {

namespace {

constexpr int kMaxPoints = 16;

// Where unused points start (as the effect's own defaults).
constexpr double kSpread[kMaxPoints] = {20.0,  20000.0, 100.0, 500.0, 1000.0, 2000.0, 5000.0, 10000.0,
                                        50.0,  200.0,   300.0, 700.0, 1500.0, 3000.0, 7000.0, 15000.0};

QString freqKey(int i) { return QStringLiteral("p%1_freq").arg(i + 1); }
QString phaseKey(int i) { return QStringLiteral("p%1_phase").arg(i + 1); }

// Where the scale choice is kept between windows and runs.
const char *const kScaleSetting = "effects/phaseCurveLinear";

// A point in use: its index, Hz and degrees.
struct Pt {
    int i;
    double hz, deg;
};

// The points in use.
std::vector<Pt> points(const FxModel *m, double limit) {
    const int n = std::clamp(static_cast<int>(std::lround(m->get("points"))), 2, kMaxPoints);
    std::vector<Pt> out;
    for (int i = 0; i < n; ++i)
        out.push_back({i, std::max(1.0, m->get(freqKey(i))), std::clamp(m->get(phaseKey(i)), -limit, limit)});
    return out;
}

// The curve's angle in degrees at `hz`: straight between points on a log
// frequency scale, or a smooth curve through them with `spline`.
double curveAt(const std::vector<std::pair<double, double>> &pts, bool spline, double hz) {
    if (pts.empty())
        return 0.0;
    const auto first = pts.front(), last = pts.back();
    if (hz <= first.first)
        return first.second;
    if (hz >= last.first)
        return last.second;
    const double x = std::log(std::max(hz, 1.0));
    int i = 0;
    for (int k = static_cast<int>(pts.size()) - 1; k >= 0; --k)
        if (pts[k].first <= hz) {
            i = k;
            break;
        }
    i = std::min(i, static_cast<int>(pts.size()) - 2);
    const double x1 = std::log(pts[i].first), y1 = pts[i].second;
    const double x2 = std::log(pts[i + 1].first), y2 = pts[i + 1].second;
    const double span = std::max(x2 - x1, 1e-12);
    const double t = std::clamp((x - x1) / span, 0.0, 1.0);
    if (!spline || pts.size() < 3)
        return y1 + (y2 - y1) * t;
    // Catmull-Rom through the points, with slopes scaled for uneven spacing.
    auto slope = [&](int k) {
        const auto a = pts[std::max(k - 1, 0)];
        const auto b = pts[std::min<size_t>(k + 1, pts.size() - 1)];
        const double dx = std::log(b.first) - std::log(a.first);
        return dx <= 1e-12 ? 0.0 : (b.second - a.second) / dx;
    };
    const double m1 = slope(i) * span, m2 = slope(i + 1) * span;
    const double t2 = t * t, t3 = t2 * t;
    return (2 * t3 - 3 * t2 + 1) * y1 + (t3 - 2 * t2 + t) * m1 + (-2 * t3 + 3 * t2) * y2 + (t3 - t2) * m2;
}

QString hzText(double hz) {
    return hz >= 1000 ? QString::number(hz / 1000, 'f', 2) + QStringLiteral(" kHz")
                      : QString::number(hz, 'f', 0) + QStringLiteral(" Hz");
}

double round1(double v) { return std::round(v * 10) / 10; }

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

// The graph: the curve, a handle per point.
class Graph : public QWidget {
public:
    Graph(FxModel *m, QWidget *parent) : QWidget(parent), m_model(m) {
        setFixedSize(520, 300);
        setMouseTracking(true);
        m_linear = QSettings().value(kScaleSetting, false).toBool();
        connect(m, &FxModel::edited, this, [this] { update(); });
    }
    bool linear() const { return m_linear; }
    void setLinear(bool on) {
        m_linear = on;
        QSettings().setValue(kScaleSetting, on);
        update();
    }

protected:
    double limit() const { return std::lround(m_model->get("range")) == 1 ? 360.0 : 180.0; }
    Plot plot() const {
        Plot pl;
        pl.rect = QRectF(4, 6, width() - 4 - 40, height() - 6 - 16);
        pl.linear = m_linear;
        pl.yLo = -limit();
        pl.yHi = limit();
        return pl;
    }
    static QPointF at(const Plot &pl, const Pt &q) { return {pl.x(q.hz), pl.y(q.deg)}; }
    // The point within reach of `pos`, nearest first.
    int near(const QPointF &pos) const {
        const Plot pl = plot();
        int best = -1;
        double bestD = 9.0;
        for (const Pt &q : points(m_model, limit())) {
            const double d = QLineF(at(pl, q), pos).length();
            if (d <= bestD) {
                bestD = d;
                best = q.i;
            }
        }
        return best;
    }
    void remove(int i) {
        const int n = static_cast<int>(points(m_model, limit()).size());
        if (n <= 2 || i < 0 || i >= n)
            return;
        const int last = n - 1;
        QList<std::pair<QString, double>> vals;
        if (i != last) {
            vals.push_back({freqKey(i), m_model->get(freqKey(last))});
            vals.push_back({phaseKey(i), m_model->get(phaseKey(last))});
        }
        vals.push_back({QStringLiteral("points"), double(n - 1)});
        setMany(m_model, vals);
    }

    void paintEvent(QPaintEvent *) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        const Colors c = Colors::of(palette());
        const Plot pl = plot();
        const double lim = limit();
        backdrop(p, pl.rect, c);
        QList<double> ticks;
        for (int k = -3; k <= 3; ++k)
            ticks << std::round(k * lim / 3);
        grid(p, pl, c, ticks, QStringLiteral("°"));
        const std::vector<Pt> pts = points(m_model, lim);
        std::vector<std::pair<double, double>> sorted;
        for (const Pt &q : pts)
            sorted.emplace_back(q.hz, q.deg);
        std::stable_sort(sorted.begin(), sorted.end(), [](const auto &a, const auto &b) { return a.first < b.first; });
        const bool spline = m_model->on("spline");
        QList<QPointF> line;
        for (int i = 0; i <= 200; ++i) {
            const double t = i / 200.0;
            const double hz = pl.linear ? std::max(t * pl.fHi, pl.fLo) : pl.fLo * std::pow(pl.fHi / pl.fLo, t);
            line << QPointF(pl.x(hz), pl.y(curveAt(sorted, spline, hz)));
        }
        curve(p, pl, line, c, false);
        const int hot = m_active >= 0 ? m_active : m_hover;
        for (const Pt &q : pts)
            handle(p, at(pl, q), c, hot == q.i);
        for (const Pt &q : pts)
            if (q.i == hot)
                tag(p, at(pl, q),
                    hzText(q.hz) + QStringLiteral(" · ") + (q.deg > 0 ? QStringLiteral("+") : QString()) +
                        QString::number(q.deg, 'f', 1) + QStringLiteral("°"),
                    c, pl.rect);
    }

    void mousePressEvent(QMouseEvent *e) override {
        m_press = e->position();
        m_moved = false;
        if (e->button() == Qt::RightButton) {
            remove(near(e->position()));
            return;
        }
        if (e->button() == Qt::LeftButton)
            m_active = near(e->position());
    }
    void mouseMoveEvent(QMouseEvent *e) override {
        if (e->buttons() & Qt::LeftButton) {
            if (!m_moved && QLineF(m_press, e->position()).length() < 3)
                return;
            m_moved = true;
            if (m_active >= 0) {
                const Plot pl = plot();
                m_model->setLive(freqKey(m_active), std::max(10.0, round1(pl.hz(e->position().x()))));
                m_model->setLive(phaseKey(m_active), round1(pl.value(e->position().y())));
            }
            return;
        }
        const int h = near(e->position());
        if (h != m_hover) {
            m_hover = h;
            setCursor(h >= 0 ? Qt::OpenHandCursor : Qt::ArrowCursor);
            update();
        }
    }
    void mouseReleaseEvent(QMouseEvent *e) override {
        if (e->button() != Qt::LeftButton)
            return;
        if (m_moved) {
            if (m_active >= 0)
                m_model->release(m_model->k(phaseKey(m_active)));
        } else if (near(e->position()) < 0 && plot().rect.contains(e->position())) {
            // A click on the curve or empty space adds a point there.
            const int n = static_cast<int>(points(m_model, limit()).size());
            if (n < kMaxPoints) {
                const Plot pl = plot();
                setMany(m_model, {{freqKey(n), std::max(10.0, round1(pl.hz(e->position().x())))},
                                  {phaseKey(n), round1(pl.value(e->position().y()))},
                                  {QStringLiteral("points"), double(n + 1)}});
            }
        }
        m_active = -1;
        m_moved = false;
        update();
    }
    void mouseDoubleClickEvent(QMouseEvent *e) override {
        m_active = -1;
        if (e->button() == Qt::LeftButton)
            remove(near(e->position()));
    }
    void leaveEvent(QEvent *) override {
        m_hover = -1;
        update();
    }

private:
    FxModel *m_model;
    bool m_linear = false;
    int m_active = -1, m_hover = -1;
    bool m_moved = false;
    QPointF m_press;
};

// A small button (upstream's widgets::button: a one-item stepped switch).
class Button : public QWidget {
public:
    Button(const QString &label, QWidget *parent) : QWidget(parent), m_label(label) {
        QFont f = font();
        f.setPixelSize(12);
        setFixedSize(QFontMetrics(f).horizontalAdvance(label) + 18, 22);
    }
    std::function<void()> clicked;

protected:
    void paintEvent(QPaintEvent *) override {
        QPainter p(this);
        const Colors c = Colors::of(palette());
        const QRect r = rect().adjusted(0, 0, -1, -1);
        p.fillRect(r, underMouse() ? mix(c.raised, c.text, 0.10) : c.well);
        p.setPen(alpha(c.border, 220));
        p.drawRect(r);
        QFont f = font();
        f.setPixelSize(12);
        p.setFont(f);
        p.setPen(c.text);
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

QLabel *formLabel(const QString &s, QWidget *parent) {
    auto *l = new QLabel(s, parent);
    l->setForegroundRole(QPalette::PlaceholderText);
    return l;
}

QLabel *hint(const QString &s, QWidget *parent, QPalette::ColorRole role = QPalette::PlaceholderText) {
    auto *l = new QLabel(s, parent);
    QFont f = l->font();
    f.setPixelSize(11);
    l->setFont(f);
    l->setForegroundRole(role);
    l->setWordWrap(true);
    l->setAlignment(Qt::AlignCenter);
    return l;
}

} // namespace

QWidget *phaseCurve(FxModel *m, QWidget *parent) {
    if (!m->has("points") || !m->has(freqKey(kMaxPoints - 1)))
        return nullptr;
    auto *face = new QWidget(parent);
    face->setObjectName("PhaseCurveFace");
    auto *v = new QVBoxLayout(face);
    v->setContentsMargins(0, 0, 0, 0);
    v->setSpacing(kGapS);
    auto *graph = new Graph(m, face);
    graph->setObjectName("PhaseGraph");
    v->addWidget(graph);
    constexpr int w = 520;

    // Below the graph: how to use it, then the curve's own settings and
    // how it is shown and worked out, side by side in matching frames.
    QLabel *how = hint(
        QObject::tr("Click to add a point (up to %1), drag to move it, right-click to remove it.").arg(kMaxPoints), face);
    how->setFixedWidth(w);
    v->addWidget(how);

    auto *curveG = new Group(QObject::tr("Curve"));
    curveG->setObjectName("Group:Curve");
    auto *cg = new QGridLayout;
    cg->setHorizontalSpacing(10);
    cg->setVerticalSpacing(6);
    cg->addWidget(formLabel(QObject::tr("Shape"), curveG), 0, 0);
    auto *shape = new QHBoxLayout;
    shape->setSpacing(kGapS);
    shape->addWidget(Lamp::bound(m, "spline", QObject::tr("Spline Curves"), curveG));
    auto *reset = new Button(QObject::tr("Reset"), curveG);
    reset->setObjectName("PhaseReset");
    reset->setToolTip(QObject::tr("A flat curve at 0°"));
    reset->clicked = [m] {
        QList<std::pair<QString, double>> vals{{QStringLiteral("points"), 2.0},
                                               {freqKey(0), 20.0},
                                               {phaseKey(0), 0.0},
                                               {freqKey(1), 20000.0},
                                               {phaseKey(1), 0.0}};
        for (int i = 2; i < kMaxPoints; ++i) {
            vals.push_back({freqKey(i), kSpread[i]});
            vals.push_back({phaseKey(i), 0.0});
        }
        setMany(m, vals);
    };
    shape->addWidget(reset);
    shape->addStretch(1);
    cg->addLayout(shape, 0, 1);
    cg->addWidget(formLabel(QObject::tr("Scale"), curveG), 1, 0);
    auto *scale = new Segmented({QObject::tr("Linear"), QObject::tr("Logarithmic")}, {}, curveG);
    scale->setObjectName("PhaseScale");
    scale->setCurrent(graph->linear() ? 0 : 1);
    QObject::connect(scale, &Segmented::picked, graph, [graph](int i) { graph->setLinear(i == 0); });
    cg->addWidget(scale, 1, 1, Qt::AlignLeft);
    cg->addWidget(formLabel(QObject::tr("Range"), curveG), 2, 0);
    cg->addWidget(Segmented::bound(m, "range", {}, curveG), 2, 1, Qt::AlignLeft);
    curveG->body()->addLayout(cg);
    curveG->body()->addStretch(1);

    // Names over the controls: the channel pick is wide.
    auto *proc = new Group(QObject::tr("Processing"));
    proc->setObjectName("Group:Processing");
    auto *pv = new QVBoxLayout;
    pv->setSpacing(6);
    pv->addWidget(formLabel(QObject::tr("Channel"), proc));
    pv->addWidget(Segmented::bound(m, "channels", {}, proc), 0, Qt::AlignLeft);
    pv->addWidget(formLabel(QObject::tr("FFT size"), proc));
    pv->addWidget(boundList(m, "fft", proc), 0, Qt::AlignLeft);
    proc->body()->addLayout(pv);
    proc->body()->addStretch(1);

    // As wide as each needs: the channel pick is the widest control.
    QWidget *row = groupRow({curveG, proc}, {240, 268}, face);
    row->setFixedWidth(w);
    v->addWidget(row);

    if (m->spatial) {
        QLabel *note = hint(QObject::tr("On the speaker bed: the same curve on every speaker pair (the LFE stays as "
                                        "it is, in time)."),
                            face, QPalette::LinkVisited);
        note->setFixedWidth(w);
        v->addWidget(note);
    }
    return face;
}

} // namespace Fx::Panels
