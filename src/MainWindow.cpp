// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.
#include "MainWindow.h"

#include <QAction>
#include <QActionGroup>
#include <QApplication>
#include <QCloseEvent>
#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDockWidget>
#include <QDragEnterEvent>
#include <QDropEvent>
#include <QFileDialog>
#include <QFileInfo>
#include <QFontDatabase>
#include <QFormLayout>
#include <QInputDialog>
#include <QLabel>
#include <QMenu>
#include <QMenuBar>
#include <QMessageBox>
#include <QMimeData>
#include <QProgressBar>
#include <QSettings>
#include <QSpinBox>
#include <QStatusBar>
#include <QToolBar>
#include <QToolButton>
#include <functional>

#include "Session.h"
#include "TimeFormat.h"
#include "dialogs/GenerateDialog.h"
#include "views/SpectralTools.h"
#include "views/WaveformEditor.h"
#include "widgets/FileInfoPanel.h"
#include "widgets/FilesPanel.h"
#include "widgets/HistoryPanel.h"
#include "widgets/LevelMeter.h"
#include "widgets/MarkersPanel.h"

namespace {
const char *kOpenFilter =
    "Audio files (*.wav *.wave *.flac *.mp3 *.ogg *.oga *.opus *.mogg *.m4a *.mp4 *.aac "
    "*.aif *.aiff *.caf *.mkv *.webm *.dts);;All files (*)";
const char *kWavFilter = "WAV (*.wav)";
const char *kFlacFilter = "FLAC (*.flac)";
const char *kMp3Filter = "MP3 (*.mp3)";

QAction *menuAction(QMenu *menu, const QString &text, const QKeySequence &key, QObject *ctx,
                    std::function<void()> slot) {
    QAction *a = menu->addAction(text);
    if (!key.isEmpty())
        a->setShortcut(key);
    QObject::connect(a, &QAction::triggered, ctx, std::move(slot));
    return a;
}

// Upstream's spectral edits: (menu and undo name, action).
const QPair<const char *, int> kSpecEdits[] = {
    {"Reduce Selected Area 12 dB", 0},
    {"Reduce Selected Area 24 dB", 1},
    {"Remove Selected Area", 2},
    {"Repair", 3},
};

constexpr quint64 kHarmOff = 1u << 1;
constexpr quint64 kHarmAll = ~quint64(1);

quint64 oddHarmonics() {
    quint64 s = 0;
    for (int k = 1; k < 64; k += 2)
        s |= quint64(1) << k;
    return s;
}

quint64 evenHarmonics() {
    quint64 s = 0;
    for (int k = 2; k < 64; k += 2)
        s |= quint64(1) << k;
    return s;
}

// The toolbar's name for a Harmonics set (upstream's harmonics_label).
QString harmonicsLabel(quint64 set) {
    if (set == kHarmOff)
        return QObject::tr("Harmonics: off");
    if ((set & kHarmAll) == kHarmAll)
        return QObject::tr("Harmonics: all");
    if (set == oddHarmonics())
        return QObject::tr("Harmonics: odd");
    if (set == evenHarmonics())
        return QObject::tr("Harmonics: even");
    QStringList ks;
    for (int k = 1; k <= 10; ++k)
        if (set & (quint64(1) << k))
            ks << QString::number(k);
    return QObject::tr("Harmonics: %1%2").arg(ks.join(", "), (set >> 11) ? QStringLiteral(", ...") : QString());
}
} // namespace

MainWindow::MainWindow(QWidget *parent)
    : QMainWindow(parent), m_session(new Session(this)), m_editor(new WaveformEditor(m_session, this)) {
    setCentralWidget(m_editor);
    setAcceptDrops(true);
    setDockNestingEnabled(true);

    m_toolBar = addToolBar(tr("Main"));
    m_toolBar->setObjectName("MainToolBar");
    buildFileMenu();
    buildEditMenu();
    buildViewMenu();
    buildEffectsMenu();
    buildTransportMenu();
    buildToolsBar();
    buildDocks();
    buildStatusBar();

    QMenu *help = menuBar()->addMenu(tr("&Help"));
    help->addAction(tr("&About AudiForm2QT"), this, &MainWindow::showAbout);
    help->addAction(tr("About &Qt"), qApp, &QApplication::aboutQt);

    connect(m_session, &Session::playingChanged, this, [this](bool playing) {
        m_playAction->setChecked(playing);
        m_playAction->setText(playing ? tr("&Stop") : tr("&Play"));
        m_playAction->setIcon(QIcon::fromTheme(playing ? QIcon::ThemeIcon::MediaPlaybackStop
                                                       : QIcon::ThemeIcon::MediaPlaybackStart));
        updateTime();
    });
    connect(m_session, &Session::positionChanged, this, &MainWindow::updateTime);
    connect(m_session, &Session::cursorChanged, this, &MainWindow::updateTime);
    connect(m_session, &Session::selectionChanged, this, [this] {
        updateSelectionLabel();
        updateActions();
    });
    connect(m_session, &Session::specSelectionChanged, this, &MainWindow::updateActions);
    connect(m_session, &Session::currentChanged, this, [this] {
        updateTitle();
        updateTime();
        updateSelectionLabel();
        updateActions();
    });
    connect(m_session, &Session::loaded, this, &MainWindow::updateTitle);
    connect(m_session, &Session::documentsChanged, this, &MainWindow::updateTitle);
    connect(m_session, &Session::audioChanged, this, &MainWindow::updateTime);
    connect(m_session, &Session::historyChanged, this, [this] {
        updateTitle();
        updateActions();
    });
    connect(m_session, &Session::specProgress, this, [this](float p) {
        m_progress->setVisible(p >= 0);
        m_progress->setValue(static_cast<int>(std::max(0.0f, p) * 100));
        updateActions();
    });
    connect(m_session, &Session::levels, m_meter, &LevelMeter::setLevels);
    connect(m_session, &Session::deviceChanged, this, &MainWindow::updateDevice);
    connect(m_session, &Session::message, this,
            [this](const QString &text) { statusBar()->showMessage(text, 8000); });

    QSettings settings;
    if (!restoreGeometry(settings.value("window/geometry").toByteArray()))
        resize(1280, 760);
    restoreState(settings.value("window/state").toByteArray());

    updateTitle();
    updateTime();
    updateSelectionLabel();
    updateActions();
}

// --- Menus -------------------------------------------------------------------

void MainWindow::buildFileMenu() {
    QMenu *m = menuBar()->addMenu(tr("&File"));
    QAction *newA = menuAction(m, tr("&New Audio File…"), QKeySequence::New, this, [this] { newFile(); });
    newA->setIcon(QIcon::fromTheme(QIcon::ThemeIcon::DocumentNew));
    QAction *open = menuAction(m, tr("&Open…"), QKeySequence::Open, this, [this] { chooseFile(); });
    open->setIcon(QIcon::fromTheme(QIcon::ThemeIcon::DocumentOpen));
    m_closeAction = menuAction(m, tr("&Close"), QKeySequence::Close, this,
                               [this] { closeDocument(m_session->currentIndex()); });
    m->addSeparator();
    m_saveAction = menuAction(m, tr("&Save"), QKeySequence::Save, this, [this] { save(); });
    m_saveAction->setIcon(QIcon::fromTheme(QIcon::ThemeIcon::DocumentSave));
    m_saveAsAction =
        menuAction(m, tr("Save &As…"), QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_S), this, [this] { saveAs(); });
    m_saveAsAction->setIcon(QIcon::fromTheme(QIcon::ThemeIcon::DocumentSaveAs));
    m->addSeparator();
    menuAction(m, tr("&Quit"), QKeySequence::Quit, this, [this] { close(); })
        ->setIcon(QIcon::fromTheme(QIcon::ThemeIcon::ApplicationExit));

    m_toolBar->addAction(newA);
    m_toolBar->addAction(open);
    m_toolBar->addAction(m_saveAction);
    m_toolBar->addSeparator();
}

void MainWindow::buildEditMenu() {
    QMenu *m = menuBar()->addMenu(tr("&Edit"));
    Session *s = m_session;
    m_undoAction = menuAction(m, tr("&Undo"), QKeySequence(Qt::CTRL | Qt::Key_Z), s, [s] { s->undo(); });
    m_undoAction->setIcon(QIcon::fromTheme(QIcon::ThemeIcon::EditUndo));
    m_redoAction = menuAction(m, tr("&Redo"), {}, s, [s] { s->redo(); });
    m_redoAction->setShortcuts({QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_Z), QKeySequence(Qt::CTRL | Qt::Key_Y)});
    m_redoAction->setIcon(QIcon::fromTheme(QIcon::ThemeIcon::EditRedo));
    // The menu names the step; the toolbar keeps a short label.
    m_undoAction->setIconText(tr("Undo"));
    m_redoAction->setIconText(tr("Redo"));
    m->addSeparator();
    m_cutAction = menuAction(m, tr("Cu&t"), QKeySequence::Cut, s, [s] { s->cut(); });
    m_cutAction->setIcon(QIcon::fromTheme(QIcon::ThemeIcon::EditCut));
    m_copyAction = menuAction(m, tr("&Copy"), QKeySequence::Copy, s, [s] { s->copy(); });
    m_copyAction->setIcon(QIcon::fromTheme(QIcon::ThemeIcon::EditCopy));
    m_pasteAction = menuAction(m, tr("&Paste"), QKeySequence::Paste, s, [s] { s->paste(); });
    m_pasteAction->setIcon(QIcon::fromTheme(QIcon::ThemeIcon::EditPaste));
    m_deleteAction = menuAction(m, tr("&Delete"), {}, s, [s] { s->deleteSelection(); });
    m_deleteAction->setShortcuts({QKeySequence(Qt::Key_Delete), QKeySequence(Qt::Key_Backspace)});
    m_deleteAction->setIcon(QIcon::fromTheme(QIcon::ThemeIcon::EditDelete));
    m_cropAction = menuAction(m, tr("C&rop"), QKeySequence(Qt::CTRL | Qt::Key_T), s, [s] { s->crop(); });
    m->addSeparator();
    m_silenceAction = menuAction(m, tr("&Silence"), {}, s, [s] { s->silence(); });
    m_insertSilenceAction = menuAction(m, tr("&Insert Silence…"), {}, this, [this] { askInsertSilence(); });
    m->addSeparator();
    m_addMarkerAction = menuAction(m, tr("Add &Marker"), QKeySequence(Qt::Key_M), s, [s] { s->addMarkerAtPlayhead(); });
    m->addSeparator();
    menuAction(m, tr("Select &All"), QKeySequence::SelectAll, s, [s] { s->selectAll(); })
        ->setIcon(QIcon::fromTheme(QIcon::ThemeIcon::EditSelectAll));
    menuAction(m, tr("Clear Selectio&n"), QKeySequence(Qt::Key_Escape), this, [this] { escape(); });

    m_toolBar->addAction(m_undoAction);
    m_toolBar->addAction(m_redoAction);
    m_toolBar->addSeparator();
    m_toolBar->addAction(m_cutAction);
    m_toolBar->addAction(m_copyAction);
    m_toolBar->addAction(m_pasteAction);
    m_toolBar->addSeparator();
}

void MainWindow::buildViewMenu() {
    m_viewMenu = menuBar()->addMenu(tr("&View"));
    QMenu *m = m_viewMenu;
    WaveformEditor *e = m_editor;
    QAction *zin = menuAction(m, tr("Zoom &In"), {}, e, [e] { e->zoomIn(); });
    zin->setShortcuts({QKeySequence(Qt::Key_Equal), QKeySequence(Qt::Key_Plus)});
    zin->setIcon(QIcon::fromTheme(QIcon::ThemeIcon::ZoomIn));
    QAction *zout = menuAction(m, tr("Zoom &Out"), QKeySequence(Qt::Key_Minus), e, [e] { e->zoomOut(); });
    zout->setIcon(QIcon::fromTheme(QIcon::ThemeIcon::ZoomOut));
    m_zoomSelAction = menuAction(m, tr("Zoom to &Selection"), QKeySequence(Qt::Key_Backslash), e,
                                 [e] { e->zoomToSelection(); });
    QAction *zfull = menuAction(m, tr("Zoom Out &Full"), QKeySequence(Qt::Key_Bar), e, [e] { e->zoomFull(); });
    zfull->setIcon(QIcon::fromTheme(QIcon::ThemeIcon::ZoomFitBest));
    m->addSeparator();
    menuAction(m, tr("Amplitude Zoom In"), QKeySequence(Qt::ALT | Qt::Key_Equal), e, [e] { e->ampIn(); });
    menuAction(m, tr("Amplitude Zoom Out"), QKeySequence(Qt::ALT | Qt::Key_Minus), e, [e] { e->ampOut(); });
    menuAction(m, tr("Reset Amplitude Zoom"), {}, e, [e] { e->ampReset(); });
    m->addSeparator();
    m_spectralViewAction = m->addAction(tr("S&pectral Display"));
    m_spectralViewAction->setCheckable(true);
    m_spectralViewAction->setChecked(e->isSpectralVisible());
    connect(m_spectralViewAction, &QAction::toggled, e, &WaveformEditor::setSpectralVisible);
    m->addSeparator();
    m->addAction(m_toolBar->toggleViewAction());

    m_toolBar->addAction(zin);
    m_toolBar->addAction(zout);
    m_toolBar->addAction(zfull);
    m_toolBar->addSeparator();
}

void MainWindow::buildEffectsMenu() {
    QMenu *m = menuBar()->addMenu(tr("Effe&cts"));
    QMenu *gen = m->addMenu(tr("&Generate"));
    menuAction(gen, tr("&Noise…"), {}, this, [this] {
        noiseDialog()->show();
        noiseDialog()->raise();
    });
    menuAction(gen, tr("&Tones…"), {}, this, [this] {
        tonesDialog()->show();
        tonesDialog()->raise();
    });
    QMenu *spec = m->addMenu(tr("&Spectrum"));
    Session *s = m_session;
    m_specActions << menuAction(spec, tr("&Play Selected Area"), {}, s, [s] { s->playSelectedArea(); });
    spec->addSeparator();
    for (const auto &[name, action] : kSpecEdits) {
        const QString label = tr(name);
        const int a = action;
        m_specActions << menuAction(spec, label, {}, s, [s, a, label] { s->runSpectral(a, label); });
    }
    for (QAction *a : std::as_const(m_specActions))
        a->setToolTip(tr("Make a spectral selection first (Box, Lasso or Brush Select)"));
    spec->addSeparator();
    QAction *spot = menuAction(spec, tr("Spot Repair &Tool"), {}, this,
                               [this] { m_editor->tools()->setTool(SpectralTools::SpotRepair); });
    spot->setToolTip(tr("Paint over a sound in the spectrum; it is repaired when you let go"));
}

void MainWindow::buildTransportMenu() {
    QMenu *m = menuBar()->addMenu(tr("&Transport"));
    Session *s = m_session;
    m_playAction = m->addAction(QIcon::fromTheme(QIcon::ThemeIcon::MediaPlaybackStart), tr("&Play"));
    m_playAction->setCheckable(true);
    m_playAction->setShortcut(Qt::Key_Space);
    m_playAction->setShortcutContext(Qt::ApplicationShortcut);
    // Checked by the session's state, not by the click itself.
    connect(m_playAction, &QAction::triggered, this, [this] {
        m_playAction->setChecked(m_session->isPlaying());
        m_session->togglePlay();
    });
    m_loopAction = m->addAction(QIcon::fromTheme(QIcon::ThemeIcon::MediaPlaylistRepeat), tr("&Loop Playback"));
    m_loopAction->setCheckable(true);
    m_loopAction->setShortcut(QKeySequence(Qt::CTRL | Qt::Key_L));
    connect(m_loopAction, &QAction::toggled, s, &Session::setLooping);
    m->addSeparator();
    QAction *toStart = menuAction(m, tr("Go to &Start"), QKeySequence(Qt::Key_Home), s, [s] { s->setCursor(0.0); });
    toStart->setIcon(QIcon::fromTheme(QIcon::ThemeIcon::MediaSkipBackward));
    QAction *toEnd = menuAction(m, tr("Go to &End"), QKeySequence(Qt::Key_End), s, [s] { s->setCursor(s->duration()); });
    toEnd->setIcon(QIcon::fromTheme(QIcon::ThemeIcon::MediaSkipForward));

    m_toolBar->addAction(toStart);
    m_toolBar->addAction(m_playAction);
    m_toolBar->addAction(toEnd);
    m_toolBar->addAction(m_loopAction);
}

void MainWindow::buildToolsBar() {
    addToolBarBreak();
    m_toolsBar = addToolBar(tr("Tools"));
    m_toolsBar->setObjectName("ToolsToolBar");
    m_viewMenu->addAction(m_toolsBar->toggleViewAction());
    SpectralTools *tools = m_editor->tools();
    m_tools = new QActionGroup(this);
    m_tools->setExclusive(true);
    const struct {
        SpectralTools::Tool tool;
        const char *text;
        const char *tip;
        QKeySequence key;
    } entries[] = {
        {SpectralTools::TimeSelect, "Time", "Time Selection (T)", QKeySequence(Qt::Key_T)},
        {SpectralTools::BoxSelect, "Box", "Box Select: drag a rectangle in the spectrum (Shift adds)", {}},
        {SpectralTools::LassoSelect, "Lasso", "Lasso Select: draw around a sound in the spectrum (Shift adds)", {}},
        {SpectralTools::BrushSelect, "Brush", "Brush Select: paint over a sound in the spectrum (Shift adds)", {}},
        {SpectralTools::SpotRepair, "Spot Repair", "Spot Repair: paint over a sound; it is repaired when you let go",
         {}},
    };
    for (const auto &e : entries) {
        QAction *a = m_toolsBar->addAction(tr(e.text));
        a->setObjectName(QStringLiteral("Tool%1").arg(int(e.tool)));
        a->setToolTip(tr(e.tip));
        a->setCheckable(true);
        a->setChecked(e.tool == tools->tool());
        if (!e.key.isEmpty())
            a->setShortcut(e.key);
        m_tools->addAction(a);
        const SpectralTools::Tool t = e.tool;
        connect(a, &QAction::triggered, tools, [tools, t] { tools->setTool(t); });
    }
    connect(tools, &SpectralTools::toolChanged, this, [this](SpectralTools::Tool t) {
        if (QAction *a = m_tools->actions().value(int(t)))
            a->setChecked(true);
        m_brushAction->setVisible(t == SpectralTools::BrushSelect || t == SpectralTools::SpotRepair);
        m_spectralViewAction->setChecked(m_editor->isSpectralVisible());
    });

    // Harmonic selection: copies of each shape at whole multiples of its
    // frequency, whichever are ticked.
    m_harmonics = new QToolButton(m_toolsBar);
    m_harmonics->setPopupMode(QToolButton::InstantPopup);
    m_harmonics->setToolTip(tr("Harmonic selection: copies of each shape you draw with Box, Lasso or Brush Select, "
                               "the same size, moved to 2, 3, 4... times its frequency, to take a sound's overtones "
                               "with it. Tick the ones you want; changing them updates the selection there is"));
    auto *menu = new QMenu(m_harmonics);
    for (int k = 1; k <= 10; ++k) {
        const QString text = k == 1 ? tr("1  (the shape you draw)") : k == 2 ? tr("2  (an octave up)")
                                                                            : QString::number(k);
        QAction *a = menu->addAction(text);
        a->setCheckable(true);
        connect(a, &QAction::triggered, this, [this, k](bool on) {
            const quint64 bit = quint64(1) << k;
            const quint64 set = m_session->harmonics();
            m_session->setHarmonics(on ? set | bit : set & ~bit);
            updateHarmonicsButton();
        });
    }
    menu->addSeparator();
    const QPair<QString, quint64> presets[] = {{tr("All"), kHarmAll},
                                              {tr("Odd"), oddHarmonics()},
                                              {tr("Even"), evenHarmonics()},
                                              {tr("Off"), kHarmOff}};
    for (const auto &[name, set] : presets) {
        const quint64 s = set;
        menu->addAction(name, this, [this, s] {
            m_session->setHarmonics(s);
            updateHarmonicsButton();
        });
    }
    m_harmonics->setMenu(menu);
    m_toolsBar->addWidget(m_harmonics);
    updateHarmonicsButton();

    m_brush = new QSpinBox(m_toolsBar);
    m_brush->setRange(4, 120);
    m_brush->setSuffix(tr(" px"));
    m_brush->setToolTip(tr("Brush size"));
    m_brush->setValue(tools->brushPx());
    connect(m_brush, &QSpinBox::valueChanged, tools, &SpectralTools::setBrushPx);
    m_brushAction = m_toolsBar->addWidget(m_brush);
    m_brushAction->setVisible(false);
}

void MainWindow::updateHarmonicsButton() {
    const quint64 set = m_session->harmonics();
    m_harmonics->setText(harmonicsLabel(set));
    const QList<QAction *> acts = m_harmonics->menu()->actions();
    for (int k = 1; k <= 10 && k - 1 < acts.size(); ++k)
        acts[k - 1]->setChecked(set & (quint64(1) << k));
}

void MainWindow::buildDocks() {
    auto addDock = [this](const QString &title, const char *name, QWidget *w, Qt::DockWidgetArea area) {
        auto *dock = new QDockWidget(title, this);
        dock->setObjectName(QString::fromLatin1(name));
        w->setParent(dock);
        dock->setWidget(w);
        addDockWidget(area, dock);
        m_viewMenu->addAction(dock->toggleViewAction());
        return dock;
    };
    m_viewMenu->addSeparator();
    auto *files = new FilesPanel(m_session);
    connect(files, &FilesPanel::closeRequested, this, [this](int i) { closeDocument(i); });
    addDock(tr("Files"), "FilesDock", files, Qt::LeftDockWidgetArea);
    QDockWidget *info = addDock(tr("File Info"), "FileInfoDock", new FileInfoPanel(m_session), Qt::RightDockWidgetArea);
    QDockWidget *markers = addDock(tr("Markers"), "MarkersDock", new MarkersPanel(m_session), Qt::RightDockWidgetArea);
    QDockWidget *history = addDock(tr("History"), "HistoryDock", new HistoryPanel(m_session), Qt::RightDockWidgetArea);
    splitDockWidget(info, markers, Qt::Vertical);
    splitDockWidget(markers, history, Qt::Vertical);
}

void MainWindow::buildStatusBar() {
    const QFont mono = QFontDatabase::systemFont(QFontDatabase::FixedFont);
    m_selectionLabel = new QLabel(this);
    m_selectionLabel->setFont(mono);
    m_timeLabel = new QLabel(this);
    m_timeLabel->setFont(mono);
    m_timeLabel->setToolTip(tr("Position / length"));
    m_deviceLabel = new QLabel(this);
    m_progress = new QProgressBar(this);
    m_progress->setRange(0, 100);
    m_progress->setMaximumWidth(140);
    m_progress->setFormat(tr("Spectral edit %p%"));
    m_progress->hide();
    m_meter = new LevelMeter(this);
    statusBar()->addPermanentWidget(m_progress);
    statusBar()->addPermanentWidget(m_selectionLabel);
    statusBar()->addPermanentWidget(m_deviceLabel);
    statusBar()->addPermanentWidget(m_meter);
    statusBar()->addPermanentWidget(m_timeLabel);
    updateDevice();
}

NoiseDialog *MainWindow::noiseDialog() {
    if (!m_noise)
        m_noise = new NoiseDialog(m_session, this);
    return m_noise;
}

TonesDialog *MainWindow::tonesDialog() {
    if (!m_tones)
        m_tones = new TonesDialog(m_session, this);
    return m_tones;
}

// --- Files -------------------------------------------------------------------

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
    const QStringList paths = QFileDialog::getOpenFileNames(this, tr("Open Audio Files"), dir, tr(kOpenFilter));
    for (const QString &p : paths)
        openFile(p);
}

void MainWindow::newFile() {
    // Upstream's New Audio File: a rate and a channel count.
    QDialog dlg(this);
    dlg.setWindowTitle(tr("New Audio File"));
    auto *form = new QFormLayout(&dlg);
    auto *rate = new QComboBox(&dlg);
    const int rates[] = {8000, 11025, 16000, 22050, 32000, 44100, 48000, 88200, 96000, 176400, 192000};
    QSettings settings;
    const int lastRate = settings.value("newFile/rate", m_session->hasDevice() ? 48000 : 48000).toInt();
    for (int r : rates) {
        rate->addItem(tr("%1 Hz").arg(r), r);
        if (r == lastRate)
            rate->setCurrentIndex(rate->count() - 1);
    }
    auto *channels = new QComboBox(&dlg);
    channels->addItem(tr("Mono"), 1);
    channels->addItem(tr("Stereo"), 2);
    channels->addItem(tr("5.1"), 6);
    channels->addItem(tr("7.1"), 8);
    channels->setCurrentIndex(std::max(0, channels->findData(settings.value("newFile/channels", 2).toInt())));
    form->addRow(tr("Sample rate:"), rate);
    form->addRow(tr("Channels:"), channels);
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dlg);
    connect(buttons, &QDialogButtonBox::accepted, &dlg, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, &dlg, &QDialog::reject);
    form->addRow(buttons);
    if (dlg.exec() != QDialog::Accepted)
        return;
    settings.setValue("newFile/rate", rate->currentData().toInt());
    settings.setValue("newFile/channels", channels->currentData().toInt());
    m_session->newDocument(rate->currentData().toInt(), channels->currentData().toInt());
}

bool MainWindow::save() {
    if (!m_session->isLoaded())
        return false;
    // Save writes without asking only once Save As has chosen the file
    // and format: the opened file's own format is not known exactly
    // (bit depth, encoder settings), so it is never overwritten blindly.
    const auto it = m_saveTargets.constFind(m_session->currentId());
    if (it == m_saveTargets.constEnd())
        return saveAs();
    QString error;
    if (!m_session->saveAs(it->first, it->second, &error)) {
        QMessageBox::warning(this, tr("Could not save"), error);
        return false;
    }
    return true;
}

bool MainWindow::saveAs() {
    if (!m_session->isLoaded())
        return false;
    const QString dir = QSettings().value("files/lastDir").toString();
    const QFileInfo current(m_session->path().isEmpty() ? dir + '/' + m_session->name() : m_session->path());
    QString suggested = current.absoluteFilePath();
    const QString suffix = current.suffix().toLower();
    if (suffix != "wav" && suffix != "flac" && suffix != "mp3")
        suggested = current.absolutePath() + '/' + current.completeBaseName() + ".wav";
    QString filter = suffix == "flac" ? tr(kFlacFilter) : suffix == "mp3" ? tr(kMp3Filter) : tr(kWavFilter);

    QString path = QFileDialog::getSaveFileName(this, tr("Save Audio As"), suggested,
                                                tr(kWavFilter) + ";;" + tr(kFlacFilter) + ";;" + tr(kMp3Filter),
                                                &filter);
    if (path.isEmpty())
        return false;
    QString ext = QFileInfo(path).suffix().toLower();
    if (ext != "wav" && ext != "flac" && ext != "mp3") {
        ext = filter == tr(kFlacFilter) ? "flac" : filter == tr(kMp3Filter) ? "mp3" : "wav";
        path += '.' + ext;
    }

    int bits = m_saveTargets.value(m_session->currentId(), {QString(), m_lastBits}).second;
    if (ext != "mp3") {
        QStringList depths = {tr("16-bit"), tr("24-bit")};
        if (ext == "wav")
            depths << tr("32-bit float");
        const int currentIndex = bits == 16 ? 0 : bits == 32 && ext == "wav" ? 2 : 1;
        bool ok = false;
        const QString pick = QInputDialog::getItem(this, tr("Save Audio As"), tr("Sample format:"), depths,
                                                   currentIndex, false, &ok);
        if (!ok)
            return false;
        const qsizetype i = depths.indexOf(pick);
        bits = i == 0 ? 16 : i == 2 ? 32 : 24;
    }

    QString error;
    QApplication::setOverrideCursor(Qt::WaitCursor);
    const bool ok = m_session->saveAs(path, bits, &error);
    QApplication::restoreOverrideCursor();
    if (!ok) {
        QMessageBox::warning(this, tr("Could not save"), error);
        return false;
    }
    m_saveTargets.insert(m_session->currentId(), {path, bits});
    m_lastBits = bits;
    QSettings().setValue("files/lastDir", QFileInfo(path).absolutePath());
    return true;
}

bool MainWindow::maybeSave() {
    if (!m_session->isDirty())
        return true;
    const auto answer = QMessageBox::warning(this, tr("Unsaved changes"),
                                             tr("%1 has unsaved changes. Save them?").arg(m_session->name()),
                                             QMessageBox::Save | QMessageBox::Discard | QMessageBox::Cancel,
                                             QMessageBox::Save);
    if (answer == QMessageBox::Save)
        return save();
    return answer == QMessageBox::Discard;
}

bool MainWindow::closeDocument(int index) {
    if (index < 0 || index >= m_session->documentCount())
        return true;
    if (m_session->isDocumentDirty(index)) {
        // Shown in front while asking, so it is clear which file it is.
        m_session->setCurrentIndex(index);
        if (!maybeSave())
            return false;
        index = m_session->currentIndex();
    }
    m_saveTargets.remove(m_session->documentId(index));
    m_session->closeDocument(index);
    return true;
}

void MainWindow::askInsertSilence() {
    if (!m_session->isLoaded())
        return;
    bool ok = false;
    const double secs = QInputDialog::getDouble(this, tr("Insert Silence"), tr("Length (seconds):"),
                                                QSettings().value("edit/silenceSecs", 1.0).toDouble(), 0.001,
                                                3600.0, 3, &ok);
    if (!ok)
        return;
    QSettings().setValue("edit/silenceSecs", secs);
    m_session->insertSilence(secs);
}

void MainWindow::escape() {
    // Esc clears the spectral selection first, then the time selection.
    if (m_session->hasSpecSelection())
        m_session->clearSpecSelection();
    else
        m_session->clearSelection();
}

// --- State shown -------------------------------------------------------------

void MainWindow::updateTitle() {
    if (!m_session->isLoaded()) {
        setWindowTitle(tr("AudiForm2QT"));
        return;
    }
    setWindowTitle(
        tr("%1%2 — AudiForm2QT").arg(m_session->isDirty() ? QStringLiteral("• ") : QString(), m_session->name()));
}

void MainWindow::updateTime() {
    const double t = m_session->isPlaying() ? m_session->position() : m_session->cursor();
    m_timeLabel->setText(QStringLiteral("%1 / %2").arg(formatTime(t), formatTime(m_session->duration())));
}

void MainWindow::updateSelectionLabel() {
    if (!m_session->hasSelection()) {
        m_selectionLabel->clear();
        m_selectionLabel->hide();
        return;
    }
    const double a = m_session->selectionStart(), b = m_session->selectionEnd();
    m_selectionLabel->setText(tr("Sel %1–%2 (%3)").arg(formatTime(a), formatTime(b), formatTime(b - a)));
    m_selectionLabel->show();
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

void MainWindow::updateActions() {
    const bool loaded = m_session->isLoaded();
    const bool sel = m_session->hasSelection();
    for (QAction *a : {m_saveAction, m_saveAsAction, m_closeAction, m_insertSilenceAction, m_addMarkerAction})
        a->setEnabled(loaded);
    m_undoAction->setEnabled(m_session->canUndo());
    m_undoAction->setText(m_session->canUndo() ? tr("&Undo %1").arg(m_session->undoLabel()) : tr("&Undo"));
    m_redoAction->setEnabled(m_session->canRedo());
    m_redoAction->setText(m_session->canRedo() ? tr("&Redo %1").arg(m_session->redoLabel()) : tr("&Redo"));
    for (QAction *a : {m_cutAction, m_copyAction, m_deleteAction, m_cropAction, m_silenceAction, m_zoomSelAction})
        a->setEnabled(sel);
    m_pasteAction->setEnabled(loaded && m_session->hasClipboard());
    const bool spec = m_session->hasSpecSelection() && !m_session->isSpecBusy();
    for (QAction *a : std::as_const(m_specActions))
        a->setEnabled(spec);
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

// --- Window events -------------------------------------------------------------

void MainWindow::dragEnterEvent(QDragEnterEvent *e) {
    if (e->mimeData()->hasUrls())
        e->acceptProposedAction();
}

void MainWindow::dropEvent(QDropEvent *e) {
    for (const QUrl &url : e->mimeData()->urls())
        if (url.isLocalFile())
            openFile(url.toLocalFile());
}

void MainWindow::closeEvent(QCloseEvent *e) {
    // Every edited file is offered a save; Cancel keeps the window open.
    for (int i = 0; i < m_session->documentCount(); ++i) {
        if (!m_session->isDocumentDirty(i))
            continue;
        m_session->setCurrentIndex(i);
        if (!maybeSave()) {
            e->ignore();
            return;
        }
    }
    m_session->stop();
    QSettings settings;
    settings.setValue("window/geometry", saveGeometry());
    settings.setValue("window/state", saveState());
    QMainWindow::closeEvent(e);
}
