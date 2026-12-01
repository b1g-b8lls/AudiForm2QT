// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.
#include "multitrack/MultitrackEditor.h"

#include "Prefs.h"

#include <QGridLayout>
#include <QScrollBar>
#include <QSignalBlocker>
#include <cmath>

#include "Project.h"
#include "multitrack/MultitrackView.h"
#include "multitrack/OverviewStrip.h"
#include "multitrack/TrackHeaders.h"
#include "views/TimeRuler.h"
#include "views/TimeView.h"

namespace {
constexpr int kScrollUnitsPerView = 1000;
// The timeline reaches this far past the last clip (and at least this long).
constexpr double kRoomAfter = 30.0, kMinLength = 60.0;
} // namespace

MultitrackEditor::MultitrackEditor(Project *project, QWidget *parent)
    : QWidget(parent), m_project(project), m_view(new TimeView(this)) {
    m_view->setMinLength(0.002);
    m_ruler = new TimeRuler(project->session(), m_view, 0, this);
    m_ruler->setProject(project);
    m_headers = new TrackHeaders(project, this);
    m_lanes = new MultitrackView(project, m_view, this);
    m_hscroll = new QScrollBar(Qt::Horizontal, this);
    m_vscroll = new QScrollBar(Qt::Vertical, this);

    auto *g = new QGridLayout(this);
    g->setContentsMargins(0, 0, 0, 0);
    g->setSpacing(0);
    auto *corner = new QWidget(this);
    corner->setFixedWidth(TrackHeaders::kWidth);
    m_overview = new OverviewStrip(project, m_view, this);
    g->addWidget(corner, 0, 0, 2, 1);
    g->addWidget(m_overview, 0, 1);
    g->addWidget(m_ruler, 1, 1);
    g->addWidget(m_headers, 2, 0);
    g->addWidget(m_lanes, 2, 1);
    g->addWidget(m_vscroll, 2, 2);
    g->addWidget(m_hscroll, 3, 1);
    g->setColumnStretch(1, 1);
    g->setRowStretch(2, 1);

    connect(project, &Project::loaded, this, [this] { syncDuration(true); });
    connect(project, &Project::changed, this, [this] {
        syncDuration(false);
        syncScrollBars();
    });
    connect(m_view, &TimeView::changed, this, &MultitrackEditor::syncScrollBars);
    connect(m_lanes, &MultitrackView::scrolled, this, [this](int px) {
        m_headers->setScroll(px);
        syncScrollBars();
    });
    connect(m_hscroll, &QScrollBar::valueChanged, this, [this](int v) {
        m_view->setRange(v * m_view->length() / kScrollUnitsPerView, m_view->length());
    });
    connect(m_vscroll, &QScrollBar::valueChanged, m_lanes, &MultitrackView::setScroll);
    // Page along with playback.
    connect(project->session(), &Session::positionChanged, this, [this](double t) {
        if (Prefs::followPlayhead() && m_project->session()->isMultitrack() && !m_view->contains(t))
            m_view->setRange(t - m_view->length() * 0.05, m_view->length());
    });
    syncDuration(true);
}

void MultitrackEditor::syncDuration(bool fit) {
    const double d = std::max(kMinLength, m_project->duration() + kRoomAfter);
    if (fit) {
        // A session shows its clips (with a little room), or a minute.
        m_view->setDuration(d, false);
        m_view->setRange(0, m_project->duration() > 0 ? m_project->duration() * 1.1 : kMinLength);
    } else if (std::abs(d - m_view->duration()) > 1e-9) {
        m_view->setDuration(d, false);
    }
    syncScrollBars();
}

void MultitrackEditor::syncScrollBars() {
    {
        const QSignalBlocker b(m_hscroll);
        const double len = m_view->length();
        const double hidden = std::max(0.0, m_view->duration() - len);
        m_hscroll->setRange(0, len > 0 ? static_cast<int>(std::lround(hidden / len * kScrollUnitsPerView)) : 0);
        m_hscroll->setPageStep(kScrollUnitsPerView);
        m_hscroll->setSingleStep(kScrollUnitsPerView / 10);
        if (len > 0)
            m_hscroll->setValue(static_cast<int>(std::lround(m_view->start() / len * kScrollUnitsPerView)));
    }
    const QSignalBlocker b(m_vscroll);
    m_vscroll->setRange(0, std::max(0, m_lanes->contentHeight() - m_lanes->height()));
    m_vscroll->setPageStep(std::max(1, m_lanes->height()));
    m_vscroll->setSingleStep(24);
    m_vscroll->setValue(m_lanes->scroll());
}

void MultitrackEditor::zoomIn() {
    const double c = m_view->contains(m_project->cursor()) ? m_project->cursor() : m_view->start() + m_view->length() / 2;
    m_view->zoomAt(2.0, c);
}

void MultitrackEditor::zoomOut() {
    const double c = m_view->contains(m_project->cursor()) ? m_project->cursor() : m_view->start() + m_view->length() / 2;
    m_view->zoomAt(0.5, c);
}

void MultitrackEditor::zoomFull() { m_view->setRange(0, m_project->duration() > 0 ? m_project->duration() * 1.05 : kMinLength); }

void MultitrackEditor::zoomToSelection() {
    if (m_project->hasSelection())
        m_view->setRange(m_project->selectionStart(), m_project->selectionEnd() - m_project->selectionStart());
}
