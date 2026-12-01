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
};
