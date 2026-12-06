// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.
#include <QApplication>
#include <QStandardPaths>
#include <QCommandLineParser>
#include <QTimer>

#include "MainWindow.h"
#include "Session.h"
#include "chrome/Boot.h"
#include "chrome/Jingles.h"
#include "chrome/Pointers.h"
#include "Brand.h"
#include "Translator.h"
#include "Prefs.h"
#include "dialogs/GuideDialog.h"
#include <QSettings>
#include <cmath>
#include <cstdlib> // --- step2-stems: _wputenv_s
#include "rust/cxx.h"
#include "af2_bridge_cxx/lib.h"

int main(int argc, char *argv[]) {
    // --- step2-stems: temporary files on the data disk (work/tmp), before
    // any thread starts: a separation's work files are many GB, too big for
    // a temporary folder held in memory.
    {
        const rust::String tmp = af2::jobs_temp_dir();
        if (!tmp.empty()) {
#ifdef Q_OS_WIN
            // Wide, so a folder name outside the ANSI code page survives.
            const std::wstring dir = QString::fromUtf8(tmp.data(), static_cast<qsizetype>(tmp.size())).toStdWString();
            _wputenv_s(L"TMP", dir.c_str());
            _wputenv_s(L"TEMP", dir.c_str());
#else
            qputenv("TMPDIR", QByteArray(tmp.data(), static_cast<qsizetype>(tmp.size())));
#endif
        }
    }
    // --- end step2-stems
    // Started again as a plug-in host or scanner (see af2-vst3): that
    // runs here, without a window, and never returns.
    {
        rust::Vec<rust::String> args;
        for (int i = 0; i < argc; ++i)
            args.push_back(rust::String(argv[i]));
        af2::plugin_main(std::move(args));
    }
    // --- step2-stems: work files a run that ended badly left behind
    af2::jobs_sweep();
    // --- end step2-stems
    // --- shell: Interface Size (Settings > Appearance), before the app exists
    if (qEnvironmentVariableIsEmpty("QT_SCALE_FACTOR")) {
        const double z = QSettings(QStringLiteral("AudiForm2QT"), QStringLiteral("AudiForm2QT"))
                             .value("prefs/uiScale", 1.0).toDouble();
        if (z >= 0.5 && z <= 3.0 && std::abs(z - 1.0) > 1e-3)
            qputenv("QT_SCALE_FACTOR", QByteArray::number(z));
    }
    // --- end shell
    QApplication app(argc, argv);
    QApplication::setApplicationName(QStringLiteral("AudiForm2QT"));
    QApplication::setOrganizationName(QStringLiteral("AudiForm2QT"));
    QApplication::setApplicationVersion(QStringLiteral(AF2QT_VERSION));
    QApplication::setDesktopFileName(QStringLiteral("audiform2qt"));
    QApplication::setWindowIcon(Brand::appIcon({})); // until the theme sets its own
    {
        const QByteArray data = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation).toUtf8();
        af2::plugins_init(rust::Str(data.constData(), static_cast<size_t>(data.size())));
        // --- fx: native (Rust) plug-ins, from <data>/plugins
        af2::native_init(rust::Str(data.constData(), static_cast<size_t>(data.size())));
        // --- end fx
        // AudiForm 2's languages, before any window is built.
        Translator::install(QString::fromUtf8(data));
    }

    QCommandLineParser parser;
    parser.setApplicationDescription(QApplication::translate("main", "Qt frontend for AudiForm 2"));
    parser.addHelpOption();
    parser.addVersionOption();
    parser.addPositionalArgument(QStringLiteral("files"), QApplication::translate("main", "Audio files to open."),
                                 QStringLiteral("[files...]"));
    QCommandLineOption screenshot(QStringLiteral("screenshot"),
                                  QApplication::translate("main", "Save a picture of the window to <path> and quit (for testing)."),
                                  QStringLiteral("path"));
    parser.addOption(screenshot);
    parser.process(app);

    Prefs::carryBackupsOn(); // --- shell: backups on, once, for old settings
    MainWindow window;
    window.show();
    // --- Start-up chrome (src/chrome): the theme's own pointers app-wide, and
    // the boot sequence or theme splash with its jingle (any key or click
    // skips it; none in a screenshot run).
    Pointers::install();
    Jingles::setScreenshotRun(parser.isSet(screenshot));
    Boot::start(&window, &window.session()->editor());
    // --- end start-up chrome
    // Unsaved sessions from a run that didn't quit cleanly.
    if (!parser.isSet(screenshot))
        QTimer::singleShot(0, &window, [&window] {
            window.offerRecovery();
            window.offerAf1();
            // --- shell: the first-run tour (upstream's guide.rs)
            if (GuideDialog::tourDue())
                GuideDialog::startTour(&window);
            // --- end shell
        });
    // --- step2-open: read in the background (the window shows at once),
    // except for a screenshot, which wants them there when it is taken.
    for (const QString &file : parser.positionalArguments()) {
        if (parser.isSet(screenshot))
            window.openFile(file);
        else
            window.openFileInBackground(file);
    }
    // --- end step2-open
    if (parser.isSet(screenshot)) {
        const QString out = parser.value(screenshot);
        QTimer::singleShot(800, &window, [&window, out] {
            const bool ok = window.grab().save(out);
            QApplication::exit(ok ? 0 : 1);
        });
    }
    // --- step2-jobs: however the app quits (a screenshot run, the session
    // ending), tasks still running are cancelled and given a moment to stop.
    QObject::connect(&app, &QCoreApplication::aboutToQuit, [] { af2::jobs_shutdown(5000); });
    // --- end step2-jobs
    return app.exec();
}
