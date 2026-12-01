// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.
#pragma once

#include <QDialog>
#include <QHash>

class QButtonGroup;
class QCheckBox;
class QComboBox;
class QLabel;
class QListWidget;
class QSpinBox;
class QStackedWidget;
class Session;

// Edit > Preferences (after AudiForm 2's Settings window): a list of pages
// on the left, the chosen page on the right. Nothing changes until Apply
// or OK; Cancel leaves everything as it was. Only settings that do
// something in this app are shown.
class PreferencesDialog : public QDialog {
    Q_OBJECT
public:
    explicit PreferencesDialog(Session *session, QWidget *parent = nullptr);

    // Applies what's saved (at start): the devices when they're not the
    // defaults, autosave and backups, clip tails and crossfades.
    static void applySaved(Session *session);
    static QString autosaveDir();
    // Audiform 1's settings and plug-in scan brought over; the report.
    static QStringList importAf1(QWidget *parent, Session *session, const QString &dir, bool settings, bool plugins);
    // At the first start where Audiform 1 is found: asked once.
    static void offerAf1Once(QWidget *parent, Session *session);

    void showPage(const QString &name);
    QStringList pageNames() const;
    bool apply(); // false when the devices could not open

private:
    QWidget *generalPage();
    QWidget *appearancePage();
    QWidget *audioPage();
    QWidget *autosavePage();
    QWidget *sessionMediaPage();
    QWidget *routingPage();
    QWidget *multitrackPage();
    QWidget *clipsPage();
    QWidget *playbackPage();
    QWidget *timePage();
    QWidget *separationPage();
    QWidget *filesPage();
    // A check box for the flag `key` ("prefs/<key>", default `def`).
    QCheckBox *flag(QWidget *parent, const QString &key, bool def, const QString &text);
    void fillDevices();
    void fillOutputDetails();
    void load();

    Session *m_session;
    QListWidget *m_pages;
    QStackedWidget *m_stack;
    QHash<QString, QPair<QCheckBox *, bool>> m_flags;
    // General, Appearance, Playback, Time Display
    QComboBox *m_startup, *m_theme;
    QButtonGroup *m_stopGroup, *m_timeGroup, *m_storageGroup;
    class QLineEdit *m_mediaFolder;
    QCheckBox *m_speakersOut;
    QList<QSpinBox *> m_speakerSpins;
    // Audio Devices
    QLabel *m_driver, *m_deviceStatus;
    QComboBox *m_output, *m_input, *m_rate, *m_buffer, *m_left, *m_right;
    // Autosave
    QCheckBox *m_autosave, *m_backups;
    QSpinBox *m_minutes, *m_keep;
};
