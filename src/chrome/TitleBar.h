// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.
#pragma once

class QMainWindow;

// The window's own title bar while a drawn theme is on (not System, and
// Edit > Preferences > Theme leaves it on): the desktop's frame goes and
// a title strip takes its place over the menu bar, with the title in its
// middle and small minimize, maximize and close buttons in the theme's
// colours at its right end (as the desktop's own). Dragging the strip or
// the menu bar's empty part moves the window (a double click maximizes),
// and the window's edges resize it. The menu bar keeps its menus and the
// Discord button.
//
// Kept snappy: the frame changes only when going between System and a
// drawn theme (one theme to another leaves the window as it is), it is
// set before the window first shows, and the edges are watched with a
// bounds check on the window's own mouse events, no application-wide
// filter. Not on macOS, whose menus sit at the top of the screen.
namespace TitleBar {

// Call once, after the menus and the menu bar's corner widgets exist and
// before the window shows.
void install(QMainWindow *window);

} // namespace TitleBar
