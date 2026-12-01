// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.
#pragma once

#include <QWidget>

// A compact stereo peak meter (two horizontal bars, -60..0 dBFS) with a
// falling bar and a peak hold.
class LevelMeter : public QWidget {
    Q_OBJECT
public:
    explicit LevelMeter(QWidget *parent = nullptr);
    QSize sizeHint() const override { return {160, 14}; }
    QSize minimumSizeHint() const override { return {60, 10}; }

public Q_SLOTS:
    // Linear peaks since the last call.
    void setLevels(float left, float right);
public:
    // The panel's big meter: L and R named, a dB scale between the bars and
    // a clip light at the end of each.
    void setScaled(bool on) { m_scaled = on; update(); }

protected:
    void paintEvent(QPaintEvent *) override;

private:
    struct Channel {
        double db = -120.0;
        double holdDb = -120.0;
        int holdTicks = 0;
    };
    void feed(Channel &c, float linear);

    Channel m_ch[2];
    bool m_scaled = false;
    void paintScaled(QPainter &p);
};
