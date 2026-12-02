// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.
#pragma once

#include <QFont>
#include <QString>

// A theme's own font (upstream's `font` field, skin.rs install_fonts):
// `ms-sans-serif` is Windows' Microsoft Sans Serif (the TrueType MS Sans
// Serif of 1995), then Tahoma, read from the system at run time and never
// shipped; where neither is installed, a plain sans of the same build
// stands in. Set small, as 8 point UI text was.
namespace Fonts {

// Makes theme font `name` the application's font ("" or an unknown name:
// the font the application started with).
void apply(const QString &name);

// The font for theme font `name` (the application's starting font for
// "" or an unknown name).
QFont forTheme(const QString &name);

// The family found for `ms-sans-serif` on this system ("" when only the
// fallback is there).
QString systemFamily();

// The application's font before any theme changed it.
QFont startFont();

} // namespace Fonts
