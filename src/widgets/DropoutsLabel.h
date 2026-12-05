// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.
// Adapted from AudiForm 2's app/src/ui.rs (the status row's dropout note)
// and app/src/dropouts.rs, © The Audiform2 contributors, GPL-3.0-or-later.
#pragma once

#include <QLabel>

class QTimer;

// Dropped sound on the status bar, just left of the file or session
// info: a short code for a few seconds after it happens (CPU, PLUG, REC
// or DISK, with how many), its hover text saying what each means and
// what helps. Hidden the rest of the time.
class DropoutsLabel : public QLabel {
    Q_OBJECT
public:
    explicit DropoutsLabel(QWidget *parent = nullptr);
    // Looks at the engine's counters now (the timer does it four times a
    // second); for tests.
    void poll();

private:
    QTimer *m_timer;
};
