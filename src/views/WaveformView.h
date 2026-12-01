// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.
#pragma once

#include <QPixmap>
#include <QWidget>

class Session;

// The whole file, every channel stacked, with the cursor and playhead.
// The trace is drawn once into a pixmap (on load, resize or palette
// change); the playhead repaints over it every tick.
// Zoom, selection and editing arrive in Phase 2.
class WaveformView : public QWidget {
    Q_OBJECT
public:
    explicit WaveformView(Session *session, QWidget *parent = nullptr);

    QSize sizeHint() const override { return {800, 300}; }

protected:
    void paintEvent(QPaintEvent *) override;
    void resizeEvent(QResizeEvent *) override;
    void changeEvent(QEvent *) override;
    void mousePressEvent(QMouseEvent *) override;
    void mouseMoveEvent(QMouseEvent *) override;

private:
    void invalidate();
    void rebuild();
    double xToTime(double x) const;
    double timeToX(double t) const;
    QString channelName(int index, int count) const;

    Session *m_session;
    QPixmap m_trace;
    bool m_dirty = true;
    double m_playhead = -1.0; // seconds; < 0 when stopped
};
