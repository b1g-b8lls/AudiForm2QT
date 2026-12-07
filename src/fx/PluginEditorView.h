// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.
// Adapted from AudiForm 2's app/src/plugin_editor.rs, © The Audiform2
// contributors, GPL-3.0-or-later.
#pragma once

#include <QElapsedTimer>
#include <QHash>
#include <QImage>
#include <QPointF>
#include <QPointer>
#include <QTimer>
#include <QWidget>

#include "rust/cxx.h"
#include "af2_bridge_cxx/lib.h"

class Project;
class Session;

// A native plug-in's own panel in its window (upstream's
// plugin_editor.rs; the SDK side is af2_plugin::editor). Each time it
// paints, the plug-in's editor gets the pointer and modifiers in its
// design space and every parameter's value, and hands back a display
// list, drawn here with Qt's painter and fonts scaled to the widget
// keeping the aspect ratio (pictures it uploads are kept by id), and its
// parameter gestures, which move the slot as the device panel does (the
// running copy follows; one undo step a gesture).
//
// A panel that panics stops for good (until the plug-in reloads):
// `stopped` is emitted and the window shows the device panel instead.
class PluginEditorView : public QWidget {
    Q_OBJECT
public:
    PluginEditorView(Session *session, Project *project, int kind, quint64 target, int slot, QWidget *parent = nullptr);
    ~PluginEditorView() override;

    // The panel at its preferred zoom (screen points).
    QSize sizeHint() const override;
    // Design space -> widget, as now: offset and scale.
    QPointF origin() const;
    double scale() const;
    // How many frames were drawn, and the operations of the last (tests).
    int frames() const { return m_frames; }
    int lastOps() const { return m_lastOps; }
    // --- p2-plug: the input flags of the last frame (tests)
    quint32 lastFlags() const { return m_lastFlags; }
    // --- end p2-plug

    // Draws a display list mapped by `o` + `s` * point (tests use it too);
    // pictures uploaded go to `images`.
    static void paintOps(QPainter &p, const rust::Vec<af2::PeOp> &ops, QPointF o, double s,
                         QHash<quint32, QImage> &images);

Q_SIGNALS:
    void stopped(const QString &why);

protected:
    void paintEvent(QPaintEvent *) override;
    void mousePressEvent(QMouseEvent *) override;
    void mouseMoveEvent(QMouseEvent *) override;
    void mouseReleaseEvent(QMouseEvent *) override;
    void mouseDoubleClickEvent(QMouseEvent *) override;
    void wheelEvent(QWheelEvent *) override;
    void leaveEvent(QEvent *) override;
    bool event(QEvent *) override;
    // --- p2-plug: the keys the plug-in hears (upstream gives it Shift,
    // Ctrl, Alt and Command each frame, wherever the keyboard focus is;
    // every key also goes on to the app's shortcuts)
    bool eventFilter(QObject *, QEvent *) override;
    void enterEvent(QEnterEvent *) override;
    // --- end p2-plug

private:
    af2::PeInput input();
    QPointF toDesign(const QPointF &p) const;

    // Null once the Session is gone (the main window going: it is deleted
    // before the windows made after it).
    QPointer<Session> m_session;
    Project *m_project;
    int m_kind, m_slot;
    quint64 m_target;
    double m_w = 400, m_h = 300, m_pref = 1;
    QHash<quint32, QImage> m_images;
    QElapsedTimer m_clock;
    QTimer m_repaint;
    rust::Vec<float> m_widths;
    bool m_failed = false;
    int m_frames = 0, m_lastOps = 0;
    quint32 m_lastFlags = 0; // --- p2-plug

    // The pointer this frame.
    QPointF m_pointer{-1, -1};
    bool m_over = false;
    QPointF m_pressAt;
    bool m_hasPress = false;
    bool m_tracking = false, m_down = false;
    bool m_pressed = false, m_released = false, m_double = false, m_secondary = false;
    QPointF m_drag, m_wheel;
    Qt::KeyboardModifiers m_mods;
    QString m_tip;
};
