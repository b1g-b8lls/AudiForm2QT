// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.
#include "widgets/HistoryPanel.h"

#include <QListWidget>
#include <QSignalBlocker>
#include <QVBoxLayout>

#include "Session.h"

HistoryPanel::HistoryPanel(Session *session, QWidget *parent)
    : QWidget(parent), m_session(session), m_list(new QListWidget(this)) {
    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->addWidget(m_list);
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
    if (!m_session->hasHistoryTarget())
        return;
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
}
