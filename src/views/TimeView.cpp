// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.
#include "views/TimeView.h"

#include <algorithm>
#include <cmath>

void TimeView::setDuration(double seconds, bool fit) {
    m_duration = std::max(0.0, seconds);
    if (fit)
        setRange(0.0, m_duration);
    else
        setRange(m_start, m_len);
}

void TimeView::setMinLength(double seconds) {
    m_minLen = std::max(1e-7, seconds);
    if (m_len < m_minLen)
        setRange(m_start, m_len);
}

void TimeView::setRange(double start, double length) {
    const double total = std::max(m_duration, 1e-6);
    double len = std::isfinite(length) ? length : total;
    len = std::clamp(len, std::min(m_minLen, total), total);
    start = std::isfinite(start) ? std::clamp(start, 0.0, total - len) : 0.0;
    if (start == m_start && len == m_len)
        return;
    m_start = start;
    m_len = len;
    Q_EMIT changed();
}

void TimeView::zoomAt(double factor, double anchor) {
    if (factor <= 0)
        return;
    const double frac = m_len > 0 ? (anchor - m_start) / m_len : 0.5;
    const double len = m_len / factor;
    setRange(anchor - frac * std::clamp(len, std::min(m_minLen, m_duration), m_duration), len);
}

void TimeView::scrollBy(double seconds) { setRange(m_start + seconds, m_len); }
