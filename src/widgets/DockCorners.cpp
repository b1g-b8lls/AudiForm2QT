// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.
// Adapted from AudiForm 2's app/src/corners.rs, © The Audiform2
// contributors, GPL-3.0-or-later.
#include "widgets/DockCorners.h"

#include <QDockWidget>
#include <QMainWindow>
#include <QMouseEvent>
#include <QStyle>
#include <QTabBar>
#include <algorithm>

namespace {
// The widest gap between two panels that is still a divider.
constexpr int kMaxGap = 12;

struct Pane {
    QRect r;
    QDockWidget *dock = nullptr; // null: the central widget
};
} // namespace

DockCorners *DockCorners::install(QMainWindow *window) {
    auto *c = new DockCorners(window);
    window->installEventFilter(c);
    window->setMouseTracking(true);
    return c;
}

DockCorners::DockCorners(QMainWindow *window) : QObject(window), m_window(window) {
    setObjectName("DockCorners");
}

QList<DockCorners::Divider> DockCorners::dividers() const {
    // The panels as laid out: docked docks (a tabbed group with its tab
    // bar) and the central widget.
    QList<Pane> panes;
    const auto docks = m_window->findChildren<QDockWidget *>(QString(), Qt::FindDirectChildrenOnly);
    for (QDockWidget *d : docks)
        if (d->isVisible() && !d->isFloating())
            panes.append({d->geometry(), d});
    for (QTabBar *bar : m_window->findChildren<QTabBar *>(QString(), Qt::FindDirectChildrenOnly)) {
        if (!bar->isVisible())
            continue;
        const QRect b = bar->geometry();
        for (Pane &p : panes)
            if (std::abs(p.r.left() - b.left()) <= 2 && std::abs(p.r.right() - b.right()) <= 2 &&
                (std::abs(p.r.bottom() + 1 - b.top()) <= 2 || std::abs(b.bottom() + 1 - p.r.top()) <= 2)) {
                p.r = p.r.united(b);
                break;
            }
    }
    if (QWidget *c = m_window->centralWidget(); c && c->isVisible())
        panes.append({c->geometry(), nullptr});

    QList<Divider> out;
    auto add = [&out](Divider d) {
        // One line between several pairs of panels is one divider.
        for (Divider &o : out)
            if (o.vertical == d.vertical && std::abs(o.at - d.at) <= 2 && d.from <= o.to + kMaxGap &&
                o.from <= d.to + kMaxGap) {
                o.from = std::min(o.from, d.from);
                o.to = std::max(o.to, d.to);
                if (!o.before)
                    o.before = d.before;
                if (!o.after)
                    o.after = d.after;
                return;
            }
        out.append(d);
    };
    for (const Pane &a : panes)
        for (const Pane &b : panes) {
            if (&a == &b)
                continue;
            // Side by side: a vertical divider between them.
            const int gx = b.r.left() - (a.r.right() + 1);
            const int y0 = std::max(a.r.top(), b.r.top()), y1 = std::min(a.r.bottom(), b.r.bottom());
            if (gx >= 0 && gx <= kMaxGap && y1 > y0)
                add({true, a.r.right() + 1 + gx / 2, y0, y1, a.dock, b.dock});
            // One above the other: a horizontal one.
            const int gy = b.r.top() - (a.r.bottom() + 1);
            const int x0 = std::max(a.r.left(), b.r.left()), x1 = std::min(a.r.right(), b.r.right());
            if (gy >= 0 && gy <= kMaxGap && x1 > x0)
                add({false, a.r.bottom() + 1 + gy / 2, x0, x1, a.dock, b.dock});
        }
    return out;
}

QList<DockCorners::Junction> DockCorners::junctions(const QList<Divider> &d) const {
    // Where vertical `v` meets horizontal `h`, if they do (a cross, or a
    // T where one ends on the other): upstream's meeting().
    QList<Junction> out;
    for (int v = 0; v < d.size(); ++v) {
        if (!d[v].vertical)
            continue;
        for (int h = 0; h < d.size(); ++h) {
            if (d[h].vertical)
                continue;
            const bool xOk = d[v].at >= d[h].from - kGrab && d[v].at <= d[h].to + kGrab;
            const bool yOk = d[h].at >= d[v].from - kGrab && d[h].at <= d[v].to + kGrab;
            if (xOk && yOk)
                out.append({QPoint(d[v].at, d[h].at), v, h});
        }
    }
    return out;
}

QPair<QList<int>, QList<int>> DockCorners::grabbed(const QList<Junction> &list, int k) {
    const QPoint at = list[k].at;
    QList<int> vs, hs;
    for (const Junction &j : list)
        if (std::abs(j.at.x() - at.x()) <= kGrab && std::abs(j.at.y() - at.y()) <= kGrab) {
            if (!vs.contains(j.v))
                vs.append(j.v);
            if (!hs.contains(j.h))
                hs.append(j.h);
        }
    return {vs, hs};
}

int DockCorners::junctionAt(const QList<Junction> &list, const QPoint &pos) const {
    int best = -1, bestD = 1 << 30;
    for (int k = 0; k < list.size(); ++k) {
        const QPoint d = pos - list[k].at;
        if (std::abs(d.x()) <= kGrab && std::abs(d.y()) <= kGrab && d.manhattanLength() < bestD) {
            best = k;
            bestD = d.manhattanLength();
        }
    }
    return best;
}

void DockCorners::moveBy(const QPoint &d) {
    // Each direction in one call, the docks on both sides of a divider
    // together (QMainWindow shares the room between them).
    for (Qt::Orientation o : {Qt::Horizontal, Qt::Vertical}) {
        QList<QDockWidget *> docks;
        QList<int> sizes;
        for (const Held &h : std::as_const(m_held)) {
            if (!h.dock || h.orientation != o)
                continue;
            const int by = o == Qt::Horizontal ? d.x() : d.y();
            docks << h.dock.data();
            sizes << std::max(1, h.start + h.sign * by);
        }
        if (!docks.isEmpty())
            m_window->resizeDocks(docks, sizes, o);
    }
}

bool DockCorners::eventFilter(QObject *o, QEvent *e) {
    if (o != m_window)
        return false;
    switch (e->type()) {
    case QEvent::MouseButtonPress: {
        auto *me = static_cast<QMouseEvent *>(e);
        if (me->button() != Qt::LeftButton)
            return false;
        const QList<Divider> d = dividers();
        const QList<Junction> list = junctions(d);
        const int k = junctionAt(list, me->position().toPoint());
        if (k < 0)
            return false;
        const auto [vs, hs] = grabbed(list, k);
        m_held.clear();
        auto hold = [this](const Divider &div, Qt::Orientation o) {
            for (auto [dock, sign] : {std::pair{div.before.data(), 1}, std::pair{div.after.data(), -1}}) {
                if (!dock)
                    continue;
                bool known = false;
                for (const Held &h : std::as_const(m_held))
                    known |= h.dock == dock && h.orientation == o;
                if (!known)
                    m_held.append({dock, o, sign, o == Qt::Horizontal ? dock->width() : dock->height()});
            }
        };
        for (int v : vs)
            hold(d[v], Qt::Horizontal);
        for (int h : hs)
            hold(d[h], Qt::Vertical);
        m_press = me->globalPosition().toPoint();
        m_dragging = true;
        m_window->setCursor(Qt::SizeAllCursor);
        m_cursorSet = true;
        return true;
    }
    case QEvent::MouseMove: {
        auto *me = static_cast<QMouseEvent *>(e);
        if (m_dragging) {
            moveBy(me->globalPosition().toPoint() - m_press);
            return true;
        }
        if (me->buttons() != Qt::NoButton)
            return false;
        [[fallthrough]];
    }
    case QEvent::HoverMove: {
        if (m_dragging)
            return true;
        const QPoint pos = e->type() == QEvent::HoverMove ? static_cast<QHoverEvent *>(e)->position().toPoint()
                                                          : static_cast<QMouseEvent *>(e)->position().toPoint();
        const bool over = junctionAt(junctions(dividers()), pos) >= 0;
        if (over) {
            m_window->setCursor(Qt::SizeAllCursor);
            m_cursorSet = true;
            return true;
        }
        if (m_cursorSet) {
            m_window->unsetCursor();
            m_cursorSet = false;
        }
        return false;
    }
    case QEvent::MouseButtonRelease:
        if (m_dragging && static_cast<QMouseEvent *>(e)->button() == Qt::LeftButton) {
            m_dragging = false;
            m_held.clear();
            return true;
        }
        return false;
    case QEvent::Leave:
        if (m_cursorSet && !m_dragging) {
            m_window->unsetCursor();
            m_cursorSet = false;
        }
        return false;
    default:
        return false;
    }
}
