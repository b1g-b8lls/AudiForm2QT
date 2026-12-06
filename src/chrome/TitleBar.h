// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.
#pragma once

class QMainWindow;

// The window's own title bar while a drawn theme is on (not System, and
// Edit > Preferences > Theme leaves it on): the desktop's frame goes and
// the menu bar takes its place. Its empty part moves the window (a double
// click maximizes), the window title sits in it, minimize, maximize and
// close buttons drawn in the theme's colours end it, and the window's
// edges resize it.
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
