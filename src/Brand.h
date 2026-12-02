// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.
#pragma once

#include <QIcon>
#include <QPalette>
#include <QPixmap>

// AudiForm 2's own artwork (upstream's assets/logo and assets/icon, built
// in as resources under :/af2).
namespace Brand {
// The mark (assets/logo/audiform2-mark.svg), `px` square, its two neon
// colours taken from the theme's accents as upstream's hud::logo_mark
// takes them. `dpr` is the device pixel ratio to draw at.
QPixmap mark(int px, const QPalette &pal, qreal dpr = 1.0);
// The SVG source of the mark recoloured for `pal` (tests, painting).
QByteArray markSvg(const QPalette &pal);
// The app icon at every size upstream ships (assets/icon/audiform2-*.png).
QIcon appIcon();
} // namespace Brand
