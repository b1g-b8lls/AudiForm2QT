// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.
#pragma once

#include <QPoint>
#include <QWidget>

class Project;
class QLabel;
class QLineEdit;
class QListWidget;
class Session;

// --- p2-sess: what dragging a set-aside session carries (its index among
// the open sessions), to go in as a session clip (upstream's DragSession).
inline constexpr char kSessionMime[] = "application/x-af2qt-session";
// --- end p2-sess

// The open sessions and audio files (a dock panel, after upstream's Files
// panel): the session in front and the file in the editor are current;
// clicking another brings it to the front.
// × on a row (or Delete) asks closeRequested, so unsaved changes can be
// offered a save first.
class FilesPanel : public QWidget {
    Q_OBJECT
public:
    FilesPanel(Session *session, Project *project, QWidget *parent = nullptr);
    QListWidget *list() const { return m_list; }
    QListWidget *sessions() const { return m_sessions; }

Q_SIGNALS:
    void closeRequested(int index);
    void sessionCloseRequested(int index);
    // The buttons at the top.
    void newSessionRequested();
    void newFileRequested();
    void openRequested();

protected:
    bool eventFilter(QObject *watched, QEvent *event) override;

private:
    void refresh();
    void refreshSessions();
    void applyFilter();
    void paintPicked();

    Session *m_session;
    Project *m_project;
    QLabel *m_sessionsLabel;
    QListWidget *m_sessions;
    QListWidget *m_list;
    QLineEdit *m_filter;
    QLabel *m_hint;
    int m_dragRow = -1;
    QPoint m_dragFrom;
    int m_dragSession = -1; // --- p2-sess // --- end p2-sess
};
