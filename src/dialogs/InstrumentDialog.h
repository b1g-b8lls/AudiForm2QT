// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.
#pragma once

#include <QDialog>
#include <QHash>
#include <QList>
#include <QPointF>
#include <QRectF>
#include <QVector>
#include <functional>

class Project;
class QPainter;
class QWidget;

// A MIDI track's built-in instrument (after AudiForm 2's synth window):
// the synth's controls in sections, in the order a sound is built
// (oscillators, tone, filter, amp, envelopes, LFO, voice, effects); for a
// drum kit, a row per part with a pad to hear it (lit while held), its
// level and its tuning. Every control follows the track (undo, redo). Like upstream's synth window it
// draws the sound: the live Waveform (the synth's own output for a held
// A3, the sound before the filter as a ghost), the filter's response
// beside its controls and both envelopes on one time scale. Edits go to
// the track (and the playing mix) as they happen; each drag or change is
// one undo step.
class InstrumentDialog : public QDialog {
    Q_OBJECT
public:
    InstrumentDialog(Project *project, quint64 track, QWidget *parent = nullptr);

    // Sets control `key` as the window would (tests).
    void setControl(const QString &key, const QString &value);
    // The drawings (tests): the waveform, the filter curve, the envelopes.
    QWidget *waveform() const { return m_wave; }
    QWidget *filterCurve() const { return m_filter; }
    QWidget *envelopes() const { return m_env; }
    // The waveform's points as drawn: the output, then the ghost.
    const QVector<float> &preview() const { return m_preview; }
    // The filter curve's gain (dB) at `hz`, and the envelope drawing's
    // amp (or filter) path, as points in 0..1 (time across, level up).
    double filterDb(double hz) const;
    QList<QPointF> envelopePath(bool filter) const;

private:
    void edit(const QString &key, const QString &value, bool final);
    void editDrum(int part, float level, float tune, bool final);
    void refreshDrawings();
    void reloadControls();
    double num(const char *key) const;
    QString text(const char *key) const;
    void paintWave(QPainter &p, const QRectF &r);
    void paintFilter(QPainter &p, const QRectF &r);
    void paintEnv(QPainter &p, const QRectF &r);

    Project *m_project;
    quint64 m_track;
    bool m_gesture = false;
    QHash<QString, std::function<void(const QString &)>> m_show;
    QList<std::function<void()>> m_reload; // the drum parts' rows
    QWidget *m_wave = nullptr, *m_filter = nullptr, *m_env = nullptr;
    QVector<float> m_preview;
};
