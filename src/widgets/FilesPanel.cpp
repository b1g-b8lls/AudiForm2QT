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
#include <QLineEdit>
#include <QPushButton>
#include <QListWidget>
#include <QMenu>
#include <QSignalBlocker>
#include <QToolButton>
#include <QVBoxLayout>

#include "Project.h"
#include "Session.h"
#include "TimeFormat.h"
#include "chrome/Retro.h" // --- p2-motion
#include "Theme.h"
#include <QTimer> // --- end p2-motion

#include <algorithm>
#include <functional>

namespace {
// How much of a row's top and bottom starts a rubber band, not a file drag.
constexpr int kBandEdge = 4;
} // namespace

FilesPanel::FilesPanel(Session *session, Project *project, QWidget *parent)
    : QWidget(parent), m_session(session), m_project(project), m_sessionsLabel(new QLabel(tr("Sessions"), this)),
      m_sessions(new QListWidget(this)), m_list(new QListWidget(this)) {
    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(4, 4, 4, 4);
    layout->setSpacing(4);
    // Upstream's buttons and filter at the top.
    auto *buttons = new QHBoxLayout;
    buttons->setSpacing(4);
    const struct {
        QString text;
        void (FilesPanel::*signal)();
    } entries[] = {{tr("New Session"), &FilesPanel::newSessionRequested},
                   {tr("New Audio File"), &FilesPanel::newFileRequested},
                   {tr("Open"), &FilesPanel::openRequested}};
    for (const auto &e : entries) {
        auto *b = new QPushButton(e.text, this);
        connect(b, &QPushButton::clicked, this, e.signal);
        buttons->addWidget(b);
    }
    buttons->addStretch(1);
    layout->addLayout(buttons);
    m_filter = new QLineEdit(this);
    m_filter->setObjectName("FilesFilter");
    m_filter->setPlaceholderText(tr("Filter by name"));
    m_filter->setClearButtonEnabled(true);
    connect(m_filter, &QLineEdit::textChanged, this, &FilesPanel::applyFilter);
    layout->addWidget(m_filter);
    auto *head = new QHBoxLayout;
    head->setContentsMargins(6, 2, 24, 0);
    auto *nameHead = new QLabel(tr("Name"), this);
    auto *statusHead = new QLabel(tr("Status"), this);
    auto *lengthHead = new QLabel(tr("Duration"), this);
    statusHead->setFixedWidth(44);
    lengthHead->setFixedWidth(52);
    lengthHead->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    for (QLabel *l : {nameHead, statusHead, lengthHead}) {
        l->setObjectName("Hint");
        QFont f = l->font();
        f.setPointSizeF(f.pointSizeF() * 0.85);
        l->setFont(f);
    }
    head->addWidget(nameHead, 1);
    head->addWidget(statusHead);
    head->addWidget(lengthHead);
    layout->addLayout(head);
    m_sessionsLabel->setContentsMargins(6, 4, 0, 0);
    layout->addWidget(m_sessionsLabel);
    layout->addWidget(m_sessions);
    m_list->setFrameShape(QFrame::NoFrame);
    m_sessions->setFrameShape(QFrame::NoFrame);
    layout->addWidget(m_list, 1);
    m_hint = new QLabel(tr("Drop audio files or folders anywhere in the window."), this);
    m_hint->setObjectName("Hint");
    m_hint->setWordWrap(true);
    m_hint->setAlignment(Qt::AlignLeft | Qt::AlignTop);
    m_hint->setContentsMargins(6, 4, 6, 4);
    layout->insertWidget(layout->indexOf(m_list), m_hint, 1);
    m_sessions->setMaximumHeight(110);
    connect(project, &Project::loaded, this, &FilesPanel::refreshSessions);
    connect(project, &Project::historyChanged, this, &FilesPanel::refreshSessions);
    connect(session, &Session::modeChanged, this, &FilesPanel::refreshSessions);
    connect(m_sessions, &QListWidget::itemClicked, this, [this](QListWidgetItem *item) {
        const int row = m_sessions->row(item);
        m_project->switchSession(row);
        m_session->setMultitrack(true);
    });
    // Several files can be picked (Ctrl+A picks them all), as upstream's 2.5.
    m_list->setSelectionMode(QAbstractItemView::ExtendedSelection);
    m_list->setSelectionRectVisible(true);
    connect(m_list, &QListWidget::itemSelectionChanged, this, &FilesPanel::paintPicked);
    // --- p2-motion: and again in a new theme's colours (once its palettes are in)
    connect(Theme::instance(), &Theme::changed, this, [this] { QTimer::singleShot(0, this, &FilesPanel::paintPicked); });
    // --- end p2-motion
    m_list->setContextMenuPolicy(Qt::CustomContextMenu);
    m_list->installEventFilter(this);
    m_list->viewport()->installEventFilter(this);
    m_sessions->viewport()->installEventFilter(this); // --- p2-sess // --- end p2-sess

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
    // --- p2-sess: a set-aside session drags onto the tracks as a session
    // clip (upstream files_panel.rs); the one in front does not.
    if (watched == m_sessions->viewport()) {
        if (event->type() == QEvent::MouseButtonPress) {
            const auto *m = static_cast<QMouseEvent *>(event);
            const int row = m_sessions->indexAt(m->position().toPoint()).row();
            m_dragSession = m->button() == Qt::LeftButton && row > 0 ? row : -1;
            m_dragFrom = m->position().toPoint();
        } else if (event->type() == QEvent::MouseMove && m_dragSession > 0) {
            const auto *m = static_cast<QMouseEvent *>(event);
            if ((m->buttons() & Qt::LeftButton) &&
                (m->position().toPoint() - m_dragFrom).manhattanLength() >= QApplication::startDragDistance()) {
                auto *mime = new QMimeData;
                mime->setData(kSessionMime, QByteArray::number(m_dragSession));
                mime->setText(m_project->sessionTitle(m_dragSession));
                auto *drag = new QDrag(this);
                drag->setMimeData(mime);
                m_dragSession = -1;
                drag->exec(Qt::CopyAction);
                return true;
            }
        }
    }
    // --- end p2-sess
    // Drag a file onto a track in the Multitrack to place it there.
    if (watched == m_list->viewport()) {
        if (event->type() == QEvent::MouseButtonPress) {
            const auto *m = static_cast<QMouseEvent *>(event);
            const QPoint at = m->position().toPoint();
            m_dragRow = m->button() == Qt::LeftButton ? m_list->indexAt(at).row() : -1;
            m_dragFrom = at;
            // A drag from a row's top or bottom edge (upstream's BAND_EDGE)
            // picks rows like a rubber band instead of dragging the file;
            // a click there still picks the row.
            if (m_dragRow >= 0) {
                const QRect r = m_list->visualRect(m_list->model()->index(m_dragRow, 0));
                if (at.y() < r.top() + kBandEdge || at.y() > r.bottom() - kBandEdge)
                    m_dragRow = -1;
            }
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
    // Ctrl+A in the list picks every file (not the audio's Select All);
    // Delete closes the picked files (not Edit > Delete), as upstream's.
    if (watched == m_list && event->type() == QEvent::ShortcutOverride &&
        (static_cast<QKeyEvent *>(event)->matches(QKeySequence::SelectAll) ||
         ((static_cast<QKeyEvent *>(event)->key() == Qt::Key_Delete ||
           static_cast<QKeyEvent *>(event)->key() == Qt::Key_Backspace) &&
          static_cast<QKeyEvent *>(event)->modifiers() == Qt::NoModifier && m_list->currentRow() >= 0))) {
        event->accept();
        return true;
    }
    if (watched == m_list && event->type() == QEvent::KeyPress) {
        const auto *k = static_cast<QKeyEvent *>(event);
        if (k->matches(QKeySequence::SelectAll)) {
            m_list->selectAll();
            return true;
        }
        if ((k->key() == Qt::Key_Delete || k->key() == Qt::Key_Backspace) && m_list->currentRow() >= 0) {
            // Every picked file, the last first so the rows hold.
            QList<int> rows;
            for (const QListWidgetItem *it : m_list->selectedItems())
                rows << m_list->row(it);
            if (rows.isEmpty())
                rows << m_list->currentRow();
            std::sort(rows.begin(), rows.end(), std::greater<int>());
            for (int r : std::as_const(rows))
                Q_EMIT closeRequested(r);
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
        // --- p2-sess: upstream's words for a set-aside one
        item->setToolTip(i == 0 ? tr("In front in the Multitrack")
                                : tr("Set aside with its unsaved changes. Double-click to bring it to the front, or "
                                     "drag it onto a track to put its mix in as a session clip."));
        // --- end p2-sess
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
        auto *status = new QLabel(dirty ? tr("Edited") : m_session->documentPath(i).isEmpty() ? tr("New") : tr("Ready"), row);
        auto *length = new QLabel(formatTime(m_session->documentDuration(i)), row);
        for (QLabel *l : {status, length}) {
            l->setObjectName("Hint");
            QFont f = l->font();
            f.setPointSizeF(f.pointSizeF() * 0.85);
            l->setFont(f);
        }
        status->setFixedWidth(44);
        length->setFixedWidth(52);
        length->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
        h->addWidget(label, 1);
        h->addWidget(status);
        h->addWidget(length);
        h->addWidget(close);
        m_list->setItemWidget(item, row);
    }
    m_list->setCurrentRow(m_session->currentIndex());
    paintPicked();
    m_hint->setVisible(n == 0);
    m_list->setVisible(n > 0);
    applyFilter();
}

void FilesPanel::applyFilter() {
    const QString f = m_filter->text().trimmed();
    for (int i = 0; i < m_list->count(); ++i)
        m_list->item(i)->setHidden(!f.isEmpty() && !m_session->documentName(i).contains(f, Qt::CaseInsensitive));
}

void FilesPanel::paintPicked() {
    // A picked row's words in the highlight's own text colour, so they read
    // on the wash.
    for (int i = 0; i < m_list->count(); ++i) {
        QWidget *row = m_list->itemWidget(m_list->item(i));
        if (!row)
            continue;
        const bool picked = m_list->item(i)->isSelected();
        const QColor on = m_list->palette().color(QPalette::HighlightedText);
        for (QLabel *l : row->findChildren<QLabel *>()) {
            if (l->objectName() != QLatin1String("Hint")) {
                l->setForegroundRole(picked ? QPalette::HighlightedText : QPalette::WindowText);
            } else {
                // The dim columns too (the theme's style colours them).
                l->setStyleSheet(picked ? QStringLiteral("color: rgba(%1, %2, %3, %4);").arg(on.red()).arg(on.green()).arg(on.blue())
                                              .arg(Retro::on() ? 255 : 200) // --- p2-motion: all white on win95's navy // --- end p2-motion
                                        : QString());
            }
        }
        // --- p2-motion: on Grey Desktop '95's navy row the close button's
        // cross turns white too (upstream's retro.rs whitens all text there;
        // Retro's style reads `onNavy`).
        for (QToolButton *b : row->findChildren<QToolButton *>()) {
            QPalette pal;
            if (picked && Retro::on()) {
                pal = b->palette();
                pal.setColor(QPalette::ButtonText, Retro::kWhite);
            }
            b->setPalette(pal);
            b->setProperty("onNavy", picked && Retro::on()); // the win95 style's own label colour
            b->update();
        }
        // --- end p2-motion
    }
}
