// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.
#pragma once

#include <QHash>
#include <QList>
#include <QMainWindow>
#include <QPair>

class QAction;
class QActionGroup;
class QLabel;
class QProgressBar;
class QSpinBox;
class QToolButton;
class FilesPanel;
class LevelMeter;
class MarkersPanel;
class NoiseDialog;
class Session;
class TonesDialog;
class WaveformEditor;

class MainWindow : public QMainWindow {
    Q_OBJECT
public:
    explicit MainWindow(QWidget *parent = nullptr);

    bool openFile(const QString &path);
    // Closes file `index` (asking about unsaved changes); false if the
    // user cancelled.
    bool closeDocument(int index);
    Session *session() const { return m_session; }
    WaveformEditor *editor() const { return m_editor; }
    NoiseDialog *noiseDialog();
    TonesDialog *tonesDialog();

protected:
    void dragEnterEvent(QDragEnterEvent *) override;
    void dropEvent(QDropEvent *) override;
    void closeEvent(QCloseEvent *) override;

private:
    void buildFileMenu();
    void buildEditMenu();
    void buildViewMenu();
    void buildEffectsMenu();
    void buildTransportMenu();
    void buildToolsBar();
    void buildDocks();
    void buildStatusBar();

    void chooseFile();
    void newFile();
    bool save();
    bool saveAs();
    // Unsaved changes in the file in front: asks to save them. False when
    // the user cancels.
    bool maybeSave();
    void askInsertSilence();
    void escape();

    void updateTitle();
    void updateTime();
    void updateSelectionLabel();
    void updateDevice();
    void updateActions();
    void updateHarmonicsButton();
    void showAbout();

    Session *m_session;
    WaveformEditor *m_editor;
    NoiseDialog *m_noise = nullptr;
    TonesDialog *m_tones = nullptr;

    // Where Save writes without asking, and how, per file: set by Save As.
    QHash<qint64, QPair<QString, int>> m_saveTargets;
    int m_lastBits = 24;

    QMenu *m_viewMenu = nullptr;
    QToolBar *m_toolBar = nullptr;
    QToolBar *m_toolsBar = nullptr;
    QAction *m_saveAction = nullptr;
    QAction *m_saveAsAction = nullptr;
    QAction *m_closeAction = nullptr;
    QAction *m_undoAction = nullptr;
    QAction *m_redoAction = nullptr;
    QAction *m_cutAction = nullptr;
    QAction *m_copyAction = nullptr;
    QAction *m_pasteAction = nullptr;
    QAction *m_deleteAction = nullptr;
    QAction *m_cropAction = nullptr;
    QAction *m_silenceAction = nullptr;
    QAction *m_insertSilenceAction = nullptr;
    QAction *m_addMarkerAction = nullptr;
    QAction *m_zoomSelAction = nullptr;
    QAction *m_playAction = nullptr;
    QAction *m_loopAction = nullptr;
    QAction *m_spectralViewAction = nullptr;
    QList<QAction *> m_specActions; // need a spectral selection
    QActionGroup *m_tools = nullptr;
    QToolButton *m_harmonics = nullptr;
    QAction *m_brushAction = nullptr; // the brush size box in the tools bar
    QSpinBox *m_brush = nullptr;

    QLabel *m_timeLabel = nullptr;
    QLabel *m_selectionLabel = nullptr;
    QLabel *m_deviceLabel = nullptr;
    QProgressBar *m_progress = nullptr;
    LevelMeter *m_meter = nullptr;
};
