// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.
// Adapted from AudiForm 2's app/src/keymap.rs (the Keymap).
#include "Shortcuts.h"

#include <QAction>
#include <QCoreApplication>
#include <QMenu>
#include <QSet>
#include <QSettings>

#include "MainWindow.h"
#include "Theme.h"
#include "rust/cxx.h"
#include "af2_bridge_cxx/lib.h"

namespace {
QString qs(const rust::String &s) { return QString::fromUtf8(s.data(), static_cast<qsizetype>(s.size())); }
rust::Str rs(const QByteArray &b) { return rust::Str(b.constData(), static_cast<size_t>(b.size())); }

QList<QKeySequence> seqs(const rust::Vec<rust::String> &v) {
    QList<QKeySequence> out;
    for (const rust::String &k : v) {
        const QKeySequence s(qs(k), QKeySequence::PortableText);
        if (!s.isEmpty())
            out << s;
    }
    return out;
}

QString portable(const QKeySequence &k) { return k.toString(QKeySequence::PortableText); }

// Reads a saved value: one key as text, several as a list, none as "".
QList<QKeySequence> readKeys(const QVariant &v) {
    QStringList l = v.typeId() == QMetaType::QStringList ? v.toStringList() : QStringList{v.toString()};
    QList<QKeySequence> out;
    for (const QString &s : l)
        if (!s.isEmpty())
            out << QKeySequence(s, QKeySequence::PortableText);
    return out;
}

QVariant writeKeys(const QList<QKeySequence> &keys) {
    if (keys.size() == 1)
        return portable(keys.first());
    if (keys.isEmpty())
        return QString();
    QStringList l;
    for (const QKeySequence &k : keys)
        l << portable(k);
    return l;
}

QString dataDir() { return Theme::dataDir(); }
} // namespace

QString Shortcuts::audiformName() { return QStringLiteral("AudiForm 2 Default"); }
QString Shortcuts::auditionName() { return QStringLiteral("Audition Style"); }

Shortcuts Shortcuts::load(MainWindow *w) {
    Shortcuts s;
    // Upstream's commands, in its order.
    QHash<QString, QAction *> tagged;
    for (QAction *a : w->findChildren<QAction *>())
        if (const QString id = a->property("af2Cmd").toString(); !id.isEmpty() && !tagged.contains(id))
            tagged.insert(id, a);
    // Each action's keys before any saved ones: AudiForm 2 Default.
    auto codeDefaults = [](QAction *a) {
        if (!a->property("af2DefaultKeys").isValid()) {
            QStringList l;
            for (const QKeySequence &k : a->shortcuts())
                l << portable(k);
            a->setProperty("af2DefaultKeys", l);
        }
        QList<QKeySequence> out;
        for (const QString &k : a->property("af2DefaultKeys").toStringList())
            out << QKeySequence(k, QKeySequence::PortableText);
        return out;
    };
    const auto taken = af2::keymap_audition_taken();
    QSet<QString> auditionTaken;
    for (const rust::String &k : taken)
        auditionTaken.insert(portable(QKeySequence(qs(k), QKeySequence::PortableText)));
    auto auditionOf = [&](const QList<QKeySequence> &defaults) {
        QList<QKeySequence> out;
        for (const QKeySequence &k : defaults)
            if (!auditionTaken.contains(portable(k)))
                out << k;
        return out;
    };
    QSet<QAction *> listed;
    for (const af2::KeyCommand &c : af2::keymap_commands()) {
        QAction *a = tagged.value(qs(c.id));
        if (!a)
            continue; // a command this program has no place for
        Command cmd;
        cmd.id = qs(c.id);
        cmd.label = qs(c.label);
        cmd.group = qs(c.group);
        cmd.upstream = true;
        cmd.action = a;
        cmd.store = QStringLiteral("cmd/") + cmd.id;
        cmd.defaults = codeDefaults(a);
        cmd.audition = c.in_audition ? seqs(c.audition) : auditionOf(cmd.defaults);
        s.m_cmds << cmd;
        listed.insert(a);
    }
    // This program's other menu commands, by menu.
    for (const auto &[path, a] : w->commandActions()) {
        if (listed.contains(a))
            continue;
        listed.insert(a);
        Command cmd;
        cmd.store = a->objectName().isEmpty() ? path : a->objectName();
        cmd.id = QStringLiteral("qt:") + cmd.store;
        cmd.label = QString(path).section('/', 1).replace('/', QStringLiteral(" › "));
        cmd.group = path.section('/', 0, 0);
        cmd.action = a;
        cmd.defaults = codeDefaults(a);
        cmd.audition = auditionOf(cmd.defaults);
        s.m_cmds << cmd;
    }
    const QSettings set;
    s.m_base = set.value("shortcuts/_base").toString() == QLatin1String("Audition") ? QStringLiteral("Audition")
                                                                                     : QStringLiteral("AudiForm");
    s.m_preset = set.value("shortcuts/_preset", s.m_base == QLatin1String("Audition") ? auditionName() : audiformName())
                     .toString();
    // The keys: AudiForm 2 Default's, then what was saved over them.
    for (const Command &c : std::as_const(s.m_cmds)) {
        const QString key = QStringLiteral("shortcuts/") + c.store;
        s.m_binds.insert(c.id, set.contains(key) ? readKeys(set.value(key)) : c.defaults);
    }
    // The chosen preset's own keys (to tell changes).
    s.m_pristine = s.builtin(s.m_base);
    if (s.m_preset != audiformName() && s.m_preset != auditionName()) {
        const QByteArray d = dataDir().toUtf8(), n = s.m_preset.toUtf8();
        const af2::KeyPreset p = af2::keymap_read_preset(rs(d), rs(n));
        if (p.found)
            for (const af2::KeyBinds &b : p.binds)
                if (s.m_pristine.contains(qs(b.id)))
                    s.m_pristine.insert(qs(b.id), seqs(b.keys));
    }
    return s;
}

const Shortcuts::Command *Shortcuts::command(const QString &id) const {
    for (const Command &c : m_cmds)
        if (c.id == id)
            return &c;
    return nullptr;
}

Shortcuts::Map Shortcuts::builtin(const QString &base) const {
    Map m;
    for (const Command &c : m_cmds)
        m.insert(c.id, base == QLatin1String("Audition") ? c.audition : c.defaults);
    return m;
}

bool Shortcuts::isCustom() const { return m_binds != m_pristine; }

QStringList Shortcuts::userPresets() {
    QStringList out;
    const QByteArray d = dataDir().toUtf8();
    for (const rust::String &n : af2::keymap_user_presets(rs(d)))
        out << qs(n);
    return out;
}

bool Shortcuts::choose(const QString &name) {
    if (name == audiformName() || name == auditionName()) {
        m_base = name == auditionName() ? QStringLiteral("Audition") : QStringLiteral("AudiForm");
        m_preset = name;
        m_pristine = builtin(m_base);
        m_binds = m_pristine;
        return true;
    }
    const QByteArray d = dataDir().toUtf8(), n = name.toUtf8();
    const af2::KeyPreset p = af2::keymap_read_preset(rs(d), rs(n));
    if (!p.found)
        return false;
    m_base = qs(p.base) == QLatin1String("Audition") ? QStringLiteral("Audition") : QStringLiteral("AudiForm");
    // Commands the file doesn't name keep their set's keys.
    Map m = builtin(m_base);
    for (const af2::KeyBinds &b : p.binds)
        if (m.contains(qs(b.id)))
            m.insert(qs(b.id), seqs(b.keys));
    m_preset = name;
    m_pristine = m;
    m_binds = m;
    return true;
}

bool Shortcuts::saveAs(const QString &name) {
    const QString n = name.trimmed();
    if (n.isEmpty() || n == audiformName() || n == auditionName())
        return false;
    rust::Vec<af2::KeyBinds> binds;
    for (const Command &c : std::as_const(m_cmds)) {
        af2::KeyBinds b;
        b.id = rust::String(c.id.toStdString());
        for (const QKeySequence &k : m_binds.value(c.id))
            b.keys.push_back(rust::String(portable(k).toStdString()));
        binds.push_back(std::move(b));
    }
    const QByteArray d = dataDir().toUtf8(), nm = n.toUtf8(), base = m_base.toUtf8();
    try {
        af2::keymap_write_preset(rs(d), rs(nm), rs(base), std::move(binds));
    } catch (const rust::Error &) {
        return false;
    }
    m_preset = n;
    m_pristine = m_binds;
    return true;
}

void Shortcuts::deletePreset(const QString &name) {
    if (name == audiformName() || name == auditionName())
        return;
    const QByteArray d = dataDir().toUtf8(), n = name.toUtf8();
    af2::keymap_delete_preset(rs(d), rs(n));
    if (m_preset == name) {
        // The keys stay, now changes to the set it started from.
        m_preset = m_base == QLatin1String("Audition") ? auditionName() : audiformName();
        m_pristine = builtin(m_base);
    }
}

QStringList Shortcuts::clashes(const QString &id, const QKeySequence &k) const {
    QStringList out;
    for (const Command &c : m_cmds)
        if (c.id != id && m_binds.value(c.id).contains(k))
            out << c.id;
    return out;
}

int Shortcuts::conflicts() const {
    QHash<QString, int> count;
    for (const Command &c : m_cmds)
        for (const QKeySequence &k : m_binds.value(c.id))
            ++count[portable(k)];
    int n = 0;
    for (int v : std::as_const(count))
        n += v > 1;
    return n;
}

QString Shortcuts::lookup(const QKeySequence &k) const {
    for (const Command &c : m_cmds)
        if (m_binds.value(c.id).contains(k))
            return c.id;
    return {};
}

void Shortcuts::set(const QString &id, int slot, const QKeySequence &k) {
    QList<QKeySequence> &v = m_binds[id];
    if (slot >= 0 && slot < v.size())
        v[slot] = k;
    else if (!v.contains(k))
        v << k;
}

void Shortcuts::transfer(const QString &id, int slot, const QKeySequence &k) {
    for (auto it = m_binds.begin(); it != m_binds.end(); ++it)
        if (it.key() != id)
            it.value().removeAll(k);
    set(id, slot, k);
}

void Shortcuts::remove(const QString &id, int slot) {
    QList<QKeySequence> &v = m_binds[id];
    if (slot >= 0 && slot < v.size())
        v.removeAt(slot);
}

void Shortcuts::reset(const QString &id) { m_binds.insert(id, m_pristine.value(id)); }

void Shortcuts::resetAll() { m_binds = m_pristine; }

void Shortcuts::clearKey(const QKeySequence &k) {
    for (auto it = m_binds.begin(); it != m_binds.end(); ++it)
        it.value().removeAll(k);
}

QString Shortcuts::listing() const {
    QString out, group;
    for (const Command &c : m_cmds) {
        const QString g = QCoreApplication::translate("MainWindow", c.group.toUtf8().constData());
        if (g != group) {
            group = g;
            out += QStringLiteral("\n") + g + QStringLiteral("\n");
        }
        QStringList keys;
        for (const QKeySequence &k : m_binds.value(c.id))
            keys << k.toString(QKeySequence::NativeText);
        const QString label = c.upstream ? QCoreApplication::translate("MainWindow", c.label.toUtf8().constData()) : c.label;
        out += label + QLatin1Char('\t') + keys.join(QStringLiteral(", ")) + QLatin1Char('\n');
    }
    return out.trimmed();
}

void Shortcuts::apply() const {
    QSettings set;
    set.setValue("shortcuts/_preset", m_preset);
    set.setValue("shortcuts/_base", m_base);
    for (const Command &c : m_cmds) {
        const QList<QKeySequence> keys = m_binds.value(c.id);
        if (c.action)
            c.action->setShortcuts(keys);
        const QString key = QStringLiteral("shortcuts/") + c.store;
        if (keys == c.defaults)
            set.remove(key);
        else
            set.setValue(key, writeKeys(keys));
    }
}

void Shortcuts::restore(const State &s) {
    m_binds = s.binds;
    m_pristine = s.pristine;
    m_preset = s.preset;
    m_base = s.base;
}
