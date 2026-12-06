// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.
#pragma once

#include <QFrame>
#include <QMap>
#include <QToolButton>

class QLabel;
class QProgressBar;
class QPushButton;
class QTimer;
class QVBoxLayout;

// The background tasks running (exports, pre-renders, stem separations,
// take saves...), on the status bar: "2 tasks" and how far along they are
// together, hidden while nothing runs. A click lists each task with its
// progress, status, time left and a Cancel button.
//
// It looks at the task list four times a second while a task runs or the
// list is open, and once a second otherwise (a cheap look: no repaint).
class TasksButton : public QToolButton {
    Q_OBJECT
public:
    explicit TasksButton(QWidget *parent = nullptr);
    // Looks at the task list now (the timer does it); for tests.
    void poll();
    // The list, while it is open (tests).
    QFrame *popup() const { return m_popup; }
    void showPopup();

protected:
    void paintEvent(QPaintEvent *e) override;

private:
    struct Row {
        QWidget *box = nullptr;
        QLabel *label = nullptr;
        QProgressBar *bar = nullptr;
        QLabel *status = nullptr;
        QLabel *eta = nullptr;
        QPushButton *cancel = nullptr;
    };
    Row addRow(quint64 id);
    void fillPopup();

    QTimer *m_timer;
    QFrame *m_popup = nullptr;
    QVBoxLayout *m_rows = nullptr;
    QMap<quint64, Row> m_rowOf;
    // Overall progress, 0..1, or negative when none is known.
    double m_fraction = -1;
};
