// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.
#pragma once

#include <QDialog>

class Project;
class Session;

// A plug-in slot's generic controls (after AudiForm 2's): one control per
// plug-in parameter (switches as check boxes, the rest as sliders over
// 0..1), searchable; for plug-ins without a window of their own, or when
// it can't open. Values go to the running copy and are kept in the slot.
class PluginControlsDialog : public QDialog {
    Q_OBJECT
public:
    PluginControlsDialog(Session *session, Project *project, int kind, quint64 target, int slot, const QString &title,
                         QWidget *parent = nullptr);
    int controlCount() const { return m_count; }

private:
    Session *m_session;
    Project *m_project;
    int m_kind, m_slot;
    quint64 m_target;
    int m_count = 0;
};
