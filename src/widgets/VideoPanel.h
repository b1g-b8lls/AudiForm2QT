// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.
// Adapted from AudiForm 2's app/src/video.rs (the Video panel).
#pragma once

#include <QImage>
#include <QWidget>

#include "rust/cxx.h"

class QLabel;
class QTimer;
class QToolButton;
class Session;
namespace af2 {
struct Video;
}

// The Video panel (Window > Video; at first behind History): the frame
// under the playhead of the session's video in the Multitrack, or of a
// video file open in the Waveform editor, following playback and
// scrubbing. It decodes at full, half or quarter size. Frames come from
// the system's decoders, else from an installed ffmpeg (upstream's own
// decoding, in af2_upstream_app).
class VideoPanel : public QWidget {
    Q_OBJECT
public:
    explicit VideoPanel(Session *session, QWidget *parent = nullptr);
    ~VideoPanel() override;

    // For tests: what it shows ("" when a picture), and the picture.
    QString note() const { return m_note; }
    const QImage &frame() const { return m_frame; }
    void tick();

protected:
    void paintEvent(QPaintEvent *) override;
    void showEvent(QShowEvent *) override;
    void hideEvent(QHideEvent *) override;
    QSize sizeHint() const override { return {320, 220}; }

private:
    void syncScale();
    Session *m_session;
    rust::Box<af2::Video> m_video;
    QTimer *m_timer;
    QList<QToolButton *> m_scales;
    QLabel *m_info;
    QWidget *m_picture;
    QImage m_frame;
    quint64 m_version = 0;
    QString m_note;
    QSize m_full; // the full-size picture, once known
    bool m_before = false;
};
