// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.
#pragma once

#include <QWidget>

class QListWidget;
class Session;

// The open audio files (a dock panel, after upstream's Files panel): the
// one in the editor is current; clicking another brings it to the front.
// × on a row (or Delete) asks closeRequested, so unsaved changes can be
// offered a save first.
class FilesPanel : public QWidget {
    Q_OBJECT
public:
    explicit FilesPanel(Session *session, QWidget *parent = nullptr);
    QListWidget *list() const { return m_list; }

Q_SIGNALS:
    void closeRequested(int index);

protected:
    bool eventFilter(QObject *watched, QEvent *event) override;

private:
    void refresh();

    Session *m_session;
    QListWidget *m_list;
};
