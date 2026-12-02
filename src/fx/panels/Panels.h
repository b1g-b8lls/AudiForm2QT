// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.
#pragma once

class FxModel;
class QWidget;

// The effect faces of their own, one file each under fx/panels (ported
// from upstream's app/src/fx_windows). Each returns the face, or null to
// fall back to the dial columns.
namespace Fx::Panels {

QWidget *vox(FxModel *m, QWidget *parent); // af.vox_strip: dynamics.rs vox
QWidget *opto(FxModel *m, QWidget *parent); // af.opto_leveler: units.rs opto
QWidget *preamp(FxModel *m, QWidget *parent); // af.tube_preamp: units.rs preamp
QWidget *amp(FxModel *m, QWidget *parent); // af.amp_model: units.rs amp
QWidget *limiter(FxModel *m, QWidget *parent); // af.limiter: units.rs limiter
QWidget *verb(FxModel *m, QWidget *parent); // af.reverb: space.rs verb
QWidget *convolution(FxModel *m, QWidget *parent); // af.convolution_reverb: space.rs convolution
QWidget *delay(FxModel *m, QWidget *parent); // af.echo: delay.rs panel
QWidget *modulation(FxModel *m, QWidget *parent); // af.modulation: modulation.rs panel
QWidget *studio(FxModel *m, QWidget *parent); // af.studio_reverb: studio.rs panel
QWidget *curveEq(FxModel *m, QWidget *parent); // af.curve_eq: filters.rs curve_eq
QWidget *precision(FxModel *m, QWidget *parent); // af.precision_filter: filters.rs precision
QWidget *notch(FxModel *m, QWidget *parent); // af.notch: filters.rs notch
QWidget *hum(FxModel *m, QWidget *parent); // af.hum_cut: filters.rs hum
QWidget *bandEq(FxModel *m, QWidget *parent); // af.band_eq: band_eq.rs panel
QWidget *phaseCurve(FxModel *m, QWidget *parent); // af.phase_curve: phase.rs panel
QWidget *center(FxModel *m, QWidget *parent); // af.center_extractor: center.rs panel
QWidget *channelMixer(FxModel *m, QWidget *parent); // af.channel_mixer: mixer.rs panel
QWidget *tubeMaster(FxModel *m, QWidget *parent); // af.tube_master: tube_master_ui.rs
QWidget *parametricEq(FxModel *m, QWidget *parent); // af.parametric_eq: eq_editor.rs
QWidget *width(FxModel *m, QWidget *parent); // af.stereo_width: width.rs panel

} // namespace Fx::Panels
