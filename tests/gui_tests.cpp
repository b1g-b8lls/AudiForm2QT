// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.
//
// GUI tests: the real MainWindow, driven with synthetic mouse, wheel and
// key events on the offscreen platform. No audio device is needed (the
// editor works without one).

#include <QAction>
#include <QComboBox>
#include <QDataStream>
#include <QFile>
#include <QFrame>
#include <QJsonObject>
#include <QCheckBox>
#include <QLabel>
#include <QListWidget>
#include <QTableWidget>
#include <QToolButton>
#include <QSignalSpy>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QTest>
#include <QWheelEvent>
#include <cmath>

#include "MainWindow.h"
#include "Session.h"
#include "dialogs/GenerateDialog.h"
#include "views/SpectralTools.h"
#include "views/SpectralView.h"
#include "views/TimeRuler.h"
#include "views/TimeView.h"
#include "views/WaveformEditor.h"
#include "views/WaveformView.h"
#include "widgets/FilesPanel.h"
#include "widgets/HistoryPanel.h"
#include "widgets/MarkersPanel.h"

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

    void key(int k, Qt::KeyboardModifiers mods = Qt::NoModifier) {
        QTest::keyClick(m_win, static_cast<Qt::Key>(k), mods);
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
    void initTestCase() {
        QStandardPaths::setTestModeEnabled(true); // keep settings out of the user's
        QVERIFY(m_dir.isValid());
        m_wav = m_dir.filePath("tone.wav");
        QVERIFY(writeWav(m_wav, 8000, 3.0));
    }

    void init() {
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
        QCOMPARE(list->item(1)->text(), QStringLiteral("Delete"));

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
        key(Qt::Key_Backslash);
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
        auto *ruler = m_win->findChild<TimeRuler *>();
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
        m_win->findChild<QAction *>(QStringLiteral("Tool%1").arg(int(SpectralTools::BoxSelect)))->trigger();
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

    void loadFailureKeepsTheFile() {
        QString error;
        QVERIFY(!s()->load(m_dir.filePath("missing.wav"), &error));
        QVERIFY(!error.isEmpty());
        QVERIFY(std::abs(s()->duration() - 3.0) < kEps);
    }
};

QTEST_MAIN(GuiTests)
#include "gui_tests.moc"
