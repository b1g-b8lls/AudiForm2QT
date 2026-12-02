// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.
#include "fx/FxPanels.h"

#include "fx/panels/Panels.h"

namespace Fx::Panels {

QHash<QString, Builder> table() {
    return {
        {QStringLiteral("af.vox_strip"), vox},
        {QStringLiteral("af.opto_leveler"), opto},
        {QStringLiteral("af.tube_preamp"), preamp},
        {QStringLiteral("af.amp_model"), amp},
        {QStringLiteral("af.limiter"), limiter},
        {QStringLiteral("af.reverb"), verb},
        {QStringLiteral("af.convolution_reverb"), convolution},
        {QStringLiteral("af.echo"), delay},
        {QStringLiteral("af.modulation"), modulation},
        {QStringLiteral("af.studio_reverb"), studio},
        {QStringLiteral("af.curve_eq"), curveEq},
        {QStringLiteral("af.precision_filter"), precision},
        {QStringLiteral("af.notch"), notch},
        {QStringLiteral("af.hum_cut"), hum},
        {QStringLiteral("af.band_eq"), bandEq},
        {QStringLiteral("af.phase_curve"), phaseCurve},
        {QStringLiteral("af.center_extractor"), center},
        {QStringLiteral("af.channel_mixer"), channelMixer},
        {QStringLiteral("af.tube_master"), tubeMaster},
        {QStringLiteral("af.parametric_eq"), parametricEq},
        {QStringLiteral("af.stereo_width"), width},
    };
}

} // namespace Fx::Panels
