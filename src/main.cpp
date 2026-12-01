// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.
#include <QApplication>
#include <QCommandLineParser>
#include <QTimer>

#include "MainWindow.h"

int main(int argc, char *argv[]) {
    QApplication app(argc, argv);
    QApplication::setApplicationName(QStringLiteral("AudiForm2QT"));
    QApplication::setOrganizationName(QStringLiteral("AudiForm2QT"));
    QApplication::setApplicationVersion(QStringLiteral(AF2QT_VERSION));
    QApplication::setDesktopFileName(QStringLiteral("audiform2qt"));

    QCommandLineParser parser;
    parser.setApplicationDescription(QApplication::translate("main", "Qt frontend for AudiForm 2"));
    parser.addHelpOption();
    parser.addVersionOption();
    parser.addPositionalArgument(QStringLiteral("file"), QApplication::translate("main", "Audio file to open."));
    QCommandLineOption screenshot(QStringLiteral("screenshot"),
                                  QApplication::translate("main", "Save a picture of the window to <path> and quit (for testing)."),
                                  QStringLiteral("path"));
    parser.addOption(screenshot);
    parser.process(app);

    MainWindow window;
    window.show();
    if (!parser.positionalArguments().isEmpty())
        window.openFile(parser.positionalArguments().constFirst());
    if (parser.isSet(screenshot)) {
        const QString out = parser.value(screenshot);
        QTimer::singleShot(800, &window, [&window, out] {
            const bool ok = window.grab().save(out);
            QApplication::exit(ok ? 0 : 1);
        });
    }
    return app.exec();
}
