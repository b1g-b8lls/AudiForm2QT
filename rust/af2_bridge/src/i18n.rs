// SPDX-License-Identifier: GPL-3.0-or-later
//! The interface's languages: upstream's own translations (app/lang/*.lang
//! and `<data>/lang`), through its i18n module used in place. English text
//! is the key, so a Qt string worded as upstream's gets its translation;
//! src/Translator.cpp turns Qt's `%1` and `&` mnemonics into upstream's form.

use af2_upstream_app::{i18n, state};

/// Sets the data folder and shows `code` ("" = the system's language).
pub fn i18n_init(data: &str, code: &str) {
    state::set_data_dir(data.into());
    i18n::set(Some(code).filter(|c| !c.is_empty()));
}

/// The code of the language shown ("en" for English).
pub fn i18n_current() -> String {
    i18n::current().into()
}

/// The built-in language closest to the system's.
pub fn i18n_system() -> String {
    i18n::system_language()
}

/// Every language: built-in first, then any in `<data>/lang`.
pub fn i18n_languages() -> Vec<crate::ffi::LangEntry> {
    i18n::languages().into_iter().map(|(code, name)| crate::ffi::LangEntry { code, name }).collect()
}

/// `english` in the language shown; empty when it has no entry (or English
/// is shown), so the caller keeps its own text.
pub fn i18n_tr(english: &str) -> String {
    let t = i18n::tr(english);
    if std::ptr::eq(t, english) || t == english {
        String::new()
    } else {
        t.into()
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn upstream_languages_translate() {
        let langs = i18n_languages();
        assert_eq!(langs[0].code, "en");
        assert!(langs.iter().any(|l| l.code == "es"));
        i18n_init(&std::env::temp_dir().join("af2qt-i18n-test").to_string_lossy(), "es");
        assert_eq!(i18n_current(), "es");
        assert_eq!(i18n_tr("(Default)"), "(Predeterminado)");
        assert_eq!(i18n_tr("not a string upstream has"), "");
        i18n_init("", "en");
        assert_eq!(i18n_tr("(Default)"), "");
    }
}
