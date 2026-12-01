// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.
#include "widgets/FileInfoPanel.h"

#include <QFileInfo>
#include <QFormLayout>
#include <QLabel>

#include "Session.h"
#include "TimeFormat.h"

FileInfoPanel::FileInfoPanel(Session *session, QWidget *parent)
    : QWidget(parent), m_session(session) {
    auto *form = new QFormLayout(this);
    auto make = [this] {
        auto *l = new QLabel(this);
        l->setTextInteractionFlags(Qt::TextSelectableByMouse);
        l->setWordWrap(true);
        return l;
    };
    m_name = make();
    m_format = make();
    m_length = make();
    m_notice = make();
    form->addRow(tr("File:"), m_name);
    form->addRow(tr("Format:"), m_format);
    form->addRow(tr("Length:"), m_length);
    form->addRow(tr("Notes:"), m_notice);

    connect(session, &Session::loaded, this, &FileInfoPanel::refresh);
    connect(session, &Session::currentChanged, this, &FileInfoPanel::refresh);
    connect(session, &Session::audioChanged, this, &FileInfoPanel::refresh);
    refresh();
}

void FileInfoPanel::refresh() {
    if (!m_session->isLoaded()) {
        for (QLabel *l : {m_name, m_format, m_length, m_notice})
            l->setText(QStringLiteral("—"));
        return;
    }
    const QFileInfo fi(m_session->path());
    m_name->setText(fi.fileName());
    m_name->setToolTip(fi.absoluteFilePath());
    const int ch = m_session->channels();
    const QString layout = ch == 1 ? tr("mono") : ch == 2 ? tr("stereo") : tr("%1 channels").arg(ch);
    m_format->setText(tr("%1 Hz, %2, 32-bit float in memory").arg(m_session->rate()).arg(layout));
    m_length->setText(tr("%1 (%2 frames)")
                          .arg(formatTime(m_session->duration()))
                          .arg(QLocale().toString(m_session->frames())));
    m_notice->setText(m_session->notice().isEmpty() ? tr("Decoded cleanly") : m_session->notice());
}
