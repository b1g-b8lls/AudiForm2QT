// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.
#pragma once

#include <QDialog>

class QLabel;
class QListWidget;
class QPushButton;
class QTableWidget;
class QTimer;

// The Audio Plug-in Manager (after AudiForm 2's): the VST3 and VST 2
// plug-ins found, each switched on or off; the folders scanned (the
// system's own and yours); Scan for new and changed plug-ins, Rescan All,
// Stop. Each bundle is read in a scan process of its own, so a plug-in
// that crashes there is only listed as failed.
class PluginManagerDialog : public QDialog {
    Q_OBJECT
public:
    explicit PluginManagerDialog(QWidget *parent = nullptr);

private:
    void reload();
    void poll();
    void scan(bool all);
    void saveFolders();

    QTableWidget *m_table;
    QListWidget *m_folders, *m_failed;
    QLabel *m_status;
    QPushButton *m_scan, *m_rescan, *m_stop;
    QTimer *m_timer;
    bool m_loading = false;
};
