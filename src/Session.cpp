// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.
#include "Session.h"

#include <QtGlobal>
#include <algorithm>

namespace {
constexpr int kTickMs = 16;        // ~60 Hz: playhead, meters, device health
constexpr int kRetryTicks = 3000 / kTickMs;

QString toQString(const rust::String &s) {
    return QString::fromUtf8(s.data(), static_cast<qsizetype>(s.size()));
}
} // namespace

Session::Session(QObject *parent)
    : QObject(parent), m_player(af2::new_player()) {
    connect(&m_timer, &QTimer::timeout, this, &Session::tick);
    m_timer.setTimerType(Qt::PreciseTimer);
    m_timer.start(kTickMs);
    if (!m_player->has_engine())
        m_retryTicks = kRetryTicks;
}

bool Session::load(const QString &path, QString *error) {
    try {
        const QByteArray utf8 = path.toUtf8();
        af2::FileSummary s = m_player->load(rust::Str(utf8.constData(), utf8.size()));
        m_path = path;
        m_notice = toQString(s.notice);
    } catch (const rust::Error &e) {
        if (error)
            *error = QString::fromUtf8(e.what());
        return false;
    }
    m_wasPlaying = false;
    Q_EMIT playingChanged(false);
    m_cursor = 0.0;
    Q_EMIT loaded();
    Q_EMIT cursorChanged(m_cursor);
    if (!m_notice.isEmpty())
        Q_EMIT message(m_notice);
    return true;
}

bool Session::isLoaded() const { return m_player->is_loaded(); }
double Session::duration() const { return m_player->duration(); }
int Session::channels() const { return static_cast<int>(m_player->channels()); }
quint64 Session::frames() const { return m_player->frames(); }
int Session::rate() const { return static_cast<int>(m_player->rate()); }

std::vector<float> Session::overview(int channel, quint64 start, quint64 end, int columns) const {
    if (channel < 0 || columns <= 0)
        return {};
    rust::Vec<float> v = m_player->overview(static_cast<uint32_t>(channel), start, end,
                                            static_cast<uint32_t>(columns));
    return std::vector<float>(v.begin(), v.end());
}

bool Session::hasDevice() const { return m_player->has_engine(); }

QString Session::deviceDescription() const {
    if (!m_player->has_engine())
        return tr("No audio output: %1").arg(toQString(m_player->engine_error()));
    return tr("%1 · %2 Hz").arg(toQString(m_player->device_name())).arg(m_player->device_rate());
}

bool Session::isPlaying() const { return m_player->is_playing(); }
double Session::position() const { return m_player->position(); }

void Session::setCursor(double seconds) {
    seconds = std::clamp(seconds, 0.0, duration());
    if (seconds == m_cursor)
        return;
    m_cursor = seconds;
    Q_EMIT cursorChanged(m_cursor);
    // Moving the cursor while playing restarts from there, as upstream does.
    if (isPlaying())
        m_player->play(m_cursor);
}

void Session::play() {
    if (!isLoaded())
        return;
    if (!m_player->has_engine()) {
        Q_EMIT message(deviceDescription());
        return;
    }
    // From the very end, start over.
    double from = m_cursor >= duration() ? 0.0 : m_cursor;
    m_player->play(from);
    m_wasPlaying = true;
    Q_EMIT playingChanged(true);
}

void Session::stop() {
    m_player->stop();
    if (m_wasPlaying) {
        m_wasPlaying = false;
        Q_EMIT playingChanged(false);
    }
}

void Session::togglePlay() {
    if (isPlaying())
        stop();
    else
        play();
}

void Session::tick() {
    const QString problem = toQString(m_player->tick());
    if (!problem.isEmpty()) {
        Q_EMIT message(problem);
        m_wasPlaying = false;
        Q_EMIT playingChanged(false);
        m_player->reopen();
        Q_EMIT deviceChanged();
        if (!m_player->has_engine())
            m_retryTicks = kRetryTicks;
    } else if (m_retryTicks >= 0 && --m_retryTicks < 0) {
        if (m_player->reopen()) {
            Q_EMIT deviceChanged();
            Q_EMIT message(tr("Audio output reopened: %1").arg(deviceDescription()));
        } else {
            m_retryTicks = kRetryTicks;
        }
    }

    const bool playing = m_player->is_playing();
    if (playing) {
        Q_EMIT positionChanged(m_player->position());
    } else if (m_wasPlaying) {
        // Reached the end of the file.
        m_wasPlaying = false;
        Q_EMIT playingChanged(false);
    }
    const af2::Peaks p = m_player->take_peaks();
    Q_EMIT levels(p.left, p.right);
}
