// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.
#pragma once

#include <QString>
#include <cmath>

// "m:ss.mmm", or "h:mm:ss.mmm" from an hour on.
inline QString formatTime(double seconds) {
    if (!std::isfinite(seconds) || seconds < 0)
        seconds = 0;
    const qint64 ms = static_cast<qint64>(std::llround(seconds * 1000.0));
    const qint64 h = ms / 3'600'000;
    const qint64 m = (ms / 60'000) % 60;
    const qint64 s = (ms / 1000) % 60;
    const qint64 rem = ms % 1000;
    if (h > 0)
        return QStringLiteral("%1:%2:%3.%4")
            .arg(h)
            .arg(m, 2, 10, QLatin1Char('0'))
            .arg(s, 2, 10, QLatin1Char('0'))
            .arg(rem, 3, 10, QLatin1Char('0'));
    return QStringLiteral("%1:%2.%3")
        .arg(m)
        .arg(s, 2, 10, QLatin1Char('0'))
        .arg(rem, 3, 10, QLatin1Char('0'));
}
