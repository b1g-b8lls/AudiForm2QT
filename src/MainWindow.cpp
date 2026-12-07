// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.
#include "MainWindow.h"
#include "chrome/ChromeFx.h"
#include "chrome/Pointers.h" // theme pointers (View > Theme Pointers, the busy cursor)
#include "chrome/Hud.h"
#include "chrome/LiveTheme.h" // Mall Pastel '95's phases
#include "chrome/Skin.h"
#include "chrome/TitleBar.h" // a drawn theme's own title bar
#include "chrome/Backlit.h" // retro: backlit transport caps
#include "views/LevelHud.h" // --- chrome: the level knob
#include "widgets/DockCorners.h" // --- chrome: four-corner dividers
#include "chrome/Retro.h" // retro: the win95 chrome
#include "Brand.h"
#include "sessions/SessionFiles.h" // --- sessions: backups, archives, session clips, .otio, New Multitrack Session

#include <QAction>
#include <QActionGroup>
#include <QTimer>
#include <QCheckBox>
#include <QHeaderView>
#include <QTableWidget>
#include <QFile>
#include <QPushButton>
#include <QLocale>
#include <QLineEdit>
#include <QUrl>
#include <QDesktopServices>
#include <QHBoxLayout>
#include <QDoubleSpinBox>
#include <QApplication>
#include <QCloseEvent>
#include <QComboBox>
#include <QDateTime>
#include <QDialog>
#include <QDir>
#include <QStandardPaths>
#include <QDialogButtonBox>
#include <QDockWidget>
#include <QDragEnterEvent>
#include <QDropEvent>
#include <QFileDialog>
#include <QFileInfo>
#include <QFontDatabase>
#include <QFormLayout>
#include <QInputDialog>
#include <QLabel>
#include <QMenu>
#include <QMenuBar>
#include <QMessageBox>
#include <QMimeData>
#include <QProgressBar>
#include <QProgressDialog>
#include <QEventLoop>
#include <QSettings>
#include <QSpinBox>
#include <QStackedWidget>
#include <QStatusBar>
#include <QToolBar>
#include <QToolButton>
#include <QFrame>
#include <QTabBar>
#include <QTabWidget>
#include <QVBoxLayout>
#include <tuple>
#include <functional>
#include <vector> // --- step2-jobs

#include "Project.h"
#include "Session.h"
#include "TimeFormat.h"
#include "multitrack/MixerPanel.h"
#include "multitrack/PianoRoll.h"
#include "multitrack/SpacePanel.h"
// --- mixwin: the Inspector
#include "multitrack/Inspector.h"
// --- end mixwin
#include "Theme.h"
#include "dialogs/PluginManagerDialog.h"
#include "fx/EffectMenu.h" // --- fx
#include "widgets/StemsPanel.h"
#include "widgets/AnalysisPanels.h"
#include "widgets/DiagnosticsPanel.h"
#include "dialogs/SpokenWordDialog.h"
#include "dialogs/SpatializeDialog.h"
#include "views/TimeView.h"
#include "dialogs/PreferencesDialog.h"
#include "Prefs.h"
#include "multitrack/MultitrackEditor.h"
#include "multitrack/MultitrackView.h"
#include "dialogs/ClipPropertiesDialog.h"
#include "dialogs/EffectDialog.h"
#include "dialogs/ExportDialog.h"
#include "widgets/RackPanel.h"
#include "dialogs/GenerateDialog.h"
#include "views/SpectralTools.h"
#include "widgets/DropoutsLabel.h" // wave
#include "widgets/TasksButton.h" // --- step2-jobs
#include "views/TimeView.h"
#include "views/WaveformEditor.h"
#include "widgets/FileInfoPanel.h"
#include "widgets/FilesPanel.h"
#include "widgets/HistoryPanel.h"
// --- media
#include "widgets/VideoPanel.h"
#include "widgets/VisualizerPanel.h"
// --- end media
#include "widgets/LevelMeter.h"
#include "widgets/MarkersPanel.h"
#include "widgets/Chrome.h"

namespace {
const char *kOpenFilter =
    "Audio files (*.wav *.wave *.flac *.mp3 *.ogg *.oga *.opus *.mogg *.m4a *.mp4 *.aac "
    "*.aif *.aiff *.caf *.mkv *.webm *.dts);;All files (*)";

QAction *menuAction(QMenu *menu, const QString &text, const QKeySequence &key, QObject *ctx,
                    std::function<void()> slot) {
    QAction *a = menu->addAction(text);
    if (!key.isEmpty())
        a->setShortcut(key);
    QObject::connect(a, &QAction::triggered, ctx, std::move(slot));
    return a;
}

// Upstream's spectral edits: (menu and undo name, action).
const QPair<const char *, int> kSpecEdits[] = {
    {"Reduce Selected Area 12 dB", 0},
    {"Reduce Selected Area 24 dB", 1},
    {"Remove Selected Area", 2},
    {"Repair", 3},
};

constexpr quint64 kHarmOff = 1u << 1;
constexpr int kLayoutVersion = 2;   // window/state from an older arrangement is not restored
constexpr double kNudgeSecs = 5.0;  // Rewind and Fast Forward
constexpr quint64 kHarmAll = ~quint64(1);

quint64 oddHarmonics() {
    quint64 s = 0;
    for (int k = 1; k < 64; k += 2)
        s |= quint64(1) << k;
    return s;
}

quint64 evenHarmonics() {
    quint64 s = 0;
    for (int k = 2; k < 64; k += 2)
        s |= quint64(1) << k;
    return s;
}

// The toolbar's name for a Harmonics set (upstream's harmonics_label).
QString harmonicsLabel(quint64 set) {
    if (set == kHarmOff)
        return QObject::tr("Harmonics: off");
    if ((set & kHarmAll) == kHarmAll)
        return QObject::tr("Harmonics: all");
    if (set == oddHarmonics())
        return QObject::tr("Harmonics: odd");
    if (set == evenHarmonics())
        return QObject::tr("Harmonics: even");
    QStringList ks;
    for (int k = 1; k <= 10; ++k)
        if (set & (quint64(1) << k))
            ks << QString::number(k);
    return QObject::tr("Harmonics: %1%2").arg(ks.join(", "), (set >> 11) ? QStringLiteral(", ...") : QString());
}
} // namespace

MainWindow::MainWindow(QWidget *parent)
    : QMainWindow(parent), m_session(new Session(this)), m_project(new Project(m_session, this)),
      m_stack(new QStackedWidget(this)), m_editor(new WaveformEditor(m_session, m_stack)),
      m_multi(new MultitrackEditor(m_project, m_stack)) {
    Theme::instance()->applySaved();
    PreferencesDialog::applySaved(m_session);
    m_stack->setObjectName("EditorStack");
    m_stack->addWidget(m_editor);
    m_stack->addWidget(m_multi);
    // The middle, as upstream's: the editor (with the transport under it),
    // the Mixer and the Piano Roll, as tabs.
    m_center = new QTabWidget(this);
    m_center->setObjectName("CenterTabs");
    m_center->tabBar()->setFont(Chrome::tabFont(m_center->tabBar()->font()));
    m_center->tabBar()->setDrawBase(false);
    m_editorPage = new QWidget(m_center);
    {
        auto *v = new QVBoxLayout(m_editorPage);
        v->setContentsMargins(0, 0, 0, 0);
        v->setSpacing(0);
        m_stack->setParent(m_editorPage);
        v->addWidget(m_stack, 1);
    }
    m_center->addTab(m_editorPage, tr("Editor"));
    setCentralWidget(m_center);
    setAcceptDrops(true);
    setDockNestingEnabled(true);

    m_toolBar = addToolBar(tr("Main"));
    m_toolBar->setObjectName("MainToolBar");
    m_toolBar->hide(); // upstream has none: the transport sits under the editor
    buildFileMenu();
    buildEditMenu();
    buildViewMenu();
    buildEffectsMenu();
    buildTransportMenu();
    buildMultitrackMenu();
    buildToolsBar();
    buildDocks();
    buildWorkspaceMenu();
    buildStatusBar();
    buildTransportBar();
    Hud::install(this); // the glass HUD look: backdrop, frames, scanlines (src/chrome/Hud)
    DockCorners::install(this); // --- chrome: four-corner divider dragging (upstream corners.rs)
    Skin::install(this); // columns, bands, marble bars, title, status line (src/chrome/Skin)
    // Retro: panels as win95 windows; the transport as backlit caps (src/chrome/Retro, Backlit).
    Retro::install(this, m_center);
    if (auto *bar = m_editorPage->findChild<QFrame *>("TransportBar"))
        for (QToolButton *b : bar->findChildren<QToolButton *>())
            if (QAction *a = b->defaultAction(); a && !b->menu())
                Backlit::adopt(b, a == m_recordAction                                         ? "accent_alt"
                                  : a == m_playAction || a == m_pauseAction || a == m_loopAction ? "accent"
                                                                                                 : "text");

    buildHelpMenu();
    TitleBar::install(this); // a drawn theme's own title bar (src/chrome/TitleBar)

    connect(m_session, &Session::playingChanged, this, [this](bool playing) {
        m_playAction->setChecked(playing);
        m_playAction->setText(playing ? tr("&Stop") : tr("&Play"));
        updateTime();
    });
    connect(m_session, &Session::positionChanged, this, &MainWindow::updateTime);
    connect(m_session, &Session::recordingProgress, this, [this](double secs, float level) {
        m_timeLabel->setText(tr("\u25CF REC %1").arg(formatTime(secs)));
        Q_EMIT m_session->levels(level, level);
    });
    connect(m_session, &Session::recordingChanged, this, [this](bool on) {
        if (!on)
            updateTime();
    });
    connect(m_session, &Session::cursorChanged, this, &MainWindow::updateTime);
    connect(m_session, &Session::selectionChanged, this, [this] {
        updateSelectionLabel();
        updateActions();
    });
    connect(m_session, &Session::specSelectionChanged, this, &MainWindow::updateActions);
    connect(m_session, &Session::currentChanged, this, [this] {
        updateTitle();
        updateTime();
        updateSelectionLabel();
        updateActions();
    });
    connect(m_session, &Session::loaded, this, &MainWindow::updateTitle);
    // --- step2-open: a background open landing says so as openFile() does;
    // the pointer shows something is being read without holding anything up.
    connect(m_session, &Session::loadFinished, this,
            [this](const QString &path, bool ok, bool cancelled, const QString &error) {
                const QString name = QFileInfo(path).fileName();
                if (ok) {
                    if (m_session->notice().isEmpty())
                        statusBar()->showMessage(tr("Opened %1").arg(name), 4000);
                    QSettings().setValue("files/lastDir", QFileInfo(path).absolutePath());
                } else if (!cancelled) {
                    statusBar()->clearMessage();
                    // Not waited for: the window goes on while it shows.
                    auto *box = new QMessageBox(QMessageBox::Warning, tr("Could not open file"),
                                                tr("%1 could not be opened.\n\n%2").arg(name, error),
                                                QMessageBox::Ok, this);
                    box->setAttribute(Qt::WA_DeleteOnClose);
                    box->open();
                } else {
                    statusBar()->clearMessage();
                }
            });
    connect(m_session, &Session::loadingChanged, this, [this] {
        const bool busy = !m_session->loading().isEmpty();
        if (busy != m_loadingCursor) {
            m_loadingCursor = busy;
            if (busy)
                QApplication::setOverrideCursor(Pointers::cursor(Qt::BusyCursor));
            else
                QApplication::restoreOverrideCursor();
        }
    });
    // --- end step2-open
    connect(m_session, &Session::documentsChanged, this, &MainWindow::updateTitle);
    connect(m_session, &Session::audioChanged, this, &MainWindow::updateTime);
    connect(m_session, &Session::historyChanged, this, [this] {
        updateTitle();
        updateActions();
    });
    connect(m_session, &Session::specProgress, this, [this](float p) {
        m_progress->setVisible(p >= 0);
        m_progress->setValue(static_cast<int>(std::max(0.0f, p) * 100));
        updateActions();
    });
    connect(m_session, &Session::deviceChanged, this, &MainWindow::updateDevice);
    connect(m_session, &Session::message, this,
            [this](const QString &text) { statusBar()->showMessage(text, 8000); });
    connect(m_project, &Project::message, this, [this](const QString &text) { statusBar()->showMessage(text, 8000); });
    // The session's history and markers show in the panels in the Multitrack.
    connect(m_project, &Project::historyChanged, m_session, &Session::historyChanged);
    connect(m_project, &Project::historyChanged, this, [this] {
        updateTitle();
        updateActions();
    });
    connect(m_project, &Project::selectionChanged, this, &MainWindow::updateActions);
    connect(m_project, &Project::loaded, this, &MainWindow::updateTitle);
    connect(m_project, &Project::cursorChanged, this, &MainWindow::updateTime);
    connect(m_project, &Project::changed, this, [this] {
        if (m_session->isMultitrack()) {
            updateTime();
            updateTitle();
        }
    });
    connect(m_session, &Session::modeChanged, this, &MainWindow::modeChanged);
    connect(m_session, &Session::exportProgress, this, [this](float p) {
        if (p < 0) {
            if (m_exportProgress) {
                m_exportProgress->hide();
                m_exportProgress->deleteLater();
                m_exportProgress = nullptr;
            }
            return;
        }
        if (!m_exportProgress) {
            m_exportProgress = new QProgressDialog(this);
            m_exportProgress->setWindowTitle(tr("Exporting"));
            m_exportProgress->setRange(0, 1000);
            m_exportProgress->setMinimumDuration(400);
            m_exportProgress->setAutoClose(false);
            m_exportProgress->setAutoReset(false);
            connect(m_exportProgress, &QProgressDialog::canceled, this,
                    [this] { m_session->editor().export_cancel(); });
        }
        const rust::String label = m_session->editor().export_label();
        m_exportProgress->setLabelText(QString::fromUtf8(label.data(), static_cast<qsizetype>(label.size())));
        m_exportProgress->setValue(static_cast<int>(p * 1000));
    });
    connect(m_multi, &MultitrackEditor::masterRackRequested, this, [this] {
        m_rack->setTarget(1);
        if (auto *dock = findChild<QDockWidget *>("RackDock")) {
            dock->show();
            dock->raise();
        }
    });
    connect(m_multi->lanes(), &MultitrackView::openClip, this, [this](quint64 clip) {
        if (m_session->editor().mt_is_midi_clip(clip)) {
            m_pianoRoll->setClip(clip);
            showCenterTab(m_pianoRoll, true, true);
            m_pianoRoll->grid()->setFocus();
            return;
        }
        const int doc = m_project->clipDocument(clip);
        if (doc < 0) {
            statusBar()->showMessage(tr("This clip's file is not open."), 6000);
            return;
        }
        m_session->setMultitrack(false);
        m_session->setCurrentIndex(doc);
    });
    connect(m_multi->lanes(), &MultitrackView::filesDropped, this,
            [this](const QStringList &dropped, int row, double t, bool alt) {
                // --- drop-ghost: as upstream's import_paths: folders searched,
                // loose files in natural order, then laid out as the ghosts
                // showed (layout_drop) in one step once all are open.
                std::vector<rust::String> in;
                for (const QString &p : dropped)
                    in.emplace_back(p.toStdString());
                const af2::DropFiles found = af2::drop_expand({in.data(), in.size()}, true);
                QStringList paths;
                for (const rust::String &p : found.sessions)
                    paths << QString::fromUtf8(p.data(), static_cast<qsizetype>(p.size()));
                // --- sessions: session files go in as session clips (upstream linked.rs)
                // Sessions first, one per track; the audio from the lane after them.
                if (!paths.isEmpty())
                    SessionFiles::of(this)->takeDroppedSessions(paths, row, t, &row);
                // --- end sessions
                QList<int> docs;
                for (const rust::String &r : found.audio) {
                    const QString p = QString::fromUtf8(r.data(), static_cast<qsizetype>(r.size()));
                    if (openFile(p) && m_session->currentIndex() >= 0)
                        docs << m_session->currentIndex();
                }
                if (docs.isEmpty())
                    return;
                if (!m_session->isMultitrack())
                    m_session->setMultitrack(true);
                m_project->placeDocs(docs, row, t, alt);
                // --- end drop-ghost
            });

    QSettings settings;
    if (!restoreGeometry(settings.value("window/geometry").toByteArray()))
        resize(1280, 760);
    // Window layouts from before the panels took upstream's places are
    // left behind for its Music workspace.
    const bool oldLayout = settings.value("window/layout").toInt() != kLayoutVersion;
    if (oldLayout && settings.contains("window/state") && Theme::instance()->current() == QLatin1String("System"))
        Theme::instance()->apply(QStringLiteral("Analog")); // once, with upstream's arrangement: its look too
    if (oldLayout || !restoreState(settings.value("window/state").toByteArray(), kLayoutVersion))
        applyWorkspace(settings.value("workspace/current", QStringLiteral("Music")).toString());
    settings.setValue("window/layout", kLayoutVersion);
    // --- media: once, the Video panel joins an arrangement saved before
    // it existed, behind History, and the Visualizer the Phase Wheel's
    // (upstream ui.rs load_layout); closing them later is kept.
    if (!settings.value("window/mediaJoined").toBool()) {
        for (auto [lead, late] : {std::pair{"HistoryDock", "VideoDock"}, std::pair{"PhaseDock", "VisualizerDock"}}) {
            auto *l = findChild<QDockWidget *>(QLatin1String(lead));
            auto *d = findChild<QDockWidget *>(QLatin1String(late));
            if (!l || !d)
                continue;
            if (l->isHidden() || l->isFloating()) {
                d->hide();
                continue;
            }
            tabifyDockWidget(l, d);
            d->show();
            l->raise();
        }
        settings.setValue("window/mediaJoined", true);
    }
    // --- end media
    applyShortcuts(); // the user's own keys over the defaults

    // Only the editor in front's tools and keys (T is a tool in both).
    modeChanged(m_session->isMultitrack());
    if (Prefs::startInMultitrack())
        m_session->setMultitrack(true);
}

// --- Menus -------------------------------------------------------------------

void MainWindow::buildFileMenu() {
    QMenu *m = menuBar()->addMenu(tr("&File"));
    QAction *newA = menuAction(m, tr("&New Audio File…"), QKeySequence::New, this, [this] { newFile(); });
    newA->setIcon(QIcon::fromTheme(QIcon::ThemeIcon::DocumentNew));
    QAction *open = menuAction(m, tr("&Open…"), QKeySequence::Open, this, [this] { chooseFile(); });
    open->setIcon(QIcon::fromTheme(QIcon::ThemeIcon::DocumentOpen));
    m_closeAction = menuAction(m, tr("&Close"), QKeySequence::Close, this,
                               [this] { closeDocument(m_session->currentIndex()); });
    m->addSeparator();
    m_saveAction = menuAction(m, tr("&Save"), QKeySequence::Save, this, [this] { save(); });
    m_saveAction->setIcon(QIcon::fromTheme(QIcon::ThemeIcon::DocumentSave));
    m_saveAsAction =
        menuAction(m, tr("Save &As…"), QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_S), this, [this] { saveAs(); });
    m_saveAsAction->setIcon(QIcon::fromTheme(QIcon::ThemeIcon::DocumentSaveAs));
    m_saveSelectionAction =
        menuAction(m, tr("Save Se&lection As…"), {}, this, [this] { openExport(ExportDialog::SaveSelection); });
    m_waveOnly << m_saveSelectionAction;
    m->addSeparator();
    // --- sessions: New Multitrack Session's dialog (upstream new_dialogs.rs);
    // the session open is set aside, not closed (see the Files panel).
    menuAction(m, tr("New Multitrack Sessio&n…"), QKeySequence(Qt::CTRL | Qt::ALT | Qt::Key_N), this,
               [this] { SessionFiles::of(this)->newSession(); })
        ->setProperty("af2Cmd", QStringLiteral("NewSession"));
    // --- end sessions
    SessionFiles::of(this)->addTemplatesMenu(m); // --- p2-tmpl: New Session from Template // --- end p2-tmpl
    menuAction(m, tr("Open Session…"), QKeySequence(Qt::CTRL | Qt::ALT | Qt::Key_O), this, [this] { chooseSession(); });
    m_multiOnly << menuAction(m, tr("Save Session"), QKeySequence(Qt::CTRL | Qt::ALT | Qt::Key_S), this,
                              [this] { saveSession(false); });
    m_multiOnly << menuAction(m, tr("Save Session As…"), {}, this, [this] { saveSession(true); });
    SessionFiles::of(this)->addSaveTemplate(m); // --- p2-tmpl: Save as Session Template // --- end p2-tmpl
    SessionFiles::of(this)->addRestore(m); // --- sessions: Restore From Backup
    menuAction(m, tr("Export C&hapters…"), {}, this, [this] { exportChapters(); })->setObjectName("ExportChapters");
    m_multiOnly << menuAction(m, tr("Export &Mixdown…"), QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_E), this,
                              [this] { exportMixdown(); });
    SessionFiles::of(this)->addExports(m); // --- sessions: Export Session Audio, the .otio copy
    m->addSeparator();
    menuAction(m, tr("&Quit"), QKeySequence::Quit, this, [this] { close(); })
        ->setIcon(QIcon::fromTheme(QIcon::ThemeIcon::ApplicationExit));

    m_toolBar->addAction(newA);
    m_toolBar->addAction(open);
    m_toolBar->addAction(m_saveAction);
    m_toolBar->addSeparator();
}

void MainWindow::buildEditMenu() {
    QMenu *m = menuBar()->addMenu(tr("&Edit"));
    Session *s = m_session;
    m_undoAction = menuAction(m, tr("&Undo"), QKeySequence(Qt::CTRL | Qt::Key_Z), s, [s] { s->undo(); });
    m_undoAction->setIcon(QIcon::fromTheme(QIcon::ThemeIcon::EditUndo));
    m_redoAction = menuAction(m, tr("&Redo"), {}, s, [s] { s->redo(); });
    m_redoAction->setShortcuts({QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_Z), QKeySequence(Qt::CTRL | Qt::Key_Y)});
    m_redoAction->setIcon(QIcon::fromTheme(QIcon::ThemeIcon::EditRedo));
    // The menu names the step; the toolbar keeps a short label.
    m_undoAction->setIconText(tr("Undo"));
    m_redoAction->setIconText(tr("Redo"));
    m->addSeparator();
    Project *pr = m_project;
    m_cutAction = menuAction(m, tr("Cu&t"), QKeySequence::Cut, s, [s, pr] { s->isMultitrack() ? pr->cut() : s->cut(); });
    m_cutAction->setIcon(QIcon::fromTheme(QIcon::ThemeIcon::EditCut));
    m_copyAction =
        menuAction(m, tr("&Copy"), QKeySequence::Copy, s, [s, pr] { s->isMultitrack() ? pr->copy() : s->copy(); });
    m_copyAction->setIcon(QIcon::fromTheme(QIcon::ThemeIcon::EditCopy));
    m_pasteAction =
        menuAction(m, tr("&Paste"), QKeySequence::Paste, s, [s, pr] { s->isMultitrack() ? pr->paste() : s->paste(); });
    m_pasteAction->setIcon(QIcon::fromTheme(QIcon::ThemeIcon::EditPaste));
    m_deleteAction = menuAction(m, tr("&Delete"), {}, s,
                                [s, pr] { s->isMultitrack() ? pr->deleteClips() : s->deleteSelection(); });
    m_deleteAction->setShortcuts({QKeySequence(Qt::Key_Delete), QKeySequence(Qt::Key_Backspace)});
    m_deleteAction->setIcon(QIcon::fromTheme(QIcon::ThemeIcon::EditDelete));
    m_cropAction = menuAction(m, tr("C&rop"), QKeySequence(Qt::CTRL | Qt::Key_T), s, [s] { s->crop(); });
    m->addSeparator();
    m_silenceAction = menuAction(m, tr("&Silence"), {}, s, [s] { s->silence(); });
    m_insertSilenceAction = menuAction(m, tr("&Insert Silence…"), {}, this, [this] { askInsertSilence(); });
    m_waveOnly << m_cropAction << m_silenceAction << m_insertSilenceAction;
    m->addSeparator();
    m_addMarkerAction = menuAction(m, tr("Add &Marker"), QKeySequence(Qt::Key_M), s, [s] { s->addMarkerAtPlayhead(); });
    m->addSeparator();
    menuAction(m, tr("Select &All"), QKeySequence::SelectAll, s, [s, pr] {
        if (s->isMultitrack())
            pr->setSelection(0, pr->duration());
        else
            s->selectAll();
    })
        ->setIcon(QIcon::fromTheme(QIcon::ThemeIcon::EditSelectAll));
    menuAction(m, tr("Clear Selectio&n"), QKeySequence(Qt::Key_Escape), this, [this] { escape(); });

    m_toolBar->addAction(m_undoAction);
    m_toolBar->addAction(m_redoAction);
    m_toolBar->addSeparator();
    m_toolBar->addAction(m_cutAction);
    m_toolBar->addAction(m_copyAction);
    m_toolBar->addAction(m_pasteAction);
    m_toolBar->addSeparator();
    m->addSeparator();
    menuAction(m, tr("&Keyboard Shortcuts…"), QKeySequence(Qt::ALT | Qt::Key_K), this, [this] { openShortcuts(); })->setObjectName("KeyboardShortcuts");
    QAction *prefs = menuAction(m, tr("Se&ttings…"), QKeySequence(QKeySequence::Preferences), this,
                                [this] { openPreferences(); });
    prefs->setObjectName("Preferences");
    prefs->setMenuRole(QAction::PreferencesRole);
}

void MainWindow::buildViewMenu() {
    m_viewMenu = menuBar()->addMenu(tr("&View"));
    QMenu *m = m_viewMenu;
    WaveformEditor *e = m_editor;
    MultitrackEditor *mt = m_multi;
    Session *s = m_session;
    QAction *zin = menuAction(m, tr("Zoom &In"), {}, e, [e, mt, s] { s->isMultitrack() ? mt->zoomIn() : e->zoomIn(); });
    zin->setShortcuts({QKeySequence(Qt::Key_Equal), QKeySequence(Qt::Key_Plus)});
    zin->setIcon(Chrome::icon(Chrome::Glyph::Plus));
    m_zoomInAction = zin;
    QAction *zout = menuAction(m, tr("Zoom &Out"), QKeySequence(Qt::Key_Minus), e,
                               [e, mt, s] { s->isMultitrack() ? mt->zoomOut() : e->zoomOut(); });
    zout->setIcon(Chrome::icon(Chrome::Glyph::Minus));
    m_zoomOutAction = zout;
    m_zoomSelAction = menuAction(m, tr("Zoom to &Selection"), QKeySequence(Qt::Key_Backslash), e,
                                 [e, mt, s] { s->isMultitrack() ? mt->zoomToSelection() : e->zoomToSelection(); });
    QAction *zfull = menuAction(m, tr("Zoom Out &Full"), QKeySequence(Qt::Key_Bar), e,
                                [e, mt, s] { s->isMultitrack() ? mt->zoomFull() : e->zoomFull(); });
    zfull->setIcon(Chrome::icon(Chrome::Glyph::ZoomFull));
    m_zoomFullAction = zfull;
    m_zoomSelAction->setIcon(Chrome::icon(Chrome::Glyph::ZoomSel));
    m->addSeparator();
    m_waveOnly << (m_ampInAction = menuAction(m, tr("Amplitude Zoom In"), QKeySequence(Qt::ALT | Qt::Key_Equal), e,
                                              [e] { e->ampIn(); }));
    m_waveOnly << (m_ampOutAction = menuAction(m, tr("Amplitude Zoom Out"), QKeySequence(Qt::ALT | Qt::Key_Minus), e,
                                               [e] { e->ampOut(); }));
    m_waveOnly << menuAction(m, tr("Reset Amplitude Zoom"), {}, e, [e] { e->ampReset(); });
    m->addSeparator();
    m_spectralViewAction = m->addAction(tr("S&pectral Display"));
    m_waveOnly << m_spectralViewAction;
    m_spectralViewAction->setCheckable(true);
    m_spectralViewAction->setChecked(e->isSpectralVisible());
    connect(m_spectralViewAction, &QAction::toggled, e, &WaveformEditor::setSpectralVisible);
    // --- chrome: View > Show HUD, the level knob over the Waveform (U)
    if (LevelHud *hud = e->levelHud()) {
        QAction *a = m->addAction(tr("Show HUD"));
        a->setObjectName("ShowLevelHud");
        a->setProperty("af2Cmd", QStringLiteral("ToggleLevelHud"));
        a->setToolTip(tr("The level knob floating over the Waveform editor"));
        a->setCheckable(true);
        a->setChecked(hud->isShownPref());
        m_waveOnly << a;
        connect(a, &QAction::toggled, hud, &LevelHud::setShownPref);
        connect(hud, &LevelHud::shownPrefChanged, a, &QAction::setChecked);
    }
    // --- end chrome
    m->addSeparator();
    // Themes: listed when shown (the user's own files come and go).
    QMenu *themes = m->addMenu(tr("&Theme"));
    themes->setObjectName("ThemeMenu");
    connect(themes, &QMenu::aboutToShow, this, [this, themes] {
        themes->clear();
        Theme *th = Theme::instance();
        auto *group = new QActionGroup(themes);
        QString last = QStringLiteral("\x01");
        for (const Theme::Entry &t : th->list()) {
            if (t.group != last) {
                if (last != QStringLiteral("\x01"))
                    themes->addSeparator();
                if (!t.group.isEmpty())
                    themes->addSection(t.group);
                last = t.group;
            }
            QAction *a = themes->addAction(t.name, this, [th, name = t.name] { th->apply(name); });
            a->setObjectName("Theme:" + t.name);
            a->setToolTip(t.author);
            a->setCheckable(true);
            a->setChecked(t.name == th->current());
            group->addAction(a);
        }
        // --- Skin: Mall Pastel '95 held at a phase of the day (src/chrome/LiveTheme).
        if (LiveTheme::takesPhase(th->current())) {
            QMenu *phase = themes->addMenu(tr("Phase: %1").arg(LiveTheme::phaseName(LiveTheme::phase())));
            phase->setObjectName("ThemePhaseMenu");
            auto *phases = new QActionGroup(phase);
            for (const auto &[key, name] : LiveTheme::phases()) {
                QAction *a = phase->addAction(name, this, [key] { LiveTheme::setPhase(key); });
                a->setObjectName("ThemePhase:" + key);
                a->setCheckable(true);
                a->setChecked(key == LiveTheme::phase());
                phases->addAction(a);
            }
        }
        // --- end skin
        themes->addSeparator();
        themes->addAction(tr("Save Current Theme As…"), this, [this, th] {
            bool ok = false;
            const QString name = QInputDialog::getText(this, tr("Save Theme"), tr("Name of your theme:"),
                                                       QLineEdit::Normal, th->current() + tr(" (mine)"), &ok);
            if (!ok || name.trimmed().isEmpty())
                return;
            QString error;
            const QString path = th->saveCurrentAs(name.trimmed(), &error);
            if (path.isEmpty())
                QMessageBox::warning(this, tr("Save Theme"), error);
            else
                statusBar()->showMessage(tr("Saved as %1: edit it, then pick it from View > Theme.").arg(path), 8000);
        });
        themes->addAction(tr("Import Theme…"), this, [this, th] {
            const QString path = QFileDialog::getOpenFileName(this, tr("Import Theme"), QString(),
                                                              tr("AudiForm 2 themes (*.af2theme *.af27theme *.json)"));
            if (path.isEmpty())
                return;
            QString error;
            if (th->import(path, &error).isEmpty())
                QMessageBox::warning(this, tr("Import Theme"), error);
        });
        themes->addAction(tr("Open Themes Folder"), this, [] {
            const QString dir = Theme::dataDir() + "/themes";
            QDir().mkpath(dir);
            QDesktopServices::openUrl(QUrl::fromLocalFile(dir));
        });
    });
    // The theme chrome's clock hears the output (its beat flash).
    connect(m_session, &Session::levels, ChromeFx::instance(),
            [](float l, float r) { ChromeFx::instance()->feed(std::max(l, r)); });
    connect(Theme::instance(), &Theme::changed, this, [this] {
        // Views with cached pictures redraw in the new colours.
        for (QWidget *w : findChildren<QWidget *>())
            w->update();
    });
    // --- Visual effects (upstream's View > Visual Effects): Auto, Full, Lite.
    {
        QMenu *fx = m->addMenu(tr("Visual Effects"));
        fx->setObjectName("VisualEffectsMenu");
        auto *group = new QActionGroup(fx);
        const struct {
            int mode;
            const char *label, *tip;
        } modes[] = {
            {Prefs::VisualsAuto, QT_TR_NOOP("Auto"), QT_TR_NOOP("Full effects, cut back on their own if this device draws slowly")},
            {Prefs::VisualsFull, QT_TR_NOOP("Full"), QT_TR_NOOP("Every effect, always")},
            {Prefs::VisualsLite, QT_TR_NOOP("Lite"),
             QT_TR_NOOP("No moving backdrop, glow or scan lines: lightest on slow or battery-powered devices")},
        };
        for (const auto &md : modes) {
            QAction *a = fx->addAction(tr(md.label));
            a->setObjectName(QStringLiteral("VisualEffects%1").arg(md.mode));
            a->setToolTip(tr(md.tip));
            a->setCheckable(true);
            a->setData(md.mode);
            group->addAction(a);
            connect(a, &QAction::triggered, this, [m = md.mode] { Prefs::setVisualsMode(m); });
        }
        fx->setToolTipsVisible(true);
        QAction *chose = fx->addAction(tr("Auto chose Lite for this device"));
        chose->setEnabled(false);
        auto sync = [group, chose] {
            for (QAction *a : group->actions())
                a->setChecked(a->data().toInt() == Prefs::visualsMode());
            chose->setVisible(Prefs::visualsMode() == Prefs::VisualsAuto && Prefs::autoLite());
        };
        sync();
        connect(Prefs::instance(), &Prefs::changed, fx, sync);
        connect(ChromeFx::instance(), &ChromeFx::autoLiteChosen, this, [this] {
            statusBar()->showMessage(tr("Visual effects reduced for this device (View > Visual Effects)"), 8000);
        });
    }
    // --- end visual effects
    // --- Theme pointers (src/chrome/Pointers): the theme's own mouse pointers.
    QAction *pointers = m->addAction(tr("Theme &Pointers"));
    pointers->setObjectName("ThemePointers");
    pointers->setCheckable(true);
    pointers->setChecked(Pointers::enabled());
    pointers->setToolTip(tr("Show the theme's own mouse pointers"));
    connect(pointers, &QAction::toggled, this, [](bool on) { Pointers::setEnabled(on); });
    // --- end theme pointers
    m->addSeparator();
    m->addAction(m_toolBar->toggleViewAction());

    m_toolBar->addAction(zin);
    m_toolBar->addAction(zout);
    m_toolBar->addAction(zfull);
    m_toolBar->addSeparator();
}

void MainWindow::runEffect(const QString &id) {
    const QByteArray b = id.toUtf8();
    const rust::Str rid(b.constData(), static_cast<size_t>(b.size()));
    // --- fx: a plug-in goes into the rack shown (the selected track's, or
    // the file's in the Waveform editor) and opens (upstream's pick_effect).
    if (id.startsWith(QStringLiteral("vst3:")) || id.startsWith(QStringLiteral("native:"))) {
        if (!m_session->isMultitrack() && !m_session->isLoaded()) {
            statusBar()->showMessage(tr("Open a file first."), 5000);
            return;
        }
        if (auto *dock = findChild<QDockWidget *>("RackDock")) {
            dock->show();
            dock->raise();
        }
        if (m_session->isMultitrack())
            m_rack->setTarget(0);
        m_rack->addEffect(id, true);
        return;
    }
    // --- end fx
    if (m_session->isMultitrack()) {
        // In the Multitrack an effect goes into the selected track's rack.
        bool live = false;
        for (const af2::FxCategory &c : af2::fx_catalog())
            for (const af2::FxEntry &e : c.entries)
                live |= QString::fromUtf8(e.id.data(), static_cast<qsizetype>(e.id.size())) == id;
        if (!live) {
            statusBar()->showMessage(tr("This effect applies to files: use it in the Waveform editor."), 6000);
            return;
        }
        if (auto *dock = findChild<QDockWidget *>("RackDock")) {
            dock->show();
            dock->raise();
        }
        m_rack->setTarget(0);
        m_rack->addEffect(id, true);
        return;
    }
    if (!m_session->isLoaded()) {
        statusBar()->showMessage(tr("Open a file first."), 5000);
        return;
    }
    // No settings to make (Invert, Reverse...): straight in.
    bool any = false;
    for (const af2::FxControl &c : af2::fx_controls(rid))
        any |= !c.hidden;
    if (!any) {
        m_session->applyEffect(id, {});
        return;
    }
    EffectDialog dlg(m_session, id, this);
    dlg.exec();
}

void MainWindow::buildEffectsMenu() {
    QMenu *m = menuBar()->addMenu(tr("Effe&cts"));
    auto str = [](const rust::String &x) { return QString::fromUtf8(x.data(), static_cast<qsizetype>(x.size())); };
    for (const af2::FxEntry &e : af2::fx_top_level()) {
        const QString id = str(e.id);
        m->addAction(str(e.name), this, [this, id] { runEffect(id); });
    }
    m->addSeparator();
    // --- fx: upstream's one effect list (fx_menu::effect_list): the search,
    // the categories, CLAP/VST3/VST2, Native (Rust), the Plug-In Manager.
    EffectMenu::fill(m, false, [this](const QString &id) { runEffect(id); });
    // --- end fx
    m->addSeparator();
    QMenu *gen = m->addMenu(tr("&Generate"));
    menuAction(gen, tr("&Noise…"), {}, this, [this] {
        noiseDialog()->show();
        noiseDialog()->raise();
    });
    menuAction(gen, tr("&Tones…"), {}, this, [this] {
        tonesDialog()->show();
        tonesDialog()->raise();
    });
    QMenu *spec = m->addMenu(tr("&Spectrum"));
    Session *s = m_session;
    m_specActions << menuAction(spec, tr("&Play Selected Area"), {}, s, [s] { s->playSelectedArea(); });
    spec->addSeparator();
    for (const auto &[name, action] : kSpecEdits) {
        const QString label = tr(name);
        const int a = action;
        const QString undo = QString::fromLatin1(name); // --- p2-trans: the undo label in English, translated where shown
        m_specActions << menuAction(spec, label, {}, s, [s, a, undo] { s->runSpectral(a, undo); });
    }
    for (QAction *a : std::as_const(m_specActions))
        a->setToolTip(tr("Make a spectral selection first (Box, Lasso or Brush Select)"));
    spec->addSeparator();
    QAction *spot = menuAction(spec, tr("Spot Repair &Tool"), {}, this,
                               [this] { m_editor->tools()->setTool(SpectralTools::SpotRepair); });
    spot->setToolTip(tr("Paint over a sound in the spectrum; it is repaired when you let go"));
    m->addSeparator();
    // Noise reduction from a print of background noise.
    m_waveOnly << menuAction(m, tr("Capture &Noise Print"), QKeySequence(Qt::SHIFT | Qt::Key_P), this, [this] {
        try {
            const rust::String msg = m_session->editor().noise_capture();
            statusBar()->showMessage(QString::fromUtf8(msg.data(), static_cast<qsizetype>(msg.size())), 6000);
        } catch (const rust::Error &e) {
            QMessageBox::information(this, tr("Capture Noise Print"), QString::fromUtf8(e.what()));
        }
    });
    m_waveOnly << menuAction(m, tr("Reduce Noise with Print…"), {}, this, [this] { reduceNoiseWithPrint(); });
    m_waveOnly << menuAction(m, tr("Spatialize to S&urround…"), {}, this, [this] {
        SpatializeDialog dlg(m_session, this);
        dlg.exec();
    });
    m_waveOnly << menuAction(m, tr("&Diagnostics…"), {}, this, [this] {
        if (auto *d = findChild<QDockWidget *>("DiagnosticsDock")) {
            d->show();
            d->raise();
        }
    });
    m->addSeparator();
    // --- fx: the Plug-In Manager is in the effect list above
    // --- end fx
    buildFavorites(m);
    QAction *stemsAct = m->addAction(tr("AI &Stems (Audio Separation)…"), this, [this] {
        if (auto *d = findChild<QDockWidget *>("StemsDock")) {
            d->show();
            d->raise();
        }
    });
    stemsAct->setObjectName("AiStems");
}

void MainWindow::buildTransportMenu() {
    QMenu *m = menuBar()->addMenu(tr("&Transport"));
    Session *s = m_session;
    m_playAction = m->addAction(Chrome::icon(Chrome::Glyph::Play), tr("&Play"));
    m_playAction->setCheckable(true);
    m_playAction->setShortcut(Qt::Key_Space);
    m_playAction->setShortcutContext(Qt::ApplicationShortcut);
    // Checked by the session's state, not by the click itself.
    connect(m_playAction, &QAction::triggered, this, [this] {
        m_playAction->setChecked(m_session->isPlaying());
        m_session->togglePlay();
    });
    m_stopAction = m->addAction(Chrome::icon(Chrome::Glyph::Stop), tr("S&top"), this, [this] {
        if (m_session->isPlaying() || m_session->isRecording() || m_session->isPaused()) // --- p2-trans: paused too
            m_session->stop();
    });
    m_stopAction->setObjectName("Stop");
    // --- p2-trans: upstream's toggle_pause: the playhead and start marker
    // stay; Pause or Play continues. Lit while paused.
    m_pauseAction = m->addAction(Chrome::icon(Chrome::Glyph::Pause), tr("P&ause"), this, [this] {
        m_session->togglePause();
        m_pauseAction->setChecked(m_session->isPaused());
    });
    m_pauseAction->setCheckable(true);
    m_pauseAction->setToolTip(tr("Pause: the playhead and start marker stay; Pause or Play continues"));
    connect(m_session, &Session::playingChanged, m_pauseAction,
            [this] { m_pauseAction->setChecked(m_session->isPaused()); });
    // --- end p2-trans
    m_pauseAction->setObjectName("Pause");
    m_recordAction = m->addAction(Chrome::icon(Chrome::Glyph::Record), tr("&Record"));
    m_recordAction->setObjectName("Record");
    m_recordAction->setCheckable(true);
    m_recordAction->setShortcut(QKeySequence(Qt::SHIFT | Qt::Key_Space));
    m_recordAction->setShortcutContext(Qt::ApplicationShortcut);
    m_recordAction->setToolTip(tr("Record into the open file at the cursor, or onto the armed tracks in the Multitrack"));
    connect(m_recordAction, &QAction::triggered, this, [this] {
        m_recordAction->setChecked(m_session->isRecording());
        m_session->toggleRecord();
    });
    connect(m_session, &Session::recordingChanged, m_recordAction, &QAction::setChecked);
    QMenu *source = m->addMenu(tr("Record &Source"));
    m_recSourceMenu = source;
    connect(source, &QMenu::aboutToShow, this, [this, source] {
        // Listed when shown (devices and applications come and go).
        source->clear();
        const rust::String cur = m_session->editor().rec_default_line();
        const QString current = QString::fromUtf8(cur.data(), static_cast<qsizetype>(cur.size()));
        QHash<QString, QMenu *> groups;
        auto *group = new QActionGroup(source);
        for (const af2::RecSource &r : af2::rec_sources()) {
            auto qs = [](const rust::String &x) { return QString::fromUtf8(x.data(), static_cast<qsizetype>(x.size())); };
            const QString g = qs(r.group), line = qs(r.line);
            QMenu *into = source;
            if (g != tr("Inputs") && g != tr("System audio")) {
                into = groups.value(g);
                if (!into)
                    groups.insert(g, into = source->addMenu(g));
            }
            QAction *a = into->addAction(qs(r.label), this, [this, line] {
                const QByteArray b = line.toUtf8();
                m_session->editor().rec_set_default(rust::Str(b.constData(), static_cast<size_t>(b.size())));
                QSettings().setValue("record/source", line);
            });
            a->setCheckable(true);
            a->setChecked(line == current);
            group->addAction(a);
        }
    });
    {
        const QByteArray saved = QSettings().value("record/source").toString().toUtf8();
        if (!saved.isEmpty())
            m_session->editor().rec_set_default(rust::Str(saved.constData(), static_cast<size_t>(saved.size())));
    }
    m_loopAction = m->addAction(Chrome::icon(Chrome::Glyph::Loop), tr("&Loop Playback"));
    m_loopAction->setCheckable(true);
    m_loopAction->setShortcut(QKeySequence(Qt::CTRL | Qt::Key_L));
    connect(m_loopAction, &QAction::toggled, s, &Session::setLooping);
    m->addSeparator();
    Project *pr = m_project;
    QAction *toStart = menuAction(m, tr("Go to &Start"), QKeySequence(Qt::Key_Home), s,
                                  [s, pr] { s->isMultitrack() ? pr->setCursor(0.0) : s->setCursor(0.0); });
    toStart->setIcon(Chrome::icon(Chrome::Glyph::ToStart));
    m_toStartAction = toStart;
    // Rewind and Fast Forward: the cursor a few seconds back or on.
    auto nudge = [s, pr](double dt) {
        if (s->isMultitrack()) {
            pr->setCursor(std::clamp(pr->cursor() + dt, 0.0, std::max(0.0, pr->duration())));
        } else if (s->isLoaded()) {
            s->setCursor(std::clamp(s->cursor() + dt, 0.0, s->duration()));
        }
    };
    m_rewindAction = menuAction(m, tr("Re&wind"), {}, s, [nudge] { nudge(-kNudgeSecs); });
    m_rewindAction->setIcon(Chrome::icon(Chrome::Glyph::Rewind));
    m_forwardAction = menuAction(m, tr("&Fast Forward"), {}, s, [nudge] { nudge(kNudgeSecs); });
    m_forwardAction->setIcon(Chrome::icon(Chrome::Glyph::Forward));
    QAction *toEnd = menuAction(m, tr("Go to &End"), QKeySequence(Qt::Key_End), s, [s, pr] {
        s->isMultitrack() ? pr->setCursor(pr->duration()) : s->setCursor(s->duration());
    });
    toEnd->setIcon(Chrome::icon(Chrome::Glyph::ToEnd));
    m_toEndAction = toEnd;

    m_toolBar->addAction(toStart);
    m_toolBar->addAction(m_playAction);
    m_toolBar->addAction(m_recordAction);
    m_toolBar->addAction(toEnd);
    m_toolBar->addAction(m_loopAction);
}

void MainWindow::buildMultitrackMenu() {
    QMenu *m = menuBar()->addMenu(tr("&Multitrack"));
    Project *p = m_project;
    m_multiOnly << menuAction(m, tr("Add &Track"), QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_T), p,
                              [p] { p->addTrack(false); });
    // The keys AudiForm 2 gives each kind of track (upstream PR #23).
    m_multiOnly << menuAction(m, tr("Add M&IDI Track"), QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_M), p,
                              [p] { p->addMidiTrack(); });
    m_multiOnly << menuAction(m, tr("Add &Bus"), QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_B), p,
                              [p] { p->addTrack(true); });
    m_multiOnly << menuAction(m, tr("T&empo and Time Signature…"), {}, this, [this] { editTempo(); });
    m_multiOnly << SessionFiles::of(this)->addInsertSessionClip(m); // --- sessions: session clips
    {
        QMenu *spoken = m->addMenu(tr("Spoken &Word"));
        spoken->setObjectName("SpokenWordMenu");
        auto open = [this](SpokenWordDialog::Tool t) {
            SpokenWordDialog dlg(m_project, t, this);
            dlg.exec();
        };
        spoken->addAction(tr("Auto Duck…"), this, [open] { open(SpokenWordDialog::AutoDuck); });
        spoken->addAction(tr("Speaker Balance…"), this, [open] { open(SpokenWordDialog::SpeakerBalance); });
        spoken->addAction(tr("Strip Silence…"), this, [open] { open(SpokenWordDialog::StripSilence); });
        spoken->addSeparator();
        spoken->addAction(tr("Add Podcast Tracks"), this, [this] {
            m_session->editor().mt_add_podcast_tracks();
            m_project->notifyEdited();
        });
        m_multiOnly << spoken->menuAction();
    }
    {
        QAction *metro = m->addAction(tr("&Metronome"));
        connect(metro, &QAction::triggered, this, [this](bool on) {
            if (m_session->editor().mt_set_metronome(on))
                m_project->notifyEdited();
        });
        metro->setObjectName("Metronome");
        metro->setCheckable(true);
        connect(m, &QMenu::aboutToShow, metro, [this, metro] { metro->setChecked(m_session->editor().mt_tempo().metronome); });
        m_multiOnly << metro;
    }
    m_multiOnly << menuAction(m, tr("3D &Space…"), {}, this, [this] {
        if (auto *d = findChild<QDockWidget *>("SpaceDock")) {
            d->show();
            d->raise();
        }
    });
    m_multiOnly << menuAction(m, tr("Export 3D Mix…"), {}, this, [this] { exportBed(); });
    m_multiOnly << menuAction(m, tr("Import MIDI File…"), {}, this, [this] {
        const QString path = QFileDialog::getOpenFileName(this, tr("Import MIDI File"), QString(),
                                                          tr("MIDI files (*.mid *.midi *.smf)"));
        if (path.isEmpty())
            return;
        const QByteArray b = path.toUtf8();
        try {
            const uint32_t n = m_session->editor().mt_import_midi(rust::Str(b.constData(), static_cast<size_t>(b.size())));
            m_project->notifyEdited();
            statusBar()->showMessage(tr("%n MIDI track(s) added.", nullptr, static_cast<int>(n)), 6000);
        } catch (const rust::Error &e) {
            QMessageBox::warning(this, tr("Import MIDI File"), QString::fromUtf8(e.what()));
        }
    });
    m_multiOnly << menuAction(m, tr("Export MIDI File…"), {}, this, [this] {
        QString path = QFileDialog::getSaveFileName(this, tr("Export MIDI File"), m_project->name() + ".mid",
                                                    tr("MIDI files (*.mid)"));
        if (path.isEmpty())
            return;
        if (!path.endsWith(".mid", Qt::CaseInsensitive) && !path.endsWith(".midi", Qt::CaseInsensitive))
            path += ".mid";
        const QByteArray b = path.toUtf8();
        try {
            m_session->editor().mt_export_midi(rust::Str(b.constData(), static_cast<size_t>(b.size())));
        } catch (const rust::Error &e) {
            QMessageBox::warning(this, tr("Export MIDI File"), QString::fromUtf8(e.what()));
        }
    });
    m->addSeparator();
    m_multiOnly << menuAction(m, tr("&Split at Playhead"), QKeySequence(Qt::CTRL | Qt::Key_K), p,
                              [p] { p->splitAtCursor(); });
    m_multiOnly << menuAction(m, tr("&Duplicate Clips"), QKeySequence(Qt::CTRL | Qt::Key_D), p,
                              [p] { p->duplicate(); });
    m_multiOnly << menuAction(m, tr("Clip &Properties…"), QKeySequence(Qt::ALT | Qt::Key_Return), this, [this] {
        const QList<quint64> sel = m_project->selectedClips();
        if (sel.isEmpty()) {
            statusBar()->showMessage(tr("Select a clip first."), 5000);
            return;
        }
        ClipPropertiesDialog dlg(m_project, sel.first(), this);
        dlg.exec();
    });
    // Nudge: one pixel at the zoom shown (Shift: five), as upstream.
    auto nudge = [this](double px) {
        const double perPx = m_multi->timeView()->length() / std::max(1, m_multi->lanes()->width());
        m_project->nudge(px * perPx);
    };
    m_multiOnly << menuAction(m, tr("Nudge Clips Left"), QKeySequence(Qt::ALT | Qt::Key_Comma), this,
                              [nudge] { nudge(-1); });
    m_multiOnly << menuAction(m, tr("Nudge Clips Right"), QKeySequence(Qt::ALT | Qt::Key_Period), this,
                              [nudge] { nudge(1); });
    m_multiOnly << menuAction(m, tr("Nudge Clips Left (Big Step)"), QKeySequence(Qt::ALT | Qt::SHIFT | Qt::Key_Comma),
                              this, [nudge] { nudge(-5); });
    m_multiOnly << menuAction(m, tr("Nudge Clips Right (Big Step)"),
                              QKeySequence(Qt::ALT | Qt::SHIFT | Qt::Key_Period), this, [nudge] { nudge(5); });
    QMenu *ripple = m->addMenu(tr("&Ripple Delete"));
    m_multiOnly << ripple->menuAction();
    ripple->addAction(tr("Selected Clips"), p, &Project::rippleDeleteClips);
    ripple->addAction(tr("Time Selection on Every Track"), p, [p] { p->rippleDeleteTime(-1); });
    ripple->addAction(tr("Time Selection on the Selected Track"), p, [p] {
        for (const MtTrack &t : p->tracks())
            if (t.selected)
                p->rippleDeleteTime(static_cast<qint64>(t.id));
    });
    m->addSeparator();
    m_multiOnly << menuAction(m, tr("Bounce Selected Track to New Track"), {}, this, [this] {
        for (const MtTrack &t : m_project->tracks()) {
            if (!t.selected)
                continue;
            const QString dir = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation) + "/bounces";
            QDir().mkpath(dir);
            const QString path =
                QStringLiteral("%1/Bounce %2.wav").arg(dir).arg(QDateTime::currentMSecsSinceEpoch());
            QString error;
            if (!m_project->bounceTrack(t.id, path, &error))
                QMessageBox::warning(this, tr("Could not bounce"), error);
            return;
        }
        statusBar()->showMessage(tr("Select a track to bounce (click its header)."), 6000);
    });
    m_multiOnly << menuAction(m, tr("Export Track &Stems…"), {}, this, [this] { exportStems(); });
    m_multiOnly << menuAction(m, tr("Mixdown Session to New File"), {}, this, [this] {
        QString error;
        if (!m_project->mixdownToFile(m_project->hasSelection(), &error))
            QMessageBox::warning(this, tr("Could not mix down"), error);
    });
    m_multiOnly << menuAction(m, tr("Export &Mixdown…"), {}, this, [this] { exportMixdown(); });
    m->addSeparator();
    m_multiOnly << menuAction(m, tr("Collect Session &Media"), {}, this, [this] {
        try {
            const rust::Vec<uint32_t> r = m_session->editor().mt_collect_media();
            m_project->notifyEdited();
            QString msg = r[0] == 0 ? tr("Every file is already in the session folder.")
                                    : tr("Copied %n file(s) into the session folder.", nullptr, static_cast<int>(r[0]));
            if (r[1])
                msg += tr(" %n could not be copied.", nullptr, static_cast<int>(r[1]));
            statusBar()->showMessage(msg, 8000);
        } catch (const rust::Error &e) {
            QMessageBox::information(this, tr("Collect Session Media"), QString::fromUtf8(e.what()));
        }
    });
    m_multiOnly << menuAction(m, tr("Close Session"), {}, this, [this] { closeSession(0); });
}

void MainWindow::exportStems() { openExport(ExportDialog::Stems); }

bool MainWindow::closeSession(int index) {
    if (index < 0 || index >= m_project->sessionCount())
        return true;
    if (m_project->isSessionDirty(index)) {
        // In front while asking, so it is clear which session it is.
        m_project->switchSession(index);
        if (!maybeSaveSession())
            return false;
        index = 0;
    }
    m_project->closeSession(index);
    return true;
}

void MainWindow::modeChanged(bool multitrack) {
    m_stack->setCurrentWidget(multitrack ? static_cast<QWidget *>(m_multi) : m_editor);
    m_center->setCurrentWidget(m_editorPage);
    for (QWidget *w : std::as_const(m_waveOnlyWidgets))
        w->setVisible(!multitrack);
    for (QWidget *w : std::as_const(m_multiOnlyWidgets))
        w->setVisible(multitrack);
    updateInfoLabel();
    if (QAction *a = m_modes->actions().value(multitrack ? 1 : 0))
        a->setChecked(true);
    // Only the actions of the editor in front take keys (T is a tool in both).
    for (QAction *a : std::as_const(m_waveOnly))
        a->setVisible(!multitrack);
    for (QAction *a : std::as_const(m_multiOnly))
        a->setVisible(multitrack);
    const auto t = m_editor->tools()->tool();
    m_brushAction->setVisible(!multitrack && (t == SpectralTools::BrushSelect || t == SpectralTools::SpotRepair));
    if (multitrack) {
        // The bridge makes a session the first time the Multitrack shows,
        // without a word: the panels hear of it here.
        if (m_project->hasSession() && !m_sessionAnnounced) {
            m_sessionAnnounced = true;
            Q_EMIT m_project->loaded();
        }
        // The Mixer comes along the first time.
        QSettings settings;
        if (!settings.value("multitrack/mixerShown").toBool()) {
            settings.setValue("multitrack/mixerShown", true);
            showCenterTab(m_mixer, true);
        }
        m_multi->lanes()->setFocus();
    }
    updateTitle();
    updateTime();
    updateSelectionLabel();
    updateActions();
}

void MainWindow::chooseSession() {
    const QString dir = QSettings().value("files/lastSessionDir", QSettings().value("files/lastDir")).toString();
    const QString path = QFileDialog::getOpenFileName(
        this, tr("Open Session"), dir,
        tr("Sessions (*.audfrm *.audpack *.audarc *.altaudio *.altemplate *.sesx *.aup3 *.otio);;All files (*)")); // --- sessions: .audarc
    if (!path.isEmpty())
        openSession(path);
}

bool MainWindow::openSession(const QString &given) {
    // --- sessions: an archive (.audarc) unpacks beside it, then its session opens
    QString path = given;
    if (QFileInfo(path).suffix().compare(QLatin1String("audarc"), Qt::CaseInsensitive) == 0) {
        path = SessionFiles::of(this)->unpackArchive(given);
        if (path.isEmpty())
            return false;
    }
    // --- end sessions
    QString error;
    QApplication::setOverrideCursor(Pointers::cursor(Qt::WaitCursor)); // the theme's, if it has one
    statusBar()->showMessage(tr("Opening %1…").arg(QFileInfo(path).fileName()));
    QApplication::processEvents(QEventLoop::ExcludeUserInputEvents);
    const bool ok = m_project->open(path, &error);
    QApplication::restoreOverrideCursor();
    if (!ok) {
        statusBar()->clearMessage();
        QMessageBox::warning(this, tr("Could not open session"),
                             tr("%1 could not be opened.\n\n%2").arg(QFileInfo(path).fileName(), error));
        return false;
    }
    QSettings().setValue("files/lastSessionDir", QFileInfo(path).absolutePath());
    return true;
}

bool MainWindow::saveSession(bool askPath) {
    if (!m_project->hasSession())
        return false;
    QString path = m_project->path();
    if (askPath || path.isEmpty()) {
        // --- p2-sess: Save Session As's dialog, with the .otio copy among its
        // formats as upstream's Save As has it (SessionFiles); the copy
        // leaves the session unsaved.
        path = SessionFiles::of(this)->askSaveSessionPath();
        if (path.isEmpty())
            return false;
        // --- end p2-sess
    }
    QString error;
    if (!m_project->save(path, &error)) {
        QMessageBox::warning(this, tr("Could not save the session"), error);
        return false;
    }
    QSettings().setValue("files/lastSessionDir", QFileInfo(path).absolutePath());
    return true;
}

bool MainWindow::maybeSaveSession() {
    if (!m_project->hasSession() || !m_project->isDirty())
        return true;
    const auto answer = QMessageBox::warning(this, tr("Unsaved changes"),
                                             tr("The session %1 has unsaved changes. Save them?").arg(m_project->name()),
                                             QMessageBox::Save | QMessageBox::Discard | QMessageBox::Cancel,
                                             QMessageBox::Save);
    if (answer == QMessageBox::Save)
        return saveSession(false);
    return answer == QMessageBox::Discard;
}

void MainWindow::exportMixdown() { openExport(ExportDialog::Mixdown); }

void MainWindow::buildToolsBar() {
    addToolBarBreak();
    m_toolsBar = addToolBar(tr("Tools"));
    m_toolsBar->setObjectName("ToolsToolBar");
    m_toolsBar->setMovable(false);
    m_toolsBar->setIconSize(QSize(18, 18));
    m_toolsBar->setToolButtonStyle(Qt::ToolButtonIconOnly); // text where there is no icon
    m_viewMenu->addAction(m_toolsBar->toggleViewAction());

    // Waveform editor | Multitrack.
    m_modes = new QActionGroup(this);
    QAction *wave = m_toolsBar->addAction(tr("Waveform"));
    wave->setObjectName("ModeWaveform");
    wave->setToolTip(tr("Waveform editor: one file (Alt+1)"));
    wave->setShortcut(QKeySequence(Qt::ALT | Qt::Key_1));
    QAction *multi = m_toolsBar->addAction(tr("Multitrack"));
    multi->setObjectName("ModeMultitrack");
    multi->setToolTip(tr("Multitrack: tracks of clips, and the Mixer (Alt+2)"));
    multi->setShortcut(QKeySequence(Qt::ALT | Qt::Key_2));
    for (QAction *a : {wave, multi}) {
        a->setCheckable(true);
        m_modes->addAction(a);
    }
    wave->setChecked(true);
    for (QAction *a : {wave, multi})
        if (QWidget *b = m_toolsBar->widgetForAction(a)) {
            b->setObjectName("ModeButton");
            b->setFont(Chrome::tabFont(b->font()));
        }
    connect(wave, &QAction::triggered, m_session, [this] { m_session->setMultitrack(false); });
    connect(multi, &QAction::triggered, m_session, [this] { m_session->setMultitrack(true); });
    m_toolsBar->addSeparator();

    // The Multitrack's tools.
    m_mtTools = new QActionGroup(this);
    const struct {
        MultitrackView::Tool tool;
        const char *text, *tip;
        Qt::Key key;
        Chrome::Glyph glyph;
    } mtEntries[] = {
        {MultitrackView::Move, "Move", "Move (V): drag clips, their ends, fades and gain", Qt::Key_V, Chrome::Glyph::Move},
        {MultitrackView::Razor, "Razor", "Razor (R): click a clip to split it", Qt::Key_R, Chrome::Glyph::Razor},
        {MultitrackView::TimeSelect, "Time", "Time Selection (T)", Qt::Key_T, Chrome::Glyph::IBeam},
    };
    for (const auto &e : mtEntries) {
        QAction *a = m_toolsBar->addAction(Chrome::icon(e.glyph), tr(e.text));
        a->setObjectName(QStringLiteral("MtTool%1").arg(int(e.tool)));
        a->setToolTip(tr(e.tip));
        a->setShortcut(QKeySequence(e.key));
        a->setCheckable(true);
        a->setChecked(e.tool == MultitrackView::Move);
        m_mtTools->addAction(a);
        const MultitrackView::Tool t = e.tool;
        connect(a, &QAction::triggered, m_multi->lanes(), [this, t] { m_multi->lanes()->setTool(t); });
        m_multiOnly << a;
    }
    connect(m_multi->lanes(), &MultitrackView::toolChanged, this, [this](MultitrackView::Tool t) {
        if (QAction *a = m_mtTools->actions().value(int(t)))
            a->setChecked(true);
    });
    SpectralTools *tools = m_editor->tools();
    m_tools = new QActionGroup(this);
    m_tools->setExclusive(true);
    const struct {
        SpectralTools::Tool tool;
        const char *text;
        const char *tip;
        QKeySequence key;
        Chrome::Glyph glyph;
    } entries[] = {
        {SpectralTools::TimeSelect, "Time", "Time Selection (T)", QKeySequence(Qt::Key_T), Chrome::Glyph::IBeam},
        {SpectralTools::BoxSelect, "Box", "Box Select: drag a rectangle in the spectrum (Shift adds)", {},
         Chrome::Glyph::Box},
        {SpectralTools::LassoSelect, "Lasso", "Lasso Select: draw around a sound in the spectrum (Shift adds)", {},
         Chrome::Glyph::Lasso},
        {SpectralTools::BrushSelect, "Brush", "Brush Select: paint over a sound in the spectrum (Shift adds, Alt erases, the wheel sizes the brush)", {},
         Chrome::Glyph::Brush},
        {SpectralTools::SpotRepair, "Spot Repair", "Spot Repair: paint over a sound; it is repaired when you let go",
         {}, Chrome::Glyph::Spot},
    };
    for (const auto &e : entries) {
        QAction *a = m_toolsBar->addAction(Chrome::icon(e.glyph), tr(e.text));
        a->setObjectName(QStringLiteral("Tool%1").arg(int(e.tool)));
        a->setToolTip(tr(e.tip));
        a->setCheckable(true);
        if (!e.key.isEmpty())
            a->setShortcut(e.key);
        m_tools->addAction(a);
        m_waveOnly << a;
        const SpectralTools::Tool t = e.tool;
        // --- wave: the spectrum's tool lit beside the waveform's own (Time,
        // always on); a click on the lit one turns it off (upstream ui.rs
        // spectral_tools, 2.5.2).
        connect(a, &QAction::triggered, tools, [tools, t] { tools->pick(t); });
        // --- end wave
    }
    // --- wave: Time and the spectrum's tool both lit
    m_tools->setExclusive(false);
    auto syncTools = [this, tools] {
        for (QAction *a : m_tools->actions()) {
            const int t = a->objectName().mid(4).toInt();
            a->setChecked(t == SpectralTools::TimeSelect || t == int(tools->tool()));
        }
    };
    syncTools();
    connect(tools, &SpectralTools::toolChanged, this, [this, syncTools](SpectralTools::Tool t) {
        syncTools();
        // --- end wave
        m_brushAction->setVisible(t == SpectralTools::BrushSelect || t == SpectralTools::SpotRepair);
        m_spectralViewAction->setChecked(m_editor->isSpectralVisible());
    });
    // --- wave: a click on a lit button unchecks it before pick() runs
    for (QAction *a : m_tools->actions())
        connect(a, &QAction::triggered, this, syncTools);
    // --- end wave

    // Harmonic selection: copies of each shape at whole multiples of its
    // frequency, whichever are ticked.
    m_toolsBar->addSeparator();
    m_harmonics = new QToolButton(m_toolsBar);
    m_harmonics->setObjectName("Flat");
    {
        QFont f = m_harmonics->font();
        f.setPointSizeF(f.pointSizeF() * 0.8);
        m_harmonics->setFont(f);
    }
    m_harmonics->setPopupMode(QToolButton::InstantPopup);
    m_harmonics->setToolTip(tr("Harmonic selection: copies of each shape you draw with Box, Lasso or Brush Select, "
                               "the same size, moved to 2, 3, 4... times its frequency, to take a sound's overtones "
                               "with it. Tick the ones you want; changing them updates the selection there is"));
    auto *menu = new QMenu(m_harmonics);
    for (int k = 1; k <= 10; ++k) {
        const QString text = k == 1 ? tr("1  (the shape you draw)") : k == 2 ? tr("2  (an octave up)")
                                                                            : QString::number(k);
        QAction *a = menu->addAction(text);
        a->setCheckable(true);
        connect(a, &QAction::triggered, this, [this, k](bool on) {
            const quint64 bit = quint64(1) << k;
            const quint64 set = m_session->harmonics();
            m_session->setHarmonics(on ? set | bit : set & ~bit);
            updateHarmonicsButton();
        });
    }
    menu->addSeparator();
    const QPair<QString, quint64> presets[] = {{tr("All"), kHarmAll},
                                              {tr("Odd"), oddHarmonics()},
                                              {tr("Even"), evenHarmonics()},
                                              {tr("Off"), kHarmOff}};
    for (const auto &[name, set] : presets) {
        const quint64 s = set;
        menu->addAction(name, this, [this, s] {
            m_session->setHarmonics(s);
            updateHarmonicsButton();
        });
    }
    m_harmonics->setMenu(menu);
    m_waveOnly << m_toolsBar->addWidget(m_harmonics);
    updateHarmonicsButton();

    m_brush = new QSpinBox(m_toolsBar);
    m_brush->setRange(4, 120);
    m_brush->setSuffix(tr(" px"));
    m_brush->setToolTip(tr("Brush size"));
    m_brush->setValue(tools->brushPx());
    connect(m_brush, &QSpinBox::valueChanged, tools, &SpectralTools::setBrushPx);
    m_brushAction = m_toolsBar->addWidget(m_brush);
    m_brushAction->setVisible(false);
}

void MainWindow::updateHarmonicsButton() {
    const quint64 set = m_session->harmonics();
    m_harmonics->setText(harmonicsLabel(set));
    const QList<QAction *> acts = m_harmonics->menu()->actions();
    for (int k = 1; k <= 10 && k - 1 < acts.size(); ++k)
        acts[k - 1]->setChecked(set & (quint64(1) << k));
}

void MainWindow::buildDocks() {
    auto addDock = [this](const QString &title, const char *name, QWidget *w, Qt::DockWidgetArea area) {
        auto *dock = new QDockWidget(title, this);
        dock->setObjectName(QString::fromLatin1(name));
        w->setParent(dock);
        dock->setWidget(w);
        addDockWidget(area, dock);
        m_viewMenu->addAction(dock->toggleViewAction());
        return dock;
    };
    setCorner(Qt::TopLeftCorner, Qt::LeftDockWidgetArea);
    setCorner(Qt::BottomLeftCorner, Qt::LeftDockWidgetArea);
    setCorner(Qt::TopRightCorner, Qt::RightDockWidgetArea);
    setCorner(Qt::BottomRightCorner, Qt::RightDockWidgetArea); // Levels under the Editor only (upstream 2.5)
    m_viewMenu->addSeparator();

    // The Mixer and the Piano Roll: tabs beside the editor.
    m_mixer = new MixerPanel(m_project);
    m_pianoRoll = new PianoRoll(m_project);
    m_mixerTabAction = m_viewMenu->addAction(tr("Mixer"));
    m_pianoTabAction = m_viewMenu->addAction(tr("Piano Roll"));
    for (auto [a, page, obj] : {std::tuple{m_mixerTabAction, static_cast<QWidget *>(m_mixer), "ShowMixer"},
                                std::tuple{m_pianoTabAction, static_cast<QWidget *>(m_pianoRoll), "ShowPianoRoll"}}) {
        a->setObjectName(QString::fromLatin1(obj));
        a->setCheckable(true);
        page->setParent(m_center);
        page->hide();
        connect(a, &QAction::triggered, this, [this, page](bool on) { showCenterTab(page, on, on); });
    }
    // The tab font once the style sheet has had its say.
    QTimer::singleShot(0, m_center, [this] { m_center->tabBar()->setFont(Chrome::tabFont(font())); });
    showCenterTab(m_mixer, true);
    showCenterTab(m_pianoRoll, true);

    auto *files = new FilesPanel(m_session, m_project);
    connect(files, &FilesPanel::closeRequested, this, [this](int i) { closeDocument(i); });
    connect(files, &FilesPanel::sessionCloseRequested, this, [this](int i) { closeSession(i); });
    // --- sessions: the New Multitrack Session dialog (upstream files_panel.rs)
    connect(files, &FilesPanel::newSessionRequested, this, [this] { SessionFiles::of(this)->newSession(); });
    connect(files, &FilesPanel::newFileRequested, this, [this] { newFile(); });
    connect(files, &FilesPanel::openRequested, this, [this] { chooseFile(); });
    addDock(tr("Files"), "FilesDock", files, Qt::LeftDockWidgetArea);
    addDock(tr("Markers"), "MarkersDock", new MarkersPanel(m_session), Qt::LeftDockWidgetArea);
    m_rack = new RackPanel(m_session, m_project);
    addDock(tr("Effects"), "RackDock", m_rack, Qt::LeftDockWidgetArea);
    addDock(tr("Properties"), "FileInfoDock", new FileInfoPanel(m_session), Qt::LeftDockWidgetArea);
    // --- mixwin: the Inspector (upstream inspector.rs), in no workspace:
    // shown from the View menu as upstream's Window menu opens it.
    {
        auto *inspector = new Inspector(m_project);
        addDock(tr("Inspector"), "InspectorDock", inspector, Qt::RightDockWidgetArea)->hide();
        connect(inspector, &Inspector::rackRequested, this, [this](int kind) {
            m_rack->setTarget(kind);
            if (auto *dock = findChild<QDockWidget *>("RackDock")) {
                dock->show();
                dock->raise();
            }
        });
    }
    // --- end mixwin
    auto *history = new HistoryPanel(m_session);
    history->setActions(m_undoAction, m_redoAction);
    addDock(tr("History"), "HistoryDock", history, Qt::LeftDockWidgetArea);
    // --- media: the Video panel, at first behind History (upstream video.rs)
    addDock(tr("Video"), "VideoDock", new VideoPanel(m_session), Qt::LeftDockWidgetArea);
    // --- end media
    // The analysis panels.
    m_viewMenu->addSeparator();
    auto *range = new RangePanel(m_session, m_project);
    range->viewRange = [this] {
        TimeView *v = m_session->isMultitrack() ? m_multi->timeView() : m_editor->timeView();
        return std::pair{v->start(), v->start() + v->length()};
    };
    range->setView = [this](double a, double b) {
        TimeView *v = m_session->isMultitrack() ? m_multi->timeView() : m_editor->timeView();
        v->setRange(a, b - a);
    };
    addDock(tr("Phase"), "PhaseDock", new PhaseWheelPanel(m_session), Qt::RightDockWidgetArea);
    // --- media: the Visualizer, with the Phase Wheel (upstream visualizer.rs)
    addDock(tr("Visualizer"), "VisualizerDock", new VisualizerPanel(m_session), Qt::RightDockWidgetArea);
    // --- end media
    addDock(tr("Loudness"), "LoudnessDock", new LoudnessPanel(m_session), Qt::RightDockWidgetArea);
    addDock(tr("Spectrum"), "SpectrumDock", new SpectrumPanel(m_session), Qt::RightDockWidgetArea);
    addDock(tr("Statistics"), "StatisticsDock", new StatisticsPanel(m_session), Qt::RightDockWidgetArea);
    addDock(tr("Levels"), "LevelsDock", new LevelsPanel(m_session), Qt::BottomDockWidgetArea);
    addDock(tr("Range"), "RangeDock", range, Qt::RightDockWidgetArea);
    addDock(tr("3D Space"), "SpaceDock", new SpacePanel(m_project), Qt::RightDockWidgetArea);
    addDock(tr("AI Stems"), "StemsDock", new StemsPanel(m_session), Qt::RightDockWidgetArea);
    addDock(tr("Diagnostics"), "DiagnosticsDock", new DiagnosticsPanel(m_session), Qt::RightDockWidgetArea)->hide();
    connect(m_session, &Session::separationReady, this, [this] {
        // --- fx: upstream's question (app/src/separation.rs)
        const rust::String text = m_session->editor().sep_offer_text();
        QMessageBox box(QMessageBox::Question, tr("Add as new tracks?"),
                        QString::fromUtf8(text.data(), static_cast<qsizetype>(text.size())), QMessageBox::NoButton, this);
        QPushButton *add = box.addButton(tr("Add Tracks"), QMessageBox::AcceptRole);
        box.addButton(tr("Files Only"), QMessageBox::RejectRole);
        box.setDefaultButton(add);
        box.exec();
        const bool yes = box.clickedButton() == add;
        // --- end fx
        if (m_session->editor().sep_add_tracks(yes))
            m_project->notifyEdited();
    });
    Chrome::installDockChrome(this);
}

void MainWindow::showCenterTab(QWidget *page, bool show, bool raise) {
    const int at = m_center->indexOf(page);
    if (show && at < 0) {
        const QString title = page == m_mixer ? tr("Mixer") : tr("Piano Roll");
        const int i = m_center->addTab(page, title);
        // Mixer and Piano Roll tabs close; the editor's doesn't.
        QToolButton *close = Chrome::closeButton(m_center->tabBar());
        close->setToolTip(tr("Close %1").arg(title));
        connect(close, &QToolButton::clicked, this, [this, page] { showCenterTab(page, false); });
        m_center->tabBar()->setTabButton(i, QTabBar::RightSide, close);
    } else if (!show && at > 0) {
        m_center->removeTab(at);
        page->hide();
    }
    if (show && raise)
        m_center->setCurrentWidget(page);
    m_mixerTabAction->setChecked(m_center->indexOf(m_mixer) >= 0);
    m_pianoTabAction->setChecked(m_center->indexOf(m_pianoRoll) >= 0);
}

bool MainWindow::isCenterTabShown(QWidget *page) const { return m_center->indexOf(page) >= 0; }

void MainWindow::buildStatusBar() {
    const QFont mono = QFontDatabase::systemFont(QFontDatabase::FixedFont);
    m_selectionLabel = new QLabel(this);
    m_selectionLabel->setFont(mono);
    m_deviceLabel = new QLabel(this);
    m_progress = new QProgressBar(this);
    m_progress->setRange(0, 100);
    m_progress->setMaximumWidth(140);
    m_progress->setFormat(tr("Spectral edit %p%"));
    m_progress->hide();
    statusBar()->addPermanentWidget(m_progress);
    m_infoLabel = new QLabel(this);
    m_infoLabel->setObjectName("SessionInfo");
    statusBar()->addPermanentWidget(m_selectionLabel);
    // --- wave: dropped sound, just left of the file or session info (upstream dropouts.rs)
    statusBar()->addPermanentWidget(new DropoutsLabel(this));
    // --- end wave
    // --- step2-jobs: the background tasks, while any runs
    statusBar()->addPermanentWidget(new TasksButton(this));
    // --- end step2-jobs
    statusBar()->addPermanentWidget(m_infoLabel);
    statusBar()->addPermanentWidget(m_deviceLabel);
    for (auto sig : {&Session::loaded, &Session::currentChanged, &Session::audioChanged, &Session::documentsChanged})
        connect(m_session, sig, this, &MainWindow::updateInfoLabel);
    connect(m_project, &Project::changed, this, &MainWindow::updateInfoLabel);
    connect(m_project, &Project::loaded, this, &MainWindow::updateInfoLabel);
    // "Ready" when there is nothing else to say.
    connect(statusBar(), &QStatusBar::messageChanged, this, [this](const QString &text) {
        if (text.isEmpty())
            statusBar()->showMessage(tr("Ready"));
    });
    statusBar()->showMessage(tr("Ready"));
    updateDevice();
}

void MainWindow::buildTransportBar() {
    // Under the editor, as upstream's: the clock and its format, bars and
    // beats, tempo and metre; the transport; the zoom buttons.
    auto *bar = new QFrame(m_editorPage);
    bar->setObjectName("TransportBar");
    auto *h = new QHBoxLayout(bar);
    h->setContentsMargins(6, 5, 6, 5);
    h->setSpacing(4);
    const QFont mono = QFontDatabase::systemFont(QFontDatabase::FixedFont);

    m_timeLabel = new QLabel(bar);
    m_timeLabel->setObjectName("Clock");
    QFont big = mono;
    big.setPointSizeF(std::max(11.0, mono.pointSizeF() * 1.25));
    m_timeLabel->setFont(big);
    m_timeLabel->setMinimumWidth(110);
    m_timeLabel->setContextMenuPolicy(Qt::CustomContextMenu);
    auto formatMenu = [this](QWidget *from, const QPoint &pos) {
        QMenu menu(this);
        auto *group = new QActionGroup(&menu);
        for (int f = Prefs::MinSec; f <= Prefs::Timecode; ++f) {
            QAction *a = menu.addAction(Prefs::formatName(static_cast<Prefs::TimeFormat>(f)), this,
                                        [f] { Prefs::setTimeFormat(static_cast<Prefs::TimeFormat>(f)); });
            a->setCheckable(true);
            a->setChecked(f == Prefs::timeFormat());
            group->addAction(a);
        }
        menu.exec(from->mapToGlobal(pos));
    };
    connect(m_timeLabel, &QWidget::customContextMenuRequested, this,
            [this, formatMenu](const QPoint &pos) { formatMenu(m_timeLabel, pos); });
    connect(Prefs::instance(), &Prefs::changed, this, [this] {
        updateTime();
        updateSelectionLabel();
    });
    h->addWidget(m_timeLabel);

    m_formatButton = new QToolButton(bar);
    m_formatButton->setObjectName("TimeFormat");
    m_formatButton->setToolTip(tr("The clock's time format"));
    {
        QFont f = m_formatButton->font();
        f.setPointSizeF(f.pointSizeF() * 0.8);
        m_formatButton->setFont(f);
    }
    connect(m_formatButton, &QToolButton::clicked, this,
            [this, formatMenu] { formatMenu(m_formatButton, QPoint(0, m_formatButton->height())); });
    h->addWidget(m_formatButton);
    h->addSpacing(6);
    m_barsLabel = new QLabel(bar);
    m_barsLabel->setObjectName("Dim");
    m_barsLabel->setFont(mono);
    m_barsLabel->setToolTip(tr("Bars, beats and ticks"));
    h->addWidget(m_barsLabel);
    m_bpmLabel = new QLabel(bar);
    m_bpmLabel->setObjectName("Readout");
    m_bpmLabel->setToolTip(tr("The session's tempo (Multitrack > Tempo and Time Signature)"));
    h->addWidget(m_bpmLabel);
    m_meterLabel = new QLabel(bar);
    m_meterLabel->setObjectName("Dim");
    m_meterLabel->setToolTip(tr("Time signature"));
    h->addWidget(m_meterLabel);
    h->addStretch(1);

    auto button = [bar, h](QAction *a) {
        auto *b = new QToolButton(bar);
        b->setDefaultAction(a);
        b->setIconSize(QSize(14, 14));
        b->setToolButtonStyle(Qt::ToolButtonIconOnly);
        h->addWidget(b);
        return b;
    };
    for (QAction *a : {m_stopAction, m_playAction, m_pauseAction, m_toStartAction, m_rewindAction, m_forwardAction,
                       m_toEndAction, m_recordAction})
        button(a);
    auto *source = new QToolButton(bar);
    source->setObjectName("RecordSourceButton");
    source->setIcon(Chrome::icon(Chrome::Glyph::Down));
    source->setIconSize(QSize(12, 12));
    source->setToolTip(tr("Record source"));
    source->setMenu(m_recSourceMenu);
    source->setPopupMode(QToolButton::InstantPopup);
    source->setStyleSheet(QStringLiteral("QToolButton::menu-indicator { image: none; width: 0; }"));
    h->addWidget(source);
    button(m_loopAction);
    h->addStretch(1);

    // The zoom buttons, as upstream's (ui.rs ZoomGlyph): left to right,
    // taller and shorter tracks (Multitrack), amplitude in and out, time in
    // and out, Zoom Out Full, Zoom to Selection; each a drawn magnifier.
    auto zoomButton = [bar, h](Chrome::Glyph g, const QString &tip, const char *name) {
        auto *b = new QToolButton(bar);
        b->setObjectName(QLatin1String(name));
        b->setIcon(Chrome::icon(g));
        b->setIconSize(QSize(24, 16));
        b->setMinimumSize(28, 22);
        b->setToolButtonStyle(Qt::ToolButtonIconOnly);
        b->setToolTip(tip);
        h->addWidget(b);
        return b;
    };
    for (auto [g, factor, tip, name] :
         {std::tuple{Chrome::Glyph::ZoomTracksIn, 1.25, tr("Taller Tracks (Alt+=)"), "ZoomTracksIn"},
          std::tuple{Chrome::Glyph::ZoomTracksOut, 0.8, tr("Shorter Tracks (Alt+-)"), "ZoomTracksOut"}}) {
        QToolButton *b = zoomButton(g, tip, name);
        const double f = factor;
        connect(b, &QToolButton::clicked, m_multi, [this, f] { m_multi->scaleTrackHeights(f); });
        m_multiOnlyWidgets << b;
    }
    for (auto [g, a, tip, name] :
         {std::tuple{Chrome::Glyph::ZoomAmpIn, m_ampInAction, tr("Amplitude In (display only)"), "ZoomAmpIn"},
          std::tuple{Chrome::Glyph::ZoomAmpOut, m_ampOutAction, tr("Amplitude Out (display only)"), "ZoomAmpOut"},
          std::tuple{Chrome::Glyph::ZoomTimeIn, m_zoomInAction, tr("Zoom In (=)"), "ZoomTimeIn"},
          std::tuple{Chrome::Glyph::ZoomTimeOut, m_zoomOutAction, tr("Zoom Out (-)"), "ZoomTimeOut"},
          std::tuple{Chrome::Glyph::ZoomOutFull, m_zoomFullAction, tr("Zoom Out Full (|)"), "ZoomOutFull"},
          std::tuple{Chrome::Glyph::ZoomToSelection, m_zoomSelAction, tr("Zoom to Selection"), "ZoomToSelection"}}) {
        QToolButton *b = zoomButton(g, tip, name);
        QAction *act = a;
        connect(b, &QToolButton::clicked, act, &QAction::trigger);
        // Follows its command's enabled state (Zoom to Selection needs one).
        b->setEnabled(act->isEnabled());
        connect(act, &QAction::changed, b, [b, act] { b->setEnabled(act->isEnabled()); });
        if (act == m_ampInAction || act == m_ampOutAction)
            m_waveOnlyWidgets << b;
    }

    static_cast<QVBoxLayout *>(m_editorPage->layout())->addWidget(bar);
    updateTime();
}

QString MainWindow::formatShort(int format) {
    switch (format) {
    case Prefs::Seconds:
        return tr("SEC");
    case Prefs::BarsBeats:
        return tr("BARS");
    case Prefs::Samples:
        return tr("SMPL");
    case Prefs::Timecode:
        return tr("TC");
    default:
        return tr("M:S");
    }
}

NoiseDialog *MainWindow::noiseDialog() {
    if (!m_noise)
        m_noise = new NoiseDialog(m_session, this);
    return m_noise;
}

TonesDialog *MainWindow::tonesDialog() {
    if (!m_tones)
        m_tones = new TonesDialog(m_session, this);
    return m_tones;
}

// --- Files -------------------------------------------------------------------

bool MainWindow::openFile(const QString &path) {
    // Session files open as sessions.
    static const QStringList sessionExts = {"audfrm", "audpack", "altaudio", "altemplate", "sesx", "aup3", "otio",
                                            "audarc"}; // --- sessions: archives
    if (sessionExts.contains(QFileInfo(path).suffix().toLower()))
        return openSession(path);
    QString error;
    QApplication::setOverrideCursor(Pointers::cursor(Qt::WaitCursor)); // the theme's, if it has one
    statusBar()->showMessage(tr("Opening %1…").arg(QFileInfo(path).fileName()));
    QApplication::processEvents(QEventLoop::ExcludeUserInputEvents);
    const bool ok = m_session->load(path, &error);
    QApplication::restoreOverrideCursor();
    if (!ok) {
        statusBar()->clearMessage();
        QMessageBox::warning(this, tr("Could not open file"),
                             tr("%1 could not be opened.\n\n%2").arg(QFileInfo(path).fileName(), error));
        return false;
    }
    if (m_session->notice().isEmpty())
        statusBar()->showMessage(tr("Opened %1").arg(QFileInfo(path).fileName()), 4000);
    QSettings().setValue("files/lastDir", QFileInfo(path).absolutePath());
    return true;
}

void MainWindow::chooseFile() {
    const QString dir = QSettings().value("files/lastDir").toString();
    const QStringList paths = QFileDialog::getOpenFileNames(this, tr("Open Audio Files"), dir, tr(kOpenFilter));
    for (const QString &p : paths)
        openFileInBackground(p); // --- step2-open
}

// --- step2-open
void MainWindow::openFileInBackground(const QString &path) {
    static const QStringList sessionExts = {"audfrm", "audpack", "altaudio", "altemplate", "sesx", "aup3", "otio",
                                            "audarc"};
    if (sessionExts.contains(QFileInfo(path).suffix().toLower())) {
        openSession(path);
        return;
    }
    const QString name = QFileInfo(path).fileName();
    if (m_session->loadAsync(path) == 0) {
        // Open already: it came to the front.
        statusBar()->showMessage(tr("Opened %1").arg(name), 4000);
        QSettings().setValue("files/lastDir", QFileInfo(path).absolutePath());
        return;
    }
    statusBar()->showMessage(tr("Opening %1…").arg(name));
}
// --- end step2-open

void MainWindow::newFile() {
    // Upstream's New Audio File: a rate and a channel count.
    QDialog dlg(this);
    dlg.setWindowTitle(tr("New Audio File"));
    auto *form = new QFormLayout(&dlg);
    auto *rate = new QComboBox(&dlg);
    const int rates[] = {8000, 11025, 16000, 22050, 32000, 44100, 48000, 88200, 96000, 176400, 192000};
    QSettings settings;
    const int lastRate = settings.value("newFile/rate", m_session->hasDevice() ? 48000 : 48000).toInt();
    for (int r : rates) {
        rate->addItem(tr("%1 Hz").arg(r), r);
        if (r == lastRate)
            rate->setCurrentIndex(rate->count() - 1);
    }
    auto *channels = new QComboBox(&dlg);
    channels->addItem(tr("Mono"), 1);
    channels->addItem(tr("Stereo"), 2);
    channels->addItem(tr("5.1"), 6);
    channels->addItem(tr("7.1"), 8);
    channels->setCurrentIndex(std::max(0, channels->findData(settings.value("newFile/channels", 2).toInt())));
    form->addRow(tr("Sample rate:"), rate);
    form->addRow(tr("Channels:"), channels);
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dlg);
    connect(buttons, &QDialogButtonBox::accepted, &dlg, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, &dlg, &QDialog::reject);
    form->addRow(buttons);
    if (dlg.exec() != QDialog::Accepted)
        return;
    settings.setValue("newFile/rate", rate->currentData().toInt());
    settings.setValue("newFile/channels", channels->currentData().toInt());
    m_session->newDocument(rate->currentData().toInt(), channels->currentData().toInt());
}

bool MainWindow::save() {
    if (!m_session->isLoaded())
        return false;
    // Save writes without asking only once Save As has chosen the file
    // and format: the opened file's own format is not known exactly
    // (bit depth, encoder settings), so it is never overwritten blindly.
    const auto it = m_saveTargets.constFind(m_session->currentId());
    if (it == m_saveTargets.constEnd())
        return saveAs();
    if (Prefs::askBeforeSave()) {
        // Writing over the file it was opened from: asked first.
        const QFileInfo original(m_session->path());
        const bool over = !m_session->path().isEmpty() &&
                          QFileInfo(it->folder).absoluteFilePath() == original.absolutePath() &&
                          QFileInfo(it->name).completeBaseName() == original.completeBaseName();
        if (over && QMessageBox::question(this, tr("Save"), tr("Write over \"%1\"?").arg(original.fileName())) !=
                        QMessageBox::Yes)
            return false;
    }
    try {
        const QByteArray f = it->folder.toUtf8(), n = it->name.toUtf8();
        m_session->editor().export_start(0, 0, rust::Str(f.constData(), static_cast<size_t>(f.size())),
                                         rust::Str(n.constData(), static_cast<size_t>(n.size())), it->options);
    } catch (const rust::Error &e) {
        QMessageBox::warning(this, tr("Could not save"), QString::fromUtf8(e.what()));
        return false;
    }
    m_session->exportStarted();
    return true;
}

bool MainWindow::saveAs() { return openExport(ExportDialog::SaveAs); }

bool MainWindow::openExport(int purpose) {
    const bool session = purpose >= ExportDialog::Mixdown;
    if (session ? !m_project->hasSession() : !m_session->isLoaded())
        return false;
    if (m_session->isExporting()) {
        statusBar()->showMessage(tr("An export is still running."), 5000);
        return false;
    }
    QString name, folder;
    if (session) {
        name = m_project->name() + (purpose == ExportDialog::Mixdown ? tr(" Mixdown") : QString());
        folder = QFileInfo(m_project->path()).absolutePath();
        if (m_project->path().isEmpty())
            folder.clear();
    } else {
        name = QFileInfo(m_session->name()).completeBaseName();
        if (purpose == ExportDialog::SaveSelection)
            name += tr(" selection");
        if (!m_session->path().isEmpty())
            folder = QFileInfo(m_session->path()).absolutePath();
    }
    ExportDialog dlg(m_session, static_cast<ExportDialog::Purpose>(purpose), name, folder, this);
    if (dlg.exec() != QDialog::Accepted)
        return false;
    if (purpose == ExportDialog::SaveAs)
        m_saveTargets.insert(m_session->currentId(), {dlg.folder(), dlg.fileName(), dlg.options()});
    return true;
}

bool MainWindow::waitForExport() {
    QEventLoop loop;
    bool ok = true;
    auto conn = connect(m_session, &Session::exportProgress, &loop, [&loop](float p) {
        if (p < 0)
            loop.quit();
    });
    auto msg = connect(m_session, &Session::message, &loop, [&ok](const QString &t) {
        if (!t.startsWith(tr("Saved")) && !t.startsWith(tr("Exported")))
            ok = false;
    });
    if (m_session->isExporting())
        loop.exec();
    disconnect(conn);
    disconnect(msg);
    return ok;
}

bool MainWindow::maybeSave() {
    if (!m_session->isDirty())
        return true;
    const auto answer = QMessageBox::warning(this, tr("Unsaved changes"),
                                             tr("%1 has unsaved changes. Save them?").arg(m_session->name()),
                                             QMessageBox::Save | QMessageBox::Discard | QMessageBox::Cancel,
                                             QMessageBox::Save);
    if (answer == QMessageBox::Save) {
        // Saved in the background: wait for it before going on (closing).
        const qint64 id = m_session->currentId();
        if (!save())
            return false;
        waitForExport();
        for (int i = 0; i < m_session->documentCount(); ++i)
            if (m_session->documentId(i) == id)
                return !m_session->isDocumentDirty(i);
        return true;
    }
    return answer == QMessageBox::Discard;
}

bool MainWindow::closeDocument(int index) {
    if (index < 0 || index >= m_session->documentCount())
        return true;
    if (m_session->editor().doc_in_session(static_cast<uint32_t>(index)) &&
        QMessageBox::question(this, tr("Close file"),
                              tr("%1 plays in the session; its clips will be silent until it is open again. "
                                 "Close it?")
                                  .arg(m_session->documentName(index)),
                              QMessageBox::Close | QMessageBox::Cancel, QMessageBox::Cancel) != QMessageBox::Close)
        return false;
    if (m_session->isDocumentDirty(index)) {
        // Shown in front while asking, so it is clear which file it is.
        m_session->setCurrentIndex(index);
        if (!maybeSave())
            return false;
        index = m_session->currentIndex();
    }
    m_saveTargets.remove(m_session->documentId(index));
    m_session->closeDocument(index);
    return true;
}

void MainWindow::askInsertSilence() {
    if (!m_session->isLoaded())
        return;
    bool ok = false;
    const double secs = QInputDialog::getDouble(this, tr("Insert Silence"), tr("Length (seconds):"),
                                                QSettings().value("edit/silenceSecs", 1.0).toDouble(), 0.001,
                                                3600.0, 3, &ok);
    if (!ok)
        return;
    QSettings().setValue("edit/silenceSecs", secs);
    m_session->insertSilence(secs);
}

void MainWindow::escape() {
    if (m_session->isMultitrack()) {
        m_project->clearSelection();
        m_project->selectClip(-1);
        return;
    }
    // Esc clears the spectral selection first, then the time selection.
    if (m_session->hasSpecSelection())
        m_session->clearSpecSelection();
    else
        m_session->clearSelection();
}

// --- State shown -------------------------------------------------------------

void MainWindow::updateTitle() {
    // The editor's tab names what it shows, as upstream's ("Editor: No File").
    if (m_center)
        m_center->setTabText(0, m_session->isMultitrack()
                                    ? tr("Editor: %1").arg(m_project->name())
                                    : m_session->isLoaded() ? tr("Editor: %1").arg(m_session->name()) : tr("Editor: No File"));
    if (m_session->isMultitrack()) {
        setWindowTitle(tr("%1%2 — Multitrack — AudiForm2QT")
                           .arg(m_project->isDirty() ? QStringLiteral("• ") : QString(), m_project->name()));
        return;
    }
    if (!m_session->isLoaded()) {
        setWindowTitle(tr("AudiForm2QT"));
        return;
    }
    setWindowTitle(
        tr("%1%2 — AudiForm2QT").arg(m_session->isDirty() ? QStringLiteral("• ") : QString(), m_session->name()));
}

void MainWindow::updateTime() {
    if (!m_timeLabel)
        return;
    const bool mt = m_session->isMultitrack();
    const double t = m_session->isPlaying() ? m_session->position() : mt ? m_project->cursor() : m_session->cursor();
    const double len = mt ? m_project->duration() : m_session->duration();
    m_timeLabel->setText(Prefs::clock(m_session, t));
    m_timeLabel->setToolTip(tr("Position (length %1). Right-click for the time format.").arg(Prefs::clock(m_session, len)));
    if (m_barsLabel) {
        const rust::String bars = m_session->editor().format_bars(t);
        m_barsLabel->setText(QString::fromUtf8(bars.data(), static_cast<qsizetype>(bars.size())));
        const af2::TempoInfo tempo = m_session->editor().mt_tempo();
        m_bpmLabel->setText(tr("%1 BPM").arg(tempo.bpm, 0, 'f', 1));
        m_meterLabel->setText(QStringLiteral("%1/%2").arg(tempo.beats_per_bar).arg(tempo.beat_unit));
        m_formatButton->setText(formatShort(Prefs::timeFormat()));
    }
}

void MainWindow::updateSelectionLabel() {
    const bool mt = m_session->isMultitrack();
    if (mt ? !m_project->hasSelection() : !m_session->hasSelection()) {
        m_selectionLabel->clear();
        m_selectionLabel->hide();
        return;
    }
    const double a = mt ? m_project->selectionStart() : m_session->selectionStart();
    const double b = mt ? m_project->selectionEnd() : m_session->selectionEnd();
    m_selectionLabel->setText(tr("Sel %1–%2 (%3)")
                                  .arg(Prefs::clock(m_session, a), Prefs::clock(m_session, b), formatTime(b - a)));
    m_selectionLabel->show();
}

void MainWindow::updateInfoLabel() {
    // As upstream's status line: the session's rate, tracks and length, or
    // the file's rate, format, channels, length and size.
    if (!m_infoLabel)
        return;
    QStringList parts;
    if (m_session->isMultitrack()) {
        if (m_project->hasSession()) {
            parts << tr("%1 Hz session").arg(m_session->editor().mt_rate())
                  << tr("%n track(s)", nullptr, int(m_project->tracks().size())) << formatTime(m_project->duration());
        }
    } else if (m_session->isLoaded()) {
        const int ch = m_session->channels();
        parts << tr("%1 Hz").arg(m_session->rate()) << tr("32-bit float")
              << (ch == 1 ? tr("Mono") : ch == 2 ? tr("Stereo") : tr("%1 channels").arg(ch)) << formatTime(m_session->duration())
              << QLocale().formattedDataSize(qint64(m_session->duration() * m_session->rate()) * ch * 4, 1,
                                             QLocale::DataSizeTraditionalFormat);
    }
    m_infoLabel->setText(parts.join(QStringLiteral(" \u2022 ")));
    m_infoLabel->setVisible(!parts.isEmpty());
}

void MainWindow::updateDevice() {
    // Device errors can be a whole sentence: elided, with the full text
    // on hover, so they never crowd out status messages.
    constexpr int kMaxWidth = 280;
    const QString full = m_session->deviceDescription();
    m_deviceLabel->setText(m_deviceLabel->fontMetrics().elidedText(full, Qt::ElideRight, kMaxWidth));
    m_deviceLabel->setToolTip(full);
    if (!m_session->hasDevice())
        m_deviceLabel->setToolTip(full + tr("\n\nOn Linux with PipeWire, ALSA output needs the "
                                            "pipewire-alsa package."));
}

void MainWindow::updateActions() {
    if (m_session->isMultitrack()) {
        const bool clips = !m_project->selectedClips().isEmpty();
        m_undoAction->setEnabled(m_session->canUndo());
        m_undoAction->setText(m_session->canUndo() ? tr("&Undo %1").arg(tr(m_session->undoLabel().toUtf8().constData())) : tr("&Undo")); // --- p2-trans: the label translated, as upstream's
        m_redoAction->setEnabled(m_session->canRedo());
        m_redoAction->setText(m_session->canRedo() ? tr("&Redo %1").arg(tr(m_session->redoLabel().toUtf8().constData())) : tr("&Redo")); // --- p2-trans: the label translated, as upstream's
        for (QAction *a : {m_cutAction, m_copyAction, m_deleteAction})
            a->setEnabled(clips);
        m_pasteAction->setEnabled(m_project->hasClipboard());
        m_zoomSelAction->setEnabled(m_project->hasSelection());
        m_addMarkerAction->setEnabled(true);
        for (QAction *a : {m_saveAction, m_saveAsAction, m_closeAction})
            a->setEnabled(m_session->isLoaded());
        updateSelectionLabel();
        return;
    }
    const bool loaded = m_session->isLoaded();
    const bool sel = m_session->hasSelection();
    for (QAction *a : {m_saveAction, m_saveAsAction, m_closeAction, m_insertSilenceAction, m_addMarkerAction})
        a->setEnabled(loaded);
    m_saveSelectionAction->setEnabled(sel);
    m_undoAction->setEnabled(m_session->canUndo());
    m_undoAction->setText(m_session->canUndo() ? tr("&Undo %1").arg(tr(m_session->undoLabel().toUtf8().constData())) : tr("&Undo")); // --- p2-trans: the label translated, as upstream's
    m_redoAction->setEnabled(m_session->canRedo());
    m_redoAction->setText(m_session->canRedo() ? tr("&Redo %1").arg(tr(m_session->redoLabel().toUtf8().constData())) : tr("&Redo")); // --- p2-trans: the label translated, as upstream's
    for (QAction *a : {m_cutAction, m_copyAction, m_deleteAction, m_cropAction, m_silenceAction, m_zoomSelAction})
        a->setEnabled(sel);
    m_pasteAction->setEnabled(loaded && m_session->hasClipboard());
    // --- wave: Delete removes a spectral selection's area (upstream delete_key)
    if (m_session->hasSpecSelection())
        m_deleteAction->setEnabled(true);
    // --- end wave
    const bool spec = m_session->hasSpecSelection() && !m_session->isSpecBusy();
    for (QAction *a : std::as_const(m_specActions))
        a->setEnabled(spec);
}

void MainWindow::showAbout() {
    QMessageBox box(this);
    box.setWindowTitle(tr("About AudiForm2QT"));
    box.setIconPixmap(Brand::mark(96, palette().color(QPalette::Highlight), palette().color(QPalette::LinkVisited), devicePixelRatioF()));
    box.setTextFormat(Qt::RichText);
    box.setText(
        tr("<h3>AudiForm2QT %1</h3>"
           "<p>A Qt frontend for the AudiForm 2 audio editor's engine.</p>"
           "<p>Built on the AudiForm 2 core crates, © The AudiForm 2 contributors. "
           "<a href=\"https://github.com/AudiFormer/AudiForm2\">github.com/AudiFormer/AudiForm2</a></p>"
           "<p>This program is free software under the GNU General Public License, "
           "version 3 or later.</p>")
            .arg(QStringLiteral(AF2QT_VERSION)));
    box.exec();
}

// --- Window events -------------------------------------------------------------

void MainWindow::dragEnterEvent(QDragEnterEvent *e) {
    if (e->mimeData()->hasUrls())
        e->acceptProposedAction();
}

void MainWindow::dropEvent(QDropEvent *e) {
    for (const QUrl &url : e->mimeData()->urls())
        if (url.isLocalFile())
            openFileInBackground(url.toLocalFile()); // --- step2-open
}

void MainWindow::closeEvent(QCloseEvent *e) {
    // Every edited session, then every edited file, is offered a save.
    for (int i = 0; i < m_project->sessionCount(); ++i) {
        if (!m_project->isSessionDirty(i))
            continue;
        m_project->switchSession(i);
        if (!maybeSaveSession()) {
            e->ignore();
            return;
        }
    }
    // Every edited file is offered a save; Cancel keeps the window open.
    for (int i = 0; i < m_session->documentCount(); ++i) {
        if (!m_session->isDocumentDirty(i))
            continue;
        m_session->setCurrentIndex(i);
        if (!maybeSave()) {
            e->ignore();
            return;
        }
    }
    // --- step2-jobs: tasks still running are waited for or cancelled
    if (!settleTasks()) {
        e->ignore();
        return;
    }
    // --- end step2-jobs
    m_session->stop();
    m_session->editor().autosave_clean_exit(); // quitting cleanly: no recovery copies
    QSettings settings;
    settings.setValue("window/geometry", saveGeometry());
    settings.setValue("window/state", saveState(kLayoutVersion));
    // --- step2-jobs: what is left is cancelled; a few seconds for it to stop
    af2::jobs_shutdown(5000);
    // --- end step2-jobs
    QMainWindow::closeEvent(e);
}

// --- step2-jobs: quitting with tasks still running
bool MainWindow::settleTasks() {
    for (;;) {
        const rust::Vec<af2::JobInfo> jobs = af2::jobs_list();
        if (jobs.empty())
            return true;
        QStringList labels;
        int must = 0;
        for (const af2::JobInfo &j : jobs) {
            labels << QString::fromUtf8(j.label.data(), static_cast<qsizetype>(j.label.size()));
            must += j.must_finish ? 1 : 0;
        }
        const int n = static_cast<int>(jobs.size());
        const QString list = labels.join(QStringLiteral(", "));
        QMessageBox box(QMessageBox::Question, tr("Quit"),
                        n == 1 ? tr("1 task is still running: %1").arg(list)
                               : tr("%1 tasks are still running: %2").arg(n).arg(list),
                        QMessageBox::NoButton, this);
        box.setObjectName("QuitTasksBox");
        if (must > 0)
            box.setInformativeText(
                n == 1      ? tr("It must finish (stopping it would lose work), so quitting waits for it either way.")
                : must == 1 ? tr("One of them must finish (stopping it would lose work), so quitting waits for it "
                                 "either way.")
                            : tr("%1 of them must finish (stopping them would lose work), so quitting waits for "
                                 "them either way.")
                                  .arg(must));
        QPushButton *wait = box.addButton(tr("Wait for Them"), QMessageBox::AcceptRole);
        wait->setObjectName("QuitTasksWait");
        QPushButton *cancel = box.addButton(tr("Cancel Them and Quit"), QMessageBox::DestructiveRole);
        cancel->setObjectName("QuitTasksCancel");
        QPushButton *stay = box.addButton(tr("Don't Quit"), QMessageBox::RejectRole);
        stay->setObjectName("QuitTasksStay");
        box.setDefaultButton(wait);
        box.setEscapeButton(stay);
        box.exec();
        if (box.clickedButton() == cancel) {
            for (const af2::JobInfo &j : af2::jobs_list())
                if (!j.must_finish)
                    af2::job_cancel(j.id);
            // Those that must finish are waited for; the rest stop as the
            // window closes (jobs_shutdown).
            if (waitForTasks(true))
                return true;
            continue;
        }
        if (box.clickedButton() != wait)
            return false;
        if (waitForTasks(false))
            return true;
        // The wait was cancelled: ask again.
    }
}

bool MainWindow::waitForTasks(bool mustOnly) {
    auto left = [mustOnly] {
        const rust::Vec<af2::JobInfo> jobs = af2::jobs_list();
        std::vector<af2::JobInfo> out;
        for (const af2::JobInfo &j : jobs)
            if (!mustOnly || j.must_finish)
                out.push_back(j);
        return out;
    };
    if (left().empty())
        return true;
    QProgressDialog dlg(tr("Waiting for the tasks to finish…"), tr("Cancel"), 0, 1000, this);
    dlg.setObjectName("QuitTasksProgress");
    dlg.setWindowTitle(tr("Quit"));
    dlg.setWindowModality(Qt::WindowModal);
    dlg.setAutoClose(false);
    dlg.setAutoReset(false);
    dlg.setMinimumDuration(0);
    dlg.setValue(0);
    QEventLoop loop;
    QTimer tick;
    tick.setInterval(250);
    bool done = false;
    auto look = [&] {
        if (dlg.wasCanceled()) {
            loop.quit();
            return;
        }
        const std::vector<af2::JobInfo> jobs = left();
        if (jobs.empty()) {
            done = true;
            loop.quit();
            return;
        }
        QStringList labels;
        double sum = 0;
        int known = 0;
        for (const af2::JobInfo &j : jobs) {
            labels << QString::fromUtf8(j.label.data(), static_cast<qsizetype>(j.label.size()));
            if (j.fraction >= 0) {
                sum += std::min(1.0, double(j.fraction));
                ++known;
            }
        }
        dlg.setLabelText(tr("Waiting for the tasks to finish…") + QLatin1Char('\n') + labels.join(QLatin1Char('\n')));
        if (known) {
            dlg.setRange(0, 1000);
            dlg.setValue(static_cast<int>(sum / known * 1000));
        } else {
            dlg.setRange(0, 0); // busy
        }
    };
    connect(&tick, &QTimer::timeout, &loop, look);
    connect(&dlg, &QProgressDialog::canceled, &loop, &QEventLoop::quit);
    look();
    if (!done) {
        tick.start();
        loop.exec();
    }
    return done;
}
// --- end step2-jobs

void MainWindow::editTempo() {
    // The tempo map: the start's tempo and meter, then changes at later
    // bars (each immediate, or gliding in from an earlier bar). Every edit
    // is its own undo step.
    QDialog dlg(this);
    dlg.setWindowTitle(tr("Tempo and Time Signature"));
    dlg.setObjectName("TempoDialog");
    auto *table = new QTableWidget(0, 5, &dlg);
    table->setObjectName("TempoTable");
    table->setHorizontalHeaderLabels({tr("Bar"), tr("Tempo (BPM)"), tr("Beats"), tr("Note"), tr("Glide from bar")});
    table->verticalHeader()->hide();
    table->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
    af2::Editor &ed = m_session->editor();
    std::function<void()> fill;
    auto edited = [this, &fill] {
        m_project->notifyEdited();
        QTimer::singleShot(0, fill ? fill : [] {});
    };
    fill = [&] {
        table->setRowCount(0);
        const af2::TempoInfo start = ed.mt_tempo();
        const rust::Vec<af2::TempoChangeInfo> changes = ed.mt_tempo_changes();
        const int rows = 1 + static_cast<int>(changes.size());
        table->setRowCount(rows);
        for (int r = 0; r < rows; ++r) {
            const bool first = r == 0;
            const int ci = r - 1;
            const double bpm = first ? start.bpm : changes[ci].bpm;
            const uint32_t top = first ? start.beats_per_bar : changes[ci].beats_per_bar;
            const uint32_t unit = first ? start.beat_unit : changes[ci].beat_unit;
            if (first) {
                auto *it = new QTableWidgetItem(tr("Start"));
                it->setFlags(Qt::ItemIsEnabled);
                table->setItem(r, 0, it);
            } else {
                auto *bar = new QSpinBox(table);
                bar->setRange(1, 9999);
                bar->setValue(static_cast<int>(changes[ci].bar) + 1);
                bar->setKeyboardTracking(false);
                connect(bar, &QSpinBox::valueChanged, &dlg, [&, ci, edited](int b) {
                    if (ed.mt_tempo_move_change(static_cast<uint32_t>(ci), static_cast<uint32_t>(b - 1)))
                        edited();
                });
                table->setCellWidget(r, 0, bar);
            }
            auto *tempo = new QDoubleSpinBox(table);
            tempo->setRange(20, 400);
            tempo->setDecimals(2);
            tempo->setValue(bpm);
            tempo->setKeyboardTracking(false);
            auto *beats = new QSpinBox(table);
            beats->setRange(1, 32);
            beats->setValue(static_cast<int>(top));
            beats->setKeyboardTracking(false);
            auto *note = new QComboBox(table);
            for (int u : {2, 4, 8, 16})
                note->addItem(QString::number(u), u);
            note->setCurrentIndex(std::max(0, note->findData(static_cast<int>(unit))));
            auto set = [&, ci, first, tempo, beats, note, edited] {
                if (ed.mt_tempo_set_change(first ? -1 : ci, tempo->value(), static_cast<uint32_t>(beats->value()),
                                           static_cast<uint32_t>(note->currentData().toInt())))
                    edited();
            };
            connect(tempo, &QDoubleSpinBox::valueChanged, &dlg, set);
            connect(beats, &QSpinBox::valueChanged, &dlg, set);
            connect(note, &QComboBox::currentIndexChanged, &dlg, set);
            table->setCellWidget(r, 1, tempo);
            table->setCellWidget(r, 2, beats);
            table->setCellWidget(r, 3, note);
            if (!first) {
                auto *glide = new QSpinBox(table);
                glide->setRange(0, 9999);
                glide->setSpecialValueText(tr("Immediate"));
                glide->setValue(changes[ci].ramp_from < 0 ? 0 : static_cast<int>(changes[ci].ramp_from) + 1);
                glide->setKeyboardTracking(false);
                connect(glide, &QSpinBox::valueChanged, &dlg, [&, ci, edited](int b) {
                    if (ed.mt_tempo_set_ramp(static_cast<uint32_t>(ci), b == 0 ? -1 : b - 1))
                        edited();
                });
                table->setCellWidget(r, 4, glide);
            }
        }
    };
    fill();
    auto *add = new QPushButton(tr("Add Change"), &dlg);
    add->setObjectName("TempoAdd");
    auto *remove = new QPushButton(tr("Remove Change"), &dlg);
    connect(add, &QPushButton::clicked, &dlg, [&, edited] {
        const rust::Vec<af2::TempoChangeInfo> c = ed.mt_tempo_changes();
        const uint32_t bar = c.empty() ? 8 : c[c.size() - 1].bar + 8;
        if (ed.mt_tempo_add_change(bar) >= 0)
            edited();
    });
    connect(remove, &QPushButton::clicked, &dlg, [&, edited] {
        const int r = table->currentRow();
        if (r >= 1 && ed.mt_tempo_remove_change(static_cast<uint32_t>(r - 1)))
            edited();
    });
    auto *metro = new QCheckBox(tr("Metronome"), &dlg);
    metro->setChecked(ed.mt_tempo().metronome);
    connect(metro, &QCheckBox::toggled, &dlg, [&, edited](bool on) {
        if (ed.mt_set_metronome(on))
            edited();
    });
    auto *row = new QHBoxLayout;
    row->addWidget(add);
    row->addWidget(remove);
    row->addStretch();
    row->addWidget(metro);
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Close, &dlg);
    connect(buttons, &QDialogButtonBox::rejected, &dlg, &QDialog::accept);
    auto *v = new QVBoxLayout(&dlg);
    v->addWidget(new QLabel(tr("Changes take over at the start of their bar; a glide eases in from an earlier bar."), &dlg));
    v->addWidget(table);
    v->addLayout(row);
    v->addWidget(buttons);
    dlg.resize(560, 300);
    m_tempoDialog = &dlg;
    dlg.exec();
    m_tempoDialog = nullptr;
    fill = nullptr;
}

void MainWindow::openPreferences(const QString &page) {
    PreferencesDialog dlg(m_session, this);
    if (!page.isEmpty())
        dlg.showPage(page);
    dlg.exec();
}

void MainWindow::offerRecovery() {
    const rust::Vec<af2::RecoverInfo> found = m_session->editor().autosave_recoverable();
    for (const af2::RecoverInfo &r : found) {
        const QString name = QString::fromUtf8(r.name.data(), static_cast<qsizetype>(r.name.size()));
        const QString file = QString::fromUtf8(r.file.data(), static_cast<qsizetype>(r.file.size()));
        const QDateTime when = QDateTime::fromSecsSinceEpoch(r.saved);
        QMessageBox box(QMessageBox::Question, tr("Recover Session"),
                        tr("AudiForm2QT didn't quit cleanly last time. A recovery copy of \"%1\" from %2 has unsaved "
                           "changes.").arg(name, QLocale().toString(when, QLocale::ShortFormat)),
                        QMessageBox::NoButton, this);
        QPushButton *recover = box.addButton(tr("Recover"), QMessageBox::AcceptRole);
        QPushButton *discard = box.addButton(tr("Discard"), QMessageBox::DestructiveRole);
        box.addButton(tr("Later"), QMessageBox::RejectRole);
        box.exec();
        const QByteArray f = file.toUtf8();
        const rust::Str fs(f.constData(), static_cast<size_t>(f.size()));
        if (box.clickedButton() == recover) {
            try {
                m_session->editor().autosave_recover(fs);
                m_session->multitrackOpened();
            } catch (const rust::Error &e) {
                QMessageBox::warning(this, tr("Recover Session"), QString::fromUtf8(e.what()));
            }
        } else if (box.clickedButton() == discard) {
            m_session->editor().autosave_discard(fs);
        }
    }
}

void MainWindow::reduceNoiseWithPrint() {
    const rust::String info = m_session->editor().noise_print_info();
    const QString print = QString::fromUtf8(info.data(), static_cast<qsizetype>(info.size()));
    QDialog dlg(this);
    dlg.setWindowTitle(tr("Reduce Noise with Print"));
    auto *form = new QFormLayout(&dlg);
    form->addRow(new QLabel(print.isEmpty() ? tr("No print yet: select only background noise and use Effects > Capture Noise Print.")
                                            : tr("Print: %1").arg(print),
                            &dlg));
    auto *red = new QDoubleSpinBox(&dlg);
    red->setRange(0, 40);
    red->setValue(18);
    red->setSuffix(tr(" dB"));
    auto *sens = new QDoubleSpinBox(&dlg);
    sens->setRange(1, 4);
    sens->setSingleStep(0.1);
    sens->setValue(1.5);
    sens->setToolTip(tr("Higher treats more of the sound as noise"));
    form->addRow(tr("Reduce by:"), red);
    form->addRow(tr("Sensitivity:"), sens);
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dlg);
    buttons->button(QDialogButtonBox::Ok)->setText(tr("Apply"));
    buttons->button(QDialogButtonBox::Ok)->setEnabled(!print.isEmpty());
    connect(buttons, &QDialogButtonBox::accepted, &dlg, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, &dlg, &QDialog::reject);
    form->addRow(buttons);
    if (dlg.exec() != QDialog::Accepted)
        return;
    try {
        m_session->editor().noise_reduce(static_cast<float>(red->value()), static_cast<float>(sens->value()));
        m_session->refreshAll();
    } catch (const rust::Error &e) {
        QMessageBox::warning(this, tr("Reduce Noise with Print"), QString::fromUtf8(e.what()));
    }
}

void MainWindow::exportChapters() {
    // Chapters (or ad slots) from the markers in front, in a format players read.
    QStringList kinds = {tr("Chapters"), tr("Ad slots")};
    bool ok = false;
    const QString kind = QInputDialog::getItem(this, tr("Export Chapters"), tr("Export:"), kinds, 0, false, &ok);
    if (!ok)
        return;
    const bool ads = kind == kinds[1];
    const QStringList filters = {tr("Timestamp list (*.txt)"), tr("Spreadsheet (*.csv)"), tr("Podcast chapters (*.json)")};
    QString filter;
    const QString base = m_session->isMultitrack() ? m_project->name() : QFileInfo(m_session->path()).completeBaseName();
    QString path = QFileDialog::getSaveFileName(this, tr("Export Chapters"), base + (ads ? tr(" ads") : tr(" chapters")) + ".txt",
                                                filters.join(";;"), &filter);
    if (path.isEmpty())
        return;
    const int format = std::max(0, static_cast<int>(filters.indexOf(filter)));
    const char *ext[] = {".txt", ".csv", ".json"};
    if (!path.endsWith(QLatin1String(ext[format]), Qt::CaseInsensitive))
        path += QLatin1String(ext[format]);
    const af2::ChapterExport out = m_session->editor().chapters_export(ads, static_cast<uint8_t>(format));
    QStringList warn;
    for (const rust::String &w : out.warnings)
        warn << QString::fromUtf8(w.data(), static_cast<qsizetype>(w.size()));
    if (out.count == 0) {
        QMessageBox::information(this, tr("Export Chapters"),
                                 ads ? tr("There are no ad slot markers.") : warn.value(0, tr("There are no chapter markers.")));
        return;
    }
    QFile f(path);
    if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        QMessageBox::warning(this, tr("Export Chapters"), tr("Could not write %1.").arg(path));
        return;
    }
    f.write(QString::fromUtf8(out.text.data(), static_cast<qsizetype>(out.text.size())).toUtf8());
    statusBar()->showMessage(tr("%n marker(s) exported.", nullptr, static_cast<int>(out.count)), 6000);
    if (!warn.isEmpty())
        QMessageBox::information(this, tr("Export Chapters"), tr("Exported, but players may object:\n• %1").arg(warn.join("\n• ")));
}

void MainWindow::offerAf1() { PreferencesDialog::offerAf1Once(this, m_session); }

void MainWindow::exportBed() {
    // The speaker bed in the session's layout or another, or headphones.
    QStringList targets = {tr("The session's layout"), tr("Headphones (binaural, two channels)")};
    for (const rust::String &l : af2::space_layouts())
        targets << tr("%1 speaker bed").arg(QString::fromUtf8(l.data(), static_cast<qsizetype>(l.size())));
    QDialog dlg(this);
    dlg.setWindowTitle(tr("Export 3D Mix"));
    auto *what = new QComboBox(&dlg);
    what->addItems(targets);
    auto *film = new QCheckBox(tr("7.x beds in film order (sides before rears, no speaker mask)"), &dlg);
    auto *form = new QFormLayout(&dlg);
    form->addRow(tr("Write:"), what);
    form->addRow(film);
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dlg);
    connect(buttons, &QDialogButtonBox::accepted, &dlg, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, &dlg, &QDialog::reject);
    form->addRow(buttons);
    if (dlg.exec() != QDialog::Accepted)
        return;
    QString path = QFileDialog::getSaveFileName(this, tr("Export 3D Mix"), m_project->name() + ".wav",
                                                tr("WAV (*.wav);;FLAC (*.flac)"));
    if (path.isEmpty())
        return;
    if (!path.endsWith(".wav", Qt::CaseInsensitive) && !path.endsWith(".flac", Qt::CaseInsensitive))
        path += ".wav";
    const QByteArray b = path.toUtf8();
    try {
        const rust::String r = m_session->editor().mt_export_bed(rust::Str(b.constData(), static_cast<size_t>(b.size())),
                                                                 static_cast<uint32_t>(what->currentIndex()), film->isChecked());
        statusBar()->showMessage(tr("Exported %1.").arg(QString::fromUtf8(r.data(), static_cast<qsizetype>(r.size()))), 8000);
    } catch (const rust::Error &e) {
        QMessageBox::warning(this, tr("Export 3D Mix"), QString::fromUtf8(e.what()));
    }
}
