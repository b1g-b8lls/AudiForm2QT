// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.
#include "widgets/FilesPanel.h"

#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QListWidget>
#include <QMenu>
#include <QSignalBlocker>
#include <QToolButton>
#include <QVBoxLayout>

#include "Session.h"
#include "TimeFormat.h"

FilesPanel::FilesPanel(Session *session, QWidget *parent)
    : QWidget(parent), m_session(session), m_list(new QListWidget(this)) {
    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->addWidget(m_list);
    m_list->setSelectionMode(QAbstractItemView::SingleSelection);
    m_list->setContextMenuPolicy(Qt::CustomContextMenu);
    m_list->installEventFilter(this);

    connect(session, &Session::documentsChanged, this, &FilesPanel::refresh);
    connect(session, &Session::currentChanged, this, &FilesPanel::refresh);
    connect(m_list, &QListWidget::currentRowChanged, this, [this](int row) {
        if (row >= 0)
            m_session->setCurrentIndex(row);
    });
    connect(m_list, &QWidget::customContextMenuRequested, this, [this](const QPoint &pos) {
        const int row = m_list->indexAt(pos).row();
        if (row < 0)
            return;
        QMenu menu(this);
        menu.addAction(tr("Close"), this, [this, row] { Q_EMIT closeRequested(row); });
        menu.exec(m_list->viewport()->mapToGlobal(pos));
    });
    refresh();
}

bool FilesPanel::eventFilter(QObject *watched, QEvent *event) {
    if (watched == m_list && event->type() == QEvent::KeyPress) {
        const auto *k = static_cast<QKeyEvent *>(event);
        if ((k->key() == Qt::Key_Delete || k->key() == Qt::Key_Backspace) && m_list->currentRow() >= 0) {
            Q_EMIT closeRequested(m_list->currentRow());
            return true;
        }
    }
    return QWidget::eventFilter(watched, event);
}

void FilesPanel::refresh() {
    const QSignalBlocker block(m_list);
    m_list->clear();
    const int n = m_session->documentCount();
    for (int i = 0; i < n; ++i) {
        auto *item = new QListWidgetItem(m_list);
        const QString name = m_session->documentName(i);
        const bool dirty = m_session->isDocumentDirty(i);
        item->setToolTip(m_session->documentPath(i).isEmpty() ? tr("Not saved yet") : m_session->documentPath(i));
        item->setSizeHint(QSize(0, 26));
        // A row: the name (• when edited) and a close button.
        auto *row = new QWidget(m_list);
        auto *h = new QHBoxLayout(row);
        h->setContentsMargins(6, 0, 2, 0);
        auto *label = new QLabel((dirty ? QStringLiteral("• ") : QString()) + name, row);
        if (i == m_session->currentIndex()) {
            QFont f = label->font();
            f.setBold(true);
            label->setFont(f);
        }
        auto *close = new QToolButton(row);
        close->setText(QStringLiteral("✕"));
        close->setAutoRaise(true);
        close->setToolTip(tr("Close %1").arg(name));
        connect(close, &QToolButton::clicked, this, [this, i] { Q_EMIT closeRequested(i); });
        h->addWidget(label, 1);
        h->addWidget(close);
        m_list->setItemWidget(item, row);
    }
    m_list->setCurrentRow(m_session->currentIndex());
}
