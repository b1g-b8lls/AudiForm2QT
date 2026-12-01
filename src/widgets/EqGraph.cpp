// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.
#include "widgets/EqGraph.h"

#include "Theme.h"
#include "rust/cxx.h"
#include "af2_bridge_cxx/lib.h"

#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QWheelEvent>

#include <cmath>

namespace {
constexpr double kLow = 20, kHigh = 20000;
constexpr int kNode = 7; // node radius
constexpr int kLeft = 34, kBottom = 16;
} // namespace

EqGraph::EqGraph(const QString &effect, int rate, Values values, Set set, QWidget *parent)
    : QWidget(parent), m_effect(effect), m_rate(std::max(8000, rate)), m_values(std::move(values)), m_set(std::move(set)) {
    setObjectName("EqGraph");
    setMinimumHeight(170);
    setMouseTracking(true);
    const QByteArray id = effect.toUtf8();
    for (const af2::FxControl &c : af2::fx_controls(rust::Str(id.constData(), static_cast<size_t>(id.size()))))
        m_ranges << QPair<float, float>{c.min, c.max};
    if (effect == QLatin1String("af.parametric_eq"))
        for (const af2::EqBandInfo &b : af2::eq_bands())
            m_bands.push_back({QString::fromUtf8(b.label.data(), static_cast<qsizetype>(b.label.size())), b.kind, b.on,
                               b.freq, b.gain, b.q});
}

double EqGraph::xAt(double hz) const {
    return kLeft + std::log(std::clamp(hz, kLow, kHigh) / kLow) / std::log(kHigh / kLow) * (width() - kLeft - 4);
}
double EqGraph::freqAt(double x) const {
    return kLow * std::pow(kHigh / kLow, std::clamp((x - kLeft) / (width() - kLeft - 4), 0.0, 1.0));
}
double EqGraph::yAt(double db) const { return 4 + (m_range - db) / (2 * m_range) * (height() - kBottom - 8); }
double EqGraph::dbAt(double y) const { return m_range - (y - 4) / (height() - kBottom - 8) * 2 * m_range; }

float EqGraph::value(int k) const {
    const QList<float> v = m_values();
    return k >= 0 && k < v.size() ? v[k] : 0.0f;
}

float EqGraph::clamp(int k, float v) const {
    return k >= 0 && k < m_ranges.size() ? std::clamp(v, m_ranges[k].first, m_ranges[k].second) : v;
}

QPointF EqGraph::nodePos(int b) const {
    const Band &band = m_bands[b];
    const double g = band.gain >= 0 ? value(band.gain) : 0.0;
    return {xAt(value(band.freq)), yAt(g)};
}

int EqGraph::bandAt(QPointF p) const {
    for (int b = static_cast<int>(m_bands.size()) - 1; b >= 0; --b)
        if (QLineF(nodePos(b), p).length() <= kNode + 3)
            return b;
    return -1;
}

void EqGraph::paintEvent(QPaintEvent *) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const QPalette &pal = palette();
    p.fillRect(rect(), pal.color(QPalette::Base));
    const QColor grid = Theme::instance()->colors().grid;
    // Grid: decades and octaves of frequency, 6 dB steps.
    p.setFont([this] { QFont f = font(); f.setPointSizeF(f.pointSizeF() * 0.8); return f; }());
    for (double f : {50.0, 100.0, 200.0, 500.0, 1000.0, 2000.0, 5000.0, 10000.0}) {
        const double x = xAt(f);
        p.setPen(QPen(grid, 0));
        p.drawLine(QPointF(x, 4), QPointF(x, height() - kBottom));
        p.setPen(pal.color(QPalette::PlaceholderText));
        p.drawText(QPointF(x + 2, height() - 3), f >= 1000 ? QStringLiteral("%1k").arg(f / 1000) : QString::number(f));
    }
    for (double db = -m_range; db <= m_range + 0.1; db += 6) {
        const double y = yAt(db);
        p.setPen(QPen(grid, 0, db == 0 ? Qt::SolidLine : Qt::DotLine));
        p.drawLine(QPointF(kLeft, y), QPointF(width(), y));
        p.setPen(pal.color(QPalette::PlaceholderText));
        p.drawText(QRectF(0, y - 7, kLeft - 4, 14), Qt::AlignRight | Qt::AlignVCenter, QString::number(db));
    }
    // The curve, from the effect's own sections.
    const int n = std::max(64, width() / 2);
    std::vector<double> freqs(n);
    for (int i = 0; i < n; ++i)
        freqs[i] = freqAt(kLeft + (width() - kLeft - 4) * i / double(n - 1));
    const QList<float> vals = m_values();
    std::vector<float> v(vals.begin(), vals.end());
    const QByteArray id = m_effect.toUtf8();
    const rust::Vec<double> r = af2::fx_response(rust::Str(id.constData(), static_cast<size_t>(id.size())),
                                                 rust::Slice<const float>(v.data(), v.size()), static_cast<uint32_t>(m_rate),
                                                 rust::Slice<const double>(freqs.data(), freqs.size()));
    if (r.size() == freqs.size()) {
        QPainterPath path;
        for (int i = 0; i < n; ++i) {
            const QPointF pt(xAt(freqs[i]), std::clamp(yAt(r[i]), 0.0, double(height())));
            i ? path.lineTo(pt) : path.moveTo(pt);
        }
        QPainterPath fill = path;
        fill.lineTo(width() - 4, yAt(0));
        fill.lineTo(kLeft, yAt(0));
        QColor a = pal.color(QPalette::Highlight);
        a.setAlpha(45);
        p.fillPath(fill, a);
        p.setPen(QPen(pal.color(QPalette::Highlight), 2));
        p.drawPath(path);
    }
    // The bands' nodes: filled when on.
    for (int b = 0; b < bandCount(); ++b) {
        const QPointF c = nodePos(b);
        const bool on = value(m_bands[b].on) > 0.5f;
        QColor col = QColor::fromHsvF(std::fmod(0.58 + b * 0.09, 1.0), 0.6, 0.95);
        p.setPen(QPen(col.darker(130), 1.5));
        p.setBrush(on ? col : Qt::transparent);
        p.drawEllipse(c, kNode, kNode);
        p.setPen(on ? QColor(20, 20, 20) : col);
        p.drawText(QRectF(c.x() - kNode, c.y() - kNode, 2 * kNode, 2 * kNode), Qt::AlignCenter, m_bands[b].label);
    }
}

void EqGraph::mousePressEvent(QMouseEvent *e) {
    m_drag = bandAt(e->position());
    m_alt = e->modifiers() & Qt::AltModifier;
    m_press = e->position();
    if (m_drag >= 0) {
        const Band &b = m_bands[m_drag];
        m_pressQ = b.q >= 0 ? value(b.q) : 1;
        // Dragging a band that is off switches it on.
        if (value(b.on) < 0.5f)
            m_set(b.on, 1.0f, false);
    }
}

void EqGraph::mouseMoveEvent(QMouseEvent *e) {
    if (m_drag < 0) {
        setCursor(bandAt(e->position()) >= 0 ? Qt::SizeAllCursor : Qt::ArrowCursor);
        return;
    }
    const Band &b = m_bands[m_drag];
    if (m_alt && b.q >= 0) {
        // Up narrows, down widens.
        const float q = clamp(b.q, m_pressQ * static_cast<float>(std::pow(2.0, (m_press.y() - e->position().y()) / 60.0)));
        m_set(b.q, q, false);
    } else {
        m_set(b.freq, clamp(b.freq, static_cast<float>(freqAt(e->position().x()))), false);
        if (b.gain >= 0)
            m_set(b.gain, clamp(b.gain, static_cast<float>(std::round(dbAt(e->position().y()) * 10) / 10)), false);
    }
    update();
}

void EqGraph::mouseReleaseEvent(QMouseEvent *) {
    if (m_drag >= 0) {
        const Band &b = m_bands[m_drag];
        m_set(b.freq, value(b.freq), true); // the gesture ends: one step
    }
    m_drag = -1;
}

void EqGraph::mouseDoubleClickEvent(QMouseEvent *e) {
    const int b = bandAt(e->position());
    if (b < 0)
        return;
    m_set(m_bands[b].on, value(m_bands[b].on) > 0.5f ? 0.0f : 1.0f, true);
    update();
}

void EqGraph::wheelEvent(QWheelEvent *e) {
    const int b = bandAt(e->position());
    if (b < 0 || m_bands[b].q < 0) {
        e->ignore();
        return;
    }
    const int k = m_bands[b].q;
    const float q = clamp(k, value(k) * static_cast<float>(std::pow(1.15, e->angleDelta().y() / 120.0)));
    m_set(k, q, true);
    update();
    e->accept();
}
