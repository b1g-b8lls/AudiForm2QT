// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.
#pragma once

#include "views/TimeLaneView.h"

// Every channel's waveform: min/max bars per pixel zoomed out, the
// samples joined up (with dots once they spread out) zoomed in. Alt+wheel
// zooms the amplitude (display only). Click a channel's name to switch
// it off or on; Ctrl+click for that channel alone.
class WaveformView : public TimeLaneView {
    Q_OBJECT
public:
    WaveformView(Session *session, TimeView *view, QWidget *parent = nullptr);
    QSize sizeHint() const override { return {800, 260}; }

    // Display-only amplitude zoom, 0.25x to 16x.
    float amp() const { return m_amp; }
    void zoomAmp(double notches);
    void resetAmp();
    // --- chrome: the level knob's waiting level (src/views/LevelHud),
    // drawn over what it changes: the selection (or the whole file), the
    // channels switched on. 1 for none.
    void setPendingGain(float gain);
    float pendingGain() const { return m_pendingGain; }
    // --- end chrome

protected:
    void drawContent(QPainter &p, qreal dpr) override;
    void paintBackdrop(QPainter &p, bool empty) override;
    bool invertsSelection() const override;
    QString placeholderText() const override;
    void wheelAlt(double notches) override { zoomAmp(notches); }
    bool hasChannelSwitches() const override { return true; }
    void resizeEvent(QResizeEvent *) override;

private:
    void drawDbScale(QPainter &p, int ch, const QRectF &lane);
    void drawChannel(QPainter &p, int ch, const QRectF &lane, int columns, qreal dpr);
    void updateMinLength();

    float m_amp = 1.0f;
    float m_pendingGain = 1.0f; // --- chrome: the level knob
};
