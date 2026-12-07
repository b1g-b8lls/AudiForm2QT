// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.
// The window around the editors, after AudiForm 2's app/src/ui.rs (2.5):
// the Help menu and the Discord button at the right end of the top row,
// and upstream's command names on the actions for Keyboard Shortcuts
// (keymap.rs), with the commands upstream binds that have no menu item
// here (show a panel, switch editors, step between markers...).
#include "MainWindow.h"

#include <QAction>
#include <QDesktopServices>
#include <QDockWidget>
#include <QMenu>
#include <QMenuBar>
#include <QPushButton>
#include <QApplication>
#include <QSettings>
#include <QStatusBar>
#include <QTabWidget>
#include <QUrl>

#include "Project.h"
#include "Session.h"
#include "dialogs/GuideDialog.h"
#include "multitrack/MixerPanel.h"
#include "multitrack/MultitrackEditor.h"
#include "multitrack/MultitrackView.h"
#include "views/SpectralTools.h"
#include "views/WaveformEditor.h"

namespace {
// AudiForm's Discord server (Help > Join the Discord, and the top row).
const char *kDiscordUrl = "https://discord.gg/HKqn2yk3AY";
// Problems with this program go to its own tracker.
const char *kIssuesUrl = "https://github.com/b1g-b8lls/AudiForm2QT/issues/new";
} // namespace

void MainWindow::buildHelpMenu() {
    QMenu *help = menuBar()->addMenu(tr("&Help"));
    help->setObjectName("HelpMenu");
    QAction *guide = help->addAction(tr("Getting Started..."), this, [this] { GuideDialog::showGuide(this); });
    guide->setObjectName("GettingStarted");
    guide->setToolTip(tr("Short guides to AudiForm 2's editors, tracks, recording, effects, MIDI, 3D Space and AI Stems"));
    help->addSeparator();
    QAction *report = help->addAction(tr("Report a Problem..."), this,
                                      [] { QDesktopServices::openUrl(QUrl(QString::fromLatin1(kIssuesUrl))); });
    report->setObjectName("ReportProblem");
    report->setProperty("af2Cmd", "ReportProblem");
    QAction *discord = help->addAction(tr("Join the Discord..."), this,
                                       [] { QDesktopServices::openUrl(QUrl(QString::fromLatin1(kDiscordUrl))); });
    discord->setObjectName("JoinDiscord");
    discord->setToolTip(tr("AudiForm's Discord server: help, ideas and news"));
    QAction *about = help->addAction(tr("&About AudiForm2QT"), this, &MainWindow::showAbout);
    about->setObjectName("About");
    about->setProperty("af2Cmd", "About");
    help->addAction(tr("About &Qt"), qApp, &QApplication::aboutQt);
    help->setToolTipsVisible(true);

    // The community, a click away at the right end of the top row, in
    // Discord's own colour so it doesn't pass for one more menu.
    auto *button = new QPushButton(tr("Discord"), menuBar());
    button->setObjectName("DiscordButton");
    button->setToolTip(tr("AudiForm's Discord server: help, ideas and news"));
    button->setCursor(Qt::PointingHandCursor);
    button->setFlat(true);
    button->setStyleSheet(QStringLiteral(
        "QPushButton#DiscordButton { background: rgb(88, 101, 242); color: white; font-weight: bold;"
        " border: none; border-radius: 10px; padding: 2px 12px; margin: 2px 4px; }"
        "QPushButton#DiscordButton:hover { background: rgb(108, 121, 255); }"));
    connect(button, &QPushButton::clicked, this, [] { QDesktopServices::openUrl(QUrl(QString::fromLatin1(kDiscordUrl))); });
    menuBar()->setCornerWidget(button, Qt::TopRightCorner);
}

QAction *MainWindow::command(const char *id, const QString &label, std::function<void()> run) {
    auto *a = new QAction(label, this);
    a->setObjectName(QStringLiteral("Cmd:") + QLatin1String(id));
    a->setProperty("af2Cmd", QString::fromLatin1(id));
    a->setShortcutContext(Qt::WindowShortcut);
    connect(a, &QAction::triggered, this, std::move(run));
    addAction(a); // its keys work anywhere in the window
    return a;
}

void MainWindow::buildCommands() {
    if (m_commandsBuilt)
        return;
    m_commandsBuilt = true;
    // Show a panel, as upstream's Window menu commands.
    auto dock = [this](const char *name) {
        return [this, name] {
            if (auto *d = findChild<QDockWidget *>(QLatin1String(name))) {
                d->show();
                d->raise();
            }
        };
    };
    command("ShowEditor", tr("Editor Panel"), [this] { m_center->setCurrentIndex(0); });
    command("ShowMixer", tr("Mixer Panel"), [this] { showCenterTab(m_mixer, true, true); });
    command("ShowProperties", tr("Properties Panel"), dock("FileInfoDock"));
    command("ShowLoudness", tr("Match Loudness Panel"), dock("LoudnessDock"));
    command("ShowRange", tr("Range Panel"), dock("RangeDock"));
    command("ShowLevels", tr("Levels Panel"), dock("LevelsDock"));
    command("ShowMarkers", tr("Markers Panel"), dock("MarkersDock"));
    command("ShowFiles", tr("Files Panel"), dock("FilesDock"));
    command("ShowEffects", tr("Effects Rack Panel"), dock("RackDock"));
    command("ShowPhase", tr("Phase Meter Panel"), dock("PhaseDock"));
    command("ShowSpectrum", tr("Frequency Analysis Panel"), dock("SpectrumDock"));
    command("ShowStatistics", tr("Level Statistics Panel"), dock("StatisticsDock"));
    command("ToggleEditors", tr("Switch Waveform / Multitrack"),
            [this] { m_session->setMultitrack(!m_session->isMultitrack()); });
    command("ResetLayout", tr("Reset Layout"), [this] {
        applyWorkspace(QSettings().value("workspace/current", QStringLiteral("Music")).toString(), true);
    });
    // The playhead to the marker before or after it (or nowhere).
    auto step = [this](bool next) {
        const double now = m_session->isMultitrack() ? m_project->cursor() : m_session->cursor();
        double best = next ? 1e300 : -1e300;
        bool found = false;
        for (const Marker &m : m_session->markers()) {
            if (next ? (m.time > now + 1e-3 && m.time < best) : (m.time < now - 1e-3 && m.time > best)) {
                best = m.time;
                found = true;
            }
        }
        if (!found)
            return;
        m_session->isMultitrack() ? m_project->setCursor(best) : m_session->setCursor(best);
    };
    command("PrevMarker", tr("Move Playhead to Previous Marker"), [step] { step(false); });
    command("NextMarker", tr("Move Playhead to Next Marker"), [step] { step(true); });
    auto toSel = [this](bool end) {
        if (m_session->isMultitrack()) {
            if (m_project->hasSelection())
                m_project->setCursor(end ? m_project->selectionEnd() : m_project->selectionStart());
        } else if (m_session->hasSelection()) {
            m_session->setCursor(end ? m_session->selectionEnd() : m_session->selectionStart());
        }
    };
    command("PlayheadToSelStart", tr("Move Playhead to Selection Start"), [toSel] { toSel(false); });
    command("PlayheadToSelEnd", tr("Move Playhead to Selection End"), [toSel] { toSel(true); });
    command("ZoomInVertical", tr("Taller Tracks"), [this] { m_multi->scaleTrackHeights(1.25); });
    command("ZoomOutVertical", tr("Shorter Tracks"), [this] { m_multi->scaleTrackHeights(0.8); });
    command("MuteClip", tr("Mute/Unmute Selected Clip"), [this] {
        for (const MtClip &c : m_project->clips())
            if (c.selected) {
                m_project->setClipMuted(c.id, !c.muted);
                return;
            }
    });
}

void MainWindow::tagCommands() {
    buildCommands();
    // An action by its text as built here (tr() gives the same in any language).
    const auto actions = commandActions();
    auto byText = [&actions](const QString &text) -> QAction * {
        for (const auto &[path, a] : actions)
            if (a->text() == text)
                return a;
        return nullptr;
    };
    auto byName = [this](const QString &name) { return findChild<QAction *>(name); };
    const QList<QPair<const char *, QAction *>> tags = {
        {"NewFile", byText(tr("&New Audio File…"))},
        {"Open", byText(tr("&Open…"))},
        {"Save", m_saveAction},
        {"SaveAs", m_saveAsAction},
        {"SaveSelectionAs", m_saveSelectionAction},
        {"Close", m_closeAction},
        {"NewSession", byText(tr("New Multitrack Sessio&n…"))}, // --- sessions: (also tagged where it is made)
        {"Exit", byText(tr("&Quit"))},
        {"Undo", m_undoAction},
        {"Redo", m_redoAction},
        {"Cut", m_cutAction},
        {"Copy", m_copyAction},
        {"Paste", m_pasteAction},
        {"Crop", m_cropAction},
        {"Delete", m_deleteAction},
        {"Silence", m_silenceAction},
        {"AddMarker", m_addMarkerAction},
        {"SelectAll", byText(tr("Select &All"))},
        {"ClearSelection", byText(tr("Clear Selectio&n"))},
        {"KeyboardShortcuts", byName(QStringLiteral("KeyboardShortcuts"))},
        {"Preferences", byName(QStringLiteral("Preferences"))},
        {"ZoomIn", m_zoomInAction},
        {"ZoomOut", m_zoomOutAction},
        {"ZoomFull", m_zoomFullAction},
        {"ZoomSelection", m_zoomSelAction},
        {"ToggleSpectral", m_spectralViewAction},
        {"PlayStop", m_playAction},
        {"Pause", m_pauseAction},
        {"Record", m_recordAction},
        {"Loop", m_loopAction},
        {"ToStart", m_toStartAction},
        {"ToEnd", m_toEndAction},
        {"WaveformView", byName(QStringLiteral("ModeWaveform"))},
        {"MultitrackView", byName(QStringLiteral("ModeMultitrack"))},
        {"MoveTool", byName(QStringLiteral("MtTool%1").arg(int(MultitrackView::Move)))},
        {"RazorTool", byName(QStringLiteral("MtTool%1").arg(int(MultitrackView::Razor)))},
        {"TimeSelectTool", byName(QStringLiteral("MtTool%1").arg(int(MultitrackView::TimeSelect)))},
        {"BoxSelectTool", byName(QStringLiteral("Tool%1").arg(int(SpectralTools::BoxSelect)))},
        {"LassoTool", byName(QStringLiteral("Tool%1").arg(int(SpectralTools::LassoSelect)))},
        {"BrushTool", byName(QStringLiteral("Tool%1").arg(int(SpectralTools::BrushSelect)))},
        {"SpotHealTool", byName(QStringLiteral("Tool%1").arg(int(SpectralTools::SpotRepair)))},
        {"SplitAtPlayhead", byText(tr("&Split at Playhead"))},
        {"DuplicateClips", byText(tr("&Duplicate Clips"))},
        {"NudgeLeft", byText(tr("Nudge Clips Left"))},
        {"NudgeRight", byText(tr("Nudge Clips Right"))},
        {"NudgeLeft5", byText(tr("Nudge Clips Left (Big Step)"))},
        {"NudgeRight5", byText(tr("Nudge Clips Right (Big Step)"))},
        {"RippleDeleteClips", byText(tr("Selected Clips"))},
        {"RippleDeleteTime", byText(tr("Time Selection on Every Track"))},
        {"BounceTrack", byText(tr("Bounce Selected Track to New Track"))},
        {"ExportMixdown", byText(tr("Export &Mixdown…"))},
        {"ExportStems", byText(tr("Export Track &Stems…"))},
        {"CloseSession", byText(tr("Close Session"))},
        {"AddAudioTrack", byText(tr("Add &Track"))},
        {"AddBusTrack", byText(tr("Add &Bus"))},
        {"AddMidiTrack", byText(tr("Add M&IDI Track"))}, // upstream's once PR #23 is in
        {"ImportMidi", byText(tr("Import MIDI File…"))},
        {"ExportMidi", byText(tr("Export MIDI File…"))},
        {"CaptureNoisePrint", byText(tr("Capture &Noise Print"))},
        {"ReduceNoise", byText(tr("Reduce Noise with Print…"))},
        {"GenerateNoise", byText(tr("&Noise…"))},
        {"GenerateTones", byText(tr("&Tones…"))},
        {"PluginManager", byName(QStringLiteral("PluginManager"))},
    };
    for (const auto &[id, a] : tags)
        if (a && a->property("af2Cmd").toString().isEmpty())
            a->setProperty("af2Cmd", QString::fromLatin1(id));
}
