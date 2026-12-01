// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.
#include "widgets/MarkersPanel.h"

#include <QComboBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QPushButton>
#include <QSettings>
#include <QSignalBlocker>
#include <QTimer>
#include <QTableWidget>
#include <QToolButton>
#include <QVBoxLayout>

#include "Session.h"
#include "TimeFormat.h"

namespace {
enum Column { Name, Time, Length, Kind, Remove, ColumnCount };
} // namespace

MarkersPanel::MarkersPanel(Session *session, QWidget *parent)
    : QWidget(parent), m_session(session), m_newKind(new QComboBox(this)), m_table(new QTableWidget(this)) {
    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    auto *top = new QHBoxLayout;
    top->setContentsMargins(4, 4, 4, 0);
    auto *add = new QPushButton(tr("Add at Playhead (M)"), this);
    add->setObjectName("AddMarkerButton");
    connect(add, &QPushButton::clicked, session, &Session::addMarkerAtPlayhead);
    m_newKind->addItems(Session::markerKindNames());
    m_newKind->setToolTip(tr("The kind new markers get"));
    m_newKind->setCurrentIndex(std::clamp(QSettings().value("markers/newKind", 0).toInt(), 0, m_newKind->count() - 1));
    session->setNewMarkerKind(m_newKind->currentIndex());
    connect(m_newKind, &QComboBox::currentIndexChanged, this, [this](int k) {
        m_session->setNewMarkerKind(k);
        QSettings().setValue("markers/newKind", k);
    });
    top->addWidget(add);
    top->addWidget(m_newKind);
    top->addStretch(1);
    layout->addLayout(top);
    layout->addWidget(m_table);

    m_table->setColumnCount(ColumnCount);
    m_table->setHorizontalHeaderLabels({tr("Name"), tr("Time"), tr("Length"), tr("Kind"), QString()});
    QHeaderView *header = m_table->horizontalHeader();
    header->setSectionResizeMode(QHeaderView::ResizeToContents);
    header->setSectionResizeMode(Name, QHeaderView::Stretch);
    header->setMinimumSectionSize(24);
    m_table->verticalHeader()->hide();
    m_table->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_table->setSelectionMode(QAbstractItemView::SingleSelection);
    m_table->setEditTriggers(QAbstractItemView::DoubleClicked | QAbstractItemView::EditKeyPressed);

    connect(session, &Session::markersChanged, this, &MarkersPanel::refresh);
    connect(session, &Session::currentChanged, this, &MarkersPanel::refresh);
    connect(session, &Session::modeChanged, this, &MarkersPanel::refresh);
    connect(m_table, &QTableWidget::cellClicked, this, [this](int row, int col) {
        if (col != Remove)
            m_session->goToMarker(row);
    });
    connect(m_table, &QTableWidget::itemChanged, this, [this](QTableWidgetItem *item) {
        if (!m_refreshing)
            commitRow(item->row());
    });
    refresh();
}

void MarkersPanel::commitRow(int row) {
    const QList<Marker> ms = m_session->markers();
    if (row < 0 || row >= ms.size())
        return;
    Marker m = ms[row];
    if (QTableWidgetItem *name = m_table->item(row, Name))
        m.name = name->text();
    if (QTableWidgetItem *t = m_table->item(row, Time)) {
        bool ok = false;
        const double v = parseTime(t->text(), &ok);
        if (ok)
            m.time = v;
    }
    if (QTableWidgetItem *l = m_table->item(row, Length)) {
        bool ok = false;
        const double v = parseTime(l->text(), &ok);
        if (ok)
            m.length = v;
    }
    if (auto *kind = qobject_cast<QComboBox *>(m_table->cellWidget(row, Kind)); kind && kind->currentIndex() >= 0 &&
                                                                                  m.kind < kind->count())
        m.kind = kind->currentIndex();
    m_session->updateMarker(row, m);
    // A bad time typed shows the old one again (after the edit is done).
    QTimer::singleShot(0, this, &MarkersPanel::refresh);
}

void MarkersPanel::refresh() {
    m_refreshing = true;
    const QList<Marker> ms = m_session->markers();
    const QStringList kinds = Session::markerKindNames();
    const int old = m_table->rowCount();
    m_table->setRowCount(static_cast<int>(ms.size()));
    for (int i = 0; i < ms.size(); ++i) {
        const Marker &m = ms[i];
        if (i >= old) {
            // A new row: its items and widgets, reused while it stays.
            for (int c : {Name, Time, Length})
                m_table->setItem(i, c, new QTableWidgetItem);
            m_table->item(i, Time)->setToolTip(tr("Double-click to type a new time"));
            m_table->item(i, Length)->setToolTip(tr("A range's length (empty for a point)"));
            auto *kind = new QComboBox(m_table);
            connect(kind, &QComboBox::activated, this, [this, i] { commitRow(i); });
            m_table->setCellWidget(i, Kind, kind);
            auto *remove = new QToolButton(m_table);
            remove->setText(QStringLiteral("\u2715"));
            remove->setAutoRaise(true);
            remove->setToolTip(tr("Remove this marker"));
            connect(remove, &QToolButton::clicked, this, [this, i] { m_session->removeMarker(i); });
            m_table->setCellWidget(i, Remove, remove);
        }
        m_table->item(i, Name)->setText(m.name);
        m_table->item(i, Time)->setText(formatTime(m.time));
        m_table->item(i, Length)->setText(m.length > 1e-9 ? formatTime(m.length) : QString());
        auto *kind = qobject_cast<QComboBox *>(m_table->cellWidget(i, Kind));
        const QSignalBlocker block(kind);
        kind->clear();
        kind->addItems(kinds);
        if (m.kind < kinds.size()) {
            kind->setCurrentIndex(m.kind);
        } else {
            // A kind from another program: shown, kept as it is.
            kind->addItem(tr("Other"));
            kind->setCurrentIndex(kind->count() - 1);
        }
    }
    m_refreshing = false;
}
