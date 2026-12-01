// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.
#pragma once

#include <QWidget>

#include "rust/cxx.h"
#include "af2_bridge_cxx/lib.h"

class QComboBox;
class QDoubleSpinBox;
class QLabel;
class QPushButton;
class QStackedWidget;
class QTreeWidget;
class Session;

// Diagnostics (after AudiForm 2's): scan the file in the Waveform editor
// (or its selection) for long pauses, clicks, clipped peaks or the parts
// with sound; review what was found (double-click one to select it), then
// fix the picked ones or all: delete or turn down the pauses keeping a
// short gap, redraw clicks and clipped peaks, or drop range markers.
// Every fix is one undoable edit.
class DiagnosticsPanel : public QWidget {
    Q_OBJECT
public:
    explicit DiagnosticsPanel(Session *session, QWidget *parent = nullptr);

    void scan();
    void fix(bool all);
    QTreeWidget *list() const { return m_list; }
    QComboBox *kindBox() const { return m_kind; }

private:
    af2::DiagSettings settings() const;
    void showKind();
    void markStale();

    Session *m_session;
    QComboBox *m_kind, *m_preset, *m_pauseFix;
    QStackedWidget *m_pages;
    QDoubleSpinBox *m_quietDb, *m_quietMs, *m_soundDb, *m_soundMs, *m_keepMs, *m_downDb;
    QDoubleSpinBox *m_sens, *m_clickMs, *m_clipDb, *m_clipMs;
    QTreeWidget *m_list;
    QLabel *m_status;
    QPushButton *m_fixPicked, *m_fixAll;
    int m_scannedKind = -1;
    quint64 m_scannedVersion = 0;
};
