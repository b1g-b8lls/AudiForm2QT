// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.
#pragma once

#include <QWidget>

class Session;
class TimeView;

// Time labels over the waveform, with the file's markers. Click sets the
// cursor (on a marker: goes to it); the plain wheel zooms at the pointer
// and Shift+wheel scrolls (upstream's ruler rules). Right-click: Add
// Marker there.
class TimeRuler : public QWidget {
    Q_OBJECT
public:
    TimeRuler(Session *session, TimeView *view, int leftMargin, QWidget *parent = nullptr);
    QSize sizeHint() const override { return {400, fontMetrics().height() + 10}; }
    QSize minimumSizeHint() const override { return sizeHint(); }

protected:
    void paintEvent(QPaintEvent *) override;
    void mousePressEvent(QMouseEvent *) override;
    void mouseMoveEvent(QMouseEvent *) override;
    void wheelEvent(QWheelEvent *) override;
    void contextMenuEvent(QContextMenuEvent *) override;

private:
    double xToTime(double x) const;
    double timeToX(double t) const;
    // The marker drawn within a few pixels of `x`, or -1.
    int markerAt(double x) const;

    Session *m_session;
    TimeView *m_view;
    int m_left;
};
