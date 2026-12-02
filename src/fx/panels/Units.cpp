// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.
// Ported from AudiForm 2's app/src/fx_windows (units.rs),
// © The Audiform2 contributors, GPL-3.0-or-later.
#include "fx/panels/Panels.h"

#include "fx/FxModel.h"
#include "fx/FxParts.h"
#include "fx/FxWidgets.h"

namespace Fx::Panels {

QWidget *opto(FxModel *, QWidget *) { return nullptr; } // af.opto_leveler: not ported yet

QWidget *preamp(FxModel *, QWidget *) { return nullptr; } // af.tube_preamp: not ported yet

QWidget *amp(FxModel *, QWidget *) { return nullptr; } // af.amp_model: not ported yet

QWidget *limiter(FxModel *, QWidget *) { return nullptr; } // af.limiter: not ported yet

} // namespace Fx::Panels
