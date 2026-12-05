// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.
// Adapted from AudiForm 2's app/src/keymap.rs (the Keymap: presets, keys
// per command, clashes, undo-able changes).
#pragma once

#include <QHash>
#include <QKeySequence>
#include <QList>
#include <QPointer>
#include <QString>
#include <QStringList>
#include <QVector>

class QAction;
class MainWindow;

// The keyboard shortcuts: every command a key can run and the keys it has.
// Upstream's commands (keymap.rs, in place through the bridge) are found
// on the actions tagged with their name (the "af2Cmd" property); every
// other menu command of this program is listed too, under an id of its own
// ("qt:" and its menu path or object name). The built-in presets are
// upstream's two: AudiForm 2 Default (each command's own keys here) and
// Audition Style (upstream's table of Adobe Audition's keys; a command
// Audition lacks keeps its own keys where Audition leaves them free). The
// user's presets are files in upstream's format (<data>/keymaps).
class Shortcuts {
public:
    struct Command {
        QString id;    // upstream's name ("Save") or "qt:..."
        QString label; // English (upstream's) or the menu path, translated by tr() when shown
        QString group;
        bool upstream = false;
        QString store; // its key under QSettings shortcuts/
        QPointer<QAction> action;
        QList<QKeySequence> defaults; // AudiForm 2 Default
        QList<QKeySequence> audition; // Audition Style
    };
    using Map = QHash<QString, QList<QKeySequence>>;

    static QString audiformName();
    static QString auditionName();

    // Every command of `w`, its keys as they are now (the saved ones).
    static Shortcuts load(MainWindow *w);

    const QVector<Command> &commands() const { return m_cmds; }
    const Command *command(const QString &id) const;
    QList<QKeySequence> keys(const QString &id) const { return m_binds.value(id); }
    QList<QKeySequence> presetKeys(const QString &id) const { return m_pristine.value(id); }

    QString preset() const { return m_preset; }
    QString base() const { return m_base; } // "AudiForm" or "Audition"
    bool isCustom() const;
    static QStringList userPresets();

    // Switches to a preset (built-in or saved); false when it can't be read.
    bool choose(const QString &name);
    bool saveAs(const QString &name);
    void deletePreset(const QString &name);

    // Other commands with key `k` besides `id`.
    QStringList clashes(const QString &id, const QKeySequence &k) const;
    // Keys used by more than one command.
    int conflicts() const;
    // The command a key runs (first found), or "".
    QString lookup(const QKeySequence &k) const;
    void set(const QString &id, int slot, const QKeySequence &k);
    // Gives `id` the key, taking it off every other command.
    void transfer(const QString &id, int slot, const QKeySequence &k);
    void remove(const QString &id, int slot);
    void reset(const QString &id);
    void resetAll();
    void clearKey(const QKeySequence &k);
    // Every command and its keys as text (for the clipboard).
    QString listing() const;

    // Puts the keys on the actions and saves them (QSettings shortcuts/).
    void apply() const;

    // A snapshot for Undo.
    struct State {
        Map binds, pristine;
        QString preset, base;
    };
    State state() const { return {m_binds, m_pristine, m_preset, m_base}; }
    void restore(const State &s);

private:
    Map builtin(const QString &base) const;
    QVector<Command> m_cmds;
    Map m_binds, m_pristine;
    QString m_preset, m_base;
};
