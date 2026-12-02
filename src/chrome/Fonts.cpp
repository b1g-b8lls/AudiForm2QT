// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.
// After AudiForm 2's app/src/skin.rs (install_fonts, font_for,
// system_font, text_sizes), © The Audiform2 contributors,
// GPL-3.0-or-later.
#include "chrome/Fonts.h"

#include <QApplication>
#include <QFile>
#include <QFontDatabase>
#include <QStringList>

namespace Fonts {
namespace {

bool s_started = false;
QFont s_start;
bool s_changed = false;

void remember() {
    if (!s_started) {
        s_started = true;
        s_start = QApplication::font();
    }
}

// Upstream reads micross.ttf, then tahoma.ttf, from the Windows folder;
// here also the families the system's font list already has (Windows
// itself, or a Linux or macOS machine with the Microsoft fonts).
QString findSans95() {
    static bool looked = false;
    static QString found;
    if (looked)
        return found;
    looked = true;
    const QStringList families = QFontDatabase::families();
    for (const char *name : {"Microsoft Sans Serif", "Tahoma"})
        if (families.contains(QLatin1String(name), Qt::CaseInsensitive))
            return found = QLatin1String(name);
    for (const char *path : {"C:/Windows/Fonts/micross.ttf", "C:/Windows/Fonts/tahoma.ttf"}) {
        if (!QFile::exists(QLatin1String(path)))
            continue;
        const int id = QFontDatabase::addApplicationFont(QLatin1String(path));
        const QStringList got = id < 0 ? QStringList() : QFontDatabase::applicationFontFamilies(id);
        if (!got.isEmpty())
            return found = got.first();
    }
    return found;
}

// Where neither is installed (as on most Linux machines): a sans of the
// same plain build, else the application's own font at the 1995 size.
QString fallbackSans() {
    const QStringList families = QFontDatabase::families();
    for (const char *name : {"Arial", "Liberation Sans", "Arimo", "Helvetica", "Nimbus Sans", "DejaVu Sans"})
        if (families.contains(QLatin1String(name), Qt::CaseInsensitive))
            return QLatin1String(name);
    return {};
}

} // namespace

QFont startFont() {
    remember();
    return s_start;
}

QString systemFamily() { return findSans95(); }

QFont forTheme(const QString &name) {
    remember();
    if (name != QLatin1String("ms-sans-serif"))
        return s_start;
    QFont f = s_start;
    QString family = findSans95();
    if (family.isEmpty())
        family = fallbackSans();
    if (!family.isEmpty())
        f.setFamilies({family});
    // 11 pixels, as upstream's text_sizes sets the 1995 face (8.25 pt at
    // 96 dpi); in points so code that scales a font's point size still can.
    f.setPointSizeF(8.25);
    f.setBold(false);
    f.setItalic(false);
    return f;
}

void apply(const QString &name) {
    remember();
    if (name == QLatin1String("ms-sans-serif")) {
        QApplication::setFont(forTheme(name));
        s_changed = true;
    } else if (s_changed) {
        QApplication::setFont(s_start);
        s_changed = false;
    }
}

} // namespace Fonts
