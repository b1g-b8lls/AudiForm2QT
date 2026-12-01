// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.
#pragma once

#include <QObject>
#include <QSettings>
#include <algorithm>

// The tool the Waveform editor's pointer uses: time selection, or one of
// the spectral selection tools (upstream's Tool), and the brush size.
// Shared by the toolbar, the menus and the spectral display.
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
    Tool m_tool = TimeSelect;
    int m_brush = 24;
};
