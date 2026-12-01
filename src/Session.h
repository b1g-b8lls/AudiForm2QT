// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.
#pragma once

#include <QObject>
#include <QString>
#include <QTimer>
#include <vector>

#include "rust/cxx.h" // before the bridge header: it inlines only part of cxx.h
#include "af2_bridge_cxx/lib.h"

// The open file and its playback: owns the Rust player and turns its
// polled state (position, meters, device health) into Qt signals.
// UI thread only.
class Session : public QObject {
    Q_OBJECT
public:
    explicit Session(QObject *parent = nullptr);

    // Decodes `path` and makes it the file to play. On failure the
    // previous file stays loaded and `error` says why.
    bool load(const QString &path, QString *error);

    bool isLoaded() const;
    QString path() const { return m_path; }
    QString notice() const { return m_notice; }
    double duration() const;
    int channels() const;
    quint64 frames() const;
    int rate() const;

    // (min, max) pairs for `columns` columns of one channel over frames
    // [start, end).
    std::vector<float> overview(int channel, quint64 start, quint64 end, int columns) const;

    bool hasDevice() const;
    QString deviceDescription() const;

    bool isPlaying() const;
    double position() const;
    // Where playback starts, in seconds.
    double cursor() const { return m_cursor; }

public Q_SLOTS:
    void setCursor(double seconds);
    void play();
    void stop();
    void togglePlay();

Q_SIGNALS:
    void loaded();
    void cursorChanged(double seconds);
    void playingChanged(bool playing);
    void positionChanged(double seconds);
    void levels(float left, float right);
    void deviceChanged();
    void message(const QString &text);

private:
    void tick();

    rust::Box<af2::Player> m_player;
    QTimer m_timer;
    QString m_path;
    QString m_notice;
    double m_cursor = 0.0;
    bool m_wasPlaying = false;
    int m_retryTicks = -1; // counting down to the next device reopen
};
