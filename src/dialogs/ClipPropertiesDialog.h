// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.
#pragma once

#include <QDialog>
#include <QList>

#include "Project.h"

class QCheckBox;
class QComboBox;
class QDoubleSpinBox;
class QLineEdit;
class QPushButton;

// Clip Properties (upstream's clip_props.rs): name and colour, gain,
// mute and position lock, reverse and polarity, the fades (length,
// curve and S-shape), stretch and pitch, and Source Channels: how much
// of each of the file's channels goes to the left and the right. OK
// applies everything as one undo step.
class ClipPropertiesDialog : public QDialog {
    Q_OBJECT
public:
    ClipPropertiesDialog(Project *project, quint64 clip, QWidget *parent = nullptr);
    void accept() override;

private:
    void stretchChanged();

    Project *m_project;
    quint64 m_clip;
    af2::ClipProps m_props;
    QLineEdit *m_name;
    QCheckBox *m_ownColor;
    QPushButton *m_color;
    QColor m_colorValue;
    QDoubleSpinBox *m_gain;
    QCheckBox *m_muted, *m_locked, *m_reversed, *m_inverted;
    QDoubleSpinBox *m_fadeIn, *m_fadeOut, *m_inSkew, *m_outSkew;
    QCheckBox *m_inBell, *m_outBell;
    QComboBox *m_stretchMode, *m_stretchKind;
    QDoubleSpinBox *m_ratio, *m_pitch;
    QCheckBox *m_formants;
    QCheckBox *m_ownMap;
    QList<QDoubleSpinBox *> m_map; // left, right per file channel
};
