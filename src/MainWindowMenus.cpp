// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.
// The menu bar, laid out as AudiForm 2's app/src/ui.rs menus() (2.5.2):
// File, Edit, Multitrack (lane_menu.rs multitrack_menu_top, ui.rs
// playback_menu_items), Effects (ui.rs effects_menu, fx_menu.rs
// effect_list), Favorites (favorites.rs menu), View (with mixing.rs
// view_items), Window (Tab::ALL and Reset Layout), Help. Every menu shows
// in both editors, its items greyed out where upstream greys them.
// © The Audiform2 contributors, GPL-3.0-or-later.
#include "MainWindow.h"

#include <QAction>
#include <QActionGroup>
#include <QApplication>
#include <QComboBox>
#include <QDateTime>
#include <QStandardPaths>
#include <QDesktopServices>
#include <QDir>
#include <QDockWidget>
#include <QFileDialog>
#include <QFileInfo>
#include <QInputDialog>
#include <QLineEdit>
#include <QListWidget>
#include <QMenu>
#include <QMenuBar>
#include <QMessageBox>
#include <QSettings>
#include <QStatusBar>
#include <QTabWidget>
#include <QToolBar>
#include <QUrl>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QSlider>
#include <QTimer>
#include <QToolButton>
#include <QVBoxLayout>
#include <QWidgetAction>

#include "Prefs.h"
#include "Project.h"
#include "Session.h"
#include "Theme.h"
#include "chrome/ChromeFx.h"
#include "chrome/LiveTheme.h"
#include "chrome/Pointers.h"
#include "dialogs/ClipPropertiesDialog.h"
#include "dialogs/EffectDialog.h"
#include "dialogs/ExportDialog.h"
#include "dialogs/GenerateDialog.h"
#include "dialogs/SessionPropertiesDialog.h"
#include "dialogs/SpatializeDialog.h"
#include "dialogs/SpokenWordDialog.h"
#include "fx/EffectMenu.h"
#include "multitrack/MixerPanel.h"
#include "multitrack/MultitrackEditor.h"
#include "multitrack/PianoRoll.h"
#include "multitrack/MultitrackView.h"
#include "sessions/SessionFiles.h"
#include "views/LevelHud.h"
#include "views/SpectralTools.h"
#include "views/TimeView.h"
#include "views/WaveformEditor.h"
#include "views/WaveformView.h"
#include "widgets/Chrome.h"
#include "widgets/DiagnosticsPanel.h"
#include "widgets/FilesPanel.h"
#include "widgets/RackPanel.h"

namespace {
QString qs(const rust::String &s) { return QString::fromUtf8(s.data(), static_cast<qsizetype>(s.size())); }
rust::Str rs(const QByteArray &b) { return rust::Str(b.constData(), static_cast<size_t>(b.size())); }

// A menu item; `cmd` is upstream's keymap command it is (Keyboard Shortcuts).
QAction *item(QMenu *menu, const QString &text, const QKeySequence &key, QObject *ctx, std::function<void()> slot,
              const char *cmd = nullptr) {
    QAction *a = menu->addAction(text);
    if (!key.isEmpty())
        a->setShortcut(key);
    if (cmd) {
        a->setProperty("af2Cmd", QString::fromLatin1(cmd));
        a->setObjectName(QString::fromLatin1(cmd));
    }
    QObject::connect(a, &QAction::triggered, ctx, std::move(slot));
    return a;
}

// An item upstream shows but this program does not have yet.
QAction *notYet(QMenu *menu, const QString &text, const QKeySequence &key = {}) {
    QAction *a = menu->addAction(text);
    if (!key.isEmpty())
        a->setShortcut(key);
    a->setEnabled(false);
    a->setToolTip(QObject::tr("Not in this version yet"));
    return a;
}

// Upstream's lane_menu.rs soon(): an item it has greyed out itself.
QAction *soon(QMenu *menu, const QString &text) {
    QAction *a = menu->addAction(text);
    a->setEnabled(false);
    a->setToolTip(QObject::tr("Coming soon"));
    return a;
}

// Upstream's spectral edits: (menu and undo name, action).
const QPair<const char *, int> kSpecEdits[] = {
    {"Reduce Selected Area 12 dB", 0},
    {"Reduce Selected Area 24 dB", 1},
    {"Remove Selected Area", 2},
    {"Repair", 3},
};

constexpr double kNudgeSecs = 5.0; // Rewind and Fast Forward

const char *kAutoHealNote = QT_TRANSLATE_NOOP("MainWindow", "Auto Heal is coming: there is no healing effect yet");
const char *kNoDoc = QT_TRANSLATE_NOOP("MainWindow", "Open a file in the Waveform editor first");

// File > Open's filter: audio and sessions, as upstream's open_dialog.
const char *kOpenAllFilter =
    "Audio and sessions (*.wav *.wave *.flac *.mp3 *.ogg *.oga *.opus *.mogg *.m4a *.mp4 *.aac *.aif *.aiff *.caf "
    "*.mkv *.webm *.dts *.audfrm *.audpack *.audarc *.af2 *.sesx *.altaudio *.altemplate *.aup3 *.otio);;"
    "Audio (*.wav *.wave *.flac *.mp3 *.ogg *.oga *.opus *.mogg *.m4a *.mp4 *.aac *.aif *.aiff *.caf *.mkv *.webm "
    "*.dts);;Sessions (*.audfrm *.audpack *.audarc *.af2 *.sesx *.altaudio *.altemplate *.aup3 *.otio);;All files (*)";
const char *kAudioFilter = "Audio (*.wav *.wave *.flac *.mp3 *.ogg *.oga *.opus *.mogg *.m4a *.mp4 *.aac *.aif "
                           "*.aiff *.caf *.mkv *.webm *.dts)";

// Upstream's Tab::ALL, as the Window menu lists them: (title, dock or
// what else opens it).
const char *const kWindowTabs[][2] = {
    {QT_TRANSLATE_NOOP("MainWindow", "Properties"), "FileInfoDock"},
    {QT_TRANSLATE_NOOP("MainWindow", "Visualizer"), "VisualizerDock"},
    {QT_TRANSLATE_NOOP("MainWindow", "Inspector"), "InspectorDock"},
    {QT_TRANSLATE_NOOP("MainWindow", "3D Space"), "SpaceDock"},
    {QT_TRANSLATE_NOOP("MainWindow", "Piano Roll"), ":piano"},
    {QT_TRANSLATE_NOOP("MainWindow", "Editor"), ":editor"},
    {QT_TRANSLATE_NOOP("MainWindow", "Mixer"), ":mixer"},
    {QT_TRANSLATE_NOOP("MainWindow", "Files"), "FilesDock"},
    {QT_TRANSLATE_NOOP("MainWindow", "Markers"), "MarkersDock"},
    {QT_TRANSLATE_NOOP("MainWindow", "Effects"), "RackDock"},
    {QT_TRANSLATE_NOOP("MainWindow", "AI Stems"), "StemsDock"},
    {QT_TRANSLATE_NOOP("MainWindow", "History"), "HistoryDock"},
    {QT_TRANSLATE_NOOP("MainWindow", "Levels"), "LevelsDock"},
    {QT_TRANSLATE_NOOP("MainWindow", "Phase Wheel"), "PhaseDock"},
    {QT_TRANSLATE_NOOP("MainWindow", "Level Statistics"), "StatisticsDock"},
    {QT_TRANSLATE_NOOP("MainWindow", "Spectrum"), "SpectrumDock"},
    {QT_TRANSLATE_NOOP("MainWindow", "Range"), "RangeDock"},
    {QT_TRANSLATE_NOOP("MainWindow", "Diagnostics"), "DiagnosticsDock"},
    {QT_TRANSLATE_NOOP("MainWindow", "Loudness"), "LoudnessDock"},
    {QT_TRANSLATE_NOOP("MainWindow", "Video"), "VideoDock"},
    {QT_TRANSLATE_NOOP("MainWindow", "Favorites"), ":favorites"},
};
} // namespace

// --- Helpers -------------------------------------------------------------------------

QAction *MainWindow::keyAction(const QString &path, const QString &text, const QKeySequence &key,
                               std::function<void()> run) {
    auto *a = new QAction(text, this);
    a->setProperty("af2Path", path);
    a->setObjectName(path);
    if (!key.isEmpty())
        a->setShortcut(key);
    connect(a, &QAction::triggered, this, std::move(run));
    addAction(a); // its keys work anywhere in the window
    return a;
}

bool MainWindow::needSession() {
    // Upstream always has a session; here the bridge makes one when the
    // Multitrack first shows (and upstream's track commands switch to it).
    if (!m_project->hasSession())
        m_session->setMultitrack(true);
    return m_project->hasSession();
}

void MainWindow::showPanel(const char *dock) {
    if (auto *d = findChild<QDockWidget *>(QLatin1String(dock))) {
        d->show();
        d->raise();
    }
}

void MainWindow::saveFront(bool as) {
    // Upstream's save / save_as: the open file in the Waveform editor, the
    // session in the Multitrack.
    if (m_session->isMultitrack()) {
        if (saveSession(as))
            addRecentSession(m_project->path());
    } else if (as) {
        saveAs();
    } else {
        save();
    }
}

void MainWindow::saveAll() {
    // Upstream's save_all: every open session with unsaved changes (or
    // never saved), the one in front first.
    if (!m_project->hasSession())
        return;
    const int n = m_project->sessionCount();
    QList<QString> order;
    for (int i = 0; i < n; ++i)
        order << m_project->sessionTitle(i);
    for (int i = 0; i < m_project->sessionCount(); ++i) {
        if (!m_project->isSessionDirty(i) && !(i == 0 && m_project->path().isEmpty() && m_project->isDirty()))
            continue;
        m_project->switchSession(i);
        if (!saveSession(false))
            return;
        addRecentSession(m_project->path());
    }
}

void MainWindow::closeAllFiles(bool ask) {
    // Upstream's Close All Files (ask) and Remove Unused Files: every file
    // no open session plays; those a session plays stay open.
    bool kept = false;
    for (int i = m_session->documentCount() - 1; i >= 0; --i) {
        if (m_session->editor().doc_in_session(static_cast<uint32_t>(i))) {
            kept = true;
            continue;
        }
        if (ask) {
            if (!closeDocument(i))
                return;
        } else {
            m_saveTargets.remove(m_session->documentId(i));
            m_session->closeDocument(i);
        }
    }
    if (kept && ask)
        statusBar()->showMessage(tr("Files an open session plays stay open"), 6000);
}

void MainWindow::closeAllSessions() {
    // Upstream's close_all_sessions: each asks about its unsaved changes.
    while (m_project->hasSession() && m_project->sessionCount() > 0) {
        const int before = m_project->sessionCount();
        if (!closeSession(0) || m_project->sessionCount() >= before)
            return;
    }
}

void MainWindow::showInFileManager() {
    // Upstream's ShowInFileManager (sessions::reveal): the session's file
    // in the Multitrack, the open file's in the Waveform editor.
    const QString p = m_session->isMultitrack() ? m_project->path() : m_session->path();
    if (p.isEmpty()) {
        statusBar()->showMessage(tr("Not saved yet"), 5000);
        return;
    }
    QDesktopServices::openUrl(QUrl::fromLocalFile(QFileInfo(p).absolutePath()));
}

void MainWindow::adjustSelection(bool end, double px) {
    // Upstream's adjust_selection (transport::adjust_edge): one edge of the
    // time selection moved one pixel at the zoom on screen; an edge stops
    // at the other one rather than passing it.
    const bool multi = m_session->isMultitrack();
    TimeView *v = multi ? m_multi->timeView() : m_editor->timeView();
    const int w = multi ? m_multi->lanes()->width() : m_editor->waveform()->width();
    const double by = px * v->length() / std::max(1, w);
    if (multi) {
        if (!m_project->hasSelection())
            return;
        double a = m_project->selectionStart(), b = m_project->selectionEnd();
        const double max = std::max(m_project->duration(), b);
        if (end)
            b = std::clamp(b + by, a, std::max(max, a));
        else
            a = std::clamp(a + by, 0.0, b);
        m_project->setSelection(a, b);
    } else {
        if (!m_session->hasSelection())
            return;
        double a = m_session->selectionStart(), b = m_session->selectionEnd();
        if (end)
            b = std::clamp(b + by, a, std::max(m_session->duration(), a));
        else
            a = std::clamp(a + by, 0.0, b);
        m_session->setSelection(a, b);
    }
}

void MainWindow::insertFilesAt(bool asTracks) {
    // Upstream's Insert Files (onto the selected track, or the first, at the
    // playhead) and Insert Files as Tracks (each on a new track at the start).
    const QString dir = QSettings().value("files/lastDir").toString();
    const QStringList paths = QFileDialog::getOpenFileNames(this, tr("Insert Files"), dir, tr(kAudioFilter));
    if (paths.isEmpty() || !needSession())
        return;
    QList<int> docs;
    for (const QString &p : paths)
        if (openFile(p) && m_session->currentIndex() >= 0)
            docs << m_session->currentIndex();
    if (docs.isEmpty())
        return;
    m_session->setMultitrack(true);
    if (asTracks) {
        m_project->placeDocs(docs, static_cast<int>(m_project->tracks().size()), 0.0, false);
        return;
    }
    int row = 0;
    const QList<MtTrack> ts = m_project->tracks();
    for (int i = 0; i < ts.size(); ++i)
        if (ts[i].selected)
            row = i;
    m_project->placeDocs(docs, row, m_project->cursor(), false);
}

void MainWindow::addRecentSession(const QString &path) {
    // Upstream's sessions.recent (File > Open Recent): newest first, ten.
    if (path.isEmpty())
        return;
    QSettings s;
    QStringList l = s.value("sessions/recent").toStringList();
    l.removeAll(path);
    l.prepend(path);
    while (l.size() > 10)
        l.removeLast();
    s.setValue("sessions/recent", l);
}

// --- File ------------------------------------------------------------------------------

void MainWindow::buildFileMenu() {
    QMenu *m = menuBar()->addMenu(tr("&File"));
    m->setObjectName("FileMenu");
    m->setToolTipsVisible(true);
    item(m, tr("New Audio File"), QKeySequence(Qt::CTRL | Qt::Key_N), this, [this] { newFile(); }, "NewFile");
    item(m, tr("New Multitrack Session..."), QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_N), this,
         [this] { SessionFiles::of(this)->newSession(); }, "NewSession")
        ->setToolTip(tr("The session open now is set aside, not closed"));
    SessionFiles::of(this)->addTemplatesMenu(m);
    item(m, tr("Open..."), QKeySequence(Qt::CTRL | Qt::Key_O), this, [this] {
        // Audio and sessions, as upstream's open_dialog.
        const QString dir = QSettings().value("files/lastDir").toString();
        for (const QString &p : QFileDialog::getOpenFileNames(this, tr("Open"), dir, tr(kOpenAllFilter)))
            openFileInBackground(p);
    }, "Open");
    {
        QMenu *recent = m->addMenu(tr("Open Recent"));
        recent->setObjectName("OpenRecentMenu");
        connect(recent, &QMenu::aboutToShow, this, [this, recent] {
            recent->clear();
            const QStringList l = QSettings().value("sessions/recent").toStringList();
            if (l.isEmpty())
                recent->addAction(tr("No sessions yet."))->setEnabled(false);
            for (int i = 0; i < l.size(); ++i) {
                const QString p = l[i];
                QAction *a = recent->addAction(QStringLiteral("%1  %2").arg(i + 1).arg(QFileInfo(p).fileName()), this,
                                               [this, p] {
                                                   if (QFileInfo::exists(p)) {
                                                       openSession(p);
                                                       return;
                                                   }
                                                   QMessageBox::warning(this, tr("Open Recent"),
                                                                        tr("%1 is no longer there.").arg(p));
                                                   QSettings s;
                                                   QStringList now = s.value("sessions/recent").toStringList();
                                                   now.removeAll(p);
                                                   s.setValue("sessions/recent", now);
                                               });
                a->setToolTip(p);
            }
            if (!l.isEmpty()) {
                recent->addSeparator();
                recent->addAction(tr("Clear Recent"), this, [] { QSettings().remove("sessions/recent"); });
            }
        });
        recent->setToolTipsVisible(true);
    }
    {
        QMenu *imp = m->addMenu(tr("Import"));
        imp->setObjectName("ImportMenu");
        imp->setToolTipsVisible(true);
        item(imp, tr("Files as Tracks..."), QKeySequence(Qt::CTRL | Qt::Key_I), this, [this] { insertFilesAt(true); },
             "ImportFiles")
            ->setToolTip(tr("Each file on its own new track at the start, named without a leading speaker number"));
        item(imp, tr("MIDI File..."), {}, this, [this] {
            const QString path = QFileDialog::getOpenFileName(this, tr("Import MIDI File"), QString(),
                                                              tr("MIDI files (*.mid *.midi *.smf)"));
            if (path.isEmpty() || !needSession())
                return;
            const QByteArray b = path.toUtf8();
            try {
                const uint32_t n = m_session->editor().mt_import_midi(rs(b));
                m_project->notifyEdited();
                statusBar()->showMessage(tr("%n MIDI track(s) added.", nullptr, static_cast<int>(n)), 6000);
            } catch (const rust::Error &e) {
                QMessageBox::warning(this, tr("Import MIDI File"), QString::fromUtf8(e.what()));
            }
        }, "ImportMidi");
    }
    m->addSeparator();
    m_saveAction = item(m, tr("Save"), QKeySequence(Qt::CTRL | Qt::Key_S), this, [this] { saveFront(false); }, "Save");
    m_saveAsAction =
        item(m, tr("Save As..."), QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_S), this, [this] { saveFront(true); }, "SaveAs");
    m_saveSelectionAction = item(m, tr("Save Selection As..."), QKeySequence(Qt::CTRL | Qt::ALT | Qt::Key_S), this,
                                 [this] { openExport(ExportDialog::SaveSelection); }, "SaveSelectionAs");
    item(m, tr("Save All"), {}, this, [this] { saveAll(); }, "SaveAll")
        ->setToolTip(tr("Every open session with unsaved changes"));
    SessionFiles::of(this)->addSaveTemplate(m);
    SessionFiles::of(this)->addRestore(m);
    m->addSeparator();
    m_closeAction = item(m, tr("Close"), QKeySequence(Qt::CTRL | Qt::Key_W), this, [this] {
        if (m_session->isMultitrack()) {
            if (m_project->hasSession())
                closeSession(0);
        } else {
            closeDocument(m_session->currentIndex());
        }
    }, "Close");
    m_closeAction->setToolTip(tr("The file in the Waveform editor, or the session in the Multitrack"));
    m_closeFileAction =
        item(m, tr("Close File"), {}, this, [this] { closeDocument(m_session->currentIndex()); }, "CloseFile");
    m_closeAllFilesAction = item(m, tr("Close All Files"), QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_W), this,
                                 [this] { closeAllFiles(true); }, "CloseAllFiles");
    m_closeAllFilesAction->setToolTip(tr("Every open file no open session plays; asks to save edited ones"));
    m_closeSessionAction = item(m, tr("Close Session"), {}, this, [this] { closeSession(0); }, "CloseSession");
    item(m, tr("Close All Sessions"), {}, this, [this] { closeAllSessions(); }, "CloseAllSessions");
    m->addSeparator();
    item(m, tr("Remove Unused Files"), {}, this, [this] { closeAllFiles(false); })
        ->setToolTip(tr("Close every file no clip in an open session plays"));
    m_collectAction = item(m, tr("Collect Session Media"), {}, this, [this] {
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
    m_collectAction->setObjectName("CollectSessionMedia");
    m_collectAction->setToolTip(tr("Copy every file the session uses into its folder"));
    SessionFiles::of(this)->addExportAudio(m);
    // Session Properties: upstream's sessions.rs props window (name, rate,
    // what the session holds, how it keeps its audio).
    item(m, tr("Session Properties..."), {}, this, [this] {
        if (!needSession())
            return;
        SessionPropertiesDialog dlg(m_project, this);
        dlg.exec();
    }, "SessionProperties");
    m_showInFmAction = item(m, tr("Show in File Manager"), {}, this, [this] { showInFileManager(); }, "ShowInFileManager");
    m->addSeparator();
    {
        QMenu *ex = m->addMenu(tr("Export"));
        ex->setObjectName("FileExportMenu");
        ex->setToolTipsVisible(true);
        item(ex, tr("Multitrack Mixdown..."), {}, this, [this] {
            if (needSession())
                exportMixdown();
        }, "ExportMixdown");
        item(ex, tr("Track Stems..."), {}, this, [this] {
            if (needSession())
                exportStems();
        }, "ExportStems");
        item(ex, tr("Multitrack Session (.sesx)..."), {}, this, [this] {
            if (!needSession())
                return;
            const QString folder =
                m_project->path().isEmpty() ? QDir::homePath() : QFileInfo(m_project->path()).absolutePath();
            QString path = QFileDialog::getSaveFileName(this, tr("Export Multitrack Session"),
                                                        folder + '/' + m_project->name() + ".sesx",
                                                        tr("Multitrack session (.sesx) (*.sesx)"));
            if (path.isEmpty())
                return;
            if (!path.endsWith(".sesx", Qt::CaseInsensitive))
                path += ".sesx";
            const QByteArray b = path.toUtf8();
            try {
                const QString notice = qs(m_session->editor().sess_export_sesx(rs(b)));
                statusBar()->showMessage(tr("Exported %1").arg(QFileInfo(path).fileName()), 6000);
                if (!notice.isEmpty())
                    QMessageBox::information(this, tr("Export Multitrack Session"), notice);
            } catch (const rust::Error &e) {
                QMessageBox::warning(this, tr("Export Multitrack Session"), QString::fromUtf8(e.what()));
            }
        })->setObjectName("ExportSesx");
        SessionFiles::of(this)->addExportOtio(ex, tr("Timeline for Video Editors (.otio)..."));
        item(ex, tr("MIDI File..."), {}, this, [this] {
            if (!needSession())
                return;
            QString path = QFileDialog::getSaveFileName(this, tr("Export MIDI File"), m_project->name() + ".mid",
                                                        tr("MIDI files (*.mid)"));
            if (path.isEmpty())
                return;
            if (!path.endsWith(".mid", Qt::CaseInsensitive) && !path.endsWith(".midi", Qt::CaseInsensitive))
                path += ".mid";
            const QByteArray b = path.toUtf8();
            try {
                m_session->editor().mt_export_midi(rs(b));
            } catch (const rust::Error &e) {
                QMessageBox::warning(this, tr("Export MIDI File"), QString::fromUtf8(e.what()));
            }
        }, "ExportMidi");
        // Only with a 3D speaker bed in the session, as upstream's.
        m_bedAction = item(ex, tr("3D Speaker Bed (multichannel)..."), {}, this, [this] { exportBed(); });
        m_bedAction->setObjectName("ExportBed");
        // This program's own: the file's markers as chapters.
        item(ex, tr("Chapters..."), {}, this, [this] { exportChapters(); })->setObjectName("ExportChapters");
        connect(ex, &QMenu::aboutToShow, this, [this] {
            m_bedAction->setVisible(m_project->hasSession() && !m_session->editor().mt_space().layout.empty());
        });
    }
    m->addSeparator();
    item(m, tr("Exit"), QKeySequence(Qt::CTRL | Qt::Key_Q), this, [this] { close(); }, "Exit")
        ->setMenuRole(QAction::QuitRole);
    connect(m, &QMenu::aboutToShow, this, &MainWindow::updateMenuStates);
}

// --- Edit ------------------------------------------------------------------------------

void MainWindow::buildEditMenu() {
    QMenu *m = menuBar()->addMenu(tr("&Edit"));
    m->setObjectName("EditMenu");
    m->setToolTipsVisible(true);
    Session *s = m_session;
    Project *pr = m_project;
    m_undoAction = item(m, tr("Undo"), QKeySequence(Qt::CTRL | Qt::Key_Z), s, [s] { s->undo(); }, "Undo");
    m_undoAction->setIcon(QIcon::fromTheme(QIcon::ThemeIcon::EditUndo));
    m_redoAction = item(m, tr("Redo"), {}, s, [s] { s->redo(); }, "Redo");
    m_redoAction->setShortcuts({QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_Z), QKeySequence(Qt::CTRL | Qt::Key_Y)});
    m_redoAction->setIcon(QIcon::fromTheme(QIcon::ThemeIcon::EditRedo));
    m_undoAction->setIconText(tr("Undo"));
    m_redoAction->setIconText(tr("Redo"));
    m->addSeparator();
    m_cutAction = item(m, tr("Cut"), QKeySequence(Qt::CTRL | Qt::Key_X), s,
                       [s, pr] { s->isMultitrack() ? pr->cut() : s->cut(); }, "Cut");
    m_copyAction = item(m, tr("Copy"), QKeySequence(Qt::CTRL | Qt::Key_C), s,
                        [s, pr] { s->isMultitrack() ? pr->copy() : s->copy(); }, "Copy");
    m_pasteAction = item(m, tr("Paste"), QKeySequence(Qt::CTRL | Qt::Key_V), s,
                         [s, pr] { s->isMultitrack() ? pr->paste() : s->paste(); }, "Paste");
    m_pasteNewAction = item(m, tr("Paste to New File"), QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_V), this, [this] {
        // Upstream's paste_to_new: the clipboard's audio as a new file.
        if (!m_session->editor().paste_to_new()) {
            statusBar()->showMessage(tr("Nothing copied yet: select audio and Copy first"), 5000);
            return;
        }
        m_session->setMultitrack(false);
        m_session->refreshAll();
        Q_EMIT m_session->loaded();
    }, "PasteToNew");
    m_cropAction = item(m, tr("Crop"), QKeySequence(Qt::CTRL | Qt::Key_T), s, [s] { s->crop(); }, "Crop");
    m_deleteAction = item(m, tr("Delete"), {}, s,
                          [s, pr] { s->isMultitrack() ? pr->deleteClips() : s->deleteSelection(); }, "Delete");
    m_deleteAction->setShortcuts({QKeySequence(Qt::Key_Delete), QKeySequence(Qt::Key_Backspace)});
    item(m, tr("Select All"), QKeySequence(Qt::CTRL | Qt::Key_A), s, [s, pr] {
        if (s->isMultitrack())
            pr->setSelection(0, pr->duration());
        else
            s->selectAll();
    }, "SelectAll");
    m_addMarkerAction = item(m, tr("Add Marker"), QKeySequence(Qt::Key_M), s, [s] { s->addMarkerAtPlayhead(); }, "AddMarker");
    {
        // Upstream's five clipboards: Copy and Paste in the Waveform editor
        // use the one picked.
        QMenu *cb = m->addMenu(tr("Set Current Clipboard"));
        cb->setObjectName("ClipboardMenu");
        cb->setToolTipsVisible(true);
        m_clipboardMenu = cb;
        auto *group = new QActionGroup(cb);
        for (int n = 0; n < 5; ++n) {
            const char *id[] = {"Clipboard1", "Clipboard2", "Clipboard3", "Clipboard4", "Clipboard5"};
            QAction *a = item(cb, tr("Clipboard %1 (empty)").arg(n + 1), QKeySequence(Qt::CTRL | (Qt::Key_1 + n)), this,
                              [this, n] {
                                  m_session->editor().set_clip_slot(static_cast<uint32_t>(n));
                                  statusBar()->showMessage(tr("Clipboard %1").arg(n + 1), 3000);
                                  updateActions();
                              },
                              id[n]);
            a->setCheckable(true);
            a->setToolTip(tr("Copy and Paste in the Waveform editor use this one"));
            group->addAction(a);
        }
        connect(cb, &QMenu::aboutToShow, this, [this, cb] {
            const rust::Vec<double> secs = m_session->editor().clip_slot_secs();
            const int cur = static_cast<int>(m_session->editor().clip_slot());
            const QList<QAction *> acts = cb->actions();
            for (int n = 0; n < acts.size() && n < static_cast<int>(secs.size()); ++n) {
                acts[n]->setText(secs[n] < 0 ? tr("Clipboard %1 (empty)").arg(n + 1)
                                             : tr("Clipboard %1 (%2 s)").arg(n + 1).arg(secs[n], 0, 'f', 2));
                acts[n]->setChecked(n == cur);
            }
        });
    }
    {
        QMenu *adj = m->addMenu(tr("Adjust Selection"));
        adj->setObjectName("AdjustSelectionMenu");
        adj->setToolTipsVisible(true);
        const struct {
            const char *text, *cmd;
            Qt::Key key;
            bool end;
            double px;
        } edges[] = {
            {QT_TR_NOOP("Move Selection Start Left"), "SelStartLeft", Qt::Key_H, false, -1},
            {QT_TR_NOOP("Move Selection Start Right"), "SelStartRight", Qt::Key_J, false, 1},
            {QT_TR_NOOP("Move Selection End Left"), "SelEndLeft", Qt::Key_K, true, -1},
            {QT_TR_NOOP("Move Selection End Right"), "SelEndRight", Qt::Key_L, true, 1},
        };
        for (const auto &e : edges) {
            const bool end = e.end;
            const double px = e.px;
            item(adj, tr(e.text), QKeySequence(Qt::SHIFT | e.key), this, [this, end, px] { adjustSelection(end, px); },
                 e.cmd)
                ->setToolTip(tr("One pixel at the zoom on screen"));
        }
    }
    m->addSeparator();
    item(m, tr("Keyboard Shortcuts..."), QKeySequence(Qt::ALT | Qt::Key_K), this, [this] { openShortcuts(); },
         "KeyboardShortcuts");
    QAction *prefs = item(m, tr("Settings..."), {}, this, [this] { openPreferences(); }, "Preferences");
    prefs->setMenuRole(QAction::PreferencesRole);

    // Upstream's Deselect: a key, no menu item.
    keyAction(QStringLiteral("Edit/Deselect"), tr("Deselect"), QKeySequence(Qt::Key_Escape), [this] { escape(); })
        ->setProperty("af2Cmd", QStringLiteral("ClearSelection"));

    m_toolBar->addAction(m_undoAction);
    m_toolBar->addAction(m_redoAction);
    m_toolBar->addSeparator();
    m_toolBar->addAction(m_cutAction);
    m_toolBar->addAction(m_copyAction);
    m_toolBar->addAction(m_pasteAction);
    m_toolBar->addSeparator();
    connect(m, &QMenu::aboutToShow, this, &MainWindow::updateMenuStates);
}

// --- Multitrack ------------------------------------------------------------------------

void MainWindow::buildMultitrackMenu() {
    QMenu *m = menuBar()->addMenu(tr("&Multitrack"));
    m->setObjectName("MultitrackMenu");
    m->setToolTipsVisible(true);
    Project *p = m_project;
    auto selectedTrack = [p]() -> qint64 {
        for (const MtTrack &t : p->tracks())
            if (t.selected)
                return static_cast<qint64>(t.id);
        return -1;
    };
    // Tracks (lane_menu.rs add_track_items, then the selected track's).
    {
        QMenu *tracks = m->addMenu(tr("Tracks"));
        tracks->setObjectName("TracksMenu");
        tracks->setToolTipsVisible(true);
        item(tracks, tr("Add Mono Audio Track"), {}, this, [this] {
            if (needSession())
                m_project->addTrackAt(Project::AudioTrack);
        });
        item(tracks, tr("Add Stereo Audio Track"), {}, this, [this] {
            if (needSession())
                m_project->addTrackAt(Project::AudioTrack);
        });
        item(tracks, tr("Add MIDI Track"), {}, this, [this] {
            if (needSession())
                m_project->addTrackAt(Project::MidiTrack);
        });
        item(tracks, tr("Add Bus Track"), {}, this, [this] {
            if (needSession())
                m_project->addTrackAt(Project::BusTrack);
        });
        tracks->addSeparator();
        m_trackActions << item(tracks, tr("Duplicate Selected Track"), {}, this, [this, selectedTrack] {
            if (const qint64 t = selectedTrack(); t >= 0)
                m_project->duplicateTrack(static_cast<quint64>(t));
        });
        m_trackActions << item(tracks, tr("Delete Selected Track"), {}, this, [this, selectedTrack] {
            if (const qint64 t = selectedTrack(); t >= 0)
                m_project->deleteTrack(static_cast<quint64>(t));
        });
        for (QAction *a : std::as_const(m_trackActions))
            a->setToolTip(tr("Click a track's header to select it first"));
        item(tracks, tr("Delete Empty Tracks"), {}, this, [this] {
            if (m_project->hasSession())
                m_project->deleteEmptyTracks();
        });
    }
    // The keys for adding tracks (upstream's AddAudioTrack, AddBusTrack and,
    // from PR #23, AddMidiTrack): no menu item of their own. These and the
    // Tracks menu put the new track right below the one you're on.
    keyAction(QStringLiteral("Multitrack/Add Audio Track"), tr("Add Audio Track"),
              QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_T), [this] {
                  if (needSession()) {
                      m_session->setMultitrack(true);
                      m_project->addTrackAt(Project::AudioTrack);
                  }
              })
        ->setProperty("af2Cmd", QStringLiteral("AddAudioTrack"));
    keyAction(QStringLiteral("Multitrack/Add Bus Track"), tr("Add Bus Track"), QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_B),
              [this] {
                  if (needSession()) {
                      m_session->setMultitrack(true);
                      m_project->addTrackAt(Project::BusTrack);
                  }
              })
        ->setProperty("af2Cmd", QStringLiteral("AddBusTrack"));
    keyAction(QStringLiteral("Multitrack/Add MIDI Track"), tr("Add MIDI Track"),
              QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_M), [this] {
                  if (needSession()) {
                      m_session->setMultitrack(true);
                      m_project->addTrackAt(Project::MidiTrack);
                  }
              })
        ->setProperty("af2Cmd", QStringLiteral("AddMidiTrack"));
    m_insertFilesAction = item(m, tr("Insert Files..."), {}, this, [this] { insertFilesAt(false); });
    m_insertFilesAction->setToolTip(tr("Files onto the selected track (or the first) at the playhead"));
    m->addSeparator();
    {
        QMenu *mix = m->addMenu(tr("Mixdown Session to New File"));
        mix->setToolTipsVisible(true);
        auto mixdown = [this](bool sel) {
            if (!needSession())
                return;
            QString error;
            if (!m_project->mixdownToFile(sel, &error))
                QMessageBox::warning(this, tr("Could not mix down"), error);
        };
        item(mix, tr("Entire Session"), {}, this, [mixdown] { mixdown(false); });
        QAction *sel = item(mix, tr("Time Selection"), {}, this, [mixdown] { mixdown(true); });
        sel->setToolTip(tr("Drag across the ruler or lanes to select a time range first"));
        m_sessionSelActions << sel;
    }
    {
        QMenu *bounce = m->addMenu(tr("Bounce to New Track"));
        bounce->setToolTipsVisible(true);
        QAction *track = item(bounce, tr("Selected Track"), {}, this, [this, selectedTrack] {
            const qint64 t = selectedTrack();
            if (t < 0) {
                statusBar()->showMessage(tr("Select a track to bounce (click its header)."), 6000);
                return;
            }
            const QString dir = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation) + "/bounces";
            QDir().mkpath(dir);
            const QString path = QStringLiteral("%1/Bounce %2.wav").arg(dir).arg(QDateTime::currentMSecsSinceEpoch());
            QString error;
            if (!m_project->bounceTrack(static_cast<quint64>(t), path, &error))
                QMessageBox::warning(this, tr("Could not bounce"), error);
        }, "BounceTrack");
        track->setToolTip(tr("Click a track's header to select it first"));
        m_trackActions << track;
        soon(bounce, tr("Time Selection"));
        soon(bounce, tr("Selected Clips Only"));
    }
    m->addSeparator();
    {
        QMenu *metro = m->addMenu(tr("Metronome"));
        QAction *on = metro->addAction(tr("Enable Metronome"));
        on->setObjectName("Metronome");
        on->setCheckable(true);
        connect(on, &QAction::triggered, this, [this](bool v) {
            if (needSession() && m_session->editor().mt_set_metronome(v))
                m_project->notifyEdited();
        });
        connect(metro, &QMenu::aboutToShow, on, [this, on] {
            on->setChecked(m_project->hasSession() && m_session->editor().mt_tempo().metronome);
        });
        item(metro, tr("Tempo and Time Signature..."), {}, this, [this] {
            if (needSession())
                editTempo();
        });
    }
    m->addSeparator();
    // Upstream's clip_lines: every audio clip's volume and pan lines, to
    // drag their keyframes.
    {
        QAction *keys = m->addAction(tr("Enable Clip Keyframe Editing"));
        keys->setObjectName("ClipKeyframes");
        keys->setCheckable(true);
        keys->setToolTip(tr("Show every audio clip's volume and pan lines, to drag their keyframes"));
        connect(keys, &QAction::triggered, this, [](bool on) { Prefs::setClipKeyframes(on); });
        connect(m, &QMenu::aboutToShow, keys, [keys] { keys->setChecked(Prefs::clipKeyframes()); });
        keys->setChecked(Prefs::clipKeyframes());
    }
    m->addSeparator();
    {
        QMenu *vis = m->addMenu(tr("Track Visibility"));
        vis->setToolTipsVisible(true);
        soon(vis, tr("Hide Selected Track"));
        soon(vis, tr("Show All Tracks"));
        vis->addSeparator();
        soon(vis, tr("Show Only Audio Tracks"));
        soon(vis, tr("Show Only Bus Tracks"));
        soon(vis, tr("Show Only Tracks with Clips"));
    }
    QAction *insertClip = SessionFiles::of(this)->addInsertSessionClip(m);
    insertClip->setText(tr("Insert Session as Clip..."));
    {
        QMenu *nudge = m->addMenu(tr("Nudge"));
        nudge->setToolTipsVisible(true);
        // One pixel at the zoom shown (Shift: five), as upstream.
        auto step = [this](double px) {
            const double perPx = m_multi->timeView()->length() / std::max(1, m_multi->lanes()->width());
            m_project->nudge(px * perPx);
        };
        const struct {
            const char *text, *cmd;
            QKeySequence key;
            double px;
        } steps[] = {
            {QT_TR_NOOP("Nudge Clips Left"), "NudgeLeft", QKeySequence(Qt::ALT | Qt::Key_Comma), -1},
            {QT_TR_NOOP("Nudge Clips Right"), "NudgeRight", QKeySequence(Qt::ALT | Qt::Key_Period), 1},
            {QT_TR_NOOP("Nudge Clips Left (Big Step)"), "NudgeLeft5", QKeySequence(Qt::ALT | Qt::SHIFT | Qt::Key_Comma), -5},
            {QT_TR_NOOP("Nudge Clips Right (Big Step)"), "NudgeRight5", QKeySequence(Qt::ALT | Qt::SHIFT | Qt::Key_Period), 5},
        };
        for (const auto &st : steps) {
            const double px = st.px;
            QAction *a = item(nudge, tr(st.text), st.key, this, [step, px] { step(px); }, st.cmd);
            a->setToolTip(tr("Selected clips, audio and MIDI: in Bars and Beats a 1/16 note (big step: a beat); "
                             "otherwise one pixel at the zoom on screen (big step: five)"));
            m_clipActions << a;
        }
    }
    // Pause, the Loop / Skip mode and Return to Start on Stop (upstream's
    // playback_menu_items).
    m->addSeparator();
    m_pauseItem = m->addAction(tr("Pause"));
    m_pauseItem->setCheckable(true);
    m_pauseItem->setObjectName("PauseItem");
    connect(m_pauseItem, &QAction::triggered, this, [this] { m_pauseAction->trigger(); });
    m_normalItem = m->addAction(tr("Normal Playback"));
    m_normalItem->setObjectName("NormalPlayback");
    m_normalItem->setCheckable(true);
    connect(m_normalItem, &QAction::triggered, this, [this] {
        m_session->setLooping(false);
        m_session->setSkipping(false);
        updateMenuStates();
    });
    m->addAction(m_loopAction);
    m_skipItem = m->addAction(tr("Skip Selection"));
    m_skipItem->setObjectName("SkipSelection");
    m_skipItem->setCheckable(true);
    connect(m_skipItem, &QAction::triggered, this, [this] {
        m_session->setSkipping(true);
        updateMenuStates();
    });
    m_stopAtSelItem = item(m, tr("Stop at End of Selection"), QKeySequence(Qt::SHIFT | Qt::Key_V), this, [this] {
        const bool on = !Prefs::stopAtSelectionEnd();
        QSettings().setValue("prefs/stopAtSelectionEnd", on);
        Prefs::instance()->notify();
        statusBar()->showMessage(on ? tr("Stop at End of Selection: on")
                                    : tr("Stop at End of Selection: off (plays on to the end)"),
                                 4000);
    }, "StopAtSelectionEnd");
    m_stopAtSelItem->setCheckable(true);
    m_stopAtSelItem->setToolTip(tr("Normal playback started inside the selection stops at its end"));
    m_returnItem = item(m, tr("Return to Start on Stop"), QKeySequence(Qt::SHIFT | Qt::Key_X), this, [this] {
        QSettings().setValue("prefs/returnOnStop", !Prefs::returnOnStop());
        Prefs::instance()->notify();
    }, "ReturnOnStop");
    m_returnItem->setCheckable(true);
    connect(m_session, &Session::playModeChanged, this, &MainWindow::updateMenuStates);
    connect(Prefs::instance(), &Prefs::changed, this, &MainWindow::updateMenuStates);
    {
        QMenu *spoken = m->addMenu(tr("Spoken Word"));
        spoken->setObjectName("SpokenWordMenu");
        spoken->setToolTipsVisible(true);
        auto open = [this](SpokenWordDialog::Tool t) {
            if (!needSession())
                return;
            SpokenWordDialog dlg(m_project, t, this);
            dlg.exec();
        };
        spoken->addAction(tr("Add Podcast Tracks"), this, [this] {
            if (!needSession())
                return;
            m_session->editor().mt_add_podcast_tracks();
            m_project->notifyEdited();
        })->setToolTip(tr("Host and Guest tracks with a voice clean-up chain, plus Music Bed and Sound Effects"));
        spoken->addSeparator();
        spoken->addAction(tr("Auto Duck..."), this, [open] { open(SpokenWordDialog::AutoDuck); })
            ->setToolTip(tr("Dip music and effects tracks under the talking with volume automation"));
        spoken->addAction(tr("Strip Silence..."), this, [open] { open(SpokenWordDialog::StripSilence); })
            ->setToolTip(tr("Split clips where they go quiet and take the quiet parts out"));
        spoken->addAction(tr("Speaker Balance..."), this, [open] { open(SpokenWordDialog::SpeakerBalance); })
            ->setToolTip(tr("Bring every voice track to the same loudness with clip gain"));
    }
    {
        // The same MIDI export as File > Export's (no key of its own here).
        QMenu *ex = m->addMenu(tr("Export"));
        ex->setObjectName("MultitrackExportMenu");
        ex->addAction(tr("MIDI File..."), this, [this] {
            if (QAction *a = findChild<QAction *>(QStringLiteral("ExportMidi")))
                a->trigger();
        });
    }
    m->addSeparator();
    item(m, tr("Split at Playhead"), QKeySequence(Qt::CTRL | Qt::Key_K), p, [p] {
        if (p->hasSession())
            p->splitAtCursor();
    }, "SplitAtPlayhead");
    m_dupClipsAction = item(m, tr("Duplicate Selected Clips"), QKeySequence(Qt::CTRL | Qt::Key_D), this, [this] {
        if (m_project->selectedClips().isEmpty())
            statusBar()->showMessage(tr("Select clips to duplicate first"), 5000);
        else
            m_project->duplicate();
    }, "DuplicateClips");
    item(m, tr("Delete Selected Clip"), {}, p, [p] {
        if (p->hasSession())
            p->deleteClips();
    });
    m->addSeparator();
    item(m, tr("Insert Files as Tracks..."), {}, this, [this] { insertFilesAt(true); })
        ->setToolTip(tr("Each file on its own new track at the start, named without a leading speaker number"));
    m_insertSelFilesAction = item(m, tr("Insert Selected Files as Tracks"), {}, this, [this] {
        auto *files = findChild<FilesPanel *>();
        if (!files || !needSession())
            return;
        QList<int> docs;
        for (const QListWidgetItem *it : files->list()->selectedItems())
            docs << files->list()->row(it);
        std::sort(docs.begin(), docs.end());
        m_session->setMultitrack(true);
        m_project->placeDocs(docs, static_cast<int>(m_project->tracks().size()), 0.0, false);
    });
    m_insertSelFilesAction->setToolTip(tr("Pick files in the Files panel first"));
    item(m, tr("Insert Current File at Playhead"), {}, this, [this] {
        const int doc = m_session->currentIndex();
        if (doc < 0 || !needSession())
            return;
        int row = 0;
        const QList<MtTrack> ts = m_project->tracks();
        for (int i = 0; i < ts.size(); ++i)
            if (ts[i].selected)
                row = i;
        m_project->addFileClip(doc, row, m_project->cursor());
    });
    m->addSeparator();
    m->addAction(findChild<QAction *>(QStringLiteral("SessionProperties")));

    // This program's own Multitrack commands, kept for their keys (upstream
    // has the ripple deletes as keys only, Clip Properties in a clip's menu).
    keyAction(QStringLiteral("Multitrack/Ripple Delete Selected Clips"), tr("Ripple Delete Selected Clips"),
              QKeySequence(Qt::SHIFT | Qt::Key_Delete), [this] {
                  if (m_session->isMultitrack())
                      m_project->rippleDeleteClips();
              })
        ->setProperty("af2Cmd", QStringLiteral("RippleDeleteClips"));
    keyAction(QStringLiteral("Multitrack/Ripple Delete Time Selection in All Tracks"),
              tr("Ripple Delete Time Selection in All Tracks"), QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_Delete),
              [this] {
                  if (m_session->isMultitrack())
                      m_project->rippleDeleteTime(-1);
              })
        ->setProperty("af2Cmd", QStringLiteral("RippleDeleteTime"));
    m_multiOnly << keyAction(QStringLiteral("Multitrack/Clip Properties"), tr("Clip Properties"),
                             QKeySequence(Qt::ALT | Qt::Key_Return), [this] {
                                 const QList<quint64> sel = m_project->selectedClips();
                                 if (sel.isEmpty()) {
                                     statusBar()->showMessage(tr("Select a clip first."), 5000);
                                     return;
                                 }
                                 ClipPropertiesDialog dlg(m_project, sel.first(), this);
                                 dlg.exec();
                             });
    connect(m, &QMenu::aboutToShow, this, &MainWindow::updateMenuStates);
}

// --- Effects ---------------------------------------------------------------------------

void MainWindow::buildEffectsMenu() {
    QMenu *m = menuBar()->addMenu(tr("Effe&cts"));
    m->setObjectName("EffectsMenu");
    m->setToolTipsVisible(true);
    m_repeatAction = item(m, tr("Repeat Last Effect"), QKeySequence(Qt::SHIFT | Qt::Key_R), this, [this] {
        if (m_session->lastEffect().isEmpty())
            statusBar()->showMessage(tr("No effect to repeat yet"), 4000);
        else
            m_session->repeatLastEffect();
    }, "RepeatEffect");
    m_repeatAdjustAction = item(m, tr("Repeat Last Effect with Changes..."), QKeySequence(Qt::CTRL | Qt::Key_R), this, [this] {
        const QString id = m_session->lastEffect();
        if (id.isEmpty()) {
            statusBar()->showMessage(tr("No effect to repeat yet"), 4000);
            return;
        }
        EffectDialog dlg(m_session, id, this);
        dlg.setValues(m_session->lastEffectValues());
        dlg.exec();
    }, "RepeatEffectAdjust");
    m->addSeparator();
    QAction *clipFx = m->addAction(tr("Edit Clip Effects in Effects Rack"), this, [this] {
        m_rack->setTarget(2);
        showPanel("RackDock");
    });
    clipFx->setObjectName("EditClipEffects");
    clipFx->setToolTip(tr("The clip's own effects, which run before its track's"));
    QAction *trackFx = m->addAction(tr("Edit Track Effects in Effects Rack"), this, [this] { showPanel("InspectorDock"); });
    trackFx->setObjectName("EditTrackEffects");
    connect(m, &QMenu::aboutToShow, this, [this, clipFx, trackFx] {
        const bool multi = m_session->isMultitrack();
        bool track = false;
        for (const MtTrack &t : m_project->tracks())
            track |= t.selected;
        clipFx->setEnabled(multi && !m_project->selectedClips().isEmpty());
        clipFx->setToolTip(clipFx->isEnabled() ? tr("The clip's own effects, which run before its track's")
                                               : tr("Select a clip in the Multitrack editor"));
        trackFx->setEnabled(multi && track);
        trackFx->setToolTip(trackFx->isEnabled() ? QString() : tr("Select a track in the Multitrack editor"));
    });
    m->addSeparator();
    auto str = [](const rust::String &x) { return QString::fromUtf8(x.data(), static_cast<qsizetype>(x.size())); };
    QString matchId;
    for (const af2::FxEntry &e : af2::fx_top_level()) {
        const QString id = str(e.id);
        const QString name = str(e.name);
        if (name == QLatin1String("Match Loudness")) {
            matchId = id;
            continue; // after Spectrum, as upstream's
        }
        QAction *a = nullptr;
        if (name == QLatin1String("Silence")) {
            a = m_silenceAction = item(m, tr("Silence"), {}, m_session, [this] { m_session->silence(); }, "Silence");
        } else {
            a = m->addAction(tr(name.toUtf8().constData()), this, [this, id] { runEffect(id); });
            a->setProperty("af2Cmd", name);
            a->setObjectName(name);
        }
        m_docActions << a;
    }
    {
        QMenu *gen = m->addMenu(tr("Generate"));
        gen->setObjectName("GenerateMenu");
        item(gen, tr("Noise..."), {}, this, [this] {
            noiseDialog()->show();
            noiseDialog()->raise();
        }, "GenerateNoise");
        item(gen, tr("Tones..."), {}, this, [this] {
            tonesDialog()->show();
            tonesDialog()->raise();
        }, "GenerateTones");
        // Upstream's generate_silence: five seconds at the cursor.
        item(gen, tr("Silence (5 s)"), {}, this, [this] {
            if (!m_session->isLoaded())
                m_session->newDocument(48000, 2);
            m_session->insertSilence(5.0);
        }, "GenerateSilence");
        // This program's own: silence as long as asked.
        m_insertSilenceAction = item(gen, tr("Insert Silence..."), {}, this, [this] { askInsertSilence(); });
        m_insertSilenceAction->setObjectName("InsertSilence");
        m_docActions << m_insertSilenceAction;
    }
    {
        QMenu *spec = m->addMenu(tr("Spectrum"));
        spec->setObjectName("SpectrumMenu");
        spec->setToolTipsVisible(true);
        Session *s = m_session;
        m_specActions << item(spec, tr("Play Selected Area"), {}, s, [s] { s->playSelectedArea(); });
        spec->addSeparator();
        for (const auto &[name, action] : kSpecEdits) {
            const int a = action;
            const QString undo = QString::fromLatin1(name);
            m_specActions << item(spec, tr(name), {}, s, [s, a, undo] { s->runSpectral(a, undo); });
        }
        for (QAction *a : std::as_const(m_specActions))
            a->setToolTip(tr("Make a spectral selection first (Box, Lasso or Brush Select)"));
        spec->addSeparator();
        QAction *spot = item(spec, tr("Spot Repair Tool"), {}, this,
                             [this] { m_editor->tools()->setTool(SpectralTools::SpotRepair); });
        spot->setToolTip(tr("Paint over a sound in the spectrum; it is repaired when you let go"));
        m_docActions << spot;
    }
    m->addSeparator();
    item(m, tr("Match Loudness"), {}, this, [this, matchId] { runEffect(matchId); }, "MatchLoudness");
    QAction *capture = item(m, tr("Capture Noise Print"), QKeySequence(Qt::SHIFT | Qt::Key_P), this, [this] {
        try {
            const rust::String msg = m_session->editor().noise_capture();
            statusBar()->showMessage(qs(msg), 6000);
        } catch (const rust::Error &e) {
            QMessageBox::information(this, tr("Capture Noise Print"), QString::fromUtf8(e.what()));
        }
    }, "CaptureNoisePrint");
    capture->setToolTip(tr("Learn the background noise from the selection (select only noise)"));
    m_docActions << capture;
    m_docActions << item(m, tr("Reduce Noise with Print..."), QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_P), this,
                         [this] { reduceNoiseWithPrint(); }, "ReduceNoise");
    {
        QAction *heal = notYet(m, tr("Auto Heal Selection"), QKeySequence(Qt::CTRL | Qt::Key_U));
        heal->setToolTip(tr(kAutoHealNote));
    }
    m->addSeparator();
    // Upstream's one effect list (fx_menu::effect_list): the search, the
    // categories, CLAP/VST3/VST2, Native (Rust), the Plug-In Manager.
    EffectMenu::fill(m, false, [this](const QString &id) { runEffect(id); });
    connect(m, &QMenu::aboutToShow, this, &MainWindow::updateMenuStates);
}

// --- Favorites -------------------------------------------------------------------------

void MainWindow::buildFavoritesMenu() {
    m_favoritesMenu = menuBar()->addMenu(tr("F&avorites"));
    m_favoritesMenu->setObjectName("FavoritesMenu");
    m_favoritesMenu->setToolTipsVisible(true);
    m_favoritesBar = addToolBar(tr("Favorites"));
    m_favoritesBar->setObjectName("FavoritesBar");
    m_favoritesBar->setToolTip(tr("Favorite effects: add one with ☆ in its window"));
    m_favoritesBar->hide();
    rebuildFavorites();
}

// --- View ------------------------------------------------------------------------------

void MainWindow::buildViewMenu() {
    m_viewMenu = menuBar()->addMenu(tr("&View"));
    QMenu *m = m_viewMenu;
    m->setObjectName("ViewMenu");
    m->setToolTipsVisible(true);
    WaveformEditor *e = m_editor;
    MultitrackEditor *mt = m_multi;
    Session *s = m_session;
    m_waveViewItem = item(m, tr("Waveform Editor"), QKeySequence(Qt::Key_9), this, [this] {
        m_session->setMultitrack(false);
        updateMenuStates();
    }, "WaveformView");
    m_multiViewItem = item(m, tr("Multitrack Editor"), QKeySequence(Qt::Key_0), this, [this] {
        m_session->setMultitrack(true);
        updateMenuStates();
    }, "MultitrackView");
    for (QAction *a : {m_waveViewItem, m_multiViewItem})
        a->setCheckable(true);
    m->addSeparator();
    m_spectralViewAction = m->addAction(tr("Spectral Display"));
    m_spectralViewAction->setObjectName("SpectralDisplay");
    m_spectralViewAction->setProperty("af2Cmd", QStringLiteral("ToggleSpectral"));
    m_spectralViewAction->setCheckable(true);
    m_spectralViewAction->setChecked(e->isSpectralVisible());
    connect(m_spectralViewAction, &QAction::toggled, e, &WaveformEditor::setSpectralVisible);
    // --- chrome: View > Show HUD, the level knob over the Waveform
    if (LevelHud *hud = e->levelHud()) {
        QAction *a = m->addAction(tr("Show HUD"));
        a->setObjectName("ShowLevelHud");
        a->setProperty("af2Cmd", QStringLiteral("ToggleLevelHud"));
        a->setToolTip(tr("The level knob floating over the Waveform editor"));
        a->setCheckable(true);
        a->setChecked(hud->isShownPref());
        connect(a, &QAction::toggled, hud, &LevelHud::setShownPref);
        connect(hud, &LevelHud::shownPrefChanged, a, &QAction::setChecked);
    }
    // --- end chrome
    m_zoomInAction = item(m, tr("Zoom In"), {}, e, [e, mt, s] { s->isMultitrack() ? mt->zoomIn() : e->zoomIn(); }, "ZoomIn");
    m_zoomInAction->setShortcuts({QKeySequence(Qt::Key_Equal), QKeySequence(Qt::Key_Plus)});
    m_zoomInAction->setIcon(Chrome::icon(Chrome::Glyph::Plus));
    m_zoomOutAction = item(m, tr("Zoom Out"), QKeySequence(Qt::Key_Minus), e,
                           [e, mt, s] { s->isMultitrack() ? mt->zoomOut() : e->zoomOut(); }, "ZoomOut");
    m_zoomOutAction->setIcon(Chrome::icon(Chrome::Glyph::Minus));
    // Upstream's zoom_session: the whole file, or the whole session.
    item(m, tr("Zoom to Session"), QKeySequence(Qt::Key_Backslash), e,
         [e, mt, s] { s->isMultitrack() ? mt->zoomFull() : e->zoomFull(); }, "ZoomSession");
    m_zoomSelAction = item(m, tr("Zoom to Selection"), {}, e,
                           [e, mt, s] { s->isMultitrack() ? mt->zoomToSelection() : e->zoomToSelection(); }, "ZoomSelection");
    m_zoomSelAction->setIcon(Chrome::icon(Chrome::Glyph::ZoomSel));
    m_zoomFullAction = item(m, tr("Zoom Out Full"), QKeySequence(Qt::Key_Bar), e,
                            [e, mt, s] { s->isMultitrack() ? mt->zoomFull() : e->zoomFull(); }, "ZoomFull");
    m_zoomFullAction->setIcon(Chrome::icon(Chrome::Glyph::ZoomFull));
    m_tallerAction = item(m, tr("Taller Tracks"), QKeySequence(Qt::ALT | Qt::Key_Equal), mt,
                          [mt] { mt->scaleTrackHeights(1.25); }, "ZoomInVertical");
    m_shorterAction = item(m, tr("Shorter Tracks"), QKeySequence(Qt::ALT | Qt::Key_Minus), mt,
                           [mt] { mt->scaleTrackHeights(0.8); }, "ZoomOutVertical");
    // The Waveform editor's amplitude zoom (this program's own, upstream's
    // zoom buttons): the same keys there, no menu items.
    m_waveOnly << (m_ampInAction = keyAction(QStringLiteral("View/Amplitude Zoom In"), tr("Amplitude Zoom In"),
                                             QKeySequence(Qt::ALT | Qt::Key_Equal), [e] { e->ampIn(); }));
    m_waveOnly << (m_ampOutAction = keyAction(QStringLiteral("View/Amplitude Zoom Out"), tr("Amplitude Zoom Out"),
                                              QKeySequence(Qt::ALT | Qt::Key_Minus), [e] { e->ampOut(); }));
    m_waveOnly << keyAction(QStringLiteral("View/Reset Amplitude Zoom"), tr("Reset Amplitude Zoom"), {}, [e] { e->ampReset(); });
    // mixing.rs view_items.
    m->addSeparator();
    auto lanesOf = [this](bool all) {
        if (!m_project->hasSession())
            return;
        const QList<MtTrack> ts = m_project->tracks();
        qint64 sel = -1;
        for (const MtTrack &t : ts)
            if (t.selected)
                sel = static_cast<qint64>(t.id);
        if (!all && sel >= 0) {
            m_project->showLanes(static_cast<quint64>(sel), !m_project->trackOptions(static_cast<quint64>(sel)).show_lanes);
            return;
        }
        // Upstream's toggle_all_lanes: off if any track shows its lanes,
        // else on everywhere.
        bool any = false;
        for (const MtTrack &t : ts)
            any |= m_project->trackOptions(t.id).show_lanes;
        for (const MtTrack &t : ts)
            if (m_project->trackOptions(t.id).show_lanes == any)
                m_project->showLanes(t.id, !any);
    };
    m_lanesAction = item(m, tr("Show/Hide Lanes (Selected Track)"), QKeySequence(Qt::Key_L), this,
                         [lanesOf] { lanesOf(false); }, "ToggleLanes");
    m_allLanesAction = item(m, tr("Show/Hide Lanes (All Tracks)"), QKeySequence(Qt::ALT | Qt::Key_L), this,
                            [lanesOf] { lanesOf(true); }, "ToggleAllLanes");
    {
        // Upstream's midi_velocity_lines: MIDI clips show their notes'
        // velocities, to drag.
        QAction *vel = m->addAction(tr("MIDI Velocity on Clips"));
        vel->setObjectName("MidiVelocityOnClips");
        vel->setCheckable(true);
        vel->setChecked(Prefs::midiVelocityLines());
        connect(vel, &QAction::triggered, this, [](bool on) { Prefs::setMidiVelocityLines(on); });
        connect(m, &QMenu::aboutToShow, vel, [vel] { vel->setChecked(Prefs::midiVelocityLines()); });
    }
    {
        QMenu *time = m->addMenu(tr("Time Display"));
        time->setObjectName("TimeDisplayMenu");
        auto *group = new QActionGroup(time);
        for (int f = Prefs::MinSec; f <= Prefs::Timecode; ++f) {
            QAction *a = time->addAction(Prefs::formatName(static_cast<Prefs::TimeFormat>(f)), this,
                                         [f] { Prefs::setTimeFormat(static_cast<Prefs::TimeFormat>(f)); });
            a->setCheckable(true);
            group->addAction(a);
        }
        connect(time, &QMenu::aboutToShow, this, [time] {
            const QList<QAction *> acts = time->actions();
            for (int f = 0; f < acts.size(); ++f)
                acts[f]->setChecked(f == Prefs::timeFormat());
        });
    }
    m_followAction = m->addAction(tr("Follow Playhead"));
    m_followAction->setObjectName("FollowPlayhead");
    m_followAction->setProperty("af2Cmd", QStringLiteral("FollowPlayhead"));
    m_followAction->setCheckable(true);
    m_followAction->setChecked(Prefs::followPlayhead());
    connect(m_followAction, &QAction::triggered, this, [](bool on) {
        QSettings().setValue("prefs/followPlayhead", on);
        Prefs::instance()->notify();
    });
    m->addSeparator();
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
    // --- Theme pointers (src/chrome/Pointers): the theme's own mouse pointers.
    QAction *pointers = m->addAction(tr("Theme Pointers"));
    pointers->setObjectName("ThemePointers");
    pointers->setCheckable(true);
    pointers->setChecked(Pointers::enabled());
    pointers->setToolTip(tr("Draw the theme's own mouse pointers. Turn off if the pointer trails behind on this device."));
    connect(pointers, &QAction::toggled, this, [](bool on) { Pointers::setEnabled(on); });
    // --- Theme Colors (upstream's ui.rs): your own hues for the theme in
    // use, its main light, second light and base tint; the theme keeps
    // its own look, only the colours turn. Kept per theme.
    {
        QMenu *colors = m->addMenu(tr("Theme Colors"));
        colors->setObjectName("ThemeColorsMenu");
        auto *box = new QWidget(colors);
        box->setObjectName("ThemeColorsBox");
        auto *col = new QVBoxLayout(box);
        col->setContentsMargins(10, 6, 10, 6);
        auto *head = new QLabel(box);
        head->setObjectName("ThemeColorsHead");
        QFont small = head->font();
        small.setPointSizeF(small.pointSizeF() * 0.85);
        head->setFont(small);
        head->setForegroundRole(QPalette::PlaceholderText);
        col->addWidget(head);
        struct Row {
            const char *label;
            double sat, val;
        };
        static const Row rows[] = {{QT_TR_NOOP("Main light"), 1.0, 1.0},
                                   {QT_TR_NOOP("Second light"), 0.82, 1.0},
                                   {QT_TR_NOOP("Base tint"), 0.6, 0.35}};
        QList<QSlider *> sliders;
        QList<QLabel *> swatches;
        auto *grid = new QGridLayout;
        for (int i = 0; i < 3; ++i) {
            auto *sw = new QLabel(box);
            sw->setFixedSize(14, 14);
            auto *sl = new QSlider(Qt::Horizontal, box);
            sl->setObjectName(QStringLiteral("ThemeHue%1").arg(i));
            sl->setRange(0, 359);
            sl->setMinimumWidth(160);
            auto *val = new QLabel(box);
            val->setMinimumWidth(34);
            grid->addWidget(sw, i, 0);
            grid->addWidget(sl, i, 1);
            grid->addWidget(val, i, 2);
            grid->addWidget(new QLabel(tr(rows[i].label), box), i, 3);
            connect(sl, &QSlider::valueChanged, val, [val](int v) { val->setText(QStringLiteral("%1°").arg(v)); });
            connect(sl, &QSlider::valueChanged, sw, [sw, r = rows[i]](int v) {
                sw->setStyleSheet(QStringLiteral("background:%1;border-radius:2px")
                                      .arg(QColor::fromHsvF(v / 360.0, r.sat, r.val).name()));
            });
            sliders << sl;
            swatches << sw;
        }
        col->addLayout(grid);
        // The sliders show at once; the theme is put together again once
        // they rest a moment.
        auto *rest = new QTimer(box);
        rest->setSingleShot(true);
        rest->setInterval(60);
        connect(rest, &QTimer::timeout, this, [sliders] {
            Theme::instance()->setHues({double(sliders[0]->value()), double(sliders[1]->value()), double(sliders[2]->value())});
        });
        bool *filling = new bool(false);
        connect(box, &QObject::destroyed, [filling] { delete filling; });
        for (QSlider *sl : sliders)
            connect(sl, &QSlider::valueChanged, rest, [rest, filling] {
                if (!*filling)
                    rest->start();
            });
        auto fill = [head, sliders, filling] {
            const QList<double> h = Theme::instance()->hues();
            head->setText(tr("Your own hues for %1").arg(Theme::instance()->current()));
            *filling = true;
            for (int i = 0; i < 3 && i < h.size(); ++i)
                sliders[i]->setValue(qRound(h[i]) % 360);
            *filling = false;
        };
        auto *presets = new QHBoxLayout;
        static const struct {
            const char *name;
            double p, s, u;
        } kPresets[] = {{QT_TR_NOOP("Ice"), 187, 325, 228},
                        {QT_TR_NOOP("Toxic"), 105, 285, 150},
                        {QT_TR_NOOP("Ember"), 22, 350, 15},
                        {QT_TR_NOOP("Ultraviolet"), 275, 190, 260},
                        {QT_TR_NOOP("Gold"), 45, 200, 220}};
        for (const auto &pr : kPresets) {
            auto *b = new QToolButton(box);
            b->setText(tr(pr.name));
            b->setObjectName(QStringLiteral("ThemeHuePreset:%1").arg(QLatin1String(pr.name)));
            b->setAutoRaise(true);
            connect(b, &QToolButton::clicked, this, [pr, fill] {
                Theme::instance()->setHues({pr.p, pr.s, pr.u});
                fill();
            });
            presets->addWidget(b);
        }
        presets->addStretch();
        col->addLayout(presets);
        auto *wa = new QWidgetAction(colors);
        wa->setDefaultWidget(box);
        colors->addAction(wa);
        QAction *back = colors->addAction(tr("Back to the theme's own colors"), this,
                                          [] { Theme::instance()->setHues({}); });
        back->setObjectName("ThemeHuesBack");
        connect(colors, &QMenu::aboutToShow, colors, [colors, back, fill] {
            bool own = false;
            Theme::instance()->hues(&own);
            back->setEnabled(own);
            fill();
            Q_UNUSED(colors);
        });
        // The System theme has the desktop's colours, not hues of its own.
        auto avail = [colors] {
            const bool system = Theme::instance()->colors().system;
            colors->menuAction()->setEnabled(!system);
            colors->menuAction()->setToolTip(system ? tr("The System theme follows your desktop's colors") : QString());
        };
        avail();
        connect(Theme::instance(), &Theme::changed, colors, avail);
    }
    // --- end Theme Colors
    // Themes: listed when shown (the user's own files come and go).
    QMenu *themes = m->addMenu(tr("Theme"));
    themes->setObjectName("ThemeMenu");
    themes->setToolTipsVisible(true);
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
            a->setToolTip(t.author == QLatin1String("Audiform") ? tr("From the original Audiform") : t.author);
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
        themes->addAction(tr("Save Current Theme As..."), this, [this, th] {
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
        // The list is read from the themes folder each time it opens.
        themes->addAction(tr("Reload Themes"), this,
                          [this] { statusBar()->showMessage(tr("Themes reloaded from the themes folder."), 4000); });
        // This program's own theme files: import one, open the folder.
        themes->addAction(tr("Import Theme..."), this, [this, th] {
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
        // Upstream's live theme tuning (sliders and switches in this menu):
        // not here yet.
        for (const char *name : {QT_TR_NOOP("Glow"), QT_TR_NOOP("Rounding"), QT_TR_NOOP("Text size")})
            notYet(themes, tr(name));
        themes->addSection(tr("HUD"));
        for (const char *name : {QT_TR_NOOP("Grid"), QT_TR_NOOP("Glass"), QT_TR_NOOP("Corner cut"),
                                 QT_TR_NOOP("Scan lines"), QT_TR_NOOP("Motion"), QT_TR_NOOP("Reacts to music")})
            notYet(themes, tr(name));
        for (const char *name : {QT_TR_NOOP("Corner brackets"), QT_TR_NOOP("Boot sequence")})
            notYet(themes, tr(name))->setCheckable(true);
    });
    // The theme chrome's clock hears the output (its beat flash).
    connect(m_session, &Session::levels, ChromeFx::instance(),
            [](float l, float r) { ChromeFx::instance()->feed(std::max(l, r)); });
    connect(Theme::instance(), &Theme::changed, this, [this] {
        // Views with cached pictures redraw in the new colours.
        for (QWidget *w : findChildren<QWidget *>())
            w->update();
    });
    connect(m, &QMenu::aboutToShow, this, &MainWindow::updateMenuStates);

    m_toolBar->addAction(m_zoomInAction);
    m_toolBar->addAction(m_zoomOutAction);
    m_toolBar->addAction(m_zoomFullAction);
    m_toolBar->addSeparator();
}

// --- Window ----------------------------------------------------------------------------

void MainWindow::buildWindowMenu() {
    // Upstream's Window menu: each panel (Tab::ALL) brought up where it
    // is, then Reset Layout (the workspace's own arrangement).
    QMenu *m = menuBar()->addMenu(tr("&Window"));
    m->setObjectName("WindowMenu");
    for (const auto &tab : kWindowTabs) {
        const QString what = QString::fromLatin1(tab[1]);
        QAction *a = m->addAction(tr(tab[0]), this, [this, what] {
            if (what == QLatin1String(":editor"))
                m_center->setCurrentIndex(0);
            else if (what == QLatin1String(":mixer"))
                showCenterTab(m_mixer, true, true);
            else if (what == QLatin1String(":piano"))
                showCenterTab(m_pianoRoll, true, true);
            else if (what == QLatin1String(":favorites"))
                m_favoritesBar->show();
            else
                showPanel(what.toLatin1().constData());
        });
        a->setObjectName(QStringLiteral("Window:") + QLatin1String(tab[0]));
    }
    m->addSeparator();
    item(m, tr("Reset Layout"), {}, this, [this] {
        applyWorkspace(QSettings().value("workspace/current", QStringLiteral("Music")).toString(), true);
    }, "ResetLayout");
}

// --- The transport's actions ----------------------------------------------------------

void MainWindow::buildTransportActions() {
    // Upstream has no Transport menu: these are the buttons under the
    // editor (and Pause and Loop Playback in the Multitrack menu). Their
    // keys work anywhere; Keyboard Shortcuts lists them under Transport.
    Session *s = m_session;
    m_playAction = keyAction(QStringLiteral("Transport/Play"), tr("&Play"), QKeySequence(Qt::Key_Space), [this] {
        m_playAction->setChecked(m_session->isPlaying());
        m_session->togglePlay();
    });
    m_playAction->setIcon(Chrome::icon(Chrome::Glyph::Play));
    m_playAction->setCheckable(true);
    m_playAction->setShortcutContext(Qt::ApplicationShortcut);
    m_playAction->setProperty("af2Cmd", QStringLiteral("PlayStop"));
    m_stopAction = keyAction(QStringLiteral("Transport/Stop"), tr("S&top"), {}, [this] {
        if (m_session->isPlaying() || m_session->isRecording() || m_session->isPaused())
            m_session->stop();
    });
    m_stopAction->setIcon(Chrome::icon(Chrome::Glyph::Stop));
    m_stopAction->setObjectName("Stop");
    // --- p2-trans: upstream's toggle_pause: the playhead and start marker
    // stay; Pause or Play continues. Lit while paused.
    m_pauseAction = keyAction(QStringLiteral("Transport/Pause"), tr("P&ause"), {}, [this] {
        m_session->togglePause();
        m_pauseAction->setChecked(m_session->isPaused());
    });
    m_pauseAction->setIcon(Chrome::icon(Chrome::Glyph::Pause));
    m_pauseAction->setCheckable(true);
    m_pauseAction->setToolTip(tr("Pause: the playhead and start marker stay; Pause or Play continues"));
    m_pauseAction->setObjectName("Pause");
    m_pauseAction->setProperty("af2Cmd", QStringLiteral("Pause"));
    connect(m_session, &Session::playingChanged, m_pauseAction, [this] {
        m_pauseAction->setChecked(m_session->isPaused());
        updateMenuStates();
    });
    // --- end p2-trans
    m_recordAction = keyAction(QStringLiteral("Transport/Record"), tr("&Record"), QKeySequence(Qt::SHIFT | Qt::Key_Space), [this] {
        m_recordAction->setChecked(m_session->isRecording());
        m_session->toggleRecord();
    });
    m_recordAction->setIcon(Chrome::icon(Chrome::Glyph::Record));
    m_recordAction->setObjectName("Record");
    m_recordAction->setProperty("af2Cmd", QStringLiteral("Record"));
    m_recordAction->setCheckable(true);
    m_recordAction->setShortcutContext(Qt::ApplicationShortcut);
    m_recordAction->setToolTip(tr("Record into the open file at the cursor, or onto the armed tracks in the Multitrack"));
    connect(m_session, &Session::recordingChanged, m_recordAction, &QAction::setChecked);
    // The record source: the menu on the arrow beside Record.
    auto *source = new QMenu(tr("Record Source"), this);
    source->setObjectName("RecordSourceMenu");
    m_recSourceMenu = source;
    connect(source, &QMenu::aboutToShow, this, [this, source] {
        // Listed when shown (devices and applications come and go).
        source->clear();
        const QString current = qs(m_session->editor().rec_default_line());
        QHash<QString, QMenu *> groups;
        auto *group = new QActionGroup(source);
        for (const af2::RecSource &r : af2::rec_sources()) {
            const QString g = qs(r.group), line = qs(r.line);
            QMenu *into = source;
            if (g != tr("Inputs") && g != tr("System audio")) {
                into = groups.value(g);
                if (!into)
                    groups.insert(g, into = source->addMenu(g));
            }
            QAction *a = into->addAction(qs(r.label), this, [this, line] {
                const QByteArray b = line.toUtf8();
                m_session->editor().rec_set_default(rs(b));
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
            m_session->editor().rec_set_default(rs(saved));
    }
    m_loopAction = keyAction(QStringLiteral("Transport/Loop Playback"), tr("Loop Playback"),
                             QKeySequence(Qt::CTRL | Qt::Key_L), [] {});
    m_loopAction->setIcon(Chrome::icon(Chrome::Glyph::Loop));
    m_loopAction->setObjectName("LoopPlayback");
    m_loopAction->setProperty("af2Cmd", QStringLiteral("Loop"));
    m_loopAction->setCheckable(true);
    connect(m_loopAction, &QAction::toggled, s, &Session::setLooping);
    Project *pr = m_project;
    m_toStartAction = keyAction(QStringLiteral("Transport/Go to Start"), tr("Go to &Start"), QKeySequence(Qt::Key_Home),
                                [s, pr] { s->isMultitrack() ? pr->setCursor(0.0) : s->setCursor(0.0); });
    m_toStartAction->setIcon(Chrome::icon(Chrome::Glyph::ToStart));
    m_toStartAction->setProperty("af2Cmd", QStringLiteral("ToStart"));
    // Rewind and Fast Forward: the cursor a few seconds back or on.
    auto nudge = [s, pr](double dt) {
        if (s->isMultitrack()) {
            pr->setCursor(std::clamp(pr->cursor() + dt, 0.0, std::max(0.0, pr->duration())));
        } else if (s->isLoaded()) {
            s->setCursor(std::clamp(s->cursor() + dt, 0.0, s->duration()));
        }
    };
    m_rewindAction = keyAction(QStringLiteral("Transport/Rewind"), tr("Re&wind"), {}, [nudge] { nudge(-kNudgeSecs); });
    m_rewindAction->setIcon(Chrome::icon(Chrome::Glyph::Rewind));
    m_forwardAction =
        keyAction(QStringLiteral("Transport/Fast Forward"), tr("&Fast Forward"), {}, [nudge] { nudge(kNudgeSecs); });
    m_forwardAction->setIcon(Chrome::icon(Chrome::Glyph::Forward));
    m_toEndAction = keyAction(QStringLiteral("Transport/Go to End"), tr("Go to &End"), QKeySequence(Qt::Key_End), [s, pr] {
        s->isMultitrack() ? pr->setCursor(pr->duration()) : s->setCursor(s->duration());
    });
    m_toEndAction->setIcon(Chrome::icon(Chrome::Glyph::ToEnd));
    m_toEndAction->setProperty("af2Cmd", QStringLiteral("ToEnd"));

    m_toolBar->addAction(m_toStartAction);
    m_toolBar->addAction(m_playAction);
    m_toolBar->addAction(m_recordAction);
    m_toolBar->addAction(m_toEndAction);
    m_toolBar->addAction(m_loopAction);
}

// --- Enabled and ticked ------------------------------------------------------------------

void MainWindow::updateMenuStates() {
    // Called when a menu opens and when what they hang on changes (their
    // keys follow the same rules).
    if (!m_waveViewItem)
        return; // still building
    const bool multi = m_session->isMultitrack();
    const bool hasSession = m_project->hasSession();
    const bool doc = m_session->isLoaded();
    // File
    m_saveAsAction->setEnabled(multi || doc);
    m_saveAsAction->setToolTip(multi ? tr("Saves the session under a new name")
                                     : tr("Saves the open file under a new name or format"));
    m_saveSelectionAction->setEnabled(!multi && doc && m_session->hasSelection());
    m_closeFileAction->setEnabled(doc);
    m_closeAllFilesAction->setEnabled(m_session->documentCount() > 0);
    m_closeSessionAction->setEnabled(hasSession && (m_project->sessionCount() > 1 || !m_project->tracks().isEmpty() ||
                                                    !m_project->path().isEmpty() || m_project->isDirty()));
    m_collectAction->setEnabled(hasSession && !m_project->path().isEmpty());
    m_collectAction->setToolTip(m_collectAction->isEnabled() ? tr("Copy every file the session uses into its folder")
                                                             : tr("Save the session first"));
    m_showInFmAction->setEnabled(!(multi ? m_project->path() : m_session->path()).isEmpty());
    // Effects
    const QString last = m_session->lastEffect();
    if (last.isEmpty()) {
        m_repeatAction->setText(tr("Repeat Last Effect"));
        m_repeatAdjustAction->setText(tr("Repeat Last Effect with Changes..."));
    } else {
        const QByteArray b = last.toUtf8();
        const QString name = tr(qs(af2::fx_name(rs(b))).toUtf8().constData());
        m_repeatAction->setText(tr("Repeat %1").arg(name));
        m_repeatAdjustAction->setText(tr("Repeat %1 with Changes...").arg(name));
    }
    m_repeatAction->setEnabled(!last.isEmpty());
    m_repeatAdjustAction->setEnabled(!last.isEmpty());
    for (QAction *a : std::as_const(m_docActions)) {
        a->setEnabled(doc);
        if (!doc)
            a->setToolTip(tr(kNoDoc));
    }
    // Multitrack
    bool track = false;
    for (const MtTrack &t : m_project->tracks())
        track |= t.selected;
    const bool clips = hasSession && !m_project->selectedClips().isEmpty();
    for (QAction *a : std::as_const(m_trackActions))
        a->setEnabled(track);
    for (QAction *a : std::as_const(m_clipActions))
        a->setEnabled(clips);
    for (QAction *a : std::as_const(m_sessionSelActions))
        a->setEnabled(hasSession && m_project->hasSelection());
    m_dupClipsAction->setEnabled(clips);
    if (auto *files = findChild<FilesPanel *>())
        m_insertSelFilesAction->setEnabled(!files->list()->selectedItems().isEmpty());
    m_pauseItem->setEnabled(m_session->isPlaying() || m_session->isPaused());
    m_pauseItem->setChecked(m_session->isPaused());
    m_normalItem->setChecked(!m_session->isLooping() && !m_session->isSkipping());
    if (m_loopAction->isChecked() != m_session->isLooping()) {
        const QSignalBlocker block(m_loopAction);
        m_loopAction->setChecked(m_session->isLooping());
    }
    m_skipItem->setChecked(m_session->isSkipping());
    m_stopAtSelItem->setChecked(Prefs::stopAtSelectionEnd());
    m_returnItem->setChecked(Prefs::returnOnStop());
    // View
    m_waveViewItem->setChecked(!multi);
    m_multiViewItem->setChecked(multi);
    m_spectralViewAction->setVisible(doc);
    m_spectralViewAction->setChecked(m_editor->isSpectralVisible());
    m_zoomSelAction->setEnabled(multi ? m_project->hasSelection() : m_session->hasSelection());
    for (QAction *a : {m_tallerAction, m_shorterAction, m_lanesAction, m_allLanesAction})
        a->setEnabled(multi);
    m_followAction->setChecked(Prefs::followPlayhead());
}
