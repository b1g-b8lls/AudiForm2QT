// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.
// Adapted from AudiForm 2's app/src/plugin_face.rs (the device panel) and
// app/src/native_plugins.rs (a native slot's window: presets, reload).
#pragma once

#include <QWidget>

class Project;
class QLabel;
class QLineEdit;
class QVBoxLayout;
class Session;
class QTimer;

// A plug-in slot's device panel, for plug-ins without a window of their
// own and for native (Rust) plug-ins (as upstream's plugin_face.rs): the
// header (name, format badge, whether it runs; the "i" shows the maker,
// kind, version and delay), a reload for a crashed plug-in, a native
// plug-in's presets, then its controls in a framed grid of knobs,
// switches and stepped controls, with a search from 24 controls and
// sections (the plug-in's own, or from the words their names share) that
// open and close. Values go to the running copy and into the slot (one
// undo step per gesture).
class PluginFace : public QWidget {
    Q_OBJECT
public:
    PluginFace(Session *session, Project *project, int kind, quint64 target, int slot, QWidget *parent = nullptr);
    int controlCount() const { return m_count; }
    void rebuild();

private:
    void buildControls(QVBoxLayout *into);
    void applyFilter();
    void set(uint32_t id, double v);
    QString valueText(uint32_t id, double v, const QString &units) const;

    Session *m_session;
    Project *m_project;
    int m_kind, m_slot;
    quint64 m_target;
    int m_count = 0;
    int m_run = -1;
    bool m_details = false;
    QWidget *m_body = nullptr;
    QLineEdit *m_find = nullptr;
    QLabel *m_countLabel = nullptr;
    struct Section {
        QWidget *head = nullptr;
        QWidget *grid = nullptr;
        QString lower;
        QList<QPair<QString, QWidget *>> cells; // lowercase name, cell
        bool open = true;
    };
    QList<Section> m_sections;
    QTimer *m_poll;
};
