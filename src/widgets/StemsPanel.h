// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.
#pragma once

#include <QWidget>

class QCheckBox;
class QComboBox;
class QLabel;
class QProgressBar;
class QPushButton;
class QTabWidget;
class QTreeWidget;
class Session;
class QTimer;

// The AI Stems panel (Audio Separation, after AudiForm 2's): the models in
// Vocals, Instruments and Denoise tabs, each with its published score,
// size and whether it is downloaded; Download / Remove for models and the
// engine; Separate for the file in front (its selection, the channels
// switched on) or the selected clip in the Multitrack. The engine and
// models download only when asked; separation runs on this computer.
class StemsPanel : public QWidget {
    Q_OBJECT
public:
    explicit StemsPanel(Session *session, QWidget *parent = nullptr);

    QString selectedModel() const;
    void refresh();  // the model list and engine state
    void separate(); // the Separate button

private:
    void poll();
    void updateButtons();
    QTreeWidget *currentTree() const;
    bool askToDownload(const QString &what);

    Session *m_session;
    QTabWidget *m_tabs;
    QList<QTreeWidget *> m_trees;
    QLabel *m_engine, *m_source, *m_status;
    QPushButton *m_separate, *m_download, *m_remove, *m_engineButton, *m_cancel;
    QCheckBox *m_gpu;
    QComboBox *m_overlap;
    QProgressBar *m_progress;
    QTimer *m_timer;
    bool m_wasBusy = false;
};
