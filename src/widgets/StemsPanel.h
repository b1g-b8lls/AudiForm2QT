// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.
// Adapted from AudiForm 2's app/src/separation.rs (the panel).
#pragma once

#include <QWidget>

class QButtonGroup;
class QCheckBox;
class QComboBox;
class QDoubleSpinBox;
class QFrame;
class QLabel;
class QProgressBar;
class QPushButton;
class QRadioButton;
class QTabWidget;
class QToolButton;
class QTreeWidget;
class QTreeWidgetItem;
class Session;
class QTimer;

// The AI Stems panel (Audio Separation, after AudiForm 2's): the
// separation engine's card; the models in Vocals, Instruments, Denoise and
// Enhance tabs, each with its published score (or, for the Enhance models
// that run inside the program, a note), size and whether it is
// downloaded; Download / Check / Update / Remove for models; settings
// (graphics card or processor, overlap, the input cutoff of
// super-resolution models, the Detail of diffusion ones); and a footer
// with Separate (Enhance) for the file in front (its spectral selection or
// selection, the channels switched on) or the selected clip in the
// Multitrack, or the running job. The engine and models download only
// when asked; everything runs on this computer.
class StemsPanel : public QWidget {
    Q_OBJECT
public:
    explicit StemsPanel(Session *session, QWidget *parent = nullptr);

    QString selectedModel() const;
    void refresh();  // the model list and engine state
    void footerInk(); // --- legible: the footer's text readable on its ground
    void separate(); // the Separate (Enhance) button

private:
    struct ModelInfo {
        QString name;
        bool native = false, downloaded = false, stale = false, shared = false;
        float cutoffMin = 0, cutoffMax = 0;
        QList<uint32_t> steps;
        QString size;
    };
    void poll();
    void updateButtons();
    void updateSettings();
    QTreeWidget *currentTree() const;
    const ModelInfo *current() const;
    bool ask(const QString &title, const QString &text, const QString &yes, const QString &no = QString());

    Session *m_session;
    QHash<QString, ModelInfo> m_models;
    QTabWidget *m_tabs;
    QList<QTreeWidget *> m_trees;
    QStringList m_tabNames;
    // The engine's card.
    QLabel *m_engineSize, *m_engineState, *m_engineShared, *m_engineNote;
    QPushButton *m_engineUpdate, *m_engineCheck, *m_engineRemove, *m_engineDownload;
    // The picked model's buttons.
    QPushButton *m_download, *m_check, *m_update, *m_remove;
    QLabel *m_unavailable;
    // Settings.
    QToolButton *m_settingsHead;
    QWidget *m_settings;
    QRadioButton *m_gpu, *m_cpu;
    QComboBox *m_overlap;
    QWidget *m_cutoffBox;
    QCheckBox *m_cutoffAuto;
    QDoubleSpinBox *m_cutoffKhz;
    QLabel *m_cutoffMeasured;
    QWidget *m_stepsBox;
    QComboBox *m_steps;
    // The footer.
    QFrame *m_footer = nullptr;
    QLabel *m_source, *m_runNote, *m_title, *m_status;
    QPushButton *m_separate, *m_cancel;
    QProgressBar *m_progress;
    QTimer *m_timer;
    bool m_wasBusy = false;
    bool m_asking = false;
};
