// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.
#pragma once

#include <QWidget>

class Project;
class QComboBox;
class QDoubleSpinBox;
class QLabel;
class RoomView;

// The 3D Space panel (after AudiForm 2's): the session's speaker layout
// and how it is heard, the room seen from above (front at the top) with
// each placed track as a dot (a stereo track a pair about its spot), and
// the picked track's height, size, width, turn, LFE send, spread and
// Spatialize. Drag a dot to move it; the wheel raises or lowers it,
// Shift+wheel turns a pair. Each drag or change is one undo step.
class SpacePanel : public QWidget {
    Q_OBJECT
public:
    explicit SpacePanel(Project *project, QWidget *parent = nullptr);
    RoomView *room() const { return m_room; }
    void pick(quint64 track);
    quint64 picked() const { return m_picked; }

private:
    void reload();
    void loadSpot();
    void edit(bool final);

    Project *m_project;
    QComboBox *m_layout, *m_monitor, *m_mode;
    RoomView *m_room;
    QLabel *m_name;
    QDoubleSpinBox *m_z, *m_size, *m_width, *m_rot, *m_lfe, *m_spread, *m_spatialize;
    quint64 m_picked = 0;
    bool m_loading = false, m_gesture = false;
};

// The room from above.
class RoomView : public QWidget {
    Q_OBJECT
public:
    RoomView(Project *project, SpacePanel *panel);
    QPointF toScreen(double x, double y) const;
    QPointF toRoom(QPointF p) const;

protected:
    void paintEvent(QPaintEvent *) override;
    void mousePressEvent(QMouseEvent *e) override;
    void mouseMoveEvent(QMouseEvent *e) override;
    void mouseReleaseEvent(QMouseEvent *) override;
    void wheelEvent(QWheelEvent *e) override;
    QSize sizeHint() const override { return {300, 300}; }
    QSize minimumSizeHint() const override { return {160, 160}; }

private:
    quint64 trackAt(QPointF p) const;
    Project *m_project;
    SpacePanel *m_panel;
    quint64 m_drag = 0;
};
