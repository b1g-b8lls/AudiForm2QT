// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.
#include "Translator.h"

#include <QCoreApplication>
#include <QRegularExpression>
#include <QSettings>

#include <cstring>

#include "rust/cxx.h"
#include "af2_bridge_cxx/lib.h"

namespace {
rust::Str rs(const QByteArray &b) { return rust::Str(b.constData(), static_cast<size_t>(b.size())); }
} // namespace

void Translator::install(const QString &dataDir) {
    af2::i18n_init(rs(dataDir.toUtf8()), rs(preference().toUtf8()));
    if (QString::fromUtf8(af2::i18n_current().c_str()) == QLatin1String("en"))
        return;
    QCoreApplication::installTranslator(new Translator(QCoreApplication::instance()));
}

QString Translator::preference() { return QSettings().value(QStringLiteral("prefs/language")).toString(); }

void Translator::setPreference(const QString &code) {
    QSettings().setValue(QStringLiteral("prefs/language"), code);
}

QString Translator::toUpstream(const QString &qt) {
    QString s = qt;
    // "&&" is a literal ampersand; a lone "&" marks the mnemonic.
    s.replace(QLatin1String("&&"), QChar(0xE000));
    s.remove(QLatin1Char('&'));
    s.replace(QChar(0xE000), QLatin1Char('&'));
    static const QRegularExpression arg(QStringLiteral("%(\\d)"));
    QString out;
    qsizetype last = 0;
    for (auto it = arg.globalMatch(s); it.hasNext();) {
        const auto m = it.next();
        out += s.mid(last, m.capturedStart() - last);
        out += QLatin1Char('{') + QString::number(m.captured(1).toInt() - 1) + QLatin1Char('}');
        last = m.capturedEnd();
    }
    return out + s.mid(last);
}

QString Translator::fromUpstream(const QString &up) {
    static const QRegularExpression arg(QStringLiteral("\\{(\\d)\\}"));
    QString out;
    qsizetype last = 0;
    for (auto it = arg.globalMatch(up); it.hasNext();) {
        const auto m = it.next();
        out += up.mid(last, m.capturedStart() - last);
        out += QLatin1Char('%') + QString::number(m.captured(1).toInt() + 1);
        last = m.capturedEnd();
    }
    return out + up.mid(last);
}

QString Translator::translate(const char *, const char *sourceText, const char *, int) const {
    if (!sourceText || !*sourceText)
        return {};
    const QString up = toUpstream(QString::fromUtf8(sourceText));
    rust::String t = af2::i18n_tr(rs(up.toUtf8()));
    // Our menus write "…" where upstream's keys mostly write "...".
    if (t.empty() && up.contains(QChar(0x2026)))
        t = af2::i18n_tr(rs(QString(up).replace(QChar(0x2026), QLatin1String("...")).toUtf8()));
    if (t.empty())
        return {};
    QString out = fromUpstream(QString::fromUtf8(t.data(), static_cast<qsizetype>(t.size())));
    // A string with "&" in it is a label with a mnemonic: a literal "&" in
    // the translation must be doubled there (the mnemonic itself is lost).
    if (std::strchr(sourceText, '&'))
        out.replace(QLatin1Char('&'), QLatin1String("&&"));
    return out;
}
