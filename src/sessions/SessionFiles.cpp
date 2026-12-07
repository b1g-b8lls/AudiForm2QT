// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.
// Adapted from AudiForm 2's app/src/sessions.rs (Restore From Backup),
// app/src/archive.rs (Export Session Audio, session archives),
// app/src/linked.rs (session clips), app/src/session_save.rs (the .otio
// copy), app/src/new_dialogs.rs (New Multitrack Session) and
// app/src/ui.rs (the File menu's templates).
#include "SessionFiles.h"

#include <QAction>
#include <QApplication>
#include <QDesktopServices>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QMenu>
#include <QMessageBox>
#include <QProgressDialog>
#include <QSettings>
#include <QStandardPaths>
#include <QTimer>
#include <QUrl>

#include "MainWindow.h"
#include "Project.h"
#include "Session.h"
#include "SessionDialogs.h"

#include <algorithm> // --- p2-sess // --- end p2-sess

namespace {
QString qs(const rust::String &s) { return QString::fromUtf8(s.data(), static_cast<qsizetype>(s.size())); }

// A rust::Str over a QByteArray kept alive by the caller.
rust::Str rs(const QByteArray &b) { return rust::Str(b.constData(), static_cast<size_t>(b.size())); }

// Where session folders go first (upstream's default_sessions_folder:
// Documents/AudiForm 2/Sessions).
QString defaultSessionsFolder() {
    return QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation) + QStringLiteral("/AudiForm 2/Sessions");
}
} // namespace

SessionFiles::SessionFiles(MainWindow *window)
    : QObject(window), m_window(window), m_project(window->project()), m_session(window->session()),
      m_timer(new QTimer(this)) {
    setObjectName("SessionFiles");
    m_timer->setInterval(150);
    connect(m_timer, &QTimer::timeout, this, &SessionFiles::poll);
    // Session clips whose session was saved since render again when this
    // session comes in front or the window comes back into focus.
    connect(m_project, &Project::loaded, this, [this] {
        showNotes();
        checkLinked();
    });
    connect(qApp, &QApplication::applicationStateChanged, this, [this](Qt::ApplicationState s) {
        if (s == Qt::ApplicationActive)
            checkLinked();
    });
    connect(this, &SessionFiles::toast, m_project, &Project::message);
}

SessionFiles *SessionFiles::of(MainWindow *window) {
    if (auto *f = window->findChild<SessionFiles *>(QStringLiteral("SessionFiles"), Qt::FindDirectChildrenOnly))
        return f;
    return new SessionFiles(window);
}

SessionFiles *SessionFiles::forWidget(QWidget *w) {
    auto *mw = w ? qobject_cast<MainWindow *>(w->window()) : nullptr;
    return mw ? of(mw) : nullptr;
}

QAction *SessionFiles::addRestore(QMenu *m) {
    QAction *a = m->addAction(tr("Restore From Backup..."), this, [this] { restoreFromBackup(); });
    a->setObjectName("RestoreBackup");
    a->setProperty("af2Cmd", QStringLiteral("RestoreBackup"));
    // Only a saved session has backups (upstream: "Save the session first").
    auto sync = [this, a] {
        a->setEnabled(!m_project->path().isEmpty());
        a->setToolTip(a->isEnabled() ? tr("Open one of the session's backups as a new session") : tr("Save the session first"));
    };
    sync();
    connect(m, &QMenu::aboutToShow, a, sync);
    connect(m_project, &Project::loaded, a, sync); // (its key too)
    return a;
}

QAction *SessionFiles::addExportAudio(QMenu *m) {
    QAction *audio = m->addAction(tr("Export Session Audio..."), this, [this] { exportSessionAudio(); });
    audio->setObjectName("ExportSessionAudio");
    audio->setProperty("af2Cmd", QStringLiteral("ExportSessionAudio"));
    audio->setToolTip(tr("The recordings and imported files, and each track with or without effects, as files; or a "
                         "small one-file copy to send"));
    return audio;
}

QAction *SessionFiles::addExportOtio(QMenu *m, const QString &text) {
    QAction *otio = m->addAction(text, this, [this] { exportOtio(); });
    otio->setObjectName("ExportOtio");
    otio->setProperty("af2Cmd", QStringLiteral("ExportOtio"));
    otio->setToolTip(tr("A copy of the session for Kdenlive, Resolve and other video editors: clips, gaps and markers"));
    return otio;
}

QMenu *SessionFiles::addTemplatesMenu(QMenu *m) {
    QMenu *sub = m->addMenu(tr("New Session from Template"));
    sub->setObjectName("NewSessionFromTemplate");
    // Listed again each time it opens: one saved a moment ago is there.
    connect(sub, &QMenu::aboutToShow, this, [this, sub] {
        sub->clear();
        const rust::Vec<rust::String> list = m_session->editor().sess_templates();
        if (list.empty())
            sub->addAction(tr("No templates yet: File > Save as Session Template."))->setEnabled(false);
        for (const rust::String &t : list) {
            const QString path = qs(t);
            QAction *a = sub->addAction(QFileInfo(path).completeBaseName(), this, [this, path] { newSession(path); });
            a->setData(path);
        }
        sub->addSeparator();
        sub->addAction(tr("Open Templates Folder"), this, [this] {
            QDesktopServices::openUrl(QUrl::fromLocalFile(qs(m_session->editor().sess_templates_dir())));
        });
    });
    return sub;
}

QAction *SessionFiles::addSaveTemplate(QMenu *m) {
    QAction *a = m->addAction(tr("Save as Session Template..."), this, [this] { saveTemplate(); });
    a->setObjectName("SaveSessionTemplate");
    return a;
}

QAction *SessionFiles::addInsertSessionClip(QMenu *m) {
    QAction *a = m->addAction(tr("Insert Session as Clip…"), this, [this] { insertSessionClipDialog(); });
    a->setObjectName("InsertSessionClip");
    a->setProperty("af2Cmd", QStringLiteral("InsertSessionClip"));
    a->setToolTip(tr("Another session's whole mix as one clip, at the playhead on the picked track. It follows that "
                     "session's saves."));
    return a;
}

void SessionFiles::error(const QString &text) {
    QMessageBox::warning(m_window, QApplication::applicationDisplayName(), text);
}

void SessionFiles::showNotes() {
    for (const rust::String &n : m_session->editor().sess_take_notes())
        error(qs(n));
}

// --- New Multitrack Session (new_dialogs.rs) -------------------------------------

void SessionFiles::newSession(const QString &templ) {
    QSettings s;
    NewSessionDialog::Choices start;
    start.templ = templ;
    start.folder = s.value("newSession/folder", defaultSessionsFolder()).toString();
    // 0 (the old "the device's rate" default) starts at 48 kHz now.
    start.rate = s.value("newSession/rate", 48000).toInt();
    if (start.rate == 0)
        start.rate = 48000;
    start.bits = s.value("newSession/bits", 24).toInt();
    start.mix = s.value("newSession/mix", QStringLiteral("2.0")).toString();
    // A free name: not an open session's, nor a folder there already.
    QStringList taken;
    for (int i = 0; i < m_project->sessionCount(); ++i)
        taken << m_project->sessionTitle(i);
    const QString base = QStringLiteral("Untitled Session");
    start.name = base;
    for (int n = 2; taken.contains(start.name); ++n)
        start.name = QStringLiteral("%1 %2").arg(base).arg(n);
    for (int k = 2; QFileInfo::exists(QDir(start.folder).filePath(start.name)); ++k)
        start.name = QStringLiteral("Untitled Session %1").arg(k);
    QList<int> rates;
    for (uint32_t r : m_session->editor().sess_sample_rates())
        rates << static_cast<int>(r);
    QStringList mixes, templates;
    for (const rust::String &m : m_session->editor().sess_mix_layouts())
        mixes << qs(m);
    for (const rust::String &t : m_session->editor().sess_templates())
        templates << qs(t);
    NewSessionDialog dlg(start, rates, mixes, templates, m_window);
    if (dlg.exec() != QDialog::Accepted)
        return;
    const NewSessionDialog::Choices c = dlg.choices();
    s.setValue("newSession/folder", c.folder);
    s.setValue("newSession/rate", c.rate);
    s.setValue("newSession/bits", c.bits);
    s.setValue("newSession/mix", c.mix);
    // In the format Settings > Session Media says new sessions save as.
    const QString ext = s.value("prefs/onefile", false).toBool() ? QStringLiteral("audpack") : QStringLiteral("audfrm");
    const QByteArray n = c.name.toUtf8(), f = c.folder.toUtf8(), t = c.templ.toUtf8(), m = c.mix.toUtf8(),
                     e = ext.toUtf8();
    QString file, problem;
    try {
        file = qs(m_session->editor().sess_new_session(rs(n), rs(f), rs(t), static_cast<uint32_t>(c.rate),
                                                       static_cast<uint16_t>(c.bits), rs(m), rs(e)));
    } catch (const rust::Error &x) {
        problem = QString::fromUtf8(x.what());
    }
    m_session->setMultitrack(true);
    m_session->multitrackOpened();
    Q_EMIT m_project->loaded();
    m_project->notifyEdited();
    if (!problem.isEmpty()) {
        error(problem);
        return;
    }
    QString err;
    if (!m_project->save(file, &err))
        error(err);
    else
        QSettings().setValue("files/lastSessionDir", QFileInfo(file).absolutePath());
}

// --- Save as Session Template (sessions.rs) -------------------------------------

void SessionFiles::saveTemplate() {
    if (!m_project->hasSession()) // --- menus: upstream always has one; made by showing the Multitrack
        m_session->setMultitrack(true);
    if (!m_project->hasSession())
        return;
    // As upstream asks: a save dialog in the templates folder, the
    // session's name given; saving over a template asks first.
    const QString dir = qs(m_session->editor().sess_templates_dir());
    QFileDialog dlg(m_window, tr("Save as Session Template..."), dir, tr("Session template") + QStringLiteral(" (*.audfrm)"));
    dlg.setObjectName("SaveTemplateDialog");
    dlg.setAcceptMode(QFileDialog::AcceptSave);
    dlg.setDefaultSuffix(QStringLiteral("audfrm"));
    dlg.selectFile(m_project->name() + QStringLiteral(".audfrm"));
    if (dlg.exec() != QDialog::Accepted || dlg.selectedFiles().isEmpty())
        return;
    QString path = dlg.selectedFiles().constFirst();
    if (QFileInfo(path).suffix().compare(QLatin1String("audfrm"), Qt::CaseInsensitive) != 0)
        path += QStringLiteral(".audfrm");
    const QByteArray b = path.toUtf8();
    try {
        Q_EMIT toast(qs(m_session->editor().sess_save_template(rs(b))));
    } catch (const rust::Error &x) {
        error(QString::fromUtf8(x.what()));
    }
}

// --- Restore From Backup (sessions.rs) -------------------------------------------

void SessionFiles::restoreFromBackup() {
    const QString file = m_project->path();
    if (file.isEmpty()) {
        Q_EMIT toast(tr("Save the session first"));
        return;
    }
    QList<RestoreBackupDialog::Entry> list;
    for (const af2::BackupInfo &b : m_session->editor().sess_backups())
        list << RestoreBackupDialog::Entry{qs(b.path), qs(b.stamp), qs(b.size), b.pack};
    RestoreBackupDialog dlg(file, list, m_window);
    if (dlg.exec() != QDialog::Accepted || dlg.chosen().isEmpty())
        return;
    const QByteArray b = dlg.chosen().toUtf8();
    af2::SessionSummary sum;
    try {
        sum = m_session->editor().sess_restore_backup(rs(b));
    } catch (const rust::Error &x) {
        error(QString::fromUtf8(x.what()));
        return;
    }
    m_session->multitrackOpened();
    Q_EMIT m_project->loaded();
    m_project->notifyEdited();
    Q_EMIT toast(tr("Opened the backup from %1 UTC as a new session: save it where you like").arg(qs(sum.notice)));
    if (sum.missing_media > 0)
        error(tr("%1 media file(s) could not be found.").arg(sum.missing_media));
}

// --- Export Session Audio and archives (archive.rs) -----------------------------

void SessionFiles::exportSessionAudio() {
    if (!m_project->hasSession()) // --- menus: upstream always has one; made by showing the Multitrack
        m_session->setMultitrack(true);
    if (!m_project->hasSession())
        return;
    af2::Editor &ed = m_session->editor();
    // Where an export goes first: the session's folder, else where sessions
    // were last saved, else home.
    QString folder = property("exportFolder").toString();
    if (folder.isEmpty()) {
        const QString path = m_project->path();
        folder = !path.isEmpty() ? QFileInfo(path).absolutePath()
                                 : QSettings().value("files/lastSessionDir", QDir::homePath()).toString();
        if (!QFileInfo(folder).isDir())
            folder = QDir::homePath();
    }
    const bool busy = isJobRunning(0) || isJobRunning(1);
    ExportSessionAudioDialog dlg(ed.sess_archive_choices(), ed.sess_archive_counts(), folder, busy, m_window);
    const int r = dlg.exec();
    const af2::ArchiveChoices c = dlg.choices();
    ed.sess_set_archive_choices(c);
    setProperty("exportFolder", dlg.folder());
    if (r != QDialog::Accepted)
        return;
    const QByteArray dir = dlg.folder().toUtf8();
    if (c.media || c.dry || c.wet) {
        try {
            ed.sess_export_audio_start(c, rs(dir));
        } catch (const rust::Error &x) {
            error(QString::fromUtf8(x.what()));
        }
    }
    if (c.archive) {
        const QString name = qs(ed.sess_archive_counts().name);
        const QByteArray out = QDir(dlg.folder()).filePath(name + QStringLiteral(".audarc")).toUtf8();
        try {
            ed.sess_archive_start(c, rs(out));
        } catch (const rust::Error &x) {
            error(QString::fromUtf8(x.what()));
        }
    }
    startPolling();
}

bool SessionFiles::isJobRunning(int kind) const { return m_progress[kind & 1] != nullptr; }

void SessionFiles::startPolling() {
    if (!m_timer->isActive())
        m_timer->start();
    poll();
}

void SessionFiles::poll() {
    pollJob(0);
    pollJob(1);
    const af2::LinkedPoll lp = m_session->editor().sess_linked_poll();
    for (const rust::String &t : lp.toasts)
        Q_EMIT toast(qs(t));
    for (const rust::String &e : lp.errors)
        error(qs(e));
    if (lp.changed) {
        // The mix files open alongside. A clip placed brings the Multitrack
        // forward; an update leaves the Waveform editor in front if it is.
        if (m_session->editor().is_multitrack())
            m_session->multitrackOpened();
        else
            m_session->refreshAll();
        m_project->notifyEdited();
    }
    if (!lp.busy && !m_progress[0] && !m_progress[1])
        m_timer->stop();
}

void SessionFiles::pollJob(int kind) {
    const af2::JobState j = m_session->editor().sess_job_poll(static_cast<uint8_t>(kind));
    if (j.running) {
        if (!m_progress[kind]) {
            // Upstream's progress windows: "Exporting Session Audio", and the
            // export job's "Archiving <name>", each with Cancel.
            auto *p = new QProgressDialog(kind == 0 ? tr("Exporting Session Audio") : qs(j.label), tr("Cancel"), 0, 1000,
                                          m_window);
            p->setObjectName(kind == 0 ? "ExportSessionAudioProgress" : "ArchiveProgress");
            p->setWindowTitle(kind == 0 ? tr("Exporting Session Audio") : tr("Export Session Audio"));
            p->setAttribute(Qt::WA_DeleteOnClose);
            p->setAutoClose(false);
            p->setAutoReset(false);
            p->setMinimumDuration(0);
            connect(p, &QProgressDialog::canceled, this,
                    [this, kind] { m_session->editor().sess_job_cancel(static_cast<uint8_t>(kind)); });
            m_progress[kind] = p;
            p->show();
        }
        m_progress[kind]->setValue(static_cast<int>(j.fraction * 1000));
        return;
    }
    if (m_progress[kind]) {
        m_progress[kind]->blockSignals(true);
        m_progress[kind]->close();
        m_progress[kind] = nullptr;
    }
    if (!j.finished)
        return;
    if (j.ok)
        Q_EMIT toast(qs(j.message));
    else if (j.cancelled)
        Q_EMIT toast(tr("Export cancelled."));
    else
        error(qs(j.message));
}

QString SessionFiles::unpackArchive(const QString &path) {
    const QByteArray b = path.toUtf8();
    try {
        return qs(m_session->editor().sess_archive_unpack(rs(b)));
    } catch (const rust::Error &x) {
        error(QString::fromUtf8(x.what()));
        return {};
    }
}

// --- The .otio copy (session_save.rs) ---------------------------------------------

// --- p2-sess: the .otio copy as one of Save Session As's formats, as
// upstream's Save As offers it; File > Export's item opens Save Session As
// with it picked (session_save.rs open_as).

QString SessionFiles::askSaveSessionPath(bool otio) {
    if (!m_project->hasSession()) // --- menus: upstream always has one; made by showing the Multitrack
        m_session->setMultitrack(true);
    if (!m_project->hasSession())
        return {};
    const QString dir =
        m_project->path().isEmpty()
            ? QSettings().value("files/lastSessionDir", QSettings().value("files/lastDir")).toString()
            : QFileInfo(m_project->path()).absolutePath();
    // New sessions save as the Session Media preference says; a session
    // keeps its own kind.
    const bool pack = m_project->path().isEmpty() ? QSettings().value("prefs/onefile", false).toBool()
                                                  : m_project->path().endsWith(".audpack", Qt::CaseInsensitive);
    const QString folderKind = tr("Audiform session, audio in its folder (*.audfrm)");
    const QString packKind = tr("One-file session, audio inside (*.audpack)");
    const QString otioKind = tr("OpenTimelineIO (*.otio), a copy");
    const QString kind = otio ? otioKind : pack ? packKind : folderKind;
    auto suffixOf = [&](const QString &k) {
        return k == otioKind ? QStringLiteral("otio") : k == packKind ? QStringLiteral("audpack") : QStringLiteral("audfrm");
    };
    QFileDialog dlg(m_window, tr("Save Session As"), dir, folderKind + QStringLiteral(";;") + packKind +
                                                             QStringLiteral(";;") + otioKind);
    dlg.setObjectName("SaveSessionAsDialog");
    dlg.setAcceptMode(QFileDialog::AcceptSave);
    dlg.selectNameFilter(kind);
    dlg.setDefaultSuffix(suffixOf(kind));
    dlg.selectFile(m_project->name() + QLatin1Char('.') + suffixOf(kind));
    connect(&dlg, &QFileDialog::filterSelected, &dlg, [&dlg, suffixOf](const QString &k) { dlg.setDefaultSuffix(suffixOf(k)); });
    if (dlg.exec() != QDialog::Accepted || dlg.selectedFiles().isEmpty())
        return {};
    QString path = dlg.selectedFiles().constFirst();
    const QString suffix = QFileInfo(path).suffix().toLower();
    if (suffix != QLatin1String("audfrm") && suffix != QLatin1String("audpack") && suffix != QLatin1String("otio"))
        path += QLatin1Char('.') + suffixOf(dlg.selectedNameFilter());
    if (QFileInfo(path).suffix().compare(QLatin1String("otio"), Qt::CaseInsensitive) == 0) {
        // A copy: the session keeps its own file.
        writeOtio(path);
        QSettings().setValue("files/lastSessionDir", QFileInfo(path).absolutePath());
        return {};
    }
    return path;
}

void SessionFiles::exportOtio() { askSaveSessionPath(true); }

void SessionFiles::writeOtio(const QString &path) {
    const QByteArray b = path.toUtf8();
    QApplication::setOverrideCursor(Qt::WaitCursor);
    try {
        const af2::OtioCounts r = m_session->editor().sess_export_otio(rs(b), true);
        QApplication::restoreOverrideCursor();
        Q_EMIT toast(tr("Saved a copy as %1").arg(QFileInfo(path).fileName()));
        // The copy's notice (upstream's otio_notice).
        QStringList parts;
        if (r.tracks_left_out > 0)
            parts << tr("%1 bus or MIDI track(s) were left out").arg(r.tracks_left_out);
        if (r.clips_without_files > 0)
            parts << tr("%1 clip(s) with no file yet were left out").arg(r.clips_without_files);
        if (r.clips_on_extra_tracks > 0)
            parts << tr("%1 overlapping clip(s) went on extra tracks").arg(r.clips_on_extra_tracks);
        if (!parts.isEmpty())
            Q_EMIT toast(tr("In the .otio: %1.").arg(parts.join(QStringLiteral("; "))));
    } catch (const rust::Error &x) {
        QApplication::restoreOverrideCursor();
        error(QString::fromUtf8(x.what()));
    }
}
// --- end p2-sess

// --- Session clips (linked.rs) -----------------------------------------------------

void SessionFiles::insertSessionClipDialog() {
    if (!m_project->hasSession()) // --- menus
        m_session->setMultitrack(true);
    if (!m_project->hasSession())
        return;
    const QString dir = m_project->path().isEmpty() ? QString() : QFileInfo(m_project->path()).absolutePath();
    const QString p = QFileDialog::getOpenFileName(m_window, tr("Insert Session as Clip…"), dir,
                                                   tr("Sessions") + QStringLiteral(" (*.audfrm *.af2 *.sesx *.altaudio *.aup3)"));
    if (p.isEmpty())
        return;
    quint64 track = 0;
    for (const MtTrack &t : m_project->tracks())
        if (t.selected)
            track = t.id;
    insertSessionClip(p, track, m_project->cursor());
}

void SessionFiles::insertSessionClip(const QString &path, quint64 track, double at) {
    const QByteArray b = path.toUtf8();
    try {
        const QString t = qs(m_session->editor().sess_linked_insert(rs(b), track, at));
        if (!t.isEmpty())
            Q_EMIT toast(t);
    } catch (const rust::Error &x) {
        error(QString::fromUtf8(x.what()));
        return;
    }
    startPolling();
}

// --- p2-sess: a set-aside session let go of on the Multitrack
void SessionFiles::insertParkedSession(int index, quint64 track, double at) {
    try {
        const QString t = qs(m_session->editor().sess_linked_insert_parked(static_cast<uint32_t>(std::max(0, index)), track, at));
        if (!t.isEmpty())
            Q_EMIT toast(t);
    } catch (const rust::Error &x) {
        error(QString::fromUtf8(x.what()));
        return;
    }
    startPolling();
}
// --- end p2-sess

QStringList SessionFiles::takeDroppedSessions(const QStringList &paths, int row, double t, int *audioRow) {
    QStringList rest, sessions;
    for (const QString &p : paths) {
        const QByteArray b = p.toUtf8();
        if (m_project->hasSession() && m_session->editor().sess_is_session_file(rs(b)))
            sessions << p;
        else
            rest << p;
    }
    if (audioRow)
        *audioRow = row;
    if (sessions.isEmpty())
        return rest;
    // Session files first, one per track (the track under the pointer, the
    // audio tracks below it, then new tracks); the audio follows from the
    // lane after them (upstream's split_drop, AudiFormer/AudiForm2#27).
    const QList<MtTrack> tracks = m_project->tracks();
    const af2::DropSplit split = m_session->editor().mt_split_drop(static_cast<quint32>(sessions.size()), row);
    for (qsizetype k = 0; k < sessions.size(); ++k) {
        const int on = k < static_cast<qsizetype>(split.sessions.size()) ? split.sessions[static_cast<size_t>(k)].track : -1;
        insertSessionClip(sessions[k], on >= 0 && on < tracks.size() ? tracks[on].id : 0, t);
    }
    if (audioRow)
        *audioRow = split.audio_track;
    return rest;
}

bool SessionFiles::openClipSession(quint64 clip) {
    const QString p = qs(m_session->editor().sess_clip_session(clip));
    if (p.isEmpty())
        return false;
    if (!QFileInfo(p).isFile()) {
        error(tr("%1 could not be found; the clip keeps its last mix.").arg(QDir::toNativeSeparators(p)));
        return true;
    }
    m_window->openSession(p);
    return true;
}

bool SessionFiles::isSessionClip(quint64 clip) const { return !m_session->editor().sess_clip_session(clip).empty(); }

void SessionFiles::renderAgain(quint64 clip) {
    try {
        const QString t = qs(m_session->editor().sess_linked_render_again(clip));
        if (!t.isEmpty())
            Q_EMIT toast(t);
    } catch (const rust::Error &x) {
        error(QString::fromUtf8(x.what()));
        return;
    }
    startPolling();
}

void SessionFiles::checkLinked() {
    if (!m_project->hasSession())
        return;
    const rust::Vec<rust::String> told = m_session->editor().sess_linked_check();
    for (const rust::String &t : told)
        Q_EMIT toast(qs(t));
    if (!told.empty())
        startPolling();
}
