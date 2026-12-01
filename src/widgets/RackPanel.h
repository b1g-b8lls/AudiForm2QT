// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.
#pragma once

#include <QWidget>

class Project;
class QCheckBox;
class QComboBox;
class QDoubleSpinBox;
class QLabel;
class QListWidget;
class QPushButton;
class QSlider;
class QToolButton;
class Session;

// The Effects Rack (upstream's rack.rs): sixteen slots for the open file
// (Waveform editor: heard live until applied) or, in the Multitrack, the
// selected track, the master or the selected clip. Each slot has a power
// switch; double-click opens its window; ↑ ↓ reorder, × removes. Add
// Effect lists what can run live; Presets loads a built-in rack or one
// saved here; under the slots the rack's own power, input and output
// gain and dry/wet mix.
class RackPanel : public QWidget {
    Q_OBJECT
public:
    RackPanel(Session *session, Project *project, QWidget *parent = nullptr);

    // Which rack shows: 0 track, 1 master, 2 clip, 3 the file.
    int kind() const { return m_kind; }
    quint64 targetId() const { return m_id; }
    void setTarget(int kind); // in the Multitrack: track, master or clip
    QListWidget *slotList() const { return m_list; }
    // Adds effect `id` to the rack shown (and opens its window when asked).
    int addEffect(const QString &id, bool open);
    void openSlot(int index);

private:
    void follow();
    void refresh();
    void edited();
    void setRack();

    Session *m_session;
    Project *m_project;
    int m_kind = 3;
    quint64 m_id = 0;
    QComboBox *m_target;
    QLabel *m_title;
    QListWidget *m_list;
    QToolButton *m_add, *m_presets;
    QPushButton *m_up, *m_down, *m_remove, *m_apply;
    QCheckBox *m_power;
    QDoubleSpinBox *m_in, *m_out;
    QSlider *m_mix;
    bool m_loading = false;
};
