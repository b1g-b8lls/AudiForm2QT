// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.
#include "views/WaveformEditor.h"

#include "Prefs.h"

#include <QScrollBar>
#include <QSettings>
#include <QSplitter>
#include <QSignalBlocker>
#include <QVBoxLayout>
#include <cmath>

#include "Session.h"
#include "views/SpectralTools.h"
#include "views/SpectralView.h"
#include "views/TimeRuler.h"
#include "views/TimeView.h"
#include "views/WaveformView.h"

namespace {
constexpr double kZoomStep = 2.0;
// The scrollbar counts in thousandths of the view's width.
constexpr int kScrollUnitsPerView = 1000;
} // namespace

WaveformEditor::WaveformEditor(Session *session, QWidget *parent)
    : QWidget(parent), m_session(session), m_tools(new SpectralTools(this)), m_view(new TimeView(this)) {
    m_ruler = new TimeRuler(session, m_view, WaveformView::kLabelWidth, this);
    m_split = new QSplitter(Qt::Vertical, this);
    m_split->setObjectName("WaveformSplit");
    m_split->setChildrenCollapsible(false);
    m_wave = new WaveformView(session, m_view, m_split);
    m_spectral = new SpectralView(session, m_view, m_tools, m_split);
    m_split->addWidget(m_wave);
    m_split->addWidget(m_spectral);
    m_split->setStretchFactor(0, 1);
    m_split->setStretchFactor(1, 1);
    m_scroll = new QScrollBar(Qt::Horizontal, this);

    QSettings settings;
    m_split->restoreState(settings.value("editor/split").toByteArray());
    m_spectral->setVisible(settings.value("editor/spectral", true).toBool());
    connect(m_split, &QSplitter::splitterMoved, this,
            [this] { QSettings().setValue("editor/split", m_split->saveState()); });

    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);
    layout->addWidget(m_ruler);
    layout->addWidget(m_split, 1);
    layout->addWidget(m_scroll);

    connect(session, &Session::currentChanged, this, &WaveformEditor::frontChanged);
    connect(session, &Session::loaded, this, [this] {
        // Save As lands here too: the view stays as long as the length does.
        if (std::abs(m_session->duration() - m_lastDuration) > 1e-9 || m_view->duration() == 0) {
            m_lastDuration = m_session->duration();
            m_view->setDuration(m_session->duration(), true);
        }
    });
    // Going to a marker shows it.
    connect(session, &Session::revealRequested, this, &WaveformEditor::reveal);
    // A spectral tool needs the spectrum.
    connect(m_tools, &SpectralTools::toolChanged, this, [this](SpectralTools::Tool t) {
        if (t != SpectralTools::TimeSelect && !isSpectralVisible())
            setSpectralVisible(true);
    });
    connect(session, &Session::audioChanged, this, [this] {
        // Showing the whole file before the edit: still whole after it.
        const bool wasWhole = m_view->length() >= m_view->duration() - 1e-9;
        m_lastDuration = m_session->duration();
        m_view->setDuration(m_session->duration(), wasWhole);
    });
    connect(session, &Session::positionChanged, this, &WaveformEditor::followPlayhead);
    connect(m_view, &TimeView::changed, this, &WaveformEditor::syncScrollBar);
    connect(m_scroll, &QScrollBar::valueChanged, this, [this](int v) {
        m_view->setRange(v * m_view->length() / kScrollUnitsPerView, m_view->length());
    });
    syncScrollBar();
}

void WaveformEditor::frontChanged() {
    // Keep the view of the file going behind; restore the one in front.
    if (m_frontId >= 0)
        m_views.insert(m_frontId, {m_view->start(), m_view->length()});
    m_frontId = m_session->currentId();
    m_lastDuration = m_session->duration();
    const auto it = m_views.constFind(m_frontId);
    if (it != m_views.constEnd()) {
        m_view->setDuration(m_session->duration(), false);
        m_view->setRange(it->first, it->second);
    } else {
        m_view->setDuration(m_session->duration(), true);
    }
}

void WaveformEditor::reveal(double t) {
    // Scrolls to `t` when it is out of sight (upstream's reveal_time).
    if (m_view->length() > 0 && !m_view->contains(t))
        m_view->setRange(t - m_view->length() * 0.1, m_view->length());
}

void WaveformEditor::syncScrollBar() {
    const QSignalBlocker block(m_scroll);
    const double len = m_view->length();
    const double hidden = std::max(0.0, m_view->duration() - len);
    if (len <= 0 || hidden <= 0) {
        m_scroll->setRange(0, 0);
        return;
    }
    m_scroll->setRange(0, static_cast<int>(std::lround(hidden / len * kScrollUnitsPerView)));
    m_scroll->setPageStep(kScrollUnitsPerView);
    m_scroll->setSingleStep(kScrollUnitsPerView / 10);
    m_scroll->setValue(static_cast<int>(std::lround(m_view->start() / len * kScrollUnitsPerView)));
}

void WaveformEditor::followPlayhead(double t) {
    // Page along with playback: when it runs off the right edge (or is
    // off to the left), the view jumps to put it near the left.
    if (Prefs::followPlayhead() && !m_view->contains(t))
        m_view->setRange(t - m_view->length() * 0.05, m_view->length());
}

double WaveformEditor::zoomAnchor() const {
    if (m_session->isPlaying() && m_view->contains(m_session->position()))
        return m_session->position();
    if (m_view->contains(m_session->cursor()))
        return m_session->cursor();
    return m_view->start() + m_view->length() / 2;
}

void WaveformEditor::zoomIn() { m_view->zoomAt(kZoomStep, zoomAnchor()); }
void WaveformEditor::zoomOut() { m_view->zoomAt(1.0 / kZoomStep, zoomAnchor()); }
void WaveformEditor::zoomFull() { m_view->fit(); }

void WaveformEditor::zoomToSelection() {
    if (m_session->hasSelection())
        m_view->setRange(m_session->selectionStart(), m_session->selectionEnd() - m_session->selectionStart());
}

bool WaveformEditor::isSpectralVisible() const { return !m_spectral->isHidden(); }

void WaveformEditor::setSpectralVisible(bool on) {
    m_spectral->setVisible(on);
    QSettings().setValue("editor/spectral", on);
}

void WaveformEditor::ampIn() { m_wave->zoomAmp(1); }
void WaveformEditor::ampOut() { m_wave->zoomAmp(-1); }
void WaveformEditor::ampReset() { m_wave->resetAmp(); }
