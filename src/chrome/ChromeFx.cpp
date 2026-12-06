// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.
#include "chrome/ChromeFx.h"

#include <algorithm>

#include <QGuiApplication>
#include <QWindow>

#include "Prefs.h"
#include "Theme.h"

namespace {
// About 30 a second while the music moves the chrome (or it is held).
constexpr int kLiveMs = 33;
// While every window is minimised or hidden: nothing shows, but the
// clock keeps going (and notices a window coming back).
constexpr int kHiddenMs = 250;

bool anyWindowShows() {
    for (QWindow *w : QGuiApplication::topLevelWindows())
        if (w->isVisible() && w->visibility() != QWindow::Minimized && w->visibility() != QWindow::Hidden)
            return true;
    return false;
}
} // namespace

ChromeFx *ChromeFx::instance() {
    static ChromeFx *fx = new ChromeFx;
    return fx;
}

ChromeFx::ChromeFx() {
    m_timer.setInterval(kLiveMs);
    connect(&m_timer, &QTimer::timeout, this, &ChromeFx::step);
    connect(Theme::instance(), &Theme::changed, this, &ChromeFx::wake);
    connect(Prefs::instance(), &Prefs::changed, this, [this] {
        m_pace = 0;
        m_paced = 0;
        wake();
    });
    m_since.start();
    m_heard.start();
    wake();
}

void ChromeFx::feed(double peak) {
    m_peak = peak;
    // Levels come every tick, stopped too (as silence): only sound counts
    // as the music moving the chrome.
    if (peak > 1e-5) {
        m_heard.restart();
        wake();
    }
}

void ChromeFx::setPointer(const QPointF &global) {
    m_pointer = global;
    m_hasPointer = true;
}

void ChromeFx::hold(const void *who, bool on, bool live) {
    if (on) {
        m_holds.insert(who);
        if (live)
            m_liveHolds.insert(who);
        else
            m_liveHolds.remove(who);
        wake();
    } else {
        m_holds.remove(who);
        m_liveHolds.remove(who);
    }
}

bool ChromeFx::animating() const {
    const Theme::Colors &th = Theme::instance()->colors();
    return th.motion > 0 || m_beat.pulse > 0 || m_beat.level > 1e-3 || m_heard.elapsed() < 500 || !m_holds.isEmpty();
}

void ChromeFx::wake() {
    if (!m_timer.isActive()) {
        m_last = m_since.elapsed();
        m_timer.start(interval());
    }
}

int ChromeFx::interval() const {
    if (!anyWindowShows())
        return kHiddenMs;
    const int fps = Prefs::animFps();
    const int idle = fps > 0 ? 1000 / fps : 16; // 0: about the screen's rate
    // The music (or a splash) moving it: at least ~30.
    const bool live = m_beat.pulse > 0 || m_beat.level > 1e-3 || m_heard.elapsed() < 500 || !m_liveHolds.isEmpty();
    return live ? std::min(idle, kLiveMs) : idle;
}

void ChromeFx::pace(double gap) {
    // Upstream's Auto: how fast frames really come while the theme
    // animates; a device that keeps missing the pace gets the lighter look.
    if (Prefs::visualsMode() != Prefs::VisualsAuto || Prefs::autoLite() || !Prefs::themeAnimates() ||
        Theme::instance()->colors().motion <= 0 || gap >= 0.5 || m_timer.interval() == kHiddenMs)
        return;
    m_pace = m_paced == 0 ? gap : m_pace * 0.97 + gap * 0.03;
    ++m_paced;
    if (m_paced > 120 && m_pace > std::max(0.055, 1.25 * m_timer.interval() / 1000.0)) {
        Prefs::setAutoLite();
        Q_EMIT autoLiteChosen();
    }
}

void ChromeFx::step() {
    const qint64 now = m_since.elapsed();
    const double gap = (now - m_last) / 1000.0;
    m_dt = std::clamp(gap, 0.0, 0.1);
    m_last = now;
    pace(gap);
    m_clock = now / 1000.0;
    const Theme::Colors &th = Theme::instance()->colors();
    m_t += m_dt * std::max(0.0, th.motion);
    // Levels stop coming when playback stops: the level falls away.
    m_beat.step(m_dt, m_heard.elapsed() > 250 ? 0.0 : m_peak, th.reactive);
    if (m_timer.interval() != kHiddenMs)
        Q_EMIT tick();
    if (!animating())
        m_timer.stop();
    else if (const int ms = interval(); ms != m_timer.interval())
        m_timer.setInterval(ms);
}
