// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.
#pragma once

#include <QHash>
#include <QList>
#include <QTimer>
#include <QWidget>

#include "Project.h"

class TimeView;

// The Multitrack's lanes (upstream's multitrack.rs editor): the session's
// tracks stacked, their clips drawn with the audio they play (gain and
// fades applied), the time selection, markers, cursor and playhead.
//
// Move tool: drag a clip in time and between tracks (Alt: a copy; with
// several selected they move together), drag its ends to trim, the
// squares at its top corners to fade (up/down bends the curve), the one
// at its top middle for its gain; Ctrl+click adds a clip to the
// selection; drag in empty space for a time selection. Razor: click a
// clip to split it. Time Selection: drag anywhere to select time.
// Moves snap to clip edges, the cursor and markers within 8 px, else to
// ruler marks. Esc during a drag puts things back.
//
// Wheel: plain scrolls the tracks, Ctrl zooms time at the pointer,
// Shift scrolls time, Alt resizes the track under the pointer.
// Drop files (from the Files panel or the desktop) onto a track to place
// them there.
class MultitrackView : public QWidget {
    Q_OBJECT
public:
    // How far (seconds) a dragged edge is pulled to a snap mark; 0 with Snapping off.
    double snapTol() const;
    enum Tool { Move, Razor, TimeSelect };
    Q_ENUM(Tool)

    MultitrackView(Project *project, TimeView *view, QWidget *parent = nullptr);
    QSize sizeHint() const override { return {800, 400}; }

    Tool tool() const { return m_tool; }
    void setTool(Tool t);
    int scroll() const { return m_scroll; }
    void setScroll(int px);
    // Height of every row and the room under them.
    int contentHeight() const;

    // Geometry (tests use these too).
    double timeToX(double t) const;
    double xToTime(double x) const;
    // The track row at `y`, or -1 (past the last: tracks().size()).
    int rowAt(double y) const;
    double rowTop(int row) const;
    QRectF clipRect(const MtClip &c) const;
    // The master's automation row (under the tracks), when it has lanes.
    bool hasMasterRow() const { return !m_masterLanes.isEmpty(); }
    QRectF masterRow() const;
    // A lane's drawing area in a row, and value <-> y there.
    static QRectF laneArea(const QRectF &row);
    static double valueToY(const QRectF &area, const MtLane &l, double v);
    static double yToValue(const QRectF &area, const MtLane &l, double y);

Q_SIGNALS:
    void scrolled(int px);
    void toolChanged(MultitrackView::Tool tool);
    void filesDropped(const QStringList &paths, int row, double t);
    // Double-click on a clip: open its file in the Waveform editor.
    void openClip(quint64 clip);

protected:
    void paintEvent(QPaintEvent *) override;
    void mousePressEvent(QMouseEvent *) override;
    void mouseMoveEvent(QMouseEvent *) override;
    void mouseReleaseEvent(QMouseEvent *) override;
    void mouseDoubleClickEvent(QMouseEvent *) override;
    void wheelEvent(QWheelEvent *) override;
    void keyPressEvent(QKeyEvent *) override;
    void contextMenuEvent(QContextMenuEvent *) override;
    void dragEnterEvent(QDragEnterEvent *) override;
    void dragMoveEvent(QDragMoveEvent *) override;
    void dropEvent(QDropEvent *) override;
    void leaveEvent(QEvent *) override;

private:
    enum class Hit { None, Body, LeftEdge, RightEdge, FadeIn, FadeOut, Gain, LanePoint, LaneLine };
    struct HitResult {
        Hit hit = Hit::None;
        int clip = -1; // index into m_clips
        // Lanes: whose (track id or -1), which lane, which point.
        qint64 owner = 0;
        int lane = -1, point = -1;
        double value = 0; // the lane's value under the pointer
    };
    // The lane shown in a row (track or master) and its rectangle.
    struct ShownLane {
        qint64 owner = 0;
        int lane = -1;
        MtLane data;
        QRectF row;
        double fallback = 0; // the control's value when it has no points
    };
    QList<ShownLane> shownLanes() const;
    HitResult laneHit(const QPointF &p) const;
    void drawLane(QPainter &p, const ShownLane &s);
    void reload();
    HitResult hitTest(const QPointF &p) const;
    Qt::CursorShape cursorFor(const HitResult &h) const;
    double rulerStep() const;
    void drawClip(QPainter &p, const MtClip &c, const QRectF &r);

    Project *m_project;
    TimeView *m_view;
    Tool m_tool = Move;
    int m_scroll = 0;
    QList<MtTrack> m_tracks;
    QList<MtClip> m_clips;
    QHash<quint64, QList<MtLane>> m_trackLanes; // tracks showing lanes
    QHash<quint64, QList<MtLane>> m_clipLanes;  // clips showing their own
    QList<MtLane> m_masterLanes;
    double m_playhead = -1;
    // A lane point being dragged.
    qint64 m_laneOwner = 0;
    int m_laneIndex = -1, m_pointIndex = -1;

    enum class Gesture { None, Pending, Clip, Select, Point };
    Gesture m_gesture = Gesture::None;
    Hit m_grab = Hit::None;
    quint64 m_grabClip = 0;
    QPointF m_pressPos;
    Qt::KeyboardModifiers m_pressMods;
    double m_anchor = 0;
    double m_hoverX = -1;
    // Alt+wheel on a track height: one undo step once the wheel rests.
    QTimer m_heightRest;
    // Redraws the pre-render labels while a track renders (their light runs).
    QTimer m_prerenderTick;
    void drawPrerender(QPainter &p);
};
