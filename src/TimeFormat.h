// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.
#pragma once

#include <QString>
#include <QStringList>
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

// A ruler label with `decimals` digits after the seconds: "1:05", "0:01.25".
inline QString formatTimeLabel(double seconds, int decimals) {
    if (!std::isfinite(seconds) || seconds < 0)
        seconds = 0;
    const double scale = std::pow(10.0, decimals);
    const double rounded = std::round(seconds * scale) / scale;
    const qint64 whole = static_cast<qint64>(std::floor(rounded + 1e-9));
    const qint64 h = whole / 3600, m = (whole / 60) % 60, s = whole % 60;
    QString out = h > 0 ? QStringLiteral("%1:%2:%3").arg(h).arg(m, 2, 10, QLatin1Char('0')).arg(s, 2, 10, QLatin1Char('0'))
                        : QStringLiteral("%1:%2").arg(m).arg(s, 2, 10, QLatin1Char('0'));
    if (decimals > 0) {
        const qint64 frac = std::llround((rounded - whole) * scale);
        out += QStringLiteral(".%1").arg(frac, decimals, 10, QLatin1Char('0'));
    }
    return out;
}

// Reads "h:mm:ss.mmm", "m:ss.mmm" or plain seconds ("12.5"). `ok` says
// whether it was a time at all.
inline double parseTime(const QString &text, bool *ok) {
    const QStringList parts = text.trimmed().split(QLatin1Char(':'));
    double total = 0;
    bool good = !parts.isEmpty() && parts.size() <= 3;
    for (const QString &p : parts) {
        bool k = false;
        const double v = p.toDouble(&k);
        good = good && k && v >= 0;
        total = total * 60 + v;
    }
    if (ok)
        *ok = good;
    return good ? total : 0.0;
}
