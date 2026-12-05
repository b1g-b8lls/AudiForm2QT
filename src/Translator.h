// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.
#pragma once

#include <QTranslator>

// The interface in AudiForm 2's languages: every tr() goes to upstream's
// translation files (app/lang/*.lang, read by its i18n module in place),
// where the English text is the key. So a string worded as upstream words
// it is translated with no work here, and new translations arrive with the
// submodule. Qt's "%1" placeholders are looked up as upstream's "{0}", and
// "&" mnemonics are dropped for the lookup.
class Translator : public QTranslator {
public:
    using QTranslator::QTranslator;

    // Reads the language preference ("prefs/language"; empty follows the
    // system's) and installs the translator on the application.
    static void install(const QString &dataDir);

    // The language preference's code ("" = the system's language).
    static QString preference();
    static void setPreference(const QString &code);

    // Qt's form of a string -> upstream's key (placeholders, mnemonics), and
    // upstream's placeholders back to Qt's.
    static QString toUpstream(const QString &qt);
    static QString fromUpstream(const QString &up);

    bool isEmpty() const override { return false; }
    QString translate(const char *context, const char *sourceText, const char *disambiguation = nullptr,
                      int n = -1) const override;
};
