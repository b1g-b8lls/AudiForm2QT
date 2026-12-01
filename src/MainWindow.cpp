// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.
#include "MainWindow.h"

#include <QAction>
#include <QApplication>
#include <QCloseEvent>
#include <QDockWidget>
#include <QDragEnterEvent>
#include <QDropEvent>
#include <QFileDialog>
#include <QFileInfo>
#include <QFontDatabase>
#include <QLabel>
#include <QMenuBar>
#include <QMessageBox>
#include <QMimeData>
#include <QSettings>
#include <QStatusBar>
#include <QToolBar>

#include "Session.h"
#include "TimeFormat.h"
#include "views/WaveformView.h"
#include "widgets/FileInfoPanel.h"
#include "widgets/LevelMeter.h"

namespace {
const char *kAudioFilter =
    "Audio files (*.wav *.wave *.flac *.mp3 *.ogg *.oga *.opus *.mogg *.m4a *.mp4 *.aac "
    "*.aif *.aiff *.caf *.mkv *.webm *.dts);;All files (*)";
} // namespace

MainWindow::MainWindow(QWidget *parent)
    : QMainWindow(parent), m_session(new Session(this)), m_waveform(new WaveformView(m_session, this)) {
    setCentralWidget(m_waveform);
    setAcceptDrops(true);
    setDockNestingEnabled(true);

    buildActions();
    buildDocks();
    buildStatusBar();

    connect(m_session, &Session::playingChanged, this, [this](bool playing) {
        m_playAction->setChecked(playing);
        m_playAction->setText(playing ? tr("&Stop") : tr("&Play"));
        m_playAction->setIcon(QIcon::fromTheme(playing ? QIcon::ThemeIcon::MediaPlaybackStop
                                                       : QIcon::ThemeIcon::MediaPlaybackStart));
        updateTime();
    });
    connect(m_session, &Session::positionChanged, this, &MainWindow::updateTime);
    connect(m_session, &Session::cursorChanged, this, &MainWindow::updateTime);
    connect(m_session, &Session::loaded, this, [this] {
        updateTitle();
        updateTime();
    });
    connect(m_session, &Session::levels, m_meter, &LevelMeter::setLevels);
    connect(m_session, &Session::deviceChanged, this, &MainWindow::updateDevice);
    connect(m_session, &Session::message, this,
            [this](const QString &text) { statusBar()->showMessage(text, 8000); });

    QSettings settings;
    if (!restoreGeometry(settings.value("window/geometry").toByteArray()))
        resize(1100, 650);
    restoreState(settings.value("window/state").toByteArray());

    updateTitle();
    updateTime();
}

void MainWindow::buildActions() {
    QMenu *file = menuBar()->addMenu(tr("&File"));
    QAction *open = file->addAction(QIcon::fromTheme(QIcon::ThemeIcon::DocumentOpen), tr("&Open…"),
                                    QKeySequence::Open, this, &MainWindow::chooseFile);
    file->addSeparator();
    file->addAction(QIcon::fromTheme(QIcon::ThemeIcon::ApplicationExit), tr("&Quit"),
                    QKeySequence::Quit, this, &QWidget::close);

    QMenu *transport = menuBar()->addMenu(tr("&Transport"));
    m_playAction = transport->addAction(QIcon::fromTheme(QIcon::ThemeIcon::MediaPlaybackStart),
                                        tr("&Play"));
    m_playAction->setCheckable(true);
    m_playAction->setShortcut(Qt::Key_Space);
    m_playAction->setShortcutContext(Qt::ApplicationShortcut);
    // Toggled by the session, not by the click itself.
    connect(m_playAction, &QAction::triggered, this, [this] {
        m_playAction->setChecked(m_session->isPlaying());
        m_session->togglePlay();
    });
    QAction *toStart = transport->addAction(QIcon::fromTheme(QIcon::ThemeIcon::MediaSkipBackward),
                                            tr("Go to &Start"));
    toStart->setShortcut(Qt::Key_Home);
    connect(toStart, &QAction::triggered, this, [this] { m_session->setCursor(0.0); });
    QAction *toEnd = transport->addAction(QIcon::fromTheme(QIcon::ThemeIcon::MediaSkipForward),
                                          tr("Go to &End"));
    toEnd->setShortcut(Qt::Key_End);
    connect(toEnd, &QAction::triggered, this,
            [this] { m_session->setCursor(m_session->duration()); });

    m_viewMenu = menuBar()->addMenu(tr("&View"));

    QMenu *help = menuBar()->addMenu(tr("&Help"));
    help->addAction(tr("&About AudiForm2QT"), this, &MainWindow::showAbout);
    help->addAction(tr("About &Qt"), qApp, &QApplication::aboutQt);

    QToolBar *bar = addToolBar(tr("Transport"));
    bar->setObjectName("TransportToolBar");
    bar->addAction(open);
    bar->addSeparator();
    bar->addAction(toStart);
    bar->addAction(m_playAction);
    bar->addAction(toEnd);
    m_viewMenu->addAction(bar->toggleViewAction());
}

void MainWindow::buildDocks() {
    auto *dock = new QDockWidget(tr("File Info"), this);
    dock->setObjectName("FileInfoDock");
    dock->setWidget(new FileInfoPanel(m_session, dock));
    addDockWidget(Qt::RightDockWidgetArea, dock);
    m_viewMenu->addAction(dock->toggleViewAction());
}

void MainWindow::buildStatusBar() {
    m_timeLabel = new QLabel(this);
    m_timeLabel->setFont(QFontDatabase::systemFont(QFontDatabase::FixedFont));
    m_timeLabel->setToolTip(tr("Position / length"));
    m_deviceLabel = new QLabel(this);
    m_meter = new LevelMeter(this);
    statusBar()->addPermanentWidget(m_deviceLabel);
    statusBar()->addPermanentWidget(m_meter);
    statusBar()->addPermanentWidget(m_timeLabel);
    updateDevice();
}

void MainWindow::updateDevice() {
    // Device errors can be a whole sentence: elided, with the full text
    // on hover, so they never crowd out status messages.
    constexpr int kMaxWidth = 280;
    const QString full = m_session->deviceDescription();
    m_deviceLabel->setText(m_deviceLabel->fontMetrics().elidedText(full, Qt::ElideRight, kMaxWidth));
    m_deviceLabel->setToolTip(full);
    if (!m_session->hasDevice())
        m_deviceLabel->setToolTip(full + tr("\n\nOn Linux with PipeWire, ALSA output needs the "
                                            "pipewire-alsa package."));
}

bool MainWindow::openFile(const QString &path) {
    QString error;
    QApplication::setOverrideCursor(Qt::WaitCursor);
    statusBar()->showMessage(tr("Opening %1…").arg(QFileInfo(path).fileName()));
    QApplication::processEvents(QEventLoop::ExcludeUserInputEvents);
    const bool ok = m_session->load(path, &error);
    QApplication::restoreOverrideCursor();
    if (!ok) {
        statusBar()->clearMessage();
        QMessageBox::warning(this, tr("Could not open file"),
                             tr("%1 could not be opened.\n\n%2").arg(QFileInfo(path).fileName(), error));
        return false;
    }
    if (m_session->notice().isEmpty())
        statusBar()->showMessage(tr("Opened %1").arg(QFileInfo(path).fileName()), 4000);
    QSettings().setValue("files/lastDir", QFileInfo(path).absolutePath());
    return true;
}

void MainWindow::chooseFile() {
    const QString dir = QSettings().value("files/lastDir").toString();
    const QString path = QFileDialog::getOpenFileName(this, tr("Open Audio File"), dir, tr(kAudioFilter));
    if (!path.isEmpty())
        openFile(path);
}

void MainWindow::updateTitle() {
    if (m_session->isLoaded())
        setWindowTitle(tr("%1 — AudiForm2QT").arg(QFileInfo(m_session->path()).fileName()));
    else
        setWindowTitle(tr("AudiForm2QT"));
}

void MainWindow::updateTime() {
    const double t = m_session->isPlaying() ? m_session->position() : m_session->cursor();
    m_timeLabel->setText(QStringLiteral("%1 / %2").arg(formatTime(t), formatTime(m_session->duration())));
}

void MainWindow::showAbout() {
    QMessageBox::about(
        this, tr("About AudiForm2QT"),
        tr("<h3>AudiForm2QT %1</h3>"
           "<p>A Qt frontend for the AudiForm 2 audio editor's engine.</p>"
           "<p>Built on the AudiForm 2 core crates, © The AudiForm 2 contributors. "
           "<a href=\"https://github.com/AudiFormer/AudiForm2\">github.com/AudiFormer/AudiForm2</a></p>"
           "<p>This program is free software under the GNU General Public License, "
           "version 3 or later.</p>")
            .arg(QStringLiteral(AF2QT_VERSION)));
}

void MainWindow::dragEnterEvent(QDragEnterEvent *e) {
    if (e->mimeData()->hasUrls())
        e->acceptProposedAction();
}

void MainWindow::dropEvent(QDropEvent *e) {
    for (const QUrl &url : e->mimeData()->urls()) {
        if (url.isLocalFile()) {
            // One file at a time until Phase 2 brings multiple documents.
            openFile(url.toLocalFile());
            break;
        }
    }
}

void MainWindow::closeEvent(QCloseEvent *e) {
    m_session->stop();
    QSettings settings;
    settings.setValue("window/geometry", saveGeometry());
    settings.setValue("window/state", saveState());
    QMainWindow::closeEvent(e);
}
