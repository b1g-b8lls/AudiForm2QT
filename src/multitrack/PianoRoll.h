// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.
#pragma once

#include <QList>
#include <QWidget>

class Project;
class QComboBox;
class QLabel;
class PianoGrid;

struct PianoNote {
    int pitch = 60;
    double start = 0, length = 1; // the clip's own beats
    int velocity = 100;
    float pan = 0, cents = 0;
};

// The Piano Roll for one MIDI clip (after AudiForm 2's): the keys down
// the left, the notes on a beat grid, the velocity lane under them.
//
// Draw (the default): click empty space for a note one grid step long,
// keep the button down to move it. Select: drag on empty space to pick the
// notes in a box (Shift-drag does this in Draw too). In both, drag a note's
// middle to move it and either end to stretch it; moving one picked note
// moves them all. Right-click a note to delete it. Notes land on the grid;
// hold Alt to leave it. Delete removes the picked notes, Ctrl+A picks all,
// Q quantizes (the picked notes, or all). Drag on the velocity lane to set
// velocities. Every gesture is one undo step.
//
// Getting around: wheel scrolls the keys, Shift+wheel scrolls time,
// Ctrl+wheel zooms time.
class PianoRoll : public QWidget {
    Q_OBJECT
public:
    explicit PianoRoll(Project *project, QWidget *parent = nullptr);

    void setClip(quint64 clip); // 0: none
    quint64 clip() const { return m_clip; }
    PianoGrid *grid() const { return m_grid; }
    double gridStep() const;
    bool drawTool() const;
    void quantize();
    // Copy, Cut, Paste (at the playhead when it is inside the clip, else
    // where the roll was last clicked) and Duplicate (right after them).
    void copyNotes();
    void cutNotes();
    void pasteNotes();
    void duplicateNotes();
    // A note tool on the picked notes (all when none): see mt_note_tool.
    void noteTool(int tool, double amount);
    double lastBeat = 0;  // where the roll was last clicked
    double quantStrength = 1, quantSwing = 0;
    // The lane under the notes: -1 velocity, -2 pan, -3 tuning, else a
    // controller (0..127, 128 aftertouch, 129 pitch bend).
    int lane() const;
    void setLane(int lane);

private:
    void refresh();

    Project *m_project;
    quint64 m_clip = 0;
    QLabel *m_title;
    QComboBox *m_gridBox, *m_toolBox, *m_laneBox;
    PianoGrid *m_grid;
};

// The keys, notes and velocity lane in one widget (testable by points).
class PianoGrid : public QWidget {
    Q_OBJECT
public:
    explicit PianoGrid(Project *project, PianoRoll *roll);

    void setClip(quint64 clip);
    void reload();
    const QList<PianoNote> &notes() const { return m_notes; }
    const QList<int> &picked() const { return m_picked; }
    void setPicked(const QList<int> &p);

    // Geometry, for tests and drawing.
    static constexpr int kKeysW = 52, kDrumKeysW = 104;
    int keysW() const { return m_drums ? kDrumKeysW : kKeysW; }
    static constexpr int kLaneH = 72;
    double beatToX(double b) const { return keysW() + (b - m_beat0) * m_pxPerBeat; }
    double xToBeat(double x) const { return (x - keysW()) / m_pxPerBeat + m_beat0; }
    double laneValueAt(double y) const; // 0..1 up the lane
    bool drums() const { return m_drums; }
    double pitchToY(int pitch) const { return (m_topPitch - pitch) * m_keyH; }
    int yToPitch(double y) const;
    QRectF noteRect(const PianoNote &n) const;
    double gridBottom() const { return height() - kLaneH; }
    void showPitch(int pitch); // scrolls so `pitch` is in view

protected:
    void paintEvent(QPaintEvent *) override;
    void mousePressEvent(QMouseEvent *e) override;
    void mouseMoveEvent(QMouseEvent *e) override;
    void mouseReleaseEvent(QMouseEvent *e) override;
    void wheelEvent(QWheelEvent *e) override;
    void keyPressEvent(QKeyEvent *e) override;
    bool event(QEvent *e) override;
    QSize sizeHint() const override { return {700, 360}; }

private:
    enum class Drag { None, Move, End, Start, Box, Velocity };
    int noteAt(QPointF pos, Drag *part) const;
    double snapped(double beat, bool free) const;
    void setVelocityAt(double x, double y);
    void setLaneAt(double x, double y);
    void audition(int pitch, int velocity = 100);
    void auditionOff();
    std::vector<uint32_t> pickedIdx() const;

    Project *m_project;
    PianoRoll *m_roll;
    quint64 m_clip = 0;
    QList<PianoNote> m_notes;
    QList<int> m_picked;
    double m_length = 4;       // the clip's own beats
    double m_beat0 = 0;        // left edge
    double m_pxPerBeat = 60;
    double m_keyH = 10;
    int m_topPitch = 84;
    Drag m_drag = Drag::None;
    QPointF m_press, m_now;
    double m_pressBeat = 0;    // the grabbed note's start or end
    int m_pressPitch = 0;
    bool m_free = false;       // Alt at press: off the grid
    quint64 m_track = 0;       // the clip's track (its instrument sounds notes)
    bool m_drums = false;      // a drum kit: keys named by the drums
    int m_sounding = -1;       // the note auditioned now
    double m_laneFrom = 0;     // a controller drag: the beat it was last at
};
