// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.
#include "chrome/ChromeFx.h"

#include <algorithm>

#include "Theme.h"

ChromeFx *ChromeFx::instance() {
    static ChromeFx *fx = new ChromeFx;
    return fx;
}

ChromeFx::ChromeFx() {
    m_timer.setInterval(33);
    connect(&m_timer, &QTimer::timeout, this, &ChromeFx::step);
    connect(Theme::instance(), &Theme::changed, this, &ChromeFx::wake);
    m_since.start();
    m_heard.start();
    wake();
}

void ChromeFx::feed(double peak) {
    m_peak = peak;
    m_heard.restart();
    wake();
}

void ChromeFx::setPointer(const QPointF &global) {
    m_pointer = global;
    m_hasPointer = true;
}

void ChromeFx::hold(const void *who, bool on) {
    if (on) {
        m_holds.insert(who);
        wake();
    } else {
        m_holds.remove(who);
    }
}

bool ChromeFx::animating() const {
    const Theme::Colors &th = Theme::instance()->colors();
    return th.motion > 0 || m_beat.pulse > 0 || m_beat.level > 1e-3 || m_heard.elapsed() < 500 || !m_holds.isEmpty();
}

void ChromeFx::wake() {
    if (!m_timer.isActive()) {
        m_last = m_since.elapsed();
        m_timer.start();
    }
}

void ChromeFx::step() {
    const qint64 now = m_since.elapsed();
    m_dt = std::clamp((now - m_last) / 1000.0, 0.0, 0.1);
    m_last = now;
    m_clock = now / 1000.0;
    const Theme::Colors &th = Theme::instance()->colors();
    m_t += m_dt * std::max(0.0, th.motion);
    // Levels stop coming when playback stops: the level falls away.
    m_beat.step(m_dt, m_heard.elapsed() > 250 ? 0.0 : m_peak, th.reactive);
    Q_EMIT tick();
    if (!animating())
        m_timer.stop();
}
