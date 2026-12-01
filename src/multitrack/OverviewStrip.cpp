// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.
#include "multitrack/OverviewStrip.h"
#include "Session.h"
#include "Theme.h"
#include "rust/cxx.h"
#include "af2_bridge_cxx/lib.h"
#include <cmath>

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
    setUp();
    setToolTip(tr("The whole session: drag the window to scroll, its ends to zoom; double-click to see it all"));
    connect(project, &Project::changed, this, qOverload<>(&QWidget::update));
    connect(project, &Project::loaded, this, qOverload<>(&QWidget::update));
}

OverviewStrip::OverviewStrip(Session *session, TimeView *view, QWidget *parent)
    : QWidget(parent), m_session(session), m_view(view) {
    setUp();
    setObjectName("FileOverview");
    setToolTip(tr("The whole file: drag the window to scroll, its ends to zoom; double-click to see it all"));
    auto stale = [this] {
        m_stale = true;
        update();
    };
    for (auto sig : {&Session::loaded, &Session::currentChanged, &Session::audioChanged, &Session::documentsChanged})
        connect(session, sig, this, stale);
}

void OverviewStrip::setUp() {
    setObjectName("OverviewStrip");
    setFixedHeight(22);
    setMouseTracking(true);
    connect(m_view, &TimeView::changed, this, qOverload<>(&QWidget::update));
}

double OverviewStrip::whole() const {
    return m_session ? std::max(0.001, m_session->duration()) : std::max(10.0, m_project->duration() * 1.05);
}

double OverviewStrip::span() const {
    if (m_session)
        return std::max(0.001, m_session->duration());
    return std::max({m_project->duration() * 1.05, m_view->start() + m_view->length(), 10.0});
}

void OverviewStrip::paintFile(QPainter &p) {
    // The miniature is drawn once per file, size and edit.
    const qreal dpr = devicePixelRatioF();
    if (m_stale || m_cache.size() != size() * dpr) {
        m_stale = false;
        m_cache = QPixmap(size() * dpr);
        m_cache.setDevicePixelRatio(dpr);
        m_cache.fill(Qt::transparent);
        if (m_session->isLoaded() && width() > 0) {
            QPainter c(&m_cache);
            const int cols = width();
            const double frames = m_session->duration() * m_session->rate();
            const int chans = std::min(2, std::max(1, m_session->channels()));
            const double mid = height() / 2.0, half = height() / 2.0 - 2;
            QColor col = Theme::instance()->colors().wave;
            col.setAlpha(chans > 1 ? 170 : 230);
            for (int ch = 0; ch < chans; ++ch) {
                const rust::Vec<float> mm = m_session->editor().overview(static_cast<uint32_t>(ch), 0.0,
                                                                         std::max(1.0, frames / cols), static_cast<uint32_t>(cols));
                for (int x = 0; x < cols && size_t(2 * x + 1) < mm.size(); ++x) {
                    const float lo = mm[2 * x], hi = mm[2 * x + 1];
                    if (std::isnan(lo))
                        continue;
                    c.fillRect(QRectF(x, mid - hi * half, 1, std::max(1.0, double(hi - lo) * half)), col);
                }
            }
        }
    }
    p.drawPixmap(0, 0, m_cache);
}

double OverviewStrip::xOf(double t) const { return t / span() * width(); }
double OverviewStrip::timeAt(double x) const { return std::clamp(x / std::max(1, width()), 0.0, 1.0) * span(); }

void OverviewStrip::paintEvent(QPaintEvent *) {
    QPainter p(this);
    const QPalette &pal = palette();
    p.fillRect(rect(), pal.color(QPalette::Window).darker(108));
    if (m_session) {
        paintFile(p);
        if (!m_session->isLoaded())
            return;
    }
    const QList<MtTrack> tracks = m_project ? m_project->tracks() : QList<MtTrack>();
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
    m_view->setRange(0, whole());
}

void OverviewStrip::wheelEvent(QWheelEvent *e) {
    const double steps = e->angleDelta().y() / 120.0;
    m_view->zoomAt(std::pow(1.25, steps), timeAt(e->position().x()));
    e->accept();
}
