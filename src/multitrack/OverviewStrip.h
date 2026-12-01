// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.
#pragma once

#include <QWidget>

class Project;
class TimeView;

// The Multitrack's overview strip above the ruler (after AudiForm 2's):
// the whole session in miniature, one thin row per track, the part in view
// as a window. Drag the window to scroll, drag one of its ends to zoom with
// the other held, click beside it to bring that time to the middle (and
// keep dragging), double-click to see the whole session; the wheel zooms
// at the pointer.
class OverviewStrip : public QWidget {
    Q_OBJECT
public:
    OverviewStrip(Project *project, TimeView *view, QWidget *parent = nullptr);
    double span() const;           // the time across the strip
    double xOf(double t) const;
    double timeAt(double x) const;

protected:
    void paintEvent(QPaintEvent *) override;
    void mousePressEvent(QMouseEvent *e) override;
    void mouseMoveEvent(QMouseEvent *e) override;
    void mouseReleaseEvent(QMouseEvent *) override;
    void mouseDoubleClickEvent(QMouseEvent *) override;
    void wheelEvent(QWheelEvent *e) override;
    QSize sizeHint() const override { return {400, 22}; }

private:
    enum class Drag { None, Move, Left, Right };
    Project *m_project;
    TimeView *m_view;
    Drag m_drag = Drag::None;
    double m_grab = 0; // where in the window it was grabbed (seconds)
};
