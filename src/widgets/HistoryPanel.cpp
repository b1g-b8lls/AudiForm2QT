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

void HistoryPanel::refresh() {
    const QSignalBlocker block(m_list);
    m_list->clear();
    if (!m_session->hasHistoryTarget()) {
        m_count->setText(tr("%n undo step(s)", nullptr, 0));
        return;
    }
    m_list->addItem(tr("Opened"));
    const QStringList undo = m_session->undoLabels();
    m_list->addItems(undo);
    const QColor dim = palette().color(QPalette::PlaceholderText);
    for (const QString &label : m_session->redoLabels()) {
        auto *item = new QListWidgetItem(label, m_list);
        item->setForeground(dim);
    }
    m_current = static_cast<int>(undo.size());
    m_list->setCurrentRow(m_current);
    m_list->scrollToItem(m_list->currentItem());
    m_count->setText(tr("%n undo step(s)", nullptr, m_current));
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
}
