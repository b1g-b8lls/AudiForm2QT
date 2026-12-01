// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.
#include "views/TimeRuler.h"

#include <QContextMenuEvent>
#include <QMenu>
#include <QMouseEvent>
#include <QPainter>
#include <QWheelEvent>
#include <algorithm>
#include <cmath>

#include "Session.h"
#include "TimeFormat.h"
#include "views/TimeView.h"
#include "views/WheelInput.h"

namespace {
// Label steps in seconds: the first one giving labels at least this far
// apart is used.
constexpr double kSteps[] = {0.0001, 0.0002, 0.0005, 0.001, 0.002, 0.005, 0.01, 0.02, 0.05,
                             0.1,    0.2,    0.5,    1,     2,     5,     10,   15,   30,
                             60,     120,    300,    600,   900,   1800,  3600, 7200};
constexpr int kMinLabelGap = 90;
// Pixels from a marker that pick it (upstream's EDGE_PX).
constexpr double kMarkerPx = 6.0;
} // namespace

TimeRuler::TimeRuler(Session *session, TimeView *view, int leftMargin, QWidget *parent)
    : QWidget(parent), m_session(session), m_view(view), m_left(leftMargin) {
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    connect(view, &TimeView::changed, this, qOverload<>(&QWidget::update));
    connect(session, &Session::cursorChanged, this, qOverload<>(&QWidget::update));
    connect(session, &Session::selectionChanged, this, qOverload<>(&QWidget::update));
    connect(session, &Session::markersChanged, this, qOverload<>(&QWidget::update));
    connect(session, &Session::currentChanged, this, qOverload<>(&QWidget::update));
}

int TimeRuler::markerAt(double x) const {
    int best = -1;
    double bestD = kMarkerPx;
    const QList<Marker> ms = m_session->markers();
    for (int i = 0; i < ms.size(); ++i) {
        const double d = std::abs(timeToX(ms[i].time) - x);
        if (d <= bestD) {
            bestD = d;
            best = i;
        }
    }
    return best;
}

double TimeRuler::xToTime(double x) const {
    const double w = width() - m_left;
    return w > 0 ? m_view->start() + (x - m_left) / w * m_view->length() : 0.0;
}

double TimeRuler::timeToX(double t) const {
    return m_left + (t - m_view->start()) / m_view->length() * (width() - m_left);
}

void TimeRuler::paintEvent(QPaintEvent *) {
    QPainter p(this);
    const QPalette &pal = palette();
    p.fillRect(rect(), pal.color(QPalette::Window));
    p.setPen(pal.color(QPalette::Mid));
    p.drawLine(0, height() - 1, width(), height() - 1);
    if (!m_session->isLoaded() || m_view->length() <= 0)
        return;

    // The selection as a band along the bottom.
    if (m_session->hasSelection()) {
        const double a = std::max<double>(m_left, timeToX(m_session->selectionStart()));
        const double b = std::min<double>(width(), timeToX(m_session->selectionEnd()));
        QColor c = pal.color(QPalette::Highlight);
        p.fillRect(QRectF(a, height() - 5, b - a, 4), c);
    }

    const double pxPerSec = (width() - m_left) / m_view->length();
    double step = kSteps[std::size(kSteps) - 1];
    for (double s : kSteps) {
        if (s * pxPerSec >= kMinLabelGap) {
            step = s;
            break;
        }
    }
    const int decimals = step >= 1 ? 0 : step >= 0.1 ? 1 : step >= 0.01 ? 2 : step >= 0.001 ? 3 : 4;
    p.setPen(pal.color(QPalette::WindowText));
    const double first = std::floor(m_view->start() / step) * step;
    for (double t = first; t <= m_view->end() + step; t += step) {
        const double x = timeToX(t);
        if (x < m_left - 1)
            continue;
        p.drawLine(QPointF(x, height() - 8), QPointF(x, height() - 1));
        // Minor ticks between labels.
        for (int k = 1; k < 5; ++k) {
            const double mx = timeToX(t + step * k / 5.0);
            p.drawLine(QPointF(mx, height() - 4), QPointF(mx, height() - 1));
        }
        p.drawText(QPointF(x + 3, height() - 8), formatTimeLabel(t, decimals));
    }

    // Markers: a triangle each on the bottom edge, ranges a line to their end.
    p.setPen(Qt::NoPen);
    for (const Marker &m : m_session->markers()) {
        const double x = timeToX(m.time);
        if (m.length > 1e-9) {
            const double x1 = std::min<double>(width(), timeToX(m.time + m.length));
            p.fillRect(QRectF(std::max<double>(m_left, x), height() - 3, x1 - x, 2), pal.color(QPalette::Link));
        }
        if (x < m_left || x > width())
            continue;
        p.setBrush(pal.color(QPalette::Link));
        const QPointF tri[] = {{x, double(height())}, {x - 5, height() - 8.0}, {x + 5, height() - 8.0}};
        p.drawPolygon(tri, 3);
    }

    const double cx = timeToX(m_session->cursor());
    if (cx >= m_left) {
        p.setBrush(pal.color(QPalette::Text));
        p.setPen(Qt::NoPen);
        const QPointF tri[] = {{cx - 4, 0}, {cx + 4, 0}, {cx, 6}};
        p.drawPolygon(tri, 3);
    }
}

void TimeRuler::mousePressEvent(QMouseEvent *e) {
    if (e->button() != Qt::LeftButton || !m_session->isLoaded())
        return;
    const int m = markerAt(e->position().x());
    if (m >= 0)
        m_session->goToMarker(m);
    else
        m_session->setCursor(xToTime(e->position().x()));
}

void TimeRuler::contextMenuEvent(QContextMenuEvent *e) {
    if (!m_session->isLoaded())
        return;
    const double t = std::clamp(xToTime(e->pos().x()), 0.0, m_session->duration());
    QMenu menu(this);
    menu.addAction(tr("Add Marker"), this, [this, t] { m_session->addMarker(t); });
    const int m = markerAt(e->pos().x());
    if (m >= 0) {
        const QString name = m_session->markers().value(m).name;
        menu.addAction(tr("Remove Marker \"%1\"").arg(name), this, [this, m] { m_session->removeMarker(m); });
    }
    menu.exec(e->globalPos());
}

void TimeRuler::mouseMoveEvent(QMouseEvent *e) {
    if ((e->buttons() & Qt::LeftButton) && m_session->isLoaded() && !m_session->isPlaying())
        m_session->setCursor(xToTime(e->position().x()));
}

void TimeRuler::wheelEvent(QWheelEvent *e) {
    const WheelInput w(e);
    if (w.ctrl || (!w.shift && !w.sideways && !w.alt))
        m_view->zoomAt(w.zoomFactor(), xToTime(e->position().x()));
    else if (w.shift || w.sideways)
        m_view->scrollBy(w.scrollFraction() * m_view->length());
    e->accept();
}
