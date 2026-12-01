// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.
#pragma once

#include <QDialog>

class Project;
class QCheckBox;
class QDoubleSpinBox;
class QLabel;
class QListWidget;

// Multitrack > Spoken Word (after AudiForm 2's): Auto Duck writes volume
// automation on the music tracks so they dip under the voices; Speaker
// Balance changes clip gain so every voice sits at one loudness; Strip
// Silence cuts the quiet out of clips. Each works on the time selection
// (or the whole session) and is one undo step.
class SpokenWordDialog : public QDialog {
    Q_OBJECT
public:
    enum Tool { AutoDuck, SpeakerBalance, StripSilence };
    SpokenWordDialog(Project *project, Tool tool, QWidget *parent = nullptr);

    // Runs the tool: how many things it did (0: nothing, with why shown).
    int run();
    QListWidget *firstList() const { return m_first; }

private:
    QListWidget *trackList(const QList<qint64> &ticked, bool skipMusic = false);
    std::vector<uint64_t> ticked(QListWidget *list) const;

    Project *m_project;
    Tool m_tool;
    QListWidget *m_first = nullptr, *m_second = nullptr;
    QDoubleSpinBox *m_a = nullptr, *m_b = nullptr, *m_c = nullptr, *m_d = nullptr, *m_e = nullptr;
    QCheckBox *m_flag = nullptr;
    QLabel *m_result = nullptr;
};
