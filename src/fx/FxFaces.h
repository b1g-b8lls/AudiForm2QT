// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.
#pragma once

#include <QString>

class FxModel;
class QWidget;

// The effect windows' faces, keyed by effect id (upstream's fx_windows
// PANELS): an effect with a face of its own gets it, every other one the
// dial columns (a dial and value box per control, a framed group per
// heading, picks as stepped switches, switches as lamps).
namespace Fx {

QWidget *buildFace(FxModel *model, QWidget *parent);
// The dial columns, for any effect.
QWidget *columns(FxModel *model, QWidget *parent);
// Whether `id` has a face of its own.
bool hasOwnFace(const QString &id);

} // namespace Fx
