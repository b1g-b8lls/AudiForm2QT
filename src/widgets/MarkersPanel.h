// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.
#pragma once

#include <QWidget>

class QComboBox;
class QTableWidget;
class Session;

// The file's markers (a dock panel, after upstream's Markers panel): Add
// at Playhead (M) with the kind new markers get, then one row per marker
// with its name (double-click to rename), time, length, kind and ×.
// Clicking a row goes to the marker: a range selects its span. Every
// change is one undo step, and an unsaved change to the file (markers
// are saved with it).
class MarkersPanel : public QWidget {
    Q_OBJECT
public:
    explicit MarkersPanel(Session *session, QWidget *parent = nullptr);
    QTableWidget *table() const { return m_table; }

private:
    void refresh();
    void commitRow(int row);

    Session *m_session;
    QComboBox *m_newKind;
    QTableWidget *m_table;
    bool m_refreshing = false;
};
