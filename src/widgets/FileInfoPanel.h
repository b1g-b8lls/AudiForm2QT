// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.
#pragma once

#include <QWidget>

class QLabel;
class Session;

// The open file's properties (a dock panel).
class FileInfoPanel : public QWidget {
    Q_OBJECT
public:
    explicit FileInfoPanel(Session *session, QWidget *parent = nullptr);

private:
    void refresh();

    Session *m_session;
    QLabel *m_name;
    QLabel *m_format;
    QLabel *m_length;
    QLabel *m_notice;
};
