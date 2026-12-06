// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.
#pragma once

#include <QHash>
#include <QPair>
#include <QWidget>

class QScrollBar;
class QStackedLayout;
class QSplitter;
class SpectralTools;
class SpectralView;
class Session;
class TimeRuler;
class TimeView;
class WaveformView;

// The Waveform editor: ruler, waveform, spectrum and time scrollbar over
// one shared TimeView, plus the zoom commands and the pointer tools.
// Follows the playhead when it runs off the view, and keeps each open
// file's view for when it comes back to the front.
class WaveformEditor : public QWidget {
    Q_OBJECT
public:
    explicit WaveformEditor(Session *session, QWidget *parent = nullptr);

    TimeView *timeView() const { return m_view; }
    WaveformView *waveform() const { return m_wave; }
    SpectralView *spectral() const { return m_spectral; }
    SpectralTools *tools() const { return m_tools; }
    class OverviewStrip *overview() const { return m_overview; }
    bool isSpectralVisible() const;
    class LevelHud *levelHud() const { return m_hud; } // --- chrome: the level knob

public Q_SLOTS:
    void zoomIn();
    void zoomOut();
    void zoomToSelection();
    void zoomFull();
    void ampIn();
    void ampOut();
    void ampReset();
    void setSpectralVisible(bool on);

private:
    // Where keyboard zoom centres: the playhead or cursor when in view,
    // otherwise the middle.
    double zoomAnchor() const;
    void syncScrollBar();
    void followPlayhead(double t);
    void frontChanged();
    void reveal(double t);

    Session *m_session;
    SpectralTools *m_tools;
    TimeView *m_view;
    TimeRuler *m_ruler;
    WaveformView *m_wave;
    SpectralView *m_spectral;
    QSplitter *m_split;
    QScrollBar *m_scroll;
    QStackedLayout *m_pages;
    class OverviewStrip *m_overview;
    class LevelHud *m_hud = nullptr; // --- chrome: the level knob
    double m_lastDuration = 0.0;
    qint64 m_frontId = -1;
    QHash<qint64, QPair<double, double>> m_views; // id -> (start, length)
};
