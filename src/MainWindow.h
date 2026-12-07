// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.
#pragma once

#include <QHash>
#include <QList>
#include <QMainWindow>
#include <QPair>
#include <functional>

#include "Session.h"

class QAction;
class QMenu;
class QDialog;
class QActionGroup;
class QLabel;
class QProgressBar;
class QSpinBox;
class QToolBar;
class QToolButton;
class FilesPanel;
class LevelMeter;
class MarkersPanel;
class MixerPanel;
class MultitrackEditor;
class Project;
class QStackedWidget;
class RackPanel;
class NoiseDialog;
class Session;
class TonesDialog;
class WaveformEditor;

class MainWindow : public QMainWindow {
    Q_OBJECT
public:
    void openPreferences(const QString &page = QString());
    QDialog *tempoDialog() const { return m_tempoDialog; }
    QDialog *shortcutsDialog() const { return m_shortcutsDialog; }
    // Workspaces: upstream's (Music, Mixing, Focused Edit, Mastering,
    // Spoken Word) and the user's own saved layouts.
    bool applyWorkspace(const QString &name, bool reset = false);
    void saveWorkspace(const QString &name);
    // Favorite effects (by id), in the Effects menu and on their toolbar.
    QStringList favorites() const;
    void setFavorite(const QString &effect, bool on);
    Q_INVOKABLE void openShortcuts();
    // Every command in the menus by its path ("File/Save").
    QList<QPair<QString, QAction *>> commandActions() const;
    // Recovery copies a run that ended left: offered one by one.
    void offerRecovery();
    // Audiform 1 found at a first start: offered once.
    void offerAf1();
    explicit MainWindow(QWidget *parent = nullptr);

    bool openFile(const QString &path);
    // --- step2-open: what the user opens (File > Open, the Files panel's
    // Open, a drop on the window, files named at start) is read in the
    // background: the window keeps working, the file comes to the front
    // when it lands. Session files still open as openFile() opens them.
    void openFileInBackground(const QString &path);
    // --- end step2-open
    // Closes file `index` (asking about unsaved changes); false if the
    // user cancelled.
    bool closeDocument(int index);
    Session *session() const { return m_session; }
    Project *project() const { return m_project; }
    WaveformEditor *editor() const { return m_editor; }
    MultitrackEditor *multitrack() const { return m_multi; }
    RackPanel *rack() const { return m_rack; }
    MixerPanel *mixer() const { return m_mixer; }
    class PianoRoll *pianoRoll() const { return m_pianoRoll; }
    // The tabs in the middle: the editor, the Mixer, the Piano Roll.
    class QTabWidget *centerTabs() const { return m_center; }
    void showCenterTab(QWidget *page, bool show, bool raise = false);
    bool isCenterTabShown(QWidget *page) const;
    // Opens a session file (.audfrm, or .sesx / .aup3 / .otio) after
    // offering to save the one open.
    bool openSession(const QString &path);
    // Unsaved changes in the session: asks to save them. False on Cancel.
    bool maybeSaveSession();
    NoiseDialog *noiseDialog();
    TonesDialog *tonesDialog();

protected:
    void dragEnterEvent(QDragEnterEvent *) override;
    void dropEvent(QDropEvent *) override;
    void closeEvent(QCloseEvent *) override;

private:
    // --- menus: the menu bar laid out as upstream's ui.rs menus()
    // (src/MainWindowMenus.cpp): File, Edit, Multitrack, Effects,
    // Favorites, View, Window, Help.
    void buildFileMenu();
    void buildEditMenu();
    void buildMultitrackMenu();
    void buildEffectsMenu();
    void buildFavoritesMenu();
    void buildViewMenu();
    void buildWindowMenu();
    void buildTransportActions(); // the transport's actions (no menu: the bar under the editor)
    void updateMenuStates();      // enabled and ticked, as upstream works them out each frame
    bool needSession();           // a session to work on (made by showing the Multitrack)
    void saveFront(bool as);      // File > Save / Save As: the file, or the session in the Multitrack
    void saveAll();
    void closeAllFiles(bool ask);
    void closeAllSessions();
    void showInFileManager();
    void adjustSelection(bool end, double px);
    void insertFilesAt(bool asTracks);
    void addRecentSession(const QString &path);
    void showPanel(const char *dock);
    // A window-level action (no menu item): its keys work anywhere, and
    // Keyboard Shortcuts lists it under `path` ("Transport/Stop").
    QAction *keyAction(const QString &path, const QString &text, const QKeySequence &key, std::function<void()> run);
    QAction *m_repeatAction = nullptr, *m_repeatAdjustAction = nullptr;
    QAction *m_pauseItem = nullptr, *m_normalItem = nullptr, *m_skipItem = nullptr;
    QAction *m_stopAtSelItem = nullptr, *m_returnItem = nullptr;
    QAction *m_waveViewItem = nullptr, *m_multiViewItem = nullptr;
    QAction *m_closeFileAction = nullptr, *m_closeAllFilesAction = nullptr, *m_closeSessionAction = nullptr;
    QAction *m_collectAction = nullptr, *m_showInFmAction = nullptr, *m_pasteNewAction = nullptr;
    QAction *m_dupClipsAction = nullptr, *m_insertSelFilesAction = nullptr, *m_insertFilesAction = nullptr;
    QAction *m_tallerAction = nullptr, *m_shorterAction = nullptr, *m_lanesAction = nullptr, *m_allLanesAction = nullptr;
    QAction *m_followAction = nullptr, *m_bedAction = nullptr;
    QList<QAction *> m_docActions;    // need a file in the Waveform editor (upstream has_doc)
    QList<QAction *> m_clipActions;   // need selected clips (Nudge)
    QList<QAction *> m_trackActions;  // need a selected track
    QList<QAction *> m_sessionSelActions; // need a time selection in the session
    QMenu *m_clipboardMenu = nullptr;
    // --- end menus
    void modeChanged(bool multitrack);
    bool saveSession(bool askPath);
    void exportMixdown();
    void exportStems();
    Q_INVOKABLE void editTempo();
    void reduceNoiseWithPrint();
    void exportChapters();
    void exportBed();
    // An Effects menu item: a window to apply it (Waveform editor), or into
    // the selected track's rack (Multitrack).
    void runEffect(const QString &id);
    // Closes open session `index` (0: the one in front), asking about
    // unsaved changes; false if the user cancelled.
    bool closeSession(int index);
    void chooseSession();
    void buildToolsBar();
    void buildDocks();
    void buildStatusBar();
    void buildTransportBar();
    static QString formatShort(int format);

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
    void updateInfoLabel();
    void updateActions();
    void updateHarmonicsButton();
    void showAbout();

    Session *m_session;
    Project *m_project;
    QStackedWidget *m_stack;
    WaveformEditor *m_editor;
    MultitrackEditor *m_multi;
    RackPanel *m_rack = nullptr;
    NoiseDialog *m_noise = nullptr;
    bool m_loadingCursor = false; // --- step2-open: the busy pointer shows while files are read
    TonesDialog *m_tones = nullptr;

    // Where Save writes without asking, and how, per file: set by Save As.
    struct SaveTarget {
        QString folder, name;
        af2::ExportOptions options;
    };
    QHash<qint64, SaveTarget> m_saveTargets;
    // Opens the export dialog; true when an export started.
    bool openExport(int purpose);
    // Waits (with the progress window) for a running export; true when it
    // ended without an error.
    bool waitForExport();
    class QProgressDialog *m_exportProgress = nullptr;
    // --- step2-jobs: quitting with tasks still running
    // Asks what to do with the tasks still running (wait, cancel them, or
    // stay); false to stay. Tasks that must finish are always waited for.
    bool settleTasks();
    // Waits with a small progress window until no task is left (only those
    // that must finish, with `mustOnly`); false when its Cancel was pressed.
    bool waitForTasks(bool mustOnly);
    // --- end step2-jobs

    QMenu *m_viewMenu = nullptr;
    QToolBar *m_toolBar = nullptr;
    QToolBar *m_toolsBar = nullptr;
    QAction *m_saveAction = nullptr;
    QAction *m_saveAsAction = nullptr;
    QAction *m_saveSelectionAction = nullptr;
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
    QAction *m_recordAction = nullptr;
    class PianoRoll *m_pianoRoll = nullptr;
    QDialog *m_tempoDialog = nullptr; // open (tests reach it)
    QDialog *m_shortcutsDialog = nullptr;
    QMenu *m_favoritesMenu = nullptr;
    QToolBar *m_favoritesBar = nullptr;
    void buildWorkspaceMenu();
    void syncWorkspaceBox();
    class QComboBox *m_workspaceBox = nullptr;
    void buildFavorites(QMenu *effectsMenu);
    void rebuildFavorites();
    void applyShortcuts();
    QAction *m_spectralViewAction = nullptr;
    QList<QAction *> m_specActions; // need a spectral selection
    QList<QAction *> m_waveOnly;    // Waveform editor only
    QList<QAction *> m_multiOnly;   // Multitrack only
    QActionGroup *m_modes = nullptr;
    QActionGroup *m_mtTools = nullptr;
    QActionGroup *m_tools = nullptr;
    QToolButton *m_harmonics = nullptr;
    QAction *m_brushAction = nullptr; // the brush size box in the tools bar
    QSpinBox *m_brush = nullptr;

    QLabel *m_timeLabel = nullptr;
    QLabel *m_barsLabel = nullptr, *m_bpmLabel = nullptr, *m_meterLabel = nullptr;
    QToolButton *m_formatButton = nullptr;
    class QTabWidget *m_center = nullptr;
    QWidget *m_editorPage = nullptr;
    MixerPanel *m_mixer = nullptr;
    QAction *m_stopAction = nullptr, *m_pauseAction = nullptr, *m_toStartAction = nullptr, *m_toEndAction = nullptr;
    QAction *m_rewindAction = nullptr, *m_forwardAction = nullptr;
    QAction *m_zoomInAction = nullptr, *m_zoomOutAction = nullptr, *m_zoomFullAction = nullptr;
    QAction *m_ampInAction = nullptr, *m_ampOutAction = nullptr;
    QMenu *m_recSourceMenu = nullptr;
    QList<QWidget *> m_waveOnlyWidgets;
    QList<QWidget *> m_multiOnlyWidgets;
    QLabel *m_infoLabel = nullptr;
    bool m_sessionAnnounced = false; // transport buttons for the Waveform editor only
    QLabel *m_selectionLabel = nullptr;
    QLabel *m_deviceLabel = nullptr;
    QProgressBar *m_progress = nullptr;
    // --- shell: the window around the editors (src/MainWindowShell.cpp)
    void buildHelpMenu();  // Help, and the Discord button at the top row's right
    void tagCommands();    // upstream's command names on the actions (keyboard shortcuts)
    void buildCommands();  // upstream's commands with no menu item: keys only
    QAction *command(const char *id, const QString &label, std::function<void()> run);
    bool m_commandsBuilt = false;
    // --- end shell
};
