// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.
// Adapted from AudiForm 2's app/src/sessions.rs (Restore From Backup),
// app/src/archive.rs (Export Session Audio, session archives),
// app/src/linked.rs (session clips), app/src/session_save.rs (the .otio
// copy), app/src/new_dialogs.rs (New Multitrack Session) and
// app/src/ui.rs (the File menu's templates).
#pragma once

#include <QObject>
#include <QPointer>
#include <QStringList>

class MainWindow;
class Project;
class QAction;
class QMenu;
class QProgressDialog;
class QTimer;
class Session;
class QWidget;

// The session commands around files that upstream added in 2.4-2.5.2, for
// MainWindow: backups and Restore From Backup, Export Session Audio (and
// its one-file archive, .audarc, opened again by Open), the copy for video
// editors (.otio), session clips (another session's mix as a clip that
// follows its saves), and the New Multitrack Session dialog. The work is
// in Rust (af2_bridge's session_files.rs over upstream's files in place);
// this keeps the windows and the background jobs' progress.
class SessionFiles : public QObject {
    Q_OBJECT
public:
    explicit SessionFiles(MainWindow *window);
    // The one MainWindow has (made on first use).
    static SessionFiles *of(MainWindow *window);
    // The one of the main window a widget is in (none outside one).
    static SessionFiles *forWidget(QWidget *w);

    // File menu: Restore From Backup (after Save Session As).
    QAction *addRestore(QMenu *m);
    // File menu: Export Session Audio and the .otio copy (after Export Mixdown).
    // --- menus: File > Export Session Audio, File > Export > Timeline for Video Editors (.otio)
    QAction *addExportAudio(QMenu *m);
    QAction *addExportOtio(QMenu *m, const QString &text);
    // File menu: New Session from Template (after New Multitrack Session):
    // the templates, each opening the New Session dialog with it chosen,
    // and Open Templates Folder.
    QMenu *addTemplatesMenu(QMenu *m);
    // File menu: Save as Session Template... (after Save Session As).
    QAction *addSaveTemplate(QMenu *m);
    // Multitrack menu: Insert Session as Clip.
    QAction *addInsertSessionClip(QMenu *m);

    // File > New Multitrack Session...: the dialog, then the session made,
    // in its own folder and saved there at once.
    void newSession(const QString &templ = QString());
    // File > Save as Session Template...: asks for the name in the
    // templates folder, then writes the session there (upstream's
    // save_template: tracks, levels, clips, markers).
    void saveTemplate();
    void restoreFromBackup();
    void exportSessionAudio();
    // --- p2-sess: File > Export > Timeline for Video Editors (.otio): Save
    // Session As with the .otio copy picked (upstream's open_as).
    void exportOtio();
    // Save Session As's file dialog (upstream session_save.rs's formats):
    // the session's own file (.audfrm, .audpack), or the .otio copy, written
    // here while the session keeps its file. The path for the session to be
    // saved at; "" when cancelled or when the copy was written.
    QString askSaveSessionPath(bool otio = false);
    // A set-aside session (its index among the open sessions) dragged out
    // of the Files panel onto `track` (0: a new one) at `at`: its mix as a
    // session clip (upstream linked.rs insert_parked).
    void insertParkedSession(int index, quint64 track, double at);
    // --- end p2-sess
    void insertSessionClipDialog();

    // An .audarc unpacked beside it: the session file to open ("" when it
    // can't be, after saying why).
    QString unpackArchive(const QString &path);
    // Session files among `paths` go in as session clips, one per track
    // from `row` as the drop's ghosts show (upstream's split_drop); the
    // rest are returned, with the row they land from in `audioRow` (-1:
    // new tracks).
    QStringList takeDroppedSessions(const QStringList &paths, int row, double t, int *audioRow = nullptr);
    // A session clip's session, opened (true); false for other clips.
    bool openClipSession(quint64 clip);
    bool isSessionClip(quint64 clip) const;
    // Right-click > Render Session Again.
    void renderAgain(quint64 clip);

    // While a job runs (tests): the export of the session's audio (0) or
    // an archive (1).
    bool isJobRunning(int kind) const;

Q_SIGNALS:
    void toast(const QString &text);

private:
    void poll();
    void pollJob(int kind);
    void startPolling();
    void checkLinked();
    void showNotes();
    void error(const QString &text);
    void insertSessionClip(const QString &path, quint64 track, double at);
    void writeOtio(const QString &path); // --- p2-sess // --- end p2-sess

    MainWindow *m_window;
    Project *m_project;
    Session *m_session;
    QTimer *m_timer;
    QPointer<QProgressDialog> m_progress[2];
};
