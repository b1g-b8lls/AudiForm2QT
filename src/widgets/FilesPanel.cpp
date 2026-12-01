// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.
#include "widgets/FilesPanel.h"

#include <QApplication>
#include <QDrag>
#include <QHBoxLayout>
#include <QMimeData>
#include <QMouseEvent>
#include <QKeyEvent>
#include <QLabel>
#include <QListWidget>
#include <QMenu>
#include <QSignalBlocker>
#include <QToolButton>
#include <QVBoxLayout>

#include "Project.h"
#include "Session.h"
#include "TimeFormat.h"

FilesPanel::FilesPanel(Session *session, Project *project, QWidget *parent)
    : QWidget(parent), m_session(session), m_project(project), m_sessionsLabel(new QLabel(tr("Sessions"), this)),
      m_sessions(new QListWidget(this)), m_list(new QListWidget(this)) {
    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(2);
    m_sessionsLabel->setContentsMargins(6, 4, 0, 0);
    layout->addWidget(m_sessionsLabel);
    layout->addWidget(m_sessions);
    auto *filesLabel = new QLabel(tr("Files"), this);
    filesLabel->setContentsMargins(6, 4, 0, 0);
    layout->addWidget(filesLabel);
    layout->addWidget(m_list, 1);
    m_sessions->setMaximumHeight(110);
    connect(project, &Project::loaded, this, &FilesPanel::refreshSessions);
    connect(project, &Project::historyChanged, this, &FilesPanel::refreshSessions);
    connect(session, &Session::modeChanged, this, &FilesPanel::refreshSessions);
    connect(m_sessions, &QListWidget::itemClicked, this, [this](QListWidgetItem *item) {
        const int row = m_sessions->row(item);
        m_project->switchSession(row);
        m_session->setMultitrack(true);
    });
    m_list->setSelectionMode(QAbstractItemView::SingleSelection);
    m_list->setContextMenuPolicy(Qt::CustomContextMenu);
    m_list->installEventFilter(this);
    m_list->viewport()->installEventFilter(this);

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
    refreshSessions();
}

bool FilesPanel::eventFilter(QObject *watched, QEvent *event) {
    // Drag a file onto a track in the Multitrack to place it there.
    if (watched == m_list->viewport()) {
        if (event->type() == QEvent::MouseButtonPress) {
            const auto *m = static_cast<QMouseEvent *>(event);
            m_dragRow = m->button() == Qt::LeftButton ? m_list->indexAt(m->position().toPoint()).row() : -1;
            m_dragFrom = m->position().toPoint();
        } else if (event->type() == QEvent::MouseMove && m_dragRow >= 0) {
            const auto *m = static_cast<QMouseEvent *>(event);
            if ((m->buttons() & Qt::LeftButton) &&
                (m->position().toPoint() - m_dragFrom).manhattanLength() >= QApplication::startDragDistance()) {
                auto *mime = new QMimeData;
                mime->setData(kDocMime, QByteArray::number(m_dragRow));
                mime->setText(m_session->documentName(m_dragRow));
                auto *drag = new QDrag(this);
                drag->setMimeData(mime);
                m_dragRow = -1;
                drag->exec(Qt::CopyAction);
                return true;
            }
        }
    }
    if (watched == m_list && event->type() == QEvent::KeyPress) {
        const auto *k = static_cast<QKeyEvent *>(event);
        if ((k->key() == Qt::Key_Delete || k->key() == Qt::Key_Backspace) && m_list->currentRow() >= 0) {
            Q_EMIT closeRequested(m_list->currentRow());
            return true;
        }
    }
    return QWidget::eventFilter(watched, event);
}

void FilesPanel::refreshSessions() {
    const QSignalBlocker block(m_sessions);
    m_sessions->clear();
    const int n = m_project->sessionCount();
    m_sessionsLabel->setVisible(n > 0);
    m_sessions->setVisible(n > 0);
    for (int i = 0; i < n; ++i) {
        auto *item = new QListWidgetItem(m_sessions);
        item->setSizeHint(QSize(0, 26));
        auto *row = new QWidget(m_sessions);
        auto *h = new QHBoxLayout(row);
        h->setContentsMargins(6, 0, 2, 0);
        const QString name = m_project->sessionTitle(i);
        auto *label = new QLabel((m_project->isSessionDirty(i) ? QStringLiteral("• ") : QString()) + name, row);
        if (i == 0) {
            // The one in front.
            QFont f = label->font();
            f.setBold(true);
            label->setFont(f);
        }
        item->setToolTip(i == 0 ? tr("In front in the Multitrack") : tr("Set aside: click to bring it to the front"));
        auto *close = new QToolButton(row);
        close->setText(QStringLiteral("\u2715"));
        close->setAutoRaise(true);
        close->setToolTip(tr("Close the session %1").arg(name));
        connect(close, &QToolButton::clicked, this, [this, i] { Q_EMIT sessionCloseRequested(i); });
        h->addWidget(label, 1);
        h->addWidget(close);
        m_sessions->setItemWidget(item, row);
    }
}

void FilesPanel::refresh() {
    const QSignalBlocker block(m_list);
    m_list->clear();
    const int n = m_session->documentCount();
    for (int i = 0; i < n; ++i) {
        auto *item = new QListWidgetItem(m_list);
        const QString name = m_session->documentName(i);
        const bool dirty = m_session->isDocumentDirty(i);
        item->setToolTip((m_session->documentPath(i).isEmpty() ? tr("Not saved yet") : m_session->documentPath(i)) +
                         tr("\nDrag onto a track in the Multitrack to place it there."));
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
