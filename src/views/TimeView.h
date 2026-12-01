// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.
#pragma once

#include <QObject>

// The stretch of time an editor shows (start and length, in seconds),
// shared by the ruler, the waveform and the scrollbar. Always kept
// inside the file and no narrower than the zoom limit.
class TimeView : public QObject {
    Q_OBJECT
public:
    using QObject::QObject;

    double start() const { return m_start; }
    double length() const { return m_len; }
    double end() const { return m_start + m_len; }
    double duration() const { return m_duration; }
    bool contains(double t) const { return t >= m_start && t <= end(); }

    // The file's length changed: with `fit` the whole file shows,
    // otherwise the view keeps its place as far as it can.
    void setDuration(double seconds, bool fit);
    // The narrowest the view may get (seconds), from the zoom limit.
    void setMinLength(double seconds);

    void setRange(double start, double length);
    // Zooms by `factor` (> 1 zooms in) keeping time `anchor` at the same
    // place on screen.
    void zoomAt(double factor, double anchor);
    void scrollBy(double seconds);
    void fit() { setRange(0.0, m_duration); }

Q_SIGNALS:
    void changed();

private:
    double m_start = 0.0;
    double m_len = 1.0;
    double m_duration = 0.0;
    double m_minLen = 1e-4;
};
