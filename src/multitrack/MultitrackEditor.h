// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.
#pragma once

#include <QWidget>

class MultitrackView;
class Project;
class QScrollBar;
class TimeRuler;
class TimeView;
class TrackHeaders;
class Knob;
class QLabel;
class QToolButton;

class HeaderStrip : public QWidget {
    Q_OBJECT
public:
    HeaderStrip(Project *project, TrackHeaders *headers, QWidget *parent);

private:
    void sync();
    Project *m_project;
    QToolButton *m_metronome;
};

class MasterHeader : public QWidget {
    Q_OBJECT
public:
    MasterHeader(Project *project, QWidget *parent);
Q_SIGNALS:
    void rackRequested();

private:
    void sync();
    Project *m_project;
    Knob *m_volume, *m_pan;
    QToolButton *m_fx, *m_mono, *m_invert;
    QLabel *m_device;
    bool m_syncing = false;
};

// The Multitrack editor: the ruler over the lanes, the track headers
// beside them, and the scrollbars; its own time view (it reaches past
// the last clip, so there is room to move clips later). Follows the
// playhead while the session plays.
class MultitrackEditor : public QWidget {
    Q_OBJECT
public:
    explicit MultitrackEditor(Project *project, QWidget *parent = nullptr);

    TimeView *timeView() const { return m_view; }
    class OverviewStrip *overview() const { return m_overview; }
    MultitrackView *lanes() const { return m_lanes; }
    TrackHeaders *headers() const { return m_headers; }
    TimeRuler *ruler() const { return m_ruler; }

    MasterHeader *masterHeader() const { return m_master; }
    void scaleTrackHeights(double factor);
Q_SIGNALS:
    void masterRackRequested();
public Q_SLOTS:
    void zoomIn();
    void zoomOut();
    void zoomFull();
    void zoomToSelection();

private:
    void syncDuration(bool fit);
    void syncScrollBars();

    Project *m_project;
    TimeView *m_view;
    class OverviewStrip *m_overview = nullptr;
    TimeRuler *m_ruler;
    TrackHeaders *m_headers;
    MultitrackView *m_lanes;
    QScrollBar *m_hscroll;
    QScrollBar *m_vscroll;
    MasterHeader *m_master;
};
