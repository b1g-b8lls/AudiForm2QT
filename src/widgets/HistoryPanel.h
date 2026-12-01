// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.
#pragma once

#include <QWidget>

class QAction;
class QLabel;
class QListWidget;
class QToolButton;
class Session;

// The undo history (a dock panel): the file as opened, each edit, then
// the steps that can be redone, dimmed. Clicking a row goes back (or
// forward) to just after that step.
class HistoryPanel : public QWidget {
    Q_OBJECT
public:
    explicit HistoryPanel(Session *session, QWidget *parent = nullptr);
    // Undo and Redo buttons over the list, for these actions.
    void setActions(QAction *undo, QAction *redo);

private:
    void refresh();

    Session *m_session;
    QListWidget *m_list;
    QToolButton *m_undo, *m_redo;
    QLabel *m_count;
    int m_current = 0; // row of the state the file is in
};
