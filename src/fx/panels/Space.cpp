// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.
// Ported from AudiForm 2's app/src/fx_windows (space.rs),
// © The Audiform2 contributors, GPL-3.0-or-later.
#include "fx/panels/Panels.h"

#include "fx/FxModel.h"
#include "fx/FxParts.h"
#include "fx/FxWidgets.h"

namespace Fx::Panels {

QWidget *verb(FxModel *, QWidget *) { return nullptr; } // af.reverb: not ported yet

QWidget *convolution(FxModel *, QWidget *) { return nullptr; } // af.convolution_reverb: not ported yet

} // namespace Fx::Panels
