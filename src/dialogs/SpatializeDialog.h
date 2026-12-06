// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.
#pragma once

#include <QDialog>

#include "rust/cxx.h"
#include "af2_bridge_cxx/lib.h"

class QCheckBox;
class QComboBox;
class QDoubleSpinBox;
class QGroupBox;
class QLabel;
class Session;

// Spatialize to Surround (after AudiForm 2's spatialize_ui.rs): a stereo
// (or mono) file put into a room the way a 3D Space session places a
// track, with upstream's sections and words: the layout and Exact (the
// stereo fold is the original); Spot (where, height, width, rotation,
// Spatialize and its method, size, spread; Link moves Width, Spread,
// Spatialize and Ambient height together; Diffusion for Place Elements);
// Centre (dialogue focus, divergence, the centre's lows to L and R); Low
// frequencies (the crossover, LFE Copy or Split, the LFE send); Height
// (direct and ambient height, the centre kept out of the heights); Tone
// (rear and height highs). Written back with one channel per speaker of
// the layout; Undo takes them away. Preview plays the result folded back
// to stereo; Reset goes back to upstream's start.
class SpatializeDialog : public QDialog {
    Q_OBJECT
public:
    explicit SpatializeDialog(Session *session, QWidget *parent = nullptr);
    bool apply();
    void setLayout(const QString &label);
    // Back to upstream's start: front centre, Place Elements at 75%, every
    // upmix choice off.
    void reset();

private:
    af2::SpotInfo spot() const;
    af2::UpmixParams upmix() const;
    void layoutChanged();
    void linked(QDoubleSpinBox *moved, double before);

    Session *m_session;
    QComboBox *m_layout, *m_mode;
    QDoubleSpinBox *m_x, *m_y, *m_z, *m_width, *m_rotation, *m_size, *m_spread, *m_spatialize, *m_lfe;
    QDoubleSpinBox *m_divergence, *m_dialogue, *m_lfeHz, *m_heights, *m_diffusion, *m_rearHf, *m_topHf;
    QCheckBox *m_exact, *m_split, *m_link, *m_centerLows, *m_keepCenter;
    QGroupBox *m_centre, *m_heightBox;
    QWidget *m_lfeRow, *m_topRow, *m_heightRow, *m_diffusionRow;
    QLabel *m_note;
    bool m_linking = false;
};
