// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.
#pragma once

#include <QObject>
#include <QSettings>
#include <algorithm>

// The spectrum's tool in the Waveform editor (upstream's spec_tool): one
// of the spectral selection tools, or TimeSelect (the spectrum then
// selects time as the waveform always does), and the brush size. Since
// upstream 2.5.2 Box Select is on to begin with, beside the waveform's
// own time selection; picking the lit tool again turns it off. Shared by
// the toolbar, the menus and the spectral display.
class SpectralTools : public QObject {
    Q_OBJECT
public:
    enum Tool { TimeSelect, BoxSelect, LassoSelect, BrushSelect, SpotRepair };
    Q_ENUM(Tool)

    explicit SpectralTools(QObject *parent = nullptr) : QObject(parent) {
        m_brush = std::clamp(QSettings().value("spectral/brushPx", 24).toInt(), 4, 120);
    }

    Tool tool() const { return m_tool; }
    bool isSpectral() const { return m_tool != TimeSelect; }
    int brushPx() const { return m_brush; }

public Q_SLOTS:
    void setTool(Tool t) {
        if (t == m_tool)
            return;
        m_tool = t;
        Q_EMIT toolChanged(t);
    }
    // A spectral tool's button: that tool, or off (TimeSelect) when it is
    // the one already on. TimeSelect leaves the spectrum's tool alone
    // (the waveform's time selection is always on).
    void pick(Tool t) {
        if (t == TimeSelect)
            return;
        setTool(t == m_tool ? TimeSelect : t);
    }
    void setBrushPx(int px) {
        px = std::clamp(px, 4, 120);
        if (px == m_brush)
            return;
        m_brush = px;
        QSettings().setValue("spectral/brushPx", px);
        Q_EMIT brushChanged(px);
    }

Q_SIGNALS:
    void toolChanged(SpectralTools::Tool tool);
    void brushChanged(int px);

private:
    Tool m_tool = BoxSelect;
    int m_brush = 24;
};
