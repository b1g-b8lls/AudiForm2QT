// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.
#pragma once

#include <QDialog>

#include "rust/cxx.h"
#include "af2_bridge_cxx/lib.h"

class QCheckBox;
class QComboBox;
class QDoubleSpinBox;
class Session;

// Spatialize to Surround (after AudiForm 2's): a stereo (or mono) file put
// into a room the way a 3D Space session places a track (its spot, width,
// Spread, Spatialize, LFE send), with upmixing choices (a fold-safe Exact
// mode, centre divergence and dialogue focus, the LFE's crossover and Copy
// or Split, room sound up to the heights, diffusion), and written back
// with one channel per speaker of the layout picked. Undo takes the
// channels away. Preview plays the result folded back to stereo.
class SpatializeDialog : public QDialog {
    Q_OBJECT
public:
    explicit SpatializeDialog(Session *session, QWidget *parent = nullptr);
    bool apply();
    void setLayout(const QString &label);

private:
    af2::SpotInfo spot() const;
    af2::UpmixParams upmix() const;

    Session *m_session;
    QComboBox *m_layout, *m_mode;
    QDoubleSpinBox *m_x, *m_y, *m_z, *m_width, *m_spread, *m_spatialize, *m_lfe;
    QDoubleSpinBox *m_divergence, *m_dialogue, *m_lfeHz, *m_heights, *m_diffusion;
    QCheckBox *m_exact, *m_split;
};
