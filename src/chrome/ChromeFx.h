// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.
#pragma once

#include <QElapsedTimer>
#include <QObject>
#include <QPointF>
#include <QSet>
#include <QTimer>

#include "Brand.h"

// The theme chrome's clock (upstream's hud.rs Fx): the theme's own time
// (seconds scaled by its `motion`), real time, the output level smoothed
// and a beat flash (`pulse`, by its `reactive`), and the pointer. Ticks
// about 30 times a second while anything moves (or something holds it
// awake), so the chrome redraws only then.
class ChromeFx : public QObject {
    Q_OBJECT
public:
    static ChromeFx *instance();

    double t() const { return m_t; }           // the theme's clock (by motion)
    double clock() const { return m_clock; }   // seconds since start, real
    double dt() const { return m_dt; }         // the last tick's step
    double level() const { return m_beat.level; }
    double pulse() const { return m_beat.pulse; }
    QPointF pointer() const { return m_pointer; } // global position
    bool pointerKnown() const { return m_hasPointer; }

    // The output's louder side (linear), as the meters see it.
    void feed(double peak);
    void setPointer(const QPointF &global);
    // Keeps ticking while `who` holds it (a splash, a running light...).
    void hold(const void *who, bool on);
    // True while something moves on its own.
    bool animating() const;

Q_SIGNALS:
    void tick();

private:
    ChromeFx();
    void wake();
    void step();
    QTimer m_timer;
    QElapsedTimer m_since, m_heard;
    qint64 m_last = 0;
    double m_t = 0, m_clock = 0, m_dt = 0, m_peak = 0;
    Brand::Beat m_beat;
    QPointF m_pointer;
    bool m_hasPointer = false;
    QSet<const void *> m_holds;
};
