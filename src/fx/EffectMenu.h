// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.
// Adapted from AudiForm 2's app/src/fx_menu.rs (effect_list, search).
#pragma once

#include <QString>
#include <functional>

class QMenu;
class QWidget;

// The one effect list, drawn the same in the Effects menu and in every
// Add Effect menu (as upstream's fx_menu::effect_list): a search box
// (typing lists every effect and plug-in whose name, maker or category
// has the words, in place of the categories), the categories, then
// "CLAP, VST3 and VST2", then "Native (Rust)", then the Plug-In Manager.
// `live` is for a rack: what cannot run live stays in its place, greyed
// out, and the live built-ins the Effects menu keeps at its top level
// (Invert...) join Special. `pick` gets the effect id chosen.
namespace EffectMenu {
void fill(QMenu *menu, bool live, std::function<void(const QString &)> pick);
// The two plug-in submenus' insides (filled when shown).
void fillPlugins(QMenu *menu, std::function<void(const QString &)> pick);
void fillNative(QMenu *menu, std::function<void(const QString &)> pick);
// Upstream's menu name for native plug-ins.
inline const char *nativeMenuName() { return "Native (Rust)"; }
// Opens the native plug-ins folder (made if missing).
void openNativeFolder();
// Asks for native plug-ins added or rebuilt since to be loaded, with the
// next tick (upstream's ask_reload; RackPanel runs the ticks).
void askReload();
// Whether a reload was asked for (and forgets the ask).
bool takeReloadAsk();
} // namespace EffectMenu
