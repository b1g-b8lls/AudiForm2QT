// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.
#pragma once

#include <QList>
#include <QWidget>

#include "Project.h"

class QHBoxLayout;
class MixerStrip;

// The Mixer (upstream's mixer): a strip per track and bus, then the
// master. Each strip has its colour and name, Mute and Solo, a fader with
// a meter beside it (double-click: 0 dB), pan, where it plays (the
// master or a bus) and its sends, each with a level, pre/post fader,
// on/off and ×. Moves go to the playing mix at once and are one undo
// step per gesture.
class MixerPanel : public QWidget {
    Q_OBJECT
public:
    explicit MixerPanel(Project *project, QWidget *parent = nullptr);
    // A track's strip (row), and the master's.
    QWidget *strip(int row) const;
    QWidget *master() const;

    // Fader travel (0..1) for a level and back (upstream's desk curve).
    static double faderPos(double db);
    static double faderDb(double pos);

private:
    void reload();

    Project *m_project;
    QHBoxLayout *m_row;
    QList<MixerStrip *> m_strips;
    MixerStrip *m_master;
};
