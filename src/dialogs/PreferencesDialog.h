// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.
#pragma once

#include <QDialog>

class QCheckBox;
class QComboBox;
class QLabel;
class QListWidget;
class QSpinBox;
class QStackedWidget;
class Session;

// Edit > Preferences (after AudiForm 2's Settings window): a list of pages
// on the left, the chosen page on the right. Nothing changes until Apply
// or OK; Cancel leaves everything as it was.
//
// Audio Devices: the output and input device, sample rate, buffer size,
// and which outputs the stereo mix plays on. General: autosave of
// sessions (recovery copies every few minutes, offered at the next start
// if the app didn't quit cleanly) and backups of session files.
class PreferencesDialog : public QDialog {
    Q_OBJECT
public:
    explicit PreferencesDialog(Session *session, QWidget *parent = nullptr);

    // Applies what's saved (at start): the devices when they're not the
    // defaults, autosave and backups.
    static void applySaved(Session *session);
    static QString autosaveDir();

    void showPage(const QString &name);
    bool apply(); // false when the devices could not open

private:
    QWidget *audioPage();
    QWidget *generalPage();
    void fillDevices();
    void fillOutputDetails();
    void load();

    Session *m_session;
    QListWidget *m_pages;
    QStackedWidget *m_stack;
    // Audio Devices
    QLabel *m_driver, *m_deviceStatus;
    QComboBox *m_output, *m_input, *m_rate, *m_buffer, *m_left, *m_right;
    // General
    QCheckBox *m_autosave, *m_backups;
    QSpinBox *m_minutes, *m_keep;
};
