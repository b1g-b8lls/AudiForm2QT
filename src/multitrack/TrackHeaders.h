// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.
#pragma once

#include <QHash>
#include <QWidget>

#include "Project.h"

class QLineEdit;
class QMenu;
class QSlider;
class QToolButton;
class TrackHeader;

// The track headers beside the Multitrack's lanes, scrolled with them:
// per track its name (double-click to rename), Mute and Solo (Ctrl+click
// Solo: this one only), volume and pan, and on right-click its output,
// sends, colour, order and Delete. Drag a header's bottom edge to resize
// the track (double-click it: the usual height).
class TrackHeaders : public QWidget {
    Q_OBJECT
public:
    static constexpr int kWidth = 210;

    explicit TrackHeaders(Project *project, QWidget *parent = nullptr);
    QSize sizeHint() const override { return {kWidth, 200}; }
    void setScroll(int px);
    TrackHeader *header(int row) const;

protected:
    void paintEvent(QPaintEvent *) override;
    void contextMenuEvent(QContextMenuEvent *) override;
    void resizeEvent(QResizeEvent *) override;

private:
    void reload();
    void place();

    Project *m_project;
    QList<TrackHeader *> m_headers;
    int m_scroll = 0;
};

// One track's header.
class TrackHeader : public QWidget {
    Q_OBJECT
public:
    TrackHeader(Project *project, QWidget *parent);
    void setTrack(const MtTrack &t, int row);
    quint64 trackId() const { return m_track.id; }
    QToolButton *muteButton() const { return m_mute; }
    QToolButton *soloButton() const { return m_solo; }
    QToolButton *armButton() const { return m_arm; }
    QSlider *volume() const { return m_volume; }

    // The track's menu (also from the lanes' header area).
    static void fillMenu(QMenu &menu, Project *project, const MtTrack &t, int row, QWidget *parent);

protected:
    bool eventFilter(QObject *watched, QEvent *e) override;
    void paintEvent(QPaintEvent *) override;
    void mousePressEvent(QMouseEvent *) override;
    void mouseMoveEvent(QMouseEvent *) override;
    void mouseReleaseEvent(QMouseEvent *) override;
    void mouseDoubleClickEvent(QMouseEvent *) override;
    void contextMenuEvent(QContextMenuEvent *) override;

private:
    Project *m_project;
    MtTrack m_track;
    int m_row = 0;
    QLineEdit *m_name;
    QToolButton *m_mute, *m_solo, *m_arm;
    QSlider *m_volume, *m_pan;
    bool m_resizing = false;
    double m_pressY = 0, m_pressH = 0;
};
