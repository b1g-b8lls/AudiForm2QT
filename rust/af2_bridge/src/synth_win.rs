// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.
// The model picker's headings from AudiForm 2's app/src/synth_ui.rs,
// © The Audiform2 contributors, GPL-3.0-or-later.

//! What the Instrument window's model row shows beside the controls: each
//! model's description and the heading it is listed under, and whether
//! the track's synth has been changed from its model.

use af2_core::synth_model::SynthModel;

use crate::Editor;

/// Each model's one-line description, in `synth_models` order.
pub fn synth_model_blurbs() -> Vec<String> {
    SynthModel::ALL.iter().map(|m| m.blurb().to_string()).collect()
}

/// The heading each model is listed under in the model picker
/// (upstream's `model_group`), in `synth_models` order.
pub fn synth_model_groups() -> Vec<String> {
    SynthModel::ALL.iter().map(|&m| model_group(m).to_string()).collect()
}

fn model_group(m: SynthModel) -> &'static str {
    use SynthModel::*;
    match m {
        Default | PolyChorus | BrassPoly | StringMachine => "Poly & Pads",
        DuskPad | GritDrone => "Poly & Pads",
        MonoLadder | AcidLine | SyncLead => "Mono & Bass",
        GlassVerseLead | PrairieLead => "Leads",
        FmKeys | FrostBell | PulsePluck => "Keys, Bells & Plucks",
    }
}

impl Editor {
    /// Whether the track's synth differs from its model as it comes.
    pub(crate) fn mt_synth_model_edited(&self, track: u64) -> bool {
        self.multi
            .project
            .as_ref()
            .and_then(|p| p.session.tracks.iter().find(|t| t.id == track))
            .is_some_and(|t| t.instrument.model_edited())
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn every_model_has_a_blurb_and_a_heading() {
        assert_eq!(synth_model_blurbs().len(), SynthModel::ALL.len());
        assert!(synth_model_blurbs().iter().all(|b| !b.is_empty()));
        assert_eq!(synth_model_groups().len(), SynthModel::ALL.len());
        assert_eq!(synth_model_groups()[0], "Poly & Pads");
    }

    #[test]
    fn a_changed_control_edits_the_model() {
        let mut e = crate::new_editor_for_tests();
        e.set_multitrack(true);
        let t = e.mt_add_midi_track();
        assert!(!e.mt_synth_model_edited(t));
        e.mt_begin_live();
        assert!(e.mt_synth_set(t, "cut", "300"));
        e.mt_end_drag("Synth settings");
        assert!(e.mt_synth_model_edited(t));
        assert!(e.mt_set_synth(t, 0));
        assert!(!e.mt_synth_model_edited(t));
    }
}
