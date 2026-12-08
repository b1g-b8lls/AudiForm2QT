// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.
#pragma once

#include <QDialog>
#include <QHash>

class Project;
class QLabel;
class QPushButton;

// Missing files (AudiForm2QT's own: AudiForm 2 only labels such clips
// "Missing: <path>"): the files a session's clips use that could not be
// found, each replaced by another file (others of the same names in its
// folder are found with it) or left blank (silence as long as it was,
// saved with the session). Closing leaves the rest missing: their clips
// stay silent, and the session asks again the next time it opens.
class MissingFilesDialog : public QDialog {
    Q_OBJECT
public:
    MissingFilesDialog(Project *project, QWidget *parent = nullptr);

    // Shows the window (not blocking) when the session in front has
    // missing files; false when it has none.
    static bool offer(Project *project, QWidget *parent);

    // What its buttons do (Replace… asks for the file first). False, with
    // the reason shown, when it could not be done.
    bool replace(quint64 media, const QString &path);
    bool blank(quint64 media);
    void blankAll();

private:
    struct Row {
        QLabel *state = nullptr, *where = nullptr;
        QPushButton *replace = nullptr, *blank = nullptr;
    };
    void refresh();

    Project *m_project;
    QLabel *m_intro;
    QPushButton *m_blankAll;
    QHash<quint64, Row> m_row;
    QHash<quint64, QString> m_done;  // what became of each one dealt with
    QHash<quint64, QString> m_using; // what each one plays now
};
