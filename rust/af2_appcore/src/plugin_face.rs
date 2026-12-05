// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.
// Adapted from AudiForm 2's app/src/plugin_face.rs (kinds, sections and
// short names of the device panel), © The Audiform2 contributors,
// GPL-3.0-or-later.

//! The device panel's layout rules, for plug-ins without a window of
//! their own (and native plug-ins): how each parameter is drawn, the
//! sections a long list falls into (from the words the names share, or
//! the plug-in's own section names), and each control's short name under
//! its knob. The drawing is the Qt side's (src/fx/PluginFace).

use std::collections::HashMap;

/// A search box from this many parameters.
pub const SEARCH_FROM: usize = 24;
/// Names are cut to this many letters (the whole name is in the tip).
const NAME_CHARS: usize = 15;
/// Sections come from names shared by at least this many parameters...
const MIN_GROUP: usize = 3;
/// ...and a section this big is split again by the next word.
const BIG_GROUP: usize = 48;
/// No sections for lists this short.
const FLAT_UP_TO: usize = 12;

/// How a parameter is drawn.
#[derive(Clone, Copy, PartialEq, Eq, Debug)]
pub enum Kind {
    /// On or off (one step).
    Switch,
    /// A row of buttons, one per position (2 or 3 steps).
    Segments(u8),
    /// A knob that stops on each of `steps + 1` positions.
    Stepped(i32),
    /// A smooth knob.
    Knob,
}

pub fn kind(steps: i32) -> Kind {
    match steps {
        1 => Kind::Switch,
        2 | 3 => Kind::Segments(steps as u8 + 1),
        s if s > 3 => Kind::Stepped(s),
        _ => Kind::Knob,
    }
}

/// One section: its name (empty when the list has no sections), its
/// parameters (indices into the list) and how many leading words of
/// their names the section's name stands for.
#[derive(Clone, Debug, PartialEq)]
pub struct Group {
    pub name: String,
    pub members: Vec<u32>,
    pub words: usize,
}

impl Group {
    fn new(name: String, members: Vec<u32>, words: usize) -> Group {
        Group { name, members, words }
    }
}

fn is_sep(ch: char) -> bool {
    ch.is_whitespace() || matches!(ch, '_' | ':' | '-' | '/' | '.' | '|' | '>')
}

/// The words of a name with where each one starts and ends.
fn words(s: &str) -> impl Iterator<Item = (usize, usize)> + '_ {
    let mut at = 0;
    std::iter::from_fn(move || {
        let rest = &s[at..];
        let start = at + rest.find(|ch: char| !is_sep(ch))?;
        let end = s[start..].find(is_sep).map_or(s.len(), |e| start + e);
        at = end;
        Some((start, end))
    })
}

/// Word `n` of `s`, when more words follow it (so a section named by it
/// leaves each control something of its own).
fn word_with_rest(s: &str, n: usize) -> Option<&str> {
    let mut it = words(s).skip(n);
    let (a, b) = it.next()?;
    it.next().map(|_| &s[a..b])
}

/// Splits `members` by their word `depth`. None when that gives fewer
/// than two sections.
fn split(titles: &[&str], members: &[u32], depth: usize, prefix: &str, general: &str) -> Option<Vec<Group>> {
    let mut count: HashMap<String, usize> = HashMap::new();
    for &m in members {
        if let Some(w) = word_with_rest(titles[m as usize], depth) {
            *count.entry(w.to_lowercase()).or_default() += 1;
        }
    }
    // Sections in the order their first parameter comes.
    let mut order: Vec<(String, String, Vec<u32>)> = Vec::new();
    let mut rest: Vec<u32> = Vec::new();
    let mut rest_at = usize::MAX;
    for (k, &m) in members.iter().enumerate() {
        let w = word_with_rest(titles[m as usize], depth);
        match w.filter(|w| count.get(&w.to_lowercase()).is_some_and(|n| *n >= MIN_GROUP)) {
            Some(w) => {
                let key = w.to_lowercase();
                match order.iter_mut().find(|g| g.0 == key) {
                    Some(g) => g.2.push(m),
                    None => order.push((key, w.to_string(), vec![m])),
                }
            }
            None => {
                rest_at = rest_at.min(k);
                rest.push(m);
            }
        }
    }
    let join = |w: &str| if prefix.is_empty() { w.to_string() } else { format!("{prefix} {w}") };
    if order.len() == 1 && rest.is_empty() {
        // All share this word: the next one tells them apart.
        let name = join(&order[0].1);
        return match split(titles, members, depth + 1, &name, general) {
            Some(v) => Some(v),
            None if depth == 0 => Some(vec![Group::new(name, members.to_vec(), depth + 1)]),
            None => None,
        };
    }
    if order.len() + usize::from(!rest.is_empty()) < 2 {
        return None;
    }
    let first = |g: &Vec<u32>| members.iter().position(|m| *m == g[0]).unwrap_or(0);
    let mut out: Vec<(usize, Group)> =
        order.into_iter().map(|(_, w, list)| (first(&list), Group::new(join(&w), list, depth + 1))).collect();
    if !rest.is_empty() {
        let name = if prefix.is_empty() { general.to_string() } else { prefix.to_string() };
        out.push((rest_at, Group::new(name, rest, depth)));
    }
    out.sort_by_key(|g| g.0);
    Some(out.into_iter().map(|g| g.1).collect())
}

/// The sections of a parameter list, from the words their names share
/// ("Osc 1 Level", "Osc 1 Pitch" ... go under "Osc 1"). One unnamed
/// section for short lists and lists with nothing shared. `general`
/// names the section of the rest ("General", translated).
pub fn group(titles: &[&str], general: &str) -> Vec<Group> {
    let all: Vec<u32> = (0..titles.len() as u32).collect();
    if titles.len() <= FLAT_UP_TO {
        return vec![Group::new(String::new(), all, 0)];
    }
    let Some(top) = split(titles, &all, 0, "", general) else {
        return vec![Group::new(String::new(), all, 0)];
    };
    let mut out = Vec::with_capacity(top.len());
    for g in top {
        if g.members.len() > BIG_GROUP && g.words > 0 && g.words < 3 {
            if let Some(sub) = split(titles, &g.members, g.words, &g.name, general) {
                out.extend(sub);
                continue;
            }
        }
        out.push(g);
    }
    out
}

/// The plug-in's own sections, in the order it lists them (controls it
/// leaves out of any come first, under "General"). None when it names
/// none.
pub fn named_groups(names: &[String]) -> Option<Vec<Group>> {
    if !names.iter().any(|n| !n.trim().is_empty()) {
        return None;
    }
    let mut groups: Vec<Group> = Vec::new();
    for (k, n) in names.iter().enumerate() {
        let n = if n.trim().is_empty() { "General" } else { n.trim() };
        match groups.iter_mut().find(|g| g.name == n) {
            Some(g) => g.members.push(k as u32),
            None => groups.push(Group::new(n.to_string(), vec![k as u32], 0)),
        }
    }
    if let Some(at) = groups.iter().position(|g| g.name == "General") {
        let g = groups.remove(at);
        groups.insert(0, g);
    }
    Some(groups)
}

/// A control's name in its section: the section's words taken off the
/// front, cut short to fit under a knob.
pub fn short_name(title: &str, words_off: usize) -> String {
    let mut from = 0;
    if words_off > 0 {
        if let Some((_, end)) = words(title).nth(words_off - 1) {
            from = end;
        }
    }
    let mut s = title[from..].trim_start_matches(is_sep).trim_end();
    if s.is_empty() {
        s = title.trim();
    }
    if s.chars().count() > NAME_CHARS {
        let mut cut: String = s.chars().take(NAME_CHARS - 1).collect();
        cut.truncate(cut.trim_end().len());
        cut.push('…');
        cut
    } else {
        s.to_string()
    }
}

/// Columns for `n` controls (upstream's, before the screen's limit).
pub fn columns(n: usize) -> usize {
    match n {
        0..=4 => n.max(1),
        5..=12 => 4,
        13..=40 => 5,
        _ => 6,
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn kinds_follow_the_steps() {
        assert_eq!(kind(0), Kind::Knob);
        assert_eq!(kind(1), Kind::Switch);
        assert_eq!(kind(2), Kind::Segments(3));
        assert_eq!(kind(9), Kind::Stepped(9));
    }

    #[test]
    fn shared_words_make_sections_and_short_names() {
        let mut titles: Vec<String> = Vec::new();
        for osc in 1..=2 {
            for p in ["Level", "Pitch", "Fine", "Shape", "Pan"] {
                titles.push(format!("Osc {osc} {p}"));
            }
        }
        titles.extend(["Filter Cutoff", "Filter Resonance", "Filter Drive", "Volume"].map(String::from));
        let refs: Vec<&str> = titles.iter().map(String::as_str).collect();
        let g = group(&refs, "General");
        let names: Vec<&str> = g.iter().map(|g| g.name.as_str()).collect();
        assert_eq!(names, vec!["Osc", "Filter", "General"]);
        assert_eq!(short_name("Osc 1 Level", g[0].words), "1 Level");
        assert_eq!(short_name("Filter Cutoff", g[1].words), "Cutoff");
        assert_eq!(short_name("A very long parameter name", 0).chars().count(), 15);
        // Short lists: one unnamed section.
        assert_eq!(group(&refs[..5], "General").len(), 1);
    }

    #[test]
    fn a_plugin_s_own_sections_keep_its_order_general_first() {
        let names: Vec<String> = ["Tone", "", "Tone", "Out"].map(String::from).to_vec();
        let g = named_groups(&names).unwrap();
        let n: Vec<&str> = g.iter().map(|g| g.name.as_str()).collect();
        assert_eq!(n, vec!["General", "Tone", "Out"]);
        assert!(named_groups(&[String::new()]).is_none());
    }
}
