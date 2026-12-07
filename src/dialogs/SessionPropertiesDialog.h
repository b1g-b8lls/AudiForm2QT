// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.
#pragma once

#include <QDialog>

class Project;
class QComboBox;
class QLabel;
class QLineEdit;
class QRadioButton;

// File > Session Properties (upstream's sessions.rs props window): the
// session's name and sample rate (OK: one undo step), its bit depth, what
// it holds, its file and when it was saved, and how it keeps its audio
// (in its folder or in its one file: switched at the next save).
class SessionPropertiesDialog : public QDialog {
    Q_OBJECT
public:
    SessionPropertiesDialog(Project *project, QWidget *parent = nullptr);

    // OK: the name and rate as one step, the storage switch.
    void apply();

private:
    void updateMove();

    Project *m_project;
    QLineEdit *m_name;
    QComboBox *m_rate;
    QRadioButton *m_folder, *m_pack;
    QLabel *m_moves;
};
