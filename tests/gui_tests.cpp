// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.
//
// GUI tests: the real MainWindow, driven with synthetic mouse, wheel and
// key events on the offscreen platform. No audio device is needed (the
// editor works without one).

#include <QWindow>
#include <QAbstractButton>
#include <QAction>
#include <QMenu>
#include <QMessageBox>
#include <QProgressBar> // --- step2-jobs
#include <QProgressDialog> // --- step2-jobs
#include <QKeySequenceEdit>
#include <QRadioButton>
#include <QSpinBox>
#include <type_traits>
#include <QTreeWidget>
#include <QComboBox>
#include <QDataStream>
#include <QFile>
#include <QDir>
#include <QFrame>
#include <QJsonObject>
#include <QJsonArray>  // --- p2-look
#include <QScrollArea> // --- p2-look
#include <QCheckBox>
#include <QLabel>
#include <QListWidget>
#include <QTableWidget>
#include <QTimer>
#include <QLineEdit>
#include <QToolButton>
#include <QSettings>
#include <QSignalSpy>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QTest>
#include <QWheelEvent>
#include <cmath>

#include <QDropEvent>
#include <QElapsedTimer> // --- step2-open
#include <QScreen> // --- step3-mtpaint
#include <QRegularExpression> // --- step2-open
#include <QMimeData>
#include <QSlider>
#include <QStackedWidget>

#include "Brand.h"
#include "Translator.h"
#include <QPainter>
#include <QJsonDocument>
#include <QBuffer>
#include <QFileDialog> // --- p2-tmpl // --- end p2-tmpl
#include "MainWindow.h"
#include "Project.h"
#include "Session.h"
#include <QDialogButtonBox>
#include <QDockWidget>
#include <QPushButton>
#include <QDoubleSpinBox>

#include "dialogs/ClipPropertiesDialog.h"
#include "dialogs/MissingFilesDialog.h"
#include "dialogs/SessionPropertiesDialog.h"
#include "dialogs/EffectDialog.h"
#include "fx/FxModel.h"
#include "fx/FxWidgets.h"
#include "dialogs/ExportDialog.h"
#include "widgets/RackPanel.h"
#include "multitrack/MixerPanel.h"
#include <QTabWidget>
#include "multitrack/MultitrackEditor.h"
#include "multitrack/MultitrackView.h"
#include "multitrack/PianoRoll.h"
#include "Theme.h"
#include "chrome/MallLife.h" // skin tests
#include "chrome/Skin.h"
#include <QMenuBar>
#include <QToolBar>
#include "dialogs/PluginManagerDialog.h"
#include "widgets/StemsPanel.h"
#include "widgets/TasksButton.h" // --- step2-jobs
#include "dialogs/PreferencesDialog.h"
#include "dialogs/GuideDialog.h" // shell-guide
#include "dialogs/GuideScenes.h" // shell-guide
#include <QSet>        // shell-guide
#include <QStatusBar>  // shell-guide
#include "Prefs.h"
#include "widgets/AnalysisPanels.h"
#include "widgets/DiagnosticsPanel.h"
#include "widgets/EqGraph.h"
#include "multitrack/OverviewStrip.h"
#include "multitrack/SpacePanel.h"
#include "dialogs/InstrumentDialog.h"
#include "dialogs/PluginControlsDialog.h"
#include "fx/PluginFace.h" // --- fx
#include "dialogs/SpatializeDialog.h"
#include "dialogs/SpokenWordDialog.h"
#include "multitrack/TrackHeaders.h"
#include "multitrack/Snapping.h" // --- multi: snapping choices
#include "multitrack/Inspector.h" // --- mixwin: the Inspector
#include <QGroupBox> // --- mixwin
// --- chrome: the level knob, frequency zoom, corners, marker, plug-in panels
#include "chrome/Marker.h"
#include "fx/PluginEditorView.h"
#include "views/LevelHud.h"
#include "widgets/DockCorners.h"
// --- end chrome
#include "widgets/Knob.h"
#include "dialogs/GenerateDialog.h"
#include "views/SpectralTools.h"
#include "views/SpectralView.h"
#include "views/TimeRuler.h"
#include "views/TimeView.h"
#include "chrome/Hud.h"
#include "chrome/Backlit.h" // retro chrome tests
#include "chrome/Fonts.h"
#include "chrome/Retro.h"
#include "chrome/Boot.h"     // start-up chrome: boot, splashes,
#include "chrome/Jingles.h"  // jingles and theme pointers
#include "chrome/Pointers.h"
#include "chrome/Splash.h"
#include "chrome/LiveTheme.h" // --- p2-motion
#include <QVBoxLayout> // --- end p2-motion
#include <QPointer>
#include "chrome/HudCaustics.h"
#include "views/WaveformEditor.h"
#include "views/WaveformView.h"
#include "widgets/FilesPanel.h"
#include "widgets/HistoryPanel.h"
#include "views/Readable.h" // --- wave
#include <QContextMenuEvent> // --- wave
#include "widgets/MarkersPanel.h"
#include "dialogs/ShortcutsDialog.h" // --- shell
// --- media
#include <QDockWidget>
#include <QProcess>
#include "multitrack/VideoRow.h"
#include "widgets/VideoPanel.h"
#include "widgets/VisualizerPanel.h"
// --- end media
#include "widgets/Chrome.h" // --- shell
// --- sessions
#include "sessions/SessionDialogs.h"
#include "sessions/SessionFiles.h"
#include <QRadioButton>
#include <functional>
#include <memory>
namespace {
// Runs `f` on the modal dialog named `name` once it shows (f closes it,
// so the exec() that showed it returns).
void sessionsOnModal(const QString &name, std::function<void(QDialog *)> f) {
    auto tick = std::make_shared<std::function<void()>>();
    *tick = [name, f, tick] {
        if (auto *d = qobject_cast<QDialog *>(QApplication::activeModalWidget()); d && d->objectName() == name) {
            f(d);
            return;
        }
        QTimer::singleShot(20, *tick);
    };
    QTimer::singleShot(0, *tick);
}
// With AF2QT_TEST_SHOTS=<dir>, saves a picture of a dialog there.
void sessionsShot(QWidget *w, const char *name) {
    const QString dir = qEnvironmentVariable("AF2QT_TEST_SHOTS");
    if (!dir.isEmpty())
        w->grab().save(QStringLiteral("%1/%2.png").arg(dir, QLatin1String(name)));
}
} // namespace
// --- end sessions

namespace {
// A 16-bit stereo WAV: `secs` of a tone (L, 440 Hz unless asked) and
// silence (R).
bool writeWav(const QString &path, int rate, double secs, double hz = 440.0) {
    QFile f(path);
    if (!f.open(QIODevice::WriteOnly))
        return false;
    const quint32 frames = static_cast<quint32>(rate * secs);
    const quint32 dataBytes = frames * 4;
    QDataStream out(&f);
    out.setByteOrder(QDataStream::LittleEndian);
    out.writeRawData("RIFF", 4);
    out << quint32(36 + dataBytes);
    out.writeRawData("WAVEfmt ", 8);
    out << quint32(16) << quint16(1) << quint16(2) << quint32(rate) << quint32(rate * 4) << quint16(4)
        << quint16(16);
    out.writeRawData("data", 4);
    out << dataBytes;
    for (quint32 i = 0; i < frames; ++i)
        out << qint16(std::lround(12000 * std::sin(2 * M_PI * hz * i / rate))) << qint16(0);
    return true;
}

constexpr double kEps = 1e-3;
} // namespace

// A drag event at `p`: newer Qt takes a QPointF (and deprecates QPoint),
// Qt 6.8 only a QPoint.
template <typename E> E dragEvent(QPointF p, const QMimeData *mime, Qt::KeyboardModifiers mods = {}) {
    if constexpr (std::is_constructible_v<E, QPointF, Qt::DropActions, const QMimeData *, Qt::MouseButtons,
                                          Qt::KeyboardModifiers>)
        return E(p, Qt::CopyAction, mime, Qt::LeftButton, mods);
    else
        return E(p.toPoint(), Qt::CopyAction, mime, Qt::LeftButton, mods);
}

class GuiTests : public QObject {
    Q_OBJECT

private:
    QTemporaryDir m_dir;
    QString m_wav;
    MainWindow *m_win = nullptr;
    Session *s() const { return m_win->session(); }
    WaveformView *wave() const { return m_win->editor()->waveform(); }
    TimeView *view() const { return m_win->editor()->timeView(); }

    // The x of time `t` in the waveform, while the whole file shows.
    int xAt(double t) const {
        const int w = wave()->width() - WaveformView::kLabelWidth;
        return WaveformView::kLabelWidth + static_cast<int>(std::lround(t / s()->duration() * w));
    }

    // With AF2QT_TEST_SHOTS=<dir>, saves a picture of the window there.
    void shot(const char *name) {
        const QString dir = qEnvironmentVariable("AF2QT_TEST_SHOTS");
        if (!dir.isEmpty())
            m_win->grab().save(QStringLiteral("%1/%2.png").arg(dir, QLatin1String(name)));
    }

    // --- p2-motion: with AF2QT_TEST_SHOTS=<dir>, saves `img` there.
    static void motionShot(const QImage &img, const char *name) {
        if (const QString dir = qEnvironmentVariable("AF2QT_TEST_SHOTS"); !dir.isEmpty())
            img.save(QStringLiteral("%1/%2.png").arg(dir, QLatin1String(name)));
    }
    // --- end p2-motion

    void key(int k, Qt::KeyboardModifiers mods = Qt::NoModifier) {
        QTest::keyClick(m_win, static_cast<Qt::Key>(k), mods);
    }


    // --- Multitrack helpers ---
    Project *pr() const { return m_win->project(); }
    MultitrackView *lanes() const { return m_win->multitrack()->lanes(); }

    // The Multitrack in front, showing 0..10 s, with the open file on
    // track 0 at 1 s (3 s long).
    void multitrackWithClip() {
        key(Qt::Key_2, Qt::AltModifier);
        QVERIFY(s()->isMultitrack());
        QVERIFY(pr()->addFileClip(0, 0, 1.0));
        m_win->multitrack()->timeView()->setRange(0, 10);
        QApplication::processEvents();
    }

    QPoint at(double t, int row, double down = 0.5) const {
        const double top = lanes()->rowTop(row);
        const double h = pr()->tracks().value(row).height;
        return QPointF(lanes()->timeToX(t), top + h * down).toPoint();
    }

    void drag(QWidget *w, QPoint a, QPoint b, Qt::KeyboardModifiers mods = {}) {
        QTest::mousePress(w, Qt::LeftButton, mods, a);
        for (int i = 1; i <= 6; ++i)
            QTest::mouseMove(w, a + (b - a) * i / 6);
        QTest::mouseRelease(w, Qt::LeftButton, mods, b);
    }

    SpectralView *spectral() const { return m_win->editor()->spectral(); }

    // Drags in the spectrum from (t0, hz0) to (t1, hz1) in band `band`.
    void specDrag(int band, double t0, double hz0, double t1, double hz1, Qt::KeyboardModifiers mods = {}) {
        const QPoint a = spectral()->toScreen(band, t0, Session::hzToU(hz0)).toPoint();
        const QPoint b = spectral()->toScreen(band, t1, Session::hzToU(hz1)).toPoint();
        QTest::mousePress(spectral(), Qt::LeftButton, mods, a);
        for (int i = 1; i <= 8; ++i)
            QTest::mouseMove(spectral(), a + (b - a) * i / 8);
        QTest::mouseRelease(spectral(), Qt::LeftButton, mods, b);
    }

    // The level of channel `ch` around `t` (RMS over 0.1 s).
    double rmsAt(int ch, double t) const {
        const auto v = s()->samples(ch, static_cast<quint64>(t * s()->rate()), s()->rate() / 10);
        double sum = 0;
        for (float x : v)
            sum += double(x) * x;
        return v.empty() ? 0.0 : std::sqrt(sum / v.size());
    }

    // Waits for a background spectral edit to land.
    bool waitForSpectralEdit() {
        for (int i = 0; i < 200 && s()->isSpecBusy(); ++i)
            QTest::qWait(20);
        QTest::qWait(40); // the tick that applies it
        return !s()->isSpecBusy();
    }

private Q_SLOTS:
    // --- menus: the menu bar is upstream's (ui.rs menus(), 2.5.2), as it
    // stands in the Waveform editor with no file open: the same menus in
    // the same order, each item's text, key, separators and greyed-out
    // ones; the Multitrack menu shows in the Waveform editor too.
    void menuBarIsUpstreams() {
        QVERIFY(m_win->closeDocument(s()->currentIndex()));
        QVERIFY(!s()->isLoaded());
        QVERIFY(!s()->isMultitrack());
        auto items = [](QMenu *m) {
            Q_EMIT m->aboutToShow();
            QStringList out;
            for (QAction *a : m->actions()) {
                if (a->isSeparator()) {
                    out << QStringLiteral("-");
                } else if (a->isVisible()) {
                    QString t = a->text().isEmpty() ? QStringLiteral("[search]") : a->text().remove('&');
                    if (!a->shortcut().isEmpty())
                        t += '\t' + a->shortcut().toString();
                    if (!a->isEnabled())
                        t += QStringLiteral(" (off)");
                    if (a->menu())
                        t += QStringLiteral(" >");
                    out << t;
                }
            }
            return out;
        };
        QStringList tops;
        QHash<QString, QMenu *> menus;
        for (QAction *top : m_win->menuBar()->actions())
            if (top->menu() && top->isVisible()) {
                tops << top->text().remove('&');
                menus.insert(tops.last(), top->menu());
            }
        QCOMPARE(tops, QStringList({"File", "Edit", "Multitrack", "Effects", "Favorites", "View", "Window", "Help"}));
        const QHash<QString, QStringList> want = {
            {"File",
             {"New Audio File\tCtrl+N", "New Multitrack Session...\tCtrl+Shift+N", "New Session from Template >",
              "Open...\tCtrl+O", "Open Recent >", "Import >", "-", "Save\tCtrl+S", "Save As...\tCtrl+Shift+S (off)",
              "Save Selection As...\tCtrl+Alt+S (off)", "Save All", "Save as Session Template...",
              "Restore From Backup... (off)", "-", "Close\tCtrl+W", "Close File (off)",
              "Close All Files\tCtrl+Shift+W (off)", "Close Session (off)", "Close All Sessions", "-",
              "Remove Unused Files", "Collect Session Media (off)", "Export Session Audio...",
              "Session Properties...", "Show in File Manager (off)", "-", "Export >", "-", "Exit\tCtrl+Q"}},
            {"Edit",
             {"Undo\tCtrl+Z (off)", "Redo\tCtrl+Shift+Z", "-", "Cut\tCtrl+X", "Copy\tCtrl+C", "Paste\tCtrl+V",
              "Paste to New File\tCtrl+Shift+V", "Crop\tCtrl+T", "Delete\tDel", "Select All\tCtrl+A", "Add Marker\tM",
              "Set Current Clipboard >", "Adjust Selection >", "-", "Keyboard Shortcuts...\tAlt+K", "Settings..."}},
            {"Multitrack",
             {"Tracks >", "Insert Files...", "-", "Mixdown Session to New File >", "Bounce to New Track >", "-",
              "Metronome >", "-", "Enable Clip Keyframe Editing", "-", "Track Visibility >",
              "Insert Session as Clip...", "Nudge >", "-", "Pause (off)", "Normal Playback", "Loop Playback\tCtrl+L",
              "Skip Selection", "Stop at End of Selection\tShift+V", "Return to Start on Stop\tShift+X",
              "Spoken Word >", "Export >", "-", "Split at Playhead\tCtrl+K", "Duplicate Selected Clips\tCtrl+D (off)",
              "Delete Selected Clip", "-", "Insert Files as Tracks...", "Insert Selected Files as Tracks (off)",
              "Insert Current File at Playhead", "-", "Session Properties..."}},
            {"Effects",
             {"Repeat Last Effect\tShift+R (off)", "Repeat Last Effect with Changes...\tCtrl+R (off)", "-",
              "Edit Clip Effects in Effects Rack (off)", "Edit Track Effects in Effects Rack (off)", "-",
              "Invert (off)", "Reverse (off)", "Silence (off)", "Generate >", "Spectrum >", "-", "Match Loudness",
              "Capture Noise Print\tShift+P (off)", "Reduce Noise with Print...\tCtrl+Shift+P (off)",
              "Auto Heal Selection\tCtrl+U (off)", "-", "[search]", "-", "Amplitude and Compression >",
              "Delay and Echo >", "Diagnostics >", "Filter and EQ >", "Modulation >",
              "Noise Reduction / Restoration >", "Reverb >", "Special >", "Stereo Imagery >", "Time and Pitch >", "-",
              "CLAP, VST3 and VST2 >", "Native (Rust) >", "Audio Plug-In Manager..."}},
            {"Favorites", {"No favorites yet (off)", "-", "Show Favorites Bar"}},
            {"View",
             {"Waveform Editor\t9", "Multitrack Editor\t0", "-", "Show HUD", "Zoom In\t=", "Zoom Out\t-",
              "Zoom to Session\t\\", "Zoom to Selection (off)", "Zoom Out Full\t|", "Taller Tracks\tAlt+= (off)",
              "Shorter Tracks\tAlt+- (off)", "-", "Show/Hide Lanes (Selected Track)\tL (off)",
              "Show/Hide Lanes (All Tracks)\tAlt+L (off)", "MIDI Velocity on Clips", "Time Display >",
              "Follow Playhead", "-", "Visual Effects >", "Theme Pointers", "Theme Colors >", "Theme >"}},
            {"Window",
             {"Properties", "Visualizer", "Inspector", "3D Space", "Piano Roll", "Editor", "Mixer", "Files", "Markers",
              "Effects", "AI Stems", "History", "Levels", "Phase Wheel", "Level Statistics", "Spectrum", "Range",
              "Diagnostics", "Loudness", "Video", "Favorites", "-", "Reset Layout"}},
            {"Help",
             {"Getting Started...", "-", "Report a Problem...", "Check for Updates... (off)", "Join the Discord...",
              "About AudiForm2QT"}},
        };
        for (const QString &t : tops)
            QCOMPARE(items(menus.value(t)), want.value(t));
        // Their submenus, as upstream's.
        auto sub = [&](const QString &top, const QString &name) {
            for (QAction *a : menus.value(top)->actions())
                if (a->menu() && a->text().remove('&') == name)
                    return items(a->menu());
            return QStringList();
        };
        QCOMPARE(sub("File", "Import"), QStringList({"Files as Tracks...\tCtrl+I", "MIDI File..."}));
        QCOMPARE(sub("File", "Export"),
                 QStringList({"Multitrack Mixdown...", "Track Stems...", "Multitrack Session (.sesx)...",
                              "Timeline for Video Editors (.otio)...", "MIDI File...", "Chapters..."}));
        QCOMPARE(sub("Edit", "Adjust Selection"),
                 QStringList({"Move Selection Start Left\tShift+H", "Move Selection Start Right\tShift+J",
                              "Move Selection End Left\tShift+K", "Move Selection End Right\tShift+L"}));
        QCOMPARE(sub("Edit", "Set Current Clipboard").value(0), QStringLiteral("Clipboard 1 (empty)\tCtrl+1"));
        QCOMPARE(sub("Multitrack", "Tracks"),
                 QStringList({"Add Mono Audio Track", "Add Stereo Audio Track", "Add MIDI Track", "Add Bus Track", "-",
                              "Duplicate Selected Track (off)", "Delete Selected Track (off)", "Delete Empty Tracks"}));
        QCOMPARE(sub("Multitrack", "Mixdown Session to New File"),
                 QStringList({"Entire Session", "Time Selection (off)"}));
        QCOMPARE(sub("Multitrack", "Bounce to New Track"),
                 QStringList({"Selected Track (off)", "Time Selection (off)", "Selected Clips Only (off)"}));
        QCOMPARE(sub("Multitrack", "Metronome"), QStringList({"Enable Metronome", "Tempo and Time Signature..."}));
        QCOMPARE(sub("Multitrack", "Spoken Word"),
                 QStringList({"Add Podcast Tracks", "-", "Auto Duck...", "Strip Silence...", "Speaker Balance..."}));
        QCOMPARE(sub("Effects", "Generate"), QStringList({"Noise...", "Tones...", "Silence (5 s)", "Insert Silence... (off)"}));
        QCOMPARE(sub("Effects", "Diagnostics"), QStringList({"Pauses and Dead Air...", "Clicks and Mouth Noise...",
                                                             "Clipped Peaks...", "Mark Sound..."}));
        QCOMPARE(sub("View", "Time Display").size(), 5);
        // With AF2QT_TEST_SHOTS=<dir>: each menu open under the menu bar, in
        // the Analog theme (to set beside upstream's).
        if (const QString dir = qEnvironmentVariable("AF2QT_TEST_SHOTS"); !dir.isEmpty()) {
            Theme::instance()->apply(QStringLiteral("Analog"));
            m_win->resize(1000, 700);
            QApplication::processEvents();
            QMenuBar *bar = m_win->menuBar();
            for (QAction *top : bar->actions()) {
                QMenu *menu = top->menu();
                if (!menu || !top->isVisible())
                    continue;
                const QPoint at = bar->mapTo(m_win, bar->actionGeometry(top).bottomLeft());
                menu->popup(m_win->mapToGlobal(at));
                QTest::qWait(150);
                const QPixmap pop = menu->grab();
                menu->hide();
                QPixmap img = m_win->grab(QRect(0, 0, std::max(at.x() + pop.width() + 40, 560), at.y() + pop.height() + 20));
                QPainter painter(&img);
                painter.drawPixmap(at, pop);
                painter.end();
                img.save(QStringLiteral("%1/menu-%2.png").arg(dir, top->text().remove('&')));
            }
        }

        // No two live items share a key, in either editor (a clash makes Qt
        // fire neither).
        for (bool multi : {false, true}) {
            s()->setMultitrack(multi);
            QApplication::processEvents();
            QHash<QString, QString> seen;
            for (QAction *a : m_win->findChildren<QAction *>()) {
                if (!a->isEnabled() || !a->isVisible() || a->shortcutContext() == Qt::WidgetShortcut ||
                    a->shortcutContext() == Qt::WidgetWithChildrenShortcut || a->associatedObjects().isEmpty())
                    continue;
                for (const QKeySequence &k : a->shortcuts()) {
                    const QString key = k.toString();
                    QVERIFY2(!seen.contains(key), qPrintable(key + ": " + seen.value(key) + " and " + a->text()));
                    seen.insert(key, a->text());
                }
            }
        }
    }
    // --- end menus

    void initTestCase() {
        QStandardPaths::setTestModeEnabled(true); // keep settings out of the user's
        QVERIFY(m_dir.isValid());
        m_wav = m_dir.filePath("tone.wav");
        QVERIFY(writeWav(m_wav, 8000, 3.0));
    }

    void init() {
        QSettings().remove("multitrack/mixerShown");
        QSettings().remove("saveAs"); // the export dialog starts from its defaults
        QSettings().remove("export");
        QSettings().remove("theme"); // the desktop's own look
        QSettings().remove("prefs");
        // Clip keyframe lines (on by default, as upstream's) lie across the
        // clips the tests grab by their middle: off unless a test wants them.
        QSettings().setValue("prefs/clipKeyframes", false);
        QSettings().remove("favorites");
        QSettings().remove("shortcuts");
        QSettings().remove("workspace");
        Prefs::instance()->notify(); // --- p2-trans: and forget the ones read (Return to Start on Stop leaked on)
        // Visual effects at Full: Auto would choose Lite partway through a
        // busy run (and the settings just removed are read afresh).
        Prefs::setVisualsMode(Prefs::VisualsFull);
        m_win = new MainWindow;
        m_win->resize(1000, 600);
        m_win->show();
        QVERIFY(QTest::qWaitForWindowExposed(m_win));
        m_win->activateWindow();
        QVERIFY(QTest::qWaitForWindowActive(m_win));
        QVERIFY(m_win->openFile(m_wav));
    }

    void cleanup() {
        // Edits leave the file dirty; close without the save prompt.
        delete m_win;
        m_win = nullptr;
    }

    // Playback in the Waveform stops with Space, the Pause key and Stop, and
    // shortcuts never clash (a clash makes Qt fire neither action).
    void transportPausesInWaveform() {
        if (!s()->isPlaying()) {
            s()->play();
            QTest::qWait(150);
            if (!s()->isPlaying())
                QSKIP(qPrintable("no audio output here: " + s()->deviceDescription()));
            s()->stop();
        }
        QAction *play = nullptr;
        for (QAction *a : m_win->findChildren<QAction *>())
            if (a->property("af2Cmd").toString() == QLatin1String("PlayStop"))
                play = a;
        QVERIFY(play);
        auto *pause = m_win->findChild<QAction *>("Pause");
        QVERIFY(pause);
        auto ways = QList<std::pair<const char *, std::function<void()>>>{
            {"space", [&] { QTest::keyClick(m_win->focusWidget() ? m_win->focusWidget() : m_win, Qt::Key_Space); }},
            {"play action", [&] { play->trigger(); }},
            {"pause action", [&] { pause->trigger(); }},
        };
        for (const QKeySequence &k : pause->shortcuts())
            ways.push_back({"pause key", [&, k] { QTest::keySequence(m_win, k); }});
        for (auto &[name, how] : ways) {
            play->trigger();
            QTRY_VERIFY2_WITH_TIMEOUT(s()->isPlaying(), name, 2000);
            QTest::qWait(300);
            how();
            QTRY_VERIFY2_WITH_TIMEOUT(!s()->isPlaying(), name, 2000);
            QTest::qWait(300); // and it stays stopped
            QVERIFY2(!s()->isPlaying(), name);
        }
    }

    // The same in the Multitrack, where Stop and Pause also move its cursor.
    void transportPausesInMultitrack() {
        multitrackWithClip();
        transportPausesInWaveform();
    }

    // --- bugs-wave
    // Starts playback in the Waveform editor; false without audio output.
    bool bugWavePlay() {
        s()->play();
        QTest::qWait(150);
        return s()->isPlaying();
    }

    // Saving while playing leaves playback alone (upstream: a save only
    // marks the file saved), and the transport keeps showing it playing.
    void bugWaveSaveKeepsPlaying() {
        if (!bugWavePlay())
            QSKIP(qPrintable("no audio output here: " + s()->deviceDescription()));
        QSignalSpy playing(s(), &Session::playingChanged);
        const af2::ExportOptions o{0, 0, 0, 16, true, 8, false, 320, 2, 0, -16.0, -1.0};
        const QByteArray folder = m_dir.path().toUtf8();
        s()->editor().export_start(0, 0, rust::Str(folder.constData(), static_cast<size_t>(folder.size())),
                                   rust::Str("saved-playing.wav"), o);
        s()->exportStarted();
        for (int i = 0; i < 300 && s()->isExporting(); ++i)
            QTest::qWait(10);
        QTest::qWait(100);
        QVERIFY(!s()->isExporting());
        QVERIFY(s()->path().endsWith("saved-playing.wav"));
        QVERIFY2(s()->isPlaying(), "the save stopped playback");
        for (const QList<QVariant> &e : playing)
            QVERIFY2(e.value(0).toBool(), "the transport was told playback stopped");
    }

    // Clearing a spectral selection while it plays: the whole file is
    // heard again (upstream hands the engine the new program at once).
    void bugWaveSpectralClearWhilePlayingHearsTheFile() {
        // A box well above the 440 Hz tone: its sounds alone are silence.
        specDrag(0, 0.2, 2500.0, 2.8, 3500.0);
        QVERIFY(s()->hasSpecSelection());
        s()->setLooping(true);
        if (!bugWavePlay())
            QSKIP(qPrintable("no audio output here: " + s()->deviceDescription()));
        float loud = 0;
        auto conn = connect(s(), &Session::levels, this, [&loud](float l, float) { loud = std::max(loud, l); });
        QTRY_VERIFY_WITH_TIMEOUT(s()->isPlaying() && s()->position() > 0.3, 3000);
        QTest::qWait(300);
        loud = 0;
        QTest::qWait(300);
        QVERIFY2(loud < 0.05, qPrintable(QString::number(loud)));
        s()->clearSpecSelection();
        QTest::qWait(300);
        loud = 0;
        QTest::qWait(300);
        disconnect(conn);
        QVERIFY(s()->isPlaying());
        QVERIFY2(loud > 0.2, qPrintable(QStringLiteral("still the audition: peak %1").arg(loud)));
    }

    // Stopping an effect's preview leaves the file's cursor where it was
    // (the preview plays the processed selection from its own start;
    // upstream's stop keeps the cursor when the transport didn't play).
    void bugWavePreviewStopKeepsCursor() {
        s()->setSelection(2.0, 3.0);
        s()->setCursor(2.0);
        s()->previewEffect("invert", {});
        if (!s()->isPlaying())
            QSKIP(qPrintable("no audio output here: " + s()->deviceDescription()));
        QTRY_VERIFY_WITH_TIMEOUT(s()->position() > 0.3, 3000);
        // A click in the waveform while previewing moves the cursor only.
        s()->setCursor(1.0);
        QTest::qWait(100);
        QVERIFY(s()->position() < 1.0);
        s()->stop();
        QVERIFY(!s()->isPlaying());
        QVERIFY2(std::abs(s()->cursor() - 1.0) < kEps, qPrintable(QString::number(s()->cursor())));
        QVERIFY(s()->hasSelection());
    }

    // Jumping about in the History panel brings back exactly the audio
    // and markers of each point (small edits keep only what changed).
    void bugWaveHistoryJumpsRestoreEachPoint() {
        auto snap = [this] {
            std::vector<float> all;
            for (int c = 0; c < s()->channels(); ++c) {
                auto v = s()->samples(c, 0, static_cast<int>(s()->frames()));
                all.insert(all.end(), v.begin(), v.end());
            }
            all.push_back(float(s()->markers().size()));
            return all;
        };
        std::vector<std::vector<float>> points{snap()};
        s()->setSelection(0.5, 0.6);
        s()->silence();
        points.push_back(snap());
        s()->addMarker(1.0);
        points.push_back(snap());
        s()->setSelection(1.0, 1.5);
        s()->cut();
        points.push_back(snap());
        s()->toggleChannel(1);
        s()->setSelection(0.1, 0.2);
        s()->paste();
        points.push_back(snap());
        s()->toggleChannel(1);
        s()->clearSelection();
        s()->setCursor(0.3);
        s()->insertSilence(0.25);
        points.push_back(snap());
        auto *list = m_win->findChild<HistoryPanel *>()->findChild<QListWidget *>();
        QVERIFY(list);
        for (int row : {0, 5, 2, 4, 1, 3, 0, 5}) {
            Q_EMIT list->itemClicked(list->item(row));
            QCOMPARE(s()->undoLabels().size(), row);
            QVERIFY2(snap() == points[row], qPrintable(QStringLiteral("point %1").arg(row)));
        }
    }
    // --- end bugs-wave

    // Pan readouts say C at the centre and L/R with the amount elsewhere.
    void panReadsCentreLeftRight() {
        QCOMPARE(panText(0), QStringLiteral("C"));
        QCOMPARE(panText(-50), QStringLiteral("L50"));
        QCOMPARE(panText(100), QStringLiteral("R100"));
    }

    void translationsUseUpstreamKeys() {
        // Qt's form of a string is looked up as upstream's English key.
        QCOMPARE(Translator::toUpstream("Zoom to &Selection"), QStringLiteral("Zoom to Selection"));
        QCOMPARE(Translator::toUpstream("Rock && Roll"), QStringLiteral("Rock & Roll"));
        QCOMPARE(Translator::toUpstream("Saved %1 of %2"), QStringLiteral("Saved {0} of {1}"));
        QCOMPARE(Translator::fromUpstream("Guardado {0} de {1}"), QStringLiteral("Guardado %1 de %2"));
        // The Language choice lists upstream's languages, the system's first.
        PreferencesDialog prefs(m_win->session(), m_win);
        auto *box = prefs.findChild<QComboBox *>("PrefLanguage");
        QVERIFY(box);
        QVERIFY(box->count() >= 11);
        QCOMPARE(box->itemData(0).toString(), QString());
        QVERIFY(box->findData(QStringLiteral("es")) > 0);
    }

    void toolKeysBelongToTheEditorInFront() {
        // At start the Waveform editor: T is its Time tool, and the
        // Multitrack's tools are not on show.
        auto *mtMove = m_win->findChild<QAction *>("MtTool0");
        QVERIFY(mtMove && !mtMove->isVisible());
        m_win->editor()->tools()->setTool(SpectralTools::BoxSelect);
        key(Qt::Key_T);
        // (Upstream 2.5.2: the spectrum keeps its Box Select beside the
        // waveform's tool; both lit.)
        QCOMPARE(m_win->editor()->tools()->tool(), SpectralTools::BoxSelect);
        QVERIFY(m_win->findChild<QAction *>(QStringLiteral("Tool%1").arg(int(SpectralTools::TimeSelect)))->isChecked());
    }

    void opensWholeFile() {
        QCOMPARE(s()->channels(), 2);
        QCOMPARE(s()->rate(), 8000);
        QVERIFY(std::abs(s()->duration() - 3.0) < kEps);
        QCOMPARE(view()->start(), 0.0);
        QVERIFY(std::abs(view()->length() - 3.0) < kEps);
        QVERIFY(!s()->isDirty());
    }

    void dragSelectsAndClickClears() {
        const int y = wave()->height() / 2;
        QTest::mousePress(wave(), Qt::LeftButton, {}, {xAt(1.0), y});
        QTest::mouseMove(wave(), {xAt(1.5), y});
        QTest::mouseMove(wave(), {xAt(2.0), y});
        QTest::mouseRelease(wave(), Qt::LeftButton, {}, {xAt(2.0), y});
        QVERIFY(s()->hasSelection());
        const double tol = s()->duration() / wave()->width() * 2; // two pixels
        QVERIFY(std::abs(s()->selectionStart() - 1.0) < tol);
        QVERIFY(std::abs(s()->selectionEnd() - 2.0) < tol);
        shot("selection");

        // Shift+click extends from the far end.
        QTest::mouseClick(wave(), Qt::LeftButton, Qt::ShiftModifier, {xAt(2.5), y});
        QVERIFY(std::abs(s()->selectionStart() - 1.0) < tol);
        QVERIFY(std::abs(s()->selectionEnd() - 2.5) < tol);

        QTest::mouseClick(wave(), Qt::LeftButton, {}, {xAt(0.5), y});
        QVERIFY(!s()->hasSelection());
        QVERIFY(std::abs(s()->cursor() - 0.5) < tol);
    }

    void cutUndoRedoWithKeys() {
        s()->setSelection(1.0, 2.0);
        key(Qt::Key_X, Qt::ControlModifier);
        QVERIFY(std::abs(s()->duration() - 2.0) < kEps);
        QVERIFY(!s()->hasSelection());
        QVERIFY(std::abs(s()->cursor() - 1.0) < kEps);
        QVERIFY(s()->isDirty());
        QVERIFY(s()->hasClipboard());
        QCOMPARE(s()->undoLabel(), QStringLiteral("Cut"));

        key(Qt::Key_Z, Qt::ControlModifier);
        QVERIFY(std::abs(s()->duration() - 3.0) < kEps);
        key(Qt::Key_Z, Qt::ControlModifier | Qt::ShiftModifier);
        QVERIFY(std::abs(s()->duration() - 2.0) < kEps);
        key(Qt::Key_Y, Qt::ControlModifier); // nothing left to redo
        QVERIFY(std::abs(s()->duration() - 2.0) < kEps);
    }

    void copyPasteAtCursor() {
        s()->setSelection(0.0, 0.5);
        key(Qt::Key_C, Qt::ControlModifier);
        key(Qt::Key_Escape);
        QVERIFY(!s()->hasSelection());
        s()->setCursor(3.0);
        key(Qt::Key_V, Qt::ControlModifier);
        QVERIFY(std::abs(s()->duration() - 3.5) < kEps);
        // The pasted audio is selected.
        QVERIFY(std::abs(s()->selectionStart() - 3.0) < kEps);
        QVERIFY(std::abs(s()->selectionEnd() - 3.5) < kEps);
    }

    void deleteAndCropKeys() {
        s()->setSelection(0.0, 1.0);
        key(Qt::Key_Delete);
        QVERIFY(std::abs(s()->duration() - 2.0) < kEps);
        s()->setSelection(0.5, 1.25);
        key(Qt::Key_T, Qt::ControlModifier);
        QVERIFY(std::abs(s()->duration() - 0.75) < kEps);
        // Showing the whole file before the edit: whole after it too.
        QVERIFY(std::abs(view()->length() - 0.75) < kEps);
    }

    void historyPanelJumps() {
        s()->setSelection(0.0, 1.0);
        s()->deleteSelection();
        s()->setSelection(0.0, 0.5);
        s()->silence();
        auto *list = m_win->findChild<HistoryPanel *>()->findChild<QListWidget *>();
        QVERIFY(list);
        QCOMPARE(list->count(), 3); // Opened, Delete, Silence
        QCOMPARE(list->item(1)->text(), QStringLiteral("• Delete")); // (upstream 2.5.2 wording)

        // Back to as opened, then forward to after Delete.
        QTest::mouseClick(list->viewport(), Qt::LeftButton, {}, list->visualItemRect(list->item(0)).center());
        QVERIFY(std::abs(s()->duration() - 3.0) < kEps);
        QCOMPARE(list->count(), 3); // the redo steps stay listed
        QTest::mouseClick(list->viewport(), Qt::LeftButton, {}, list->visualItemRect(list->item(1)).center());
        QVERIFY(std::abs(s()->duration() - 2.0) < kEps);
        QCOMPARE(s()->redoLabels(), QStringList{QStringLiteral("Silence")});
    }

    void zoomKeysAndWheel() {
        s()->setCursor(1.5);
        key(Qt::Key_Equal);
        QVERIFY(std::abs(view()->length() - 1.5) < kEps);
        QVERIFY(view()->contains(1.5));
        key(Qt::Key_Minus);
        QVERIFY(std::abs(view()->length() - 3.0) < kEps);

        // Ctrl+wheel zooms at the pointer: the time under it stays put.
        const QPointF at(xAt(2.0), wave()->height() / 2.0);
        QWheelEvent wheel(at, wave()->mapToGlobal(at), {}, {0, 120 * 4}, Qt::NoButton, Qt::ControlModifier,
                          Qt::NoScrollPhase, false);
        QApplication::sendEvent(wave(), &wheel);
        QVERIFY(view()->length() < 3.0 * 0.5);
        const double frac = (at.x() - WaveformView::kLabelWidth) / (wave()->width() - WaveformView::kLabelWidth);
        QVERIFY(std::abs(view()->start() + frac * view()->length() - 2.0) < 0.01);

        // Plain wheel scrolls; zoom stops at 32 px per sample.
        const double before = view()->start();
        QWheelEvent scroll(at, wave()->mapToGlobal(at), {}, {0, -120}, Qt::NoButton, Qt::NoModifier,
                           Qt::NoScrollPhase, false);
        QApplication::sendEvent(wave(), &scroll);
        QVERIFY(view()->start() > before);
        for (int i = 0; i < 40; ++i)
            key(Qt::Key_Equal);
        const double pxPerSample = (wave()->width() - WaveformView::kLabelWidth) / (view()->length() * s()->rate());
        QVERIFY(pxPerSample <= 32.0 + 1e-6);
        QVERIFY(pxPerSample > 16.0);
        shot("samples"); // draws the sample-level path

        key(Qt::Key_Bar);
        QVERIFY(std::abs(view()->length() - 3.0) < kEps);

        s()->setSelection(1.0, 1.5);
        // (\ is Zoom to Session, as upstream's; Zoom to Selection has no key.)
        m_win->findChild<QAction *>("ZoomSelection")->trigger();
        QVERIFY(std::abs(view()->start() - 1.0) < kEps);
        QVERIFY(std::abs(view()->length() - 0.5) < kEps);
    }

    void saveAndReload() {
        s()->setSelection(0.0, 1.0);
        s()->deleteSelection();
        for (const char *ext : {"wav", "flac"}) {
            const QString out = m_dir.filePath(QStringLiteral("edited.%1").arg(QLatin1String(ext)));
            QString error;
            QVERIFY2(s()->saveAs(out, 24, &error), qPrintable(error));
            QVERIFY(!s()->isDirty());
            Session fresh;
            QVERIFY2(fresh.load(out, &error), qPrintable(error));
            QCOMPARE(fresh.frames(), s()->frames());
            QCOMPARE(fresh.channels(), 2);
        }
        QString error;
        QVERIFY(!s()->saveAs(m_dir.filePath("nope.ogg"), 24, &error));
        QVERIFY(error.contains("wav"));
    }

    void tabCapsSurviveThemeSwitch() {
        // Panel tabs stay in upstream's spaced capitals after a theme switch
        // (a new style sheet drops widgets' own fonts), and are plain under
        // the win95 chrome.
        auto bar = [&]() -> QTabBar * {
            for (QTabBar *b : m_win->findChildren<QTabBar *>(Qt::FindDirectChildrenOnly))
                if (b->count() > 1)
                    return b;
            return nullptr;
        };
        QVERIFY(bar());
        QCOMPARE(bar()->font().capitalization(), QFont::AllUppercase);
        const QString before = Theme::instance()->current();
        QVERIFY(Theme::instance()->apply("Zero Point"));
        QTRY_COMPARE(bar()->font().capitalization(), QFont::AllUppercase);
        QTabBar *center = m_win->findChild<QTabWidget *>("CenterTabs")->tabBar();
        QTRY_COMPARE(center->font().capitalization(), QFont::AllUppercase);
        QVERIFY(Theme::instance()->apply("Grey Desktop '95"));
        QTRY_VERIFY(bar()->font().capitalization() != QFont::AllUppercase);
        QVERIFY(Theme::instance()->apply(before));
        QTRY_COMPARE(bar()->font().capitalization(), QFont::AllUppercase);
    }

    void upstreamArtwork() {
        // The mark, painted as upstream's hud::logo_mark, in the theme's
        // accents.
        const QPalette pal = m_win->palette();
        const QColor hi = pal.color(QPalette::Highlight);
        const QImage mark = Brand::mark(64, hi, pal.color(QPalette::LinkVisited)).toImage();
        int lit = 0;
        for (int y = 0; y < 64; ++y)
            for (int x = 0; x < 64; ++x)
                lit += qAlpha(mark.pixel(x, y)) > 0;
        QVERIFY2(lit > 300, "the mark draws");
        auto *logo = m_win->findChild<QWidget *>(QStringLiteral("Logo"));
        QVERIFY(logo);
        const QImage g = logo->grab().toImage();
        const QString dir = qEnvironmentVariable("AF2QT_TEST_SHOTS");
        if (!dir.isEmpty())
            g.scaled(g.size() * 4).save(dir + "/logo.png");
        bool accent = false;
        for (int y = 0; y < g.height() && !accent; ++y)
            for (int x = 0; x < std::min(g.width(), int(28 * g.devicePixelRatio())); ++x) {
                const QColor c = g.pixelColor(x, y);
                accent = accent || (c.hsvSaturation() > 120 && c.value() > 120 &&
                                    std::abs(c.hsvHue() - hi.hsvHue()) < 20);
            }
        QVERIFY2(accent, "the logo's mark shows the theme's accent");

        // The window's icon: upstream's own for System, a theme's own
        // picture, or the masks painted in the theme's colours.
        Brand::Look look;
        const QImage zero = Brand::appIconImage(look, 64);
        QCOMPARE(zero.size(), QSize(64, 64));
        look.system = false;
        look.icon = QStringLiteral("solar");
        const QImage solar = Brand::appIconImage(look, 64);
        QCOMPARE(solar.size(), QSize(64, 64));
        QVERIFY(solar != zero);
        look.icon.clear();
        look.background = QColor(10, 6, 20);
        look.panel = QColor(20, 14, 34);
        look.text = QColor(240, 240, 250);
        look.accent = QColor(255, 140, 0);
        look.accentAlt = QColor(170, 60, 255);
        const QImage painted = Brand::appIconImage(look, 128);
        QCOMPARE(painted.size(), QSize(128, 128));
        bool orange = false;
        for (int y = 0; y < 128 && !orange; ++y)
            for (int x = 0; x < 128; ++x) {
                const QColor c = painted.pixelColor(x, y);
                orange = orange || (c.alpha() > 200 && std::abs(c.hsvHue() - 33) < 8 && c.hsvSaturation() > 150);
            }
        QVERIFY2(orange, "the painted icon takes the theme's accent");
        QVERIFY(Brand::appIcon(look).availableSizes().contains(QSize(256, 256)));
        // A theme file's own icon picture, carried in its "assets".
        {
            QImage pic(40, 30, QImage::Format_RGB32);
            pic.fill(QColor(10, 200, 30));
            QByteArray png;
            QBuffer buf(&png);
            buf.open(QIODevice::WriteOnly);
            pic.save(&buf, "PNG");
            const QString dirT = Theme::dataDir() + "/themes";
            QDir().mkpath(dirT);
            QFile f(dirT + "/icon-test.af2theme");
            QVERIFY(f.open(QIODevice::WriteOnly));
            f.write(QJsonDocument(QJsonObject{{"name", "Icon Test"},
                                              {"icon", "mine.png"},
                                              {"assets", QJsonObject{{"mine.png", QString::fromLatin1(
                                                                                     "data:image/png;base64," +
                                                                                     png.toBase64())}}}})
                        .toJson());
            f.close();
            const QString before = Theme::instance()->current();
            QVERIFY(Theme::instance()->apply(QStringLiteral("Icon Test")));
            const QImage ic = QApplication::windowIcon().pixmap(32, 32).toImage();
            QCOMPARE(ic.pixelColor(16, 16).green(), 200);
            QVERIFY(Theme::instance()->apply(before));
            QFile::remove(dirT + "/icon-test.af2theme");
        }
        // The wordmark's slices jolt on a beat in the output (upstream's
        // Fx::update): a flash on a transient, then fading; none when the
        // theme doesn't react, nor for a steady level.
        {
            Brand::Beat b;
            for (int i = 0; i < 30; ++i)
                b.step(1.0 / 30, 0.001, 0.8);
            QCOMPARE(b.pulse, 0.0);
            double most = 0;
            for (int i = 0; i < 6; ++i) {
                b.step(1.0 / 30, 1.0, 0.8);
                most = std::max(most, b.pulse);
            }
            QVERIFY2(most > 0.8, "a beat flash");
            for (int i = 0; i < 60; ++i)
                b.step(1.0 / 30, 1.0, 0.8);
            QCOMPARE(b.pulse, 0.0); // a steady level: no more flashes
            Brand::Beat still;
            for (int i = 0; i < 30; ++i)
                still.step(1.0 / 30, i < 15 ? 0.001 : 1.0, 0.0);
            QCOMPARE(still.pulse, 0.0);
            // And the mark draws the jolt.
            QVERIFY(Brand::mark(128, hi, pal.color(QPalette::LinkVisited)).toImage() !=
                    [&] {
                        QPixmap pm(128, 128);
                        pm.fill(Qt::transparent);
                        QPainter p(&pm);
                        Brand::paintMark(p, QRectF(0, 0, 128, 128), hi, pal.color(QPalette::LinkVisited), 1.0);
                        p.end();
                        return pm.toImage();
                    }());
        }
        if (!dir.isEmpty()) {
            painted.save(dir + "/icon-painted.png");
            solar.scaled(128, 128).save(dir + "/icon-solar.png");
        }
    }

    void spectralRendersOffTheUiThread() {
        auto *sv = m_win->editor()->spectral();
        QVERIFY(m_win->editor()->isSpectralVisible());
        QSignalSpy spy(sv, &SpectralView::rendered);
        // Wait for a picture of the file as it is now.
        auto settle = [&] {
            for (int i = 0; i < 20 && (sv->isRendering() || sv->image().isNull()); ++i) {
                sv->grab();
                spy.wait(2000);
            }
            sv->grab(); // the latest picture asks for nothing more
            if (sv->isRendering())
                spy.wait(2000);
        };
        settle();
        const QImage img = sv->image();
        QVERIFY(!img.isNull());
        QVERIFY(img.height() >= 2 && img.height() % 2 == 0); // two lanes stacked
        auto brightest = [&](int y0, int y1) {
            int best = 0;
            for (int y = y0; y < y1; ++y) {
                const QRgb c = img.pixel(img.width() / 2, y);
                best = std::max(best, qRed(c) + qGreen(c) + qBlue(c));
            }
            return best;
        };
        const int half = img.height() / 2;
        QVERIFY2(brightest(0, half) > 500, "the 440 Hz tone (L) shows");
        QVERIFY2(brightest(half, img.height()) < 40, "the silent channel (R) stays dark");
        shot("spectral");

        // The frequency scale: since upstream 2.5 nothing behind it, the
        // spectrogram showing through to the right edge (area wave), with
        // each band's "Hz" heading; the marks come from upstream's picker.
        {
            const QImage g = sv->grab().toImage();
            const QColor panel = sv->palette().color(QPalette::Window);
            const int x = static_cast<int>((g.width() - 3) * g.devicePixelRatio());
            int same = 0;
            for (int y = 0; y < g.height(); y += 4)
                same += QColor(g.pixel(x, y)) == panel;
            QVERIFY2(same < g.height() / 4 * 0.5, "the spectrogram reaches the right edge");
            const auto ticks = af2::spectral_ticks(24000.0, 1, 200.0f, 16.0f);
            QVERIFY(ticks.size() >= 3);
            QVERIFY(std::any_of(ticks.begin(), ticks.end(), [](const af2::SpecTick &t) { return t.label == "1k"; }));
        }

        // An edit renders again, from the new audio.
        const int before = spy.count();
        s()->setSelection(0.0, 1.0);
        s()->deleteSelection();
        settle();
        QVERIFY(spy.count() > before);

        m_win->editor()->setSpectralVisible(false);
        QVERIFY(sv->isHidden());
        m_win->editor()->setSpectralVisible(true);
        QVERIFY(!sv->isHidden());
    }

    void severalFilesOpenSwitchAndKeepTheirViews() {
        const QString second = m_dir.filePath("second.wav");
        QVERIFY(writeWav(second, 8000, 1.0));
        view()->setRange(1.0, 0.5); // zoomed into the first file
        QVERIFY(m_win->openFile(second));
        QCOMPARE(s()->documentCount(), 2);
        QCOMPARE(s()->currentIndex(), 1);
        QVERIFY(std::abs(s()->duration() - 1.0) < kEps);
        QVERIFY(std::abs(view()->length() - 1.0) < kEps); // a new file shows whole
        QVERIFY(m_win->windowTitle().contains("second.wav"));

        auto *files = m_win->findChild<FilesPanel *>()->list();
        QCOMPARE(files->count(), 2);
        // Back to the first: its view as it was left.
        files->setCurrentRow(0);
        QCOMPARE(s()->currentIndex(), 0);
        QVERIFY(std::abs(s()->duration() - 3.0) < kEps);
        QVERIFY(std::abs(view()->start() - 1.0) < kEps);
        QVERIFY(std::abs(view()->length() - 0.5) < kEps);

        // Opening it again just brings it forward.
        QVERIFY(m_win->openFile(second));
        QCOMPARE(s()->documentCount(), 2);
        QCOMPARE(s()->currentIndex(), 1);

        // Edits are per file; closing one brings the other forward.
        s()->selectAll();
        s()->deleteSelection();
        QVERIFY(s()->isDocumentDirty(1) && !s()->isDocumentDirty(0));
        QVERIFY(files->itemWidget(files->item(1))->findChild<QLabel *>()->text().startsWith(QStringLiteral("•")));
        s()->closeDocument(1);
        QCOMPARE(s()->documentCount(), 1);
        QVERIFY(std::abs(s()->duration() - 3.0) < kEps);
        QCOMPARE(files->count(), 1);
    }

    void eachFileShowsItsOwnSpectrum() {
        // Two files alike but for their tone: the spectrum must follow
        // the switch even though both are at version 1.
        const QString high = m_dir.filePath("high.wav");
        QVERIFY(writeWav(high, 8000, 3.0, 3000.0));
        auto *sv = spectral();
        QSignalSpy spy(sv, &SpectralView::rendered);
        auto settle = [&] {
            for (int i = 0; i < 20; ++i) {
                sv->grab();
                if (!sv->isRendering())
                    break;
                spy.wait(2000);
            }
            sv->grab();
            if (sv->isRendering())
                spy.wait(2000);
        };
        // The row (in the left band) where the tone is brightest.
        auto toneRow = [&] {
            const QImage img = sv->image();
            int best = -1, bestY = -1;
            for (int y = 0; y < img.height() / 2; ++y) {
                const QRgb c = img.pixel(img.width() / 2, y);
                if (qRed(c) + qGreen(c) + qBlue(c) > best) {
                    best = qRed(c) + qGreen(c) + qBlue(c);
                    bestY = y;
                }
            }
            return bestY;
        };
        settle();
        const int low = toneRow();
        QVERIFY(m_win->openFile(high));
        settle();
        const int hi = toneRow();
        QVERIFY2(hi < low - 5, "3 kHz sits well above 440 Hz");
        s()->setCurrentIndex(0);
        settle();
        QCOMPARE(toneRow(), low);
    }

    void newFileThenGenerateTones() {
        s()->closeDocument(0);
        QVERIFY(!s()->isLoaded());
        TonesDialog *dlg = m_win->tonesDialog();
        ToneSettings t;
        t.start.base = 1000.0;
        t.secs = 2.0;
        dlg->setSettingsJson(t.toJson());
        if (const QString dir = qEnvironmentVariable("AF2QT_TEST_SHOTS"); !dir.isEmpty()) {
            dlg->show();
            dlg->grab().save(dir + "/tones-dialog.png");
            m_win->noiseDialog()->show();
            m_win->noiseDialog()->grab().save(dir + "/noise-dialog.png");
            m_win->noiseDialog()->hide();
        }
        dlg->accept(); // nothing open: a new file
        QCOMPARE(s()->documentCount(), 1);
        QVERIFY(s()->name().startsWith("Untitled"));
        QVERIFY(std::abs(s()->duration() - 2.0) < kEps);
        QCOMPARE(s()->undoLabel(), QStringLiteral("Generate"));
        QVERIFY(rmsAt(0, 1.0) > 0.3); // -6 dB sine: RMS about 0.35

        // Noise, inserted at the cursor, right channel left alone.
        NoiseDialog *noise = m_win->noiseDialog();
        NoiseSettings n;
        n.secs = 0.5;
        noise->setSettingsJson(n.toJson());
        const auto place = noise->findChildren<QToolButton *>();
        for (QToolButton *b : place)
            if (b->text() == QStringLiteral("Insert"))
                b->click();
        noise->findChildren<QCheckBox *>().last()->setChecked(false); // R
        s()->setCursor(0.0);
        noise->accept();
        QVERIFY(std::abs(s()->duration() - 2.5) < kEps);
        QVERIFY(rmsAt(0, 0.2) > 0.01);
        QCOMPARE(rmsAt(1, 0.2), 0.0);

        // Built-in presets round-trip through JSON.
        for (const auto &[name, json] : {qMakePair(QString("x"), t.toJson())})
            QVERIFY(ToneSettings::fromJson(json) == t);
        QVERIFY(NoiseSettings::fromJson(QJsonObject{{"color", 3}}).color == 3);
        QVERIFY(NoiseSettings::fromJson(QJsonObject{{"color", 3}}).secs == NoiseSettings().secs);

        // New Audio File: empty, its own name.
        s()->newDocument(44100, 1);
        QCOMPARE(s()->documentCount(), 2);
        QCOMPARE(s()->channels(), 1);
        QCOMPARE(s()->duration(), 0.0);
    }

    void channelSwitchesInTheLabelColumn() {
        const int laneH = wave()->height() / 2;
        // Click the R name: right off (dimmed); edits pass it by.
        QTest::mouseClick(wave(), Qt::LeftButton, {}, {10, laneH + laneH / 2});
        QVERIFY(s()->isChannelOn(0));
        QVERIFY(!s()->isChannelOn(1));
        s()->setSelection(1.0, 2.0);
        s()->deleteSelection();
        QVERIFY(std::abs(s()->duration() - 3.0) < kEps); // length stays
        QVERIFY(rmsAt(0, 1.5) < 1e-6);
        QCOMPARE(s()->undoLabel(), QStringLiteral("Delete (L)"));
        shot("channel-off");
        // Ctrl+click L: L alone (already) -> every channel again.
        QTest::mouseClick(wave(), Qt::LeftButton, Qt::ControlModifier, {10, laneH / 2});
        QVERIFY(s()->isChannelOn(0) && s()->isChannelOn(1));
        // Ctrl+click R: R alone.
        QTest::mouseClick(wave(), Qt::LeftButton, Qt::ControlModifier, {10, laneH + 5});
        QVERIFY(!s()->isChannelOn(0) && s()->isChannelOn(1));
        // Copy takes only the channels on.
        s()->setSelection(0.0, 0.5);
        s()->copy();
        s()->toggleChannel(0); // both on
        QVERIFY(s()->isChannelOn(0));
    }

    void markersWithKeyRulerAndPanel() {
        s()->setCursor(1.0);
        key(Qt::Key_M);
        s()->setCursor(2.0);
        key(Qt::Key_M);
        QCOMPARE(s()->markers().size(), 2);
        QCOMPARE(s()->markers()[0].name, QStringLiteral("Marker 01"));
        QVERIFY(s()->isDirty());
        QCOMPARE(s()->undoLabel(), QStringLiteral("Add marker"));

        auto *table = m_win->findChild<MarkersPanel *>()->table();
        QCOMPARE(table->rowCount(), 2);
        // Rename and make the second a range through the panel.
        table->item(1, 0)->setText(QStringLiteral("Chorus"));
        table->item(1, 2)->setText(QStringLiteral("0.5"));
        const QList<Marker> ms = s()->markers();
        QCOMPARE(ms[1].name, QStringLiteral("Chorus"));
        QVERIFY(std::abs(ms[1].length - 0.5) < kEps);

        // Clicking a range marker on the ruler selects its span.
        auto *ruler = m_win->editor()->findChild<TimeRuler *>();
        s()->setCursor(0.0);
        const int x = WaveformView::kLabelWidth +
                      static_cast<int>(std::lround(2.0 / s()->duration() * (ruler->width() - WaveformView::kLabelWidth)));
        QTest::mouseClick(ruler, Qt::LeftButton, {}, {x, ruler->height() - 3});
        QVERIFY(s()->hasSelection());
        QVERIFY(std::abs(s()->selectionStart() - 2.0) < kEps);
        QVERIFY(std::abs(s()->selectionEnd() - 2.5) < kEps);
        shot("markers");

        // Markers move with edits and come back on undo.
        s()->setSelection(0.0, 0.5);
        s()->deleteSelection();
        QVERIFY(std::abs(s()->markers()[0].time - 0.5) < kEps);
        s()->undo();
        QVERIFY(std::abs(s()->markers()[0].time - 1.0) < kEps);

        // And they are saved with the file.
        const QString out = m_dir.filePath("markers.wav");
        QString error;
        QVERIFY2(s()->saveAs(out, 16, &error), qPrintable(error));
        Session fresh;
        QVERIFY(fresh.load(out, &error));
        QCOMPARE(fresh.markers().size(), 2);
        QCOMPARE(fresh.markers()[1].name, QStringLiteral("Chorus"));
        s()->removeMarker(0);
        QCOMPARE(table->rowCount(), 1);
    }

    void spectralBoxSelectAndRemove() {
        auto *tools = m_win->editor()->tools();
        // Box Select is the spectrum's tool from the start (upstream 2.5.2).
        QCOMPARE(tools->tool(), SpectralTools::BoxSelect);
        // A box around the 440 Hz tone, 1 s to 2 s, in the left band.
        specDrag(0, 1.0, 300.0, 2.0, 650.0);
        QVERIFY(s()->hasSpecSelection());
        QVERIFY(!s()->hasSelection());
        const SpecBounds b = s()->specBounds();
        QVERIFY(std::abs(b.t0 - 1.0) < 0.02 && std::abs(b.t1 - 2.0) < 0.02);
        QVERIFY(std::abs(Session::uToHz(b.u0) - 300.0) < 40.0);
        QVERIFY(spectral()->actionBar()->isVisible());
        shot("spectral-box");

        const double before = rmsAt(0, 1.5);
        QVERIFY(before > 0.2);
        auto *remove = spectral()->actionBar()->findChild<QToolButton *>(QStringLiteral("Remove Selected Area"));
        QVERIFY(remove);
        remove->click();
        QVERIFY(waitForSpectralEdit());
        QCOMPARE(s()->undoLabel(), QStringLiteral("Remove Selected Area"));
        QVERIFY2(rmsAt(0, 1.5) < before * 0.05, "the tone is gone inside the box");
        QVERIFY(std::abs(rmsAt(0, 0.5) - before) < 0.01); // and kept outside it
        s()->undo();
        QVERIFY(std::abs(rmsAt(0, 1.5) - before) < 1e-3);

        // Dragging the right edge stretches the selection.
        const SpecBounds b0 = s()->specBounds();
        const QPointF edge = spectral()->toScreen(0, b0.t1, (b0.u0 + b0.u1) / 2);
        const QPointF to = spectral()->toScreen(0, 2.5, (b0.u0 + b0.u1) / 2);
        QTest::mousePress(spectral(), Qt::LeftButton, {}, edge.toPoint());
        QTest::mouseMove(spectral(), ((edge + to) / 2).toPoint());
        QTest::mouseMove(spectral(), to.toPoint());
        QTest::mouseRelease(spectral(), Qt::LeftButton, {}, to.toPoint());
        QVERIFY(std::abs(s()->specBounds().t1 - 2.5) < 0.02);
        QVERIFY(std::abs(s()->specBounds().t0 - b0.t0) < 1e-6);

        // Shift adds a shape; a plain click clears; Esc clears too.
        specDrag(0, 0.2, 1000.0, 0.6, 2000.0, Qt::ShiftModifier);
        QVERIFY(s()->specBounds().t0 < 0.3);
        key(Qt::Key_Escape);
        QVERIFY(!s()->hasSpecSelection());
        QVERIFY(!spectral()->actionBar()->isVisible());

        // A time selection in the waveform ends a spectral selection.
        specDrag(0, 1.0, 300.0, 2.0, 650.0);
        QVERIFY(s()->hasSpecSelection());
        QTest::mouseClick(wave(), Qt::LeftButton, {}, {xAt(0.5), wave()->height() / 2});
        QVERIFY(!s()->hasSpecSelection());
    }

    void spotRepairAndHarmonics() {
        auto *tools = m_win->editor()->tools();
        // Harmonics: the 2nd too -> two shapes for one box.
        s()->setHarmonics((1u << 1) | (1u << 2));
        tools->setTool(SpectralTools::LassoSelect);
        const QPoint c = spectral()->toScreen(0, 1.5, Session::hzToU(440)).toPoint();
        QTest::mousePress(spectral(), Qt::LeftButton, {}, c + QPoint(-30, -8));
        for (const QPoint d : {QPoint(30, -8), QPoint(30, 8), QPoint(-30, 8), QPoint(-30, -7)})
            QTest::mouseMove(spectral(), c + d);
        QTest::mouseRelease(spectral(), Qt::LeftButton, {}, c + QPoint(-30, -7));
        QVERIFY(s()->hasSpecSelection());
        const SpecBounds lasso = s()->specBounds();
        QVERIFY2(Session::uToHz(lasso.u1) > 700, "the 2nd harmonic's copy reaches past 800 Hz");
        s()->setHarmonics(1u << 1);
        QVERIFY(Session::uToHz(s()->specBounds().u1) < 700);
        s()->clearSpecSelection();

        // Spot Repair paints and repairs on release, as one undo step,
        // and leaves no selection behind.
        tools->setTool(SpectralTools::SpotRepair);
        QVERIFY(!spectral()->actionBar()->isVisible());
        specDrag(0, 1.4, 440.0, 1.6, 440.0);
        QVERIFY(waitForSpectralEdit());
        QCOMPARE(s()->undoLabel(), QStringLiteral("Spot Repair"));
        QVERIFY(!s()->hasSpecSelection());

        // Choosing a spectral tool shows the spectrum.
        m_win->editor()->setSpectralVisible(false);
        tools->setTool(SpectralTools::BoxSelect);
        QVERIFY(m_win->editor()->isSpectralVisible());
        tools->setTool(SpectralTools::TimeSelect);
    }

    // --- wave: upstream 2.3.0 -> 2.5.2 in the Waveform editor
    void waveChannelSpeakersAndAltSolo() {
        const int laneH = wave()->height() / 2;
        // Alt+click a channel's name: that channel alone, again: all.
        QTest::mouseClick(wave(), Qt::LeftButton, Qt::AltModifier, {10, laneH + 5});
        QVERIFY(!s()->isChannelOn(0) && s()->isChannelOn(1));
        QTest::mouseClick(wave(), Qt::LeftButton, Qt::AltModifier, {10, laneH + 5});
        QVERIFY(s()->isChannelOn(0) && s()->isChannelOn(1));
        QVERIFY(!s()->speakersAssignable()); // stereo has no speaker menu
        // A 5.1 file: right-click a name, pick a speaker.
        s()->newDocument(8000, 6);
        QVERIFY(s()->speakersAssignable());
        QCOMPARE(s()->channelLongName(2), QStringLiteral("Centre"));
        QCOMPARE(s()->channelSpeaker(0), 0);
        QTimer::singleShot(50, this, [] {
            auto *menu = qobject_cast<QMenu *>(QApplication::activePopupWidget());
            QVERIFY(menu);
            QAction *centre = menu->findChild<QAction *>("Speaker2");
            QVERIFY(centre && !centre->isChecked());
            centre->trigger();
            menu->close();
        });
        const int h = wave()->height() / 6;
        QContextMenuEvent ev(QContextMenuEvent::Mouse, QPoint(10, h / 2), wave()->mapToGlobal(QPoint(10, h / 2)));
        QApplication::sendEvent(wave(), &ev);
        QCOMPARE(s()->undoLabel(), QStringLiteral("Assign Channel 1 to Centre"));
        s()->assignSpeaker(4, 9); // the back pair's left as the left side
        QCOMPARE(s()->channelLongName(5), QStringLiteral("Left surround"));
        QCOMPARE(s()->channelLongName(4), QStringLiteral("Right back"));
        s()->undo();
        QCOMPARE(s()->channelLongName(4), QStringLiteral("Left surround"));
    }

    void waveSpectralMoveEraseDeleteAndTools() {
        auto *tools = m_win->editor()->tools();
        QCOMPARE(tools->tool(), SpectralTools::BoxSelect);
        specDrag(0, 1.0, 300.0, 2.0, 650.0);
        const SpecBounds b = s()->specBounds();
        QVERIFY(b.valid);
        // Dragged from inside: it moves, keeping its size in Hz.
        specDrag(0, 1.5, 440.0, 2.0, 840.0);
        const SpecBounds m = s()->specBounds();
        QVERIFY2(std::abs(m.t0 - (b.t0 + 0.5)) < 0.03, qPrintable(QString::number(m.t0)));
        const double span = Session::uToHz(b.u1) - Session::uToHz(b.u0);
        QVERIFY(std::abs((Session::uToHz(m.u1) - Session::uToHz(m.u0)) - span) < 1.0);
        QVERIFY(Session::uToHz(m.u0) > Session::uToHz(b.u0) + 300);
        // Typed edges (the right-click menu's Low/High edge).
        s()->editor().spec_set_freq_edges(200.0, 900.0);
        s()->specSelectionEdited();
        QVERIFY(std::abs(Session::uToHz(s()->specBounds().u0) - 200.0) < 1.0);
        // A box drawn behind the frequency scale reaches the right edge.
        s()->clearSpecSelection();
        const QPoint a = spectral()->toScreen(0, 2.0, Session::hzToU(300)).toPoint();
        const QPoint e(spectral()->width() - 3, spectral()->toScreen(0, 2.0, Session::hzToU(900)).toPoint().y());
        QTest::mousePress(spectral(), Qt::LeftButton, {}, a);
        QTest::mouseMove(spectral(), (a + e) / 2);
        QTest::mouseMove(spectral(), e);
        QTest::mouseRelease(spectral(), Qt::LeftButton, {}, e);
        QVERIFY2(s()->specBounds().t1 > 2.9, qPrintable(QString::number(s()->specBounds().t1)));
        // Alt with the brush paints it away (the box stays, emptied there);
        // a lone erase stroke selects nothing.
        s()->clearSpecSelection();
        specDrag(0, 1.0, 420.0, 1.3, 470.0);
        QVERIFY(s()->editor().spec_covers(1.15, Session::hzToU(445.0)));
        tools->setTool(SpectralTools::BrushSelect);
        tools->setBrushPx(120);
        specDrag(0, 0.8, 445.0, 1.5, 445.0, Qt::AltModifier);
        QVERIFY(!s()->editor().spec_covers(1.15, Session::hzToU(445.0)));
        s()->clearSpecSelection();
        specDrag(0, 0.8, 445.0, 1.5, 445.0, Qt::AltModifier);
        QVERIFY(!s()->hasSpecSelection());
        // The wheel over the spectrum sizes the brush.
        tools->setBrushPx(24);
        const QPoint c = spectral()->toScreen(0, 1.5, Session::hzToU(440)).toPoint();
        QWheelEvent wheel(c, spectral()->mapToGlobal(c), {}, {0, 120}, Qt::NoButton, Qt::NoModifier,
                          Qt::NoScrollPhase, false);
        QApplication::sendEvent(spectral(), &wheel);
        QVERIFY(tools->brushPx() > 24);
        // Delete with a spectral selection removes the selected area.
        tools->setTool(SpectralTools::BoxSelect);
        specDrag(0, 1.0, 300.0, 2.0, 650.0);
        const double before = rmsAt(0, 1.5);
        key(Qt::Key_Delete);
        QVERIFY(waitForSpectralEdit());
        QCOMPARE(s()->undoLabel(), QStringLiteral("Remove Selected Area"));
        QVERIFY(rmsAt(0, 1.5) < before * 0.05);
        QVERIFY(std::abs(s()->duration() - 3.0) < kEps);
        // A click on the lit spectral tool turns it off: the spectrum
        // then selects time; Time stays lit.
        auto *box = m_win->findChild<QAction *>(QStringLiteral("Tool%1").arg(int(SpectralTools::BoxSelect)));
        box->trigger();
        QCOMPARE(tools->tool(), SpectralTools::TimeSelect);
        QVERIFY(!box->isChecked());
        QVERIFY(m_win->findChild<QAction *>(QStringLiteral("Tool%1").arg(int(SpectralTools::TimeSelect)))->isChecked());
        box->trigger();
        QCOMPARE(tools->tool(), SpectralTools::BoxSelect);
        QVERIFY(box->isChecked());
    }

    void waveSoloedSelectionsAndHistoryRows() {
        // Only the channels on are edited by a spectral edit (the tone is
        // on the left: with it switched off, it stays).
        s()->toggleChannel(0); // L off
        specDrag(1, 1.0, 300.0, 2.0, 650.0);
        const double left = rmsAt(0, 1.5);
        QVERIFY(left > 0.2 && s()->hasSpecSelection());
        s()->runSpectral(2, QStringLiteral("Remove Selected Area"));
        QVERIFY(waitForSpectralEdit());
        QVERIFY(std::abs(rmsAt(0, 1.5) - left) < 1e-6);
        s()->toggleChannel(0); // both on: now it goes
        s()->runSpectral(2, QStringLiteral("Remove Selected Area"));
        QVERIFY(waitForSpectralEdit());
        QVERIFY(rmsAt(0, 1.5) < left * 0.05);
        // The History panel: the file as opened, then each step; the point
        // the file is at marked.
        auto *list = m_win->findChild<HistoryPanel *>()->findChild<QListWidget *>();
        QCOMPARE(list->item(0)->text(), QStringLiteral("🗁 Open"));
        QVERIFY(list->item(2)->text().startsWith(QStringLiteral("▶ • Remove Selected Area")));
        QVERIFY(list->item(2)->font().bold() && !list->item(1)->font().bold());
        // The dropouts note waits hidden on the status bar.
        auto *drops = m_win->findChild<QLabel *>("Dropouts");
        QVERIFY(drops && drops->isHidden());
        // Words on pictures take a colour that reads there.
        QCOMPARE(Readable::pick({Qt::black}, {QColor(20, 20, 20), Qt::white}), QColor(Qt::white));
        QVERIFY(Readable::contrast(Readable::pick({Qt::white}, {QColor(250, 250, 250)}), Qt::white) >= 4.5);
    }
    // --- end wave

    void multitrackModeAndPlacingFiles() {
        key(Qt::Key_2, Qt::AltModifier);
        QVERIFY(s()->isMultitrack());
        auto *stack = m_win->findChild<QStackedWidget *>("EditorStack");
        QCOMPARE(stack->currentWidget(), static_cast<QWidget *>(m_win->multitrack()));
        QVERIFY(pr()->hasSession());
        QCOMPARE(pr()->tracks().size(), 4);
        QVERIFY(m_win->windowTitle().contains("Multitrack"));
        // Drop the open file (from the Files panel) onto track 2 at 2 s.
        m_win->multitrack()->timeView()->setRange(0, 10);
        auto *mime = new QMimeData;
        mime->setData(kDocMime, QByteArray::number(0));
        const QPointF p = at(2.0, 2);
        auto enter = dragEvent<QDragEnterEvent>(p, mime);
        QApplication::sendEvent(lanes(), &enter);
        QVERIFY(enter.isAccepted());
        auto move = dragEvent<QDragMoveEvent>(p, mime);
        QApplication::sendEvent(lanes(), &move);
        QDropEvent drop(p, Qt::CopyAction, mime, Qt::LeftButton, {});
        QApplication::sendEvent(lanes(), &drop);
        QVERIFY(drop.isAccepted());
        delete mime;
        const QList<MtClip> cs = pr()->clips();
        QCOMPARE(cs.size(), 1);
        QCOMPARE(cs[0].track, 2);
        QVERIFY(std::abs(cs[0].start - 2.0) < 0.05);
        QVERIFY(std::abs(cs[0].length - 3.0) < kEps);
        QCOMPARE(s()->undoLabel(), QStringLiteral("Add clip"));
        auto *history = m_win->findChild<HistoryPanel *>()->findChild<QListWidget *>();
        QCOMPARE(history->count(), 2); // Opened, Add clip
        shot("multitrack");
        // Undo with the key, in this mode: the session's history.
        key(Qt::Key_Z, Qt::ControlModifier);
        QVERIFY(pr()->clips().isEmpty());
        QVERIFY(std::abs(s()->duration() - 3.0) < kEps); // the file is untouched
        // Back to the Waveform editor: its own history again.
        key(Qt::Key_1, Qt::AltModifier);
        QVERIFY(!s()->isMultitrack());
        QCOMPARE(stack->currentWidget(), static_cast<QWidget *>(m_win->editor()));
        QCOMPARE(history->count(), 1);
    }

    // --- drop-ghost
    // Files dragged from the file manager over the lanes: a ghost per file
    // where it will land (upstream's layout_drop), at its real length with
    // its sound drawn in, following the pointer and Alt; the drop puts the
    // clips exactly there; leaving takes the ghosts away.
    void dropGhostShowsWhereFilesLand() {
        key(Qt::Key_2, Qt::AltModifier);
        QVERIFY(s()->isMultitrack());
        QCOMPARE(pr()->tracks().size(), 4);
        // Tracks: audio 0, audio 1, bus 2, audio 3, audio 4.
        const quint64 bus = pr()->addTrack(true);
        pr()->moveTrack(bus, 2);
        QCOMPARE(pr()->tracks().size(), 5);
        QVERIFY(pr()->tracks()[2].isBus());
        m_win->multitrack()->timeView()->setRange(0, 10);
        QApplication::processEvents();
        const QString a = m_dir.filePath("ghost/1 a.wav"), b = m_dir.filePath("ghost/02 b.wav");
        QDir().mkpath(m_dir.filePath("ghost"));
        QVERIFY(writeWav(a, 8000, 2.5));
        QVERIFY(writeWav(b, 8000, 1.5, 220.0));
        QVERIFY(QFile(m_dir.filePath("ghost/notes.txt")).open(QIODevice::WriteOnly));
        QMimeData mime;
        mime.setUrls({QUrl::fromLocalFile(b), QUrl::fromLocalFile(a)}); // natural order: a first
        auto enterAt = [&](const QPointF &p, Qt::KeyboardModifiers mods = {}) {
            auto enter = dragEvent<QDragEnterEvent>(p, &mime, mods);
            QApplication::sendEvent(lanes(), &enter);
            return enter.isAccepted();
        };
        auto moveTo = [&](const QPointF &p, Qt::KeyboardModifiers mods = {}) {
            auto move = dragEvent<QDragMoveEvent>(p, &mime, mods);
            QApplication::sendEvent(lanes(), &move);
            QVERIFY(move.isAccepted());
        };
        const QPointF p1 = at(2.0, 1);
        QVERIFY(enterAt(p1));
        moveTo(p1);
        // Lengths from the files' headers, then their sound, read apart.
        auto allRead = [this] {
            const QList<MultitrackView::Ghost> g = lanes()->dropGhosts();
            return g.size() == 2 && std::all_of(g.cbegin(), g.cend(), [](const auto &x) { return x.known && x.hasPeaks; });
        };
        QTRY_VERIFY_WITH_TIMEOUT(allRead(), 5000);
        QList<MultitrackView::Ghost> g = lanes()->dropGhosts();
        const double t1 = lanes()->dropTime(p1.x());
        QCOMPARE(g[0].name, QStringLiteral("1 a.wav"));
        QCOMPARE(g[0].track, 1);
        QCOMPARE(g[0].start, t1);
        QVERIFY(std::abs(g[0].length - 2.5) < kEps);
        QVERIFY(std::abs(g[0].rect.left() - lanes()->timeToX(t1)) < 0.5);
        QVERIFY(std::abs(g[0].rect.width() - (lanes()->timeToX(t1 + 2.5) - lanes()->timeToX(t1))) < 0.5);
        QVERIFY(g[0].rect.top() > lanes()->rowTop(1) && g[0].rect.bottom() < lanes()->rowTop(2));
        // The second skips the bus: the next audio track.
        QCOMPARE(g[1].name, QStringLiteral("02 b.wav"));
        QCOMPARE(g[1].track, 3);
        QVERIFY(std::abs(g[1].length - 1.5) < kEps);
        shot("drop-ghost");
        // Moving: onto the last audio track, the second on a new track below.
        const QPointF p2 = at(5.0, 4);
        moveTo(p2);
        g = lanes()->dropGhosts();
        const double t2 = lanes()->dropTime(p2.x());
        QCOMPARE(g[0].track, 4);
        QCOMPARE(g[0].start, t2);
        QCOMPARE(g[1].track, -1);
        QCOMPARE(g[1].newTrack, 0);
        QVERIFY(g[1].rect.top() >= lanes()->rowTop(5));
        // Alt: one after another on that track.
        moveTo(p2, Qt::AltModifier);
        g = lanes()->dropGhosts();
        QCOMPARE(g[0].track, 4);
        QCOMPARE(g[1].track, 4);
        QVERIFY(std::abs(g[1].start - (t2 + 2.5)) < kEps);
        // Leaving takes them away.
        QDragLeaveEvent leave;
        QApplication::sendEvent(lanes(), &leave);
        QVERIFY(lanes()->dropGhosts().isEmpty());
        // Dropped with Alt: the clips where the ghosts were, in one step.
        QVERIFY(enterAt(p2, Qt::AltModifier));
        moveTo(p2, Qt::AltModifier);
        const QList<MultitrackView::Ghost> alt = lanes()->dropGhosts();
        QCOMPARE(alt.size(), 2);
        QDropEvent drop(p2, Qt::CopyAction, &mime, Qt::LeftButton, Qt::AltModifier);
        QApplication::sendEvent(lanes(), &drop);
        QVERIFY(drop.isAccepted());
        QVERIFY(lanes()->dropGhosts().isEmpty());
        QList<MtClip> cs = pr()->clips();
        QCOMPARE(cs.size(), 2);
        for (int i = 0; i < 2; ++i) {
            const auto c = std::find_if(cs.cbegin(), cs.cend(), [&](const MtClip &c) { return c.name == alt[i].name; });
            QVERIFY(c != cs.cend());
            QCOMPARE(c->track, alt[i].track);
            QVERIFY(std::abs(c->start - alt[i].start) < kEps);
            QVERIFY(std::abs(c->length - alt[i].length) < kEps);
            QVERIFY(std::abs(lanes()->clipRect(*c).left() - alt[i].rect.left()) < 1.0);
        }
        QCOMPARE(pr()->undoLabel(), QStringLiteral("Add 2 clips"));
        QCOMPARE(pr()->tracks().size(), 5);
        // Undone, and dropped without Alt: the second on a new track, named
        // after its file.
        key(Qt::Key_Z, Qt::ControlModifier);
        QVERIFY(pr()->clips().isEmpty());
        QVERIFY(enterAt(p2));
        moveTo(p2);
        const QList<MultitrackView::Ghost> one = lanes()->dropGhosts();
        QDropEvent drop2(p2, Qt::CopyAction, &mime, Qt::LeftButton, {});
        QApplication::sendEvent(lanes(), &drop2);
        QCOMPARE(pr()->tracks().size(), 6);
        QCOMPARE(pr()->tracks()[5].name, QStringLiteral("b"));
        cs = pr()->clips();
        QCOMPARE(cs.size(), 2);
        for (const MtClip &c : cs) {
            const auto &gh = c.name == one[0].name ? one[0] : one[1];
            QCOMPARE(c.track, gh.track >= 0 ? gh.track : 5 + gh.newTrack);
            QVERIFY(std::abs(c.start - gh.start) < kEps);
        }
        // Not audio: not taken by the lanes (the window behind them says
        // it can't open it); a folder: taken, no ghost (searched on the drop).
        QMimeData text;
        text.setUrls({QUrl::fromLocalFile(m_dir.filePath("ghost/notes.txt"))});
        auto notAudio = dragEvent<QDragEnterEvent>(p1, &text);
        static_cast<QObject *>(lanes())->event(&notAudio); // not passed on to the window
        QVERIFY(!notAudio.isAccepted());
        QVERIFY(lanes()->dropGhosts().isEmpty());
        QMimeData folder;
        folder.setUrls({QUrl::fromLocalFile(m_dir.filePath("ghost"))});
        auto dir = dragEvent<QDragEnterEvent>(p1, &folder);
        QApplication::sendEvent(lanes(), &dir);
        QVERIFY(dir.isAccepted());
        QVERIFY(lanes()->dropGhosts().isEmpty());
        QApplication::sendEvent(lanes(), &leave);
    }

    // The open file dragged from the Files panel: its ghost at once, with
    // its sound from the open buffer; a drop below the tracks makes one.
    void dropGhostOfAnOpenFile() {
        key(Qt::Key_2, Qt::AltModifier);
        m_win->multitrack()->timeView()->setRange(0, 10);
        QApplication::processEvents();
        QMimeData mime;
        mime.setData(kDocMime, QByteArray::number(0));
        const QPointF p = at(3.0, 1);
        auto enter = dragEvent<QDragEnterEvent>(p, &mime);
        QApplication::sendEvent(lanes(), &enter);
        QVERIFY(enter.isAccepted());
        QList<MultitrackView::Ghost> g = lanes()->dropGhosts();
        QCOMPARE(g.size(), 1);
        QVERIFY(g[0].known && g[0].hasPeaks);
        QVERIFY(std::abs(g[0].length - 3.0) < kEps);
        QCOMPARE(g[0].track, 1);
        // Pictures of it in a dark and a light theme (with AF2QT_GHOST_SHOTS=<dir>).
        if (const QString dir = qEnvironmentVariable("AF2QT_GHOST_SHOTS"); !dir.isEmpty()) {
            // A file with some shape to it: decaying hits.
            const QString hits = m_dir.filePath("ghost/hits.wav");
            {
                QDir().mkpath(m_dir.filePath("ghost"));
                QFile f(hits);
                QVERIFY(f.open(QIODevice::WriteOnly));
                const quint32 rate = 8000, frames = rate * 4;
                QDataStream out(&f);
                out.setByteOrder(QDataStream::LittleEndian);
                out.writeRawData("RIFF", 4);
                out << quint32(36 + frames * 2);
                out.writeRawData("WAVEfmt ", 8);
                out << quint32(16) << quint16(1) << quint16(1) << rate << quint32(rate * 2) << quint16(2) << quint16(16);
                out.writeRawData("data", 4);
                out << quint32(frames * 2);
                for (quint32 i = 0; i < frames; ++i) {
                    const double beat = std::fmod(i / double(rate), 0.5);
                    const double env = std::exp(-beat * 9) * (0.4 + 0.6 * ((i / (rate / 2)) % 4 == 0));
                    out << qint16(std::lround(30000 * env * std::sin(2 * M_PI * 180 * i / rate) * (0.7 + 0.3 * std::sin(i * 0.37))));
                }
            }
            QMimeData two;
            two.setUrls({QUrl::fromLocalFile(m_wav), QUrl::fromLocalFile(hits)});
            for (const char *theme : {"Analog", "Mall Pastel '95 (モール・パステル '95)"}) {
                Theme::instance()->apply(QString::fromUtf8(theme));
                QApplication::processEvents();
                auto in = dragEvent<QDragEnterEvent>(at(1.0, 3), &two);
                QApplication::sendEvent(lanes(), &in);
                auto mv = dragEvent<QDragMoveEvent>(at(1.0, 3), &two);
                QApplication::sendEvent(lanes(), &mv);
                QTRY_VERIFY_WITH_TIMEOUT(lanes()->dropGhosts().size() == 2 && lanes()->dropGhosts()[0].hasPeaks &&
                                             lanes()->dropGhosts()[0].known,
                                         5000);
                QApplication::processEvents();
                lanes()->grab().save(QStringLiteral("%1/ghost-%2.png").arg(dir, QString::fromUtf8(theme).section(' ', 0, 0)));
                QDragLeaveEvent out;
                QApplication::sendEvent(lanes(), &out);
            }
            auto again = dragEvent<QDragEnterEvent>(p, &mime);
            QApplication::sendEvent(lanes(), &again);
        }
        const QPointF below(lanes()->timeToX(3.0), lanes()->rowTop(4) + 30);
        auto move = dragEvent<QDragMoveEvent>(below, &mime);
        QApplication::sendEvent(lanes(), &move);
        g = lanes()->dropGhosts();
        QCOMPARE(g.size(), 1);
        QCOMPARE(g[0].track, -1);
        QCOMPARE(g[0].newTrack, 0);
        QDropEvent drop(below, Qt::CopyAction, &mime, Qt::LeftButton, {});
        QApplication::sendEvent(lanes(), &drop);
        QCOMPARE(pr()->tracks().size(), 5);
        const QList<MtClip> cs = pr()->clips();
        QCOMPARE(cs.size(), 1);
        QCOMPARE(cs[0].track, 4);
        QVERIFY(std::abs(cs[0].start - g[0].start) < kEps);
        QCOMPARE(pr()->undoLabel(), QStringLiteral("Add clip"));
    }
    // --- end drop-ghost

    void dragClipsTrimFadeAndGain() {
        multitrackWithClip();
        const quint64 id = pr()->clips()[0].id;
        // Move: grab at 2 s, drop at 4.5 s on track 1 (3.5 s start).
        drag(lanes(), at(2.0, 0, 0.6), at(4.5, 1, 0.6));
        MtClip c = pr()->clips()[0];
        QCOMPARE(c.track, 1);
        QVERIFY2(std::abs(c.start - 3.5) < 0.05, qPrintable(QString::number(c.start)));
        QCOMPARE(s()->undoLabel(), QStringLiteral("Move clip"));
        // Trim the right end in to 5.5 s.
        const QRectF r = lanes()->clipRect(c);
        drag(lanes(), QPointF(r.right() - 1, r.center().y()).toPoint(), at(5.5, 1, 0.6));
        c = pr()->clips()[0];
        QVERIFY2(std::abs(c.end() - 5.5) < 0.05, qPrintable(QString::number(c.end())));
        QCOMPARE(s()->undoLabel(), QStringLiteral("Trim clip"));
        // Fade in by its handle (top left, under the name).
        const QRectF r2 = lanes()->clipRect(c);
        drag(lanes(), QPointF(r2.left() + 3, r2.top() + 15 + 3).toPoint(), at(c.start + 0.5, 1, 0.3));
        c = pr()->clips()[0];
        QVERIFY2(c.fadeIn > 0.3 && c.fadeIn < 0.7, qPrintable(QString::number(c.fadeIn)));
        QCOMPARE(s()->undoLabel(), QStringLiteral("Fade"));
        // Gain: the round handle at the top middle, dragged up.
        const QRectF r3 = lanes()->clipRect(c);
        const QPoint g(static_cast<int>(r3.center().x()), static_cast<int>(r3.top() + 15 + 3));
        drag(lanes(), g, g - QPoint(0, 30));
        c = pr()->clips()[0];
        QVERIFY2(c.gainDb > 2.0, qPrintable(QString::number(c.gainDb)));
        shot("multitrack-edits");
        // Alt-drag leaves the original and moves a copy.
        drag(lanes(), at(4.5, 1, 0.7), at(8.5, 1, 0.7), Qt::AltModifier);
        QCOMPARE(pr()->clips().size(), 2);
        QCOMPARE(s()->undoLabel(), QStringLiteral("Copy clip"));
        // Undo all the way back.
        for (int i = 0; i < 5; ++i)
            key(Qt::Key_Z, Qt::ControlModifier);
        c = pr()->clips()[0];
        QCOMPARE(c.track, 0);
        QVERIFY(std::abs(c.start - 1.0) < kEps);
        QVERIFY(c.id == id);
        // Dragging empty space selects time.
        // --- multi: the Move tool boxes clips there now (upstream 2.4); Time Selection selects time
        lanes()->setTool(MultitrackView::TimeSelect);
        // --- end multi
        drag(lanes(), at(6.0, 2), at(8.0, 2));
        QVERIFY(pr()->hasSelection());
        QVERIFY(std::abs(pr()->selectionStart() - 6.0) < 0.05);
    }

    void razorSplitClipboardAndKeys() {
        multitrackWithClip();
        // R: the Razor; a click splits there.
        key(Qt::Key_R);
        QCOMPARE(lanes()->tool(), MultitrackView::Razor);
        QTest::mouseClick(lanes(), Qt::LeftButton, {}, at(2.5, 0));
        QCOMPARE(pr()->clips().size(), 2);
        QCOMPARE(s()->undoLabel(), QStringLiteral("Split"));
        // V back to Move; Ctrl+K splits under the playhead.
        key(Qt::Key_V);
        QCOMPARE(lanes()->tool(), MultitrackView::Move);
        pr()->selectClip(-1);
        pr()->setCursor(3.5);
        key(Qt::Key_K, Qt::ControlModifier);
        QCOMPARE(pr()->clips().size(), 3);
        // Click a clip, copy, paste at the cursor; delete.
        QTest::mouseClick(lanes(), Qt::LeftButton, {}, at(1.5, 0));
        QCOMPARE(pr()->selectedClips().size(), 1);
        key(Qt::Key_C, Qt::ControlModifier);
        pr()->setCursor(6.0);
        key(Qt::Key_V, Qt::ControlModifier);
        QCOMPARE(pr()->clips().size(), 4);
        QCOMPARE(s()->undoLabel(), QStringLiteral("Paste clip"));
        key(Qt::Key_D, Qt::ControlModifier); // duplicate the pasted one
        QCOMPARE(pr()->clips().size(), 5);
        key(Qt::Key_Delete);
        QCOMPARE(pr()->clips().size(), 4);
        // T: Time Selection here (and not the spectral tool's T).
        key(Qt::Key_T);
        QCOMPARE(lanes()->tool(), MultitrackView::TimeSelect);
        key(Qt::Key_Escape);
        QVERIFY(pr()->selectedClips().isEmpty());
    }

    void mixerRoutingAndHeaders() {
        multitrackWithClip();
        auto *mixer = m_win->findChild<MixerPanel *>();
        QVERIFY(mixer);
        QVERIFY(m_win->isCenterTabShown(mixer)); // a tab by the editor, as upstream's
        m_win->centerTabs()->setCurrentWidget(mixer);
        QVERIFY(mixer->isVisible());
        const quint64 bus = pr()->addTrack(true);
        QCOMPARE(pr()->tracks().size(), 5);
        QVERIFY(mixer->strip(4));
        const quint64 t0 = pr()->tracks()[0].id;
        QVERIFY(pr()->setOutput(t0, static_cast<qint64>(bus)));
        QCOMPARE(pr()->tracks()[0].output, static_cast<qint64>(bus));
        QVERIFY(!pr()->setOutput(bus, static_cast<qint64>(bus)));
        pr()->addSend(pr()->tracks()[1].id, bus);
        QCOMPARE(pr()->sends(pr()->tracks()[1].id).size(), 1);
        // The fader: one undo step, the session dirty.
        QSlider *fader = mixer->findChildren<QSlider *>().value(0);
        QVERIFY(fader);
        auto *strip0 = mixer->strip(0);
        QSlider *f0 = nullptr;
        for (QSlider *sl : strip0->findChildren<QSlider *>())
            if (sl->orientation() == Qt::Vertical)
                f0 = sl;
        QVERIFY(f0);
        f0->setValue(static_cast<int>(MixerPanel::faderPos(-6.0) * 1000));
        QVERIFY(std::abs(pr()->tracks()[0].volumeDb + 6.0f) < 0.2f);
        QCOMPARE(s()->undoLabel(), QStringLiteral("Mixer"));
        QVERIFY(pr()->isDirty());
        QVERIFY(std::abs(MixerPanel::faderDb(MixerPanel::faderPos(-12.0)) + 12.0) < 1e-3);
        // Header Mute and Solo.
        TrackHeader *h1 = m_win->multitrack()->headers()->header(1);
        h1->soloButton()->click();
        QVERIFY(pr()->tracks()[1].solo);
        QVERIFY(!pr()->tracks()[2].heard);
        QVERIFY(pr()->tracks()[4].heard); // the bus it sends to
        h1->muteButton()->click();
        QVERIFY(pr()->tracks()[1].mute);
        shot("mixer");
        // Delete the bus: routes to it go.
        pr()->deleteTrack(bus);
        QCOMPARE(pr()->tracks()[0].output, qint64(-1));
        QVERIFY(pr()->sends(pr()->tracks()[1].id).isEmpty());
    }

    void sessionSaveOpenAndMixdown() {
        multitrackWithClip();
        pr()->addFileClip(0, 1, 2.0);
        s()->addMarkerAtPlayhead(); // the session's markers in this mode
        QCOMPARE(s()->markers().size(), 1);
        const QString path = m_dir.filePath("Show.audfrm");
        QString error;
        QVERIFY2(pr()->save(path, &error), qPrintable(error));
        QVERIFY(!pr()->isDirty());
        QCOMPARE(pr()->name(), QStringLiteral("Show"));
        QVERIFY(m_win->windowTitle().contains("Show"));

        const QString mix = m_dir.filePath("mix.wav");
        QVERIFY2(pr()->mixdown(mix, 16, false, &error), qPrintable(error));
        Session check;
        QVERIFY(check.load(mix, &error));
        QVERIFY2(std::abs(check.duration() - 5.0) < 0.01, qPrintable(QString::number(check.duration())));

        // A fresh window opens it (by its extension) with its file.
        MainWindow other;
        QVERIFY(other.openFile(path));
        QVERIFY(other.session()->isMultitrack());
        QCOMPARE(other.project()->clips().size(), 2);
        QCOMPARE(other.session()->documentCount(), 1);
        QCOMPARE(other.session()->markers().size(), 1);
        QVERIFY(!other.project()->clips()[0].missing);
    }

    void automationLanes() {
        multitrackWithClip();
        const quint64 t0 = pr()->tracks()[0].id;
        pr()->showLanes(t0, true);
        QList<MtLane> ls = pr()->lanes(static_cast<qint64>(t0));
        QCOMPARE(ls.size(), 1);
        QCOMPARE(ls[0].label, QStringLiteral("Volume"));
        // The empty lane's line sits at the fader (0 dB): a click there
        // adds a point, dragging it moves it.
        const QRectF row(0, lanes()->rowTop(0), lanes()->width(), pr()->tracks()[0].height);
        const QRectF area = MultitrackView::laneArea(row);
        const double y0 = MultitrackView::valueToY(area, ls[0], 0.0);
        const QPoint a(static_cast<int>(lanes()->timeToX(5.0)), static_cast<int>(std::lround(y0)));
        const double yLow = MultitrackView::valueToY(area, ls[0], -30.0);
        drag(lanes(), a, QPoint(static_cast<int>(lanes()->timeToX(6.0)), static_cast<int>(std::lround(yLow))));
        ls = pr()->lanes(static_cast<qint64>(t0));
        QCOMPARE(ls[0].points.size(), 1);
        QVERIFY2(std::abs(ls[0].points[0].x() - 6.0) < 0.05, qPrintable(QString::number(ls[0].points[0].x())));
        QVERIFY2(std::abs(ls[0].points[0].y() + 30.0) < 2.0, qPrintable(QString::number(ls[0].points[0].y())));
        QCOMPARE(s()->undoLabel(), QStringLiteral("Move Automation Point"));
        QCOMPARE(s()->undoLabels().mid(s()->undoLabels().size() - 3),
                 QStringList({"Add Automation Lane", "Add Automation Point", "Move Automation Point"}));
        // A second point on the line, then a double-click deletes it.
        const double y1 = MultitrackView::valueToY(area, ls[0], -30.0);
        const QPoint b(static_cast<int>(lanes()->timeToX(8.0)), static_cast<int>(std::lround(y1)));
        QTest::mouseClick(lanes(), Qt::LeftButton, {}, b);
        QCOMPARE(pr()->lanes(static_cast<qint64>(t0))[0].points.size(), 2);
        QTest::mouseDClick(lanes(), Qt::LeftButton, {}, b);
        QCOMPARE(pr()->lanes(static_cast<qint64>(t0))[0].points.size(), 1);
        // A Pan lane, shown instead.
        const int pan = pr()->addLane(static_cast<qint64>(t0), 1);
        pr()->setShownLane(static_cast<qint64>(t0), pan);
        QCOMPARE(pr()->lanes(static_cast<qint64>(t0)).size(), 2);
        pr()->setAutomationMode(t0, 3);
        QCOMPARE(pr()->trackOptions(t0).automation, 3);
        // The master's volume lane gets its own row under the tracks.
        QVERIFY(!lanes()->hasMasterRow());
        pr()->addLane(-1, 0);
        QVERIFY(lanes()->hasMasterRow());
        shot("automation");
    }

    void clipPropertiesWindow() {
        multitrackWithClip();
        const quint64 id = pr()->clips()[0].id;
        ClipPropertiesDialog dlg(pr(), id, m_win);
        auto boxes = dlg.findChildren<QCheckBox *>();
        for (QCheckBox *c : boxes)
            if (c->objectName() == QStringLiteral("ClipReverse")) // mixwin: worded as upstream ("Reverse")
                c->setChecked(true);
        auto *mode = dlg.findChildren<QComboBox *>().value(0);
        mode->setCurrentIndex(1); // live stretch
        for (QDoubleSpinBox *sp : dlg.findChildren<QDoubleSpinBox *>())
            if (sp->suffix() == QStringLiteral(" %"))
                sp->setValue(200);
        dlg.accept();
        const af2::ClipProps p = pr()->clipProps(id);
        QVERIFY(p.reversed);
        QCOMPARE(p.stretch_mode, 1);
        QVERIFY(std::abs(pr()->clips()[0].length - 6.0) < 1e-6); // twice as long
        QCOMPARE(s()->undoLabel(), QStringLiteral("Clip properties"));
    }

    void nudgeRippleAndTrackSwitches() {
        multitrackWithClip();
        pr()->addFileClip(0, 0, 5.0);
        QList<MtClip> cs = pr()->clips();
        pr()->selectClip(static_cast<qint64>(cs[0].id));
        const double px = m_win->multitrack()->timeView()->length() / lanes()->width();
        key(Qt::Key_Period, Qt::AltModifier);
        QVERIFY(std::abs(pr()->clips()[0].start - (1.0 + px)) < 1e-6);
        key(Qt::Key_Comma, Qt::AltModifier | Qt::ShiftModifier);
        QVERIFY(std::abs(pr()->clips()[0].start - (1.0 - 4 * px)) < 1e-6);
        QCOMPARE(s()->undoLabel(), QStringLiteral("Nudge clip"));
        // Ripple delete: the later clip moves back by the deleted one's length.
        s()->undo();
        s()->undo();
        pr()->selectClip(static_cast<qint64>(pr()->clips()[0].id));
        pr()->rippleDeleteClips();
        QCOMPARE(pr()->clips().size(), 1);
        QVERIFY(std::abs(pr()->clips()[0].start - 2.0) < 1e-6);
        // Track switches.
        const quint64 t0 = pr()->tracks()[0].id;
        pr()->setTrackFlag(t0, 0, true);
        pr()->setTrackFlag(t0, 2, true);
        QVERIFY(pr()->trackOptions(t0).mono && pr()->trackOptions(t0).solo_safe);
        QCOMPARE(pr()->trackOptions(t0).stereo_clips, 1u);
        QCOMPARE(pr()->setStereo(t0, true), 1);
        pr()->setMasterFlag(false, true);
        QVERIFY(pr()->masterOptions().mono);
    }

    void stemsBounceAndMixdownToFile() {
        multitrackWithClip();
        pr()->addFileClip(0, 1, 2.0);
        QStringList files;
        QString error;
        QVERIFY2(pr()->exportStems(m_dir.path(), "wav", 16, &files, &error), qPrintable(error));
        QCOMPARE(files.size(), 2);
        for (const QString &f : files)
            QVERIFY(QFile::exists(f));
        const quint64 t1 = pr()->tracks()[1].id;
        QVERIFY2(pr()->bounceTrack(t1, m_dir.filePath("bounce.wav"), &error), qPrintable(error));
        QCOMPARE(pr()->tracks().size(), 5);
        QCOMPARE(pr()->tracks()[4].name, QStringLiteral("Track 2 Bounce"));
        QCOMPARE(s()->documentCount(), 2);
        QVERIFY(pr()->mixdownToFile(false, &error));
        QVERIFY(!s()->isMultitrack()); // the new file in the Waveform editor
        QCOMPARE(s()->documentCount(), 3);
        QVERIFY(s()->name().endsWith("Mixdown"));
        QVERIFY(std::abs(s()->duration() - 5.0) < 0.01);
    }

    void severalSessions() {
        multitrackWithClip();
        const QString first = pr()->name();
        // --- sessions: New Multitrack Session asks first (upstream new_dialogs.rs)
        QSettings().setValue("newSession/folder", m_dir.filePath("several"));
        sessionsOnModal("NewSessionDialog", [](QDialog *d) { d->accept(); });
        // --- end sessions
        key(Qt::Key_N, Qt::ControlModifier | Qt::ShiftModifier);
        QCOMPARE(pr()->sessionCount(), 2);
        QVERIFY(pr()->clips().isEmpty());
        auto *list = m_win->findChild<FilesPanel *>()->sessions();
        QCOMPARE(list->count(), 2);
        QTest::mouseClick(list->viewport(), Qt::LeftButton, {}, list->visualItemRect(list->item(1)).center());
        QCOMPARE(pr()->name(), first);
        QCOMPARE(pr()->clips().size(), 1);
        QCOMPARE(list->count(), 2);
        // Closing the one in front (no unsaved-changes prompt for a clean one).
        pr()->closeSession(1);
        QCOMPARE(pr()->sessionCount(), 1);
        QCOMPARE(pr()->name(), first);
    }

    // The left channel's peak around `t` (the 440 Hz tone).
    double peakAt(double t) const {
        const auto v = s()->samples(0, static_cast<quint64>(t * s()->rate()), s()->rate() / 10);
        double m = 0;
        for (float x : v)
            m = std::max(m, double(std::abs(x)));
        return m;
    }

    void effectsMenuAndWindow() {
        // The menu lists the categories with both families.
        QVERIFY(m_win->findChild<QAction *>("Effect:af.reverb"));
        QVERIFY(m_win->findChild<QAction *>("Effect:normalize"));
        const double before = peakAt(0.5);
        s()->setSelection(0.0, 1.0);
        EffectDialog dlg(s(), "af.gain", m_win);
        // The dial columns: a dial per control, its value box in the unit.
        auto *gain = dlg.findChild<Fx::Dial *>();
        QVERIFY(gain);
        QVERIFY(gain->objectName().startsWith("Dial:"));
        Q_EMIT gain->edited(-6.0, true);
        dlg.findChild<QPushButton *>("ApplyEffect")->click();
        QCOMPARE(s()->undoLabel(), QStringLiteral("Gain"));
        QVERIFY2(std::abs(peakAt(0.5) / before - 0.501) < 0.02, qPrintable(QString::number(peakAt(0.5) / before)));
        QVERIFY(std::abs(peakAt(2.0) - before) < 0.01); // outside the selection
        QVERIFY(s()->hasSelection());
        // Remembered for next time.
        EffectDialog again(s(), "af.gain", m_win);
        QCOMPARE(again.values().value(0), -6.0f);
        // A presets list, and effects with no settings go straight in.
        EffectDialog dyn(s(), "af.dynamics", m_win);
        QVERIFY(dyn.findChild<QComboBox *>("EffectPresets")->count() > 1);
        // Every effect's window, for a look (only when shots are asked for).
        if (const QString dir = qEnvironmentVariable("AF2QT_TEST_SHOTS"); !dir.isEmpty()) {
            QDir().mkpath(dir + "/fx");
            // The catalogue, and the effects reached from inside another
            // one's window (the Reverb's impulse responses).
            QStringList ids{"af.convolution_reverb", "af.studio_reverb"};
            for (const af2::FxCategory &cat : af2::fx_catalog())
                for (const af2::FxEntry &e : cat.entries)
                    ids << QString::fromUtf8(e.id.data(), static_cast<qsizetype>(e.id.size()));
            for (const QString &id : ids) {
                {
                    EffectDialog w(s(), id, m_win);
                    w.show();
                    QApplication::processEvents();
                    w.grab().save(dir + "/fx/" + QString(id).replace('/', '_') + ".png");
                }
            }
        }
        if (const QString dir = qEnvironmentVariable("AF2QT_TEST_SHOTS"); !dir.isEmpty()) {
            dyn.show();
            dyn.grab().save(dir + "/effect-dialog.png");
        }
        s()->selectAll();
        m_win->findChild<QAction *>("Effect:af.gain"); // (menu built)
        s()->applyEffect("invert", {});
        QCOMPARE(s()->undoLabel(), QStringLiteral("Invert"));
    }

    // AudiForm2QT's own effects (Mastering, Multiband Compressor,
    // Distortion, Doppler Shifter): in the menu, each with its presets,
    // applied like the rest.
    void moreEffectsWithPresets() {
        const QList<QPair<QString, QString>> fx{{"qt.mastering", "Mastering"},
                                                {"qt.multiband_compressor", "Multiband Compressor"},
                                                {"qt.distortion", "Distortion"},
                                                {"qt.doppler_shifter", "Doppler Shifter"}};
        m_win->findChild<QAction *>("Effect:af.gain"); // (menu built)
        for (const auto &[id, name] : fx) {
            QAction *item = m_win->findChild<QAction *>("Effect:" + id);
            QVERIFY2(item, qPrintable(id));
            QCOMPARE(item->text().remove('&').remove(QStringLiteral("…")).trimmed(), name);
            s()->setSelection(0.0, 1.0);
            EffectDialog dlg(s(), id, m_win);
            auto *presets = dlg.findChild<QComboBox *>("EffectPresets");
            QVERIFY(presets->count() >= 11); // Default and ten or more of its own
            // The second preset of its own, picked.
            const int pick = presets->findText(presets->itemText(2));
            presets->setCurrentIndex(pick);
            Q_EMIT presets->activated(pick);
            dlg.show();
            QApplication::processEvents();
            if (const QString dir = qEnvironmentVariable("AF2QT_TEST_SHOTS"); !dir.isEmpty())
                dlg.grab().save(dir + "/fx-" + id + ".png");
            dlg.findChild<QPushButton *>("ApplyEffect")->click();
            QCOMPARE(s()->undoLabel(), name);
            s()->undo();
        }
    }

    void fileRackLiveThenApplied() {
        auto *dock = m_win->findChild<QDockWidget *>("RackDock");
        dock->show();
        RackPanel *rack = m_win->rack();
        QCOMPARE(rack->kind(), 3); // the file's
        QVERIFY(rack->addEffect("af.gain", false) == 0);
        QCOMPARE(rack->slotCount(), 1);
        // The slot's window: changes go to the rack at once.
        EffectDialog slot(s(), pr(), 3, 0, 0, m_win);
        Q_EMIT slot.findChild<Fx::Dial *>()->edited(-12.0, true);
        QCOMPARE(s()->editor().rack_slots(3, 0)[0].values[0], -12.0f);
        QVERIFY(!s()->isDirty()); // heard live; the file is untouched
        const double before = peakAt(0.5);
        shot("rack");
        rack->findChild<QPushButton *>("RackApply")->click();
        QCOMPARE(s()->undoLabel(), QStringLiteral("Effects Rack"));
        QVERIFY(std::abs(peakAt(0.5) / before - 0.251) < 0.02);
        QCOMPARE(rack->slotCount(), 0);
    }

    void trackRacksMixAndEffectLanes() {
        multitrackWithClip();
        const quint64 t0 = pr()->tracks()[0].id;
        pr()->selectTrack(static_cast<qint64>(t0));
        RackPanel *rack = m_win->rack();
        QCOMPARE(rack->kind(), 0);
        QCOMPARE(rack->targetId(), t0);
        QCOMPARE(rack->addEffect("af.gain", false), 0);
        QCOMPARE(s()->undoLabel(), QStringLiteral("Add effect"));
        EffectDialog slot(s(), pr(), 0, t0, 0, m_win);
        Q_EMIT slot.findChild<Fx::Dial *>()->edited(-6.0, true);
        QCOMPARE(s()->undoLabel(), QString::fromUtf8(af2::fx_name("af.gain").c_str())); // named after the effect
        // The mix goes through it.
        const QString mix = m_dir.filePath("racked.wav");
        QString error;
        QVERIFY2(pr()->mixdown(mix, 32, false, &error), qPrintable(error));
        Session check;
        QVERIFY(check.load(mix, &error));
        const auto v = check.samples(0, static_cast<quint64>(2.0 * check.rate()), check.rate() / 10);
        double m = 0;
        for (float x : v)
            m = std::max(m, double(std::abs(x)));
        QVERIFY2(std::abs(m - 0.366 * 0.501) < 0.02, qPrintable(QString::number(m)));
        // A lane on the Gain value.
        const int lane = pr()->addEffectLane(static_cast<qint64>(t0), 0, 0);
        QVERIFY(lane >= 0);
        const MtLane l = pr()->lanes(static_cast<qint64>(t0)).value(lane);
        QCOMPARE(l.label, QStringLiteral("Gain: Gain"));
        QCOMPARE(l.min, -48.0);
        QCOMPARE(l.value, -6.0);
        // The master's rack, and the Effects menu adds to the track's rack.
        rack->setTarget(1);
        QCOMPARE(rack->kind(), 1);
        QCOMPARE(rack->slotCount(), 0);
        m_win->findChild<QAction *>("Effect:af.reverb")->trigger();
        QCOMPARE(s()->editor().rack_slots(0, t0).size(), size_t(2));
        for (QWidget *w : QApplication::topLevelWidgets())
            if (auto *d = qobject_cast<EffectDialog *>(w))
                d->close();
    }

    void rackRowsTabsAndLevels() {
        multitrackWithClip();
        const quint64 t0 = pr()->tracks()[0].id;
        pr()->selectTrack(static_cast<qint64>(t0));
        auto *dock = m_win->findChild<QDockWidget *>("RackDock");
        dock->show();
        dock->raise();
        RackPanel *rack = m_win->rack();
        // Clip Effects / Track Effects / Master across the top.
        const QList<QToolButton *> tabs = rack->findChildren<QToolButton *>("RackTab");
        QCOMPARE(tabs.size(), 3);
        QVERIFY(tabs[1]->isChecked()); // Track Effects
        QCOMPARE(rack->findChild<QLabel *>("RackTitle")->text(), "Track: " + pr()->tracks()[0].name);
        // Slots keep their row: one on row 4 leaves the rows above empty.
        QCOMPARE(rack->addEffectAt("af.gain", 3, false, false), 0);
        const auto &rows = rack->slotGrid()->rows();
        QCOMPARE(rows[3].slot, 0);
        QCOMPARE(rows[0].slot, -1);
        QCOMPARE(rack->addEffect("af.reverb", false), 1); // after the last
        QCOMPARE(rack->slotGrid()->rows()[4].slot, 1);
        // Picked on a filled row: in place of what is there, one step.
        QCOMPARE(rack->addEffectAt("af.reverb", 3, true, false), 0);
        QCOMPARE(s()->undoLabel(), QStringLiteral("Effects rack"));
        QCOMPARE(rack->slotCount(), 2);
        // Dragged to the top: the slot moves, the rest keep their rows.
        Q_EMIT rack->slotGrid()->moveRequested(1, 0);
        QCOMPARE(s()->undoLabel(), QStringLiteral("Effects rack"));
        QCOMPARE(rack->slotGrid()->rows()[0].slot, 0);
        QCOMPARE(rack->slotGrid()->rows()[3].slot, 1);
        // The power switch.
        Q_EMIT rack->slotGrid()->powerClicked(0);
        QVERIFY(rack->slotGrid()->rows()[0].bypass);
        // The input dial, one undo step.
        rack->findChild<Knob *>("RackInput")->setValue(-60);
        QCOMPARE(s()->editor().rack_info(0, t0).input_db, -6.0f);
        QCOMPARE(s()->undoLabel(), QStringLiteral("Rack levels"));
        shot("rack-track");
        // Clip Effects with no clip selected says how to get one.
        pr()->selectClip(-1);
        tabs[0]->click();
        QCOMPARE(rack->kind(), 2);
        QVERIFY(!rack->findChild<QLabel *>("RackTitle")->isVisible());
        tabs[2]->click();
        QCOMPARE(rack->kind(), 1);
        QCOMPARE(rack->findChild<QLabel *>("RackTitle")->text(), QStringLiteral("Mix: Master"));
    }

    void effectSwitchKeepsTheSlot() {
        multitrackWithClip();
        const quint64 t0 = pr()->tracks()[0].id;
        pr()->selectTrack(static_cast<qint64>(t0));
        RackPanel *rack = m_win->rack();
        QCOMPARE(rack->addEffect("af.reverb", false), 0);
        EffectDialog dlg(s(), pr(), 0, t0, 0, m_win);
        dlg.show();
        // The Reverb's Impulse Response tab: the slot becomes the
        // Convolution Reverb, levels carried over, one undo step.
        dlg.model()->requestEffect("af.convolution_reverb", {{"predelay", 40.0}});
        QTRY_COMPARE(dlg.effect(), QStringLiteral("af.convolution_reverb"));
        const auto slots = s()->editor().rack_slots(0, t0);
        QCOMPARE(slots.size(), size_t(1));
        QCOMPARE(QString::fromUtf8(slots[0].effect.data(), static_cast<qsizetype>(slots[0].effect.size())),
                 QStringLiteral("af.convolution_reverb"));
        QCOMPARE(dlg.model()->get("predelay"), 40.0);
        QCOMPARE(s()->undoLabel(), QStringLiteral("Reverb to Convolution Reverb"));
        // A Tube Master in a rack gets a meter of its own.
        QCOMPARE(rack->addEffect("af.tube_master", false), 1);
        EffectDialog tube(s(), pr(), 0, t0, 1, m_win);
        QVERIFY(tube.model()->tubeMeter);
        tube.model()->tubeMeter();
        QVERIFY(s()->editor().rack_claim_tube_meter(0, t0, 1) > 0);
    }

    // Waits for the background export to land (its message shown).
    bool waitForExport() {
        for (int i = 0; i < 1000 && s()->isExporting(); ++i)
            QTest::qWait(10);
        QTest::qWait(40); // the tick that picks it up
        return !s()->isExporting();
    }

    void exportDialogSaveAsConvertsAndSaveRepeats() {
        ExportDialog dlg(s(), ExportDialog::SaveAs, "tone", m_dir.path(), m_win);
        dlg.findChild<QComboBox *>("ExportFormat")->setCurrentIndex(1); // FLAC
        QCOMPARE(dlg.findChild<QLineEdit *>("ExportName")->text(), QStringLiteral("tone.flac"));
        auto *bits = dlg.findChild<QComboBox *>("ExportBits");
        bits->setCurrentIndex(bits->findData(16));
        QVERIFY2(dlg.summary()->text().startsWith("8000 Hz, stereo, 16-bit FLAC"), qPrintable(dlg.summary()->text()));
        auto *rate = dlg.findChild<QComboBox *>("ExportRate");
        rate->setCurrentIndex(rate->findData(44100u));
        QVERIFY(dlg.summary()->text().startsWith("44100 Hz"));
        if (const QString dir = qEnvironmentVariable("AF2QT_TEST_SHOTS"); !dir.isEmpty()) {
            dlg.show();
            dlg.grab().save(dir + "/export-dialog.png");
        }
        QCOMPARE(dlg.plan().paths.size(), size_t(1));
        dlg.findChild<QPushButton *>("ExportGo")->click();
        QVERIFY(waitForExport());
        QVERIFY(s()->path().endsWith("tone.flac"));
        QCOMPARE(s()->rate(), 44100); // the open file took the conversion
        QVERIFY(!s()->isDirty());
        QCOMPARE(s()->undoLabel(), QStringLiteral("Save As conversion"));
        // Remembered: FLAC next time, 44.1 kHz with it.
        ExportDialog again(s(), ExportDialog::SaveAs, "x", m_dir.path(), m_win);
        QCOMPARE(again.findChild<QComboBox *>("ExportFormat")->currentIndex(), 1);
        QCOMPARE(again.findChild<QComboBox *>("ExportRate")->currentData().toUInt(), 44100u);
        // Through the window: Save As (its dialog answered), then Save
        // writes again without asking.
        // The dialog is modal: answered from a timer armed just before.
        QTimer::singleShot(50, this, [] {
            for (QWidget *w : QApplication::topLevelWidgets())
                if (auto *d = qobject_cast<ExportDialog *>(w); d && d->isVisible()) {
                    d->findChild<QLineEdit *>("ExportName")->setText("again.flac");
                    d->accept();
                }
        });
        m_win->findChild<QAction *>("SaveAs")->trigger();
        QTest::qWait(50);
        QVERIFY(waitForExport());
        QVERIFY(s()->path().endsWith("again.flac"));
        s()->setSelection(0.0, 0.5);
        s()->silence();
        QVERIFY(s()->isDirty());
        // (The offscreen platform leaves no window active after a modal.)
        m_win->activateWindow();
        QVERIFY(QTest::qWaitForWindowActive(m_win));
        key(Qt::Key_S, Qt::ControlModifier);
        QVERIFY(s()->isExporting()); // no dialog this time
        QVERIFY(waitForExport());
        QVERIFY(!s()->isDirty());
        QVERIFY(s()->path().endsWith("again.flac"));
    }

    void exportDialogMixdownAndStems() {
        multitrackWithClip();
        pr()->addFileClip(0, 1, 2.0);
        ExportDialog dlg(s(), ExportDialog::Mixdown, "Show Mixdown", m_dir.path(), m_win);
        dlg.findChild<QComboBox *>("ExportFormat")->setCurrentIndex(0); // WAV
        dlg.findChild<QComboBox *>("ExportLoudness")->setCurrentIndex(1); // EBU R128
        dlg.findChild<QPushButton *>("ExportGo")->click();
        QSignalSpy msgs(s(), &Session::message);
        QVERIFY(waitForExport());
        QVERIFY(!s()->isMultitrack()); // the mixdown opens in the Waveform editor
        QVERIFY(s()->name().startsWith("Show Mixdown"));
        QVERIFY(s()->duration() >= 5.0); // rings on past the last clip
        bool lufs = false;
        for (const QList<QVariant> &m : msgs)
            lufs |= m.value(0).toString().contains("LUFS");
        QVERIFY(lufs);
        // Stems: one per track with clips; the second run would replace them.
        key(Qt::Key_2, Qt::AltModifier);
        ExportDialog stems(s(), ExportDialog::Stems, QString(), m_dir.path(), m_win);
        QCOMPARE(stems.plan().paths.size(), size_t(2));
        QVERIFY(stems.summary()->text().contains("2 files"));
        stems.findChild<QPushButton *>("ExportGo")->click();
        QVERIFY(waitForExport());
        ExportDialog again(s(), ExportDialog::Stems, QString(), m_dir.path(), m_win);
        QCOMPARE(again.plan().existing.size(), size_t(2));
    }

    // Each kind of track has a key: Ctrl+Shift+T audio, Ctrl+Shift+B bus,
    // Ctrl+Shift+M MIDI (AudiForm 2's keys, upstream PR #23).
    void addTrackKeys() {
        multitrackWithClip();
        const auto mods = Qt::ControlModifier | Qt::ShiftModifier;
        // The track added: the one not there before, and its row.
        auto added = [this](const QList<MtTrack> &before) {
            const QList<MtTrack> now = pr()->tracks();
            for (int i = 0; i < now.size(); ++i)
                if (std::none_of(before.begin(), before.end(), [&](const MtTrack &t) { return t.id == now[i].id; }))
                    return i;
            return -1;
        };
        QList<MtTrack> before = pr()->tracks();
        key(Qt::Key_T, mods);
        int row = added(before);
        QVERIFY(row >= 0);
        QVERIFY(!pr()->tracks()[row].isMidi() && !pr()->tracks()[row].isBus());
        // Each new track is selected, so the next goes right under it.
        before = pr()->tracks();
        key(Qt::Key_B, mods);
        QCOMPARE(added(before), row + 1);
        QVERIFY(pr()->tracks()[row + 1].isBus());
        before = pr()->tracks();
        key(Qt::Key_M, mods);
        QCOMPARE(added(before), row + 2);
        QVERIFY(pr()->tracks()[row + 2].isMidi());
        QCOMPARE(pr()->tracks().size(), before.size() + 1);
    }

    void midiClipsAndThePianoRoll() {
        multitrackWithClip();
        const quint64 midi = pr()->addMidiTrack();
        const int row = static_cast<int>(pr()->tracks().size()) - 1;
        QCOMPARE(pr()->tracks()[row].id, midi);
        QVERIFY(pr()->tracks()[row].isMidi());
        QApplication::processEvents();
        // Double-click empty space on the MIDI track: a clip at the bar, opened.
        QTest::mouseDClick(lanes(), Qt::LeftButton, {}, at(2.5, row));
        quint64 clip = 0;
        for (const MtClip &c : pr()->clips())
            if (c.midi)
                clip = c.id;
        QVERIFY(clip);
        auto *roll = m_win->findChild<PianoRoll *>();
        QCOMPARE(roll->clip(), clip);
        QVERIFY(m_win->isCenterTabShown(roll));
        QCOMPARE(m_win->centerTabs()->currentWidget(), roll);
        PianoGrid *g = roll->grid();
        g->resize(700, 400);
        g->showPitch(60);
        // Draw: a click puts a sixteenth at the grid line before it.
        const auto pt = [g](double beat, int pitch) {
            return QPointF(g->beatToX(beat), g->pitchToY(pitch) + 4).toPoint();
        };
        QTest::mouseClick(g, Qt::LeftButton, {}, pt(1.1, 60));
        QCOMPARE(g->notes().size(), 1);
        QCOMPARE(g->notes()[0].pitch, 60);
        QCOMPARE(g->notes()[0].start, 1.0);
        QCOMPARE(g->notes()[0].length, 0.25);
        QCOMPARE(s()->undoLabel(), QStringLiteral("Add note")); // held without moving: no move step
        // Drag its middle: moved by whole grid steps and semitones, one step.
        drag(g, pt(1.12, 60), pt(2.12, 62));
        QCOMPARE(g->notes()[0].start, 2.0);
        QCOMPARE(g->notes()[0].pitch, 62);
        // Stretch the end.
        const QRectF r = g->noteRect(g->notes()[0]);
        drag(g, QPointF(r.right() - 1, r.center().y()).toPoint(), QPointF(g->beatToX(3.0), r.center().y()).toPoint());
        QCOMPARE(g->notes()[0].length, 1.0);
        QCOMPARE(s()->undoLabel(), QStringLiteral("Edit notes"));
        // The clip draws in the Multitrack, and the velocity lane sets velocity.
        const int y = g->height() - 10;
        drag(g, QPoint(static_cast<int>(g->beatToX(2.0)), y), QPoint(static_cast<int>(g->beatToX(2.0)), y));
        QVERIFY(g->notes()[0].velocity < 30);
        QCOMPARE(s()->undoLabel(), QStringLiteral("Edit notes"));
        // Right-click deletes; undo brings it back.
        QTest::mouseClick(g, Qt::RightButton, {}, pt(2.5, 62));
        QVERIFY(g->notes().isEmpty());
        s()->undo();
        QCOMPARE(g->notes().size(), 1);
        // Delete key on the picked notes, and Quantize.
        g->setPicked({0});
        g->setFocus();
        QTest::keyClick(g, Qt::Key_Delete);
        QVERIFY(g->notes().isEmpty());
        // Instrument and tempo through the bridge (menus call the same).
        QVERIFY(s()->editor().mt_set_synth(midi, 2));
        QCOMPARE(s()->editor().mt_instrument(midi)[0], 2);
        // Deleting the clip empties the roll.
        pr()->selectClip(static_cast<qint64>(clip));
        pr()->deleteClips();
        QCOMPARE(roll->clip(), quint64(0));
        QVERIFY(!roll->isEnabled());
    }

    void themesRecolourTheApp() {
        QCOMPARE(Theme::instance()->current(), QStringLiteral("Analog")); // upstream's look by default
        QVERIFY(Theme::instance()->apply("System"));
        const QColor systemWindow = QApplication::palette().color(QPalette::Window);
        auto *menu = m_win->findChild<QMenu *>("ThemeMenu");
        QVERIFY(menu);
        Q_EMIT menu->aboutToShow();
        auto *lite = m_win->findChild<QAction *>("Theme:Studio Lite");
        QVERIFY(lite);
        QVERIFY(m_win->findChild<QAction *>("Theme:System")->isChecked());
        lite->trigger();
        QCOMPARE(Theme::instance()->current(), QStringLiteral("Studio Lite"));
        QCOMPARE(QSettings().value("theme/name").toString(), QStringLiteral("Studio Lite"));
        QVERIFY(!Theme::instance()->colors().system);
        QCOMPARE(Theme::instance()->styleName().toLower(), QStringLiteral("fusion"));
        QVERIFY(!qApp->styleSheet().isEmpty()); // upstream's panel chrome
        QVERIFY(QApplication::palette().color(QPalette::Window) != systemWindow);
        QApplication::processEvents();
        shot("theme-studio-lite");
        // Saved as a file of your own, it is listed under Your Themes.
        QString error;
        const QString path = Theme::instance()->saveCurrentAs("Test Lite", &error);
        QVERIFY2(!path.isEmpty(), qPrintable(error));
        bool listed = false;
        for (const Theme::Entry &e : Theme::instance()->list())
            listed |= e.name == "Test Lite" && e.group == "Your Themes";
        QVERIFY(listed);
        QFile::remove(path);
        // Back to System: the desktop's palette again.
        QVERIFY(Theme::instance()->apply("System"));
        QCOMPARE(QApplication::palette().color(QPalette::Window), systemWindow);
    }

    void pluginManagerAndRackPlugins() {
        PluginManagerDialog dlg(m_win);
        QVERIFY(dlg.findChild<QTableWidget *>("PluginTable"));
        QCOMPARE(dlg.findChild<QLabel *>("PluginUnsupported") != nullptr, !af2::plugins_supported());
        // The rack's Plug-ins menu says how to find some when none are known.
        multitrackWithClip();
        auto *rack = m_win->findChild<RackPanel *>();
        QVERIFY(rack);
        auto *plugs = rack->findChild<QMenu *>("RackPlugins");
        QVERIFY(plugs);
        Q_EMIT plugs->aboutToShow();
        QVERIFY(!plugs->actions().isEmpty());
        if (af2::plugin_list().empty())
            QVERIFY(!plugs->actions().first()->isEnabled());
        QVERIFY(m_win->findChild<QAction *>("PluginManager"));
    }

    void aiStemsPanelListsModelsAndFollowsTheSource() {
        m_win->findChild<QAction *>("Effect:af2:stems")->trigger();
        auto *panel = m_win->findChild<StemsPanel *>();
        QVERIFY(panel);
        QVERIFY(m_win->findChild<QDockWidget *>("StemsDock")->isVisible());
        auto *vocals = panel->findChild<QTreeWidget *>("StemModelsVocals");
        QVERIFY(vocals);
        QVERIFY(vocals->topLevelItemCount() > 1);
        // Pick the first model (the first row is its group's heading).
        QTreeWidgetItem *model = nullptr;
        for (int i = 0; i < vocals->topLevelItemCount() && !model; ++i)
            if (!vocals->topLevelItem(i)->data(0, Qt::UserRole).toString().isEmpty())
                model = vocals->topLevelItem(i);
        QVERIFY(model);
        vocals->setCurrentItem(model);
        QCOMPARE(panel->selectedModel(), model->data(0, Qt::UserRole).toString());
        const af2::SepStatus st = s()->editor().sep_status();
        QVERIFY(QString::fromUtf8(st.source.data(), st.source.size()).contains("tone.wav"));
        QCOMPARE(panel->findChild<QPushButton *>("StemsSeparate")->isEnabled(), st.available);
        // Nothing offered, nothing added.
        QVERIFY(!s()->editor().sep_add_tracks(true));
    }

    void preferencesApplyOnlyOnOkOrApply() {
        QVERIFY(m_win->findChild<QAction *>("Preferences"));
        PreferencesDialog dlg(s(), m_win);
        auto *autosave = dlg.findChild<QCheckBox *>("PrefAutosave");
        auto *minutes = dlg.findChild<QSpinBox *>("PrefAutosaveMinutes");
        auto *keep = dlg.findChild<QSpinBox *>("PrefBackupsKeep");
        QVERIFY(autosave && minutes && keep);
        QVERIFY(autosave->isChecked()); // upstream's defaults
        QCOMPARE(minutes->value(), 2);
        QCOMPARE(keep->value(), 10);
        autosave->setChecked(false);
        QVERIFY(!minutes->isEnabled());
        keep->setValue(4);
        QVERIFY2(!QSettings().contains("prefs/backupsKeep"), "nothing changes before Apply");
        QVERIFY(dlg.apply());
        QCOMPARE(QSettings().value("prefs/autosave").toBool(), false);
        QCOMPARE(QSettings().value("prefs/backupsKeep").toInt(), 4);
        // Audio Devices: the system default first, the stereo pair on 1 and 2.
        dlg.showPage("Audio Devices");
        auto *out = dlg.findChild<QComboBox *>("PrefOutput");
        QVERIFY(out->count() >= 1);
        QVERIFY(out->itemData(0).toString().isEmpty());
        QCOMPARE(dlg.findChild<QComboBox *>("PrefLeft")->currentIndex(), 0);
        QCOMPARE(dlg.findChild<QComboBox *>("PrefRight")->currentIndex(), 1);
        // A buffer size: the devices open again with it (or say why not).
        auto *buf = dlg.findChild<QComboBox *>("PrefBuffer");
        QVERIFY(buf->count() > 1);
        buf->setCurrentIndex(buf->count() - 1);
        QSignalSpy changed(s(), &Session::deviceChanged);
        dlg.apply();
        QCOMPARE(changed.count(), 1);
        QCOMPARE(s()->editor().device_setup().buffer, buf->currentData().toUInt());
        QVERIFY(!dlg.findChild<QLabel *>("PrefDeviceStatus")->text().isEmpty());
    }

    void visualEffectsStillTheTheme() {
        // Upstream's Theme performance: Lite and motion off still the
        // theme's backdrop (and Lite caps its glow); the View menu and
        // Preferences both choose.
        const QString before = Theme::instance()->current();
        QVERIFY(Theme::instance()->apply("Analog"));
        const double motion = Theme::instance()->colors().motion;
        QVERIFY(motion > 0);
        auto *menu = m_win->findChild<QMenu *>("VisualEffectsMenu");
        QVERIFY(menu);
        menu->findChild<QAction *>(QStringLiteral("VisualEffects%1").arg(Prefs::VisualsLite))->trigger();
        QCOMPARE(Prefs::visualsMode(), int(Prefs::VisualsLite));
        QCOMPARE(Theme::instance()->colors().motion, 0.0);
        QVERIFY(Theme::instance()->colors().glow <= 0.6);
        QVERIFY(menu->findChild<QAction *>(QStringLiteral("VisualEffects%1").arg(Prefs::VisualsLite))->isChecked());
        {
            PreferencesDialog dlg(s(), m_win);
            QVERIFY(dlg.findChild<QRadioButton *>("PrefVisuals2")->isChecked());
            dlg.findChild<QRadioButton *>("PrefVisuals1")->setChecked(true); // Full
            QVERIFY(dlg.apply());
        }
        QCOMPARE(Prefs::visualsMode(), int(Prefs::VisualsFull));
        QCOMPARE(Theme::instance()->colors().motion, motion);
        QVERIFY(menu->findChild<QAction *>(QStringLiteral("VisualEffects%1").arg(Prefs::VisualsFull))->isChecked());
        {
            PreferencesDialog dlg(s(), m_win);
            dlg.findChild<QCheckBox *>("Pref_themeMotion")->setChecked(false);
            auto *fps = dlg.findChild<QComboBox *>("PrefAnimFps");
            QVERIFY(!fps->isEnabled());
            fps->setCurrentIndex(fps->findData(15));
            QVERIFY(dlg.apply());
        }
        QVERIFY(!Prefs::themeMotion());
        QCOMPARE(Prefs::animFps(), 15);
        QCOMPARE(Theme::instance()->colors().motion, 0.0);
        {
            PreferencesDialog dlg(s(), m_win);
            dlg.findChild<QCheckBox *>("Pref_themeMotion")->setChecked(true);
            dlg.findChild<QRadioButton *>("PrefVisuals0")->setChecked(true);
            auto *fps = dlg.findChild<QComboBox *>("PrefAnimFps");
            fps->setCurrentIndex(fps->findData(30));
            QVERIFY(dlg.apply());
        }
        QCOMPARE(Theme::instance()->colors().motion, motion);
        QVERIFY(Theme::instance()->apply(before));
    }

    // The Phase panel: the correlation bar clear of the wheel above it and
    // of the Signal / Compare to row below, at any size.
    void phaseCorrelationBarSpacing() {
        auto *dock = m_win->findChild<QDockWidget *>("PhaseDock");
        auto *panel = m_win->findChild<PhaseWheelPanel *>();
        QVERIFY(dock && panel);
        dock->show();
        dock->raise();
        const QString dir = qEnvironmentVariable("AF2QT_TEST_SHOTS");
        for (const QSize size : {QSize(260, 200), QSize(260, 300), QSize(420, 330), QSize(300, 700), QSize(600, 260)}) {
            panel->resize(size);
            QApplication::processEvents();
            int rowTop = panel->height();
            for (QComboBox *c : panel->findChildren<QComboBox *>())
                rowTop = std::min(rowTop, c->geometry().top());
            const QRectF bar = panel->correlationBar(), wheel = panel->wheelRect();
            QVERIFY2(bar.top() - wheel.bottom() >= 6 && rowTop - bar.bottom() >= 6,
                     qPrintable(QStringLiteral("%1x%2: wheel to %3, bar %4..%5, row at %6")
                                    .arg(size.width()).arg(size.height()).arg(wheel.bottom()).arg(bar.top()).arg(bar.bottom()).arg(rowTop)));
            if (!dir.isEmpty())
                panel->grab().save(QStringLiteral("%1/phase-%2x%3.png").arg(dir).arg(size.width()).arg(size.height()));
        }
    }

    // --- legible: text and small icons stay readable on light themes,
    // also after switching from a dark one.
    void legibleOnLightThemes() {
        const QString before = Theme::instance()->current();
        // The helpers: black or white by the ground; dim text kept when it
        // reads, replaced when it doesn't.
        QCOMPARE(Chrome::inkOn(QColor(250, 245, 255)).lightness() < 60, true);
        QCOMPARE(Chrome::inkOn(QColor(20, 20, 30)), QColor(255, 255, 255));
        QCOMPARE(Chrome::readable(QColor(90, 90, 90), QColor(255, 255, 255)), QColor(90, 90, 90));
        QVERIFY(Chrome::readable(QColor(40, 40, 40), QColor(0, 0, 0)).lightness() > 120);
        QVERIFY(Theme::instance()->apply("Analog"));
        multitrackWithClip();
        QVERIFY(Theme::instance()->apply(QString::fromUtf8("Mall Pastel '95 (モール・パステル '95)")));
        QApplication::processEvents();
        const QColor panel = QApplication::palette().color(QPalette::Window);
        // The headers' small icons are drawn again in the light theme's ink.
        int icons = 0;
        for (QLabel *l : m_win->multitrack()->findChildren<QLabel *>()) {
            const QPixmap pm = l->pixmap();
            if (pm.isNull() || !l->isVisible())
                continue;
            const QImage img = pm.toImage();
            int darkest = 255;
            for (int y = 0; y < img.height(); ++y)
                for (int x = 0; x < img.width(); ++x)
                    if (const QColor c = img.pixelColor(x, y); c.alpha() > 200)
                        darkest = std::min(darkest, c.lightness());
            if (darkest == 255)
                continue;
            ++icons;
            QVERIFY2(darkest < panel.lightness() - 90, qPrintable(QStringLiteral("icon at %1 on %2").arg(darkest).arg(panel.lightness())));
        }
        QVERIFY(icons > 2);
        // The effects rack's rows: tinted from the theme, not grey bands.
        auto *rack = m_win->findChild<QWidget *>("RackSlots");
        QVERIFY(rack);
        const QImage rows = rack->grab().toImage();
        const QColor row = rows.pixelColor(rows.width() / 2, rows.height() / 8);
        QVERIFY2(row.lightness() > 180, qPrintable(row.name()));
        QVERIFY(Theme::instance()->apply(before));
    }
    // --- end legible

    void titleBarFollowsTheTheme() {
        // A drawn theme draws the title bar: no desktop frame, the window
        // buttons and title in the menu bar; System keeps the desktop's.
        const QString before = Theme::instance()->current();
        auto *close = m_win->findChild<QWidget *>("TitleClose");
        auto *maximize = m_win->findChild<QAbstractButton *>("TitleMaximize");
        auto *title = m_win->findChild<QWidget *>("TitleBarText");
        QVERIFY(close && maximize && title);
        QVERIFY(Theme::instance()->apply("System"));
        QApplication::processEvents();
        QVERIFY(!(m_win->windowFlags() & Qt::FramelessWindowHint));
        QVERIFY(!close->isVisible());
        QVERIFY(!title->isVisible());
        QVERIFY(m_win->menuBar()->cornerWidget(Qt::TopRightCorner)->isAncestorOf(m_win->findChild<QPushButton *>("DiscordButton")));
        QVERIFY(Theme::instance()->apply("Analog"));
        QApplication::processEvents();
        QVERIFY(m_win->isVisible());
        QVERIFY(m_win->windowFlags() & Qt::FramelessWindowHint);
        QVERIFY(close->isVisible());
        QVERIFY(title->isVisible());
        // The title strip over the menu bar holds the window buttons; the
        // menu bar under it keeps the Discord button at its right end.
        auto *discord = m_win->findChild<QPushButton *>("DiscordButton");
        auto *strip = m_win->findChild<QWidget *>("TitleStrip");
        QVERIFY(discord && strip && strip->isVisible());
        QVERIFY(strip->isAncestorOf(close));
        QVERIFY(m_win->menuBar()->cornerWidget(Qt::TopRightCorner)->isAncestorOf(discord));
        QVERIFY(discord->isVisible());
        QVERIFY(strip->geometry().bottom() < m_win->menuBar()->geometry().top());
        QVERIFY(close->mapTo(m_win, QPoint(0, close->height())).y() <= discord->mapTo(m_win, QPoint(0, 0)).y());
        // One drawn theme to another: the window stays as it is.
        QWindow *handle = m_win->windowHandle();
        QString other;
        for (const Theme::Entry &t : Theme::instance()->list())
            if (t.name != "System" && t.name != "Analog")
                other = t.name;
        QVERIFY(Theme::instance()->apply(other));
        QApplication::processEvents();
        QCOMPARE(m_win->windowHandle(), handle);
        QVERIFY(close->isVisible());
        // Maximize and back, by the button and by a double click on the
        // menu bar's empty part.
        maximize->click();
        QTRY_VERIFY(m_win->isMaximized());
        maximize->click();
        QTRY_VERIFY(!m_win->isMaximized());
        QTest::mouseDClick(strip, Qt::LeftButton, {}, title->geometry().center());
        QTRY_VERIFY(m_win->isMaximized());
        m_win->showNormal();
        QTRY_VERIFY(!m_win->isMaximized());
        // Preferences can keep the desktop's frame.
        {
            PreferencesDialog dlg(s(), m_win);
            auto *box = dlg.findChild<QCheckBox *>("Pref_customTitleBar");
            QVERIFY(box && box->isChecked());
            box->setChecked(false);
            QVERIFY(dlg.apply());
        }
        QApplication::processEvents();
        QVERIFY(!(m_win->windowFlags() & Qt::FramelessWindowHint));
        QVERIFY(!close->isVisible());
        QVERIFY(m_win->isVisible());
        // With the desktop's frame there is no strip; the menu bar is on top.
        QVERIFY(m_win->menuBar()->cornerWidget(Qt::TopRightCorner)->isAncestorOf(discord));
        QVERIFY(discord->isVisible());
        QVERIFY(!strip->isVisible());
        QCOMPARE(m_win->menuBar()->geometry().top(), 0);
        QSettings().setValue("prefs/customTitleBar", true);
        Prefs::instance()->notify();
        QVERIFY(m_win->windowFlags() & Qt::FramelessWindowHint);
        QVERIFY(Theme::instance()->apply(before));
    }

    void preferencesPagesReachTheApp() {
        PreferencesDialog dlg(s(), m_win);
        QCOMPARE(dlg.pageNames(),
                 QStringList({"General", "Appearance", "Audio Devices", "Channel Routing", "Autosave", "Session Media", "Multitrack", "Clips",
                              "Audio Separation", "Cache and Files", "Playback and Recording", "Time Display"}));
        // Time Display: the clock in samples (tone.wav is 8 kHz, cursor at 0).
        auto *clock = m_win->findChild<QLabel *>("Clock");
        QVERIFY(clock->text().startsWith("0:00.000"));
        dlg.findChild<QRadioButton *>(QStringLiteral("PrefTime%1").arg(Prefs::Samples))->setChecked(true);
        // Exclusive solo, Return to Start on Stop, start in the Multitrack.
        dlg.findChild<QCheckBox *>("Pref_exclusiveSolo")->setChecked(true);
        dlg.findChild<QRadioButton *>("PrefReturnOnStop")->setChecked(true);
        dlg.findChild<QComboBox *>("PrefStartup")->setCurrentIndex(1);
        QVERIFY(dlg.apply());
        QCOMPARE(Prefs::timeFormat(), Prefs::Samples);
        QCOMPARE(clock->text(), QStringLiteral("0"));
        QVERIFY(Prefs::returnOnStop());
        QVERIFY(Prefs::startInMultitrack());
        multitrackWithClip();
        const quint64 a = pr()->tracks()[0].id, b = pr()->tracks()[1].id;
        m_win->multitrack()->headers()->header(0)->soloButton()->click();
        m_win->multitrack()->headers()->header(1)->soloButton()->click();
        QVERIFY(!pr()->tracks()[0].solo);
        QVERIFY(pr()->tracks()[1].solo);
        Q_UNUSED(a);
        Q_UNUSED(b);
        // Right-click the clock: the same formats.
        Prefs::setTimeFormat(Prefs::MinSec);
        QVERIFY(clock->text().contains(':'));
    }

    void analysisPanels() {
        for (const char *dock : {"LevelsDock", "LoudnessDock", "StatisticsDock", "PhaseDock", "SpectrumDock", "RangeDock"})
            QVERIFY2(m_win->findChild<QDockWidget *>(dock), dock);
        // Level Statistics of the file (tone.wav: a 0.5-peak tone on L).
        auto *stats = m_win->findChild<StatisticsPanel *>();
        QCOMPARE(stats->findChild<QPushButton *>("StatsScan")->text(), QStringLiteral("Scan File"));
        stats->scan();
        QVERIFY(stats->resultText().contains("Last scan: file"));
        QVERIFY(stats->resultText().contains("dBFS"));
        // Spectrum and Phase Wheel read the audio before the cursor.
        s()->setCursor(1.5);
        auto *spec = m_win->findChild<QDockWidget *>("SpectrumDock");
        spec->show();
        QApplication::processEvents();
        auto *sp = m_win->findChild<SpectrumPanel *>();
        QVERIFY(!sp->bins().empty());
        QCOMPARE(sp->rate(), 8000);
        m_win->findChild<QDockWidget *>("PhaseDock")->show();
        QApplication::processEvents();
        // Range: typing a selection selects it.
        auto *rangeDock = m_win->findChild<QDockWidget *>("RangeDock");
        rangeDock->show();
        QApplication::processEvents();
        auto *a = m_win->findChild<QDoubleSpinBox *>("RangeSelStart");
        auto *b = m_win->findChild<QDoubleSpinBox *>("RangeSelEnd");
        b->setValue(2.0);
        a->setValue(0.5);
        QVERIFY(s()->hasSelection());
        QCOMPARE(s()->selectionStart(), 0.5);
        QCOMPARE(s()->selectionEnd(), 2.0);
        QCOMPARE(stats->findChild<QPushButton *>("StatsScan")->text(), QStringLiteral("Scan Selection"));
        m_win->findChild<QDockWidget *>("LoudnessDock")->show();
        QApplication::processEvents();
        QVERIFY(!m_win->findChild<QLabel *>("LoudnessValues")->text().isEmpty());
        shot("analysis-panels");
    }

    void diagnosticsNoisePrintAndChapters() {
        // Diagnostics on tone.wav: Mark Sound finds the tone on L.
        auto *diag = m_win->findChild<DiagnosticsPanel *>();
        QVERIFY(diag);
        diag->kindBox()->setCurrentIndex(3);
        diag->scan();
        QVERIFY(diag->list()->topLevelItemCount() >= 1);
        diag->fix(true);
        QVERIFY(s()->markers().size() >= 1);
        QVERIFY(s()->undoLabel().startsWith("Mark sound"));
        // Noise print: needs a selection first, then reduces as one step.
        QVERIFY(s()->editor().noise_print_info().empty());
        s()->setSelection(0.0, 0.5);
        s()->editor().noise_capture();
        QVERIFY(!s()->editor().noise_print_info().empty());
        s()->setSelection(0.5, 1.0);
        s()->editor().noise_reduce(10, 1.5);
        QVERIFY(s()->undoLabel().startsWith("Noise Reduction (print)"));
        // Chapters: none of that kind yet.
        const af2::ChapterExport ch = s()->editor().chapters_export(false, 2);
        QCOMPARE(ch.count, 0u);
        QVERIFY(m_win->findChild<QAction *>("ExportChapters"));
    }

    void spokenWordInTheMultitrack() {
        multitrackWithClip();
        QVERIFY(m_win->findChild<QMenu *>("SpokenWordMenu"));
        s()->editor().mt_add_podcast_tracks();
        pr()->notifyEdited();
        QCOMPARE(s()->undoLabel(), QStringLiteral("Add Podcast Tracks"));
        // Speaker Balance with one voice: nothing to even out.
        SpokenWordDialog dlg(pr(), SpokenWordDialog::SpeakerBalance, m_win);
        QVERIFY(dlg.firstList()->count() >= 4);
        QCOMPARE(dlg.run(), 0);
        // Strip Silence on the tone's track (no silences in a steady tone).
        SpokenWordDialog strip(pr(), SpokenWordDialog::StripSilence, m_win);
        QVERIFY(strip.run() >= 0);
    }

    void effectWindowsEqGraphAndFiles() {
        // The Parametric EQ: a node per band; dragging one moves its band.
        EffectDialog eq(s(), "af.parametric_eq", m_win);
        eq.show();
        QVERIFY(QTest::qWaitForWindowExposed(&eq));
        // (The graph is the face's own, inside its file: reached by name.)
        auto *graph = eq.findChild<QWidget *>("EqGraph");
        QVERIFY(graph);
        auto call = [graph]<typename R, typename A>(const char *name, A arg) {
            R r{};
            QMetaObject::invokeMethod(graph, name, qReturnArg(r), arg);
            return r;
        };
        int bands = 0;
        QMetaObject::invokeMethod(graph, "bandCount", qReturnArg(bands));
        QCOMPARE(bands, 9);
        auto nodePos = [&](int b) { return call.operator()<QPointF>("nodePos", b); };
        auto xAt = [&](double hz) { return call.operator()<double>("xAt", hz); };
        auto yAt = [&](double db) { return call.operator()<double>("yAt", db); };
        auto freqAt = [&](double x) { return call.operator()<double>("freqAt", x); };
        const QPoint from = nodePos(2).toPoint();
        const QPoint to(static_cast<int>(xAt(2000)), static_cast<int>(yAt(6)));
        drag(graph, from, to);
        const QPointF now = nodePos(2);
        QVERIFY2(std::abs(freqAt(now.x()) - 2000) < 200, qPrintable(QString::number(freqAt(now.x()))));
        QVERIFY(std::abs(now.y() - yAt(6)) < 3);
        // The Convolution Reverb takes an impulse response from a file.
        EffectDialog rev(s(), "af.convolution_reverb", m_win);
        auto *label = rev.findChild<QLabel *>("EffectFile");
        QVERIFY(label);
        QCOMPARE(label->text(), QStringLiteral("Nothing loaded."));
        QString error;
        QVERIFY2(rev.loadFilePath(2, m_wav, &error), qPrintable(error));
        QVERIFY(label->text().contains("tone.wav"));
        QVERIFY(!rev.data().isEmpty());
        // The Amp Model refuses a WAV as a capture, with why.
        EffectDialog amp(s(), "af.amp_model", m_win);
        QVERIFY(!amp.loadFilePath(0, m_wav, &error));
        QVERIFY(!error.isEmpty());
    }

    void tempoMapAndOverview() {
        multitrackWithClip();
        // The tempo map dialog: add a change, give it a tempo, close.
        QTimer::singleShot(0, this, [this] {
            QDialog *dlg = m_win->tempoDialog();
            QVERIFY(dlg);
            dlg->findChild<QPushButton *>("TempoAdd")->click();
            QApplication::processEvents();
            auto *table = dlg->findChild<QTableWidget *>("TempoTable");
            QCOMPARE(table->rowCount(), 2);
            auto *bpm = qobject_cast<QDoubleSpinBox *>(table->cellWidget(1, 1));
            bpm->setValue(90);
            QApplication::processEvents();
            dlg->accept();
        });
        QMetaObject::invokeMethod(m_win, "editTempo");
        const rust::Vec<af2::TempoChangeInfo> c = s()->editor().mt_tempo_changes();
        QCOMPARE(c.size(), size_t(1));
        QCOMPARE(c[0].bar, 8u);
        QCOMPARE(c[0].bpm, 90.0);
        // Bars on the ruler with Bars and Beats.
        Prefs::setTimeFormat(Prefs::BarsBeats);
        m_win->multitrack()->update();
        QApplication::processEvents();
        shot("bars-ruler");
        Prefs::setTimeFormat(Prefs::MinSec);
        // The overview: dragging its window scrolls the view.
        auto *ov = m_win->multitrack()->overview();
        QVERIFY(ov);
        TimeView *view = m_win->multitrack()->timeView();
        view->setRange(0, 5);
        const double before = view->start();
        const int y = ov->height() / 2;
        drag(ov, QPoint(static_cast<int>(ov->xOf(2.5)), y), QPoint(static_cast<int>(ov->xOf(6.5)), y));
        QVERIFY(view->start() > before + 2);
        QCOMPARE(view->length(), 5.0);
    }

    void pianoRollLanesAndDrums() {
        multitrackWithClip();
        const quint64 midi = pr()->addMidiTrack();
        const int row = static_cast<int>(pr()->tracks().size()) - 1;
        QApplication::processEvents();
        QTest::mouseDClick(lanes(), Qt::LeftButton, {}, at(0.5, row));
        auto *roll = m_win->findChild<PianoRoll *>();
        PianoGrid *g = roll->grid();
        g->resize(700, 400);
        g->showPitch(60);
        QTest::mouseClick(g, Qt::LeftButton, {}, QPointF(g->beatToX(1.0), g->pitchToY(60) + 4).toPoint());
        QCOMPARE(g->notes().size(), 1);
        // The pan lane: drag near the note's start, high up: to the right.
        roll->setLane(-2);
        const int x = static_cast<int>(g->beatToX(1.0));
        drag(g, QPoint(x, g->height() - PianoGrid::kLaneH + 6), QPoint(x, g->height() - PianoGrid::kLaneH + 6));
        QVERIFY(g->notes()[0].pan > 0.5f);
        QCOMPARE(s()->undoLabel(), QStringLiteral("Edit notes"));
        // A controller lane: the mod wheel drawn across.
        roll->setLane(1);
        const int y = g->height() - 20;
        drag(g, QPoint(x, y), QPoint(static_cast<int>(g->beatToX(2.0)), y));
        QVERIFY(!s()->editor().mt_midi_controls(roll->clip(), 1).empty());
        QCOMPARE(s()->undoLabel(), QStringLiteral("Edit notes"));
        // A drum kit: the keys are named by the drums (and wider).
        QVERIFY(!g->drums());
        QVERIFY(s()->editor().mt_set_drum_kit(midi, 0));
        pr()->notifyEdited();
        QVERIFY(g->drums());
        QCOMPARE(g->keysW(), PianoGrid::kDrumKeysW);
    }

    // --- p2-instr: the Instrument window laid out as upstream's synth window
    void instrumentWindowDials() {
        multitrackWithClip();
        const quint64 midi = pr()->addMidiTrack();
        InstrumentDialog dlg(pr(), midi, m_win);
        auto num = [this, midi](const char *k) { return std::stod(std::string(s()->editor().mt_synth_get(midi, k))); };
        // Three bands of numbered sections, in upstream's order, each
        // with its dials and switches.
        const QList<QStringList> sections{{"Oscillators", "Tone", "Waveform"},
                                          {"Filter", "Amp", "Envelopes"},
                                          {"LFO", "Voice", "Effects"}};
        const QList<QStringList> dials{
            {"o1oct", "o1semi", "o1fine", "o1lvl", "o2oct", "o2semi", "o2fine", "o2lvl", "pw", "sub", "noise", "air",
             "fm", "fmr", "fm2", "fmd", "sweep"},
            {"cut", "res", "drive", "lowcut", "fenv", "ktrk", "fvel", "gain", "vel", "curve", "accent", "aa", "ad", "as",
             "ar", "fa", "fd", "fs", "fr"},
            {"lrate", "ldepth", "lwheel", "lpitch", "lfilt", "lpwm", "lamp", "voices", "glide", "unison", "spread",
             "width", "bend", "chorus", "crate", "cdepth", "echo", "etime", "efb", "analog", "cbits", "cdown"}};
        for (int b = 0; b < 3; ++b) {
            QWidget *band = dlg.band(b);
            QVERIFY(band);
            for (const QString &sec : sections[b])
                QVERIFY2(band->findChild<QFrame *>("SynthSection_" + sec), qPrintable(sec));
            for (const QString &k : dials[b])
                QVERIFY2(band->findChild<Fx::Dial *>("Synth_" + k), qPrintable(k));
        }
        QVERIFY(!dlg.band(3));
        QCOMPARE(dlg.findChildren<Fx::Dial *>().size(), 17 + 19 + 22);
        for (const char *k : {"wave", "o2wave", "ftype", "fkind", "lshape", "mode"})
            QVERIFY2(dlg.findChild<Fx::Segmented *>(QStringLiteral("Synth_") + k), k);
        QVERIFY(dlg.findChild<Fx::Lamp *>("Synth_sync"));
        QVERIFY(dlg.band(0)->findChild<QWidget *>("SynthWaveform"));
        QVERIFY(dlg.band(1)->findChild<QWidget *>("SynthFilterCurve"));
        QVERIFY(dlg.band(1)->findChild<QWidget *>("SynthEnvelopes"));
        // The bands are the same width, side by side.
        QCOMPARE(dlg.band(0)->width(), dlg.band(2)->width());
        dlg.show();
        QVERIFY(QTest::qWaitForWindowExposed(&dlg));
        auto *cut = dlg.findChild<Fx::Dial *>("Synth_cut");
        const QPoint knob(cut->width() / 2, 23); // the dial's centre (46 across, at the top)
        // The wheel on the cutoff: up, one undo step, through the bridge.
        const double cut0 = num("cut");
        {
            QWheelEvent ev(QPointF(knob), cut->mapToGlobal(QPointF(knob)), QPoint(), QPoint(0, 120), Qt::NoButton,
                           Qt::NoModifier, Qt::NoScrollPhase, false);
            QApplication::sendEvent(cut, &ev);
        }
        QVERIFY(num("cut") > cut0);
        QCOMPARE(cut->value(), num("cut"));
        QCOMPARE(s()->undoLabel(), QStringLiteral("Synth"));
        // A drag up on the resonance: higher, the whole drag one step.
        auto *res = dlg.findChild<Fx::Dial *>("Synth_res");
        const double res0 = num("res");
        const int depth = s()->undoLabels().size();
        drag(res, knob, knob - QPoint(0, 40));
        QVERIFY(num("res") > res0 + 0.1);
        QCOMPARE(res->value(), num("res"));
        QCOMPARE(s()->undoLabels().size(), depth + 1);
        // Keys: Up steps a whole-number dial by one, Delete resets it.
        auto *oct = dlg.findChild<Fx::Dial *>("Synth_o1oct");
        oct->setFocus();
        QTest::keyClick(oct, Qt::Key_Up);
        QCOMPARE(s()->editor().mt_synth_get(midi, "o1oct"), rust::String("1"));
        QTest::keyClick(oct, Qt::Key_Delete);
        QCOMPARE(s()->editor().mt_synth_get(midi, "o1oct"), rust::String("0"));
        // A whole-number dial's wheel takes whole steps (Voices from 16).
        auto *voices = dlg.findChild<Fx::Dial *>("Synth_voices");
        QCOMPARE(num("voices"), 16.0);
        {
            QWheelEvent ev(QPointF(knob), voices->mapToGlobal(QPointF(knob)), QPoint(), QPoint(0, -120), Qt::NoButton,
                           Qt::NoModifier, Qt::NoScrollPhase, false);
            QApplication::sendEvent(voices, &ev);
        }
        QCOMPARE(num("voices"), 15.0);
        QCOMPARE(voices->value(), 15.0);
        // Double-click: back to the default (upstream's 6 kHz cutoff).
        QTest::mouseDClick(cut, Qt::LeftButton, {}, knob);
        QCOMPARE(num("cut"), 6000.0);
        QCOMPARE(cut->value(), 6000.0);
        // The readouts as upstream writes them.
        dlg.setControl("o2fine", "7");
        dlg.setControl("lowcut", "0");
        auto readout = [&dlg](const char *k) {
            return dlg.findChild<Fx::Dial *>(QStringLiteral("Synth_") + k)->findChild<Fx::ValueBox *>();
        };
        QVERIFY(readout("cut") && readout("lowcut"));
        // A switch: the 24 dB ladder.
        auto *kind = dlg.findChild<Fx::Segmented *>("Synth_fkind");
        QTest::mouseClick(kind, Qt::LeftButton, {}, QPoint(kind->width() * 3 / 4, kind->height() / 2));
        QCOMPARE(s()->editor().mt_synth_get(midi, "fkind"), rust::String("Ladder"));
        // Undone, the switch and the dials follow.
        s()->undo();
        QCOMPARE(kind->current(), 0);
        // The model row: edited, and Revert puts the model back as it comes.
        auto *edited = dlg.findChild<QLabel *>("SynthModelEdited");
        auto *revert = dlg.findChild<QPushButton *>("SynthModelRevert");
        QVERIFY(edited && revert);
        QVERIFY(edited->isVisible() && revert->isVisible());
        revert->click();
        QVERIFY(!s()->editor().mt_synth_model_edited(midi));
        QVERIFY(!edited->isVisible() && !revert->isVisible());
        QCOMPARE(voices->value(), 16.0);
        // Picking a model from the picker: its preset, its description.
        auto *model = dlg.findChild<QToolButton *>("SynthModel");
        QVERIFY(model && model->menu());
        QAction *acid = nullptr;
        for (QAction *a : model->menu()->actions())
            if (a->text() == QStringLiteral("Acid Line"))
                acid = a;
        QVERIFY(acid);
        acid->trigger();
        QCOMPARE(s()->editor().mt_instrument(midi)[0], 3);
        QCOMPARE(model->text(), QStringLiteral("Acid Line"));
        QVERIFY(!dlg.findChild<QLabel *>("SynthModelBlurb")->text().isEmpty());
        QCOMPARE(cut->value(), num("cut"));
        if (const QString dir = qEnvironmentVariable("AF2QT_INSTR_SHOTS"); !dir.isEmpty()) {
            const QString before = Theme::instance()->current();
            for (const QString &theme : {QStringLiteral("Analog"), QStringLiteral("System")}) {
                QVERIFY(Theme::instance()->apply(theme));
                InstrumentDialog shot(pr(), midi, m_win);
                shot.resize(1300, 1000); // the whole window (the offscreen screen is small)
                shot.show();
                shot.resize(1300, 1000);
                QVERIFY(QTest::qWaitForWindowExposed(&shot));
                QApplication::processEvents();
                shot.grab().save(dir + "/instrument-" + QString(theme).toLower() + ".png");
            }
            QVERIFY(Theme::instance()->apply(before));
        }
    }
    // --- end p2-instr

    void instrumentWindow() {
        multitrackWithClip();
        const quint64 midi = pr()->addMidiTrack();
        InstrumentDialog dlg(pr(), midi, m_win);
        auto *cut = dlg.findChild<Fx::Dial *>("Synth_cut");
        QVERIFY(cut);
        cut->setValue(1200);
        Q_EMIT cut->edited(1200, true); // as the dial does when let go
        QCOMPARE(std::stod(std::string(s()->editor().mt_synth_get(midi, "cut"))), 1200.0);
        QCOMPARE(s()->undoLabel(), QStringLiteral("Synth"));
        // The second oscillator's wave as its stepped switch shows it.
        auto o2wave = [&dlg] {
            const QStringList waves{"", "Sine", "Triangle", "Saw", "Square", "Pulse"};
            return waves.value(dlg.findChild<Fx::Segmented *>("Synth_o2wave")->current());
        };
        dlg.setControl("o2wave", "Square");
        QCOMPARE(o2wave(), QStringLiteral("Square"));
        dlg.setControl("o1oct", "-1");
        QCOMPARE(dlg.findChild<Fx::Dial *>("Synth_o1oct")->value(), -1);
        // One step back: the octave as it was.
        s()->undo();
        QCOMPARE(s()->editor().mt_synth_get(midi, "o1oct"), rust::String("0"));
        // The controls follow the undo (not only the drawings), and showing
        // it edits nothing back: no new undo step, the redo still there.
        QCOMPARE(dlg.findChild<Fx::Dial *>("Synth_o1oct")->value(), 0);
        QCOMPARE(s()->redoLabel(), QStringLiteral("Synth"));
        const QStringList steps = s()->undoLabels();
        s()->undo(); // the second oscillator's wave
        QCOMPARE(o2wave(),
                 QString::fromStdString(std::string(s()->editor().mt_synth_get(midi, "o2wave"))));
        QVERIFY(o2wave() != QStringLiteral("Square"));
        s()->undo(); // the cutoff
        QVERIFY(std::abs(cut->value() - 1200.0) > 1.0);
        QCOMPARE(cut->value(), std::stod(std::string(s()->editor().mt_synth_get(midi, "cut"))));
        QCOMPARE(s()->undoLabels().size(), steps.size() - 2);
        s()->redo();
        QCOMPARE(cut->value(), 1200.0);
        s()->redo();
        QCOMPARE(o2wave(), QStringLiteral("Square"));
        QCOMPARE(s()->redoLabels().size(), 1);
        // The drawings: the live waveform, the filter curve and the
        // envelopes, each following its controls.
        QVERIFY(dlg.waveform() && dlg.filterCurve() && dlg.envelopes());
        QVERIFY(!dlg.preview().isEmpty());
        const QVector<float> wave = dlg.preview();
        const double at2k = dlg.filterDb(2000);
        dlg.setControl("cut", "300");
        QVERIFY(dlg.preview() != wave);           // the sound itself, darker
        QVERIFY(dlg.filterDb(2000) < at2k - 6.0); // the curve falls sooner
        const double decayEnd = dlg.envelopePath(false)[2].x();
        dlg.setControl("ad", "3");
        QVERIFY(dlg.envelopePath(false)[2].x() > decayEnd);
        if (const QString dir = qEnvironmentVariable("AF2QT_TEST_SHOTS"); !dir.isEmpty()) {
            dlg.setControl("res", "0.7");
            dlg.setControl("fenv", "2");
            dlg.resize(640, 1500);
            dlg.show();
            QApplication::processEvents();
            dlg.grab().save(dir + "/instrument-window.png");
            dlg.envelopes()->grab().save(dir + "/instrument-envelopes.png");
            dlg.hide();
        }
        // A drum kit: each part's level.
        QVERIFY(s()->editor().mt_set_drum_kit(midi, 0));
        InstrumentDialog drums(pr(), midi, m_win);
        auto *snare = drums.findChild<QDoubleSpinBox *>("DrumLevel1");
        QVERIFY(snare);
        snare->setValue(-6);
        QCOMPARE(s()->editor().mt_drum_part(midi, 1)[0], -6.0f);
        QCOMPARE(s()->undoLabel(), QStringLiteral("Drum Pieces"));
        auto *snareReset = drums.findChild<QPushButton *>("DrumReset1");
        QVERIFY(snareReset && snareReset->isEnabled());
        // Undone: the box shows the level as it was, its reset greys out.
        s()->undo();
        QCOMPARE(snare->value(), 0.0);
        QVERIFY(!snareReset->isEnabled());
        s()->redo();
        QCOMPARE(snare->value(), -6.0);
        snareReset->click(); // back to its own level and tuning
        QCOMPARE(s()->editor().mt_drum_part(midi, 1)[0], 0.0f);
        QCOMPARE(snare->value(), 0.0);
        // A pad per part, each playing a key of its own part (General MIDI)
        // while held, lit while held (upstream's drums window).
        const int keys[] = {36, 38, 42, 45, 49, 54};
        const rust::Vec<rust::String> parts = af2::drum_parts();
        QCOMPARE(int(parts.size()), 6);
        for (int i = 0; i < 6; ++i) {
            auto *pad = drums.findChild<QAbstractButton *>(QStringLiteral("DrumPad%1").arg(i));
            QVERIFY(pad);
            QCOMPARE(pad->text(), QString::fromStdString(std::string(parts[i])));
            QCOMPARE(int(s()->editor().mt_drum_pad_key(i)), keys[i]);
        }
        drums.resize(640, 900);
        drums.show();
        QVERIFY(QTest::qWaitForWindowExposed(&drums));
        auto *kick = drums.findChild<QAbstractButton *>("DrumPad0");
        const QStringList before = s()->undoLabels();
        QVERIFY(s()->editor().mt_audition_held().empty());
        QTest::mousePress(kick, Qt::LeftButton, {}, kick->rect().center());
        QVERIFY(kick->isDown());
        QCOMPARE(s()->editor().mt_audition_held().size(), size_t(1));
        QCOMPARE(int(s()->editor().mt_audition_held()[0]), 36);
        if (const QString dir = qEnvironmentVariable("AF2QT_TEST_SHOTS"); !dir.isEmpty()) {
            QApplication::processEvents();
            drums.grab().save(dir + "/instrument-drums.png");
        }
        QTest::mouseRelease(kick, Qt::LeftButton, {}, kick->rect().center());
        QVERIFY(!kick->isDown());
        QVERIFY(s()->editor().mt_audition_held().empty());
        QCOMPARE(s()->undoLabels(), before); // hearing a pad is no edit
        // A piece from the other kit (upstream's FROM KIT): mixed, one
        // step; Use whole kit takes them all from the kit again; Reset All
        // Pieces puts every piece back.
        {
            auto *from = drums.findChild<Fx::Segmented *>("DrumFrom1");
            auto *preset = drums.findChild<Fx::Segmented *>("DrumKitPreset");
            auto *mixed = drums.findChild<QLabel *>("DrumKitMixed");
            auto *whole = drums.findChild<QPushButton *>("DrumUseWholeKit");
            auto *resetAll = drums.findChild<QPushButton *>("DrumResetAll");
            QVERIFY(from && preset && mixed && whole && resetAll);
            QCOMPARE(preset->current(), 0);
            QCOMPARE(from->current(), 0);
            QVERIFY(!mixed->isVisible() && !whole->isVisible());
            QVERIFY(!resetAll->isEnabled());
            QVERIFY(!drums.findChild<QLabel *>("DrumKitBlurb")->text().isEmpty());
            QTest::mouseClick(from, Qt::LeftButton, {}, QPoint(from->width() * 3 / 4, from->height() / 2));
            QCOMPARE(s()->editor().mt_drum_source(midi, 1), 1);
            QCOMPARE(s()->editor().mt_drum_source(midi, 0), 0);
            QCOMPARE(s()->undoLabel(), QStringLiteral("Drum Pieces"));
            QCOMPARE(from->current(), 1);
            QVERIFY(mixed->isVisible() && whole->isVisible());
            QVERIFY(resetAll->isEnabled());
            whole->click();
            QCOMPARE(s()->editor().mt_drum_source(midi, 1), 0);
            QCOMPARE(s()->undoLabel(), QStringLiteral("Drum Kit"));
            QCOMPARE(from->current(), 0);
            QVERIFY(!mixed->isVisible());
            s()->undo(); // mixed again, and shown so
            QCOMPARE(from->current(), 1);
            QVERIFY(mixed->isVisible());
            snare->setValue(-3);
            resetAll->click();
            QCOMPARE(s()->undoLabel(), QStringLiteral("Drum Pieces"));
            QCOMPARE(s()->editor().mt_drum_source(midi, 1), 0);
            QCOMPARE(snare->value(), 0.0);
            QVERIFY(!resetAll->isEnabled());
            // The other kit for the whole track: every piece from it.
            QTest::mouseClick(preset, Qt::LeftButton, {}, QPoint(preset->width() * 3 / 4, preset->height() / 2));
            QCOMPARE(s()->editor().mt_instrument(midi)[1], 1);
            QCOMPARE(s()->editor().mt_drum_source(midi, 1), 1);
            QCOMPARE(from->current(), 1);
            QVERIFY(!mixed->isVisible());
            s()->undo();
            QCOMPARE(preset->current(), 0);
            if (const QString dir = qEnvironmentVariable("AF2QT_TEST_SHOTS"); !dir.isEmpty()) {
                QTest::mouseClick(from, Qt::LeftButton, {}, QPoint(from->width() * 3 / 4, from->height() / 2));
                QApplication::processEvents();
                drums.grab().save(dir + "/instrument-drums-mixed.png");
                s()->undo();
            }
        }
        // Let go by the window closing: the note stops too.
        auto *snarePad = drums.findChild<QAbstractButton *>("DrumPad1");
        QTest::mousePress(snarePad, Qt::LeftButton, {}, snarePad->rect().center());
        QCOMPARE(int(s()->editor().mt_audition_held()[0]), 38);
        drums.hide();
        QVERIFY(s()->editor().mt_audition_held().empty());
    }

    void upstreamLayoutPieces() {
        // The Waveform editor: the file's overview over the ruler, its
        // length in the Files panel, its format in the status bar.
        QVERIFY(m_win->editor()->overview()->isVisible());
        QCOMPARE(m_win->editor()->overview()->span(), s()->duration());
        auto *files = m_win->findChild<FilesPanel *>()->list();
        QVERIFY(files->itemWidget(files->item(0))->findChildren<QLabel *>().size() >= 3);
        QCOMPARE(s()->documentDuration(0), 3.0);
        QVERIFY(m_win->findChild<QLabel *>("SessionInfo")->text().contains("8000 Hz"));
        // The Multitrack's headers: rows come with height, the strip picks the view.
        multitrackWithClip();
        TrackHeaders *heads = m_win->multitrack()->headers();
        TrackHeader *h = heads->header(0);
        QVERIFY(h->volume()->isVisible());     // 84 px: the dials and the input fit
        QVERIFY(!h->outputBox()->isVisible()); // the output doesn't
        const double before = pr()->tracks()[0].height;
        m_win->multitrack()->scaleTrackHeights(2.0); // H+ twice over
        QApplication::processEvents();
        QCOMPARE(pr()->tracks()[0].height, before * 2.0);
        QCOMPARE(s()->undoLabel(), QStringLiteral("Track height"));
        h = heads->header(0);
        QVERIFY(h->outputBox()->isVisible());
        m_win->findChild<QToolButton *>("HeaderView1")->click(); // Routing: no dials
        QApplication::processEvents();
        QVERIFY(!heads->header(0)->volume()->isVisible());
        m_win->findChild<QToolButton *>("HeaderView0")->click();
        QApplication::processEvents();
        QVERIFY(heads->header(0)->volume()->isVisible());
        // The header's dial sets the volume, one undo step.
        heads->header(0)->volume()->setValue(-60);
        QCOMPARE(pr()->tracks()[0].volumeDb, -6.0f);
        QCOMPARE(s()->undoLabel(), QStringLiteral("Track settings"));
        // The Master's.
        auto *master = m_win->multitrack()->masterHeader()->findChild<Knob *>();
        master->setValue(-30);
        QCOMPARE(pr()->masterDb(), -3.0f);
        // Snapping off: no pull.
        auto *snap = m_win->findChild<QToolButton *>("StripSnap");
        QVERIFY(snap->isChecked());
        snap->click();
        // --- multi: the button is ruler marks now (upstream 2.5.2); clips, markers and the playhead still pull
        QCOMPARE(lanes()->rulerStep(), 0.0);
        Snapping::setObjects(false);
        QCOMPARE(lanes()->snapTol(), 0.0);
        Snapping::setObjects(true);
        // --- end multi
        snap->click();
        QVERIFY(lanes()->snapTol() > 0.0);
        shot("multitrack-headers");
    }

    void workspacesFavoritesAndShortcuts() {
        // Workspaces: Mastering shows the loudness panels, hides the Mixer.
        QVERIFY(m_win->applyWorkspace("Mastering"));
        QApplication::processEvents();
        QVERIFY(m_win->findChild<QDockWidget *>("StatisticsDock")->isVisible());
        QVERIFY(!m_win->isCenterTabShown(m_win->pianoRoll()));
        // A layout of your own comes back.
        m_win->findChild<QDockWidget *>("DiagnosticsDock")->show();
        m_win->findChild<QDockWidget *>("DiagnosticsDock")->raise();
        QApplication::processEvents();
        m_win->saveWorkspace("Mine");
        QVERIFY(m_win->applyWorkspace("Focused Edit"));
        QVERIFY(!m_win->findChild<QDockWidget *>("DiagnosticsDock")->isVisible());
        QVERIFY(m_win->applyWorkspace("Mine"));
        QVERIFY(m_win->findChild<QDockWidget *>("DiagnosticsDock")->isVisible());
        QVERIFY(!m_win->applyWorkspace("No Such"));
        // Favorites: ☆ in an effect's window puts it on the bar.
        {
            EffectDialog dlg(s(), "af.echo", m_win);
            auto *fav = dlg.findChild<QPushButton *>("EffectFavorite");
            QVERIFY(fav && !fav->isChecked());
            fav->click();
        }
        QCOMPARE(m_win->favorites(), QStringList({"af.echo"}));
        QVERIFY(m_win->findChild<QAction *>("Favorite:af.echo"));
        m_win->setFavorite("af.echo", false);
        QVERIFY(m_win->favorites().isEmpty());
        // Keyboard shortcuts: every command listed; a new key sticks.
        const auto cmds = m_win->commandActions();
        QVERIFY(cmds.size() > 60);
        // --- shell: the new Keyboard Shortcuts window (upstream's shortcuts_ui.rs)
        QMetaObject::invokeMethod(m_win, "openShortcuts");
        auto *sdlg = qobject_cast<ShortcutsDialog *>(m_win->shortcutsDialog());
        QVERIFY(sdlg);
        QVERIFY(sdlg->assign(QStringLiteral("qt:Window:Diagnostics"), 0, QKeySequence("Ctrl+Alt+D")));
        sdlg->close();
        // --- end shell
        QAction *diag = nullptr;
        for (const auto &[path, a] : m_win->commandActions())
            if (path == QStringLiteral("Window/Diagnostics"))
                diag = a;
        QVERIFY(diag);
        QCOMPARE(diag->shortcut(), QKeySequence("Ctrl+Alt+D"));
        QCOMPARE(QSettings().value("shortcuts/Window:Diagnostics").toString(), QStringLiteral("Ctrl+Alt+D"));
    }

    // --- shell: keyboard shortcuts (keymap.rs, shortcuts_ui.rs), Help, Settings, zoom buttons, workspaces
    void shortcutsPresetsClashesAndUndo() {
        QMetaObject::invokeMethod(m_win, "openShortcuts");
        auto *dlg = qobject_cast<ShortcutsDialog *>(m_win->shortcutsDialog());
        QVERIFY(dlg);
        Shortcuts &k = dlg->keys();
        // Upstream's commands, with its names, on this program's actions.
        const Shortcuts::Command *save = k.command("Save");
        QVERIFY(save && save->upstream && save->action);
        QCOMPARE(save->label, QStringLiteral("Save"));
        QVERIFY(k.command("KeyboardShortcuts"));
        QCOMPARE(k.keys("KeyboardShortcuts"), QList<QKeySequence>{QKeySequence("Alt+K")});
        QVERIFY(k.command("ShowLevels")); // a command with no menu item
        QCOMPARE(k.preset(), Shortcuts::audiformName());
        QVERIFY(!k.isCustom());
        // A free key goes on at once; a taken one asks first.
        QVERIFY(dlg->assign("Save", 1, QKeySequence("Ctrl+Alt+F9")));
        QVERIFY(save->action->shortcuts().contains(QKeySequence("Ctrl+Alt+F9")));
        QVERIFY(k.isCustom());
        QVERIFY(!dlg->assign("Save", 1, QKeySequence("Alt+K")));
        QVERIFY(dlg->pendingText().contains(QStringLiteral("is already used by")));
        dlg->answerPending(true);
        QVERIFY(k.keys("KeyboardShortcuts").isEmpty());
        QVERIFY(k.keys("Save").contains(QKeySequence("Alt+K")));
        QCOMPARE(QSettings().value("shortcuts/cmd/KeyboardShortcuts").toString(), QString());
        dlg->undo();
        QCOMPARE(k.keys("KeyboardShortcuts"), QList<QKeySequence>{QKeySequence("Alt+K")});
        // Search, by a key as well as a name.
        dlg->setSearch("Alt+K");
        QVERIFY(dlg->shownCommands().contains("KeyboardShortcuts"));
        dlg->setSearch(QString());
        // The keyboard picture: a picked key, cleared off every command.
        dlg->pickKey(Qt::Key_F9);
        dlg->clearPicked();
        QVERIFY(!k.keys("Save").contains(QKeySequence("Ctrl+Alt+F9")));
        // Audition Style, and back.
        dlg->choosePreset(Shortcuts::auditionName());
        QCOMPARE(k.base(), QStringLiteral("Audition"));
        QCOMPARE(QSettings().value("shortcuts/_preset").toString(), Shortcuts::auditionName());
        dlg->choosePreset(Shortcuts::audiformName());
        QVERIFY(!k.isCustom());
        QCOMPARE(save->action->shortcuts(), save->defaults);
        // A preset of your own: saved, chosen, deleted.
        QVERIFY(dlg->assign("Save", 1, QKeySequence("Ctrl+Alt+F8")));
        QVERIFY(dlg->saveAs("Mine (test)"));
        QVERIFY(Shortcuts::userPresets().contains("Mine (test)"));
        QVERIFY(!k.isCustom());
        dlg->choosePreset(Shortcuts::audiformName());
        QVERIFY(!k.keys("Save").contains(QKeySequence("Ctrl+Alt+F8")));
        dlg->choosePreset("Mine (test)");
        QVERIFY(k.keys("Save").contains(QKeySequence("Ctrl+Alt+F8")));
        dlg->deletePreset("Mine (test)");
        QVERIFY(!Shortcuts::userPresets().contains("Mine (test)"));
        dlg->choosePreset(Shortcuts::audiformName());
        // Saved keys come back in a new window's model.
        QVERIFY(dlg->assign("Save", 1, QKeySequence("Ctrl+Alt+F7")));
        dlg->close();
        QApplication::processEvents();
        QVERIFY(Shortcuts::load(m_win).keys("Save").contains(QKeySequence("Ctrl+Alt+F7")));
        // Upstream's caps: | sits on Shift+\, + on Shift+=.
        QCOMPARE(ShortcutsDialog::capOf(QKeySequence(Qt::Key_Bar)).key, int(Qt::Key_Backslash));
        QVERIFY(ShortcutsDialog::capOf(QKeySequence(Qt::Key_Plus)).shift);
        QCOMPARE(ShortcutsDialog::fromPress(Qt::Key_Bar, Qt::ShiftModifier), QKeySequence(Qt::Key_Bar));
    }

    void helpMenuDiscordAndSettings() {
        auto *discord = m_win->findChild<QPushButton *>("DiscordButton");
        QVERIFY(discord);
        QCOMPARE(discord->text(), QStringLiteral("Discord"));
        QVERIFY(m_win->menuBar()->cornerWidget(Qt::TopRightCorner)->isAncestorOf(discord));
        for (const char *n : {"GettingStarted", "ReportProblem", "JoinDiscord", "About"})
            QVERIFY2(m_win->findChild<QAction *>(n), n);
        auto *prefs = m_win->findChild<QAction *>("Preferences");
        QVERIFY(prefs->text().remove('&').startsWith(QStringLiteral("Settings")));
        // Interface Size: saved for the next start.
        QTimer::singleShot(0, this, [] {
            for (QWidget *w : QApplication::topLevelWidgets())
                if (auto *d = qobject_cast<PreferencesDialog *>(w)) {
                    auto *zoom = d->findChild<QComboBox *>("PrefInterfaceSize");
                    QVERIFY(zoom);
                    QCOMPARE(zoom->count(), 9);
                    QCOMPARE(zoom->currentText(), QStringLiteral("100%"));
                    zoom->setCurrentIndex(zoom->findData(1.25));
                    QVERIFY(d->findChild<QPushButton *>("PrefShowBackups"));
                    d->findChild<QDialogButtonBox *>()->button(QDialogButtonBox::Ok)->click();
                }
        });
        prefs->trigger();
        QCOMPARE(Prefs::uiScale(), 1.25);
        Prefs::setUiScale(1.0);
    }

    void zoomButtonsAndWorkspaceColumns() {
        for (const char *n : {"ZoomAmpIn", "ZoomAmpOut", "ZoomTimeIn", "ZoomTimeOut", "ZoomOutFull", "ZoomToSelection",
                              "ZoomTracksIn", "ZoomTracksOut"})
            QVERIFY2(m_win->findChild<QToolButton *>(n), n);
        QVERIFY(Chrome::isWide(Chrome::Glyph::ZoomTimeIn));
        // Levels under the Editor only; Range at the foot of the right column.
        QCOMPARE(m_win->corner(Qt::BottomRightCorner), Qt::RightDockWidgetArea);
        QVERIFY(m_win->applyWorkspace("Music"));
        QCOMPARE(m_win->dockWidgetArea(m_win->findChild<QDockWidget *>("RangeDock")), Qt::RightDockWidgetArea);
        QCOMPARE(m_win->dockWidgetArea(m_win->findChild<QDockWidget *>("LevelsDock")), Qt::BottomDockWidgetArea);
        QVERIFY(m_win->applyWorkspace("Focused Edit"));
        QCOMPARE(m_win->dockWidgetArea(m_win->findChild<QDockWidget *>("RangeDock")), Qt::LeftDockWidgetArea);
    }

    void filesPanelPicksSeveral() {
        const QString second = m_dir.filePath("second.wav");
        QVERIFY(writeWav(second, 8000, 1.0));
        QVERIFY(m_win->openFile(second));
        auto *files = m_win->findChild<FilesPanel *>()->list();
        QCOMPARE(files->count(), 2);
        // Ctrl+A in the list picks every file.
        files->setFocus();
        QTest::keyClick(files, Qt::Key_A, Qt::ControlModifier);
        QCOMPARE(files->selectedItems().size(), 2);
        // A picked row's name reads on the wash.
        auto *name = files->itemWidget(files->item(0))->findChild<QLabel *>();
        QCOMPARE(name->foregroundRole(), QPalette::HighlightedText);
    }
    // --- end shell

    void clipAutomationLanes() {
        multitrackWithClip();
        const MtClip c = pr()->clips().first();
        const qint64 owner = Project::clipOwner(c.id);
        const int lane = pr()->addLane(owner, 0); // Volume
        QCOMPARE(lane, 0);
        pr()->showClipLanes(c.id, true);
        QVERIFY(pr()->clipLanesShown(c.id));
        // A point half a second into the clip, given in timeline time.
        QCOMPARE(pr()->addPoint(owner, 0, c.start + 0.5, -6.0), 0);
        const QList<MtLane> lanes = pr()->lanes(owner);
        QCOMPARE(lanes.size(), 1);
        QVERIFY(std::abs(lanes[0].points[0].x() - (c.start + 0.5)) < 1e-6);
        QCOMPARE(lanes[0].points[0].y(), -6.0);
        QCOMPARE(lanes[0].label, QStringLiteral("Volume"));
        // Moving the clip carries its lane along.
        QVERIFY(pr()->beginMove(c.id, c.start, false));
        pr()->dragMove(c.start + 2.0, 0, 0.0, 0.0);
        pr()->endGesture("Move clip");
        QVERIFY(std::abs(pr()->lanes(owner)[0].points[0].x() - (c.start + 2.5)) < 1e-3);
        QApplication::processEvents();
        shot("clip-lane");
    }

    void newTrackGoesBelowTheOneYoureOn() {
        multitrackWithClip();
        const int n = static_cast<int>(pr()->tracks().size());
        QVERIFY(n >= 3);
        const quint64 second = pr()->tracks()[1].id;
        // On track 2: Ctrl+Shift+T puts the new track right under it.
        QTest::mouseClick(lanes(), Qt::LeftButton, {}, at(8.0, 1));
        key(Qt::Key_T, Qt::ControlModifier | Qt::ShiftModifier);
        QCOMPARE(int(pr()->tracks().size()), n + 1);
        QCOMPARE(pr()->tracks()[1].id, second);
        const quint64 added = pr()->tracks()[2].id;
        QVERIFY(added != second);
        QCOMPARE(pr()->undoLabel(), QStringLiteral("Add track"));
        // The new one is selected: the next goes under it.
        key(Qt::Key_M, Qt::ControlModifier | Qt::ShiftModifier);
        QCOMPARE(int(pr()->tracks().size()), n + 2);
        QVERIFY(pr()->tracks()[3].isMidi());
        QCOMPARE(pr()->tracks()[2].id, added);
        // One undo step takes the add back.
        s()->undo();
        QCOMPARE(int(pr()->tracks().size()), n + 1);
        for (const MtTrack &t : pr()->tracks())
            QVERIFY(!t.isMidi());
    }

    void trimSeveralSelectedClips() {
        multitrackWithClip();
        QVERIFY(pr()->addFileClip(0, 1, 2.0)); // the 3 s file on track 2 at 2 s
        QApplication::processEvents();
        QList<MtClip> cs = pr()->clips();
        QCOMPARE(cs.size(), 2);
        // Box both, then drag the first clip's right edge in by a second.
        drag(lanes(), at(0.5, 0, 0.1), at(6.0, 1, 0.9));
        QCOMPARE(pr()->selectedClips().size(), 2);
        cs = pr()->clips();
        const MtClip a = cs[0].track == 0 ? cs[0] : cs[1];
        const MtClip b = cs[0].track == 0 ? cs[1] : cs[0];
        const QRectF r = lanes()->clipRect(a);
        drag(lanes(), QPointF(r.right() - 1, r.center().y()).toPoint(), at(a.end() - 1.0, 0, 0.6));
        double ea = 0, eb = 0;
        for (const MtClip &c : pr()->clips())
            (c.id == a.id ? ea : eb) = c.end();
        QVERIFY2(std::abs(ea - (a.end() - 1.0)) < 0.05, qPrintable(QString::number(ea)));
        QVERIFY2(std::abs(eb - (b.end() - 1.0)) < 0.05, qPrintable(QString::number(eb)));
        QCOMPARE(pr()->undoLabel(), QStringLiteral("Trim clips"));
        s()->undo();
        for (const MtClip &c : pr()->clips())
            QVERIFY(std::abs(c.end() - (c.id == a.id ? a.end() : b.end())) < 1e-6);
    }

    void sessionProperties() {
        multitrackWithClip();
        const af2::SessionProps before = s()->editor().mt_props();
        QCOMPARE(before.tracks, uint32_t(pr()->tracks().size()));
        QCOMPARE(before.clips, 1u);
        QCOMPARE(before.files, 1u);
        SessionPropertiesDialog dlg(pr(), m_win);
        dlg.findChild<QLineEdit *>("SessionName")->setText("Renamed Here");
        auto *rate = dlg.findChild<QComboBox *>("SessionRate");
        rate->setCurrentIndex(rate->findData(96000));
        dlg.apply();
        QCOMPARE(pr()->name(), QStringLiteral("Renamed Here"));
        QCOMPARE(s()->editor().mt_rate(), 96000u);
        QCOMPARE(s()->undoLabel(), QStringLiteral("Session Properties"));
        // One step back puts both back.
        s()->undo();
        QCOMPARE(s()->editor().mt_rate(), before.rate);
        QCOMPARE(pr()->name(), QString::fromUtf8(std::string(before.name).c_str()));
        // How it keeps its audio: switched, it saves beside its file as the
        // other kind at the next save.
        QTemporaryDir dir;
        const QString file = dir.filePath("Props.audfrm");
        QString err;
        QVERIFY2(pr()->save(file, &err), qPrintable(err));
        QVERIFY(!pr()->isDirty());
        QCOMPARE(pr()->storage(), QStringLiteral("audfrm"));
        SessionPropertiesDialog dlg2(pr(), m_win);
        dlg2.findChild<QRadioButton *>("StorageOneFile")->setChecked(true);
        QVERIFY(dlg2.findChild<QLabel *>("StorageMoves")->text().contains("Props.audpack"));
        dlg2.apply();
        QCOMPARE(pr()->storage(), QStringLiteral("audpack"));
        QVERIFY(pr()->isDirty());
        QCOMPARE(QFileInfo(pr()->savePath()).fileName(), QStringLiteral("Props.audpack"));
        // A file of that name already there: numbered, never overwritten.
        QFile other(dir.filePath("Props.audpack"));
        QVERIFY(other.open(QIODevice::WriteOnly));
        other.close();
        QCOMPARE(QFileInfo(pr()->savePath()).fileName(), QStringLiteral("Props (2).audpack"));
        QVERIFY(other.remove());
        QAction *save = nullptr;
        for (QAction *a : m_win->findChildren<QAction *>())
            if (a->text().remove('&') == QLatin1String("Save") && a->shortcut() == QKeySequence::Save)
                save = a;
        QVERIFY(save);
        save->trigger();
        QVERIFY(QFileInfo::exists(dir.filePath("Props.audpack")));
        QVERIFY(pr()->path().endsWith("Props.audpack"));
        QCOMPARE(pr()->storage(), QStringLiteral("audpack"));
        QVERIFY(!pr()->isDirty());
    }

    // A session whose files went elsewhere: opening it lists them, each
    // replaced (the others in that folder found with it) or left blank.
    void missingFilesReplacedOrLeftBlank() {
        QTemporaryDir dir;
        const QString a = dir.filePath("kick.wav"), b = dir.filePath("pad.wav"), c = dir.filePath("vox.wav");
        QVERIFY(writeWav(a, 8000, 1.0));
        QVERIFY(writeWav(b, 8000, 2.0, 220));
        QVERIFY(writeWav(c, 8000, 1.5, 660));
        key(Qt::Key_2, Qt::AltModifier);
        QVERIFY(s()->isMultitrack());
        double at = 0;
        for (const QString &f : {a, b, c}) {
            QVERIFY(m_win->openFile(f));
            QVERIFY(pr()->addFileClip(s()->currentIndex(), 0, at));
            at += 3;
        }
        const QString file = dir.filePath("Moved.audfrm");
        QString err;
        QVERIFY2(pr()->save(file, &err), qPrintable(err));
        // kick and pad move to another folder; vox is gone for good.
        QVERIFY(QDir(dir.path()).mkdir("elsewhere"));
        QVERIFY(QFile::rename(a, dir.filePath("elsewhere/kick.wav")));
        QVERIFY(QFile::rename(b, dir.filePath("elsewhere/pad.wav")));
        QVERIFY(QFile::remove(c));
        for (int i = s()->documentCount() - 1; i >= 0; --i)
            s()->closeDocument(i);
        pr()->closeSession(0);
        QVERIFY(m_win->openSession(file));
        auto *dlg = m_win->findChild<MissingFilesDialog *>();
        QVERIFY(dlg);
        QVERIFY(QTest::qWaitForWindowExposed(dlg));
        QCOMPARE(pr()->clips().size(), 3);
        for (const MtClip &k : pr()->clips())
            QVERIFY(k.missing);
        const rust::Vec<af2::MissingMedia> gone = s()->editor().mt_missing_media();
        QCOMPARE(gone.size(), size_t(3));
        auto idOf = [&](const char *name) {
            for (const af2::MissingMedia &m : gone)
                if (std::string(m.path).find(name) != std::string::npos)
                    return quint64(m.media);
            return quint64(0);
        };
        const quint64 kick = idOf("kick"), pad = idOf("pad"), vox = idOf("vox");
        QVERIFY(kick && pad && vox);
        QVERIFY(dlg->findChild<QPushButton *>(QStringLiteral("MissingReplace:%1").arg(kick)));
        sessionsShot(dlg, "missing-files");
        // Replacing kick finds pad beside it.
        QVERIFY(dlg->replace(kick, dir.filePath("elsewhere/kick.wav")));
        QCOMPARE(s()->editor().mt_missing_media().size(), size_t(1));
        QVERIFY(!dlg->findChild<QPushButton *>(QStringLiteral("MissingReplace:%1").arg(pad))->isEnabled());
        QVERIFY(dlg->findChild<QLabel *>(QStringLiteral("MissingState:%1").arg(pad))->text().contains("elsewhere"));
        // vox left blank: silent, in its place, no longer missing.
        dlg->findChild<QPushButton *>(QStringLiteral("MissingBlank:%1").arg(vox))->click();
        QVERIFY(s()->editor().mt_missing_media().empty());
        QVERIFY(!dlg->findChild<QPushButton *>("MissingBlankAll")->isEnabled());
        for (const MtClip &k : pr()->clips())
            QVERIFY(!k.missing);
        QCOMPARE(pr()->clips().size(), 3);
        QVERIFY(pr()->isDirty());
        sessionsShot(dlg, "missing-files-done");
        dlg->close();
        // Saved, it opens with nothing missing (the blank one written beside it).
        QVERIFY2(pr()->save(file, &err), qPrintable(err));
        pr()->closeSession(0);
        QVERIFY(m_win->openSession(file));
        QApplication::processEvents();
        QVERIFY(!m_win->findChild<MissingFilesDialog *>());
        for (const MtClip &k : pr()->clips())
            QVERIFY(!k.missing);
    }

    void clipKeyframeLines() {
        QSettings().setValue("prefs/clipKeyframes", true);
        Prefs::instance()->notify();
        multitrackWithClip();
        const MtClip c = pr()->clips().first();
        const QList<Project::ClipLine> lines = pr()->clipLines(c.id);
        QCOMPARE(lines.size(), 2); // volume and pan, neither made yet
        QCOMPARE(lines[0].data.target, 0);
        QCOMPARE(lines[0].lane, -1);
        QCOMPARE(lines[1].data.target, 1);
        // A press on the volume line makes its lane and a point, dragged
        // down: one step for the point, one for the move.
        lanes()->resize(800, 400);
        QApplication::processEvents();
        const QRectF r = lanes()->clipRect(c);
        const QRectF area = MultitrackView::laneArea(r.adjusted(0, 15, 0, 0));
        const double y0 = MultitrackView::valueToY(area, lines[0].data, lines[0].data.value);
        const QPoint from(int(lanes()->timeToX(c.start + 1.0)), int(std::lround(y0)));
        drag(lanes(), from, from + QPoint(0, 20));
        const QList<MtLane> made = pr()->lanes(Project::clipOwner(c.id));
        QCOMPARE(made.size(), 1);
        QCOMPARE(made[0].target, 0);
        QCOMPARE(made[0].points.size(), 1);
        QVERIFY(made[0].points[0].y() < lines[0].data.value);
        QCOMPARE(pr()->clips().first().start, c.start); // the clip stayed put
        QCOMPARE(pr()->clipLines(c.id)[0].lane, 0);
        QApplication::processEvents();
        shot("clip-keyframes");
        // Off: the clip's body is the clip's again.
        QAction *keys = m_win->findChild<QAction *>("ClipKeyframes");
        keys->setChecked(true); // as its menu shows it
        keys->trigger();
        QVERIFY(!Prefs::clipKeyframes());
        QVERIFY(pr()->clipLines(c.id).size() > 0 && lanes()->clipLayerBuilds() > 0);
        QSettings().remove("prefs/clipKeyframes");
        Prefs::instance()->notify();
    }

    void midiVelocityOnClips() {
        multitrackWithClip();
        const quint64 midi = pr()->addMidiTrack();
        const int row = static_cast<int>(pr()->tracks().size()) - 1;
        QCOMPARE(pr()->tracks()[row].id, midi);
        QTest::mouseDClick(lanes(), Qt::LeftButton, {}, at(2.5, row));
        quint64 clip = 0;
        for (const MtClip &c : pr()->clips())
            if (c.midi)
                clip = c.id;
        QVERIFY(clip);
        af2::Editor &ed = s()->editor();
        QVERIFY(ed.mt_add_note(clip, 60, 1.0, 1.0, 64) >= 0);
        QVERIFY(ed.mt_add_note(clip, 64, 1.0, 1.0, 64) >= 0); // together: one dot
        pr()->notifyEdited();
        lanes()->resize(800, 400);
        QApplication::processEvents();
        QAction *vel = m_win->findChild<QAction *>("MidiVelocityOnClips");
        QVERIFY(vel && !vel->isChecked());
        vel->trigger();
        QVERIFY(Prefs::midiVelocityLines());
        QApplication::processEvents();
        MtClip mc;
        for (const MtClip &c : pr()->clips())
            if (c.id == clip)
                mc = c;
        const QRectF r = lanes()->clipRect(mc);
        const QRectF body(r.left(), r.top() + 19, r.width(), r.height() - 26);
        const double x = lanes()->timeToX(ed.mt_midi_secs(clip, 1.0));
        const QPoint dot(int(std::lround(x)), int(std::lround(body.bottom() - 64 / 127.0 * body.height())));
        drag(lanes(), dot, QPoint(dot.x(), int(body.top()) + 1));
        const rust::Vec<af2::NoteInfo> notes = ed.mt_midi_notes(clip);
        QVERIFY(notes[0].velocity > 110);
        QCOMPARE(notes[0].velocity, notes[1].velocity);
        QCOMPARE(s()->undoLabel(), QStringLiteral("Set Velocity"));
        m_win->centerTabs()->setCurrentIndex(0);
        QApplication::processEvents();
        shot("midi-velocity");
        vel->trigger();
        QVERIFY(!Prefs::midiVelocityLines());
        QSettings().remove("prefs/midiVelocityLines");
    }

    void themeColorsTurnTheTheme() {
        Theme *th = Theme::instance();
        QVERIFY(th->apply(QStringLiteral("Zero Point")));
        bool own = true;
        const QList<double> base = th->hues(&own);
        QCOMPARE(base.size(), 3);
        QVERIFY(!own);
        const QColor wave = th->colors().wave;
        th->setHues({187, 325, 228}); // Ice
        QCOMPARE(th->current(), QStringLiteral("Zero Point"));
        th->hues(&own);
        QVERIFY(own);
        QVERIFY(th->colors().wave != wave || th->colors().waveCentre != wave);
        QCOMPARE(qRound(th->hues()[0]), 187);
        // Kept for that theme across picks.
        QVERIFY(th->apply(QStringLiteral("Analog")));
        QVERIFY(th->apply(QStringLiteral("Zero Point")));
        QCOMPARE(qRound(th->hues()[0]), 187);
        // The menu's sliders show them; back to the theme's own colours.
        auto *menu = m_win->findChild<QMenu *>("ThemeColorsMenu");
        QVERIFY(menu && menu->menuAction()->isEnabled());
        Q_EMIT menu->aboutToShow();
        QCOMPARE(menu->findChild<QSlider *>("ThemeHue0")->value(), 187);
        m_win->findChild<QAction *>("ThemeHuesBack")->trigger();
        th->hues(&own);
        QVERIFY(!own);
        QCOMPARE(th->colors().wave, wave);
        th->applySaved();
    }

    void pluginGenericControls() {
        multitrackWithClip();
        const quint64 t = pr()->tracks()[0].id;
        const int slot = s()->editor().rack_add(0, t, "vst3:0123456789ABCDEF0123456789ABCDEF");
        QVERIFY(slot >= 0);
        // Not installed here: the window says so and lists nothing.
        PluginControlsDialog dlg(s(), pr(), 0, t, slot, "Missing", m_win);
        QCOMPARE(dlg.controlCount(), 0);
    }

    void audiform1Import() {
        QTemporaryDir dir;
        QFile prefs(dir.filePath("preferences.alprefs"));
        QVERIFY(prefs.open(QIODevice::WriteOnly));
        prefs.write(R"({"values":{"app.settings":{"backupCount":4,"soloExclusive":true},"editor.settings":{"timeFormat":"samples"}}})");
        prefs.close();
        const QByteArray d = dir.path().toUtf8();
        QVERIFY(af2::af1_find_in(rust::Str(d.constData(), d.size())).found);
        // The report box closes itself here.
        QTimer::singleShot(0, this, [] {
            for (QWidget *w : QApplication::topLevelWidgets())
                if (auto *box = qobject_cast<QMessageBox *>(w); box && box->isVisible())
                    box->accept();
        });
        const QStringList report = PreferencesDialog::importAf1(m_win, s(), dir.path(), true, false);
        QVERIFY(!report.isEmpty());
        QCOMPARE(QSettings().value("prefs/backupsKeep").toInt(), 4);
        QVERIFY(Prefs::exclusiveSolo());
        QCOMPARE(Prefs::timeFormat(), Prefs::Samples);
        QSettings().remove("prefs");
    }

    void space3d() {
        multitrackWithClip();
        auto *panel = m_win->findChild<SpacePanel *>();
        QVERIFY(panel);
        // 5.1, heard on stereo speakers.
        auto *layout = panel->findChild<QComboBox *>("SpaceLayout");
        layout->setCurrentIndex(layout->findData(QStringLiteral("5.1")));
        QCOMPARE(QString::fromUtf8(std::string(s()->editor().mt_space().layout).c_str()), QStringLiteral("5.1"));
        QCOMPARE(s()->undoLabel(), QStringLiteral("3D Space"));
        // Drag the track's dot to the back left of the room.
        const quint64 t = pr()->tracks()[0].id;
        panel->pick(t);
        RoomView *room = panel->room();
        room->resize(300, 300);
        const af2::SpotInfo before = s()->editor().mt_spot(t);
        QVERIFY(before.placed);
        drag(room, room->toScreen(before.x, before.y).toPoint(), room->toScreen(-0.8, -0.8).toPoint());
        const af2::SpotInfo now = s()->editor().mt_spot(t);
        QVERIFY(std::abs(now.x + 0.8) < 0.05 && std::abs(now.y + 0.8) < 0.05);
        QCOMPARE(s()->undoLabel(), QStringLiteral("Move in 3D"));
        // Height from its control.
        panel->findChild<QDoubleSpinBox *>("SpaceHeight")->setValue(0.5);
        QCOMPARE(s()->editor().mt_spot(t).z, 0.5);
        m_win->findChild<QDockWidget *>("SpaceDock")->show();
        QApplication::processEvents();
        shot("space-3d");
        // Channel Routing lists the session's six speakers.
        PreferencesDialog prefs(s(), m_win);
        prefs.showPage("Channel Routing");
        QVERIFY(prefs.findChild<QCheckBox *>("PrefSpeakersOut"));
    }

    void spatializeToSurround() {
        SpatializeDialog dlg(s(), m_win);
        dlg.setLayout("7.1.4");
        QVERIFY(dlg.apply());
        QCOMPARE(s()->channels(), 12);
        QCOMPARE(s()->undoLabel(), QStringLiteral("Spatialize to 7.1.4"));
        s()->undo();
        QCOMPARE(s()->channels(), 2);
    }

    void pianoRollCopyPasteAndTools() {
        multitrackWithClip();
        pr()->addMidiTrack();
        const int row = static_cast<int>(pr()->tracks().size()) - 1;
        QApplication::processEvents();
        QTest::mouseDClick(lanes(), Qt::LeftButton, {}, at(0.5, row));
        auto *roll = m_win->findChild<PianoRoll *>();
        PianoGrid *g = roll->grid();
        g->resize(700, 400);
        g->showPitch(60);
        QTest::mouseClick(g, Qt::LeftButton, {}, QPointF(g->beatToX(0.0), g->pitchToY(60) + 4).toPoint());
        QCOMPARE(g->notes().size(), 1);
        g->setPicked({0});
        g->setFocus();
        // Duplicate: right after it.
        QTest::keyClick(g, Qt::Key_D, Qt::ControlModifier);
        QCOMPARE(g->notes().size(), 2);
        QCOMPARE(g->notes()[1].start, 0.25);
        QCOMPARE(g->picked(), QList<int>({1}));
        // Copy, then paste where the roll was clicked last.
        QTest::keyClick(g, Qt::Key_C, Qt::ControlModifier);
        pr()->setCursor(30.0); // the playhead outside the clip: where it was clicked last
        roll->lastBeat = 2.0;
        QTest::keyClick(g, Qt::Key_V, Qt::ControlModifier);
        QCOMPARE(g->notes().size(), 3);
        QCOMPARE(g->notes()[2].start, 2.0);
        // Tools: velocity on every note (none picked).
        g->setPicked({});
        roll->noteTool(0, 33);
        for (const PianoNote &n : g->notes())
            QCOMPARE(n.velocity, 33);
        QCOMPARE(s()->undoLabel(), QStringLiteral("Set velocity"));
        // Cut takes the picked away and keeps them for Paste.
        g->setPicked({0});
        QTest::keyClick(g, Qt::Key_X, Qt::ControlModifier);
        QCOMPARE(g->notes().size(), 2);
        QVERIFY(roll->findChild<QToolButton *>("PianoTools"));
    }

    void autosaveOffersNothingFromThisRun() {
        multitrackWithClip();
        QVERIFY(s()->editor().autosave_now() >= 1);
        QVERIFY2(s()->editor().autosave_recoverable().empty(), "our own copies, while running");
        s()->editor().autosave_clean_exit();
    }

    void armingAndRecordingWithoutADevice() {
        multitrackWithClip();
        TrackHeader *h = m_win->multitrack()->headers()->header(1);
        h->armButton()->click();
        QVERIFY(s()->editor().mt_armed(pr()->tracks()[1].id));
        QCOMPARE(s()->undoLabel(), QStringLiteral("Arm"));
        // A track's own input, saved with the session.
        const QByteArray line("system");
        QVERIFY(s()->editor().rec_set_track_line(pr()->tracks()[1].id, rust::Str(line.constData(), line.size())));
        // No audio device here: Record says why and records nothing.
        QSignalSpy msg(s(), &Session::message);
        m_win->findChild<QAction *>("Record")->trigger();
        QVERIFY(!s()->isRecording());
        if (!s()->hasDevice()) {
            QVERIFY(!msg.isEmpty());
            QVERIFY(msg.last().value(0).toString().contains("audio device"));
            QVERIFY(!m_win->findChild<QAction *>("Record")->isChecked());
        }
    }

    void monitorInputKey() {
        multitrackWithClip();
        pr()->addMidiTrack();
        TrackHeaders *heads = m_win->multitrack()->headers();
        TrackHeader *h = heads->header(0);
        const quint64 id = pr()->tracks()[0].id;
        QToolButton *mon = h->monitorButton();
        QVERIFY(mon->isVisible());
        QVERIFY(mon->toolTip().contains("Monitor input: off"));
        QVERIFY(mon->toolTip().contains("Ctrl+Shift"));
        // On: it waits for the arm (outlined, not lit), warning once about feedback.
        QSignalSpy msg(s(), &Session::message);
        mon->click();
        QVERIFY(s()->editor().mt_track_live(id).monitor);
        QCOMPARE(s()->undoLabel(), QStringLiteral("Monitor Input On"));
        QVERIFY(!mon->isChecked());
        QVERIFY(mon->toolTip().contains("once the track is armed"));
        QCOMPARE(msg.size(), 1);
        QVERIFY(msg.last().value(0).toString().contains("headphones"));
        // Armed: heard (lit).
        h->armButton()->click();
        QVERIFY(mon->isChecked());
        QVERIFY(mon->toolTip().contains("heard through the track's effects"));
        shot("monitor-lit");
        // Undo the arm and the monitor: off again, as one step each.
        s()->undo();
        s()->undo();
        QVERIFY(!s()->editor().mt_track_live(id).monitor);
        QVERIFY(mon->toolTip().contains("Monitor input: off"));
        // Ctrl+Shift+click: every audio track, one step; MIDI tracks keep theirs.
        QTest::mouseClick(mon, Qt::LeftButton, Qt::ControlModifier | Qt::ShiftModifier);
        int audio = 0;
        for (const MtTrack &t : pr()->tracks()) {
            QCOMPARE(s()->editor().mt_track_live(t.id).monitor, !t.isMidi() && !t.isBus());
            audio += !t.isMidi() && !t.isBus();
        }
        QVERIFY(audio >= 2);
        QCOMPARE(s()->undoLabel(), QStringLiteral("Monitor Input On"));
        QCOMPARE(msg.size(), 1); // the warning came once
        s()->undo();
        for (const MtTrack &t : pr()->tracks())
            QVERIFY(!s()->editor().mt_track_live(t.id).monitor);
        // A MIDI track has no monitor key (no audio input), but pre-render.
        TrackHeader *midi = heads->header(pr()->tracks().size() - 1);
        QVERIFY(midi->monitorButton()->isHidden());
        QVERIFY(!midi->prerenderButton()->isHidden());
    }

    void prerenderKey() {
        multitrackWithClip();
        TrackHeader *h = m_win->multitrack()->headers()->header(0);
        const quint64 id = pr()->tracks()[0].id;
        QToolButton *pre = h->prerenderButton();
        QVERIFY(pre->isVisible());
        QVERIFY(pre->toolTip().contains("render this track's clips and effects ahead"));
        pre->click();
        QCOMPARE(s()->undoLabel(), QStringLiteral("Pre-render"));
        af2::TrackLive l = s()->editor().mt_track_live(id);
        QVERIFY(l.prerender);
        QVERIFY(pre->toolTip().contains("Click to stop pre-rendering."));
        // The render runs in the background and then plays.
        QTRY_VERIFY_WITH_TIMEOUT(s()->editor().mt_track_live(id).status == 1, 20000);
        QTRY_VERIFY(pre->isChecked());
        QVERIFY(pre->toolTip().startsWith("Pre-rendered: playback uses the rendered track"));
        shot("prerender-ready");
        // The lane says so: "Rendered" on its chip, a green line along its top.
        {
            const QImage g = lanes()->grab().toImage();
            const int y = int(g.devicePixelRatio()); // the line's second pixel row
            int green = 0;
            for (int x = 0; x < g.width(); x += 7) {
                const QColor c = g.pixelColor(x, y);
                green += std::abs(c.red() - 90) < 16 && std::abs(c.green() - 210) < 16 && std::abs(c.blue() - 120) < 16;
            }
            QVERIFY2(green > g.width() / 7 / 2, "the green line along the lane's top");
        }
        // The track menu's Track Options has Pre-render, checked; it turns
        // it off as one step.
        {
            QMenu menu;
            TrackHeader::fillMenu(menu, pr(), pr()->tracks()[0], 0, m_win);
            QAction *a = menu.findChild<QAction *>(QStringLiteral("TrackPrerender"));
            QVERIFY(a);
            QVERIFY(a->isChecked());
            a->trigger();
            QVERIFY(!s()->editor().mt_track_live(id).prerender);
            QCOMPARE(s()->undoLabel(), QStringLiteral("Pre-render"));
            s()->undo();
            QVERIFY(s()->editor().mt_track_live(id).prerender);
            QTRY_VERIFY_WITH_TIMEOUT(s()->editor().mt_track_live(id).status == 1, 20000);
        }
        // A change to the sound: rendered again (the Rust tests follow it
        // going stale in between; a cached render may be found at once).
        pr()->split(pr()->clips()[0].id, 2.0);
        QTest::qWait(40);
        QTRY_VERIFY_WITH_TIMEOUT(s()->editor().mt_track_live(id).status == 1, 20000);
        // Undo: the split, then pre-render off.
        s()->undo();
        s()->undo();
        l = s()->editor().mt_track_live(id);
        QVERIFY(!l.prerender);
        QCOMPARE(int(l.status), 0);
        QVERIFY(!pre->isChecked());
        QVERIFY(pre->toolTip().startsWith("Pre-render: render this track's"));
        // The words while it renders.
        QVERIFY(TrackHeader::prerenderTip(2, 0.42f).contains("rendering, 42% done"));
        QVERIFY(TrackHeader::prerenderTip(3, -1).contains("waiting"));
    }

    void loadFailureKeepsTheFile() {
        QString error;
        QVERIFY(!s()->load(m_dir.filePath("missing.wav"), &error));
        QVERIFY(!error.isEmpty());
        QVERIFY(std::abs(s()->duration() - 3.0) < kEps);
    }

    // --- Retro chrome (win95, backlit, pixel, the theme font) ---
    void retroChromeGreyDesktop() {
        m_win->resize(1600, 900);
        for (const char *n : {"PhaseDock", "LevelsDock", "RangeDock", "StatisticsDock"})
            if (auto *d = m_win->findChild<QDockWidget *>(n))
                d->show();
        QApplication::processEvents();
        const QFont before = QApplication::font();
        QVERIFY(Theme::instance()->apply(QStringLiteral("Grey Desktop '95")));
        QApplication::processEvents();
        QTest::qWait(50);
        shot("retro-grey-desktop-95");
        QVERIFY(Retro::on());
        QCOMPARE(Theme::instance()->styleName(), QStringLiteral("win95"));
        // The 1995 face, small (Microsoft Sans Serif where installed, else
        // a stand-in).
        QCOMPARE(QApplication::font().pointSizeF(), 8.25);
        if (!Fonts::systemFamily().isEmpty())
            QCOMPARE(QApplication::font().family(), Fonts::systemFamily());
        // White fields; grey lists, their viewports too.
        auto *filter = m_win->findChild<FilesPanel *>()->findChild<QLineEdit *>();
        QVERIFY(filter && filter->isEnabled());
        QCOMPARE(filter->palette().color(QPalette::Base), QColor(Qt::white));
        auto *list = m_win->findChild<QListWidget *>();
        QVERIFY(list);
        QCOMPARE(list->viewport()->palette().color(QPalette::Base), Retro::kFace);
        // Panels are windows: a caption over raised tabs, a border round them.
        auto *center = m_win->findChild<QTabWidget *>("CenterTabs");
        QCOMPARE(center->tabBar()->tabRect(0).height(), Retro::kTabBar);
        QCOMPARE(center->tabBar()->geometry().top(), 0);
        auto *files = m_win->findChild<QDockWidget *>("FilesDock");
        QCOMPARE(files->contentsMargins(), QMargins(2, 0, 2, 2));
        auto *levels = m_win->findChild<QDockWidget *>("LevelsDock");
        QCOMPARE(levels->titleBarWidget()->height(), Retro::kTabBar);
        // Tab titles as written, not in spaced capitals.
        for (auto *l : levels->titleBarWidget()->findChildren<QLabel *>())
            QCOMPARE(l->font().capitalization(), QFont::MixedCase);
        // The caption is navy where the focus is: click into the Levels panel.
        const QImage beforeClick = levels->titleBarWidget()->grab().toImage();
        QVERIFY(beforeClick.pixelColor(2, 12).red() > 100); // grey
        QTest::mouseClick(levels->widget(), Qt::LeftButton, {}, QPoint(20, 20));
        QApplication::processEvents();
        const QImage afterClick = levels->titleBarWidget()->grab().toImage();
        QVERIFY(afterClick.pixelColor(2, 12).red() < 20 && afterClick.pixelColor(2, 12).blue() > 100); // navy
        // The Phase Wheel drawn coarse, like a low-res screen.
        QVERIFY(Theme::instance()->lookFlag("pixel"));
        auto *wheel = m_win->findChild<PhaseWheelPanel *>();
        QVERIFY(!wheel->grab().isNull());
        // A menu: a raised grey window, the item under the pointer navy.
        QMenu menu;
        menu.addAction(QStringLiteral("Open..."));
        menu.addSeparator();
        menu.addAction(QStringLiteral("Save"))->setCheckable(true);
        menu.setActiveAction(menu.actions().first());
        menu.popup(QPoint(40, 40));
        QApplication::processEvents();
        const QImage m = menu.grab().toImage();
        QCOMPARE(m.pixelColor(0, m.height() / 2), Retro::kLight); // the raised edge
        QCOMPARE(m.pixelColor(m.width() / 2, menu.actionGeometry(menu.actions().first()).center().y()), Retro::kNavy);
        if (const QString dir = qEnvironmentVariable("AF2QT_TEST_SHOTS"); !dir.isEmpty())
            m.save(dir + QStringLiteral("/retro-menu.png"));
        menu.close();

        // Another theme: Fusion, the theme's own font and style sheet again.
        QVERIFY(Theme::instance()->apply(QStringLiteral("Studio Lite")));
        QApplication::processEvents();
        QTest::qWait(50);
        shot("retro-switched-back");
        QVERIFY(!Retro::on());
        QCOMPARE(Theme::instance()->styleName(), QStringLiteral("fusion"));
        QCOMPARE(QApplication::font(), before);
        QVERIFY(filter->palette().color(QPalette::Base) != QColor(Qt::white));
        QVERIFY(list->viewport()->palette().color(QPalette::Base) != Retro::kFace);
        QVERIFY(center->tabBar()->tabRect(0).height() < Retro::kTabBar);
        QCOMPARE(files->contentsMargins(), QMargins());
        QVERIFY(levels->titleBarWidget()->height() < Retro::kTabBar);
        bool capitals = false;
        for (auto *l : levels->titleBarWidget()->findChildren<QLabel *>())
            capitals |= l->font().capitalization() == QFont::AllUppercase;
        QVERIFY(capitals);
    }

    void retroChromeBacklitAnalog() {
        // Analog's transport: backlit plastic caps, the play one lit.
        QVERIFY(Theme::instance()->apply(QStringLiteral("Analog")));
        QVERIFY(Backlit::on());
        QApplication::processEvents();
        QToolButton *play = nullptr;
        for (auto *b : m_win->findChild<QFrame *>("TransportBar")->findChildren<QToolButton *>())
            if (b->property("af2BacklitKey").toByteArray() == "accent" && b->defaultAction() &&
                b->defaultAction()->isCheckable())
                play = b->defaultAction()->text() == QStringLiteral("&Play") ? b : play;
        QVERIFY(play);
        const QImage off = play->grab().toImage();
        play->defaultAction()->setChecked(true);
        QApplication::processEvents();
        const QImage lit = play->grab().toImage();
        const QPoint mid(off.width() / 2, off.height() - 6);
        QVERIFY(lit.pixelColor(mid).lightness() > off.pixelColor(mid).lightness() + 60);
        shot("retro-analog-backlit");
        play->defaultAction()->setChecked(false);
        // Other themes draw them as before.
        QVERIFY(Theme::instance()->apply(QStringLiteral("Studio Lite")));
        QVERIFY(!Backlit::on());
    }

    // --- HUD glass look (src/chrome/Hud*): backdrop, glass, frames ---
    void hudChromeGlass() {
        m_win->resize(1600, 900);
        for (const char *n : {"PhaseDock", "LevelsDock", "RangeDock", "StatisticsDock"})
            if (auto *d = m_win->findChild<QDockWidget *>(n))
                d->show();
        QApplication::processEvents();
        for (const char *name : {"Zero Point", "Solar Flare", "Synth Sunset", "Neon Abyss", "Prism",
                                 "Moonlight Aero", "Undercurrent", "Analog"}) {
            QVERIFY(Theme::instance()->apply(QString::fromUtf8(name)));
            QApplication::processEvents();
            QTest::qWait(QByteArray(name) == "Undercurrent" ? 900 : 80); // its caustics come in over ticks
            shot(qPrintable(QStringLiteral("hud-%1").arg(QString::fromUtf8(name).toLower().replace(' ', '-'))));
            // The backdrop under the panels and the frames over them.
            auto *back = m_win->findChild<QWidget *>("HudBackdrop");
            auto *over = m_win->findChild<QWidget *>("HudOverlay");
            QVERIFY(back && over);
            QVERIFY(back->isVisible() && over->isVisible());
            QCOMPARE(back->geometry(), m_win->rect());
            QVERIFY(qApp->styleSheet().contains("Hud:"));
            QVERIFY(Hud::on());
        }
        // Undercurrent's caustic light comes in over a few ticks.
        QVERIFY(Theme::instance()->apply(QStringLiteral("Undercurrent")));
        QVERIFY(Hud::look().caustics > 0);
        HudCaustics c;
        bool in = false;
        for (int i = 0; i < 100 && !in; ++i)
            in = c.advance(QSizeF(300, 200), 1.0, 0.55, Hud::look().accent, Hud::look().accentAlt, false, 4000);
        QVERIFY(in);
        QCOMPARE(c.image().size(), QSize(100, 67));
        bool lit = false;
        for (int y = 0; y < c.image().height() && !lit; ++y)
            for (int x = 0; x < c.image().width() && !lit; ++x)
                lit = qRed(c.image().pixel(x, y)) + qGreen(c.image().pixel(x, y)) + qBlue(c.image().pixel(x, y)) > 0;
        QVERIFY(lit);
        // Wind in a picture (a theme file's own: no built-in theme has it).
        {
            QVERIFY(Theme::instance()->apply(QStringLiteral("Prism")));
            QString error;
            const QString saved = Theme::instance()->saveCurrentAs("Hud Wind", &error);
            QVERIFY2(!saved.isEmpty(), qPrintable(error));
            QFile f(saved);
            QVERIFY(f.open(QIODevice::ReadOnly));
            QJsonObject o = QJsonDocument::fromJson(f.readAll()).object();
            f.close();
            QFile::remove(saved);
            o["wind"] = 1.0;
            o["name"] = "Hud Wind";
            const QString path = m_dir.filePath("hud-wind.af2theme");
            QFile w(path);
            QVERIFY(w.open(QIODevice::WriteOnly));
            w.write(QJsonDocument(o).toJson());
            w.close();
            const QString name = Theme::instance()->import(path, &error);
            QVERIFY2(!name.isEmpty(), qPrintable(error));
            QCOMPARE(Hud::look().wind, 1.0);
            QApplication::processEvents();
            QTest::qWait(120);
            shot("hud-wind");
            QFile::remove(Theme::dataDir() + "/themes/hud-wind.af2theme");
        }
        // Zero Point's look as upstream's theme has it.
        QVERIFY(Theme::instance()->apply(QStringLiteral("Zero Point")));
        QCOMPARE(Hud::look().gridStyle, QStringLiteral("perspective"));
        QVERIFY(Hud::look().brackets);
        QCOMPARE(Hud::look().chamfer, 9.0);
        {
            // The Levels panel's bracket, just outside its top-left corner,
            // in the theme's accent.
            QApplication::processEvents();
            QTest::qWait(50);
            auto *levels = m_win->findChild<QDockWidget *>("LevelsDock");
            QVERIFY(levels && levels->isVisible());
            const QImage img = m_win->grab().toImage();
            const QPoint at = levels->geometry().topLeft() + QPoint(-2, 6);
            const QColor c = img.pixelColor(at * img.devicePixelRatio());
            // (Zero Point's cyan, part covering when the panel isn't focused.)
            QVERIFY2(c.red() < 40 && c.green() > 70 && c.blue() > 80, qPrintable(c.name()));
        }
        {
            // The laser playhead: a hot core with a bloom round it.
            QImage img(60, 100, QImage::Format_ARGB32_Premultiplied);
            img.fill(Qt::black);
            QPainter p(&img);
            QVERIFY(Hud::laser(p, 30.5, 0, 100));
            p.end();
            QVERIFY(qGray(img.pixel(30, 60)) > 150);  // the core
            QVERIFY(qRed(img.pixel(34, 60)) > 10);    // the bloom (pink)
            QCOMPARE(img.pixel(2, 60), qRgb(0, 0, 0)); // nothing far off
        }
        // Neither the System look nor Grey Desktop '95 draws the HUD.
        for (const char *name : {"System", "Grey Desktop '95"}) {
            QVERIFY(Theme::instance()->apply(QString::fromUtf8(name)));
            QApplication::processEvents();
            QVERIFY(!Hud::on());
            QVERIFY(!m_win->findChild<QWidget *>("HudBackdrop")->isVisible());
            QVERIFY(!m_win->findChild<QWidget *>("HudOverlay")->isVisible());
            QVERIFY(!qApp->styleSheet().contains("Hud:"));
            QImage img(4, 4, QImage::Format_ARGB32_Premultiplied);
            QPainter p(&img);
            QVERIFY(!Hud::laser(p, 2, 0, 4));
        }
        QVERIFY(Theme::instance()->apply(QStringLiteral("Studio Lite")));
        QApplication::processEvents();
    }

    // --- Start-up chrome (src/chrome/Boot, Splash, Jingles, Pointers) ---
    // With AF2QT_BOOT_FRAMES=<dir>, the frames drawn are saved there.
    void bootChromeFrames() {
        // Not on the offscreen platform (tests), nor in a screenshot run.
        QVERIFY(!Boot::wanted(Boot::currentLook()));
        const QString dir = qEnvironmentVariable("AF2QT_BOOT_FRAMES");
        const QImage under = m_win->grab().toImage().convertToFormat(QImage::Format_ARGB32_Premultiplied);
        struct Case {
            const char *theme, *file;
            double len;
        };
        for (const Case &c : {Case{"Zero Point", "standard", Boot::kStandardLen}, Case{"Mall Pastel '95 (モール・パステル '95)", "mall-day", Splash::kLen},
                              Case{"Mall Pastel '95 Night (モール・パステル '95 ナイト)", "mall-night", Splash::kLen},
                              Case{"Undercurrent", "undercurrent", Splash::kLen}}) {
            QVERIFY2(Theme::instance()->apply(QString::fromUtf8(c.theme)), c.theme);
            const QJsonObject look = Boot::currentLook();
            QCOMPARE(Boot::length(look), c.len);
            QImage last;
            for (double t : {0.15, 0.6, 1.2, 2.0, c.len - 0.2}) {
                QImage img = under.scaled(960, 600);
                {
                    QPainter p(&img);
                    const double fade = t > c.len - 0.45 ? (c.len - t) / 0.45 : 1.0;
                    Boot::paint(p, QRectF(img.rect()), look, t, fade);
                }
                if (!dir.isEmpty())
                    img.save(QStringLiteral("%1/%2-%3.png").arg(dir, QLatin1String(c.file)).arg(int(t * 1000), 4, 10, QLatin1Char('0')));
                QVERIFY2(img != under.scaled(960, 600), c.file);
                QVERIFY2(img != last, "it moves");
                last = img;
            }
        }
        // The standard boot at 1.2 s: dark, the decoded word bright in the middle.
        QVERIFY(Theme::instance()->apply(QStringLiteral("Zero Point")));
        QImage boot(960, 600, QImage::Format_ARGB32_Premultiplied);
        boot.fill(Qt::white);
        {
            QPainter p(&boot);
            Boot::paintStandard(p, QRectF(boot.rect()), Boot::currentLook(), 1.2, 1.0);
        }
        QVERIFY(qGray(boot.pixel(20, 20)) < 20);
        int bright = 0;
        for (int x = 280; x < 680; ++x)
            for (int y = 280; y < 320; ++y)
                bright += qGray(boot.pixel(x, y)) > 150;
        QVERIFY2(bright > 200, "AUDIFORM 2 shows");
        // The mark builds up: nothing of it at reveal 0, all of it at 1.
        auto markAt = [](double reveal) {
            QImage m(128, 128, QImage::Format_ARGB32_Premultiplied);
            m.fill(Qt::transparent);
            QPainter p(&m);
            Brand::paintMark(p, QRectF(0, 0, 128, 128), Qt::cyan, Qt::magenta, 0.0, reveal);
            return m;
        };
        const QImage none = markAt(0.0), full = markAt(1.0);
        int litNone = 0, litFull = 0;
        for (int y = 0; y < 128; ++y)
            for (int x = 0; x < 128; ++x) {
                litNone += qAlpha(none.pixel(x, y)) > 0;
                litFull += qAlpha(full.pixel(x, y)) > 0;
            }
        QCOMPARE(litNone, 0);
        QVERIFY(litFull > 1000);
        QCOMPARE(markAt(1.0), Brand::mark(128, Qt::cyan, Qt::magenta).toImage().convertToFormat(QImage::Format_ARGB32_Premultiplied));
        // The overlay: over the whole window; a key skips it with a short fade.
        QPointer<Boot::Overlay> ov = new Boot::Overlay(m_win, Boot::currentLook(), nullptr);
        QCOMPARE(ov->geometry(), m_win->rect());
        m_win->resize(1100, 640);
        QApplication::processEvents();
        QCOMPARE(ov->geometry(), m_win->rect());
        ov->repaint();
        QVERIFY(ov->elapsed() > 0.0);
        QVERIFY(!ov->skipped());
        QTest::keyClick(m_win, Qt::Key_A);
        QVERIFY(ov->skipped());
        QTRY_VERIFY_WITH_TIMEOUT(ov.isNull(), 2000);
        // Left alone, it goes by itself after its length.
        ov = new Boot::Overlay(m_win, Boot::currentLook(), nullptr);
        ov->repaint();
        QTRY_VERIFY_WITH_TIMEOUT(ov.isNull(), 5000);
        // A theme file's own lettering: popped up letter by letter, or boiling.
        auto png = [](QColor c, QRect r) {
            QImage img(200, 80, QImage::Format_ARGB32);
            img.fill(Qt::transparent);
            QPainter(&img).fillRect(r, c);
            QByteArray b;
            QBuffer buf(&b);
            buf.open(QIODevice::WriteOnly);
            img.save(&buf, "PNG");
            return QString::fromLatin1("data:image/png;base64," + b.toBase64());
        };
        const QString dirT = Theme::dataDir() + "/themes";
        QDir().mkpath(dirT);
        for (const char *kind : {"pop", "scribble"}) {
            QFile f(dirT + "/pop-test.af2theme");
            QVERIFY(f.open(QIODevice::WriteOnly));
            f.write(QJsonDocument(QJsonObject{{"name", "Pop Test"},
                                              {"splash", QStringLiteral("%1:ltr").arg(QLatin1String(kind))},
                                              {"picture", "back.png"},
                                              {"assets", QJsonObject{{"ltr-1.png", png(Qt::red, QRect(10, 10, 80, 60))},
                                                                     {"ltr-2.png", png(Qt::green, QRect(110, 10, 80, 60))},
                                                                     {"back.png", png(Qt::blue, QRect(0, 0, 200, 80))}}}})
                        .toJson());
            f.close();
            QVERIFY(Theme::instance()->apply(QStringLiteral("Pop Test")));
            const QJsonObject look = Boot::currentLook();
            QCOMPARE(Boot::length(look), Splash::kLen);
            QImage img(960, 600, QImage::Format_ARGB32_Premultiplied);
            img.fill(Qt::black);
            {
                QPainter p(&img);
                Boot::paint(p, QRectF(img.rect()), look, 1.4, 1.0);
            }
            if (!dir.isEmpty())
                img.save(QStringLiteral("%1/%2.png").arg(dir, QLatin1String(kind)));
            // Both letters stand in the word, over the theme's own picture.
            QVERIFY2(img.pixelColor(340, 300).red() > 200, kind);
            QVERIFY2(img.pixelColor(620, 300).green() > 200, kind);
            QVERIFY2(img.pixelColor(20, 20).blue() > 100, kind);
            QVERIFY(Theme::instance()->apply(QStringLiteral("System")));
        }
        QFile::remove(dirT + "/pop-test.af2theme");
        QVERIFY(Theme::instance()->apply(QStringLiteral("System")));
        QCOMPARE(Boot::currentLook().value("jingle").toString(), QStringLiteral("system"));
    }

    void bootChromeJingles() {
        // Every built-in jingle decodes through the bridge: 1 to 4 seconds.
        for (const char *n : {"zero-point", "solar-flare", "neon-abyss", "synth-sunset", "studio-lite", "analog",
                              "moonlight-aero", "prism", "grey-desktop-95", "phosphor", "mall-day", "mall-night",
                              "undercurrent", "system"}) {
            const quint64 f = Jingles::frames(QString::fromLatin1(n), {});
            QVERIFY2(f >= 48000 && f <= 4 * 48000, n);
        }
        QCOMPARE(Jingles::frames(QStringLiteral("no-such"), {}), quint64(0));
        QCOMPARE(Jingles::frames(QStringLiteral("../x.flac"), {}), quint64(0));
        // A theme file's own jingle, carried in its "assets".
        {
            QFile src(QStringLiteral(":/af2/jingles/prism.flac"));
            QVERIFY(src.open(QIODevice::ReadOnly));
            const QString dirT = Theme::dataDir() + "/themes";
            QDir().mkpath(dirT);
            QFile f(dirT + "/jingle-test.af2theme");
            QVERIFY(f.open(QIODevice::WriteOnly));
            f.write(QJsonDocument(QJsonObject{{"name", "Jingle Test"},
                                              {"jingle", "own.flac"},
                                              {"assets", QJsonObject{{"own.flac", QString::fromLatin1("data:audio/flac;base64," +
                                                                                                     src.readAll().toBase64())}}}})
                        .toJson());
            f.close();
            QVERIFY(Theme::instance()->apply(QStringLiteral("Jingle Test")));
            QCOMPARE(Jingles::currentName(), QStringLiteral("own.flac"));
            QCOMPARE(Jingles::frames(Jingles::currentName(), Theme::instance()->current()),
                     Jingles::frames(QStringLiteral("prism"), {}));
            QFile::remove(dirT + "/jingle-test.af2theme");
        }
        QVERIFY(Theme::instance()->apply(QStringLiteral("Mall Pastel '95 Night (モール・パステル '95 ナイト)")));
        QCOMPARE(Jingles::currentName(), QStringLiteral("mall-night"));
        QVERIFY(Theme::instance()->apply(QStringLiteral("System")));
        QCOMPARE(Jingles::currentName(), QStringLiteral("system"));
        // When it plays: splashes and jingles on, the theme has one, not a screenshot run.
        QVERIFY(Jingles::shouldPlay(true, true, "zero-point", false));
        QVERIFY(!Jingles::shouldPlay(false, true, "zero-point", false));
        QVERIFY(!Jingles::shouldPlay(true, false, "zero-point", false));
        QVERIFY(!Jingles::shouldPlay(true, true, "zero-point", true));
        QVERIFY(!Jingles::shouldPlay(true, true, "", false));
        QVERIFY(Jingles::splashesOn() && Jingles::jingleOn());
        QCOMPARE(Jingles::jingleDb(), Jingles::kDefaultDb);
        QSettings().setValue("prefs/jingle", false);
        QVERIFY(!Jingles::playStartup(s()->editor())); // muted: never sent
        QSettings().remove("prefs/jingle");
        // The preferences: splash screens, the jingle and its level.
        PreferencesDialog dlg(s(), m_win);
        auto *splashes = dlg.findChild<QCheckBox *>("Pref_splashes");
        auto *jingle = dlg.findChild<QCheckBox *>("Pref_jingle");
        auto *db = dlg.findChild<QDoubleSpinBox *>("PrefJingleDb");
        QVERIFY(splashes && jingle && db);
        QVERIFY(splashes->isChecked() && jingle->isChecked());
        QCOMPARE(db->value(), Jingles::kDefaultDb);
        splashes->setChecked(false);
        db->setValue(-30.0);
        QVERIFY(dlg.apply());
        QVERIFY(!Jingles::splashesOn());
        QCOMPARE(Jingles::jingleDb(), -30.0);
        // A skipped splash fades a jingle that is not playing: harmless.
        Jingles::fade(s()->editor());
    }

    void bootChromePointers() {
        Pointers::install();
        auto *toggle = m_win->findChild<QAction *>("ThemePointers"); // View > Theme Pointers
        QVERIFY(toggle);
        toggle->setChecked(true);
        QVERIFY(Pointers::enabled());
        using K = Pointers::Kind;
        QCOMPARE(*Pointers::kindFor(Qt::ArrowCursor), K::Arrow);
        QCOMPARE(*Pointers::kindFor(Qt::IBeamCursor), K::Text);
        QCOMPARE(*Pointers::kindFor(Qt::SplitHCursor), K::Ew);
        QCOMPARE(*Pointers::kindFor(Qt::SizeVerCursor), K::Ns);
        QCOMPARE(*Pointers::kindFor(Qt::SizeFDiagCursor), K::Nwse);
        QCOMPARE(*Pointers::kindFor(Qt::SizeBDiagCursor), K::Nesw);
        QCOMPARE(*Pointers::kindFor(Qt::OpenHandCursor), K::Grab);
        QCOMPARE(*Pointers::kindFor(Qt::ClosedHandCursor), K::Grabbing);
        QCOMPARE(*Pointers::kindFor(Qt::SizeAllCursor), K::Move);
        QCOMPARE(*Pointers::kindFor(Qt::WaitCursor), K::Busy);
        QCOMPARE(*Pointers::kindFor(Qt::PointingHandCursor), K::Arrow);
        QVERIFY(!Pointers::kindFor(Qt::BlankCursor));
        QCOMPARE(Pointers::hotspot("phosphor", K::Ew), QPoint(11, 5));
        QCOMPARE(Pointers::hotspot("glass", K::Busy), QPoint(3, 2)); // no busy: the arrow
        QVERIFY(Pointers::has("mall", K::Busy) && !Pointers::has("glass", K::Busy));
        QVERIFY(Pointers::has("glass", K::TrimLeft) && Pointers::has("phosphor", K::TrimRight));

        QWidget *w = new QWidget(m_win);
        w->setCursor(Qt::SizeHorCursor);
        QCOMPARE(Pointers::activeSet(), QString()); // System: the standard shapes
        QCOMPARE(w->cursor().shape(), Qt::SizeHorCursor);
        QCOMPARE(m_win->cursor().shape(), Qt::ArrowCursor); // the standard arrow again
        // Moonlight Aero brings the glass pointers: themed app-wide.
        QVERIFY(Theme::instance()->apply(QStringLiteral("Moonlight Aero")));
        QCOMPARE(Pointers::activeSet(), QStringLiteral("glass"));
        QCOMPARE(w->cursor().shape(), Qt::BitmapCursor);
        const qreal dpr = qApp->devicePixelRatio();
        QCOMPARE(w->cursor().hotSpot(), QPoint(10, 10));
        const QImage want = QImage(":/af2/pointers/glass-ew@2x.png");
        QCOMPARE(w->cursor().pixmap().size(), QSize(qRound(want.width() / 2.0 * dpr), qRound(want.height() / 2.0 * dpr)));
        QCOMPARE(m_win->cursor().shape(), Qt::BitmapCursor); // the theme's arrow on the window
        QCOMPARE(m_win->cursor().hotSpot(), QPoint(3, 2));
        // Asked for later, too (a text field's I-beam).
        auto *edit = new QLineEdit(m_win);
        QCOMPARE(edit->cursor().shape(), Qt::BitmapCursor);
        // Mall Pastel's: a busy pointer of its own.
        QVERIFY(Theme::instance()->apply(QStringLiteral("Mall Pastel '95 (モール・パステル '95)")));
        QCOMPARE(Pointers::activeSet(), QStringLiteral("mall"));
        QCOMPARE(w->cursor().hotSpot(), QPoint(8, 8));
        QCOMPARE(Pointers::cursor(Qt::WaitCursor).shape(), Qt::BitmapCursor);
        // View > Theme Pointers off: the standard shapes again; on: themed.
        QVERIFY(toggle->isChecked());
        toggle->setChecked(false);
        QCOMPARE(w->cursor().shape(), Qt::SizeHorCursor);
        QCOMPARE(edit->cursor().shape(), Qt::IBeamCursor);
        QCOMPARE(m_win->cursor().shape(), Qt::ArrowCursor); // the standard arrow again
        toggle->setChecked(true);
        QCOMPARE(w->cursor().shape(), Qt::BitmapCursor);
        // A cursor of a widget's own is left alone; unsetting forgets it.
        QWidget *own = new QWidget(m_win);
        own->setCursor(QCursor(QPixmap(8, 8), 1, 1));
        QCOMPARE(own->cursor().pixmap().size(), QSize(8, 8));
        w->unsetCursor();
        QVERIFY(!w->testAttribute(Qt::WA_SetCursor));
        w->setCursor(Qt::SizeVerCursor);
        // Phosphor's pixel pointers.
        QVERIFY(Theme::instance()->apply(QStringLiteral("Phosphor")));
        QCOMPARE(Pointers::activeSet(), QStringLiteral("phosphor"));
        QCOMPARE(w->cursor().hotSpot(), QPoint(5, 11));
        // A theme without pointers puts every standard shape back.
        QVERIFY(Theme::instance()->apply(QStringLiteral("Studio Lite")));
        QCOMPARE(Pointers::activeSet(), QString());
        QCOMPARE(w->cursor().shape(), Qt::SizeVerCursor);
        QCOMPARE(edit->cursor().shape(), Qt::IBeamCursor);
        QCOMPARE(m_win->cursor().shape(), Qt::ArrowCursor); // the standard arrow again
        QCOMPARE(Pointers::cursor(Qt::WaitCursor).shape(), Qt::WaitCursor);
        QCOMPARE(own->cursor().pixmap().size(), QSize(8, 8));
    }
    // --- Skin (src/chrome/Skin, MallLife, LiveTheme): columns, bands, bars,
    // bevels, the title and status line, neon life, live themes ---
    void skinChromeConfettiAndFountain() {
        // Upstream's mall_life confetti: pastel shapes in the track colours,
        // moving with time; the fountain's light on the glazed tiles.
        QImage a(400, 300, QImage::Format_ARGB32_Premultiplied), b = a;
        a.fill(Qt::transparent);
        b.fill(Qt::transparent);
        const QList<QColor> cols{QColor(250, 160, 200), QColor(150, 220, 240)};
        {
            QPainter p(&a);
            MallLife::confetti(p, QRectF(0, 0, 400, 300), cols, false, 1.0, 0.6);
        }
        {
            QPainter p(&b);
            MallLife::confetti(p, QRectF(0, 0, 400, 300), cols, false, 3.0, 0.6);
        }
        int lit = 0;
        for (int y = 0; y < 300; y += 2)
            for (int x = 0; x < 400; x += 2)
                lit += qAlpha(a.pixel(x, y)) > 0;
        QVERIFY2(lit > 100, "shapes drawn");
        QVERIFY2(a != b, "they drift");
        QImage none(400, 300, QImage::Format_ARGB32_Premultiplied);
        none.fill(Qt::transparent);
        {
            QPainter p(&none);
            MallLife::confetti(p, QRectF(0, 0, 400, 300), cols, false, 1.0, 0.0);
        }
        QCOMPARE(none.pixel(200, 150), qRgba(0, 0, 0, 0));
        QImage tiles(320, 20, QImage::Format_RGB32);
        tiles.fill(Qt::black);
        {
            QPainter p(&tiles);
            MallLife::fountain(p, QRectF(0, 0, 320, 20), 2.0, 0.6);
        }
        int bright = 0;
        for (int x = 0; x < 320; ++x)
            for (int y = 0; y < 20; ++y)
                bright = std::max(bright, qBlue(tiles.pixel(x, y)));
        QVERIFY2(bright > 60, "the fountain's light plays on the tiles");
        QVERIFY(MallLife::fountainLight(10, 5, 0.5) >= 0.0f && MallLife::fountainLight(10, 5, 0.5) <= 1.0f);
        // The Mall themes scatter it over the Multitrack's lane art.
        const QString before = Theme::instance()->current();
        QVERIFY(Theme::instance()->apply(QStringLiteral("Mall Pastel '95 (モール・パステル '95)")));
        QVERIFY(Skin::confettiOn());
        m_win->resize(1600, 900);
        multitrackWithClip();
        shot("skin-mall-multitrack");
        QVERIFY(Theme::instance()->apply(before));
        QVERIFY(!Skin::confettiOn() || Theme::instance()->lookNumber("confetti") > 0);
    }

    void skinChromeMallPastel() {
        const QString day = QString::fromUtf8("Mall Pastel '95 (モール・パステル '95)");
        const QString night = QString::fromUtf8("Mall Pastel '95 Night (モール・パステル '95 ナイト)");
        QSettings().setValue("theme/mallPhase", "day");
        QVERIFY(Theme::instance()->apply(day));
        m_win->resize(1600, 900);
        s()->setSelection(1.9, 2.4);
        QTest::qWait(400);
        // Marble columns down both edges, the full height.
        auto *left = m_win->findChild<QWidget *>("SkinColumnLeft");
        auto *right = m_win->findChild<QWidget *>("SkinColumnRight");
        QVERIFY(left && right && left->isVisible() && right->isVisible());
        // Under the drawn title bar's strip, when it is on.
        const int strip = m_win->property("af2TitleStrip").toInt();
        QCOMPARE(left->geometry(), QRect(0, strip, 26, m_win->height() - strip));
        QCOMPARE(right->geometry().right(), m_win->width() - 1);
        // Realistic: a ceramic strip 20 high over the menu bar.
        QCOMPARE(m_win->contentsMargins(), QMargins(26, 20 + strip, 26, 0));
        auto *checker = m_win->findChild<QWidget *>("SkinChecker");
        QVERIFY(checker && checker->isVisible());
        QCOMPARE(checker->geometry(), QRect(26, strip, m_win->width() - 52, 20));
        const QRect mb = m_win->menuBar()->geometry();
        QCOMPARE(mb.top(), 20 + strip);
        QCOMPARE(mb.left(), 26);
        // The neon sign's room at the start of the menu bar, the sign over it.
        auto *room = m_win->findChild<QWidget *>("SkinTitleRoom");
        auto *sign = m_win->findChild<QWidget *>("SkinTitle");
        QVERIFY(room && sign && room->isVisible() && sign->isVisible());
        QCOMPARE(room->size(), QSize(130, 41));
        QVERIFY(mb.height() >= 41);
        QVERIFY(sign->geometry().contains(QRect(room->mapTo(m_win, QPoint(0, 0)), room->size()).center()));
        // The Greek key band under the menu bar, over the tools.
        auto *band = m_win->findChild<QToolBar *>("SkinBand");
        QVERIFY(band && band->isVisible());
        QCOMPARE(band->height(), 14);
        QCOMPARE(band->geometry().top(), mb.bottom() + 1);
        auto *tools = m_win->findChild<QToolBar *>("ToolsToolBar");
        QVERIFY(tools->geometry().top() >= band->geometry().bottom());
        // The theme's line in the status bar.
        auto *line = m_win->findChild<QWidget *>("SkinStatusLine");
        QVERIFY(line && line->isVisible() && line->width() > 100);
        // Bevelled keys, the sunken clock, the active tab's colour.
        QVERIFY(qApp->styleSheet().contains("QLabel#Clock { background: #3b2a5c"));
        QVERIFY(qApp->styleSheet().contains("QTabBar::tab:selected { color: #8a2f74"));
        // The pictures paint: a column's marble, the checker's glaze.
        const QImage img = m_win->grab().toImage();
        const QColor bg = Theme::instance()->lookColor("background");
        QVERIFY(img.pixelColor(13 * img.width() / m_win->width(), img.height() / 2) != bg);
        shot("skin-mall-day");

        // Held at the Night phase (View > Theme > Phase): the night's look
        // and pictures, under the day theme's name.
        auto *menu = m_win->findChild<QMenu *>("ThemeMenu");
        Q_EMIT menu->aboutToShow();
        auto *nightPhase = m_win->findChild<QAction *>("ThemePhase:night");
        QVERIFY(nightPhase);
        nightPhase->trigger();
        QCOMPARE(Theme::instance()->current(), day);
        QCOMPARE(Theme::instance()->lookColor("meander_bg"), QColor(29, 21, 56));
        QCOMPARE(Theme::instance()->lookString("live"), night);
        QVERIFY(Theme::instance()->lookNumber("live_mix") > 0.99);
        QTest::qWait(400); // the spectrum redrawn in the night's colours
        shot("skin-mall-night");
        // Picking the Night theme by name is the Night phase too.
        QSettings().setValue("theme/mallPhase", "day");
        QVERIFY(Theme::instance()->apply(night));
        QCOMPARE(Theme::instance()->current(), day);
        QCOMPARE(QSettings().value("theme/mallPhase").toString(), QStringLiteral("night"));
        QSettings().setValue("theme/mallPhase", "day");

        // A theme without a skin takes it all away again.
        QVERIFY(Theme::instance()->apply("Analog"));
        QApplication::processEvents();
        QCOMPARE(m_win->contentsMargins(), QMargins(0, m_win->property("af2TitleStrip").toInt(), 0, 0)); // only the title strip
        QVERIFY(!left->isVisible() && !checker->isVisible() && !band->isVisible());
        QVERIFY(!sign->isVisible() && !line->isVisible());
        QVERIFY(!qApp->styleSheet().contains("QLabel#Clock { background"));
        QSettings().remove("theme/mallPhase");
    }

    void skinChromeLiveFollowsTheSun() {
        const QString live = QString::fromUtf8("Mall Pastel '95 Live (モール・パステル '95 ライブ)");
        qputenv("AF2_LIVE_ELEVATION", "40");
        QVERIFY(Theme::instance()->apply(live));
        QCOMPARE(Theme::instance()->lookColor("panel"), QColor(255, 255, 255));
        QVERIFY(Theme::instance()->lookNumber("live_mix") < 0.01);
        // After dark: the night's colours and pictures.
        qputenv("AF2_LIVE_ELEVATION", "-30");
        QVERIFY(Theme::instance()->apply(live));
        QCOMPARE(Theme::instance()->current(), live);
        QCOMPARE(Theme::instance()->lookColor("meander_bg"), QColor(29, 21, 56));
        QVERIFY(Theme::instance()->lookNumber("live_mix") > 0.99);
        QCOMPARE(Skin::layers("mall-day", true).first().first, QStringLiteral("mall-night"));
        // At dusk, between: both pictures, the night's over the day's.
        qputenv("AF2_LIVE_ELEVATION", "-2.5");
        QVERIFY(Theme::instance()->apply(live));
        const double m = Theme::instance()->lookNumber("live_mix");
        QVERIFY(m > 0.2 && m < 0.8);
        const auto l = Skin::layers("mall-day-neon", false);
        QCOMPARE(l.size(), 2);
        QCOMPARE(l[1].first, QStringLiteral("mall-night-neon"));
        QVERIFY(std::abs(l[0].second + l[1].second - 1.0) < 1e-6);
        QApplication::processEvents();
        shot("skin-mall-dusk");
        qunsetenv("AF2_LIVE_ELEVATION");
        QVERIFY(Theme::instance()->apply("Analog"));
        QCOMPARE(Skin::layers("mall-day", true).size(), 1);
    }

    void skinChromeInvertedSelectionAndNeonLife() {
        // Grey Desktop '95 shows the selection inverted, mid-90s style.
        QVERIFY(Theme::instance()->apply(QStringLiteral("Grey Desktop '95")));
        QVERIFY(Skin::invertSelection());
        s()->setSelection(1.0, 2.0);
        QApplication::processEvents();
        const QImage img = wave()->grab().toImage();
        const qreal dpr = img.devicePixelRatio();
        const int y = static_cast<int>(4 * dpr);
        const QColor out = img.pixelColor(static_cast<int>(xAt(0.5) * dpr), y);
        const QColor in = img.pixelColor(static_cast<int>(xAt(1.5) * dpr), y);
        QCOMPARE(in.red(), 255 - out.red());
        QCOMPARE(in.green(), 255 - out.green());
        QVERIFY(Theme::instance()->apply("Analog"));
        QVERIFY(!Skin::invertSelection());
        // The neon sign: a still one stays lit; a live one stutters now and
        // then, and its letters dim in the picture.
        for (float v : MallLife::letterLevels(123.0, 0.0f))
            QCOMPARE(v, 1.0f);
        int dark = 0;
        for (int i = 0; i < 20000; ++i) {
            const auto lv = MallLife::letterLevels(i * 0.05, 1.0f);
            dark += std::any_of(lv.begin(), lv.end(), [](float x) { return x < 0.5f; });
        }
        QVERIFY2(dark > 200 && dark < 8000, qPrintable(QString::number(dark)));
        MallLife::Sign sign;
        QVERIFY(sign.load("mall-night-neon"));
        std::array<float, 8> lv;
        lv.fill(1.0f);
        const QImage lit = sign.image(lv);
        lv[1] = 0.05f; // the A goes out
        const QImage unlit = sign.image(lv);
        QCOMPARE(lit.size(), unlit.size());
        QVERIFY(lit != unlit);
        const float hum = MallLife::hum(10.0, 1.0f);
        QVERIFY(hum > 0.8f && hum <= 1.0f);
    }

    // --- shell-guide: Getting Started (src/dialogs/GuideDialog, GuideScenes)
    void guideTourPagesAndThemePick() {
        QSettings().remove("guide/seen");
        QVERIFY(GuideDialog::tourDue());
        GuideDialog::startTour(m_win);
        QPointer<GuideDialog> g = GuideDialog::current();
        QVERIFY(g && g->isVisible() && g->isTour());
        QCOMPARE(g->windowTitle(), QStringLiteral("Getting Started"));
        if (const QString dir = qEnvironmentVariable("AF2QT_TEST_SHOTS"); !dir.isEmpty())
            g->grab().save(dir + "/guide-tour.png");
        QVERIFY(g->pageCount() > 2);
        // Page one offers the themes (none of the secret ones).
        auto *combo = g->findChild<QComboBox *>("GuideTheme");
        QVERIFY(combo && combo->isVisible());
        QVERIFY(g->findChild<QLabel *>("GuidePickLabel"));
        QStringList listed;
        for (int i = 0; i < combo->count(); ++i)
            if (!combo->itemData(i).toString().isEmpty())
                listed << combo->itemData(i).toString();
        QVERIFY(listed.contains("Analog"));
        // Choosing a theme shows it at once.
        const int at = combo->findData("Analog");
        QVERIFY(at >= 0);
        combo->setCurrentIndex(at);
        Q_EMIT combo->activated(at);
        QCOMPARE(Theme::instance()->current(), QStringLiteral("Analog"));
        // Next: page two has no picker; Back returns; Done on the last page.
        QTest::mouseClick(g->findChild<QPushButton *>("GuideNext"), Qt::LeftButton);
        QApplication::processEvents();
        QCOMPARE(g->page(), 1);
        QVERIFY(!g->findChild<QComboBox *>("GuideTheme"));
        QTest::mouseClick(g->findChild<QPushButton *>("GuideBack"), Qt::LeftButton);
        QApplication::processEvents();
        QCOMPARE(g->page(), 0);
        QVERIFY(g->findChild<QComboBox *>("GuideTheme"));
        g->setPage(g->pageCount() - 1);
        auto *next = g->findChild<QPushButton *>("GuideNext");
        QCOMPARE(next->text(), QStringLiteral("Done"));
        QVERIFY(GuideDialog::tourDue());
        QTest::mouseClick(next, Qt::LeftButton);
        QApplication::processEvents();
        QVERIFY(!GuideDialog::tourDue());
        QVERIFY(!g || !g->isVisible());
        // Skipping (closing the window) also ends it, with a word on where it is.
        QSettings().remove("guide/seen");
        GuideDialog::startTour(m_win);
        QTRY_VERIFY(GuideDialog::current());
        GuideDialog::current()->close();
        QApplication::processEvents();
        QVERIFY(!GuideDialog::tourDue());
        QVERIFY(m_win->statusBar()->currentMessage().contains("Getting Started"));
        QVERIFY(Theme::instance()->apply("System"));
    }

    void guideTopicsList() {
        GuideDialog::showGuide(m_win);
        QPointer<GuideDialog> g = GuideDialog::current();
        QVERIFY(g && !g->isTour());
        QCOMPARE(g->windowTitle(), QStringLiteral("Getting Started: Guide"));
        auto *list = g->findChild<QListWidget *>("GuideTopics");
        QVERIFY(list);
        int sections = 0, topics = 0;
        for (const af2::GuideSection &sec : af2::guide_sections()) {
            ++sections;
            topics += static_cast<int>(sec.topics.size());
        }
        QVERIFY(sections >= 5);
        QCOMPARE(list->count(), sections + topics);
        auto title = [&] { return g->findChild<QLabel *>("GuideTitle")->text(); };
        const QString first = title();
        QCOMPARE(first, QStringLiteral("Welcome to AudiForm 2"));
        // A topic picked shows its words and picture.
        QListWidgetItem *pick = nullptr;
        for (int i = 0; i < list->count(); ++i)
            if (list->item(i)->text() == QLatin1String("The Piano Roll"))
                pick = list->item(i);
        QVERIFY(pick);
        list->setCurrentItem(pick);
        QApplication::processEvents();
        QCOMPARE(title(), QStringLiteral("The Piano Roll"));
        QVERIFY(g->findChildren<QLabel *>("GuideStep").size() >= 3);
        if (const QString dir = qEnvironmentVariable("AF2QT_TEST_SHOTS"); !dir.isEmpty())
            g->grab().save(dir + "/guide-topics.png");
        // The box brings the tour back at start-up.
        auto *box = g->findChild<QCheckBox *>("GuideAtStart");
        QSettings().setValue("guide/seen", true);
        box->setChecked(true);
        QVERIFY(GuideDialog::tourDue());
        box->setChecked(false);
        QVERIFY(!GuideDialog::tourDue());
        // Take the Tour turns the same window into the tour.
        QTest::mouseClick(g->findChild<QPushButton *>("GuideTourButton"), Qt::LeftButton);
        QTRY_VERIFY(g->isTour());
        QCOMPARE(g->page(), 0);
        g->close();
        QApplication::processEvents();
    }

    void guideScenesPaint() {
        QImage img(580, 200, QImage::Format_ARGB32_Premultiplied);
        for (const char *theme : {"System", "Analog"}) {
            QVERIFY(Theme::instance()->apply(theme));
            const GuideScenes::Colors th = GuideScenes::Colors::current();
            for (const QString &name : GuideScenes::names())
                for (double t : {0.0, 0.7, 2.9, 100.3}) {
                    img.fill(Qt::transparent);
                    QPainter p(&img);
                    GuideScenes::draw(p, QRectF(0, 0, 580, 200), name, th, t);
                    p.end();
                    // Something is drawn besides the background.
                    QSet<QRgb> colours;
                    for (int y = 20; y < 180; y += 4)
                        for (int x = 20; x < 560; x += 4)
                            colours.insert(img.pixel(x, y));
                    QVERIFY2(colours.size() > 2, qPrintable(name));
                }
        }
        // Every tour page names a picture there is.
        for (const af2::GuideTopic &t : af2::guide_tour())
            QVERIFY(GuideScenes::names().contains(QString::fromUtf8(t.scene.data(), t.scene.size())));
        QVERIFY(Theme::instance()->apply("System"));
    }
    // --- end shell-guide

    // --- fx: effects, racks, plug-ins and AI separation, 2.3.0 -> 2.5.2
    void fxEffectsMenuSearchesEffectsAndPlugins() {
        // The Effects menu's search box lists what matches in place of the
        // categories (upstream's fx_menu::effect_list).
        auto *search = m_win->findChild<QLineEdit *>("FxSearch");
        QVERIFY(search);
        QVERIFY(m_win->findChild<QAction *>("Effect:af.reverb"));
        QVERIFY(m_win->findChild<QMenu *>("FxNative"));
        search->setText("reverb");
        QAction *hit = m_win->findChild<QAction *>("FxHit:af.reverb");
        QVERIFY(hit);
        QVERIFY(hit->isEnabled());
        QVERIFY(!qobject_cast<QWidget *>(m_win->findChild<QAction *>("Effect:af.reverb")->parent())->isHidden() ||
                !m_win->findChild<QMenu *>("FxPlugins")->menuAction()->isVisible());
        search->setText("zzzz no such effect");
        QVERIFY(!m_win->findChild<QAction *>("FxHit:af.reverb"));
        search->clear();
        QVERIFY(m_win->findChild<QMenu *>("FxPlugins")->menuAction()->isVisible());
        // The rack's list: what can't run live is there, greyed out.
        multitrackWithClip();
        auto *rack = m_win->findChild<RackPanel *>();
        auto *rackSearch = rack->findChild<QLineEdit *>("RackFxSearch");
        QVERIFY(rackSearch);
        rackSearch->setText("normalize");
        QAction *offline = rack->findChild<QAction *>("FxHit:normalize");
        QVERIFY(offline);
        QVERIFY(!offline->isEnabled());
        QVERIFY(rack->findChild<QAction *>("RackEffect:af.reverb")->isEnabled());
        // Native (Rust) plug-ins have their menu, with the folder's buttons.
        auto *native = rack->findChild<QMenu *>("RackNative");
        QVERIFY(native);
        Q_EMIT native->aboutToShow();
        QVERIFY(native->actions().size() >= 2);
    }

    void fxPluginDevicePanelSaysWhatIsMissing() {
        multitrackWithClip();
        const quint64 t = pr()->tracks()[0].id;
        // A native plug-in that is not in the folder: kept, and its window
        // says so (with the folder's button).
        const int slot = s()->editor().rack_add(0, t, "native:com.example.gone");
        QVERIFY(slot >= 0);
        const af2::PluginFace f = s()->editor().rack_plugin_face(0, t, static_cast<uint32_t>(slot));
        QCOMPARE(int(f.run), 3);
        QVERIFY(f.native);
        PluginControlsDialog dlg(s(), pr(), 0, t, slot, "Gone", m_win);
        QCOMPARE(dlg.controlCount(), 0);
        QVERIFY(dlg.findChild<PluginFace *>());
        // A native library given for the run (AF2QT_NATIVE_PLUGIN, say the
        // Drive example built from upstream/plugins/drive): its device panel.
        const QString lib = qEnvironmentVariable("AF2QT_NATIVE_PLUGIN");
        if (lib.isEmpty())
            return;
        const QString data = m_dir.filePath("native-data");
        QDir().mkpath(data + "/plugins");
        QFile::copy(lib, data + "/plugins/" + QFileInfo(lib).fileName());
        const QByteArray d = data.toUtf8();
        af2::native_init(rust::Str(d.constData(), static_cast<size_t>(d.size())));
        QString id;
        for (const af2::PluginEntry &p : af2::plugin_list())
            if (QString::fromUtf8(p.format.data(), p.format.size()) == "Native")
                id = QString::fromUtf8(p.id.data(), p.id.size());
        QVERIFY(!id.isEmpty());
        auto *rack = m_win->findChild<RackPanel *>();
        rack->setTarget(0);
        const int at = rack->addEffect(id, false);
        QVERIFY(at >= 0);
        PluginControlsDialog panel(s(), pr(), 0, t, at, "Native", m_win);
        QVERIFY(panel.controlCount() > 0);
        QVERIFY(panel.findChild<QComboBox *>("NativePresets"));
        auto *knob = panel.findChild<QAbstractSlider *>("PluginKnob");
        QVERIFY(knob);
        knob->setValue(knob->maximum() / 4);
        const af2::PluginFace after = s()->editor().rack_plugin_face(0, t, static_cast<uint32_t>(at));
        bool moved = false;
        for (const af2::PluginParam &p : after.params)
            moved |= std::abs(p.value - 0.25) < 0.01;
        QVERIFY(moved);
        if (const QString dir = qEnvironmentVariable("AF2QT_TEST_SHOTS"); !dir.isEmpty()) {
            panel.show();
            QApplication::processEvents();
            panel.grab().save(dir + "/fx-native-device-panel.png");
        }
    }

    void fxStemsPanelHasEnhanceModelsAndTheirSettings() {
        m_win->findChild<QAction *>("Effect:af2:stems")->trigger();
        auto *panel = m_win->findChild<StemsPanel *>();
        QVERIFY(panel);
        auto *tabs = panel->findChild<QTabWidget *>();
        QVERIFY(tabs);
        auto *enhance = panel->findChild<QTreeWidget *>("StemModelsEnhance");
        QVERIFY(enhance);
        tabs->setCurrentWidget(enhance);
        // Pick an Enhance model with an input cutoff (a super-resolution one).
        QTreeWidgetItem *sr = nullptr;
        for (const af2::SepModel &m : s()->editor().sep_models())
            if (m.native && m.cutoff_max > m.cutoff_min)
                for (int i = 0; i < enhance->topLevelItemCount() && !sr; ++i)
                    if (enhance->topLevelItem(i)->data(0, Qt::UserRole).toString() ==
                        QString::fromUtf8(m.id.data(), m.id.size()))
                        sr = enhance->topLevelItem(i);
        if (!sr)
            QSKIP("upstream's catalogue has no super-resolution model");
        enhance->setCurrentItem(sr);
        auto *run = panel->findChild<QPushButton *>("StemsSeparate");
        QCOMPARE(run->text(), QStringLiteral("Enhance"));
        QVERIFY(panel->findChild<QLabel *>("StemsRunNote")->text().startsWith("Inside AudiForm 2"));
        // The input cutoff shows, measured on the file in front.
        QVERIFY(!panel->findChild<QWidget *>("StemsCutoff")->isHidden());
        QVERIFY(panel->findChild<QLabel *>("StemsCutoffMeasured")->text().contains("kHz"));
        // A separation model: Separate, and no cutoff.
        auto *vocals = panel->findChild<QTreeWidget *>("StemModelsVocals");
        tabs->setCurrentWidget(vocals);
        QCOMPARE(run->text(), QStringLiteral("Separate"));
        QVERIFY(panel->findChild<QWidget *>("StemsCutoff")->isHidden());
        if (const QString dir = qEnvironmentVariable("AF2QT_TEST_SHOTS"); !dir.isEmpty()) {
            tabs->setCurrentWidget(enhance);
            panel->findChild<QToolButton *>("StemsSettingsHead")->setChecked(true);
            QApplication::processEvents();
            panel->grab().save(dir + "/fx-stems-enhance.png");
        }
    }
    // --- end fx

    // --- multi: the Multitrack, 2.3.0 -> 2.5.2 (box, resets, layers, snapping, keys)
    void multitrackBoxResetsAndLayers() {
        multitrackWithClip();
        QVERIFY(pr()->addFileClip(0, 1, 5.0));
        QApplication::processEvents();
        lanes()->setTool(MultitrackView::Move);
        // The Move tool's box in empty space selects every clip it touches.
        pr()->selectClip(-1);
        drag(lanes(), at(0.3, 2, 0.5), at(6.0, 0, 0.2));
        QCOMPARE(pr()->selectedClips().size(), 2);
        QVERIFY(!pr()->hasSelection());
        // A double-click on the gain handle puts it back to 0 dB, one step.
        MtClip c = pr()->clips()[0];
        QRectF r = lanes()->clipRect(c);
        const QPoint g(static_cast<int>(r.center().x()), static_cast<int>(r.top() + 15 + 3));
        drag(lanes(), g, g - QPoint(0, 30));
        QVERIFY(pr()->clips()[0].gainDb > 2.0);
        QTest::mouseDClick(lanes(), Qt::LeftButton, {}, g);
        QVERIFY(QTest::qWaitFor([&] { return std::abs(pr()->clips()[0].gainDb) < 1e-6; }, 500));
        QCOMPARE(s()->undoLabel(), QStringLiteral("Clip gain"));
        // Two clips overlapping on one track make layers: the menu and the
        // header's Layers key unfold them into bands.
        const quint64 tid = pr()->tracks()[0].id;
        QVERIFY(pr()->addFileClip(0, 0, 2.0));
        QApplication::processEvents();
        QCOMPARE(pr()->layerCount(tid), 2);
        TrackHeader *h = m_win->multitrack()->headers()->header(0);
        QVERIFY(QTest::qWaitFor([&] { return !h->layersButton()->isHidden(); }, 500));
        h->layersButton()->click();
        QApplication::processEvents();
        QVERIFY(pr()->unfolded(tid));
        QList<MtClip> on0;
        for (const MtClip &k : pr()->clips())
            if (k.track == 0)
                on0 << k;
        QCOMPARE(on0.size(), 2);
        QCOMPARE(on0[0].layers, 2);
        QVERIFY(lanes()->clipRect(on0[1]).bottom() <= lanes()->clipRect(on0[0]).top() + 1);
        shot("multitrack-layers");
        h->layersButton()->click();
        QApplication::processEvents();
        QVERIFY(!pr()->unfolded(tid));
        // M, S and R keys.
        QVERIFY(h->soloButton()->icon().isNull());
    }

    void multitrackSnappingChoices() {
        Snapping::setRuler(true);
        Snapping::setObjects(true);
        Snapping::setStrength(Snapping::Normal);
        QCOMPARE(Snapping::reach(8), 8.0);
        Snapping::setStrength(Snapping::Strong);
        QCOMPARE(Snapping::reach(8), 16.0);
        QMenu m;
        Snapping::fillMenu(&m);
        QAction *objects = m.findChild<QAction *>("SnapObjects");
        QVERIFY(objects && objects->isChecked());
        objects->trigger();
        QVERIFY(!Snapping::objects());
        QCOMPARE(objects->text(), QCoreApplication::translate("Snapping", "Snap to Clips, Markers and Playhead"));
        // The strip's Snapping button turns ruler marks off.
        key(Qt::Key_2, Qt::AltModifier);
        auto *b = m_win->multitrack()->findChild<QToolButton *>("StripSnap");
        QVERIFY(b && b->isChecked());
        b->click();
        QVERIFY(!Snapping::ruler());
        Snapping::setRuler(true);
        Snapping::setObjects(true);
        Snapping::setStrength(Snapping::Normal);
    }
    // --- end multi

    // --- chrome: waveform overlays, settings and window chrome
    void chromeLevelHud() {
        LevelHud *hud = m_win->editor()->levelHud();
        QVERIFY(hud);
        hud->setShownPref(true);
        hud->setPinned(true);
        QApplication::processEvents();
        QVERIFY(hud->isVisible()); // pinned: up without the pointer over it
        // At the top centre of the waveform.
        const QPoint top = hud->mapTo(m_win->editor(), QPoint(0, 0));
        const QPoint w0 = wave()->mapTo(m_win->editor(), QPoint(0, 0));
        QVERIFY(std::abs(top.y() - (w0.y() + 8)) <= 2);
        shot("chrome-level-hud");
        // Turning the knob up 30 px: +3 dB waiting, drawn on the waveform,
        // not applied yet.
        s()->setSelection(1.0, 2.0);
        const double before = rmsAt(0, 1.5), outside = rmsAt(0, 0.5);
        const QPoint knob(LevelHud::kKnobX, LevelHud::kHeight / 2);
        QTest::mousePress(hud, Qt::LeftButton, {}, knob);
        for (int i = 1; i <= 6; ++i)
            QTest::mouseMove(hud, knob - QPoint(0, 5 * i));
        QVERIFY2(hud->pendingDb() > 2.5, qPrintable(QString::number(hud->pendingDb())));
        QVERIFY(wave()->pendingGain() > 1.3f);
        QCOMPARE(rmsAt(0, 1.5), before);
        QTest::mouseRelease(hud, Qt::LeftButton, {}, knob - QPoint(0, 30));
        // Applied as one step; back to +0 dB.
        QVERIFY2(s()->undoLabel().startsWith(QStringLiteral("Amplify +")), qPrintable(s()->undoLabel()));
        QCOMPARE(hud->pendingDb(), 0.0);
        QCOMPARE(wave()->pendingGain(), 1.0f);
        QVERIFY(rmsAt(0, 1.5) > before * 1.3);
        QCOMPARE(rmsAt(0, 0.5), outside);
        // A typed value (double-click the readout).
        QTest::mouseDClick(hud, Qt::LeftButton, {}, QPoint(96, LevelHud::kHeight / 2));
        auto *edit = hud->findChild<QLineEdit *>("LevelHudValue");
        QVERIFY(edit);
        edit->setText(QStringLiteral("-6"));
        QTest::keyClick(edit, Qt::Key_Return);
        QCOMPARE(s()->undoLabel(), QStringLiteral("Amplify -6.0 dB"));
        // The wheel over the knob: waits, then applies once it rests.
        QWheelEvent wheel(QPointF(knob), hud->mapToGlobal(QPointF(knob)), {}, QPoint(0, 120), Qt::NoButton, {},
                          Qt::NoScrollPhase, false);
        QApplication::sendEvent(hud, &wheel);
        QCOMPARE(hud->pendingDb(), 0.5);
        QTRY_COMPARE_WITH_TIMEOUT(s()->undoLabel(), QStringLiteral("Amplify +0.5 dB"), 3000);
        // View > Show HUD hides it; unpinned it shows only near the editor.
        auto *show = m_win->findChild<QAction *>("ShowLevelHud");
        QVERIFY(show && show->isChecked());
        QCOMPARE(show->property("af2Cmd").toString(), QStringLiteral("ToggleLevelHud"));
        show->trigger();
        QVERIFY(!hud->isVisible() && !hud->isShownPref());
        show->trigger();
        QVERIFY(hud->isVisible());
        // Dragged by its grip, it stays inside the editor view.
        QTest::mousePress(hud, Qt::LeftButton, {}, QPoint(8, LevelHud::kHeight / 2));
        for (int i = 1; i <= 5; ++i)
            QTest::mouseMove(hud, QPoint(8, LevelHud::kHeight / 2) + QPoint(-4000 * i, 0));
        QTest::mouseRelease(hud, Qt::LeftButton, {}, QPoint(8, LevelHud::kHeight / 2));
        QVERIFY(hud->mapTo(m_win->editor(), QPoint(0, 0)).x() >= w0.x() - 1);
        hud->setPinned(false);
        hud->setPinned(true);
    }

    void chromeSpectralFrequencyZoom() {
        af2::spectral_zoom_reset();
        m_win->editor()->setSpectralVisible(true);
        QApplication::processEvents();
        SpectralView *sv = spectral();
        const double ny = s()->rate() / 2.0;
        const auto step = static_cast<uint8_t>(sv->logStep());
        QVERIFY(!af2::spectral_zoomed());
        const double topBefore = af2::spectral_freq_at(1.0, ny, step);
        // The plain wheel over the picture zooms the frequencies there.
        const QPointF at(sv->width() / 2.0, sv->height() / 4.0);
        QWheelEvent in(at, sv->mapToGlobal(at), {}, QPoint(0, 240), Qt::NoButton, {}, Qt::NoScrollPhase, false);
        QApplication::sendEvent(sv, &in);
        QVERIFY(af2::spectral_zoomed());
        QVERIFY(af2::spectral_freq_at(1.0, ny, step) < topBefore);
        // Ctrl+wheel still zooms time, not the frequencies.
        const quint64 v = af2::spectral_zoom_version();
        QWheelEvent ctrl(at, sv->mapToGlobal(at), {}, QPoint(0, 120), Qt::NoButton, Qt::ControlModifier,
                         Qt::NoScrollPhase, false);
        QApplication::sendEvent(sv, &ctrl);
        QCOMPARE(af2::spectral_zoom_version(), v);
        // Dragging the scale down brings higher frequencies in.
        s()->clearSpecSelection();
        const double lowBefore = af2::spectral_freq_at(0.0, ny, step);
        const QPoint a(sv->width() - 10, sv->height() / 4);
        QTest::mousePress(sv, Qt::LeftButton, {}, a);
        for (int i = 1; i <= 4; ++i)
            QTest::mouseMove(sv, a + QPoint(0, 5 * i));
        QTest::mouseRelease(sv, Qt::LeftButton, {}, a + QPoint(0, 20));
        QVERIFY(af2::spectral_freq_at(0.0, ny, step) > lowBefore);
        QTest::qWait(100);
        shot("chrome-frequency-zoom");
        // The right-click menu: Zoom Reset (Frequency) shows it all again.
        QTimer::singleShot(50, this, [] {
            auto *menu = qobject_cast<QMenu *>(QApplication::activePopupWidget());
            QVERIFY(menu);
            for (QAction *x : menu->actions())
                if (x->text() == QStringLiteral("Zoom Reset (Frequency)")) {
                    QVERIFY(x->isEnabled());
                    x->trigger();
                }
            menu->close();
        });
        QContextMenuEvent ev(QContextMenuEvent::Mouse, at.toPoint(), sv->mapToGlobal(at.toPoint()));
        QApplication::sendEvent(sv, &ev);
        QVERIFY(!af2::spectral_zoomed());
        QCOMPARE(af2::spectral_freq_at(1.0, ny, step), topBefore);
    }

    void chromeDockCorners() {
        // A left column of two panels beside the central widget: where the
        // divider between them meets the column's edge, both move at once.
        QMainWindow w;
        w.setDockNestingEnabled(true);
        w.setCentralWidget(new QLabel(QStringLiteral("centre")));
        auto *a = new QDockWidget(QStringLiteral("A"), &w);
        auto *b = new QDockWidget(QStringLiteral("B"), &w);
        a->setWidget(new QLabel(QStringLiteral("a")));
        b->setWidget(new QLabel(QStringLiteral("b")));
        w.addDockWidget(Qt::LeftDockWidgetArea, a);
        w.splitDockWidget(a, b, Qt::Vertical);
        w.resize(800, 600);
        w.show();
        QVERIFY(QTest::qWaitForWindowExposed(&w));
        DockCorners *c = DockCorners::install(&w);
        const auto d = c->dividers();
        const auto list = c->junctions(d);
        QVERIFY2(!list.isEmpty(), "a T where the panels meet");
        const QPoint at = list.first().at;
        const QSize sa = a->size();
        QTest::mousePress(&w, Qt::LeftButton, {}, at);
        for (int i = 1; i <= 5; ++i)
            QTest::mouseMove(&w, at + QPoint(6 * i, 4 * i));
        QTest::mouseRelease(&w, Qt::LeftButton, {}, at + QPoint(30, 20));
        QApplication::processEvents();
        QVERIFY2(std::abs(a->width() - (sa.width() + 30)) <= 3, qPrintable(QString::number(a->width())));
        QVERIFY2(std::abs(a->height() - (sa.height() + 20)) <= 3, qPrintable(QString::number(a->height())));
        QCOMPARE(a->width(), b->width());
        // Away from the meeting point a grab is QMainWindow's own.
        QCOMPARE(c->junctionAt(list, at + QPoint(0, 80)), -1);
        // The main window has it too.
        QVERIFY(m_win->findChild<DockCorners *>());
    }

    void chromeMarkerTheme() {
        QVERIFY(Theme::instance()->apply(QStringLiteral("Studio Lite")));
        QString error;
        const QString path = Theme::instance()->saveCurrentAs(QStringLiteral("Felt Tip Test"), &error);
        QVERIFY2(!path.isEmpty(), qPrintable(error));
        QFile f(path);
        QVERIFY(f.open(QIODevice::ReadOnly));
        QJsonObject o = QJsonDocument::fromJson(f.readAll()).object();
        f.close();
        o.insert(QStringLiteral("chrome"), QStringLiteral("marker"));
        o.insert(QStringLiteral("name"), QStringLiteral("Felt Tip Marker"));
        const QString edited = m_dir.filePath("felt-tip.af2theme");
        QFile out(edited);
        QVERIFY(out.open(QIODevice::WriteOnly));
        out.write(QJsonDocument(o).toJson());
        out.close();
        QVERIFY2(!Theme::instance()->import(edited, &error).isEmpty(), qPrintable(error));
        QApplication::processEvents();
        QVERIFY(MarkerChrome::on());
        // A chosen button: coloured in with the accent, outlined by hand.
        QPushButton button(QStringLiteral("Felt"));
        button.setCheckable(true);
        button.setChecked(true);
        button.resize(120, 32);
        const QImage img = button.grab().toImage();
        const QColor accent = Theme::instance()->lookColor("accent");
        const QColor mid = img.pixelColor(img.width() / 4, img.height() / 2);
        QVERIFY2(std::abs(mid.hue() - accent.hue()) < 30 || mid.saturation() < 30,
                 qPrintable(mid.name() + " vs " + accent.name()));
        shot("chrome-marker");
        QVERIFY(Theme::instance()->apply(QStringLiteral("Studio Lite")));
        QVERIFY(!MarkerChrome::on());
        QFile::remove(path);
        QDir themes(Theme::dataDir() + QStringLiteral("/themes"));
        for (const QString &n : themes.entryList({QStringLiteral("Felt Tip*"), QStringLiteral("felt*")}))
            themes.remove(n);
    }

    void chromePluginEditorPaint() {
        // A display list as the bridge hands it over: a red fill, a
        // picture uploaded and drawn, words.
        rust::Vec<af2::PeOp> ops;
        auto op = [](uint8_t kind) {
            af2::PeOp o;
            o.kind = kind;
            o.id = 0;
            return o;
        };
        af2::PeOp fill = op(0);
        for (float v : {10.f, 10.f, 50.f, 30.f, 0.f, 0.f, 0.f, 0.f})
            fill.f.push_back(v);
        fill.colors.push_back(0xFFFF0000u);
        ops.push_back(std::move(fill));
        af2::PeOp up = op(10);
        up.id = 7;
        up.f.push_back(2);
        up.f.push_back(2);
        for (int i = 0; i < 4; ++i)
            for (uint8_t b : {uint8_t(0), uint8_t(0), uint8_t(255), uint8_t(255)})
                up.bytes.push_back(b);
        ops.push_back(std::move(up));
        af2::PeOp pic = op(11);
        pic.id = 7;
        for (float v : {60.f, 10.f, 90.f, 30.f, 0.f, 0.f, 1.f, 1.f})
            pic.f.push_back(v);
        pic.colors.push_back(0xFFFFFFFFu);
        ops.push_back(std::move(pic));
        af2::PeOp text = op(9);
        text.id = 1 | (1 << 8);
        for (float v : {50.f, 45.f, 10.f})
            text.f.push_back(v);
        text.colors.push_back(0xFF000000u);
        text.text = "Drive";
        ops.push_back(std::move(text));
        QImage img(200, 120, QImage::Format_ARGB32);
        img.fill(Qt::white);
        QHash<quint32, QImage> images;
        {
            QPainter p(&img);
            PluginEditorView::paintOps(p, ops, QPointF(0, 0), 2.0, images);
        }
        QCOMPARE(img.pixelColor(60, 40), QColor(Qt::red)); // (30, 20) at twice the size
        QCOMPARE(img.pixelColor(150, 40), QColor(Qt::blue));
        QVERIFY(images.contains(7));
        bool ink = false;
        for (int x = 80; x < 120; ++x)
            ink |= img.pixelColor(x, 90).lightness() < 128;
        QVERIFY(ink); // the words, centred at (100, 90)
    }
    // --- end chrome

    // --- media: the Video panel and video row (video.rs), the Visualizer (visualizer.rs)
    // A two-second test picture with a tone, made with the installed
    // ffmpeg (as upstream, video needs one on this system); "" without.
    QString makeVideo() {
        const QString exe = QStandardPaths::findExecutable(QStringLiteral("ffmpeg"));
        if (exe.isEmpty())
            return {};
        const QString out = m_dir.filePath(QStringLiteral("film.mp4"));
        if (QFile::exists(out))
            return out;
        QProcess p;
        p.start(exe, {"-v", "error", "-y", "-f", "lavfi", "-i", "testsrc=size=160x90:rate=10:duration=2", "-f", "lavfi",
                      "-i", "sine=frequency=440:duration=2", "-shortest", "-pix_fmt", "yuv420p", out});
        if (!p.waitForFinished(30000) || p.exitCode() != 0)
            return {};
        return out;
    }

    void mediaVideoTrackRowAndPanel() {
        const QString film = makeVideo();
        if (film.isEmpty())
            QSKIP("no ffmpeg here to make (and decode) a video");
        QVERIFY(m_win->openFile(film));
        const int doc = s()->currentIndex();
        // In the Waveform editor the panel shows the open video at the cursor.
        auto *dock = m_win->findChild<QDockWidget *>("VideoDock");
        QVERIFY(dock);
        dock->show();
        dock->raise();
        auto *panel = dock->findChild<VideoPanel *>();
        QVERIFY(panel);
        s()->setCursor(1.0);
        QVERIFY(QTest::qWaitFor([&] { panel->tick(); return !panel->frame().isNull(); }, 8000));
        QVERIFY(panel->note().isEmpty());
        // Put on a track, it becomes the session's video at the clip's start.
        key(Qt::Key_2, Qt::AltModifier);
        QVERIFY(pr()->addFileClip(doc, 0, 1.0));
        QApplication::processEvents();
        af2::MtVideo v = s()->editor().mt_video();
        QVERIFY(v.present && v.shown);
        QCOMPARE(v.start, 1.0);
        auto *lane = m_win->multitrack()->findChild<VideoLane *>();
        auto *head = m_win->multitrack()->findChild<VideoHead *>();
        auto *strip = m_win->multitrack()->findChild<QToolButton *>("StripVideo");
        QVERIFY(lane && head && strip);
        QVERIFY(lane->isVisible() && head->isVisible() && strip->isVisible() && strip->isChecked());
        // Its thumbnails along the row.
        QVERIFY(QTest::qWaitFor([&] { return lane->thumbCount() > 0; }, 8000));
        // The panel follows the playhead, less where the video starts;
        // before it: the first picture, dimmed.
        pr()->setCursor(0.5);
        QVERIFY(QTest::qWaitFor([&] { panel->tick(); return !panel->frame().isNull(); }, 8000));
        shot("video-row");
        // Dragging the row moves it, one undo step, never before 0.
        m_win->multitrack()->timeView()->setRange(0, 10);
        QApplication::processEvents();
        const int px = lane->width() / 10; // a second
        drag(lane, QPoint(px * 2, 15), QPoint(px * 4, 15));
        v = s()->editor().mt_video();
        QVERIFY2(std::abs(v.start - 3.0) < 0.15, qPrintable(QString::number(v.start)));
        QCOMPARE(pr()->undoLabel(), QStringLiteral("Move Video"));
        drag(lane, QPoint(px * 5, 15), QPoint(1, 15));
        QCOMPARE(s()->editor().mt_video().start, 0.0);
        // The strip's button hides the row (the panel still plays it).
        strip->click();
        QApplication::processEvents();
        QVERIFY(!s()->editor().mt_video().shown);
        QVERIFY(!lane->isVisible() && !strip->isChecked());
        QCOMPARE(pr()->undoLabel(), QStringLiteral("Hide Video Track"));
        strip->click();
        QApplication::processEvents();
        QVERIFY(lane->isVisible());
        // The cross takes it out of the session; its sound stays.
        QTest::mouseClick(head, Qt::LeftButton, {}, head->crossRect().center());
        QApplication::processEvents();
        QVERIFY(!s()->editor().mt_video().present);
        QVERIFY(!lane->isVisible() && !strip->isVisible());
        QCOMPARE(pr()->undoLabel(), QStringLiteral("Remove Video"));
        QCOMPARE(pr()->clips().size(), 1);
        QVERIFY(QTest::qWaitFor([&] { panel->tick(); return !panel->note().isEmpty(); }, 2000));
    }

    void mediaVideoPanelScalesAndNotes() {
        // Nothing to show: it says how to get a picture.
        auto *dock = m_win->findChild<QDockWidget *>("VideoDock");
        QVERIFY(dock);
        dock->show();
        dock->raise();
        auto *panel = dock->findChild<VideoPanel *>();
        QVERIFY(panel);
        panel->tick();
        QCOMPARE(panel->note(), QStringLiteral("Put a video file in a session, or open one in the Waveform editor"));
        // The decoding scale: one of three, kept.
        QList<QToolButton *> scales;
        for (QToolButton *b : panel->findChildren<QToolButton *>())
            if (b->text().endsWith(QLatin1Char('x')))
                scales << b;
        QCOMPARE(scales.size(), 3);
        QCOMPARE(scales[0]->text(), QStringLiteral("1x"));
        scales[2]->click();
        QVERIFY(scales[2]->isChecked() && !scales[1]->isChecked());
        VideoPanel other(s());
        QList<QToolButton *> again;
        for (QToolButton *b : other.findChildren<QToolButton *>())
            if (b->text().endsWith(QLatin1Char('x')))
                again << b;
        QVERIFY(again.size() == 3 && again[2]->isChecked());
        scales[1]->click();
        // Window > Video and Window > Visualizer.
        QStringList titles;
        for (QDockWidget *d : m_win->findChildren<QDockWidget *>())
            titles << d->toggleViewAction()->text();
        QVERIFY(titles.contains(QStringLiteral("Video")) && titles.contains(QStringLiteral("Visualizer")));
    }

    void mediaVisualizerDrawsEveryLook() {
        auto *dock = m_win->findChild<QDockWidget *>("VisualizerDock");
        QVERIFY(dock);
        dock->setFloating(true);
        dock->resize(420, 320);
        dock->show();
        dock->raise();
        auto *viz = dock->findChild<VisualizerPanel *>();
        QVERIFY(viz);
        auto *look = viz->findChild<QComboBox *>("VizLook");
        auto *colors = viz->findChild<QComboBox *>("VizColors");
        auto *fps = viz->findChild<QComboBox *>("VizFps");
        QVERIFY(look && colors && fps);
        QCOMPARE(look->count(), 9);
        QCOMPARE(look->itemText(0), QStringLiteral("Lava Lamp"));
        QVERIFY(look->findText(QStringLiteral("Ragdoll")) >= 0 && look->findText(QStringLiteral("Starfield")) >= 0);
        QCOMPARE(colors->itemText(0), QStringLiteral("Theme colors"));
        QCOMPARE(fps->count(), 3);
        // Stopped, it moves gently: every look draws pictures that change.
        for (int i = 0; i < look->count(); ++i) {
            look->setCurrentIndex(i);
            Q_EMIT look->activated(i);
            QImage first;
            QVERIFY(QTest::qWaitFor([&] { first = viz->picture().copy(); return !first.isNull(); }, 3000));
            QVERIFY2(QTest::qWaitFor([&] { return viz->picture() != first; }, 3000), qPrintable(look->itemText(i)));
        }
        if (const QString dir = qEnvironmentVariable("AF2QT_TEST_SHOTS"); !dir.isEmpty())
            viz->grab().save(dir + QStringLiteral("/visualizer.png"));
        // Ragdoll can be grabbed: a hand over the picture.
        QCOMPARE(look->currentText(), QStringLiteral("Ragdoll"));
        const QPoint mid = viz->pictureRect().center();
        QTest::mouseMove(viz, mid);
        QCOMPARE(viz->cursor().shape(), Qt::OpenHandCursor);
        // Its choices are kept.
        colors->setCurrentIndex(colors->findText(QStringLiteral("Fire")));
        Q_EMIT colors->activated(colors->currentIndex());
        VisualizerPanel again(s());
        QCOMPARE(again.findChild<QComboBox *>("VizColors")->currentText(), QStringLiteral("Fire"));
        QCOMPARE(again.findChild<QComboBox *>("VizLook")->currentText(), QStringLiteral("Ragdoll"));
        look->setCurrentIndex(0);
        Q_EMIT look->activated(0);
        colors->setCurrentIndex(0);
        Q_EMIT colors->activated(0);
    }
    // --- end media

    // --- sessions: backups and Restore From Backup, Export Session Audio and
    // archives, session clips, the .otio copy, New Multitrack Session
    void sessionsNewMultitrackSessionDialog() {
        const QString folder = m_dir.filePath("new sessions");
        QSettings().setValue("newSession/folder", folder);
        QSettings().setValue("newSession/rate", 48000);
        QSettings().setValue("newSession/mix", "2.0");
        bool seen = false;
        sessionsOnModal("NewSessionDialog", [&](QDialog *d) {
            seen = true;
            auto *name = d->findChild<QLineEdit *>("NewSessionName");
            QCOMPARE(name->text(), QStringLiteral("Untitled Session"));
            QVERIFY(d->findChild<QLabel *>("NewSessionTarget")->text().startsWith("Saved in"));
            sessionsShot(d, "sessions-new");
            name->setText("Band Demo");
            auto *rate = d->findChild<QComboBox *>("NewSessionRate");
            rate->setCurrentIndex(rate->findData(44100));
            auto *mix = d->findChild<QComboBox *>("NewSessionMix");
            QCOMPARE(mix->itemText(0), tr("Stereo"));
            QVERIFY(mix->findData("5.1") >= 0);
            d->accept();
        });
        QAction *a = nullptr;
        for (QAction *x : m_win->findChildren<QAction *>())
            if (x->property("af2Cmd").toString() == "NewSession")
                a = x;
        QVERIFY(a);
        a->trigger();
        QVERIFY(seen);
        // Made in its own folder and saved there at once.
        const QString file = folder + "/Band Demo/Band Demo.audfrm";
        QVERIFY(QFileInfo::exists(file));
        QCOMPARE(QFileInfo(pr()->path()).absoluteFilePath(), QFileInfo(file).absoluteFilePath());
        QCOMPARE(pr()->rate(), 44100);
        QCOMPARE(pr()->name(), QStringLiteral("Band Demo"));
        QVERIFY(s()->isMultitrack());
        QCOMPARE(QSettings().value("newSession/rate").toInt(), 44100);
    }

    void sessionsRestoreFromBackup() {
        multitrackWithClip();
        QDir().mkpath(m_dir.filePath("backed"));
        const QString file = m_dir.filePath("backed/Show.audfrm");
        QString err;
        QVERIFY2(pr()->save(file, &err), qPrintable(err));
        const int tracks = pr()->tracks().size();
        pr()->addTrack(false);
        QVERIFY2(pr()->save(file, &err), qPrintable(err));
        QVERIFY(QFileInfo(m_dir.filePath("backed/Backups")).isDir());
        // File > Restore From Backup: on for a saved session.
        auto *restore = m_win->findChild<QAction *>("RestoreBackup");
        QVERIFY(restore);
        bool listed = false;
        sessionsOnModal("RestoreBackupDialog", [&](QDialog *d) {
            auto *list = d->findChild<QTreeWidget *>("RestoreBackupList");
            listed = list && list->topLevelItemCount() == 1;
            sessionsShot(d, "sessions-restore");
            if (auto *open = d->findChild<QPushButton *>("RestoreBackupOpen"))
                open->click();
            else
                d->reject();
        });
        restore->trigger();
        QVERIFY(listed);
        // Opened as a new session that has never been saved.
        QVERIFY(pr()->name().endsWith(QStringLiteral("(restored)")));
        QVERIFY(pr()->path().isEmpty());
        QVERIFY(pr()->isDirty());
        QCOMPARE(pr()->tracks().size(), tracks);
        QCOMPARE(pr()->clips().size(), 1);
        QVERIFY(pr()->sessionCount() >= 2);
        // No backups yet: the dialog says how they are made instead of a list.
        RestoreBackupDialog empty(file, {}, m_win);
        QVERIFY(!empty.findChild<QTreeWidget *>("RestoreBackupList"));
    }

    void sessionsExportAudioAndArchive() {
        multitrackWithClip();
        QDir().mkpath(m_dir.filePath("arc"));
        const QString file = m_dir.filePath("arc/Mix Demo.audfrm");
        QString err;
        QVERIFY2(pr()->save(file, &err), qPrintable(err));
        auto *exportAudio = m_win->findChild<QAction *>("ExportSessionAudio");
        QVERIFY(exportAudio);
        QVERIFY(m_win->findChild<QAction *>("ExportOtio"));
        bool seen = false;
        sessionsOnModal("ExportSessionAudioDialog", [&](QDialog *d) {
            seen = true;
            auto *dlg = static_cast<ExportSessionAudioDialog *>(d);
            QCOMPARE(QFileInfo(dlg->folder()).absoluteFilePath(), QFileInfo(m_dir.filePath("arc")).absoluteFilePath());
            auto *arc = d->findChild<QCheckBox *>("ExportArchive");
            arc->setChecked(true);
            sessionsShot(d, "sessions-export");
            d->findChild<QPushButton *>("ExportSessionAudioGo")->click();
        });
        exportAudio->trigger();
        QVERIFY(seen);
        SessionFiles *files = SessionFiles::of(m_win);
        QVERIFY(QTest::qWaitFor([&] { return !files->isJobRunning(0) && !files->isJobRunning(1) &&
                                             QFileInfo::exists(m_dir.filePath("arc/Mix Demo.audarc")); },
                                20000));
        QVERIFY(QFileInfo(m_dir.filePath("arc/Recordings")).isDir());
        // Opening the archive unpacks it beside it and opens its session.
        QVERIFY(m_win->openSession(m_dir.filePath("arc/Mix Demo.audarc")));
        QCOMPARE(QFileInfo(pr()->path()).absoluteFilePath(),
                 QFileInfo(m_dir.filePath("arc/Mix Demo/session.audfrm")).absoluteFilePath());
        QCOMPARE(pr()->clips().size(), 1);
        // The .otio copy.
        const QByteArray otio = m_dir.filePath("arc/Mix Demo.otio").toUtf8();
        s()->editor().sess_export_otio(rust::Str(otio.constData(), static_cast<size_t>(otio.size())), true);
        QVERIFY(QFileInfo::exists(m_dir.filePath("arc/Mix Demo.otio")));
    }

    void sessionsSessionClips() {
        multitrackWithClip();
        QDir().mkpath(m_dir.filePath("linked"));
        const QString inner = m_dir.filePath("linked/Inner.audfrm");
        QString err;
        QVERIFY2(pr()->save(inner, &err), qPrintable(err));
        pr()->newSession();
        QVERIFY2(pr()->save(m_dir.filePath("linked/Host.audfrm"), &err), qPrintable(err));
        QVERIFY(m_win->findChild<QAction *>("InsertSessionClip"));
        // A session file dropped on the lanes goes in as a session clip; the
        // rest are left to open as files.
        const QStringList rest = SessionFiles::of(m_win)->takeDroppedSessions({inner, m_wav}, 0, 1.0);
        QCOMPARE(rest, QStringList{m_wav});
        QVERIFY(QTest::qWaitFor([&] { return pr()->clips().size() == 1; }, 20000));
        const MtClip c = pr()->clips()[0];
        QCOMPARE(c.name, QStringLiteral("Inner"));
        QVERIFY(std::abs(c.start - 1.0) < kEps);
        QVERIFY(SessionFiles::of(m_win)->isSessionClip(c.id));
        QCOMPARE(pr()->undoLabel(), QStringLiteral("Insert Session as Clip"));
        QVERIFY(QFileInfo(m_dir.filePath("linked/Linked Sessions")).isDir());
    }

    // A session file and an audio file dropped together: the session first,
    // on the track under the pointer, the audio on the next audio track, as
    // the ghosts show (upstream's split_drop) — not both on the same track.
    void sessionsMixedDropLandsAsGhosts() {
        multitrackWithClip();
        QDir().mkpath(m_dir.filePath("mixed"));
        const QString inner = m_dir.filePath("mixed/Inner.audfrm");
        QString err;
        QVERIFY2(pr()->save(inner, &err), qPrintable(err));
        pr()->newSession();
        QVERIFY2(pr()->save(m_dir.filePath("mixed/Host.audfrm"), &err), qPrintable(err));
        QVERIFY(pr()->tracks().size() >= 2);
        QVERIFY(!pr()->tracks()[0].isBus() && !pr()->tracks()[0].isMidi());
        QVERIFY(!pr()->tracks()[1].isBus() && !pr()->tracks()[1].isMidi());
        m_win->multitrack()->timeView()->setRange(0, 10);
        QApplication::processEvents();
        QMimeData mime;
        mime.setUrls({QUrl::fromLocalFile(inner), QUrl::fromLocalFile(m_wav)});
        const QPointF p = at(2.0, 0);
        auto enter = dragEvent<QDragEnterEvent>(p, &mime);
        QApplication::sendEvent(lanes(), &enter);
        QVERIFY(enter.isAccepted());
        auto move = dragEvent<QDragMoveEvent>(p, &mime);
        QApplication::sendEvent(lanes(), &move);
        const QList<MultitrackView::Ghost> g = lanes()->dropGhosts();
        QCOMPARE(g.size(), 2);
        QCOMPARE(g[0].name, QStringLiteral("Inner.audfrm"));
        QCOMPARE(g[0].track, 0);
        QCOMPARE(g[1].track, 1);
        QDropEvent drop(p, Qt::CopyAction, &mime, Qt::LeftButton, {});
        QApplication::sendEvent(lanes(), &drop);
        QVERIFY(QTest::qWaitFor([&] { return pr()->clips().size() == 2; }, 20000));
        int sessionTrack = 99, audioTrack = 99;
        for (const MtClip &c : pr()->clips())
            (SessionFiles::of(m_win)->isSessionClip(c.id) ? sessionTrack : audioTrack) = c.track;
        QCOMPARE(sessionTrack, 0);
        QCOMPARE(audioTrack, 1);
    }
    // --- end sessions

    // --- p2-tmpl: File > Save as Session Template (upstream sessions.rs
    // save_template), listed at once in New Session from Template and the
    // New Session dialog, and a session made from it.
    void tmplSaveAsSessionTemplate() {
        multitrackWithClip();
        pr()->addTrack(true);
        const QList<MtTrack> tracks = pr()->tracks();
        QAction *save = m_win->findChild<QAction *>("SaveSessionTemplate");
        QVERIFY(save);
        const QString dir = QString::fromUtf8(std::string(s()->editor().sess_templates_dir()).c_str());
        const QString name = QStringLiteral("Tmpl Test %1").arg(QCoreApplication::applicationPid());
        const QString file = QDir(dir).filePath(name + ".audfrm");
        QFile::remove(file);
        bool seen = false;
        sessionsOnModal("SaveTemplateDialog", [&](QDialog *d) {
            seen = true;
            auto *f = static_cast<QFileDialog *>(d);
            QCOMPARE(QFileInfo(f->directory().absolutePath()).canonicalFilePath(), QFileInfo(dir).canonicalFilePath());
            QVERIFY(f->selectedFiles().value(0).endsWith(pr()->name() + ".audfrm"));
            f->selectFile(file);
            d->accept(); // QFileDialog::accept, through QDialog
        });
        save->trigger();
        QVERIFY(seen);
        QVERIFY(QFileInfo::exists(file));
        // New Session from Template lists it right away.
        auto *sub = m_win->findChild<QMenu *>("NewSessionFromTemplate");
        QVERIFY(sub);
        Q_EMIT sub->aboutToShow();
        QAction *item = nullptr;
        for (QAction *a : sub->actions())
            if (a->data().toString() == file)
                item = a;
        QVERIFY(item);
        QCOMPARE(item->text(), name);
        // It opens the New Session dialog with the template chosen.
        QSettings().setValue("newSession/folder", m_dir.filePath("from template"));
        seen = false;
        sessionsOnModal("NewSessionDialog", [&](QDialog *d) {
            seen = true;
            auto *t = d->findChild<QComboBox *>("NewSessionTemplate");
            QVERIFY(t->findData(file) > 0);
            QCOMPARE(t->currentData().toString(), file);
            d->findChild<QLineEdit *>("NewSessionName")->setText("From Template");
            d->accept();
        });
        item->trigger();
        QVERIFY(seen);
        // The same tracks and the clip (upstream keeps them).
        QCOMPARE(pr()->name(), QStringLiteral("From Template"));
        QCOMPARE(pr()->tracks().size(), tracks.size());
        for (int i = 0; i < tracks.size(); ++i)
            QCOMPARE(pr()->tracks()[i].name, tracks[i].name);
        QCOMPARE(pr()->clips().size(), 1);
        QFile::remove(file);
    }
    // --- end p2-tmpl

    // --- p2-spat: Spatialize to Surround's room, meters and Source / Upmix /
    // Fold (upstream spatialize_ui.rs); the frequency scale's Hertz / Notes
    void p2spatMetersAndListening() {
        SpatializeDialog dlg(s(), m_win);
        dlg.setLayout("5.1");
        dlg.show();
        QVERIFY(QTest::qWaitForWindowExposed(&dlg));
        auto *fold = dlg.findChild<QLabel *>("SpatializeFold");
        QVERIFY(fold);
        // Measured on a thread once the settings rest.
        QTRY_VERIFY_WITH_TIMEOUT(!fold->text().startsWith(QStringLiteral("Working out")), 10000);
        QVERIFY2(fold->text().contains(QStringLiteral("fold")) || fold->text().startsWith(QStringLiteral("Folds")),
                 qPrintable(fold->text()));
        sessionsShot(&dlg, "spatialize-meters");
        // Exact: the fold is the original.
        auto *exact = dlg.findChild<QCheckBox *>();
        for (QCheckBox *c : dlg.findChildren<QCheckBox *>())
            if (c->text() == QStringLiteral("Exact"))
                exact = c;
        exact->setChecked(true);
        QTRY_COMPARE_WITH_TIMEOUT(fold->text(), QStringLiteral("Folds back to the original stereo"), 10000);
        // Dragging in the room moves the spot: the top left corner is front left.
        auto *room = dlg.findChild<QWidget *>("SpatializeRoom");
        QVERIFY(room);
        QTest::mousePress(room, Qt::LeftButton, {}, QPoint(18, 18));
        QTest::mouseRelease(room, Qt::LeftButton, {}, QPoint(18, 18));
        QCOMPARE(dlg.findChild<QDoubleSpinBox *>("SpatializeX")->value(), -1.0);
        QCOMPARE(dlg.findChild<QDoubleSpinBox *>("SpatializeY")->value(), 1.0);
        // What Preview plays: Upmix to begin with, as upstream.
        QCOMPARE(dlg.hear(), 1);
        QVERIFY(dlg.findChild<QAbstractButton *>("SpatializeHear0")->text() == QStringLiteral("Source"));
        QVERIFY(dlg.findChild<QAbstractButton *>("SpatializeHear2")->text() == QStringLiteral("Fold"));
        dlg.findChild<QPushButton *>("SpatializePreview")->click();
        qInfo("Preview %s", s()->isPlaying() ? "plays" : "has no audio device here");
        if (s()->isPlaying()) {
            QTest::qWait(300);
            const double at = s()->position();
            QVERIFY(at > 0.05);
            // Switching carries on from the same place.
            dlg.setHear(2);
            QVERIFY(s()->isPlaying());
            QVERIFY(std::abs(s()->position() - at) < 0.5);
            dlg.setHear(0);
            QVERIFY(s()->isPlaying());
            // A second press stops it.
            dlg.findChild<QPushButton *>("SpatializePreview")->click();
            QVERIFY(!s()->isPlaying());
        }
        dlg.reset();
        sessionsShot(&dlg, "spatialize-reset");
        dlg.hide();
        // A file of more than two channels: told why, nothing to apply.
        SpatializeDialog first(s(), m_win);
        first.setLayout("7.1.4");
        QVERIFY(first.apply());
        SpatializeDialog again(s(), m_win);
        again.show();
        QVERIFY(QTest::qWaitForWindowExposed(&again));
        QTRY_VERIFY(!again.findChild<QPushButton *>("SpatializeApply")->isEnabled());
        QVERIFY(!again.findChild<QPushButton *>("SpatializePreview")->isEnabled());
        bool told = false;
        for (QLabel *l : again.findChildren<QLabel *>())
            told |= l->text().contains(QStringLiteral("already has 12 channels"));
        QVERIFY(told);
        sessionsShot(&again, "spatialize-refused");
        again.hide();
        s()->undo();
        QCOMPARE(s()->channels(), 2);
    }

    void p2spatFrequencyScaleNotes() {
        af2::spectral_set_notes(false);
        m_win->editor()->setSpectralVisible(true);
        QApplication::processEvents();
        SpectralView *sv = spectral();
        const double ny = s()->rate() / 2.0;
        auto pick = [sv](const char *name, bool checkedBefore) {
            bool found = false;
            QTimer::singleShot(50, sv, [name, checkedBefore, &found] {
                auto *menu = qobject_cast<QMenu *>(QApplication::activePopupWidget());
                QVERIFY(menu);
                for (QAction *x : menu->actions())
                    if (x->objectName() == QLatin1String(name)) {
                        found = true;
                        QCOMPARE(x->isChecked(), checkedBefore);
                        x->trigger();
                    }
                menu->close();
            });
            const QPoint at(sv->width() / 2, sv->height() / 2);
            QContextMenuEvent ev(QContextMenuEvent::Mouse, at, sv->mapToGlobal(at));
            QApplication::sendEvent(sv, &ev);
            return found;
        };
        // In the right-click menu after the zooms, Hertz picked to begin with.
        QVERIFY(pick("ScaleNotes", false));
        QVERIFY(af2::spectral_notes());
        const rust::Vec<af2::SpecTick> ticks = af2::spectral_ticks(ny, 4, 400.0f, 16.0f);
        QVERIFY(!ticks.empty());
        for (const af2::SpecTick &t : ticks)
            QVERIFY(QString::fromUtf8(t.label.data(), int(t.label.size())).startsWith(QLatin1Char('C')));
        QTest::qWait(100);
        shot("spectral-notes");
        sessionsShot(sv, "spectral-notes-view");
        // Kept for the run: the next menu has Notes picked; Hertz goes back.
        QVERIFY(pick("ScaleHertz", false));
        QVERIFY(!af2::spectral_notes());
        QVERIFY(pick("ScaleHertz", true));
    }
    // --- end p2-spat

    // --- mixwin: the Inspector (inspector.rs), the Piano Roll on upstream's
    // piano_snap / drum_roll / piano_tune, Spatialize to Surround's words
    void mixwinInspector() {
        multitrackWithClip();
        auto *dock = m_win->findChild<QDockWidget *>("InspectorDock");
        QVERIFY(dock);
        QVERIFY(dock->isHidden()); // in no workspace: opened from the menu, as upstream's window
        auto *ins = m_win->findChild<Inspector *>();
        QVERIFY(ins);
        pr()->selectTrack(-1);
        QApplication::processEvents();
        QCOMPARE(ins->track(), quint64(0));
        QVERIFY(!ins->findChild<QWidget *>("InspectorShowMaster"));
        QVERIFY(ins->findChild<QSlider *>("Inspector:Master"));
        // A track: its name, and one drag of Volume is one undo step.
        const quint64 id = pr()->tracks()[0].id;
        pr()->selectTrack(static_cast<qint64>(id));
        QApplication::processEvents();
        QCOMPARE(ins->track(), id);
        auto *name = ins->findChild<QLineEdit *>("InspectorName");
        QVERIFY(name);
        QCOMPARE(name->text(), pr()->tracks()[0].name);
        auto *vol = ins->findChild<QSlider *>("Inspector:Volume");
        QVERIFY(vol);
        const int steps = static_cast<int>(s()->undoLabels().size());
        vol->setSliderDown(true);
        vol->setValue(vol->value() - 100);
        vol->setValue(vol->value() - 100);
        vol->setSliderDown(false);
        QVERIFY(pr()->tracks()[0].volumeDb < -5);
        QCOMPARE(s()->undoLabel(), QStringLiteral("Track level"));
        QCOMPARE(static_cast<int>(s()->undoLabels().size()), steps + 1);
        // Pan reads as the port's other pan controls.
        auto *pan = ins->findChild<QSlider *>("Inspector:Pan");
        QVERIFY(pan);
        // Sends: with a bus there is something to send to.
        QVERIFY(!ins->findChild<QWidget *>("InspectorAddSend"));
        pr()->addTrack(true);
        pr()->selectTrack(static_cast<qint64>(id));
        QApplication::processEvents();
        QVERIFY(ins->findChild<QWidget *>("InspectorAddSend"));
        // Open Rack: the Effects panel shows.
        auto *open = ins->findChild<QPushButton *>("InspectorOpenRack");
        QVERIFY(open);
        open->click();
        QVERIFY(m_win->findChild<QDockWidget *>("RackDock")->isVisible() ||
                !m_win->findChild<QDockWidget *>("RackDock")->isHidden());
        // Show Master: back to the master view.
        qobject_cast<QAbstractButton *>(ins->findChild<QWidget *>("InspectorShowMaster"))->click();
        QApplication::processEvents();
        QCOMPARE(ins->track(), quint64(0));
        // A MIDI track: its instrument and the built-in synth's waves.
        const quint64 midi = pr()->addMidiTrack();
        pr()->selectTrack(static_cast<qint64>(midi));
        QApplication::processEvents();
        QVERIFY(ins->findChild<QWidget *>("InspectorInstrument"));
        auto *square = qobject_cast<QAbstractButton *>(ins->findChild<QWidget *>("InspectorWaveSquare"));
        QVERIFY(square);
        square->click();
        QCOMPARE(QString::fromStdString(std::string(s()->editor().mt_synth_get(midi, "wave"))).toLower(),
                 QStringLiteral("square"));
    }

    void mixwinPianoSnapDrumsTuning() {
        multitrackWithClip();
        const quint64 midi = pr()->addMidiTrack();
        const int row = static_cast<int>(pr()->tracks().size()) - 1;
        QApplication::processEvents();
        QTest::mouseDClick(lanes(), Qt::LeftButton, {}, at(0.5, row));
        auto *roll = m_win->findChild<PianoRoll *>();
        PianoGrid *g = roll->grid();
        g->resize(700, 400);
        g->showPitch(60);
        // Upstream's snap values: Step by default, Beat steps by a beat,
        // Ctrl+G goes to the next value.
        QCOMPARE(roll->snap(), static_cast<int>(af2::piano_snap_default()));
        QCOMPARE(roll->gridStep(), 0.25);
        QVERIFY(roll->findChild<QToolButton *>("PianoSnap"));
        roll->setSnap(13); // Beat
        QCOMPARE(roll->gridStep(), 1.0);
        QCOMPARE(roll->placed(1.7, true, false, {}), 1.0);
        QCOMPARE(roll->placed(1.7, false, false, {}), 2.0);
        QCOMPARE(roll->placed(1.7, false, true, {}), 1.7);
        g->setFocus();
        QTest::keyClick(g, Qt::Key_G, Qt::ControlModifier);
        QCOMPARE(roll->snap(), static_cast<int>(af2::piano_snap_cycled(13, false)));
        roll->setSnap(af2::piano_snap_default());
        // The tuning lane: a note dragged up is tuned sharp, one step.
        QTest::mouseClick(g, Qt::LeftButton, {}, QPointF(g->beatToX(1.0), g->pitchToY(60) + 4).toPoint());
        QCOMPARE(g->notes().size(), 1);
        roll->setLane(-3);
        const int x = static_cast<int>(g->beatToX(1.0)) + 2;
        const int mid = g->height() - PianoGrid::kLaneH / 2;
        drag(g, QPoint(x, mid), QPoint(x, g->height() - PianoGrid::kLaneH + 4));
        QVERIFY(g->notes()[0].cents > 0);
        QCOMPARE(s()->undoLabel(), QStringLiteral("Edit notes"));
        // A drum kit: the Drums view, rows named by the kit.
        QVERIFY(!roll->drumView());
        QVERIFY(s()->editor().mt_set_drum_kit(midi, 0));
        pr()->notifyEdited();
        QApplication::processEvents();
        QVERIFY(roll->drumView());
        QVERIFY(g->drums());
        const rust::Vec<af2::DrumRowInfo> rows = s()->editor().mt_drum_rows(roll->clip(), false);
        QVERIFY(!rows.empty());
        QCOMPARE(g->keysW(), PianoGrid::kDrumKeysW);
    }

    void mixwinWordsAsUpstream() {
        // Spatialize to Surround: upstream's sections and Reset.
        SpatializeDialog dlg(s(), m_win);
        QStringList titles;
        for (QGroupBox *b : dlg.findChildren<QGroupBox *>())
            titles << b->title();
        for (const char *t : {"Spot", "Centre", "Low frequencies", "Height", "Tone"})
            QVERIFY2(titles.contains(QLatin1String(t)), t);
        dlg.setLayout("7.1.4");
        QVERIFY(dlg.apply());
        QCOMPARE(s()->undoLabel(), QStringLiteral("Spatialize to 7.1.4"));
        s()->undo();
        // Clip Properties: upstream's words.
        multitrackWithClip();
        ClipPropertiesDialog clip(pr(), pr()->clips()[0].id, m_win);
        QCOMPARE(clip.findChild<QCheckBox *>("ClipReverse")->text(), QStringLiteral("Reverse"));
        QCOMPARE(clip.findChild<QCheckBox *>("ClipLock")->text(), QStringLiteral("Lock in Time"));
    }
    // --- end mixwin

    // --- bugs-multi
    // Plays the session from `t`; false (and the test skips) without audio.
    bool bugMultiPlayFrom(double t) {
        pr()->setCursor(t);
        s()->play();
        for (int i = 0; i < 100 && !s()->isPlaying(); ++i)
            QTest::qWait(20);
        return s()->isPlaying();
    }

    // A clip added past the session's end while playing: playback carries
    // on to the new end (upstream's follow_end), not stopping at the old one.
    void bugMultiPlaybackFollowsTheSessionEnd() {
        multitrackWithClip(); // 1..4 s
        if (!bugMultiPlayFrom(3.5))
            QSKIP(qPrintable("no audio output here: " + s()->deviceDescription()));
        QVERIFY(pr()->addFileClip(0, 1, 4.2)); // now ends at 7.2 s
        QTRY_VERIFY_WITH_TIMEOUT(s()->editor().position() > 4.6, 3000);
        QVERIFY(s()->isPlaying());
        s()->stop();
    }

    // Latch writing while playing, after a clip edit made during the same
    // pass: undoing the written automation leaves the clip edit alone.
    void bugMultiWrittenAutomationUndoKeepsEarlierEdits() {
        multitrackWithClip();
        const quint64 t0 = pr()->tracks()[0].id;
        pr()->setAutomationMode(t0, 2); // Latch
        if (!bugMultiPlayFrom(1.0))
            QSKIP(qPrintable("no audio output here: " + s()->deviceDescription()));
        QTest::qWait(150);
        pr()->split(pr()->clips()[0].id, 3.0);
        QCOMPARE(pr()->clips().size(), 2);
        QTest::qWait(150);
        pr()->beginLive();
        pr()->setVolume(t0, -6);
        pr()->endGesture(QStringLiteral("Volume"));
        QTest::qWait(300);
        s()->stop();
        QTRY_VERIFY_WITH_TIMEOUT(pr()->undoLabel().contains(QLatin1String("Automation"), Qt::CaseInsensitive), 2000);
        pr()->undo();
        QCOMPARE(pr()->clips().size(), 2); // the split stays
        QVERIFY(pr()->lanes(t0).isEmpty() || pr()->lanes(t0)[0].points.isEmpty());
    }

    // A new session while playing: playback stops (upstream's park_front),
    // rather than playing on through an empty session.
    void bugMultiNewSessionStopsPlayback() {
        multitrackWithClip();
        if (!bugMultiPlayFrom(1.0))
            QSKIP(qPrintable("no audio output here: " + s()->deviceDescription()));
        pr()->newSession();
        QTRY_VERIFY_WITH_TIMEOUT(!s()->isPlaying(), 2000);
        QTest::qWait(200);
        QVERIFY(!s()->isPlaying());
    }
    // --- end bugs-multi

    // --- bugs-newfeat
    int bugNewfeatSessionIndex(const QString &title) const {
        for (int i = 0; i < pr()->sessionCount(); ++i)
            if (pr()->sessionTitle(i) == title)
                return i;
        return -1;
    }

    // A session clip follows its session's saves: the other session edited
    // and saved, this one in front again, the clip is its new mix.
    void bugNewfeatSessionClipFollowsSave() {
        multitrackWithClip(); // 1..4 s
        QDir().mkpath(m_dir.filePath("follow"));
        const QString inner = m_dir.filePath("follow/Inner.audfrm");
        QString err;
        QVERIFY2(pr()->save(inner, &err), qPrintable(err));
        const QString innerTitle = pr()->name();
        pr()->newSession();
        QVERIFY2(pr()->save(m_dir.filePath("follow/Host.audfrm"), &err), qPrintable(err));
        const QString hostTitle = pr()->name();
        SessionFiles::of(m_win)->takeDroppedSessions({inner}, 0, 0.0);
        QTRY_COMPARE_WITH_TIMEOUT(pr()->clips().size(), 1, 20000);
        const double before = pr()->clips()[0].length;
        QVERIFY(before > 3.5 && before < 5.5);
        // The other session: a clip further on (its mix longer), saved.
        pr()->switchSession(bugNewfeatSessionIndex(innerTitle));
        QCOMPARE(pr()->name(), innerTitle);
        QTest::qWait(1100); // a newer file time
        QVERIFY(pr()->addFileClip(0, 0, 6.0));
        QVERIFY2(pr()->save(inner, &err), qPrintable(err));
        pr()->switchSession(bugNewfeatSessionIndex(hostTitle));
        QCOMPARE(pr()->name(), hostTitle);
        QTRY_VERIFY_WITH_TIMEOUT(pr()->undoLabel() == QStringLiteral("Update Linked Session"), 20000);
        QCOMPARE(pr()->clips().size(), 1);
        QVERIFY2(pr()->clips()[0].length > 8.5, qPrintable(QString::number(pr()->clips()[0].length)));
        // What plays is the new mix: sound at 7 s on the timeline.
        QVERIFY(pr()->sessionCount() == 2);
    }

    // A session clip rendered again while the Waveform editor is in front
    // leaves it there (upstream changes no mode for an update), and the
    // window and the editor agree on the mode.
    void bugNewfeatSessionClipUpdateKeepsWaveform() {
        multitrackWithClip();
        QDir().mkpath(m_dir.filePath("keepwave"));
        const QString inner = m_dir.filePath("keepwave/Inner.audfrm");
        QString err;
        QVERIFY2(pr()->save(inner, &err), qPrintable(err));
        pr()->newSession();
        QVERIFY2(pr()->save(m_dir.filePath("keepwave/Host.audfrm"), &err), qPrintable(err));
        SessionFiles::of(m_win)->takeDroppedSessions({inner}, 0, 0.0);
        QTRY_COMPARE_WITH_TIMEOUT(pr()->clips().size(), 1, 20000);
        const quint64 clip = pr()->clips()[0].id;
        key(Qt::Key_1, Qt::AltModifier);
        QVERIFY(!s()->isMultitrack());
        QStringList told;
        const QMetaObject::Connection c =
            connect(pr(), &Project::message, this, [&told](const QString &m) { told << m; });
        SessionFiles::of(m_win)->renderAgain(clip);
        QTRY_VERIFY_WITH_TIMEOUT(told.contains(QStringLiteral("Inner updated")), 20000);
        QApplication::processEvents();
        disconnect(c);
        QCOMPARE(s()->editor().is_multitrack(), s()->isMultitrack());
        QVERIFY(!s()->isMultitrack());
    }

    // A native plug-in's own panel open while the main window goes (as at
    // quit): its window closes after the Session is gone, and must not
    // reach into it (needs AF2QT_NATIVE_PLUGIN, the Drive example; run
    // with MALLOC_PERTURB_ set to make a use after free show).
    void bugNewfeatPluginPanelOpenAtQuit() {
        const QString lib = qEnvironmentVariable("AF2QT_NATIVE_PLUGIN");
        if (lib.isEmpty())
            QSKIP("AF2QT_NATIVE_PLUGIN is not set");
        multitrackWithClip();
        const quint64 t = pr()->tracks()[0].id;
        const QString data = m_dir.filePath("native-quit");
        QDir().mkpath(data + "/plugins");
        QFile::copy(lib, data + "/plugins/" + QFileInfo(lib).fileName());
        const QByteArray d = data.toUtf8();
        af2::native_init(rust::Str(d.constData(), static_cast<size_t>(d.size())));
        QString id;
        for (const af2::PluginEntry &p : af2::plugin_list())
            if (QString::fromUtf8(p.format.data(), p.format.size()) == "Native")
                id = QString::fromUtf8(p.id.data(), p.id.size());
        QVERIFY(!id.isEmpty());
        auto *rack = m_win->findChild<RackPanel *>();
        rack->setTarget(0);
        const int at = rack->addEffect(id, false);
        QVERIFY(at >= 0);
        auto *dlg = new PluginControlsDialog(s(), pr(), 0, t, at, "Native", rack);
        dlg->setAttribute(Qt::WA_DeleteOnClose);
        dlg->show();
        QApplication::processEvents();
        QPointer<PluginEditorView> view = dlg->findChild<PluginEditorView *>();
        if (!view)
            QSKIP("this plug-in draws no panel of its own");
        QTest::qWait(100);
        delete m_win;
        m_win = nullptr;
        QVERIFY(!view);
        init(); // a window again for cleanup()
    }

    // The native panel's knob dragged: the sound follows, the slot keeps
    // it as one undo step, and undo brings the knob back.
    void bugNewfeatPluginPanelKnobDragIsOneStep() {
        const QString lib = qEnvironmentVariable("AF2QT_NATIVE_PLUGIN");
        if (lib.isEmpty())
            QSKIP("AF2QT_NATIVE_PLUGIN is not set");
        multitrackWithClip();
        const quint64 t = pr()->tracks()[0].id;
        const QString data = m_dir.filePath("native-drag");
        QDir().mkpath(data + "/plugins");
        QFile::copy(lib, data + "/plugins/" + QFileInfo(lib).fileName());
        const QByteArray d = data.toUtf8();
        af2::native_init(rust::Str(d.constData(), static_cast<size_t>(d.size())));
        QString id;
        for (const af2::PluginEntry &p : af2::plugin_list())
            if (QString::fromUtf8(p.format.data(), p.format.size()) == "Native")
                id = QString::fromUtf8(p.id.data(), p.id.size());
        QVERIFY(!id.isEmpty());
        auto *rack = m_win->findChild<RackPanel *>();
        rack->setTarget(0);
        const int at = rack->addEffect(id, false);
        QVERIFY(at >= 0);
        PluginControlsDialog dlg(s(), pr(), 0, t, at, "Native", m_win);
        dlg.resize(500, 400);
        dlg.show();
        QVERIFY(QTest::qWaitForWindowExposed(&dlg));
        auto *view = dlg.findChild<PluginEditorView *>();
        if (!view)
            QSKIP("this plug-in draws no panel of its own");
        QTest::qWait(100);
        const rust::Vec<float> size = s()->editor().pe_size(0, t, static_cast<uint32_t>(at));
        QVERIFY(size.size() >= 2);
        const double k = std::min(view->width() / size[0], view->height() / size[1]);
        const QPointF o((view->width() - size[0] * k) / 2, (view->height() - size[1] * k) / 2);
        const QPoint knob = (o + QPointF(66, 122) * k).toPoint(); // Drive's DRIVE knob
        auto values = [&] {
            QList<double> v;
            for (const af2::PluginParam &p : s()->editor().rack_plugin_face(0, t, static_cast<uint32_t>(at)).params)
                v << p.value;
            return v;
        };
        const QList<double> before = values();
        const int steps = static_cast<int>(pr()->undoLabels().size());
        QTest::mouseMove(view, knob);
        QTest::qWait(30);
        QTest::mousePress(view, Qt::LeftButton, {}, knob);
        QTest::qWait(30);
        for (int i = 1; i <= 8; ++i) {
            QTest::mouseMove(view, knob - QPoint(0, i * 8));
            QTest::qWait(30);
        }
        QTest::mouseRelease(view, Qt::LeftButton, {}, knob - QPoint(0, 64));
        QTest::qWait(100);
        QApplication::processEvents();
        const QList<double> after = values();
        QVERIFY2(after != before, "the knob moved nothing");
        QCOMPARE(static_cast<int>(pr()->undoLabels().size()), steps + 1);
        pr()->undo();
        QApplication::processEvents();
        QCOMPARE(values(), before);
    }
    // --- end bugs-newfeat
    // --- bugs-transport
    // Plays the open file from `t`; false (and the test skips) without audio.
    bool bugTransportPlayFrom(double t) {
        s()->clearSelection();
        s()->setCursor(t);
        s()->play();
        for (int i = 0; i < 100 && !s()->isPlaying(); ++i)
            QTest::qWait(20);
        return s()->isPlaying();
    }

    // Playback that runs to the end leaves the playhead where it reached,
    // as Stop does (upstream's finish()); the next Play starts over.
    void bugTransportEndLeavesPlayheadThere() {
        if (!bugTransportPlayFrom(2.7))
            QSKIP("no audio output here");
        QTRY_VERIFY_WITH_TIMEOUT(!s()->isPlaying(), 3000);
        QVERIFY2(s()->cursor() > 2.9, qPrintable(QString::number(s()->cursor())));
        s()->play();
        QTest::qWait(100);
        QVERIFY(s()->isPlaying());
        QVERIFY2(s()->position() < 1.0, qPrintable(QString::number(s()->position())));
    }

    // A generator preview plays a buffer of its own: no playhead or
    // following on the file, and stopping it leaves the cursor alone.
    void bugTransportPreviewLeavesCursor() {
        if (!bugTransportPlayFrom(2.0))
            QSKIP("no audio output here");
        s()->stop();
        s()->setCursor(2.0);
        QTRY_VERIFY(!s()->isPlaying());
        QSignalSpy pos(s(), &Session::positionChanged);
        af2::NoiseParams p{};
        p.intensity = -30;
        s()->previewNoise(p, 2.0);
        QTRY_VERIFY(s()->isPlaying());
        QTest::qWait(300);
        QVERIFY2(pos.isEmpty(), qPrintable(QString::number(pos.isEmpty() ? -1 : pos.last()[0].toDouble())));
        key(Qt::Key_Space);
        QTRY_VERIFY(!s()->isPlaying());
        QCOMPARE(s()->cursor(), 2.0);
        // And Play plays the file again, from the cursor.
        s()->play();
        QTest::qWait(100);
        QVERIFY(s()->isPlaying());
        QVERIFY2(s()->position() >= 2.0, qPrintable(QString::number(s()->position())));
        s()->stop();
    }

    // Moving the cursor while playing carries on from there.
    void bugTransportSeekWhilePlaying() {
        if (!bugTransportPlayFrom(0.2))
            QSKIP("no audio output here");
        s()->setCursor(2.0);
        QTest::qWait(100);
        QVERIFY(s()->isPlaying());
        QVERIFY2(s()->position() >= 2.0 && s()->position() < 2.5, qPrintable(QString::number(s()->position())));
        key(Qt::Key_Home);
        QTest::qWait(100);
        QVERIFY(s()->isPlaying());
        QVERIFY2(s()->position() < 0.5, qPrintable(QString::number(s()->position())));
        s()->stop();
    }

    // --- p2-lead: edits while playing keep playing (upstream's)
    // Editing while playing carries on playing the new audio, and a file
    // grown while playing plays to its new end.
    void editWhilePlayingKeepsPlaying() {
        const double len = s()->duration();
        QVERIFY(len > 2.0);
        if (!bugTransportPlayFrom(0.1))
            QSKIP("no audio output here");
        QSignalSpy stopped(s(), &Session::playingChanged);
        s()->setSelection(len - 0.6, len - 0.3);
        s()->silence();
        QVERIFY(s()->undoLabel().contains("Silence", Qt::CaseInsensitive));
        QTest::qWait(150);
        QVERIFY(s()->isPlaying());
        const double at = s()->position();
        QTest::qWait(200);
        QVERIFY2(s()->position() > at, qPrintable(QStringLiteral("%1 then %2").arg(at).arg(s()->position())));
        s()->undo();
        QTest::qWait(100);
        QVERIFY(s()->isPlaying());
        // A second of silence in: it plays on past the old end.
        s()->clearSelection();
        s()->insertSilence(1.0);
        QCOMPARE(s()->duration() > len + 0.9, true);
        QVERIFY(s()->isPlaying());
        QVERIFY(stopped.isEmpty());
        QTRY_VERIFY_WITH_TIMEOUT(s()->isPlaying() && s()->position() > len + 0.2, 5000);
        QTRY_VERIFY_WITH_TIMEOUT(!s()->isPlaying(), 5000);
        s()->undo();
        QCOMPARE(s()->duration(), len);
    }
    // --- end p2-lead

    // Closing the file, or switching to the Multitrack, stops playback and
    // the Play button says so.
    void bugTransportCloseOrSwitchStops() {
        QAction *play = nullptr;
        for (QAction *a : m_win->findChildren<QAction *>())
            if (a->property("af2Cmd").toString() == QLatin1String("PlayStop"))
                play = a;
        QVERIFY(play);
        if (!bugTransportPlayFrom(0.0))
            QSKIP("no audio output here");
        QTRY_VERIFY(play->isChecked());
        key(Qt::Key_2, Qt::AltModifier);
        QTRY_VERIFY(!s()->isPlaying());
        QTRY_VERIFY(!play->isChecked());
        key(Qt::Key_1, Qt::AltModifier);
        QVERIFY(bugTransportPlayFrom(0.0));
        QTRY_VERIFY(play->isChecked());
        s()->closeDocument(s()->currentIndex());
        QTRY_VERIFY(!s()->isPlaying());
        QTRY_VERIFY(!play->isChecked());
    }

    // Space typed into a text field is a space, not Play.
    void bugTransportSpaceInTextField() {
        auto *edit = new QLineEdit(m_win);
        edit->show();
        edit->setFocus();
        QApplication::processEvents();
        QTest::keyClick(edit, Qt::Key_Space);
        QTest::qWait(100);
        QCOMPARE(edit->text(), QStringLiteral(" "));
        QVERIFY(!s()->isPlaying());
        delete edit;
    }

    // Loop toggled while playing keeps playing; with a selection it loops it.
    void bugTransportLoopWhilePlaying() {
        if (!bugTransportPlayFrom(0.0))
            QSKIP("no audio output here");
        s()->setSelection(0.5, 0.8);
        s()->setLooping(true);
        QTest::qWait(100);
        QVERIFY(s()->isPlaying());
        QTest::qWait(700);
        QVERIFY(s()->isPlaying());
        QVERIFY2(s()->position() >= 0.5 && s()->position() <= 0.8, qPrintable(QString::number(s()->position())));
        s()->setLooping(false);
        s()->stop();
        QTRY_VERIFY(!s()->isPlaying());
    }

    // Recording into the file (Waveform editor); false (the test skips)
    // when nothing records here.
    bool bugTransportRecordFile() {
        s()->setCursor(1.0);
        QSignalSpy msg(s(), &Session::message);
        s()->record();
        QTest::qWait(400);
        if (!s()->isRecording() && !msg.isEmpty())
            qWarning() << "record:" << msg.last().value(0).toString();
        return s()->isRecording();
    }

    // Space while recording into the file stops the recording (upstream's
    // toggle_play), rather than playing the file under it.
    void bugTransportSpaceStopsRecording() {
        if (!bugTransportRecordFile())
            QSKIP("nothing records here");
        key(Qt::Key_Space);
        QTRY_VERIFY(!s()->isRecording());
        QTest::qWait(100);
        QVERIFY(!s()->isPlaying());
        QVERIFY2(s()->canUndo(), "the take landed");
    }

    // Pause does nothing while recording (upstream's toggle_pause).
    void bugTransportPauseIgnoredWhileRecording() {
        if (!bugTransportRecordFile())
            QSKIP("nothing records here");
        m_win->findChild<QAction *>("Pause")->trigger();
        QTest::qWait(150);
        QVERIFY(s()->isRecording());
        QVERIFY(!s()->isPlaying());
        s()->stop();
        QVERIFY(!s()->isRecording());
    }

    // Recording onto a track: moving the cursor while recording doesn't
    // restart playback (upstream's jump_to ignores it), the take stays
    // where recording began.
    void bugTransportSeekIgnoredWhileRecordingTracks() {
        multitrackWithClip();
        TrackHeader *h = m_win->multitrack()->headers()->header(1);
        h->armButton()->click();
        pr()->setCursor(5.0);
        s()->record();
        QTest::qWait(300);
        if (!s()->isRecording())
            QSKIP("nothing records here");
        QVERIFY(s()->isPlaying());
        pr()->setCursor(0.5);
        key(Qt::Key_Home);
        QTest::qWait(100);
        QVERIFY(s()->isRecording());
        QVERIFY2(s()->position() > 5.2, qPrintable(QString::number(s()->position())));
        s()->stop();
        QTRY_VERIFY(!s()->isRecording());
        QTRY_VERIFY(!s()->isPlaying());
        bool found = false;
        for (const auto &c : pr()->clips())
            if (c.track == 1)
                found = std::abs(c.start - 5.0) < 0.05;
        QVERIFY2(found, "the take starts where recording began");
    }

    // The output opened again (Preferences) while recording into the file:
    // the recording stops first and its take lands, rather than being
    // dropped with the old stream and Record left lit.
    void bugTransportDeviceChangeKeepsTake() {
        if (!bugTransportRecordFile())
            QSKIP("nothing records here");
        QAction *rec = m_win->findChild<QAction *>("Record");
        QVERIFY(rec->isChecked());
        af2::DeviceSetup d{};
        s()->setDevices(d);
        QVERIFY(!s()->isRecording());
        QVERIFY(!rec->isChecked());
        QVERIFY2(s()->canUndo(), "the take landed");
    }
    // --- end bugs-transport

    // --- p2-trans: Return to Start on Stop and Pause (upstream's start marker)
    static void p2transReturnOnStop(bool on) {
        QSettings().setValue("prefs/returnOnStop", on);
        Prefs::instance()->notify();
        // Read at once into the preferences' cache: test runs of other
        // builds share the settings file and clear it as they start.
        QCOMPARE(Prefs::returnOnStop(), on);
    }

    // With Return to Start on Stop, Stop goes back to where playback began
    // (not the cursor): a restart while playing (the playhead moved) and
    // Loop toggled keep where it began. Off, Stop leaves it where it reached.
    void returnOnStopGoesWherePlaybackBegan() {
        p2transReturnOnStop(true);
        if (!bugTransportPlayFrom(0.5))
            QSKIP("no audio output here");
        QCOMPARE(s()->startMarker(), 0.5);
        s()->setCursor(1.5);
        QTest::qWait(100);
        QVERIFY(s()->isPlaying());
        QVERIFY2(s()->position() >= 1.5, qPrintable(QString::number(s()->position())));
        s()->setLooping(true);
        QTest::qWait(100);
        s()->setLooping(false);
        QTest::qWait(100);
        QVERIFY(s()->isPlaying());
        QCOMPARE(s()->startMarker(), 0.5);
        m_win->findChild<QAction *>("Stop")->trigger();
        QTRY_VERIFY(!s()->isPlaying());
        QCOMPARE(s()->cursor(), 0.5);
        QVERIFY(std::isnan(s()->startMarker()));
        p2transReturnOnStop(false);
        QVERIFY(bugTransportPlayFrom(0.5));
        QTest::qWait(300);
        m_win->findChild<QAction *>("Stop")->trigger();
        QTRY_VERIFY(!s()->isPlaying());
        QVERIFY2(s()->cursor() > 0.6, qPrintable(QString::number(s()->cursor())));
    }

    // Playback that runs to its end goes back to where it began too.
    void returnOnStopAfterPlaybackEnds() {
        p2transReturnOnStop(true);
        if (!bugTransportPlayFrom(2.6))
            QSKIP("no audio output here");
        QTRY_VERIFY_WITH_TIMEOUT(!s()->isPlaying(), 3000);
        QCOMPARE(s()->cursor(), 2.6);
    }

    // Pause: the playhead stays and so does where playback began; Pause
    // (or Play) continues from the playhead; Stop while paused ends there,
    // so Return to Start on Stop goes back to where it began.
    void pauseKeepsWherePlaybackBegan() {
        p2transReturnOnStop(true);
        if (!bugTransportPlayFrom(0.4))
            QSKIP("no audio output here");
        auto *pause = m_win->findChild<QAction *>("Pause");
        QTest::qWait(300);
        pause->trigger();
        QTRY_VERIFY(!s()->isPlaying());
        QVERIFY(s()->isPaused());
        QVERIFY(pause->isChecked());
        const double held = s()->cursor();
        QVERIFY2(held > 0.5, qPrintable(QString::number(held)));
        QCOMPARE(s()->startMarker(), 0.4);
        QTest::qWait(200);
        QCOMPARE(s()->cursor(), held);
        pause->trigger();
        QTRY_VERIFY(s()->isPlaying());
        QVERIFY(!s()->isPaused());
        QVERIFY(!pause->isChecked());
        QVERIFY2(s()->position() >= held - 0.01, qPrintable(QString::number(s()->position())));
        QCOMPARE(s()->startMarker(), 0.4);
        // Play (Space) continues as well.
        pause->trigger();
        QTRY_VERIFY(s()->isPaused());
        const double held2 = s()->cursor();
        s()->togglePlay();
        QTRY_VERIFY(s()->isPlaying());
        QVERIFY2(s()->position() >= held2 - 0.01, qPrintable(QString::number(s()->position())));
        pause->trigger();
        QTRY_VERIFY(s()->isPaused());
        QCOMPARE(s()->startMarker(), 0.4);
        m_win->findChild<QAction *>("Stop")->trigger();
        QCOMPARE(s()->cursor(), 0.4);
        QVERIFY(!s()->isPaused());
        QVERIFY(!pause->isChecked());
        QVERIFY(std::isnan(s()->startMarker()));
    }

    // The same in the Multitrack: a restart while playing keeps where it
    // began, Pause holds the playhead, Stop goes back.
    void returnOnStopInTheMultitrack() {
        p2transReturnOnStop(true);
        multitrackWithClip();
        pr()->setCursor(1.2);
        s()->play();
        QTest::qWait(150);
        if (!s()->isPlaying())
            QSKIP("no audio output here");
        pr()->setCursor(2.0);
        QTest::qWait(150);
        QVERIFY(s()->isPlaying());
        QCOMPARE(s()->startMarker(), 1.2);
        auto *pause = m_win->findChild<QAction *>("Pause");
        pause->trigger();
        QTRY_VERIFY(s()->isPaused());
        const double held = pr()->cursor();
        QVERIFY2(held > 2.0, qPrintable(QString::number(held)));
        pause->trigger();
        QTRY_VERIFY(s()->isPlaying());
        QVERIFY2(s()->position() >= held - 0.01, qPrintable(QString::number(s()->position())));
        m_win->findChild<QAction *>("Stop")->trigger();
        QTRY_VERIFY(!s()->isPlaying());
        QCOMPARE(pr()->cursor(), 1.2);
        // Off: where playback reached.
        p2transReturnOnStop(false);
        s()->play();
        QTest::qWait(300);
        m_win->findChild<QAction *>("Stop")->trigger();
        QTRY_VERIFY(!s()->isPlaying());
        QVERIFY2(pr()->cursor() > 1.3, qPrintable(QString::number(pr()->cursor())));
    }

    // Recording onto tracks plays from the playhead, where it began: Stop
    // goes back there with Return to Start on Stop.
    void returnOnStopAfterRecordingTracks() {
        p2transReturnOnStop(true);
        multitrackWithClip();
        m_win->multitrack()->headers()->header(1)->armButton()->click();
        pr()->setCursor(4.0);
        s()->record();
        QTest::qWait(300);
        if (!s()->isRecording())
            QSKIP("nothing records here");
        QTest::qWait(200);
        s()->stop();
        QTRY_VERIFY(!s()->isRecording());
        QCOMPARE(pr()->cursor(), 4.0);
    }

    // Undo steps are named as upstream names them (so its translations
    // reach the Edit menu and the History panel too).
    void undoLabelsAreUpstreams() {
        s()->clearSelection();
        s()->insertSilence(0.5);
        QCOMPARE(s()->undoLabel(), QStringLiteral("Insert silence"));
        multitrackWithClip();
        const quint64 clip = pr()->clips()[0].id;
        pr()->setClipMuted(clip, true);
        pr()->setClipMuted(clip, false);
        QCOMPARE(s()->undoLabel(), QStringLiteral("Mute clip"));
        pr()->setClipLocked(clip, true);
        QCOMPARE(s()->undoLabel(), QStringLiteral("Lock clip"));
        pr()->quickFade(clip, true, true);
        pr()->quickFade(clip, true, false);
        QCOMPARE(s()->undoLabel(), QStringLiteral("Fade in"));
        pr()->renameClip(clip, QStringLiteral("Take"));
        QCOMPARE(s()->undoLabel(), QStringLiteral("Clip properties"));
        pr()->renameTrack(pr()->tracks()[0].id, QStringLiteral("Lead"));
        QCOMPARE(s()->undoLabel(), QStringLiteral("Track settings"));
        pr()->addTrack(true);
        QCOMPARE(s()->undoLabel(), QStringLiteral("Add track"));
        // The Edit menu shows it through the translation.
        QAction *undo = nullptr;
        for (QAction *x : m_win->findChildren<QAction *>())
            if (x->property("af2Cmd").toString() == QLatin1String("Undo"))
                undo = x;
        QVERIFY(undo);
        QTRY_COMPARE(undo->text(), QStringLiteral("Undo Add track"));
    }
    // --- end p2-trans

    // --- step2-open: opening in the background
    // A long 48 kHz stereo WAV, written in big blocks (quiet but not silent).
    static bool writeLongWav(const QString &path, int secs) {
        QFile f(path);
        if (!f.open(QIODevice::WriteOnly))
            return false;
        const quint32 rate = 48000, frames = rate * static_cast<quint32>(secs), dataBytes = frames * 4;
        QByteArray head;
        QDataStream out(&head, QIODevice::WriteOnly);
        out.setByteOrder(QDataStream::LittleEndian);
        out.writeRawData("RIFF", 4);
        out << quint32(36 + dataBytes);
        out.writeRawData("WAVEfmt ", 8);
        out << quint32(16) << quint16(1) << quint16(2) << rate << rate * 4 << quint16(4) << quint16(16);
        out.writeRawData("data", 4);
        out << dataBytes;
        f.write(head);
        QByteArray block(rate * 4, '\0');
        for (quint32 i = 0; i < rate; ++i)
            reinterpret_cast<qint16 *>(block.data())[2 * i] = static_cast<qint16>((i % 96) * 40 - 1900);
        for (int k = 0; k < secs; ++k)
            if (f.write(block) != block.size())
                return false;
        return true;
    }

    // A long file dropped on the window is read in the background: the
    // drop returns at once, the window goes on, the file lands in front.
    void openLongFileInBackground() {
        const QString big = m_dir.filePath("long.wav");
        QVERIFY(writeLongWav(big, 300));
        const int before = s()->documentCount();
        QSignalSpy finished(s(), &Session::loadFinished);
        QMimeData mime;
        mime.setUrls({QUrl::fromLocalFile(big)});
        auto enter = dragEvent<QDragEnterEvent>(QPointF(50, 50), &mime);
        QApplication::sendEvent(m_win, &enter);
        QVERIFY(enter.isAccepted());
        auto drop = dragEvent<QDropEvent>(QPointF(50, 50), &mime);
        QElapsedTimer t;
        t.start();
        QApplication::sendEvent(m_win, &drop);
        QVERIFY2(t.elapsed() < 150, qPrintable(QString::number(t.elapsed())));
        QCOMPARE(s()->documentCount(), before);
        QCOMPARE(s()->loading(), QStringList{"long.wav"});
        // Opening it again while it is read does nothing more.
        const quint64 id = s()->loadAsync(big);
        QVERIFY(id != 0);
        QCOMPARE(s()->loadAsync(big), id);
        QCOMPARE(s()->loading().size(), 1);
        const rust::Vec<af2::JobInfo> jobs = af2::jobs_list(); // in the Tasks view
        QVERIFY(std::any_of(jobs.begin(), jobs.end(), [id](const af2::JobInfo &j) { return j.id == id; }));
        // The window keeps handling events while it is read.
        int ticks = 0;
        QTimer beat;
        connect(&beat, &QTimer::timeout, [&ticks] { ++ticks; });
        beat.start(5);
        QTRY_VERIFY_WITH_TIMEOUT(s()->documentCount() == before + 1, 30000);
        QVERIFY(ticks > 0);
        QCOMPARE(finished.size(), 1);
        QVERIFY(finished[0][1].toBool());
        QCOMPARE(QFileInfo(s()->path()).fileName(), QString("long.wav"));
        QVERIFY(std::abs(s()->duration() - 300.0) < kEps);
        QVERIFY(s()->loading().isEmpty());
        // Open now: it just comes forward.
        s()->setCurrentIndex(0);
        m_win->openFileInBackground(big);
        QCOMPARE(QFileInfo(s()->path()).fileName(), QString("long.wav"));
        QCOMPARE(s()->documentCount(), before + 1);
    }

    // A file that cannot be read says what the open in the foreground says;
    // a cancelled one opens nothing.
    void openInBackgroundFailsAndCancels() {
        const QString junk = m_dir.filePath("junk.wav");
        {
            QFile f(junk);
            QVERIFY(f.open(QIODevice::WriteOnly));
            f.write("not audio at all, not even close");
        }
        QString syncError;
        QVERIFY(!s()->load(junk, &syncError));
        QSignalSpy finished(s(), &Session::loadFinished);
        const int before = s()->documentCount();
        m_win->openFileInBackground(junk);
        QTRY_VERIFY_WITH_TIMEOUT(!finished.isEmpty(), 10000);
        QVERIFY(!finished[0][1].toBool() && !finished[0][2].toBool());
        // (ffmpeg's words, when it tried too, carry an address that differs a run)
        const QRegularExpression address(QStringLiteral("0x[0-9a-f]+"));
        QCOMPARE(finished[0][3].toString().remove(address), QString(syncError).remove(address));
        QCOMPARE(s()->documentCount(), before);
        QMessageBox *box = nullptr;
        QTRY_VERIFY((box = m_win->findChild<QMessageBox *>()) != nullptr);
        QVERIFY(box->text().contains(QFileInfo(junk).fileName() + " could not be opened."));
        box->close();

        const QString big = m_dir.filePath("cancelled.wav");
        QVERIFY(writeLongWav(big, 120));
        finished.clear();
        const quint64 id = s()->loadAsync(big);
        QVERIFY(id != 0);
        af2::job_cancel(id);
        QTRY_VERIFY_WITH_TIMEOUT(!finished.isEmpty(), 10000);
        QVERIFY(!finished[0][1].toBool() && finished[0][2].toBool());
        QVERIFY(s()->loading().isEmpty());
        QTest::qWait(500);
        QCOMPARE(s()->documentCount(), before);
    }
    // --- end step2-open
    // --- step2-stems: a step that fails or is cancelled leaves the panel usable
    void stemsPanelRecoversFromAFailedOrCancelledStep() {
        m_win->findChild<QAction *>("Effect:af2:stems")->trigger();
        auto *panel = m_win->findChild<StemsPanel *>();
        QVERIFY(panel);
        auto *separate = panel->findChild<QPushButton *>("StemsSeparate");
        auto *cancel = panel->findChild<QPushButton *>("StemsCancel");
        auto *status = panel->findChild<QLabel *>("StemsStatus");
        QVERIFY(separate && cancel && status);
        af2::Editor &ed = s()->editor();
        const bool canSeparate = separate->isEnabled();
        // A step that runs until cancelled: busy, with Cancel; Cancel ends it.
        ed.sep_test_job(1);
        QTRY_VERIFY(cancel->isVisible());
        QVERIFY(!separate->isVisible());
        QVERIFY(ed.sep_job_id() != 0);
        QTRY_VERIFY(status->text().contains("Testing"));
        cancel->click();
        QTRY_VERIFY_WITH_TIMEOUT(!ed.sep_status().busy, 5000);
        QTRY_VERIFY(separate->isVisible());
        QVERIFY(!cancel->isVisible());
        QCOMPARE(ed.sep_job_id(), uint64_t(0));
        // A step that panics: reported, and the panel comes back.
        ed.sep_test_job(0);
        QTRY_VERIFY_WITH_TIMEOUT(!ed.sep_status().busy, 5000);
        QTRY_VERIFY(separate->isVisible());
        QCOMPARE(separate->isEnabled(), canSeparate);
        // Cancel with a step queued behind another drops both.
        ed.sep_test_job(1);
        ed.sep_test_job(1);
        QTRY_VERIFY(cancel->isVisible());
        cancel->click();
        QTRY_VERIFY_WITH_TIMEOUT(separate->isVisible(), 5000);
        QVERIFY(!ed.sep_status().busy);
    }
    // --- end step2-stems
    // --- step2-jobs: the Tasks button, and quitting with tasks running
    void tasksButtonShowsRunningTasksAndCancels() {
        auto *btn = m_win->findChild<TasksButton *>("TasksButton");
        QVERIFY(btn);
        QTRY_VERIFY_WITH_TIMEOUT(af2::jobs_list().empty(), 15000);
        btn->poll();
        QVERIFY(!btn->isVisible());
        const quint64 id = af2::jobs_test_spawn(30000);
        btn->poll();
        QVERIFY(btn->isVisible());
        QVERIFY2(btn->text().contains("1 task"), qPrintable(btn->text()));
        btn->click();
        QFrame *popup = btn->popup();
        QVERIFY(popup && popup->isVisible());
        QWidget *row = nullptr;
        for (QWidget *w : popup->findChildren<QWidget *>("TaskRow"))
            if (w->property("jobId").toULongLong() == id)
                row = w;
        QVERIFY(row);
        QCOMPARE(row->findChild<QLabel *>("TaskLabel")->text(), QStringLiteral("Test task"));
        QTRY_VERIFY(row->findChild<QLabel *>("TaskStatus")->text().startsWith("Counting"));
        auto *bar = row->findChild<QProgressBar *>("TaskProgress");
        QVERIFY(bar && bar->maximum() == 1000);
        auto *cancel = row->findChild<QPushButton *>("TaskCancel");
        QVERIFY(cancel && cancel->isEnabled());
        cancel->click();
        QVERIFY(!cancel->isEnabled());
        QTRY_VERIFY_WITH_TIMEOUT(af2::jobs_list().empty(), 5000);
        btn->poll();
        QVERIFY(!btn->isVisible());
        QVERIFY(!popup->isVisible());
    }

    void quittingAsksAboutRunningTasks() {
        QTRY_VERIFY_WITH_TIMEOUT(af2::jobs_list().empty(), 15000);
        QApplication::setQuitOnLastWindowClosed(false);
        const quint64 id = af2::jobs_test_spawn(60000);
        auto running = [id] {
            for (const af2::JobInfo &j : af2::jobs_list())
                if (j.id == id)
                    return true;
            return false;
        };
        // Goes through `steps` as the windows show: a button name answers
        // the quit question with it; "progress" cancels the wait window.
        QStringList seen;
        auto drive = [&](QStringList steps) {
            auto *t = new QTimer(this);
            t->setInterval(30);
            connect(t, &QTimer::timeout, this, [this, t, steps, &seen]() mutable {
                if (steps.isEmpty()) {
                    t->deleteLater();
                    return;
                }
                if (steps.first() == QLatin1String("progress")) {
                    auto *dlg = m_win->findChild<QProgressDialog *>("QuitTasksProgress");
                    if (dlg && dlg->isVisible()) {
                        seen << steps.takeFirst();
                        dlg->findChild<QPushButton *>()->click(); // its Cancel
                    }
                    return;
                }
                auto *box = m_win->findChild<QMessageBox *>("QuitTasksBox");
                if (!box || !box->isVisible())
                    return;
                seen << box->text();
                box->findChild<QPushButton *>(steps.takeFirst())->click();
            });
            t->start();
        };
        // Don't Quit: the window stays and the task goes on.
        drive({"QuitTasksStay"});
        QVERIFY(!m_win->close());
        QVERIFY(m_win->isVisible());
        QVERIFY(running());
        QCOMPARE(seen.size(), 1);
        QVERIFY2(seen[0].contains("Test task") && seen[0].contains("1 task"), qPrintable(seen[0]));
        // Wait for Them, then the wait's Cancel: asked again; then Cancel
        // Them and Quit closes, the task stopped.
        seen.clear();
        drive({"QuitTasksWait", "progress", "QuitTasksCancel"});
        const bool closed = m_win->close();
        QApplication::setQuitOnLastWindowClosed(true);
        QCOMPARE(seen.size(), 3);
        QCOMPARE(seen[1], QStringLiteral("progress"));
        QVERIFY(closed);
        QVERIFY(!m_win->isVisible());
        QVERIFY(!running());
    }
    // --- end step2-jobs
    // --- p2-look: theme look details (src/chrome Skin, Hud; the Phase
    // Wheel's colours in the Visualizer)
    // With AF2QT_TEST_SHOTS set, a picture of the window in each theme.
    void lookThemeShots() {
        if (qEnvironmentVariable("AF2QT_TEST_SHOTS").isEmpty())
            QSKIP("AF2QT_TEST_SHOTS not set");
        const QString before = Theme::instance()->current();
        m_win->resize(1280, 800);
        QStringList names;
        for (const auto &e : Theme::instance()->list())
            names << e.name;
        names << QStringLiteral("Undercurrent") << QString::fromUtf8("Mall Pastel '95 Night (モール・パステル '95 ナイト)");
        for (const QString &name : std::as_const(names)) {
            QVERIFY(Theme::instance()->apply(name));
            QTest::qWait(300);
            QString n = name;
            n.replace(QRegularExpression("[^A-Za-z0-9]+"), "-");
            shot(qPrintable("look-" + n));
        }
        // Close-ups: the clock, a panel's corner, the editor's tab.
        for (const QString &name : {QString::fromUtf8("Mall Pastel '95 Night (モール・パステル '95 ナイト)"),
                                    QString::fromUtf8("Mall Pastel '95 (モール・パステル '95)"), QStringLiteral("Zero Point"),
                                    QStringLiteral("Analog")}) {
            QVERIFY(Theme::instance()->apply(name));
            QTest::qWait(300);
            QString n = name;
            n.replace(QRegularExpression("[^A-Za-z0-9]+"), "-");
            const QString d = qEnvironmentVariable("AF2QT_TEST_SHOTS");
            auto *clock = m_win->findChild<QLabel *>("Clock");
            clock->grab().scaled(clock->size() * 4).save(d + "/zoom-clock-" + n + ".png");
            auto *files = m_win->findChild<QDockWidget *>("FilesDock");
            const QRect g(files->mapTo(m_win, QPoint(0, 0)), files->size());
            m_win->grab(QRect(g.bottomRight() - QPoint(60, 40), QSize(80, 60))).scaled(QSize(320, 240)).save(d + "/zoom-corner-" + n + ".png");
            auto *tabs = m_win->findChild<QTabWidget *>("CenterTabs");
            const QRect t = tabs->tabBar()->tabRect(0).translated(tabs->tabBar()->mapTo(m_win, QPoint(0, 0)));
            m_win->grab(t.adjusted(-4, -4, 4, 4)).scaled((t.size() + QSize(8, 8)) * 3).save(d + "/zoom-tab-" + n + ".png");
        }
        // Each panel of a picture theme, to see the picture through it.
        QVERIFY(Theme::instance()->apply("Moonlight Aero"));
        const QString dir = qEnvironmentVariable("AF2QT_TEST_SHOTS");
        if (QWidget *b = m_win->findChild<QWidget *>("HudBackdrop"))
            b->grab().save(dir + "/backdrop-moonlight.png");
        QList<QPair<QString, QPixmap>> grabs;
        for (QDockWidget *d : m_win->findChildren<QDockWidget *>()) {
            d->show();
            d->raise();
            QTest::qWait(150);
            grabs << qMakePair(d->objectName(), m_win->grab(QRect(d->mapTo(m_win, QPoint(0, 0)), d->size())));
        }
        if (auto *tabs = m_win->findChild<QTabWidget *>("CenterTabs"))
            for (int i = 0; i < tabs->count(); ++i) {
                tabs->setCurrentIndex(i);
                QTest::qWait(150);
                grabs << qMakePair(tabs->tabText(i), m_win->grab(QRect(tabs->mapTo(m_win, QPoint(0, 0)), tabs->size())));
            }
        // All in one picture, each scaled into a cell.
        const QSize cell(400, 300);
        QImage sheet(cell.width() * 5, cell.height() * int((grabs.size() + 4) / 5), QImage::Format_RGB32);
        sheet.fill(Qt::black);
        {
            QPainter p(&sheet);
            for (int i = 0; i < grabs.size(); ++i) {
                const QRect r(QPoint((i % 5) * cell.width(), (i / 5) * cell.height()), cell);
                const QPixmap pm = grabs[i].second.scaled(cell - QSize(4, 18), Qt::KeepAspectRatio, Qt::SmoothTransformation);
                p.drawPixmap(r.topLeft() + QPoint(2, 16), pm);
                p.setPen(Qt::yellow);
                p.drawText(r.adjusted(2, 0, 0, 0), grabs[i].first);
            }
        }
        sheet.save(dir + "/panels-moonlight.png");
        for (const char *name : {"Moonlight Aero", "Undercurrent"}) {
            QVERIFY(Theme::instance()->apply(name));
            multitrackWithClip();
            QTest::qWait(300);
            shot(qPrintable(QStringLiteral("mt-%1").arg(QString(name).replace(' ', '-'))));
            key(Qt::Key_1, Qt::AltModifier);
            if (auto *tabs = m_win->findChild<QTabWidget *>("CenterTabs")) {
                tabs->setCurrentIndex(1);
                QTest::qWait(300);
                shot(qPrintable(QStringLiteral("mixer-%1").arg(QString(name).replace(' ', '-'))));
                tabs->setCurrentIndex(0);
            }
        }
        QVERIFY(Theme::instance()->apply(before));
    }

    // How much of `w` paints a solid ground of its own (0..1), its
    // children left out.
    static double solidShare(QWidget *w) {
        QImage img(w->size(), QImage::Format_ARGB32_Premultiplied);
        img.fill(Qt::transparent);
        w->render(&img, QPoint(), QRegion(), QWidget::RenderFlags());
        int solid = 0, n = 0;
        for (int y = 0; y < img.height(); y += 2)
            for (int x = 0; x < img.width(); x += 2, ++n)
                solid += qAlpha(img.pixel(x, y)) == 255;
        return n ? solid / double(n) : 0.0;
    }

    // A theme file in the user's themes folder carrying `pictures` in its
    // assets (each a solid colour, of the given size).
    static void writeLookTheme(const QString &file, QJsonObject theme, const QList<std::tuple<QString, QSize, QColor>> &pictures) {
        QJsonObject assets;
        for (const auto &[name, size, colour] : pictures) {
            QImage pic(size, QImage::Format_RGB32);
            pic.fill(colour);
            QByteArray png;
            QBuffer buf(&png);
            buf.open(QIODevice::WriteOnly);
            pic.save(&buf, "PNG");
            assets.insert(name, QString::fromLatin1("data:image/png;base64," + png.toBase64()));
        }
        theme.insert("assets", assets);
        const QString dirT = Theme::dataDir() + "/themes";
        QDir().mkpath(dirT);
        QFile f(dirT + "/" + file);
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write(QJsonDocument(theme).toJson());
    }

    void lookMixerShowsThePicture() {
        // On a picture theme the Mixer's strips stand on the glass, as
        // upstream's (it has no ground of its own); the editor keeps its.
        const QString before = Theme::instance()->current();
        QVERIFY(Theme::instance()->apply("Moonlight Aero"));
        auto *tabs = m_win->findChild<QTabWidget *>("CenterTabs");
        auto *mixer = m_win->findChild<MixerPanel *>();
        QVERIFY(tabs && mixer);
        tabs->setCurrentWidget(mixer);
        QApplication::processEvents();
        auto *scroll = mixer->findChild<QScrollArea *>();
        QVERIFY(scroll);
        QVERIFY2(solidShare(scroll->viewport()) < 0.1, "the Mixer paints no ground over the picture");
        QVERIFY2(solidShare(scroll->widget()) < 0.1, "nor do its strips' row");
        QVERIFY(Theme::instance()->apply("System"));
        QApplication::processEvents();
        QVERIFY2(solidShare(scroll->viewport()) > 0.9, "the System theme keeps the desktop's ground");
        QVERIFY(Theme::instance()->apply(before));
    }

    void lookColumnPicturesFromTheThemeFile() {
        // A theme file's own columns: `<columns>-capital`, `-shaft` and
        // `-base` pictures carried in its assets, drawn down both edges.
        const QString before = Theme::instance()->current();
        writeLookTheme("look-columns.af2theme",
                       QJsonObject{{"name", "Look Columns"}, {"columns", "lookcol"}, {"column_width", 30}, {"realistic", false}},
                       {{"lookcol-capital.png", QSize(30, 30), QColor(0, 200, 0)},
                        {"lookcol-shaft.png", QSize(30, 12), QColor(220, 0, 0)},
                        {"lookcol-base.png", QSize(30, 20), QColor(0, 0, 230)}});
        QVERIFY(Theme::instance()->apply("Look Columns"));
        QApplication::processEvents();
        auto *col = m_win->findChild<QWidget *>("SkinColumnLeft");
        QVERIFY(col && col->isVisible());
        QCOMPARE(col->width(), 30);
        const QImage img = col->grab().toImage();
        const int x = img.width() / 2;
        // Whatever bars run over its ends, the shaft fills the middle.
        QCOMPARE(img.pixelColor(x, img.height() / 2), QColor(220, 0, 0));
        int green = 0, blue = 0;
        for (int y = 0; y < img.height(); ++y) {
            green += img.pixelColor(x, y) == QColor(0, 200, 0);
            blue += img.pixelColor(x, y) == QColor(0, 0, 230);
        }
        QVERIFY2(green >= 20, "the capital at the top");
        QVERIFY2(blue >= 12, "the base at the foot");
        QVERIFY(m_win->findChild<QWidget *>("SkinColumnRight")->isVisible());
        QVERIFY(Theme::instance()->apply(before));
        QFile::remove(Theme::dataDir() + "/themes/look-columns.af2theme");
    }

    void lookMarkerLaneArtOnlyWhileEmpty() {
        // A marker theme's lane art (bold drawings) shows only while the
        // editor is empty, never under a waveform; a built-in theme's (the
        // Mall's sun) shows under it.
        const QString before = Theme::instance()->current();
        writeLookTheme("look-marker.af2theme",
                       QJsonObject{{"name", "Look Marker"}, {"chrome", "marker"}, {"lane_art", "lookart"}},
                       {{"lookart.png", QSize(64, 44), QColor(255, 0, 255)}});
        QVERIFY(Theme::instance()->apply("Look Marker"));
        QVERIFY(MarkerChrome::on());
        auto paint = [this](bool empty) {
            QImage img(wave()->size(), QImage::Format_ARGB32_Premultiplied);
            img.fill(Qt::black);
            QPainter p(&img);
            Skin::paintLaneArt(p, wave(), empty);
            p.end();
            int pink = 0;
            for (int y = 0; y < img.height(); y += 2)
                for (int x = 0; x < img.width(); x += 2) {
                    const QColor c = img.pixelColor(x, y);
                    pink += c.red() > 30 && c.blue() > 30 && c.green() < 10;
                }
            return pink;
        };
        QVERIFY2(paint(true) > 500, "drawn while the editor is empty");
        QCOMPARE(paint(false), 0);
        QVERIFY(Theme::instance()->apply(QString::fromUtf8("Mall Pastel '95 (モール・パステル '95)")));
        QVERIFY(!MarkerChrome::on());
        QImage img(wave()->size(), QImage::Format_ARGB32_Premultiplied);
        img.fill(Qt::black);
        {
            QPainter p(&img);
            Skin::paintLaneArt(p, wave(), false);
        }
        QVERIFY2(img != [&] { QImage b(img.size(), img.format()); b.fill(Qt::black); return b; }(),
                 "the Mall's sun under the waveform");
        QVERIFY(Theme::instance()->apply(before));
        QFile::remove(Theme::dataDir() + "/themes/look-marker.af2theme");
    }

    void lookHardShadowTabLightAndClockHalo() {
        // Mall Pastel '95: each panel's one-point hard shadow right and
        // below in the bevel's third colour, the light under the active
        // tab, and (Night, with its neon) the halo round the clock digits.
        const QString before = Theme::instance()->current();
        QVERIFY(Theme::instance()->apply(QString::fromUtf8("Mall Pastel '95 (モール・パステル '95)")));
        QTest::qWait(200);
        const QImage win = m_win->grab().toImage();
        const qreal dpr = win.devicePixelRatio();
        auto at = [&](QPoint p) { return win.pixelColor(QPointF(p * dpr).toPoint()); };
        int shadows = 0, docks = 0;
        for (QDockWidget *d : m_win->findChildren<QDockWidget *>()) {
            if (!d->isVisible() || d->isFloating())
                continue;
            ++docks;
            const QRect g(d->mapTo(m_win, QPoint(0, 0)), d->size());
            if (at(QPoint(g.right() + 1, g.center().y())) == QColor(93, 75, 134) &&
                at(QPoint(g.center().x(), g.bottom() + 1)) == QColor(93, 75, 134))
                ++shadows;
        }
        QVERIFY(docks > 2);
        QVERIFY2(shadows >= docks / 2, qPrintable(QStringLiteral("%1 of %2 panels with their shadow").arg(shadows).arg(docks)));
        // The light under the editor's tab: its accent added along the
        // tab's foot.
        auto *tabs = m_win->findChild<QTabWidget *>("CenterTabs");
        QVERIFY(tabs);
        const QRect tab = tabs->tabBar()->tabRect(tabs->currentIndex()).translated(tabs->tabBar()->mapTo(m_win, QPoint(0, 0)));
        const QColor foot = at(QPoint(tab.center().x(), tab.bottom() - 1));
        const QColor accent = Theme::instance()->lookColor("accent");
        const QColor plain = at(QPoint(tab.center().x(), tab.top() + 2));
        // The tab's own colour follows the live theme's hour, and the
        // light is a blend, so what is checked is that it is there: the
        // foot clearly brighter and more coloured than the tab's face.
        const int step = std::abs(foot.red() - plain.red()) + std::abs(foot.green() - plain.green()) +
                         std::abs(foot.blue() - plain.blue());
        QVERIFY2(step > 30 && foot.value() > plain.value() && foot.hsvSaturation() > plain.hsvSaturation(),
                 qPrintable(QStringLiteral("tab foot %1 over %2, accent %3").arg(foot.name(), plain.name(), accent.name())));
        // The clock: its face, and the halo only with the theme's neon.
        auto *clock = m_win->findChild<QLabel *>("Clock");
        QVERIFY(clock);
        auto halo = [clock](const QColor &face, const QColor &digits) {
            const QImage img = clock->grab().toImage();
            // Pixels a faint step from the face toward the digits: the
            // halo (and the letters' soft edges).
            int n = 0;
            for (int y = 0; y < img.height(); ++y)
                for (int x = 0; x < img.width(); ++x) {
                    const QColor c = img.pixelColor(x, y);
                    const double t = (c.greenF() - face.greenF()) / (digits.greenF() - face.greenF());
                    n += t > 0.1 && t < 0.3;
                }
            return std::pair{img.pixelColor(img.width() - 6, img.height() / 2), n};
        };
        const auto [dayFace, dayHalo] = halo(QColor(59, 42, 92), QColor(159, 240, 214));
        QCOMPARE(dayFace, QColor(59, 42, 92));
        QVERIFY(Theme::instance()->apply(QString::fromUtf8("Mall Pastel '95 Night (モール・パステル '95 ナイト)")));
        QTest::qWait(100);
        const auto [nightFace, nightHalo] = halo(QColor(11, 7, 24), QColor(159, 240, 214));
        QCOMPARE(nightFace, QColor(11, 7, 24));
        QVERIFY2(nightHalo > dayHalo * 3 / 2 + 10, qPrintable(QStringLiteral("halo %1 vs %2").arg(nightHalo).arg(dayHalo)));
        QVERIFY(Theme::instance()->apply(before));
    }

    void lookVisualizerTakesThePhaseWheelColours() {
        // The user's own Phase Wheel colours: kept in phase_wheel.json, the
        // wheel's dots run from one to the other, and the Visualizer's
        // Theme colors take them before the theme's accents.
        const QString before = Theme::instance()->current();
        QVERIFY(Theme::instance()->apply("Solar Flare"));
        PhaseColors::setUser({}, {});
        QCOMPARE(PhaseColors::low(), QColor(0xff, 0x2a, 0x2a));
        QCOMPARE(PhaseColors::ramp(PhaseColors::low(), PhaseColors::high(), 1.0), QColor(0xe0, 0x2a, 0xff));
        auto *viz = m_win->findChild<VisualizerPanel *>();
        auto *dock = m_win->findChild<QDockWidget *>("VisualizerDock");
        QVERIFY(viz && dock);
        dock->show();
        dock->raise();
        auto *scheme = viz->findChild<QComboBox *>("VizColors");
        QVERIFY(scheme);
        const int themeIndex = scheme->findData(QStringLiteral("theme"));
        QVERIFY(themeIndex >= 0);
        scheme->setCurrentIndex(themeIndex);
        auto greenShare = [viz] {
            QTest::qWait(400);
            const QImage img = viz->grab().toImage();
            int green = 0, coloured = 0;
            for (int y = 0; y < img.height(); y += 2)
                for (int x = 0; x < img.width(); x += 2) {
                    const QColor c = img.pixelColor(x, y);
                    if (c.hsvSaturation() < 120 || c.value() < 80)
                        continue;
                    ++coloured;
                    green += std::abs(c.hsvHue() - 120) < 30;
                }
            return coloured ? green / double(coloured) : 0.0;
        };
        const double themeGreen = greenShare();
        PhaseColors::setUser(QColor(0, 255, 0), QColor(0, 220, 40));
        QFile f(Theme::dataDir() + "/phase_wheel.json");
        QVERIFY(f.open(QIODevice::ReadOnly));
        const QJsonObject o = QJsonDocument::fromJson(f.readAll()).object();
        QCOMPARE(o.value("low").toArray(), (QJsonArray{0, 255, 0}));
        QCOMPARE(PhaseColors::low(), QColor(0, 255, 0));
        const double ownGreen = greenShare();
        QVERIFY2(ownGreen > 0.8 && ownGreen > themeGreen + 0.3,
                 qPrintable(QStringLiteral("green %1 (theme's %2)").arg(ownGreen).arg(themeGreen)));
        PhaseColors::setUser({}, {});
        QVERIFY(!PhaseColors::userLow().isValid());
        QVERIFY(Theme::instance()->apply(before));
    }
    // --- end p2-look
    // --- step3-mtpaint: the Multitrack's clip layer is kept until what it shows changes
    void multitrackClipLayerFollowsEdits() {
        multitrackWithClip();
        QTest::qWait(50); // the window settles
        MultitrackView *v = lanes();
        auto img = [v] { return v->grab().toImage(); };
        // What the kept layer shows is what drawing it afresh shows.
        auto matchesFresh = [&] {
            const QImage kept = img();
            v->invalidateClips();
            return kept == img();
        };
        const QImage before = img();
        const quint64 b0 = v->clipLayerBuilds();
        QCOMPARE(img(), before);
        QCOMPARE(v->clipLayerBuilds(), b0); // nothing changed: not drawn again

        // The playhead goes over the layer without drawing it again, and
        // only its strips are repainted on screen.
        Q_EMIT s()->positionChanged(5.0);
        QApplication::processEvents();
        Q_EMIT s()->positionChanged(7.0);
        QApplication::processEvents();
        const QImage withHead = img();
        QCOMPARE(v->clipLayerBuilds(), b0);
        QVERIFY(withHead != before);
        const QPoint o = v->mapTo(v->window(), QPoint(0, 0));
        // On screen (the window's backing store): the strip it left is clean.
        const QImage onScreen =
            v->screen()->grabWindow(v->window()->winId(), o.x(), o.y(), v->width(), v->height()).toImage();
        // (Only the strip it left: the HUD laser's spark moves with time.)
        if (!onScreen.isNull() && onScreen.size() == withHead.size()) {
            const QRect left(int(std::lround(v->timeToX(5.0))) - 18, 0, 36, v->height());
            QCOMPARE(onScreen.copy(left).convertToFormat(QImage::Format_RGB32),
                     withHead.copy(left).convertToFormat(QImage::Format_RGB32));
        }
        Q_EMIT s()->playingChanged(false);
        QCOMPARE(img(), before);
        QCOMPARE(v->clipLayerBuilds(), b0);

        // A clip moved: drawn again, where it now is.
        const double start0 = pr()->clips().value(0).start;
        drag(v, at(2.0, 0), at(4.0, 0));
        QVERIFY(pr()->clips().value(0).start > start0 + 1.5);
        QVERIFY(img() != before);
        quint64 b = v->clipLayerBuilds();
        QVERIFY(b > b0);
        QVERIFY(matchesFresh());

        // Trimmed (its right end pulled in a second).
        const MtClip c = pr()->clips().value(0);
        QImage last = img();
        drag(v, at(c.end() - 0.02, 0), at(c.end() - 1.0, 0));
        QVERIFY(pr()->clips().value(0).length < c.length - 0.5);
        QVERIFY(img() != last);
        QVERIFY(v->clipLayerBuilds() > b);
        QVERIFY(matchesFresh());

        // Zoom and scroll in time.
        for (auto range : {std::pair{0.0, 20.0}, std::pair{2.0, 12.0}}) {
            b = v->clipLayerBuilds();
            last = img();
            m_win->multitrack()->timeView()->setRange(range.first, range.second);
            QApplication::processEvents();
            QVERIFY(img() != last);
            QVERIFY(v->clipLayerBuilds() > b);
            QVERIFY(matchesFresh());
        }

        // The selection, the tool (its handles) and the track height.
        pr()->selectClip(-1);
        QVERIFY(matchesFresh());
        last = img();
        v->setTool(MultitrackView::Razor);
        QVERIFY(img() != last);
        QVERIFY(matchesFresh());
        v->setTool(MultitrackView::Move);
        last = img();
        pr()->setHeight(pr()->tracks().value(0).id, 200);
        QVERIFY(img() != last);
        QVERIFY(matchesFresh());
    }
    // --- end step3-mtpaint
    // --- p2-plug: native plug-ins' panels (shading, keys) and native
    // instruments' windows (upstream plugin_editor.rs, native_plugins.rs)

    // The native libraries given for the run (AF2QT_NATIVE_PLUGIN, the
    // Drive example; AF2QT_NATIVE_INSTRUMENT, the Poly Synth example), in a
    // plug-ins folder of their own; their ids by name ("" when not given).
    QHash<QString, QString> plugNative(const QString &folder) {
        QHash<QString, QString> ids;
        const QString data = m_dir.filePath(folder);
        QDir().mkpath(data + "/plugins");
        bool any = false;
        for (const char *var : {"AF2QT_NATIVE_PLUGIN", "AF2QT_NATIVE_INSTRUMENT"}) {
            const QString lib = qEnvironmentVariable(var);
            if (!lib.isEmpty()) {
                QFile::copy(lib, data + "/plugins/" + QFileInfo(lib).fileName());
                any = true;
            }
        }
        if (!any)
            return ids;
        const QByteArray d = data.toUtf8();
        af2::native_init(rust::Str(d.constData(), static_cast<size_t>(d.size())));
        for (const af2::PluginEntry &p : af2::plugin_list())
            if (QString::fromUtf8(p.format.data(), p.format.size()) == "Native")
                ids.insert(QString::fromUtf8(p.name.data(), p.name.size()), QString::fromUtf8(p.id.data(), p.id.size()));
        return ids;
    }

    // A mesh is shaded as egui shades it: each corner its own colour,
    // blended across the triangle; two triangles that share an edge leave
    // no seam and no double cover.
    void plugMeshShadedSmooth() {
        rust::Vec<af2::PeOp> ops;
        af2::PeOp mesh{};
        mesh.kind = 3;
        // A triangle red, green, blue; then a half-white square of two.
        for (float v : {0.f, 0.f, 100.f, 0.f, 0.f, 100.f, 110.f, 0.f, 150.f, 0.f, 150.f, 40.f, 110.f, 40.f})
            mesh.f.push_back(v);
        for (quint32 c : {0xFFFF0000u, 0xFF00FF00u, 0xFF0000FFu, 0x80FFFFFFu, 0x80FFFFFFu, 0x80FFFFFFu, 0x80FFFFFFu})
            mesh.colors.push_back(c);
        for (quint32 i : {0u, 1u, 2u, 3u, 4u, 5u, 3u, 5u, 6u})
            mesh.indices.push_back(i);
        ops.push_back(std::move(mesh));
        QImage img(160, 110, QImage::Format_ARGB32);
        img.fill(Qt::black);
        QHash<quint32, QImage> images;
        {
            QPainter p(&img);
            PluginEditorView::paintOps(p, ops, QPointF(0, 0), 1.0, images);
        }
        img.save(QStringLiteral("/tmp/claude-1000/s/007031503752/scratchpad/plug/mesh-test.png"));
        auto near = [](QColor c, int r, int g, int b) {
            return std::abs(c.red() - r) < 24 && std::abs(c.green() - g) < 24 && std::abs(c.blue() - b) < 24;
        };
        QVERIFY(near(img.pixelColor(2, 2), 255, 0, 0));
        QVERIFY(near(img.pixelColor(95, 2), 0, 255, 0));
        QVERIFY(near(img.pixelColor(2, 95), 0, 0, 255));
        // Between red and green: both, not one flat colour.
        const QColor mid = img.pixelColor(50, 1);
        QVERIFY2(mid.red() > 90 && mid.green() > 90 && mid.blue() < 20, qPrintable(mid.name()));
        QVERIFY(img.pixelColor(33, 33) != img.pixelColor(10, 10));
        // Outside the triangle: untouched.
        QCOMPARE(img.pixelColor(80, 80), QColor(Qt::black));
        // The square: one even grey, its diagonal too.
        const QColor grey = img.pixelColor(115, 35);
        QVERIFY(near(grey, 128, 128, 128));
        for (int k = 1; k < 39; ++k)
            QVERIFY2(img.pixelColor(110 + k, k) == grey, qPrintable(QStringLiteral("seam at %1").arg(k)));
    }

    // The panel hears Shift, Ctrl and Alt as they go down and up while the
    // pointer is over it (a frame each), and the keys go on to the app.
    void plugPanelHearsModifierKeys() {
        multitrackWithClip();
        const auto ids = plugNative("plug-keys");
        const QString id = ids.value("Drive");
        if (id.isEmpty())
            QSKIP("AF2QT_NATIVE_PLUGIN (the Drive example) is not set");
        const quint64 t = pr()->tracks()[0].id;
        auto *rack = m_win->findChild<RackPanel *>();
        rack->setTarget(0);
        const int at = rack->addEffect(id, false);
        QVERIFY(at >= 0);
        PluginControlsDialog dlg(s(), pr(), 0, t, at, "Native", m_win);
        dlg.resize(500, 400);
        dlg.show();
        QVERIFY(QTest::qWaitForWindowExposed(&dlg));
        auto *view = dlg.findChild<PluginEditorView *>();
        QVERIFY(view);
        QCOMPARE(view->focusPolicy(), Qt::ClickFocus);
        {
            const QPointF c = view->rect().center();
            QMouseEvent move(QEvent::MouseMove, c, view->mapToGlobal(c), Qt::NoButton, Qt::NoButton, Qt::NoModifier);
            QApplication::sendEvent(view, &move);
        }
        QTest::qWait(50);
        constexpr quint32 kShift = 1 << 6, kCtrl = 1 << 7, kAlt = 1 << 8, kHover = 1;
        QVERIFY(view->lastFlags() & kHover);
        QVERIFY(!(view->lastFlags() & kShift));
        // The focus somewhere else in the window: the panel still hears it.
        auto *close = dlg.findChild<QDialogButtonBox *>()->button(QDialogButtonBox::Close);
        close->setFocus();
        for (auto [key, flag] : {std::pair{Qt::Key_Shift, kShift}, std::pair{Qt::Key_Control, kCtrl},
                                 std::pair{Qt::Key_Alt, kAlt}}) {
            int frames = view->frames();
            QTest::keyPress(close, key);
            QTRY_VERIFY(view->frames() > frames);
            QVERIFY(view->lastFlags() & flag);
            frames = view->frames();
            QTest::keyRelease(close, key);
            QTRY_VERIFY(view->frames() > frames);
            QVERIFY(!(view->lastFlags() & flag));
        }
        // Other keys are not the panel's: with it focused they go on to the
        // window (Escape closes the dialog, as anywhere else in it).
        view->setFocus();
        QTest::keyClick(view, Qt::Key_Escape);
        QTRY_VERIFY(!dlg.isVisible());
        // Away from the panel: no frames for keys.
        dlg.show();
        QVERIFY(QTest::qWaitForWindowExposed(&dlg));
        QTest::mouseMove(close, close->rect().center());
        QEvent leave(QEvent::Leave);
        QApplication::sendEvent(view, &leave);
        QTest::qWait(50);
        const int frames = view->frames();
        QTest::keyPress(close, Qt::Key_Shift);
        QTest::keyRelease(close, Qt::Key_Shift);
        QTest::qWait(50);
        QCOMPARE(view->frames(), frames);
        dlg.grab().save(QStringLiteral("/tmp/claude-1000/s/007031503752/scratchpad/plug/drive-panel.png"));
    }

    // A native instrument opens AudiForm's window from the track header's
    // instrument button and the track menu's Show Instrument Window: its
    // own panel (or its controls), one window per track that closes with
    // the instrument; a missing one says so and opens nothing.
    void plugNativeInstrumentWindowOpens() {
        key(Qt::Key_2, Qt::AltModifier);
        QVERIFY(s()->isMultitrack());
        const quint64 t = pr()->addMidiTrack();
        QApplication::processEvents();
        auto windows = [] {
            QList<QDialog *> out;
            for (QWidget *w : QApplication::topLevelWidgets())
                if (w->objectName() == "NativeInstrumentWindow" && w->isVisible())
                    out << static_cast<QDialog *>(w);
            return out;
        };
        // Not in the folder.
        QVERIFY(s()->editor().mt_set_instrument_plugin(t, "native:com.example.gone"));
        pr()->notifyEdited();
        QSignalSpy said(pr(), &Project::message);
        TrackHeader::openInstrumentWindow(pr(), t, "MIDI");
        QCOMPARE(said.size(), 1);
        QVERIFY(said[0][0].toString().contains("not in the plug-ins folder"));
        QVERIFY(windows().isEmpty());
        const auto ids = plugNative("plug-inst");
        if (ids.isEmpty())
            QSKIP("AF2QT_NATIVE_PLUGIN / AF2QT_NATIVE_INSTRUMENT are not set");
        // A plug-in with a panel of its own (Drive, played as the
        // instrument here): the window draws it.
        if (const QString drive = ids.value("Drive"); !drive.isEmpty()) {
            const QByteArray b = drive.toUtf8();
            QVERIFY(s()->editor().mt_set_instrument_plugin(t, rust::Str(b.constData(), static_cast<size_t>(b.size()))));
            pr()->notifyEdited();
            QApplication::processEvents();
            // The header's instrument button.
            TrackHeader *head = nullptr;
            for (TrackHeader *h : m_win->findChildren<TrackHeader *>())
                if (h->trackId() == t)
                    head = h;
            QVERIFY(head);
            QPushButton *button = nullptr;
            for (QPushButton *pb : head->findChildren<QPushButton *>())
                if (pb->toolTip() == "The instrument that plays its notes")
                    button = pb;
            QVERIFY(button);
            button->click();
            QTRY_COMPARE(windows().size(), 1);
            QDialog *win = windows()[0];
            QVERIFY(win->windowTitle().endsWith(": Drive"));
            QVERIFY(QTest::qWaitForWindowExposed(win));
            auto *view = win->findChild<PluginEditorView *>();
            QVERIFY(view);
            QTRY_VERIFY(view->frames() > 0);
            QVERIFY(win->findChild<QPushButton *>("GenericControls")); // without the "i"
            QVERIFY(!win->findChild<QComboBox *>("NativePresets"));
            QTest::qWait(100);
            win->grab().save(QStringLiteral("/tmp/claude-1000/s/007031503752/scratchpad/plug/instrument-panel.png"));
            // Again: the same window.
            TrackHeader::openInstrumentWindow(pr(), t, "MIDI");
            QApplication::processEvents();
            QCOMPARE(windows().size(), 1);
            QCOMPARE(windows()[0], win);
            // Its panel's knob moves the instrument (one undo step).
            const rust::Vec<float> size = s()->editor().pe_size(4, t, 0);
            QVERIFY(size.size() >= 2);
            const double k = std::min(view->width() / size[0], view->height() / size[1]);
            const QPointF o((view->width() - size[0] * k) / 2, (view->height() - size[1] * k) / 2);
            const QPoint knob = (o + QPointF(66, 122) * k).toPoint();
            const int steps = static_cast<int>(pr()->undoLabels().size());
            const double before = s()->editor().rack_plugin_face(4, t, 0).params[0].value;
            QTest::mouseMove(view, knob);
            QTest::qWait(30);
            QTest::mousePress(view, Qt::LeftButton, {}, knob);
            QTest::qWait(30);
            for (int i = 1; i <= 6; ++i) {
                QTest::mouseMove(view, knob - QPoint(0, i * 8));
                QTest::qWait(30);
            }
            QTest::mouseRelease(view, Qt::LeftButton, {}, knob - QPoint(0, 48));
            QTest::qWait(100);
            QApplication::processEvents();
            QCOMPARE(static_cast<int>(pr()->undoLabels().size()), steps + 1);
            bool moved = false;
            for (const af2::PluginParam &p : s()->editor().rack_plugin_face(4, t, 0).params)
                moved |= p.value != before;
            QVERIFY(moved || s()->editor().rack_plugin_face(4, t, 0).params[0].value != before);
            // The instrument goes: so does its window.
            QPointer<QDialog> gone = win;
            QVERIFY(s()->editor().mt_set_instrument_plugin(t, rust::Str()));
            pr()->notifyEdited();
            QTRY_VERIFY(!gone);
        }
        // An instrument without a panel of its own (Poly Synth): its
        // controls, from the track menu's Show Instrument Window.
        if (const QString synth = ids.value("Poly Synth"); !synth.isEmpty()) {
            const QByteArray b = synth.toUtf8();
            QVERIFY(s()->editor().mt_set_instrument_plugin(t, rust::Str(b.constData(), static_cast<size_t>(b.size()))));
            pr()->notifyEdited();
            QApplication::processEvents();
            QMenu menu;
            int row = -1;
            for (int i = 0; i < int(pr()->tracks().size()); ++i)
                if (pr()->tracks()[i].id == t)
                    row = i;
            TrackHeader::fillMenu(menu, pr(), pr()->tracks()[row], row, m_win);
            QAction *show = nullptr;
            for (QAction *a : menu.findChildren<QAction *>())
                if (a->text() == "Show Instrument Window")
                    show = a;
            QVERIFY(show);
            show->trigger();
            QTRY_COMPARE(windows().size(), 1);
            QDialog *win = windows()[0];
            QVERIFY(QTest::qWaitForWindowExposed(win));
            QVERIFY(!win->findChild<PluginEditorView *>());
            auto *face = win->findChild<PluginFace *>();
            QVERIFY(face && face->controlCount() > 0);
            QTest::qWait(100);
            win->grab().save(QStringLiteral("/tmp/claude-1000/s/007031503752/scratchpad/plug/instrument-controls.png"));
            win->close();
        }
    }
    // --- end p2-plug

    // --- p2-sess: a set-aside session dragged out of the Files panel as a
    // session clip, the Inspector's File Info, the .otio copy in Save
    // Session As (upstream linked.rs, inspector.rs, session_save.rs).
    // A 16-bit mono WAV with two cues and title / artist tags.
    static bool sessTaggedWav(const QString &path) {
        QByteArray fmt, data, cue, info;
        auto u32 = [](QByteArray &b, quint32 v) { b.append(reinterpret_cast<const char *>(&v), 4); };
        auto u16 = [](QByteArray &b, quint16 v) { b.append(reinterpret_cast<const char *>(&v), 2); };
        auto chunk = [&](QByteArray &out, const char *id, const QByteArray &body) {
            out.append(id, 4);
            u32(out, static_cast<quint32>(body.size()));
            out.append(body);
            if (body.size() % 2)
                out.append('\0');
        };
        u16(fmt, 1), u16(fmt, 1), u32(fmt, 8000), u32(fmt, 16000), u16(fmt, 2), u16(fmt, 16);
        data.fill('\0', 8000 * 2 * 2); // 2 s of silence
        u32(cue, 2);
        for (quint32 i = 0; i < 2; ++i) {
            u32(cue, i + 1), u32(cue, 0);
            cue.append("data", 4);
            u32(cue, 0), u32(cue, 0), u32(cue, 4000 * (i + 1));
        }
        info.append("INFO", 4);
        chunk(info, "INAM", QByteArray("Field Recording", 16));
        chunk(info, "IART", QByteArray("The Tester", 11));
        QByteArray body("WAVE");
        chunk(body, "fmt ", fmt);
        chunk(body, "data", data);
        chunk(body, "cue ", cue);
        chunk(body, "LIST", info);
        QByteArray file;
        chunk(file, "RIFF", body);
        QFile f(path);
        return f.open(QIODevice::WriteOnly) && f.write(file) == file.size();
    }

    static void sessShot(QWidget *w, const QString &name) {
        const QString dir = QStringLiteral("/tmp/claude-1000/s/007031503752/scratchpad/sess");
        if (QFileInfo(dir).isDir())
            w->grab().save(dir + QLatin1Char('/') + name + QStringLiteral(".png"));
    }

    void sessDragSetAsideSessionAsClip() {
        multitrackWithClip();
        QDir().mkpath(m_dir.filePath("aside"));
        QString err;
        QVERIFY2(pr()->save(m_dir.filePath("aside/Aside.audfrm"), &err), qPrintable(err));
        pr()->addTrack(false); // unsaved: the mix comes from the session as it is here
        pr()->newSession();
        QVERIFY2(pr()->save(m_dir.filePath("aside/Host.audfrm"), &err), qPrintable(err));
        QCOMPARE(pr()->sessionCount(), 2);
        QApplication::processEvents();
        // The set-aside row says it drags onto a track; the one in front not.
        auto *list = m_win->findChild<FilesPanel *>()->sessions();
        QCOMPARE(list->count(), 2);
        QVERIFY(list->item(1)->toolTip().contains(QStringLiteral("drag it onto a track")));
        QVERIFY(!list->item(0)->toolTip().contains(QStringLiteral("drag")));
        // Let go of on the lanes near the session start: it lands on 0.
        pr()->addTrack(false);
        m_win->multitrack()->timeView()->setRange(0, 10);
        QApplication::processEvents();
        auto drop = [&](double t, int row) {
            auto *mime = new QMimeData;
            mime->setData(kSessionMime, QByteArray::number(1));
            const QPointF p = at(t, row);
            auto enter = dragEvent<QDragEnterEvent>(p, mime);
            QApplication::sendEvent(lanes(), &enter);
            QVERIFY(enter.isAccepted());
            QDropEvent dropped(p, Qt::CopyAction, mime, Qt::LeftButton, {});
            QApplication::sendEvent(lanes(), &dropped);
            QVERIFY(dropped.isAccepted());
            delete mime;
        };
        const double nearStart = lanes()->xToTime(lanes()->timeToX(0.0) + 6.0); // 6 px in
        drop(nearStart, 0);
        QVERIFY(QTest::qWaitFor([&] { return pr()->clips().size() == 1; }, 20000));
        const MtClip c = pr()->clips()[0];
        QCOMPARE(c.name, QStringLiteral("Aside"));
        QVERIFY(std::abs(c.start) < kEps);
        QCOMPARE(c.track, 0);
        QVERIFY(SessionFiles::of(m_win)->isSessionClip(c.id));
        QCOMPARE(pr()->undoLabel(), QStringLiteral("Insert Session as Clip"));
        QCOMPARE(pr()->sessionCount(), 2); // it stays set aside
        QVERIFY(s()->isMultitrack());
        // A drop 3 px beside a clip's end lands on it (edges on by default).
        Snapping::setObjects(true);
        const double end = c.start + c.length;
        const double t = lanes()->xToTime(lanes()->timeToX(end) + 3.0);
        QCOMPARE(s()->editor().mt_drop_time(t, lanes()->snapTol(), lanes()->rulerStep(), true,
                                            lanes()->width() / 10.0),
                 end);
        pr()->undo();
        QVERIFY(pr()->clips().isEmpty());
    }

    void sessInspectorFileInfo() {
        const QString wav = m_dir.filePath("tagged.wav");
        QVERIFY(sessTaggedWav(wav));
        QVERIFY(m_win->openFile(wav));
        QVERIFY(QTest::qWaitFor([&] { return s()->path() == wav; }, 10000));
        auto *dock = m_win->findChild<QDockWidget *>("InspectorDock");
        dock->show();
        auto *ins = m_win->findChild<Inspector *>();
        QApplication::processEvents();
        auto *head = ins->findChild<QToolButton *>("InspectorSection:fileinfo");
        QVERIFY(head);
        QCOMPARE(head->text(), tr("FILE INFO"));
        QVERIFY(head->isChecked()); // open at first, as upstream's
        QStringList labels, values;
        for (QLabel *l : ins->findChildren<QLabel *>("InspectorFileInfoLabel"))
            labels << l->text();
        for (QLabel *l : ins->findChildren<QLabel *>("InspectorFileInfoValue"))
            values << l->text();
        QVERIFY2(labels.contains("Title") && labels.contains("Artist"), qPrintable(labels.join(',')));
        QVERIFY(values.contains("Field Recording") && values.contains("The Tester"));
        auto *found = ins->findChild<QLabel *>("InspectorFileInfoFound");
        QVERIFY(found);
        QCOMPARE(found->text(), QStringLiteral("From the file: 2 cues"));
        dock->setFloating(true);
        dock->resize(320, 460);
        QApplication::processEvents();
        sessShot(dock, "inspector-file-info");
        // A file with nothing to tell: no section.
        QVERIFY(m_win->openFile(m_wav));
        QVERIFY(QTest::qWaitFor([&] { return s()->path() == m_wav; }, 10000));
        QApplication::processEvents();
        QVERIFY(!ins->findChild<QToolButton *>("InspectorSection:fileinfo"));
        // Back to the tagged file, then the Multitrack: only in the Waveform view.
        for (int i = 0; i < s()->documentCount(); ++i)
            if (s()->documentPath(i) == wav)
                s()->setCurrentIndex(i);
        QApplication::processEvents();
        QVERIFY(ins->findChild<QToolButton *>("InspectorSection:fileinfo"));
        key(Qt::Key_2, Qt::AltModifier);
        QApplication::processEvents();
        QVERIFY(!ins->findChild<QToolButton *>("InspectorSection:fileinfo"));
    }

    void sessOtioInSaveSessionAs() {
        multitrackWithClip();
        QDir().mkpath(m_dir.filePath("otio"));
        const QString file = m_dir.filePath("otio/Show.audfrm");
        QString err;
        QVERIFY2(pr()->save(file, &err), qPrintable(err));
        pr()->addTrack(false);
        QVERIFY(pr()->isDirty());
        // File > Export's item: Save Session As with the .otio copy picked.
        bool seen = false;
        sessionsOnModal("SaveSessionAsDialog", [&](QDialog *d) {
            seen = true;
            auto *f = static_cast<QFileDialog *>(d);
            QCOMPARE(f->nameFilters().size(), 3);
            QCOMPARE(f->selectedNameFilter(), tr("OpenTimelineIO (*.otio), a copy"));
            QVERIFY(f->selectedFiles().value(0).endsWith("Show.otio"));
            sessShot(d, "save-session-as-otio");
            f->selectFile(m_dir.filePath("otio/Cut.otio"));
            d->accept();
        });
        auto *exp = m_win->findChild<QAction *>("ExportOtio");
        QVERIFY(exp);
        exp->trigger();
        QVERIFY(seen);
        QVERIFY(QFileInfo::exists(m_dir.filePath("otio/Cut.otio")));
        // A copy: the session keeps its own file and its unsaved changes.
        QCOMPARE(QFileInfo(pr()->path()).absoluteFilePath(), QFileInfo(file).absoluteFilePath());
        QVERIFY(pr()->isDirty());
        // Save Session As offers it among the session's own formats.
        QAction *saveAs = nullptr;
        // File > Save As: the session's, in the Multitrack (upstream's).
        QVERIFY(s()->isMultitrack());
        saveAs = m_win->findChild<QAction *>("SaveAs");
        QVERIFY(saveAs);
        seen = false;
        sessionsOnModal("SaveSessionAsDialog", [&](QDialog *d) {
            seen = true;
            auto *f = static_cast<QFileDialog *>(d);
            QCOMPARE(f->selectedNameFilter(), tr("Audiform session, audio in its folder (*.audfrm)"));
            QVERIFY(f->nameFilters().contains(tr("OpenTimelineIO (*.otio), a copy")));
            f->selectFile(m_dir.filePath("otio/Second.otio"));
            d->accept();
        });
        saveAs->trigger();
        QVERIFY(seen);
        QVERIFY(QFileInfo::exists(m_dir.filePath("otio/Second.otio")));
        QCOMPARE(QFileInfo(pr()->path()).absoluteFilePath(), QFileInfo(file).absoluteFilePath());
        QVERIFY(pr()->isDirty());
        // The session's own file still saves as before.
        seen = false;
        sessionsOnModal("SaveSessionAsDialog", [&](QDialog *d) {
            seen = true;
            static_cast<QFileDialog *>(d)->selectFile(m_dir.filePath("otio/Renamed.audfrm"));
            d->accept();
        });
        saveAs->trigger();
        QVERIFY(seen);
        QCOMPARE(QFileInfo(pr()->path()).absoluteFilePath(),
                 QFileInfo(m_dir.filePath("otio/Renamed.audfrm")).absoluteFilePath());
        QVERIFY(!pr()->isDirty());
    }
    // --- end p2-sess

    // --- p2-motion: theme motion and details (the sun's place, the
    // splashes' caustics, wind and title bend, Grey Desktop '95's rows and
    // disabled text). With AF2QT_TEST_SHOTS=<dir>, pictures go there.
    void motionLivePlaceInPreferences() {
        {
            PreferencesDialog dlg(s(), m_win);
            dlg.showPage(tr("Appearance"));
            dlg.resize(820, 900);
            dlg.show();
            QApplication::processEvents();
            auto *zone = dlg.findChild<QRadioButton *>("PrefLivePlaceZone");
            auto *coords = dlg.findChild<QRadioButton *>("PrefLivePlaceCoords");
            auto *lat = dlg.findChild<QDoubleSpinBox *>("PrefLiveLat");
            auto *lon = dlg.findChild<QDoubleSpinBox *>("PrefLiveLon");
            auto *today = dlg.findChild<QLabel *>("PrefLiveToday");
            QVERIFY(zone && coords && lat && lon && today);
            // The time zone's place by default, its coordinates ready to edit.
            QVERIFY(zone->isChecked() && !LiveTheme::place());
            QVERIFY(zone->text().startsWith(QStringLiteral("Follow the sun where my ")));
            QVERIFY(!lat->isVisible());
            QVERIFY(today->text().startsWith(QStringLiteral("Today there: ")));
            QCOMPARE(QPointF(lat->value(), lon->value()), QPointF(std::round(LiveTheme::zonePlace().x() * 100) / 100,
                                                                  std::round(LiveTheme::zonePlace().y() * 100) / 100));
            coords->setChecked(true);
            QVERIFY(lat->isVisible());
            lat->setValue(89.0);
            lon->setValue(0.0);
            QVERIFY(today->text().startsWith(QStringLiteral("Today there: the sun doesn't")));
            motionShot(dlg.grab().toImage(), "motion-prefs-live-themes");
            QVERIFY(dlg.apply());
        }
        QCOMPARE(LiveTheme::place(), std::optional<QPointF>(QPointF(89.0, 0.0)));
        const double north = LiveTheme::elevation();
        LiveTheme::setPlace(QPointF(-89.0, 0.0));
        const double south = LiveTheme::elevation();
        if (!qEnvironmentVariableIsSet("AF2_LIVE_ELEVATION"))
            QVERIFY(north != south); // the sun worked out at the place set
        LiveTheme::setPlace(QPointF(89.0, 0.0));
        {
            // Back as saved; the time zone's place again.
            PreferencesDialog dlg(s(), m_win);
            auto *coords = dlg.findChild<QRadioButton *>("PrefLivePlaceCoords");
            QVERIFY(coords->isChecked());
            QCOMPARE(dlg.findChild<QDoubleSpinBox *>("PrefLiveLat")->value(), 89.0);
            dlg.findChild<QRadioButton *>("PrefLivePlaceZone")->setChecked(true);
            QVERIFY(dlg.apply());
        }
        QVERIFY(!LiveTheme::place());
        QVERIFY(!QSettings().contains("prefs/livePlace"));
    }

    void motionSplashCausticsWindAndBend() {
        QVERIFY(Theme::instance()->apply(QStringLiteral("Undercurrent")));
        const QJsonObject look = Boot::currentLook();
        QVERIFY(look.value("caustics").toDouble() > 0);
        auto frame = [](const QJsonObject &l, double t) {
            QImage img(960, 600, QImage::Format_ARGB32_Premultiplied);
            img.fill(Qt::black);
            QPainter p(&img);
            Boot::paint(p, QRectF(img.rect()), l, t, 1.0);
            return img;
        };
        auto light = [](const QImage &img) {
            qint64 sum = 0;
            for (int y = 0; y < img.height(); y += 3)
                for (int x = 0; x < img.width(); x += 3)
                    sum += qGray(img.pixel(x, y));
            return sum;
        };
        QJsonObject still = look;
        still["caustics"] = 0.0;
        for (double t : {0.3, 1.0, 1.8, 2.5}) {
            const QImage with = frame(look, t);
            motionShot(with, QStringLiteral("motion-splash-undercurrent-%1").arg(int(t * 1000), 4, 10, QLatin1Char('0')).toUtf8());
            // Light playing through the water: brighter than without it.
            QVERIFY2(light(with) > light(frame(still, t)), "caustics add light");
        }
        // It moves with the splash.
        QVERIFY(frame(look, 1.0) != frame(look, 1.1));
        // None in Lite.
        Prefs::setVisualsMode(Prefs::VisualsLite);
        QCOMPARE(frame(look, 1.0), frame(still, 1.0));
        Prefs::setVisualsMode(Prefs::VisualsFull);

        // A title without a letter mask, bent smoothly while it rises.
        QJsonObject plain = look;
        plain["title_picture"] = "title-undercurrent";
        plain["caustics"] = 0.0;
        const QImage bent = frame(plain, 0.6), settled = frame(plain, 2.4);
        motionShot(bent, "motion-splash-title-bending");
        motionShot(settled, "motion-splash-title-settled");
        // No band seams: neighbouring rows of the title never jump apart.
        int worst = 0;
        for (int y = 200; y < 400; ++y) {
            int d = 0;
            for (int x = 280; x < 680; ++x)
                d += std::abs(qGray(settled.pixel(x, y)) - qGray(settled.pixel(x, y + 1)));
            worst = std::max(worst, d / 400);
        }
        QVERIFY2(worst < 60, QByteArray::number(worst));

        // Wind in a pop splash's picture (a theme file's), only out of Lite.
        QJsonObject pop{{"name", ""}, {"splash", "pop:none"}, {"picture", "moonlight"}, {"wind", 1.0}};
        QJsonObject calm = pop;
        calm["wind"] = 0.0;
        const QImage windy = frame(pop, 1.2);
        motionShot(windy, "motion-splash-pop-wind");
        QVERIFY(windy != frame(calm, 1.2));
        QVERIFY(frame(pop, 1.2) != frame(pop, 1.3));
        Prefs::setVisualsMode(Prefs::VisualsLite);
        QCOMPARE(frame(pop, 1.2), frame(calm, 1.2));
        Prefs::setVisualsMode(Prefs::VisualsFull);
    }

    void motionGreyDesktopRowsAndDisabledText() {
        const QString second = m_dir.filePath("second.wav");
        QVERIFY(writeWav(second, 8000, 1.0));
        QVERIFY(m_win->openFile(second));
        m_win->resize(1300, 800);
        QVERIFY(Theme::instance()->apply(QStringLiteral("Grey Desktop '95")));
        QApplication::processEvents();
        QTest::qWait(50);
        auto *files = m_win->findChild<FilesPanel *>()->list();
        files->setCurrentRow(1);
        QApplication::processEvents();
        QTest::qWait(20);
        motionShot(m_win->findChild<QDockWidget *>("FilesDock")->grab().toImage(), "motion-grey-files-list");
        // The picked row's own words white on navy, the other row's black.
        auto inks = [](QWidget *row) {
            const QImage img = row->grab().toImage();
            int white = 0, black = 0;
            for (int y = 0; y < img.height(); ++y)
                for (int x = 0; x < img.width(); ++x) { // the close button too
                    const QColor c = img.pixelColor(x, y);
                    white += c.lightness() > 230;
                    black += c.lightness() < 40;
                }
            return std::pair{white, black};
        };
        const auto [pw, pb] = inks(files->itemWidget(files->item(1)));
        const auto [uw, ub] = inks(files->itemWidget(files->item(0)));
        QVERIFY2(pw > 20 && pb == 0, QByteArray::number(pw) + " " + QByteArray::number(pb));
        QVERIFY2(ub > 20 && uw == 0, QByteArray::number(uw) + " " + QByteArray::number(ub));
        // Disabled text greyed as upstream's (black faded halfway to the face).
        QWidget box;
        box.setStyleSheet(QString());
        auto *lay = new QVBoxLayout(&box);
        auto *button = new QPushButton(QStringLiteral("Disabled Button"), &box);
        auto *check = new QCheckBox(QStringLiteral("Disabled Check"), &box);
        auto *label = new QLabel(QStringLiteral("Disabled Label"), &box);
        for (QWidget *w : {static_cast<QWidget *>(button), static_cast<QWidget *>(check), static_cast<QWidget *>(label)}) {
            lay->addWidget(w);
            w->setEnabled(false);
        }
        lay->addWidget(new QPushButton(QStringLiteral("Enabled Button"), &box));
        box.resize(240, 140);
        box.show();
        QApplication::processEvents();
        motionShot(box.grab().toImage(), "motion-grey-disabled");
        // The colour it is drawn in, and on screen no black words (inside
        // the bevel, whose dark edge is black) but grey ones. How dark the
        // greyest pixel gets depends on the fonts' antialiasing, so only
        // a loose range is asked of it.
        for (QWidget *w : {static_cast<QWidget *>(button), static_cast<QWidget *>(check), static_cast<QWidget *>(label)}) {
            const QPalette::ColorRole role = qobject_cast<QPushButton *>(w) ? QPalette::ButtonText : QPalette::WindowText;
            QCOMPARE(w->palette().color(QPalette::Disabled, role), QColor(96, 96, 96));
            const QImage img = w->grab().toImage();
            int darkest = 255, black = 0;
            for (int y = 3; y < img.height() - 3; ++y)
                for (int x = 3; x < img.width() - 3; ++x)
                    if (QColor c = img.pixelColor(x, y); c.red() == c.green() && c.green() == c.blue()) {
                        black += c.red() < 60;
                        if (c.red() >= 60)
                            darkest = std::min(darkest, c.red());
                    }
            if (qobject_cast<QCheckBox *>(w))
                black = 0; // its tick box has a black edge of its own
            QVERIFY2(black == 0 && darkest >= 88 && darkest < 200,
                     QByteArray(w->metaObject()->className()) + " darkest " + QByteArray::number(darkest) + " black " +
                         QByteArray::number(black));
        }
        QVERIFY(Theme::instance()->apply(QStringLiteral("Studio Lite")));
    }
    // --- end p2-motion

    // --- hdr: tracks moved by dragging their headers; volume and pan typed
    // into the headers' readouts (and the mixer's level)
    void hdrDragHeaderMovesTrack() {
        multitrackWithClip();
        pr()->addTrack(true);
        QApplication::processEvents();
        TrackHeaders *heads = m_win->multitrack()->headers();
        auto ids = [this] {
            QList<quint64> v;
            for (const MtTrack &t : pr()->tracks())
                v << t.id;
            return v;
        };
        const QList<quint64> start = ids();
        QVERIFY(start.size() >= 3);
        const int h0 = int(pr()->tracks()[0].height), h1 = int(pr()->tracks()[1].height);
        // A press and a move short of the drag distance: nothing moves.
        TrackHeader *first = heads->header(0);
        const QPoint grab(7, 20); // the empty strip between the colour tab and the name
        QTest::mousePress(first, Qt::LeftButton, {}, grab);
        QTest::mouseMove(first, grab + QPoint(0, 2));
        QVERIFY(!heads->moving());
        QTest::mouseRelease(first, Qt::LeftButton, {}, grab + QPoint(0, 2));
        QCOMPARE(ids(), start);
        // Dragged below the second track's middle: it lands after it.
        const QPoint drop(7, h0 + h1 * 3 / 4);
        QTest::mousePress(first, Qt::LeftButton, {}, grab);
        for (int i = 1; i <= 8; ++i)
            QTest::mouseMove(first, grab + (drop - grab) * i / 8);
        QVERIFY(heads->moving());
        QCOMPARE(heads->dropGap(), 2);
        auto *indicator = heads->findChild<QWidget *>("TrackMoveIndicator");
        QVERIFY(indicator && indicator->isVisible());
        shot("hdr-drag-indicator");
        if (const QString dir = qEnvironmentVariable("AF2QT_TEST_SHOTS"); !dir.isEmpty())
            heads->grab().save(dir + "/hdr-drag-indicator-column.png");
        QTest::mouseRelease(first, Qt::LeftButton, {}, drop);
        QVERIFY(!heads->moving());
        QVERIFY(!indicator->isVisible());
        QList<quint64> swapped = start;
        swapped.swapItemsAt(0, 1);
        QCOMPARE(ids(), swapped);
        QCOMPARE(s()->undoLabel(), QStringLiteral("Move track"));
        s()->undo();
        QCOMPARE(ids(), start);
        // By the name, the bus (last) to the top.
        TrackHeader *last = heads->header(int(start.size()) - 1);
        QLineEdit *name = last->findChildren<QLineEdit *>().value(0);
        QVERIFY(name && name->isReadOnly());
        const QPoint n0 = name->rect().center();
        const QPoint up = name->mapFromGlobal(heads->mapToGlobal(QPoint(20, 3)));
        QTest::mousePress(name, Qt::LeftButton, {}, n0);
        for (int i = 1; i <= 8; ++i)
            QTest::mouseMove(name, n0 + (up - n0) * i / 8);
        QCOMPARE(heads->dropGap(), 0);
        QTest::mouseRelease(name, Qt::LeftButton, {}, up);
        QCOMPARE(ids().first(), start.last());
        QCOMPARE(name->selectedText(), QString());
        s()->undo();
        QCOMPARE(ids(), start);
        // Escape drops a move.
        first = heads->header(0);
        QTest::mousePress(first, Qt::LeftButton, {}, grab);
        for (int i = 1; i <= 8; ++i)
            QTest::mouseMove(first, grab + (drop - grab) * i / 8);
        QVERIFY(heads->moving());
        QTest::keyClick(heads, Qt::Key_Escape);
        QVERIFY(!heads->moving());
        QTest::mouseRelease(first, Qt::LeftButton, {}, drop);
        QCOMPARE(ids(), start);
        // The keys still click.
        QTest::mouseClick(first->muteButton(), Qt::LeftButton);
        QVERIFY(pr()->tracks()[0].mute);
        QTest::mouseClick(first->soloButton(), Qt::LeftButton);
        QVERIFY(pr()->tracks()[0].solo);
        QCOMPARE(ids(), start);
    }

    void hdrTypeVolumeAndPan() {
        multitrackWithClip();
        TrackHeader *h = m_win->multitrack()->headers()->header(0);
        const quint64 id = pr()->tracks()[0].id;
        auto track = [this, id] {
            for (const MtTrack &t : pr()->tracks())
                if (t.id == id)
                    return t;
            return MtTrack{};
        };
        auto open = [](QWidget *host) {
            QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
            return host->findChild<QLineEdit *>("ValueEdit");
        };
        // Types `text` into the readout's edit and ends it with `end`.
        auto type = [&](QLabel *l, const QString &text, Qt::Key end = Qt::Key_Return) {
            QTest::mouseClick(l, Qt::LeftButton, {}, l->rect().center());
            QLineEdit *e = open(h);
            QVERIFY(e && e->isVisible());
            e->selectAll();
            QTest::keyClicks(e, text);
            QTest::keyClick(e, end);
            QApplication::processEvents();
            QVERIFY(!open(h));
        };
        QLabel *pan = h->panReadout(), *vol = h->volumeReadout();
        QVERIFY(pan->isVisible() && vol->isVisible());
        type(pan, "50");
        QCOMPARE(track().pan, 0.5f);
        QCOMPARE(pan->text(), QStringLiteral("R50"));
        QCOMPARE(s()->undoLabel(), QStringLiteral("Track settings"));
        type(pan, "L20");
        QCOMPARE(track().pan, -0.2f);
        QCOMPARE(pan->text(), QStringLiteral("L20"));
        type(pan, "C");
        QCOMPARE(track().pan, 0.0f);
        QCOMPARE(pan->text(), QStringLiteral("C"));
        type(pan, "R50");
        QCOMPARE(track().pan, 0.5f);
        type(pan, "-20");
        QCOMPARE(track().pan, -0.2f);
        type(pan, "R250"); // clamped
        QCOMPARE(track().pan, 1.0f);
        QCOMPARE(pan->text(), QStringLiteral("R100"));
        type(pan, "0");
        QCOMPARE(pan->text(), QStringLiteral("C"));
        // One undo step each.
        s()->undo();
        QCOMPARE(track().pan, 1.0f);
        s()->redo();
        // Escape leaves it; nonsense changes nothing.
        type(pan, "L40", Qt::Key_Escape);
        QCOMPARE(track().pan, 0.0f);
        type(pan, "left-ish");
        QCOMPARE(track().pan, 0.0f);
        type(vol, "-6");
        QCOMPARE(track().volumeDb, -6.0f);
        QCOMPARE(vol->text(), QStringLiteral("-6"));
        QCOMPARE(s()->undoLabel(), QStringLiteral("Track settings"));
        type(vol, "+3.5 dB");
        QCOMPARE(track().volumeDb, 3.5f);
        type(vol, "40"); // clamped to the dial's top
        QCOMPARE(track().volumeDb, 12.0f);
        type(vol, "-inf");
        QVERIFY(track().volumeDb <= -60.0f);
        QCOMPARE(vol->text(), QStringLiteral("-inf"));
        s()->undo();
        QCOMPARE(track().volumeDb, 12.0f);
        // Clicking elsewhere sets what was typed.
        QTest::mouseClick(vol, Qt::LeftButton, {}, vol->rect().center());
        QLineEdit *e = open(h);
        QVERIFY(e);
        e->setFocus();
        e->selectAll();
        QTest::keyClicks(e, "-3");
        if (const QString dir = qEnvironmentVariable("AF2QT_TEST_SHOTS"); !dir.isEmpty()) {
            m_win->multitrack()->headers()->grab().save(dir + "/hdr-inline-edit.png");
            shot("hdr-inline-edit-window");
        }
        e->clearFocus();
        QApplication::processEvents();
        QCOMPARE(track().volumeDb, -3.0f);
        // The mixer's level: a click types (a double-click is still 0 dB).
        auto *mixer = m_win->findChild<MixerPanel *>();
        m_win->centerTabs()->setCurrentWidget(mixer);
        QApplication::processEvents();
        QWidget *strip = mixer->strip(0);
        auto *level = strip->findChild<QLabel *>("MixerLevel");
        QVERIFY(level && level->isVisible());
        QTest::mouseClick(level, Qt::LeftButton, {}, level->rect().center());
        QTRY_VERIFY(open(strip));
        e = open(strip);
        e->selectAll();
        QTest::keyClicks(e, "-6");
        QTest::keyClick(e, Qt::Key_Return);
        QApplication::processEvents();
        QCOMPARE(track().volumeDb, -6.0f);
        QCOMPARE(s()->undoLabel(), QStringLiteral("Mixer"));
        QTest::mouseDClick(level, Qt::LeftButton, {}, level->rect().center());
        QTest::qWait(QApplication::doubleClickInterval() + 100);
        QVERIFY(!open(strip));
        QVERIFY(std::abs(track().volumeDb) < 0.2f);
    }
    // --- end hdr
};

QTEST_MAIN(GuiTests)
#include "gui_tests.moc"
