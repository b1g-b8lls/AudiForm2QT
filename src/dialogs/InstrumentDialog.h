// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.
#pragma once

#include <QDialog>
#include <QHash>
#include <functional>

class Project;

// A MIDI track's built-in instrument (after AudiForm 2's synth window):
// the synth's controls in sections, in the order a sound is built
// (oscillators, tone, filter, amp, envelopes, LFO, voice, effects); for a
// drum kit, each part's level and tuning. Edits go to the track (and the
// playing mix) as they happen; each drag or change is one undo step.
class InstrumentDialog : public QDialog {
    Q_OBJECT
public:
    InstrumentDialog(Project *project, quint64 track, QWidget *parent = nullptr);

    // Sets control `key` as the window would (tests).
    void setControl(const QString &key, const QString &value);

private:
    void edit(const QString &key, const QString &value, bool final);
    void editDrum(int part, float level, float tune, bool final);

    Project *m_project;
    quint64 m_track;
    bool m_gesture = false;
    QHash<QString, std::function<void(const QString &)>> m_show;
};
