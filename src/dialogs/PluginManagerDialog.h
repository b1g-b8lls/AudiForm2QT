// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.
#pragma once

#include <QDialog>

class QCheckBox;
class QComboBox;
class QLabel;
class QLineEdit;
class QListWidget;
class QPushButton;
class QTableWidget;
class QTimer;

// The Audio Plug-in Manager (after AudiForm 2's plugin_manager.rs): the
// CLAP, VST3, VST 2 and native (Rust) plug-ins found, each switched on or
// off, found by name, maker or category and narrowed by format and kind;
// the folders scanned (the system's own and yours) and the native
// plug-ins folder; Scan for new and changed plug-ins, Rescan All, Stop,
// Reload Native Plug-ins. Each bundle is read in a scan process of its
// own, so a plug-in that crashes there is only listed as failed.
class PluginManagerDialog : public QDialog {
    Q_OBJECT
public:
    explicit PluginManagerDialog(QWidget *parent = nullptr);

private:
    void reload();
    void poll();
    void scan(bool all);
    void saveFolders();
    void applyFilter();

    QTableWidget *m_table;
    QListWidget *m_folders, *m_failed;
    QLabel *m_status;
    QPushButton *m_scan, *m_rescan, *m_stop;
    QTimer *m_timer;
    QLineEdit *m_find;
    QComboBox *m_format, *m_kind;
    QCheckBox *m_twins;
    QLabel *m_nativeCount;
    bool m_loading = false;
};
