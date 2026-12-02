// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.
// Ported from AudiForm 2's app/src/fx_windows (eq_editor.rs),
// © The Audiform2 contributors, GPL-3.0-or-later.
// The graph editor's design and maths follow the Parametric EQ graph its
// author (AudiFormer) designed for Audiform.
//
// The Parametric EQ's window: its response curve over the sound itself.
//
// Each band is a node to drag, left and right for frequency, up and down
// for gain (the high-pass and low-pass move sideways only). A band's
// width (Q) shows as two handles either side of its node: drag one, turn
// the mouse wheel over the node, or hold Alt and drag the node up and
// down. Double-click a node to switch its band on or off. Behind the
// curve, the spectrum of what is playing. The slider on
// the left is the output gain. Below the graph, a column per band:
// frequency, gain (or slope for the pass filters), width as Q or in
// octaves, and the band's switch. Range shows 30 dB or 96 dB on the
// graph. Every drag is one undoable step.
#include "fx/panels/Panels.h"

#include <QButtonGroup>
#include <QComboBox>
#include <QGraphicsOpacityEffect>
#include <QGridLayout>
#include <QLinearGradient>
#include <QPolygonF>
#include <QHBoxLayout>
#include <QLabel>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QRadioButton>
#include <QStylePainter>
#include <QTimer>
#include <QVBoxLayout>
#include <QWheelEvent>

#include <algorithm>
#include <cmath>
#include <numbers>
#include <optional>
#include <vector>

#include "Theme.h"
#include "af2_bridge_cxx/lib.h"
#include "fx/FxModel.h"
#include "fx/FxParts.h"
#include "fx/FxWidgets.h"
#include "rust/cxx.h"

namespace Fx::Panels {

namespace {

// The graph's frequency span, evenly in pitch.
constexpr double LOW = 20, HIGH = 20000;
// Spectrum bands drawn behind the curve, and their range (dBFS).
constexpr int POINTS = 200;
constexpr double S_TOP = 0, S_BOTTOM = -96;

// ---- the maths

// 0 to 1 across the graph.
double xOf(double f) { return std::log(std::clamp(f, LOW, HIGH) / LOW) / std::log(HIGH / LOW); }
double freqAtPos(double x) { return LOW * std::pow(HIGH / LOW, std::clamp(x, 0.0, 1.0)); }

// A peaking band's width in octaves for a Q.
double octavesOf(double q) { return (2.0 / std::numbers::ln2) * std::asinh(1.0 / (2.0 * std::max(q, 1e-3))); }

// The Q for a width in octaves.
double qOf(double octaves) {
    const double r = std::pow(2.0, std::max(octaves, 0.01));
    return std::sqrt(r) / (r - 1);
}

// Where a band's width handles sit: half its width either side.
std::pair<double, double> widthEdges(double freq, double q) {
    const double half = std::pow(2.0, octavesOf(q) / 2);
    return {freq / half, freq * half};
}

// The Q a width handle dragged to `at` Hz gives a band centred on `freq`.
double qFromEdge(double freq, double at) {
    return qOf(2 * std::abs(std::log2(std::max(at, 1.0) / std::max(freq, 1.0))));
}

// "1.2 kHz" or "80 Hz".
QString formatHz(double hz) {
    if (hz >= 1000) {
        QString s = QString::number(hz / 1000, 'f', hz >= 10000 ? 1 : 2);
        while (s.endsWith('0'))
            s.chop(1);
        if (s.endsWith('.'))
            s.chop(1);
        return s + " kHz";
    }
    return QString::number(std::round(hz), 'f', 0) + " Hz";
}

// A line on the frequency ruler: its label ("Hz" at the left end, "1k"
// and so on; empty for a line only); 100 Hz, 1 kHz and 10 kHz are
// drawn stronger.
struct Tick {
    double f;
    QString label;
    bool major;
};

// The ruler for a graph `width` points wide: every 1 to 9 step of each
// decade, labelled where there is room (the round ones always).
QList<Tick> freqTicks(double width) {
    QList<Tick> out;
    double lastX = -1e300;
    for (double decade : {10.0, 100.0, 1000.0, 10000.0}) {
        for (int k = 1; k <= 9; ++k) {
            const double f = decade * k;
            if (f < LOW || f > HIGH)
                continue;
            const double x = xOf(f) * width;
            const bool major = k == 1 && decade >= 100;
            const bool ends = f == LOW || f == HIGH;
            const QString text = f == LOW ? QStringLiteral("Hz")
                                 : f >= 1000 ? QString::number(f / 1000) + 'k'
                                             : QString::number(f);
            const double room = major || ends ? 0.0 : 20.0 + text.size() * 2.0;
            const bool fits = x <= width - 14 + (f == HIGH ? 14 : 0);
            const bool labelled = x - lastX >= room && fits;
            if (labelled)
                lastX = x;
            out.push_back({f, labelled ? text : QString(), major});
        }
    }
    return out;
}

// ---- how the editor shows things, shared by every EQ window

struct View {
    bool wide = false;    // 96 dB (±48) instead of 30 dB (±15)
    bool octaves = false; // width in octaves instead of Q
};
View g_view;

// A band of the EQ (af2_bridge's EqBandInfo): indexes of its values (-1:
// none); kind 0 high-pass, 1 low shelf, 2 bell, 3 high shelf, 4 low-pass.
struct BandInfo {
    QString label, name;
    int kind, on, freq, gain, q, slope;
};

QList<BandInfo> bands() {
    QList<BandInfo> out;
    for (const af2::EqBandInfo &b : af2::eq_bands())
        out.push_back({QString::fromUtf8(b.label.data(), static_cast<qsizetype>(b.label.size())),
                       QString::fromUtf8(b.name.data(), static_cast<qsizetype>(b.name.size())), b.kind, b.on, b.freq,
                       b.gain, b.q, b.slope});
    return out;
}

QColor bandColor(const Colors &c, int b) {
    const QList<QColor> &t = Theme::instance()->colors().trackColors;
    return t.isEmpty() ? c.accent : t[b % t.size()];
}

QColor faded(const QColor &col, double f) { return alpha(col, static_cast<int>(col.alpha() * f)); }

QFont sized(const QFont &base, double size, bool bold = false) {
    QFont f = base;
    f.setPixelSize(std::max(7, static_cast<int>(std::lround(size))));
    f.setBold(bold);
    return f;
}

// Text aligned to a point (as egui's painter.text).
void text(QPainter &p, QPointF at, Qt::Alignment align, const QString &s) {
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

} // namespace

// The graph: the response curve, a node per band with its width handles,
// and what the pointer is on in words. (Named, not anonymous, for moc;
// tests reach it by its object name "EqGraph".)
class ParametricEqGraph : public QWidget {
    Q_OBJECT
public:
    ParametricEqGraph(FxModel *m, QWidget *parent) : QWidget(parent), m_model(m), m_bands(bands()) {
        setObjectName("EqGraph");
        setMinimumSize(320, 170);
        setMouseTracking(true);
        setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
        setFixedHeight(290);
        connect(m, &FxModel::edited, this, [this] { update(); });
        // The sound behind it, read a few times a second.
        m_shown.assign(POINTS, -120.0f);
        auto *t = new QTimer(this);
        t->setInterval(33);
        connect(t, &QTimer::timeout, this, &ParametricEqGraph::readSpectrum);
        t->start();
        // Wheel turns on a node finish as one step once they stop.
        m_wheelDone.setSingleShot(true);
        m_wheelDone.setInterval(350);
        connect(&m_wheelDone, &QTimer::timeout, this, [this] {
            if (m_wheelK >= 0)
                m_model->release(m_wheelK);
            m_wheelK = -1;
        });
    }

    // For tests: where band `b`'s node is, and the graph's scales.
    Q_INVOKABLE int bandCount() const { return static_cast<int>(m_bands.size()); }
    Q_INVOKABLE QPointF nodePos(int b) const { return placed(b).pos; }
    Q_INVOKABLE double xAt(double hz) const { return plot().left() + xOf(hz) * plot().width(); }
    Q_INVOKABLE double yAt(double db) const {
        const auto [top, bottom] = span();
        const double d = std::clamp(db, bottom - 6, top + 6);
        return plot().top() + (top - d) / (top - bottom) * plot().height();
    }
    Q_INVOKABLE double freqAt(double x) const { return freqAtPos((x - plot().left()) / plot().width()); }

protected:
    // What a drag on the graph holds: a node, or a width handle of a band
    // (with the band's frequency).
    struct Grab {
        enum Kind { Node, Width } kind;
        int b;
        double f = 0;
    };
    // Where each band's node sits.
    struct Placed {
        double f, g, q;
        bool hasQ, on;
        QPointF pos;
        std::pair<double, double> edges;
    };

    // Room for the ruler below and the dB labels on the right.
    QRectF plot() const { return QRectF(rect()).adjusted(4, 8, -34, -18); }
    std::pair<double, double> span() const { return g_view.wide ? std::pair{48.0, -48.0} : std::pair{15.0, -15.0}; }
    double dbAt(double y) const {
        const auto [top, bottom] = span();
        return top - (y - plot().top()) / plot().height() * (top - bottom);
    }
    double val(int k) const { return k >= 0 && k < m_model->values().size() ? m_model->values()[k] : 0.0; }

    Placed placed(int b) const {
        const BandInfo &band = m_bands[b];
        Placed p;
        p.f = val(band.freq);
        p.g = band.gain >= 0 ? val(band.gain) : 0.0;
        p.hasQ = band.q >= 0;
        p.q = p.hasQ ? val(band.q) : 1.0;
        p.on = val(band.on) >= 0.5;
        p.pos = QPointF(xAt(p.f), std::clamp(yAt(p.g), plot().top(), plot().bottom()));
        p.edges = widthEdges(p.f, p.q);
        return p;
    }

    // What the pointer is on: a width handle or a node, nearest first.
    std::optional<Grab> hit(QPointF at) const {
        std::optional<Grab> best;
        double bd = 1e300;
        for (int b = 0; b < bandCount(); ++b) {
            const Placed p = placed(b);
            const double d = QLineF(p.pos, at).length();
            if (d <= 11 && d < bd) {
                bd = d;
                best = Grab{Grab::Node, b};
            }
            if (p.hasQ && p.on)
                for (double f : {p.edges.first, p.edges.second}) {
                    const double e = QLineF(QPointF(xAt(f), p.pos.y()), at).length() + 2;
                    if (e <= 8 && e < bd) {
                        bd = e;
                        best = Grab{Grab::Width, b, p.f};
                    }
                }
        }
        return best;
    }

    void setQ(int b, double q, bool final) {
        if (m_bands[b].q >= 0)
            m_model->setAt(m_bands[b].q, std::round(q * 100) / 100, final);
    }

    // The response at `freqs`: every band on plus the output gain, or
    // band `only` alone.
    std::vector<double> response(const std::vector<double> &freqs, int only = -1) const {
        std::vector<float> v(m_model->values().begin(), m_model->values().end());
        if (only >= 0) {
            for (int b = 0; b < bandCount(); ++b)
                if (b != only && m_bands[b].on >= 0 && m_bands[b].on < static_cast<int>(v.size()))
                    v[m_bands[b].on] = 0;
            const int g = m_model->k("gain");
            if (g >= 0)
                v[g] = 0;
        }
        const QByteArray id = m_model->id().toUtf8();
        const rust::Vec<double> r =
            af2::fx_response(rust::Str(id.constData(), static_cast<size_t>(id.size())),
                             rust::Slice<const float>(v.data(), v.size()), static_cast<uint32_t>(std::max(8000, m_model->rate)),
                             rust::Slice<const double>(freqs.data(), freqs.size()));
        return std::vector<double>(r.begin(), r.end());
    }

    void paintEvent(QPaintEvent *) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        const Colors c = Colors::of(palette());
        const QRectF pl = plot();
        p.setPen(Qt::NoPen);
        p.setBrush(c.well);
        p.drawRoundedRect(pl, 4, 4);

        // The sound behind it.
        {
            auto sy = [&](double db) {
                return pl.top() + (S_TOP - std::clamp(db, S_BOTTOM, S_TOP)) / (S_TOP - S_BOTTOM) * pl.height();
            };
            QPolygonF line;
            for (int k = 0; k < POINTS; ++k)
                line << QPointF(xAt(LOW * std::pow(1000.0, k / double(POINTS - 1))), sy(m_shown[k]));
            QPolygonF area = line;
            area << QPointF(line.last().x(), pl.bottom()) << QPointF(line.first().x(), pl.bottom());
            QLinearGradient fill(0, pl.top(), 0, pl.bottom());
            fill.setColorAt(0, alpha(c.accent, 46));
            fill.setColorAt(1, alpha(c.accent, 8));
            p.setPen(Qt::NoPen);
            p.setBrush(fill);
            p.drawPolygon(area);
            p.setBrush(Qt::NoBrush);
            p.setPen(QPen(alpha(c.accent, 110), 0.8));
            p.drawPolyline(line);
        }

        // The ruler and the level grid.
        const QColor major = mix(c.grid, c.text, 0.18), zero = mix(c.grid, c.text, 0.4);
        p.setFont(sized(font(), 9.5));
        const double labelY = height() - 3.0;
        for (const Tick &t : freqTicks(pl.width())) {
            const double x = xAt(t.f);
            p.setPen(QPen(t.major ? major : c.grid, 1));
            p.drawLine(QPointF(x, pl.top()), QPointF(x, pl.bottom()));
            if (!t.label.isEmpty()) {
                const Qt::Alignment a = t.f == LOW ? Qt::AlignLeft : t.f == HIGH ? Qt::AlignRight : Qt::AlignHCenter;
                p.setPen(t.major ? c.text : c.dim);
                text(p, QPointF(x, labelY), a | Qt::AlignBottom, t.label);
            }
        }
        const QList<double> steps = g_view.wide ? QList<double>{48, 36, 24, 12, 0, -12, -24, -36, -48}
                                                : QList<double>{15, 10, 5, 0, -5, -10, -15};
        for (double d : steps) {
            const double y = yAt(d);
            p.setPen(QPen(d == 0 ? zero : c.grid, 1));
            p.drawLine(QPointF(pl.left(), y), QPointF(pl.right(), y));
            p.setPen(c.dim);
            text(p, QPointF(pl.right() + 4, y), Qt::AlignLeft | Qt::AlignVCenter,
                 d > 0 ? QStringLiteral("+%1").arg(d) : QString::number(d));
        }
        text(p, QPointF(pl.right() + 4, labelY), Qt::AlignLeft | Qt::AlignBottom, "dB");

        const std::optional<Grab> on = m_grab ? m_grab : m_hover;
        const int focus = on ? on->b : -1;

        // The curve (every band on, plus the output gain).
        const int n = std::clamp(static_cast<int>(pl.width()) / 2, 120, 480);
        std::vector<double> freqs(n + 1);
        for (int k = 0; k <= n; ++k)
            freqs[k] = freqAtPos(k / double(n));
        p.save();
        p.setClipRect(pl);
        if (focus >= 0 && val(m_bands[focus].on) >= 0.5) {
            const std::vector<double> r = response(freqs, focus);
            if (r.size() == freqs.size()) {
                QPainterPath path;
                for (int k = 0; k <= n; ++k) {
                    const QPointF q(xAt(freqs[k]), yAt(r[k]));
                    k ? path.lineTo(q) : path.moveTo(q);
                }
                p.setBrush(Qt::NoBrush);
                p.setPen(QPen(faded(bandColor(c, focus), 0.8), 1.2));
                p.drawPath(path);
            }
        }
        const std::vector<double> r = response(freqs);
        if (r.size() == freqs.size()) {
            QPainterPath path;
            for (int k = 0; k <= n; ++k) {
                const QPointF q(xAt(freqs[k]), yAt(r[k]));
                k ? path.lineTo(q) : path.moveTo(q);
            }
            QPainterPath fill = path;
            const double y0 = yAt(0);
            fill.lineTo(xAt(freqs.back()), y0);
            fill.lineTo(xAt(freqs.front()), y0);
            fill.closeSubpath();
            p.fillPath(fill, alpha(c.accentAlt, 34));
            p.setBrush(Qt::NoBrush);
            if (c.dark) {
                p.setPen(QPen(alpha(c.accent, 50), 5));
                p.drawPath(path);
            }
            p.setPen(QPen(c.accent, 2));
            p.drawPath(path);
        }

        // Nodes and width handles, over the curve.
        p.setFont(sized(font(), 10));
        for (int b = 0; b < bandCount(); ++b) {
            const BandInfo &band = m_bands[b];
            const Placed pp = placed(b);
            const QColor col = bandColor(c, b);
            const bool lit = focus == b;
            const double y = band.gain >= 0 ? pp.pos.y() : yAt(0);
            if (pp.hasQ && pp.on) {
                const double x0 = xAt(pp.edges.first), x1 = xAt(pp.edges.second);
                QPen dash(faded(col, 0.6), 1);
                dash.setDashPattern({2, 2});
                p.setPen(dash);
                p.drawLine(QPointF(x0, y), QPointF(x1, y));
                p.setPen(Qt::NoPen);
                p.setBrush(lit ? col : faded(col, 0.55));
                for (double x : {x0, x1})
                    p.drawRoundedRect(QRectF(x - 2.5, y - 6, 5, 12), 1, 1);
            }
            const QRectF r(pp.pos.x() - 5, y - 5, 10, 10);
            if (pp.on) {
                p.setBrush(col);
                p.setPen(QPen(c.well, 1));
            } else {
                p.setBrush(Qt::NoBrush);
                p.setPen(QPen(faded(col, 0.6), 1));
            }
            p.drawRoundedRect(r, 2, 2);
            if (lit) {
                p.setBrush(Qt::NoBrush);
                p.setPen(QPen(col, 1));
                p.drawRoundedRect(r.adjusted(-3, -3, 3, 3), 3, 3);
            }
            p.setPen(pp.on ? c.text : c.dim);
            text(p, QPointF(pp.pos.x(), y - 8), Qt::AlignHCenter | Qt::AlignBottom, band.label);
        }
        p.restore();

        // What the pointer is on, in words.
        if (focus >= 0) {
            const Placed pp = placed(focus);
            const BandInfo &band = m_bands[focus];
            QStringList parts{band.name, formatHz(pp.f)};
            if (band.gain >= 0)
                parts << QString::asprintf("%+.1f dB", pp.g);
            if (pp.hasQ)
                parts << (g_view.octaves ? QString::asprintf("%.2f oct", octavesOf(pp.q))
                                         : QString::asprintf("Q %.2f", pp.q));
            if (band.slope >= 0) {
                const FxCtl &ctl = m_model->ctls()[band.slope];
                parts << ctl.choices.value(std::clamp(static_cast<int>(std::lround(val(band.slope))), 0,
                                                      std::max(0, static_cast<int>(ctl.choices.size()) - 1)));
            }
            if (!pp.on)
                parts << tr("off");
            const QString s = parts.join(QStringLiteral(" · "));
            p.setFont(sized(font(), 11));
            const QFontMetricsF fm(p.font());
            const QSizeF size(fm.horizontalAdvance(s) + 10, fm.height() + 4);
            const double x = std::clamp(pp.pos.x() - size.width() / 2, pl.left() + 2,
                                        std::max(pl.left() + 2, pl.right() - size.width() - 2));
            double y = pp.pos.y() - 34;
            if (y < pl.top() + 2)
                y = pp.pos.y() + 14;
            const QRectF tagR(QPointF(x, y), size);
            p.setBrush(c.raised);
            p.setPen(QPen(c.border, 1));
            p.drawRoundedRect(tagR, 3, 3);
            p.setPen(c.text);
            text(p, tagR.topLeft() + QPointF(5, 2), Qt::AlignLeft | Qt::AlignTop, s);
        }
        p.setBrush(Qt::NoBrush);
        p.setPen(QPen(c.border, 1));
        p.drawRoundedRect(pl, 4, 4);
    }

    void mousePressEvent(QMouseEvent *e) override {
        if (e->button() != Qt::LeftButton)
            return;
        m_grab = hit(e->position());
        m_last = e->position();
        m_changed = -1;
        update();
    }

    void mouseMoveEvent(QMouseEvent *e) override {
        const QPointF at = e->position();
        if (!m_grab) {
            const std::optional<Grab> h = hit(at);
            const bool same = h.has_value() == m_hover.has_value() &&
                              (!h || (h->kind == m_hover->kind && h->b == m_hover->b));
            m_hover = h;
            setCursor(!h ? Qt::ArrowCursor : h->kind == Grab::Width ? Qt::SizeHorCursor : Qt::SizeAllCursor);
            if (!same)
                update();
            return;
        }
        const double dy = at.y() - m_last.y();
        m_last = at;
        const BandInfo &band = m_bands[m_grab->b];
        if (m_grab->kind == Grab::Node) {
            if (e->modifiers() & Qt::AltModifier) {
                // Alt: up narrower, down wider.
                if (band.q >= 0) {
                    setQ(m_grab->b, val(band.q) * std::pow(2.0, -dy / 60), false);
                    m_changed = band.q;
                }
            } else {
                m_model->setAt(band.freq, std::round(freqAt(at.x())), false);
                if (band.gain >= 0)
                    m_model->setAt(band.gain, std::round(dbAt(at.y()) * 10) / 10, false);
                m_changed = band.freq;
            }
        } else if (band.q >= 0) {
            setQ(m_grab->b, qFromEdge(m_grab->f, freqAt(at.x())), false);
            m_changed = band.q;
        }
    }

    void mouseReleaseEvent(QMouseEvent *) override {
        if (m_grab && m_changed >= 0)
            m_model->release(m_changed);
        m_grab.reset();
        update();
    }

    void mouseDoubleClickEvent(QMouseEvent *e) override {
        const std::optional<Grab> h = hit(e->position());
        if (h && h->kind == Grab::Node) {
            const int k = m_bands[h->b].on;
            m_model->setAt(k, val(k) >= 0.5 ? 0.0 : 1.0, true);
        }
    }

    // The wheel over a node: narrower (up) or wider (down).
    void wheelEvent(QWheelEvent *e) override {
        const std::optional<Grab> h = hit(e->position());
        const int dy = e->angleDelta().y();
        if (!h || h->kind != Grab::Node || m_bands[h->b].q < 0 || dy == 0) {
            e->ignore();
            return;
        }
        e->accept();
        const int k = m_bands[h->b].q;
        if (m_wheelK >= 0 && m_wheelK != k)
            m_model->release(m_wheelK);
        m_wheelK = k;
        setQ(h->b, val(k) * (dy > 0 ? 1.15 : 1 / 1.15), false);
        m_wheelDone.start();
    }

    void leaveEvent(QEvent *) override {
        m_hover.reset();
        update();
    }

private:
    FxModel *m_model;
    QList<BandInfo> m_bands;
    std::optional<Grab> m_grab, m_hover;
    QPointF m_last;
    int m_changed = -1;
    QTimer m_wheelDone;
    int m_wheelK = -1;
    std::vector<float> m_shown; // the levels shown, falling back slowly

    // The spectrum in POINTS bands, evenly in pitch over three decades
    // from LOW, each falling back 1.5 dB a frame.
    void readSpectrum() {
        if (!isVisible() || !m_model->spectrum)
            return;
        const QList<float> bins = m_model->spectrum();
        std::vector<float> fresh(POINTS, -120.0f);
        if (bins.size() > 3) {
            const double rate = bins.last();
            const int half = static_cast<int>(bins.size()) - 1;
            // The bins of a power-of-two transform (one more for Nyquist
            // when it is there).
            int n2 = 1;
            while (n2 * 2 <= half)
                n2 *= 2;
            const double bw = rate / (2.0 * n2);
            auto lin = [&](int i) { return std::pow(10.0, bins[i] / 20.0); };
            for (int i = 0; i < POINTS; ++i) {
                const double f0 = LOW * std::pow(1000.0, i / double(POINTS));
                const double f1 = LOW * std::pow(1000.0, (i + 1) / double(POINTS));
                const int lo = static_cast<int>(std::ceil(f0 / bw));
                const int hi = std::min(static_cast<int>(std::ceil(f1 / bw)), half);
                double db = -120;
                if (lo >= half) {
                    db = -120;
                } else if (lo < hi) {
                    for (int b = lo; b < hi; ++b)
                        db = std::max(db, static_cast<double>(bins[b]));
                } else {
                    const double x = std::min(std::sqrt(f0 * f1) / bw, double(half - 1));
                    const int i0 = std::min(static_cast<int>(std::floor(x)), half - 2);
                    const double fr = x - i0;
                    const double m = lin(i0) * (1 - fr) + lin(i0 + 1) * fr;
                    db = m > 0 ? 20 * std::log10(m) : -120;
                }
                fresh[i] = static_cast<float>(std::max(db, -120.0));
            }
        }
        bool changed = false;
        for (int k = 0; k < POINTS; ++k) {
            const float v = std::max(fresh[k], m_shown[k] - 1.5f);
            changed |= v != m_shown[k] && (v > S_BOTTOM || m_shown[k] > S_BOTTOM);
            m_shown[k] = v;
        }
        if (changed)
            update();
    }
};

namespace {

// The output gain, a fader beside the graph: the rail, lit from 0 dB to
// the value, and its cap.
class OutputFader : public QWidget {
public:
    OutputFader(FxModel *m, int k, int h, QWidget *parent) : QWidget(parent), m_model(m), m_k(k) {
        setFixedSize(58, h);
        setMouseTracking(true);
        setToolTip(tr("Output gain (double-click: 0 dB)"));
        connect(m, &FxModel::edited, this, [this](int which, bool) {
            if (which == m_k || which < 0)
                update();
        });
    }

protected:
    const FxCtl &ctl() const { return m_model->ctls()[m_k]; }
    QRectF rail() const { return QRectF(width() / 2.0 - 3, 6, 6, height() - 12); }
    double yOf(double db) const {
        const QRectF r = rail();
        return r.bottom() - (db - ctl().min) / (ctl().max - ctl().min) * r.height();
    }

    void paintEvent(QPaintEvent *) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        const Colors c = Colors::of(palette());
        const QRectF r = rail();
        const double g = m_model->values()[m_k];
        p.setBrush(c.raised);
        p.setPen(QPen(c.border, 1));
        p.drawRoundedRect(r, 3, 3);
        const double y0 = yOf(0), y1 = yOf(g);
        p.setPen(Qt::NoPen);
        p.setBrush(c.accent);
        p.drawRoundedRect(QRectF(r.left(), std::min(y0, y1), r.width(), std::abs(y1 - y0)), 2, 2);
        p.setPen(QPen(c.dim, 1));
        for (double d : {20.0, 10.0, 0.0, -10.0, -20.0, -30.0, -40.0}) {
            if (d < ctl().min || d > ctl().max)
                continue;
            const double y = yOf(d), w = d == 0 ? 9 : 5;
            p.drawLine(QPointF(r.left() - 3 - w, y), QPointF(r.left() - 3, y));
        }
        const QRectF cap(r.center().x() - 12, y1 - 5, 24, 10);
        const bool hot = underMouse() || m_drag;
        p.setPen(Qt::NoPen);
        p.setBrush(hot ? c.accent : c.text);
        p.drawRoundedRect(cap, 2, 2);
        p.setPen(QPen(c.well, 1));
        p.drawLine(QPointF(cap.left() + 3, y1), QPointF(cap.right() - 3, y1));
    }

    void to(double y) {
        const QRectF r = rail();
        const double db = ctl().min + (r.bottom() - y) / r.height() * (ctl().max - ctl().min);
        m_model->setAt(m_k, std::round(db * 10) / 10, false);
    }
    void mousePressEvent(QMouseEvent *e) override {
        if (e->button() != Qt::LeftButton)
            return;
        m_drag = true;
        to(e->position().y());
    }
    void mouseMoveEvent(QMouseEvent *e) override {
        if (m_drag)
            to(e->position().y());
    }
    void mouseReleaseEvent(QMouseEvent *) override {
        if (m_drag) {
            m_drag = false;
            m_model->release(m_k);
            update();
        }
    }
    void mouseDoubleClickEvent(QMouseEvent *) override {
        m_drag = false;
        m_model->setAt(m_k, 0, true);
    }
    void enterEvent(QEnterEvent *) override { update(); }
    void leaveEvent(QEvent *) override { update(); }

private:
    FxModel *m_model;
    int m_k;
    bool m_drag = false;
};

// A pass filter's slope: the list in steepness order, the shown pick
// shortened ("24 dB").
class SlopeBox : public QComboBox {
public:
    using QComboBox::QComboBox;

protected:
    void paintEvent(QPaintEvent *) override {
        QStylePainter p(this);
        QStyleOptionComboBox o;
        initStyleOption(&o);
        o.currentText.replace(QStringLiteral(" dB/oct"), QStringLiteral(" dB"));
        p.drawComplexControl(QStyle::CC_ComboBox, o);
        p.drawControl(QStyle::CE_ComboBoxLabel, o);
    }
};

// A band's switch: its label in the band's colour when on.
class BandButton : public QWidget {
public:
    BandButton(FxModel *m, const BandInfo &b, int index, QWidget *parent)
        : QWidget(parent), m_model(m), m_band(b), m_index(index) {
        setFixedSize(48, 22);
        setCursor(Qt::PointingHandCursor);
        tip();
        connect(m, &FxModel::edited, this, [this](int which, bool) {
            if (which == m_band.on || which < 0) {
                tip();
                update();
            }
        });
    }

protected:
    bool on() const { return m_model->values()[m_band.on] >= 0.5; }
    void tip() {
        const QString kind = m_band.kind == 0 || m_band.kind == 4 ? tr("filter") : m_band.kind == 2 ? tr("bell") : tr("shelf");
        setToolTip(QStringLiteral("%1: %2 (%3)").arg(m_band.name, on() ? tr("on") : tr("off"), kind));
    }
    void paintEvent(QPaintEvent *) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        const Colors c = Colors::of(palette());
        const QColor col = bandColor(c, m_index);
        const bool lit = on();
        p.setBrush(underMouse() ? mix(c.panel, c.raised, 0.6) : c.panel);
        p.setPen(QPen(lit ? col : c.border, 1));
        p.drawRoundedRect(QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5), 3, 3);
        p.setFont(sized(font(), 12, true));
        p.setPen(lit ? col : c.dim);
        p.drawText(rect(), Qt::AlignCenter, m_band.label);
    }
    void mousePressEvent(QMouseEvent *e) override {
        if (e->button() == Qt::LeftButton)
            m_model->setAt(m_band.on, on() ? 0.0 : 1.0, true);
    }
    void enterEvent(QEnterEvent *) override { update(); }
    void leaveEvent(QEvent *) override { update(); }

private:
    FxModel *m_model;
    BandInfo m_band;
    int m_index;
};

// A value box bound to value `k`, with what a change does to it.
ValueBox *field(FxModel *m, int k, double lo, double hi, bool log, Format fmt, std::function<double(double)> in,
                std::function<double(double)> out, int w, QWidget *parent) {
    auto *vb = new ValueBox(lo, hi, log, std::move(fmt), parent);
    vb->setBoxWidth(w);
    vb->setValue(in(m->values()[k]));
    QObject::connect(vb, &ValueBox::edited, m, [m, k, out](double v, bool final) { m->setAt(k, out(v), final); });
    QObject::connect(m, &FxModel::edited, vb, [m, k, vb, in](int which, bool) {
        if (which == k || which < 0)
            vb->setValue(in(m->values()[k]));
    });
    return vb;
}

QLabel *small(const QString &s, QWidget *parent) {
    auto *l = new QLabel(s, parent);
    QFont f = l->font();
    f.setPointSizeF(f.pointSizeF() * 0.85);
    l->setFont(f);
    QPalette pal = l->palette();
    pal.setColor(QPalette::WindowText, pal.color(QPalette::PlaceholderText));
    l->setPalette(pal);
    return l;
}

QFrame *rule(QFrame::Shape shape, QWidget *parent) {
    auto *f = new QFrame(parent);
    f->setFrameShape(shape);
    f->setFrameShadow(QFrame::Sunken);
    return f;
}

constexpr int kHeadW = 70, kColW = 74;

} // namespace

QWidget *parametricEq(FxModel *m, QWidget *parent) {
    const QList<BandInfo> bs = bands();
    const int gainK = m->k("gain");
    if (bs.isEmpty() || gainK < 0)
        return nullptr;
    auto *face = new QWidget(parent);
    auto *v = new QVBoxLayout(face);
    v->setContentsMargins(0, 0, 0, 0);
    v->setSpacing(0);

    // Graph above, the band table and options below.
    auto *graph = new ParametricEqGraph(m, face);
    const int graphH = graph->height();
    auto *top = new QHBoxLayout;
    top->setSpacing(kGapS);
    {
        auto *col = new QVBoxLayout;
        col->setSpacing(2);
        col->addWidget(small(QObject::tr("Output"), face));
        col->addWidget(new OutputFader(m, gainK, std::max(60, graphH - 46), face));
        const FxCtl &g = m->ctls()[gainK];
        col->addWidget(field(
            m, gainK, g.min, g.max, false, [](double x) { return QString::number(x, 'f', 1) + " dB"; },
            [](double x) { return x; }, [](double x) { return std::round(x * 10) / 10; }, 56, face));
        col->addStretch(1);
        top->addLayout(col);
    }
    top->addWidget(graph, 1);
    v->addLayout(top);
    v->addSpacing(6);

    // A column per band: frequency, gain or slope, width, and its switch.
    auto *grid = new QGridLayout;
    grid->setHorizontalSpacing(2);
    grid->setVerticalSpacing(5);
    auto head = [&](int row, const QString &s) {
        QLabel *l = small(s, face);
        l->setFixedWidth(kHeadW);
        grid->addWidget(l, row, 0);
        return l;
    };
    head(0, QObject::tr("Frequency"));
    head(1, QObject::tr("Gain"));
    QLabel *widthHead = head(2, g_view.octaves ? QObject::tr("Width") : QObject::tr("Q"));
    head(3, QObject::tr("Band"));
    QList<QWidget *> qBoxes, octBoxes;
    for (int b = 0; b < bs.size(); ++b) {
        const BandInfo &band = bs[b];
        const int colN = b + 1;
        QList<QWidget *> cells; // dimmed while the band is off
        const FxCtl &fc = m->ctls()[band.freq];
        cells << field(m, band.freq, fc.min, fc.max, true, formatHz, [](double x) { return x; },
                       [](double x) { return std::round(x); }, kColW, face);
        if (band.gain >= 0) {
            const FxCtl &gc = m->ctls()[band.gain];
            cells << field(
                m, band.gain, gc.min, gc.max, false, [](double x) { return QString::number(x, 'f', 1) + " dB"; },
                [](double x) { return x; }, [](double x) { return std::round(x * 10) / 10; }, kColW, face);
        } else if (band.slope >= 0) {
            auto *sb = new SlopeBox(face);
            sb->setFixedWidth(kColW);
            sb->setToolTip(QObject::tr("Slope, per octave"));
            const QStringList names = m->ctls()[band.slope].choices;
            // The slope options in steepness order: indices into the list.
            for (int k : {3, 0, 4, 1, 5, 2})
                if (k < names.size())
                    sb->addItem(names[k], k);
            const int sk = band.slope;
            auto sync = [m, sk, sb] { sb->setCurrentIndex(std::max(0, sb->findData(static_cast<int>(std::lround(m->values()[sk]))))); };
            sync();
            QObject::connect(sb, &QComboBox::activated, m, [m, sk, sb](int i) { m->setAt(sk, sb->itemData(i).toInt(), true); });
            QObject::connect(m, &FxModel::edited, sb, [sk, sync](int which, bool) {
                if (which == sk || which < 0)
                    sync();
            });
            cells << sb;
        }
        if (band.q >= 0) {
            const FxCtl &qc = m->ctls()[band.q];
            QWidget *qb = field(
                m, band.q, qc.min, qc.max, true, [](double x) { return QString::number(x, 'f', 2); },
                [](double x) { return x; }, [](double x) { return x; }, kColW, face);
            QWidget *ob = field(
                m, band.q, octavesOf(qc.max), std::min(octavesOf(qc.min), 8.0), false,
                [](double x) { return QString::number(x, 'f', 2) + " oct"; }, octavesOf, qOf, kColW, face);
            auto *stack = new QWidget(face);
            auto *sl = new QHBoxLayout(stack);
            sl->setContentsMargins(0, 0, 0, 0);
            sl->addWidget(qb);
            sl->addWidget(ob);
            qb->setVisible(!g_view.octaves);
            ob->setVisible(g_view.octaves);
            qBoxes << qb;
            octBoxes << ob;
            cells << stack;
            grid->addWidget(stack, 2, colN, Qt::AlignCenter);
        }
        for (int r = 0; r < 2 && r < cells.size(); ++r)
            grid->addWidget(cells[r], r, colN, Qt::AlignCenter);
        grid->addWidget(new BandButton(m, band, b, face), 3, colN, Qt::AlignCenter);
        // An off band's fields dim.
        QList<QGraphicsOpacityEffect *> dims;
        for (QWidget *w : cells) {
            auto *fx = new QGraphicsOpacityEffect(w);
            w->setGraphicsEffect(fx);
            dims << fx;
        }
        const int onK = band.on;
        auto dim = [m, onK, dims] {
            for (QGraphicsOpacityEffect *fx : dims)
                fx->setOpacity(m->values()[onK] >= 0.5 ? 1.0 : 0.45);
        };
        dim();
        QObject::connect(m, &FxModel::edited, face, [onK, dim](int which, bool) {
            if (which == onK || which < 0)
                dim();
        });
        grid->setColumnMinimumWidth(colN, kColW);
    }
    auto *gridRow = new QHBoxLayout;
    gridRow->addLayout(grid);
    gridRow->addStretch(1);
    v->addLayout(gridRow);
    v->addSpacing(2);
    v->addWidget(rule(QFrame::HLine, face));

    // Constant: Q or Width; Range: 30 dB or 96 dB.
    auto *opts = new QHBoxLayout;
    opts->setSpacing(6);
    auto radios = [&](const QString &label, const QString &a, const QString &b, bool second,
                      std::function<void(bool)> pick) {
        opts->addWidget(small(label, face));
        auto *group = new QButtonGroup(face);
        auto *ra = new QRadioButton(a, face), *rb = new QRadioButton(b, face);
        group->addButton(ra, 0);
        group->addButton(rb, 1);
        (second ? rb : ra)->setChecked(true);
        QObject::connect(group, &QButtonGroup::idClicked, face, [pick](int id) { pick(id == 1); });
        opts->addWidget(ra);
        opts->addWidget(rb);
    };
    radios(QObject::tr("Constant:"), QObject::tr("Q"), QObject::tr("Width"), g_view.octaves,
           [graph, widthHead, qBoxes, octBoxes](bool oct) {
               g_view.octaves = oct;
               widthHead->setText(oct ? QObject::tr("Width") : QObject::tr("Q"));
               for (QWidget *w : qBoxes)
                   w->setVisible(!oct);
               for (QWidget *w : octBoxes)
                   w->setVisible(oct);
               graph->update();
           });
    opts->addWidget(rule(QFrame::VLine, face));
    radios(QObject::tr("Range:"), QObject::tr("30 dB"), QObject::tr("96 dB"), g_view.wide, [graph](bool wide) {
        g_view.wide = wide;
        graph->update();
    });
    opts->addStretch(1);
    v->addLayout(opts);
    face->setMinimumWidth(kHeadW + static_cast<int>(bs.size()) * (kColW + 2) + 8);
    return face;
}

} // namespace Fx::Panels

#include "ParametricEq.moc"
