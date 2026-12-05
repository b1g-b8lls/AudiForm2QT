// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.
#include "views/TimeRuler.h"

#include "Prefs.h"
#include "rust/cxx.h"
#include "af2_bridge_cxx/lib.h"

#include <QContextMenuEvent>
#include <QMenu>
#include <QMouseEvent>
#include <QPainter>
#include <QWheelEvent>
#include <algorithm>
#include <cmath>

#include "Project.h"
#include "Session.h"
#include "TimeFormat.h"
#include "views/TimeView.h"
#include "views/WheelInput.h"
#include "multitrack/Snapping.h" // --- multi: snapping choices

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

void TimeRuler::setProject(Project *project) {
    m_project = project;
    connect(project, &Project::cursorChanged, this, qOverload<>(&QWidget::update));
    connect(project, &Project::selectionChanged, this, qOverload<>(&QWidget::update));
    connect(project, &Project::changed, this, qOverload<>(&QWidget::update));
}

double TimeRuler::labelStep(double length, double pixels) {
    const double pxPerSec = pixels / std::max(1e-9, length);
    for (double s : kSteps)
        if (s * pxPerSec >= kMinLabelGap)
            return s;
    return kSteps[std::size(kSteps) - 1];
}

double TimeRuler::cursor() const { return m_project ? m_project->cursor() : m_session->cursor(); }
bool TimeRuler::loaded() const { return m_project ? m_project->hasSession() : m_session->isLoaded(); }

void TimeRuler::setCursorAt(double t) {
    if (m_project)
        m_project->setCursor(std::max(0.0, t));
    else
        m_session->setCursor(t);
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
    if (!loaded() || m_view->length() <= 0)
        return;

    // The selection as a band along the bottom.
    const bool sel = m_project ? m_project->hasSelection() : m_session->hasSelection();
    if (sel) {
        const double a = std::max<double>(
            m_left, timeToX(m_project ? m_project->selectionStart() : m_session->selectionStart()));
        const double b =
            std::min<double>(width(), timeToX(m_project ? m_project->selectionEnd() : m_session->selectionEnd()));
        QColor c = pal.color(QPalette::Highlight);
        p.fillRect(QRectF(a, height() - 5, b - a, 4), c);
    }

    const double step = labelStep(m_view->length(), width() - m_left);
    const int decimals = step >= 1 ? 0 : step >= 0.1 ? 1 : step >= 0.01 ? 2 : step >= 0.001 ? 3 : 4;
    p.setPen(pal.color(QPalette::WindowText));
    if (m_project && Prefs::timeFormat() == Prefs::BarsBeats) {
        // Bars and beats on the session's tempo map: a bar line each,
        // numbered as often as there is room.
        af2::Editor &ed = m_session->editor();
        uint32_t bar = 0;
        while (ed.mt_bar_secs(bar + 1) < m_view->start() && bar < 100000)
            ++bar;
        double lastLabel = -1e9;
        for (; bar < 100000; ++bar) {
            const double t = ed.mt_bar_secs(bar);
            if (t > m_view->end())
                break;
            const double x = timeToX(t);
            const double next = timeToX(ed.mt_bar_secs(bar + 1));
            if (x >= m_left - 1) {
                p.drawLine(QPointF(x, height() - 8), QPointF(x, height() - 1));
                if (x - lastLabel >= 36) {
                    p.drawText(QPointF(x + 3, height() - 8), QString::number(bar + 1));
                    lastLabel = x;
                }
            }
            // Beats, when they have room.
            const af2::TempoInfo ti = ed.mt_tempo();
            const int beats = std::max(1u, ti.beats_per_bar);
            if ((next - x) / beats >= 6)
                for (int k = 1; k < beats; ++k) {
                    const double bx = x + (next - x) * k / beats;
                    if (bx >= m_left)
                        p.drawLine(QPointF(bx, height() - 4), QPointF(bx, height() - 1));
                }
        }
    } else
    for (double t = std::floor(m_view->start() / step) * step; t <= m_view->end() + step; t += step) {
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

    const double cx = timeToX(cursor());
    if (cx >= m_left) {
        p.setBrush(pal.color(QPalette::Text));
        p.setPen(Qt::NoPen);
        const QPointF tri[] = {{cx - 4, 0}, {cx + 4, 0}, {cx, 6}};
        p.drawPolygon(tri, 3);
    }
}

void TimeRuler::mousePressEvent(QMouseEvent *e) {
    if (e->button() != Qt::LeftButton || !loaded())
        return;
    const int m = markerAt(e->position().x());
    if (m >= 0)
        m_session->goToMarker(m);
    else
        setCursorAt(xToTime(e->position().x()));
}

void TimeRuler::contextMenuEvent(QContextMenuEvent *e) {
    if (!loaded())
        return;
    const double t = std::clamp(xToTime(e->pos().x()), 0.0,
                                m_project ? std::max(m_project->duration(), m_view->end()) : m_session->duration());
    QMenu menu(this);
    // --- multi: the Multitrack ruler's Snapping choices (upstream 2.5.2 ruler.rs)
    if (m_project) {
        Snapping::fillMenu(menu.addMenu(tr("Snapping")));
        menu.addSeparator();
    }
    // --- end multi
    menu.addAction(tr("Add Marker"), this, [this, t] { m_session->addMarker(t); });
    const int m = markerAt(e->pos().x());
    if (m >= 0) {
        const QString name = m_session->markers().value(m).name;
        menu.addAction(tr("Remove Marker \"%1\"").arg(name), this, [this, m] { m_session->removeMarker(m); });
    }
    menu.exec(e->globalPos());
}

void TimeRuler::mouseMoveEvent(QMouseEvent *e) {
    if ((e->buttons() & Qt::LeftButton) && loaded() && !m_session->isPlaying())
        setCursorAt(xToTime(e->position().x()));
}

void TimeRuler::wheelEvent(QWheelEvent *e) {
    const WheelInput w(e);
    if (w.ctrl || (!w.shift && !w.sideways && !w.alt))
        m_view->zoomAt(w.zoomFactor(), xToTime(e->position().x()));
    else if (w.shift || w.sideways)
        m_view->scrollBy(w.scrollFraction() * m_view->length());
    e->accept();
}
