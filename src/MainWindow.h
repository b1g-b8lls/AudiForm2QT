// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.
#pragma once

#include <QMainWindow>

class QAction;
class QLabel;
class LevelMeter;
class Session;
class WaveformView;

class MainWindow : public QMainWindow {
    Q_OBJECT
public:
    explicit MainWindow(QWidget *parent = nullptr);

    bool openFile(const QString &path);

protected:
    void dragEnterEvent(QDragEnterEvent *) override;
    void dropEvent(QDropEvent *) override;
    void closeEvent(QCloseEvent *) override;

private:
    void buildActions();
    void buildDocks();
    void buildStatusBar();
    void chooseFile();
    void updateTitle();
    void updateTime();
    void updateDevice();
    void showAbout();

    Session *m_session;
    WaveformView *m_waveform;
    QAction *m_playAction = nullptr;
    QLabel *m_timeLabel = nullptr;
    QLabel *m_deviceLabel = nullptr;
    LevelMeter *m_meter = nullptr;
    QMenu *m_viewMenu = nullptr;
};
