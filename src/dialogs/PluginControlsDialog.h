// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.
#pragma once

#include <QDialog>

class PluginFace;
class Project;
class Session;

// A plug-in slot's window when it has none of its own (or it can't open
// here), and every native (Rust) plug-in's: the device panel (after
// AudiForm 2's plugin_face.rs), with the slot's power switch. Values go to
// the running copy and are kept in the slot.
class PluginControlsDialog : public QDialog {
    Q_OBJECT
public:
    PluginControlsDialog(Session *session, Project *project, int kind, quint64 target, int slot, const QString &title,
                         QWidget *parent = nullptr);
    int controlCount() const;
    // Asks where, then saves a native slot's settings as a preset
    // (upstream's native_plugins::save_preset).
    static void saveNativePreset(Session *session, int kind, quint64 target, int slot, const QString &effect,
                                 QWidget *parent);

private:
    PluginFace *m_face;
};
