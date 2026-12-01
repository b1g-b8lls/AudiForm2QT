// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.
#include "multitrack/OverviewStrip.h"

#include "Project.h"
#include "views/TimeView.h"

#include <QMouseEvent>
#include <QPainter>
#include <QWheelEvent>

#include <cmath>

namespace {
constexpr int kEdge = 5; // how far the window's ends grab
}

OverviewStrip::OverviewStrip(Project *project, TimeView *view, QWidget *parent)
    : QWidget(parent), m_project(project), m_view(view) {
    setObjectName("OverviewStrip");
    setFixedHeight(22);
    setMouseTracking(true);
    setToolTip(tr("The whole session: drag the window to scroll, its ends to zoom; double-click to see it all"));
    connect(view, &TimeView::changed, this, qOverload<>(&QWidget::update));
    connect(project, &Project::changed, this, qOverload<>(&QWidget::update));
    connect(project, &Project::loaded, this, qOverload<>(&QWidget::update));
}

double OverviewStrip::span() const {
    return std::max({m_project->duration() * 1.05, m_view->start() + m_view->length(), 10.0});
}

double OverviewStrip::xOf(double t) const { return t / span() * width(); }
double OverviewStrip::timeAt(double x) const { return std::clamp(x / std::max(1, width()), 0.0, 1.0) * span(); }

void OverviewStrip::paintEvent(QPaintEvent *) {
    QPainter p(this);
    const QPalette &pal = palette();
    p.fillRect(rect(), pal.color(QPalette::Window).darker(108));
    const QList<MtTrack> tracks = m_project->tracks();
    if (!tracks.isEmpty()) {
        const double rowH = std::max(1.0, (height() - 4.0) / tracks.size());
        for (const MtClip &c : m_project->clips()) {
            QColor col = c.color;
            col.setAlpha(c.muted ? 90 : 200);
            const double y = 2 + c.track * rowH;
            p.fillRect(QRectF(xOf(c.start), y, std::max(1.0, xOf(c.end()) - xOf(c.start)), std::max(1.0, rowH - 1)), col);
        }
    }
    const QRectF win(xOf(m_view->start()), 0, std::max(4.0, xOf(m_view->start() + m_view->length()) - xOf(m_view->start())),
                     height() - 1);
    QColor fill = pal.color(QPalette::Highlight);
    fill.setAlpha(50);
    p.fillRect(win, fill);
    p.setPen(QPen(pal.color(QPalette::Highlight), 1.5));
    p.drawRect(win);
}

void OverviewStrip::mousePressEvent(QMouseEvent *e) {
    const double x = e->position().x();
    const double a = xOf(m_view->start()), b = xOf(m_view->start() + m_view->length());
    if (std::abs(x - a) <= kEdge)
        m_drag = Drag::Left;
    else if (std::abs(x - b) <= kEdge)
        m_drag = Drag::Right;
    else if (x > a && x < b) {
        m_drag = Drag::Move;
        m_grab = timeAt(x) - m_view->start();
    } else {
        // Beside the window: that time to the middle, and keep dragging.
        m_drag = Drag::Move;
        m_grab = m_view->length() / 2;
        m_view->setRange(std::max(0.0, timeAt(x) - m_grab), m_view->length());
    }
}

void OverviewStrip::mouseMoveEvent(QMouseEvent *e) {
    const double x = e->position().x();
    if (m_drag == Drag::None) {
        const double a = xOf(m_view->start()), b = xOf(m_view->start() + m_view->length());
        setCursor(std::abs(x - a) <= kEdge || std::abs(x - b) <= kEdge ? Qt::SizeHorCursor : Qt::OpenHandCursor);
        return;
    }
    const double t = timeAt(x), end = m_view->start() + m_view->length();
    switch (m_drag) {
    case Drag::Move:
        m_view->setRange(std::max(0.0, t - m_grab), m_view->length());
        break;
    case Drag::Left:
        if (end - t > 0.01)
            m_view->setRange(t, end - t);
        break;
    case Drag::Right:
        if (t - m_view->start() > 0.01)
            m_view->setRange(m_view->start(), t - m_view->start());
        break;
    case Drag::None:
        break;
    }
}

void OverviewStrip::mouseReleaseEvent(QMouseEvent *) { m_drag = Drag::None; }

void OverviewStrip::mouseDoubleClickEvent(QMouseEvent *) {
    m_view->setRange(0, std::max(10.0, m_project->duration() * 1.05));
}

void OverviewStrip::wheelEvent(QWheelEvent *e) {
    const double steps = e->angleDelta().y() / 120.0;
    m_view->zoomAt(std::pow(1.25, steps), timeAt(e->position().x()));
    e->accept();
}
