// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.
//! The Getting Started guide's words (Help > Getting Started, and the tour
//! at first start): upstream's app/src/guide.rs topics and tour, used in
//! place (af2_upstream_app). The strings are upstream's English; the Qt side
//! translates them (src/dialogs/GuideDialog).

use af2_upstream_app::guide;

use crate::ffi::{GuideSection, GuideTopic};

fn topic(t: &guide::Topic) -> GuideTopic {
    GuideTopic {
        title: t.title.into(),
        scene: format!("{:?}", t.scene),
        intro: t.intro.into(),
        steps: t.steps.iter().map(|s| s.to_string()).collect(),
    }
}

/// The guide's topics, by section.
pub fn guide_sections() -> Vec<GuideSection> {
    guide::SECTIONS
        .iter()
        .map(|s| GuideSection { title: s.title.into(), topics: s.topics.iter().map(topic).collect() })
        .collect()
}

/// The tour's pages in order, ending on its "You're ready" page.
pub fn guide_tour() -> Vec<GuideTopic> {
    (0..guide::tour_len()).map(|k| topic(guide::tour_page(k))).collect()
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn the_tour_ends_on_done_and_every_topic_has_steps() {
        let tour = guide_tour();
        assert_eq!(tour.last().unwrap().scene, "Done");
        assert_eq!(tour.first().unwrap().scene, "Welcome");
        for s in guide_sections() {
            assert!(!s.topics.is_empty());
            for t in s.topics {
                assert!(!t.steps.is_empty() && !t.intro.is_empty(), "{}", t.title);
            }
        }
    }
}
