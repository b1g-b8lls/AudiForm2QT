// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.
// Adapted from AudiForm 2's app/src/sessions.rs (restore_window),
// app/src/archive.rs (show: Export Session Audio) and
// app/src/new_dialogs.rs (new_session_window).
#pragma once

#include <QDialog>
#include <QList>
#include <QString>
#include <QStringList>

#include "Session.h"

class QCheckBox;
class QComboBox;
class QDoubleSpinBox;
class QLabel;
class QLineEdit;
class QPushButton;
class QRadioButton;

// File > Restore From Backup: the session's backups, newest first, each
// opening as a new unsaved session.
class RestoreBackupDialog : public QDialog {
    Q_OBJECT
public:
    struct Entry {
        QString path, stamp, size;
        bool pack = false;
    };
    RestoreBackupDialog(const QString &sessionFile, const QList<Entry> &backups, QWidget *parent = nullptr);
    // The backup picked with Open ("" when closed).
    QString chosen() const { return m_chosen; }

private:
    QString m_chosen;
};

// File > Export Session Audio: the recordings and imported files as they
// are, each track without effects, each track with effects, and a
// trimmed copy of the session in one small file to send (.audarc).
class ExportSessionAudioDialog : public QDialog {
    Q_OBJECT
public:
    ExportSessionAudioDialog(const af2::ArchiveChoices &choices, const af2::ArchiveCounts &counts,
                             const QString &folder, bool busy, QWidget *parent = nullptr);
    af2::ArchiveChoices choices() const;
    QString folder() const { return m_folder; }

private:
    void sync();

    QCheckBox *m_media, *m_dry, *m_wet, *m_archive;
    QRadioButton *m_flac, *m_float;
    QWidget *m_archiveOpts;
    QCheckBox *m_trim, *m_hidden, *m_exact, *m_files, *m_commit, *m_keep, *m_bounce;
    QDoubleSpinBox *m_handles;
    QLabel *m_folderLabel;
    QPushButton *m_export = nullptr;
    QString m_folder;
    bool m_busy, m_hasBuses;
};

// File > New Multitrack Session: name, folder, template, sample rate, bit
// depth and mix first. Remembers the choices it was last OK'd with.
class NewSessionDialog : public QDialog {
    Q_OBJECT
public:
    struct Choices {
        QString name, folder, templ, mix;
        int rate = 48000, bits = 24;
    };
    NewSessionDialog(const Choices &start, const QList<int> &rates, const QStringList &mixes,
                     const QStringList &templates, QWidget *parent = nullptr);
    Choices choices() const;

private:
    void updateNotes();

    QLineEdit *m_name, *m_folder;
    QComboBox *m_template, *m_rate, *m_bits, *m_mix;
    QLabel *m_templateNote, *m_target;
};
