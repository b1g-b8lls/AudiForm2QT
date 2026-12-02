// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.
#pragma once

#include <QHash>
#include <QString>
#include <functional>

class FxModel;
class QWidget;

// The effects with a face of their own (upstream's fx_windows PANELS).
namespace Fx::Panels {

using Builder = std::function<QWidget *(FxModel *, QWidget *)>;
QHash<QString, Builder> table();

} // namespace Fx::Panels
