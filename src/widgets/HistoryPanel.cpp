// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.
#include "widgets/HistoryPanel.h"

#include <QAction>
#include <QHBoxLayout>
#include <QLabel>
#include <QListWidget>
#include <QToolButton>
#include "widgets/Chrome.h"
#include <QSignalBlocker>
#include <QVBoxLayout>

#include "Session.h"

#include <tuple>

HistoryPanel::HistoryPanel(Session *session, QWidget *parent)
    : QWidget(parent), m_session(session), m_list(new QListWidget(this)) {
    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(4, 4, 4, 4);
    layout->setSpacing(4);
    auto *buttons = new QHBoxLayout;
    buttons->setSpacing(4);
    m_undo = new QToolButton(this);
    m_redo = new QToolButton(this);
    for (auto [b, glyph, text] : {std::tuple{m_undo, Chrome::Glyph::Undo, tr("Undo")},
                                  std::tuple{m_redo, Chrome::Glyph::Redo, tr("Redo")}}) {
        b->setObjectName("Flat");
        b->setIcon(Chrome::icon(glyph));
        b->setText(text);
        b->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
        b->setEnabled(false);
        buttons->addWidget(b);
    }
    buttons->addStretch(1);
    layout->addLayout(buttons);
    m_list->setFrameShape(QFrame::NoFrame);
    layout->addWidget(m_list, 1);
    m_count = new QLabel(this);
    m_count->setObjectName("Hint");
    layout->addWidget(m_count);
    m_list->setSelectionMode(QAbstractItemView::SingleSelection);

    connect(session, &Session::historyChanged, this, &HistoryPanel::refresh);
    connect(session, &Session::currentChanged, this, &HistoryPanel::refresh);
    connect(session, &Session::modeChanged, this, &HistoryPanel::refresh);
    connect(m_list, &QListWidget::itemClicked, this, [this](QListWidgetItem *item) {
        const int steps = m_list->row(item) - m_current;
        if (steps != 0)
            m_session->stepHistory(steps);
    });
    refresh();
}

// As upstream 2.5.2's History panel (panels.rs): the file as opened (or
// the session), then each step, then the steps that can be redone,
// dimmed; the point the file is at is marked and bold (not filled: some
// themes' selection colour is too close to their text). A click goes back
// or forward to that point.
void HistoryPanel::refresh() {
    const QSignalBlocker block(m_list);
    m_list->clear();
    if (!m_session->hasHistoryTarget()) {
        m_count->setText(tr("%1 undo step(s)").arg(0));
        return;
    }
    const QStringList undo = m_session->undoLabels();
    QStringList rows{m_session->isMultitrack() ? tr("☰ Session") : tr("🗁 Open")};
    for (const QStringList &part : {undo, m_session->redoLabels()})
        for (const QString &label : part)
            rows << QStringLiteral("• ") + tr(label.toUtf8().constData());
    m_current = static_cast<int>(undo.size());
    const QColor dim = palette().color(QPalette::PlaceholderText);
    const QString tip = tr("Click to go back or forward to this point");
    for (int k = 0; k < rows.size(); ++k) {
        auto *item = new QListWidgetItem(k == m_current ? QStringLiteral("▶ ") + rows[k] : rows[k], m_list);
        item->setToolTip(tip);
        if (k == m_current) {
            QFont f = item->font();
            f.setBold(true);
            item->setFont(f);
        } else if (k > m_current) {
            item->setForeground(dim);
        }
    }
    m_list->setCurrentRow(-1);
    m_list->scrollToItem(m_list->item(m_current));
    m_count->setText(tr("%1 undo step(s)").arg(m_current));
}

void HistoryPanel::setActions(QAction *undo, QAction *redo) {
    for (auto [b, a] : {std::pair{m_undo, undo}, std::pair{m_redo, redo}}) {
        connect(b, &QToolButton::clicked, a, &QAction::trigger);
        auto sync = [b, a] {
            b->setEnabled(a->isEnabled());
            b->setToolTip(a->text().remove('&'));
        };
        connect(a, &QAction::changed, b, sync);
        sync();
    }
    // --- menus: Edit > Redo is always there to pick (upstream's); the
    // panel's button still says whether there is a step to redo.
    auto redoState = [this] {
        const QString l = m_session->redoLabel();
        m_redo->setEnabled(!l.isEmpty());
        m_redo->setToolTip(l.isEmpty() ? tr("Redo") : tr("Redo %1").arg(tr(l.toUtf8().constData())));
    };
    disconnect(redo, &QAction::changed, m_redo, nullptr);
    connect(m_session, &Session::historyChanged, m_redo, redoState);
    connect(m_session, &Session::currentChanged, m_redo, redoState);
    connect(m_session, &Session::modeChanged, m_redo, redoState);
    redoState();
}
