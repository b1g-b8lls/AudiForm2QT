// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.
// Adapted from AudiForm 2's app/src/corners.rs, © The Audiform2
// contributors, GPL-3.0-or-later.
#pragma once

#include <QList>
#include <QObject>
#include <QPoint>
#include <QPointer>
#include <QRect>
#include <QSize>

class QDockWidget;
class QMainWindow;

// Four-corner (and T) dragging: where a vertical divider between panels
// meets a horizontal one, grabbing the meeting point moves both at once,
// in every direction, as Audiform did. Where dividers end on both sides of
// a vertical one at about the same height, the grab takes them all; each
// still moves alone when grabbed away from the meeting point.
//
// The dividers are the gaps QMainWindow leaves between its docks (and the
// central widget); a grab near where two of them meet is taken before
// QMainWindow's own one-divider drag, and moves the docks with
// QMainWindow::resizeDocks.
class DockCorners : public QObject {
    Q_OBJECT
public:
    // How near the meeting point the pointer must be (upstream's GRAB).
    static constexpr int kGrab = 7;

    static DockCorners *install(QMainWindow *window);

    // A divider: vertical (between panels side by side) or not, where it
    // is, and how far it runs.
    struct Divider {
        bool vertical = false;
        int at = 0, from = 0, to = 0;
        // A dock on each side (either may be null: the central widget).
        QPointer<QDockWidget> before, after;
    };
    struct Junction {
        QPoint at;
        int v = -1, h = -1; // indices into dividers()
    };
    QList<Divider> dividers() const;
    QList<Junction> junctions(const QList<Divider> &d) const;
    // The dividers to move for a grab at junction `k`: every vertical and
    // horizontal one meeting there (verticals, then horizontals).
    static QPair<QList<int>, QList<int>> grabbed(const QList<Junction> &list, int k);
    // The junction under `pos` (window coordinates), or -1.
    int junctionAt(const QList<Junction> &list, const QPoint &pos) const;

protected:
    bool eventFilter(QObject *o, QEvent *e) override;

private:
    explicit DockCorners(QMainWindow *window);
    void moveBy(const QPoint &d);

    QMainWindow *m_window;
    bool m_cursorSet = false;
    // While a meeting point is held: what moves and how it started.
    struct Held {
        QPointer<QDockWidget> dock;
        Qt::Orientation orientation;
        int sign = 1; // +1: the dock is before the divider
        int start = 0;
    };
    QList<Held> m_held;
    QPoint m_press;
    bool m_dragging = false;
};
