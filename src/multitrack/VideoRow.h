// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.
// Adapted from AudiForm 2's app/src/video.rs (`row`) and the Video track
// button of its track_views.rs header strip.
#pragma once

#include <QHash>
#include <QImage>
#include <QWidget>

#include "rust/cxx.h"

class Project;
class QGridLayout;
class QToolButton;
class TimeView;
namespace af2 {
struct Video;
}

// The session's video row along the top of the Multitrack, under the
// ruler and over the tracks (it is not a track): its header (VIDEO, the
// file's name, a cross that takes it out of the session) and its
// thumbnails on the timeline. Dragging the row moves the video.
namespace VideoRow {
constexpr int kHeight = 30; // upstream's ROW_H

// Puts the row under the corner strip and the ruler of a Multitrack
// editor's grid, and the strip's Video track button beside its metronome.
void install(QGridLayout *grid, QWidget *corner, QWidget *ruler, Project *project, TimeView *view);
} // namespace VideoRow

class VideoHead : public QWidget {
    Q_OBJECT
public:
    explicit VideoHead(Project *project, QWidget *parent = nullptr);
    QRect crossRect() const;

protected:
    void paintEvent(QPaintEvent *) override;
    void mouseMoveEvent(QMouseEvent *) override;
    void mousePressEvent(QMouseEvent *) override;
    void leaveEvent(QEvent *) override;

private:
    Project *m_project;
    bool m_crossHot = false;
};

class VideoLane : public QWidget {
    Q_OBJECT
public:
    VideoLane(Project *project, TimeView *view, QWidget *parent = nullptr);
    ~VideoLane() override;
    // For tests: thumbnails decoded so far.
    int thumbCount() const { return m_count; }

protected:
    void paintEvent(QPaintEvent *) override;
    void mousePressEvent(QMouseEvent *) override;
    void mouseMoveEvent(QMouseEvent *) override;
    void mouseReleaseEvent(QMouseEvent *) override;

private:
    double timeToX(double t) const;
    void poll();
    Project *m_project;
    TimeView *m_view;
    rust::Box<af2::Video> m_video;
    QString m_path;
    QHash<int, QImage> m_pics; // by index
    QList<double> m_times;
    double m_step = 0;
    int m_count = 0;
    bool m_done = false;
    QString m_error;
    bool m_dragging = false;
    double m_dragX = 0, m_dragStart = 0;
};
