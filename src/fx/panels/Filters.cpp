// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.
// Ported from AudiForm 2's app/src/fx_windows (filters.rs),
// © The Audiform2 contributors, GPL-3.0-or-later.
#include "fx/panels/Panels.h"

#include "fx/FxModel.h"
#include "fx/FxParts.h"
#include "fx/FxWidgets.h"

namespace Fx::Panels {

QWidget *curveEq(FxModel *, QWidget *) { return nullptr; } // af.curve_eq: not ported yet

QWidget *precision(FxModel *, QWidget *) { return nullptr; } // af.precision_filter: not ported yet

QWidget *notch(FxModel *, QWidget *) { return nullptr; } // af.notch: not ported yet

QWidget *hum(FxModel *, QWidget *) { return nullptr; } // af.hum_cut: not ported yet

} // namespace Fx::Panels
