// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.
#include "views/WaveformEditor.h"
#include <QPaintEvent>
#include <QPixmap>
#include <QPainter>
#include <QPainterPath>
#include <QStackedLayout>
#include <cmath>
#include "Theme.h"
#include "multitrack/OverviewStrip.h"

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
#include "views/LevelHud.h" // --- chrome: the level knob

namespace {
constexpr double kZoomStep = 2.0;

// What the editor shows with no file, as upstream's: an invitation over a
// drawn wave.
class EmptyEditor : public QWidget {
public:
    explicit EmptyEditor(QWidget *parent) : QWidget(parent) {
        setObjectName("EmptyEditor");
        setAutoFillBackground(true);
        setBackgroundRole(QPalette::Base);
    }
    // --- step2-open: the files being read, said in place of the invitation
    void setOpening(const QStringList &names) {
        const QString text = names.isEmpty() ? QString() : tr("Opening %1…").arg(names.join(QStringLiteral(", ")));
        if (text != m_opening) {
            m_opening = text;
            update();
        }
    }
    // --- end step2-open

protected:
    void paintEvent(QPaintEvent *e) override {
        // Drawn once per size and look: the theme's chrome passing over it
        // (a running light round the panel) has it drawn again often.
        const qreal dpr = devicePixelRatioF();
        const QString key = QStringLiteral("%1x%2/%3/%4/%5/%6")
                                .arg(width())
                                .arg(height())
                                .arg(dpr)
                                .arg(Theme::instance()->colors().wave.rgba())
                                .arg(palette().cacheKey())
                                .arg(font().key()) +
                            m_opening; // --- step2-open
        if (key != m_key) {
            m_picture = QPixmap(size() * dpr);
            m_picture.setDevicePixelRatio(dpr);
            m_picture.fill(Qt::transparent);
            QPainter q(&m_picture);
            draw(q);
            m_key = key;
        }
        QPainter p(this);
        p.drawPixmap(e->rect(), m_picture, QRectF(QPointF(e->rect().topLeft()) * dpr, QSizeF(e->rect().size()) * dpr));
    }

private:
    QPixmap m_picture;
    QString m_key;
    QString m_opening; // --- step2-open

    void draw(QPainter &p) {
        p.setRenderHint(QPainter::Antialiasing);
        const QPalette &pal = palette();
        const double w = width(), mid = height() * 0.6;
        // A burst of wave across the middle.
        QPainterPath wave;
        const double amp = std::min(height() * 0.11, 44.0);
        for (int x = 0; x <= width(); x += 2) {
            const double u = (x - w * 0.5) / (w * 0.13);
            const double env = 0.12 + 0.88 * std::exp(-u * u);
            const double y = mid - amp * env * std::sin(x * 2 * M_PI / std::max(40.0, w / 22.0));
            x == 0 ? wave.moveTo(x, y) : wave.lineTo(x, y);
        }
        QColor c = Theme::instance()->colors().wave;
        p.setPen(QPen(c, 1.6));
        p.drawPath(wave);
        // The words, over it.
        QFont title = font();
        title.setPointSizeF(title.pointSizeF() * 1.45);
        p.setFont(title);
        p.setPen(pal.color(QPalette::Text));
        const double ty = mid - amp - 70;
        // --- step2-open
        if (!m_opening.isEmpty()) {
            p.drawText(QRectF(0, ty, w, 34), Qt::AlignCenter, m_opening);
            return;
        }
        // --- end step2-open
        p.drawText(QRectF(0, ty, w, 34), Qt::AlignCenter, tr("Open or drop an audio file to start"));
        QFont small = font();
        small.setPointSizeF(small.pointSizeF() * 0.9);
        p.setFont(small);
        p.setPen(pal.color(QPalette::PlaceholderText));
        p.drawText(QRectF(0, ty + 34, w, 20), Qt::AlignCenter,
                   tr("Ctrl+O to open \u2022 WAV, FLAC, MP3, OGG, M4A, AIFF, MOGG, DTS WAV and more"));
    }
};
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

    // The editor's page, and the one with no file.
    auto *page = new QWidget(this);
    auto *layout = new QVBoxLayout(page);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);
    m_ruler->setParent(page);
    m_split->setParent(page);
    m_scroll->setParent(page);
    m_overview = new OverviewStrip(session, m_view, page);
    layout->addWidget(m_overview);
    layout->addWidget(m_ruler);
    layout->addWidget(m_split, 1);
    layout->addWidget(m_scroll);
    // --- chrome: the level knob floats over the editor view (waveform and
    // spectrum), on the page above them (upstream level_hud.rs).
    m_hud = new LevelHud(session, m_split, m_wave, page);
    // --- end chrome
    m_pages = new QStackedLayout(this);
    m_pages->addWidget(page);
    auto *empty = new EmptyEditor(this);
    m_pages->addWidget(empty);
    // --- step2-open
    connect(session, &Session::loadingChanged, empty, [this, empty] { empty->setOpening(m_session->loading()); });
    // --- end step2-open
    auto showPage = [this, page] {
        m_pages->setCurrentWidget(m_session->isLoaded() ? page : m_pages->widget(1));
    };
    connect(session, &Session::loaded, this, showPage);
    connect(session, &Session::currentChanged, this, showPage);
    connect(session, &Session::documentsChanged, this, showPage);
    showPage();

    connect(session, &Session::currentChanged, this, &WaveformEditor::frontChanged);
    connect(session, &Session::currentChanged, this,
            [this] { m_session->editor().set_spectral_shown(isSpectralVisible()); });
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
    // A spectral selection keeps effects to its sounds only while it shows.
    m_session->editor().set_spectral_shown(on);
}

void WaveformEditor::ampIn() { m_wave->zoomAmp(1); }
void WaveformEditor::ampOut() { m_wave->zoomAmp(-1); }
void WaveformEditor::ampReset() { m_wave->resetAmp(); }
