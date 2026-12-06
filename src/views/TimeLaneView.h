// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.
#pragma once

#include <QPixmap>
#include <QWidget>

class QPainter;
class Session;
class TimeView;

// A view of the file over the time the TimeView shows, one lane per
// channel stacked, with a label column on the left. Subclasses draw the
// lanes' content into a cached pixmap (redrawn when the audio, view, size
// or palette change); this class paints the selection, cursor and
// playhead over it and handles the mouse and wheel:
//
// Mouse: click sets the cursor, drag selects, Shift+click extends. In
// views with channel switches, a click on a channel's name in the label
// column switches it off or on, Alt+click or Ctrl+click keeps it alone, and
// a surround channel's right-click menu picks its speaker.
// Markers show as lines down the lanes (ranges shaded); channels that
// are off are dimmed.
// Wheel (upstream's Wave rules): Ctrl zooms time at the pointer, Alt goes
// to wheelAlt(), plain / Shift / sideways scrolls time.
class TimeLaneView : public QWidget {
    Q_OBJECT
public:
    static constexpr int kLabelWidth = 30;

    TimeLaneView(Session *session, TimeView *view, QWidget *parent = nullptr);

protected:
    // Draws the content into the cache: the label column is filled and
    // the file is loaded. `dpr` is the device pixel ratio.
    virtual void drawContent(QPainter &p, qreal dpr) = 0;
    virtual QString placeholderText() const { return {}; }
    virtual void wheelAlt(double /*notches*/) {}
    // The cursor's colour over this view's content.
    virtual QColor cursorColor() const;
    // The label column switches channels on and off (the waveform).
    virtual bool hasChannelSwitches() const { return false; }
    // What lanes of channels switched off are covered with.
    virtual QColor dimColor() const;
    // How many lanes (the spectral display stops at 16).
    virtual int laneCount() const;
    // Draws over the cached content, under the cursor and playhead.
    virtual void paintOverlay(QPainter &) {}
    // Paints behind the content, just after the ground (the theme's art
    // behind the lanes); `empty`: no file open.
    virtual void paintBackdrop(QPainter &, bool /*empty*/) {}
    // The selection shows inverted (a theme's mid-90s look), not washed.
    virtual bool invertsSelection() const { return false; }
    // More to show beside the mouse (the spectrum: the frequency), or "".
    virtual QString pointerExtra(QPointF) const { return {}; }

    void invalidate();
    double xToTime(double x) const;
    double timeToX(double t) const;
    double laneHeight() const;
    int laneAt(double y) const;
    QString channelName(int index) const;

    bool event(QEvent *) override;
    void paintEvent(QPaintEvent *) override;
    void resizeEvent(QResizeEvent *) override;
    void changeEvent(QEvent *) override;
    void mousePressEvent(QMouseEvent *) override;
    void mouseMoveEvent(QMouseEvent *) override;
    void mouseReleaseEvent(QMouseEvent *) override;
    void wheelEvent(QWheelEvent *) override;
    void contextMenuEvent(QContextMenuEvent *) override;

    Session *m_session;
    TimeView *m_view;

private:
    void rebuild();

    QPixmap m_cache;
    bool m_dirty = true;
    double m_playhead = -1.0; // seconds; < 0 when stopped
    void movePlayhead(double t);
    QPointF m_pointer{-1, -1}; // the mouse, for the readout beside it

    bool m_dragging = false;
    bool m_moved = false;
    double m_anchor = 0.0; // seconds: the fixed end of a drag selection
    QPointF m_pressPos;
};
