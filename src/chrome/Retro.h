// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.
#pragma once

#include <QColor>
#include <QRect>
#include <QString>

class QMainWindow;
class QPainter;
class QStyle;
class QTabWidget;

// The `win95` chrome (the Grey Desktop '95 theme), after upstream's
// retro.rs: flat grey windows with two-pixel bevels on a teal desktop,
// navy captions, raised tabs, sunken white fields and navy menu
// highlights, as on a desktop computer of 1995. A theme turns it on with
// `"chrome": "win95"`.
//
// Where upstream swaps egui's flat rectangles for bevelled ones at the end
// of each frame, here a QProxyStyle over Fusion draws every widget that
// way, and each panel becomes a window: a caption with the shown tab's
// title (navy into blue while the panel has the focus, greys when not),
// the tabs as raised tabs under it, and a raised border round the lot.
namespace Retro {

// Upstream's colours.
inline const QColor kFace{192, 192, 192};
inline const QColor kLight{223, 223, 223};
inline const QColor kWhite{255, 255, 255};
inline const QColor kShadow{128, 128, 128};
inline const QColor kDark{0, 0, 0};
inline const QColor kNavy{0, 0, 128};
inline const QColor kCaptionEnd{16, 132, 208};
inline const QColor kTooltip{255, 255, 225};

// A panel's caption height, and its tab strip's height with the caption
// above it.
constexpr int kCaption = 18;
constexpr int kTabBar = 44;

enum class Edge {
    Raised,     // a window, panel or menu
    Button,     // a push button
    Pressed,    // a push button held down
    Well,       // a text field, check box or the time display
    Groove,     // an etched frame round a group
    ThinRaised, // one-pixel raised edge (a hovered flat tool button, a tool bar)
    ThinSunken, // one-pixel sunken edge (an open menu title, a status field)
};

// The current theme's chrome is `win95`.
bool on();

// The edge's lines inside `r`, a whole pixel each.
void paintEdge(QPainter &p, const QRect &r, Edge e);
// A face and its edge.
void paintPanel(QPainter &p, const QRect &r, const QColor &face, Edge e);
// A window's caption: navy into blue when focused, greys when not, the
// title in bold white, and the three caption buttons (only for show).
void paintCaption(QPainter &p, const QRect &r, const QString &title, bool focused);

// The style that draws the widgets (Fusion underneath).
QStyle *createStyle();
// The application style sheet while the chrome is on.
QString styleSheet();
// The class palettes for the chrome while it is on (white fields, grey
// lists), and item views' viewports brought in line either way. Call after
// the application palette is set (setting it clears class palettes).
void applyPalettes();

// Makes `window`'s panels and middle (`center`) windows while the chrome
// is on, and follows theme changes. Call once, after the docks exist.
void install(QMainWindow *window, QTabWidget *center);

} // namespace Retro
