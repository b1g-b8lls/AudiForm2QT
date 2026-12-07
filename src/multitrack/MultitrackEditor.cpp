// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.
#include "multitrack/MultitrackEditor.h"

#include "Prefs.h"

#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QSettings>
#include <QToolButton>
#include <QVBoxLayout>
#include "Session.h"
#include "rust/cxx.h"
#include "af2_bridge_cxx/lib.h"
#include "widgets/Chrome.h"
#include "widgets/Knob.h"
#include <QScrollBar>
#include <QSignalBlocker>
#include <cmath>

#include "Project.h"
#include "multitrack/MultitrackView.h"
#include "multitrack/OverviewStrip.h"
#include "multitrack/Snapping.h"
#include <QMenu>
#include "multitrack/TrackHeaders.h"
#include "multitrack/VideoRow.h" // --- media
#include "views/TimeRuler.h"
#include "views/TimeView.h"

namespace {
constexpr int kScrollUnitsPerView = 1000;
// The timeline reaches this far past the last clip (and at least this long).
constexpr double kRoomAfter = 30.0, kMinLength = 60.0;

QToolButton *stripButton(QWidget *parent, Chrome::Glyph g, const QString &tip) {
    auto *b = new QToolButton(parent);
    b->setObjectName("HeadKey");
    b->setIcon(Chrome::icon(g));
    b->setIconSize(QSize(15, 15));
    b->setFixedSize(24, 22);
    b->setCheckable(true);
    b->setToolTip(tip);
    b->setFocusPolicy(Qt::NoFocus);
    return b;
}
} // namespace

// The strip over the headers, as upstream's: what the headers show (Mix,
// Routing, Effects), the metronome, snapping.
HeaderStrip::HeaderStrip(Project *project, TrackHeaders *headers, QWidget *parent)
    : QWidget(parent), m_project(project) {
    setObjectName("HeaderStrip");
    auto *h = new QHBoxLayout(this);
    h->setContentsMargins(6, 4, 4, 4);
    h->setSpacing(2);
    const struct {
        TrackHeaders::View v;
        Chrome::Glyph g;
        const char *tip;
    } views[] = {{TrackHeaders::Mix, Chrome::Glyph::Mix, "Mix: level, pan, input and output"},
                 {TrackHeaders::Routing, Chrome::Glyph::Routing, "Routing: inputs, outputs and sends"},
                 {TrackHeaders::Effects, Chrome::Glyph::Mix, "Effects: every track's rack"}};
    for (const auto &e : views) {
        QToolButton *b = stripButton(this, e.g, tr(e.tip));
        b->setObjectName(QStringLiteral("HeaderView%1").arg(int(e.v)));
        if (e.v == TrackHeaders::Effects) {
            b->setIcon({});
            b->setText(QStringLiteral("fx"));
        }
        b->setChecked(TrackHeaders::view() == e.v);
        b->setAutoExclusive(true);
        const TrackHeaders::View v = e.v;
        connect(b, &QToolButton::clicked, headers, [headers, v] { headers->setView(v); });
        h->addWidget(b);
    }
    h->addSpacing(8);
    m_metronome = stripButton(this, Chrome::Glyph::Metronome, tr("Metronome"));
    m_metronome->setObjectName("StripMetronome");
    connect(m_metronome, &QToolButton::clicked, this, [this](bool on) {
        if (m_project->session()->editor().mt_set_metronome(on))
            m_project->notifyEdited();
    });
    h->addWidget(m_metronome);
    // Snapping: a click turns ruler marks on and off; right-click: what
    // clip edges snap to and how strongly (upstream 2.5.2).
    QToolButton *snap = stripButton(this, Chrome::Glyph::Snap, tr("Snapping"));
    snap->setObjectName("StripSnap");
    snap->setChecked(Snapping::ruler());
    connect(snap, &QToolButton::clicked, this, [](bool on) { Snapping::setRuler(on); });
    connect(Snapping::instance(), &Snapping::changed, snap, [snap] {
        const QSignalBlocker b(snap);
        snap->setChecked(Snapping::ruler());
    });
    snap->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(snap, &QWidget::customContextMenuRequested, snap, [snap](const QPoint &at) {
        QMenu menu(snap);
        Snapping::fillMenu(&menu);
        menu.exec(snap->mapToGlobal(at));
    });
    h->addWidget(snap);
    h->addStretch(1);
    connect(project, &Project::changed, this, &HeaderStrip::sync);
    connect(project, &Project::loaded, this, &HeaderStrip::sync);
    sync();
}

void HeaderStrip::sync() {
    const QSignalBlocker b(m_metronome);
    m_metronome->setChecked(m_project->hasSession() && m_project->session()->editor().mt_tempo().metronome);
}

// The master's header under the tracks, as upstream's master_header.
MasterHeader::MasterHeader(Project *project, QWidget *parent) : QWidget(parent), m_project(project) {
    setObjectName("MasterHeader");
    setAttribute(Qt::WA_StyledBackground);
    QFont small = font();
    small.setPointSizeF(std::max(7.0, small.pointSizeF() * 0.82));
    auto *v = new QVBoxLayout(this);
    v->setContentsMargins(8, 4, 6, 4);
    v->setSpacing(2);
    auto *top = new QHBoxLayout;
    auto *name = new QLabel(tr("Master"), this);
    QFont bold = name->font();
    bold.setBold(true);
    name->setFont(bold);
    m_fx = new QToolButton(this);
    m_fx->setObjectName("Flat");
    m_fx->setFont(small);
    m_fx->setToolTip(tr("The master effects rack"));
    connect(m_fx, &QToolButton::clicked, this, &MasterHeader::rackRequested);
    top->addWidget(name, 1);
    top->addWidget(m_fx);
    v->addLayout(top);
    auto *mid = new QHBoxLayout;
    mid->setSpacing(3);
    auto dim = [this, small](const QString &t) {
        auto *l = new QLabel(t, this);
        l->setObjectName("Hint");
        l->setFont(small);
        return l;
    };
    m_volume = new Knob(this);
    m_volume->setRange(-600, 120);
    m_volume->setSingleStep(10);
    m_volume->setToolTip(tr("Master volume (dB). Double-click for 0 dB."));
    auto *volText = new QLabel(this);
    volText->setObjectName("Accent");
    volText->setFont(small);
    volText->setMinimumWidth(32);
    m_volume->setValueLabel(volText, [](int v) { return QString::asprintf("%+.1f", v / 10.0); });
    m_pan = new Knob(this);
    m_pan->setRange(-100, 100);
    m_pan->setSingleStep(5);
    m_pan->setToolTip(tr("Master pan. Double-click for centre."));
    auto *panText = new QLabel(this);
    panText->setObjectName("Accent");
    panText->setFont(small);
    m_pan->setValueLabel(panText, ::panText);
    m_mono = new QToolButton(this);
    m_invert = new QToolButton(this);
    for (auto [b, g, tip] : {std::tuple{m_mono, Chrome::Glyph::Mono, tr("Mono: sum the master to mono")},
                             std::tuple{m_invert, Chrome::Glyph::Polarity, tr("Invert the master's polarity")}}) {
        b->setObjectName("HeadKey");
        b->setIcon(Chrome::icon(g));
        b->setIconSize(QSize(13, 13));
        b->setFixedSize(18, 18);
        b->setCheckable(true);
        b->setToolTip(tip);
    }
    mid->addWidget(dim(tr("Vol")));
    mid->addWidget(m_volume);
    mid->addWidget(volText);
    mid->addWidget(dim(tr("Pan")));
    mid->addWidget(m_pan);
    mid->addWidget(panText);
    mid->addStretch(1);
    mid->addWidget(m_mono);
    mid->addWidget(m_invert);
    v->addLayout(mid);
    m_device = dim(QString());
    v->addWidget(m_device);

    auto live = [this](Knob *k, auto set) {
        connect(k, &QAbstractSlider::sliderPressed, m_project, &Project::beginLive);
        connect(k, &QAbstractSlider::valueChanged, this, [this, k, set](int val) {
            if (m_syncing)
                return;
            const bool step = !k->isSliderDown();
            if (step)
                m_project->beginLive();
            set(val);
            if (step)
                m_project->endGesture(QStringLiteral("Master"));
        });
        connect(k, &QAbstractSlider::sliderReleased, this, [this] { m_project->endGesture(QStringLiteral("Master")); });
    };
    live(m_volume, [this](int val) { m_project->setMasterDb(val <= -600 ? -120.0f : val / 10.0f); });
    live(m_pan, [this](int val) { m_project->setMasterPan(val / 100.0f); });
    connect(m_mono, &QToolButton::clicked, this, [this](bool on) { m_project->setMasterFlag(false, on); });
    connect(m_invert, &QToolButton::clicked, this, [this](bool on) { m_project->setMasterFlag(true, on); });
    connect(project, &Project::changed, this, &MasterHeader::sync);
    connect(project, &Project::loaded, this, &MasterHeader::sync);
    connect(project->session(), &Session::deviceChanged, this, &MasterHeader::sync);
    sync();
}

void MasterHeader::sync() {
    if (!m_project->hasSession())
        return;
    m_syncing = true;
    const af2::MasterOpts o = m_project->masterOptions();
    if (!m_volume->isSliderDown())
        m_volume->setValue(o.db <= -60 ? -600 : static_cast<int>(std::lround(o.db * 10)));
    if (!m_pan->isSliderDown())
        m_pan->setValue(static_cast<int>(std::lround(o.pan * 100)));
    m_mono->setChecked(o.mono);
    m_invert->setChecked(o.invert);
    m_syncing = false;
    m_fx->setText(tr("fx %1").arg(m_project->session()->editor().rack_slots(1, 0).size()));
    const QString dev = m_project->session()->deviceDescription();
    m_device->setText(QStringLiteral("\u2190 ") + m_device->fontMetrics().elidedText(dev, Qt::ElideRight, 170));
    m_device->setToolTip(dev);
}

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
    auto *corner = new HeaderStrip(project, m_headers, this);
    corner->setFixedWidth(TrackHeaders::kWidth);
    m_master = new MasterHeader(project, this);
    m_master->setFixedWidth(TrackHeaders::kWidth);
    connect(m_master, &MasterHeader::rackRequested, this, &MultitrackEditor::masterRackRequested);
    m_overview = new OverviewStrip(project, m_view, this);
    g->addWidget(corner, 0, 0, 2, 1);
    g->addWidget(m_overview, 0, 1);
    g->addWidget(m_ruler, 1, 1);
    g->addWidget(m_headers, 2, 0);
    g->addWidget(m_lanes, 2, 1);
    g->addWidget(m_vscroll, 2, 2);
    g->addWidget(m_master, 3, 0, 2, 1);
    g->addWidget(m_hscroll, 3, 1);
    g->setColumnStretch(1, 1);
    g->setRowStretch(2, 1);
    // --- media: the session's video row under the ruler (upstream video.rs)
    VideoRow::install(g, corner, m_ruler, project, m_view);
    // --- end media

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
    // --- hdr: a track moved by its header scrolls the column near its edges
    connect(m_headers, &TrackHeaders::scrollBy, this, [this](int dy) { m_vscroll->setValue(m_vscroll->value() + dy); });
    // --- end hdr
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

void MultitrackEditor::scaleTrackHeights(double factor) {
    // H+ and H-: every track taller or shorter, one undo step.
    const QList<MtTrack> ts = m_project->tracks();
    if (ts.isEmpty())
        return;
    m_project->beginLive();
    for (const MtTrack &t : ts)
        m_project->setHeight(t.id, std::clamp(t.height * factor, 30.0, 600.0));
    m_project->endGesture(QStringLiteral("Track height"));
}
