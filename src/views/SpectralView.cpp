// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.
#include "views/SpectralView.h"

#include "Theme.h"

#include <QActionGroup>
#include <QContextMenuEvent>
#include <QCoreApplication>
#include <QFrame>
#include <QHBoxLayout>
#include <QMenu>
#include <QMouseEvent>
#include <QPainter>
#include <QSettings>
#include <QThreadPool>
#include <QToolButton>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <memory>

#include "Session.h"
#include "views/TimeView.h"

namespace {
constexpr int kLogSteps = 4;      // af2_appcore::spectral::LOG_STEPS
constexpr int kDefaultLogStep = 1;
constexpr int kDefaultFft = 2048;
constexpr int kMaxChannels = 16;  // upstream's SPEC_MAX_CH
// Pictures larger than this are drawn scaled up (cost grows with width).
constexpr int kMaxCols = 4096, kMaxRows = 1024;
// The frequency scale's column at the right (upstream's SCALE_W).
constexpr double kScaleW = 46.0;
// How near an outline edge the pointer must be to take it (upstream's GRAB).
constexpr double kGrab = 5.0;
// A press must move this far to start a shape.
constexpr double kDragThreshold = 3.0;

QString qs(const rust::String &s) { return QString::fromUtf8(s.data(), static_cast<qsizetype>(s.size())); }

// Upstream's action bar: (label, tooltip, action, undo name).
struct BarAction {
    const char *label;
    const char *tip;
    int action;
    const char *name;
};
constexpr BarAction kActions[] = {
    {"−12 dB", "Reduce Selected Area 12 dB", 0, "Reduce Selected Area 12 dB"},
    {"−24 dB", "Reduce Selected Area 24 dB", 1, "Reduce Selected Area 24 dB"},
    {"Remove", "Remove Selected Area", 2, "Remove Selected Area"},
    {"Repair", "Fill the area from the level just before and after it", 3, "Repair"},
};
} // namespace

SpectralView::SpectralView(Session *session, TimeView *view, SpectralTools *tools, QWidget *parent)
    : TimeLaneView(session, view, parent), m_tools(tools) {
    setMinimumHeight(60);
    setMouseTracking(true);
    const QSettings settings;
    m_logStep = std::clamp(settings.value("spectral/logStep", kDefaultLogStep).toInt(), 0, kLogSteps);
    m_fft = std::clamp(settings.value("spectral/fft", kDefaultFft).toInt(), 512, 16384);
    session->setSpectralFft(m_fft);
    // A new theme: its spectrum colours.
    connect(Theme::instance(), &Theme::changed, this, [this] {
        m_image = QImage();
        m_imageKey = Key();
        invalidate();
    });

    // The floating bar over a selection.
    m_bar = new QFrame(this);
    m_bar->setObjectName("SpectralActionBar");
    m_bar->setFrameShape(QFrame::StyledPanel);
    m_bar->setAutoFillBackground(true);
    auto *row = new QHBoxLayout(m_bar);
    row->setContentsMargins(3, 2, 3, 2);
    row->setSpacing(3);
    auto addButton = [this, row](const QString &text, const QString &tip) {
        auto *b = new QToolButton(m_bar);
        b->setText(text);
        b->setToolTip(tip);
        b->setAutoRaise(true);
        row->addWidget(b);
        return b;
    };
    QToolButton *play = addButton(tr("▶ Play"),
                                  tr("Play Selected Area: just these sounds, from the selection's start to its end"));
    connect(play, &QToolButton::clicked, session, &Session::playSelectedArea);
    for (const BarAction &a : kActions) {
        QToolButton *b = addButton(tr(a.label), tr(a.tip));
        b->setObjectName(QString::fromLatin1(a.name));
        const int action = a.action;
        const QString name = tr(a.name);
        connect(b, &QToolButton::clicked, this, [this, action, name] { runAction(action, name); });
        m_barEdits << b;
    }
    QToolButton *clear = addButton(QStringLiteral("✕"), tr("Clear the spectral selection"));
    connect(clear, &QToolButton::clicked, session, &Session::clearSpecSelection);
    m_bar->hide();

    auto refresh = [this] {
        updateSelectionPicture();
        placeBar();
        update();
    };
    connect(session, &Session::specSelectionChanged, this, refresh);
    connect(session, &Session::currentChanged, this, refresh);
    connect(view, &TimeView::changed, this, refresh);
    connect(tools, &SpectralTools::toolChanged, this, refresh);
    connect(tools, &SpectralTools::brushChanged, this, qOverload<>(&QWidget::update));
    connect(session, &Session::specProgress, this, [this](float p) {
        for (QToolButton *b : std::as_const(m_barEdits))
            b->setEnabled(p < 0);
    });
}

void SpectralView::setLogStep(int step) {
    step = std::clamp(step, 0, kLogSteps);
    if (step == m_logStep)
        return;
    m_logStep = step;
    QSettings().setValue("spectral/logStep", step);
    invalidate();
    updateSelectionPicture();
    placeBar();
}

void SpectralView::setFftSize(int size) {
    if (size == m_fft)
        return;
    m_fft = size;
    QSettings().setValue("spectral/fft", size);
    m_session->setSpectralFft(size);
    invalidate();
}

int SpectralView::laneCount() const { return std::clamp(m_session->channels(), 1, kMaxChannels); }

SpectralView::Key SpectralView::currentKey(qreal dpr) const {
    const int n = laneCount();
    Key k;
    k.doc = m_session->currentId();
    k.version = m_session->version();
    k.start = m_view->start();
    k.length = m_view->length();
    k.cols = std::clamp(static_cast<int>(std::lround((width() - kLabelWidth) * dpr)), 1, kMaxCols);
    k.rows = std::clamp(static_cast<int>(std::lround(height() * dpr / n)), 1, kMaxRows);
    k.fft = m_fft;
    k.logStep = m_logStep;
    return k;
}

void SpectralView::drawContent(QPainter &p, qreal dpr) {
    const Key key = currentKey(dpr);
    const QRectF area(kLabelWidth, 0, width() - kLabelWidth, height());
    p.fillRect(area, Theme::instance()->colors().quiet); // the quietest colour

    if (!m_image.isNull() && m_imageKey.doc == key.doc && m_imageKey.version == key.version) {
        // The picture where its time falls now (exact when the view has
        // not moved since it was asked for, stretched otherwise).
        const double x0 = timeToX(m_imageKey.start);
        const double x1 = timeToX(m_imageKey.start + m_imageKey.length);
        p.setRenderHint(QPainter::SmoothPixmapTransform, !(key == m_imageKey));
        p.save();
        p.setClipRect(area);
        p.drawImage(QRectF(x0, 0, x1 - x0, height()), m_image);
        p.restore();
    }
    if (!(key == m_imageKey))
        request(key);

    // Lane dividers, names and the frequency scale.
    const int n = laneCount();
    const double laneH = bandHeight();
    for (int ch = 0; ch < n; ++ch) {
        const double top = ch * laneH;
        if (ch > 0) {
            p.setPen(palette().color(QPalette::Mid));
            p.drawLine(QPointF(0, top), QPointF(width(), top));
        }
        drawScale(p, top, laneH);
        if (n > 1) {
            p.setPen(QColor(255, 255, 255, 170));
            p.drawText(QRectF(kLabelWidth + 4, top + 2, 40, 16), Qt::AlignLeft | Qt::AlignTop, channelName(ch));
        }
    }
}

// The frequency scale, as upstream (and Audiform 1) draws it: a column of
// its own at the right, a short mark off its left edge with the label
// beside it, and a heading at the top of each band.
void SpectralView::drawScale(QPainter &p, double top, double h) {
    const QPalette &pal = palette();
    const double x = width() - kScaleW;
    p.fillRect(QRectF(x, top, kScaleW, h), pal.color(QPalette::Window));
    QFont f = font();
    f.setPixelSize(10);
    p.setFont(f);
    QColor head = pal.color(QPalette::Highlight);
    head.setAlpha(220);
    p.setPen(head);
    p.drawText(QRectF(x + 7, top + 2, kScaleW - 7, 14), Qt::AlignLeft | Qt::AlignTop, tr("Hz"));
    const QColor dim = pal.color(QPalette::PlaceholderText);
    const bool labels = h >= 40;
    const double ny = nyquist();
    for (const af2::SpecTick &t :
         af2::spectral_ticks(ny, static_cast<uint8_t>(m_logStep), static_cast<float>(h), 16.0f)) {
        const double y = top + h - af2::spectral_pos(t.hz, ny, static_cast<uint8_t>(m_logStep)) * h;
        const double fromTop = y - top;
        if (fromTop < 18 || fromTop > h - 6)
            continue; // clear of the heading and of the band's foot
        p.setPen(dim);
        p.drawLine(QPointF(x, y), QPointF(x + 4, y));
        if (labels)
            p.drawText(QRectF(x + 7, y - 7, kScaleW - 7, 14), Qt::AlignLeft | Qt::AlignVCenter, qs(t.label));
    }
    p.setFont(font());
}

bool SpectralView::overScale(QPointF pos) const { return pos.x() >= width() - kScaleW; }

void SpectralView::request(const Key &key) {
    if (m_busy || !m_session->isLoaded())
        return; // the running render ends with a redraw, which asks again
    m_busy = true;
    const double rate = m_session->rate();
    const quint64 start = static_cast<quint64>(std::max(0.0, key.start * rate));
    const quint64 end = static_cast<quint64>(std::max(0.0, (key.start + key.length) * rate));
    auto job = std::make_shared<rust::Box<af2::SpectrumJob>>(m_session->spectrumJob());
    QPointer<SpectralView> self(this);
    QThreadPool::globalInstance()->start([job, key, start, end, self] {
        const int n = static_cast<int>((*job)->job_channels());
        QImage img;
        if (n > 0) {
            const rust::Vec<uint32_t> px = (*job)->render(start, end, key.cols, key.rows, key.fft,
                                                         static_cast<uint8_t>(key.logStep));
            img = QImage(key.cols, key.rows * n, QImage::Format_RGB32);
            for (int y = 0; y < img.height(); ++y)
                std::memcpy(img.scanLine(y), px.data() + static_cast<size_t>(y) * key.cols, key.cols * 4);
        }
        // Back on the UI thread, where the view may be gone.
        QMetaObject::invokeMethod(
            QCoreApplication::instance(),
            [self, key, img] {
                if (self)
                    self->finished(key, img);
            },
            Qt::QueuedConnection);
    });
}

void SpectralView::finished(const Key &key, const QImage &image) {
    m_busy = false;
    m_image = image;
    m_imageKey = key;
    invalidate(); // shows it, and asks again if the view moved meanwhile
    Q_EMIT rendered();
}

void SpectralView::contextMenuEvent(QContextMenuEvent *e) {
    QMenu menu(this);
    QMenu *scale = menu.addMenu(tr("Frequency Scale"));
    auto *scaleGroup = new QActionGroup(scale);
    const QString names[] = {tr("Linear"), tr("Slightly Logarithmic"), tr("Half Logarithmic"),
                             tr("Mostly Logarithmic"), tr("Logarithmic")};
    for (int i = 0; i <= kLogSteps; ++i) {
        QAction *a = scale->addAction(names[i]);
        a->setCheckable(true);
        a->setChecked(i == m_logStep);
        scaleGroup->addAction(a);
        connect(a, &QAction::triggered, this, [this, i] { setLogStep(i); });
    }
    QMenu *res = menu.addMenu(tr("Resolution (FFT Size)"));
    auto *resGroup = new QActionGroup(res);
    for (int size = 512; size <= 16384; size *= 2) {
        QAction *a = res->addAction(QString::number(size));
        a->setCheckable(true);
        a->setChecked(size == m_fft);
        resGroup->addAction(a);
        connect(a, &QAction::triggered, this, [this, size] { setFftSize(size); });
    }
    menu.exec(e->globalPos());
}

// --- Selection geometry ----------------------------------------------------------

double SpectralView::bandHeight() const { return static_cast<double>(height()) / laneCount(); }

double SpectralView::nyquist() const { return std::max(1, m_session->rate()) / 2.0; }

QPointF SpectralView::toScreen(int band, double t, double u) const {
    const double h = bandHeight();
    const double bottom = (band + 1) * h;
    const double pos = af2::spectral_pos(Session::uToHz(u), nyquist(), static_cast<uint8_t>(m_logStep));
    return {timeToX(t), bottom - pos * h};
}

double SpectralView::uAt(int band, double y) const {
    const double h = bandHeight();
    const double top = band * h;
    const double frac = std::clamp((top + h - y) / std::max(1.0, h), 0.0, 1.0);
    return Session::hzToU(af2::spectral_freq_at(frac, nyquist(), static_cast<uint8_t>(m_logStep)));
}

bool SpectralView::stretchable() const {
    return m_tools->isSpectral() && m_tools->tool() != SpectralTools::SpotRepair;
}

SpectralView::Edges SpectralView::edgeAt(const QPointF &pp) const {
    const SpecBounds b = m_session->specBounds();
    if (!b.valid || !stretchable())
        return {};
    const int k = laneAt(pp.y());
    const double x0 = timeToX(b.t0), x1 = timeToX(b.t1);
    const double yt = toScreen(k, b.t0, b.u1).y(), yb = toScreen(k, b.t0, b.u0).y();
    const bool inx = pp.x() > x0 - kGrab && pp.x() < x1 + kGrab;
    const bool iny = pp.y() > yt - kGrab && pp.y() < yb + kGrab;
    const double dl = std::abs(pp.x() - x0), dr = std::abs(pp.x() - x1);
    const double dt = std::abs(pp.y() - yt), db = std::abs(pp.y() - yb);
    Edges e;
    e.l = iny && dl < kGrab && dl <= dr;
    e.r = iny && dr < kGrab && dr < dl;
    e.t = inx && dt < kGrab && dt <= db;
    e.b = inx && db < kGrab && db < dt;
    return e;
}

Qt::CursorShape SpectralView::edgeCursor(Edges e) const {
    const bool h = e.l || e.r, v = e.t || e.b;
    if (h && v)
        return ((e.l && e.t) || (e.r && e.b)) ? Qt::SizeFDiagCursor : Qt::SizeBDiagCursor;
    return h ? Qt::SizeHorCursor : Qt::SizeVerCursor;
}

// --- Selection drawing -------------------------------------------------------------

void SpectralView::updateSelectionPicture() {
    if (!m_session->hasSpecSelection()) {
        m_selImage = QImage();
        m_selLines.clear();
        m_selKey = {};
        return;
    }
    SelKey key;
    key.version = m_session->specVersion();
    key.start = m_view->start();
    key.length = m_view->length();
    key.cols = std::clamp(static_cast<int>((width() - kLabelWidth) / 2), 8, 2048);
    key.rows = std::clamp(static_cast<int>(bandHeight() / 2), 8, 1024);
    key.logStep = m_logStep;
    if (key == m_selKey && !m_selImage.isNull())
        return;
    m_selKey = key;
    const af2::SpecPicture pic = m_session->editor().spec_picture(
        key.start, key.length, static_cast<uint32_t>(key.cols), static_cast<uint32_t>(key.rows),
        static_cast<uint8_t>(key.logStep));
    m_selImage = QImage(key.cols, key.rows, QImage::Format_ARGB32_Premultiplied);
    m_selImage.fill(Qt::transparent);
    QColor c = palette().color(QPalette::Highlight);
    c.setAlpha(90);
    const QRgb fill = qPremultiply(c.rgba());
    for (int r = 0; r < key.rows; ++r) {
        auto *line = reinterpret_cast<QRgb *>(m_selImage.scanLine(r));
        for (int col = 0; col < key.cols; ++col) {
            const size_t i = static_cast<size_t>(r) * key.cols + col;
            if (i < pic.mask.size() && pic.mask[i])
                line[col] = fill;
        }
    }
    m_selLines.clear();
    for (size_t i = 0; i + 3 < pic.lines.size(); i += 4)
        m_selLines.emplace_back(pic.lines[i], pic.lines[i + 1], pic.lines[i + 2], pic.lines[i + 3]);
}

void SpectralView::paintOverlay(QPainter &p) {
    const int n = laneCount();
    const double h = bandHeight();
    const QColor sel = palette().color(QPalette::Highlight);
    if (m_session->hasSpecSelection()) {
        updateSelectionPicture();
        const SpecBounds b = m_session->specBounds();
        for (int k = 0; k < n; ++k) {
            const QRectF band(kLabelWidth, k * h, width() - kLabelWidth, h);
            p.save();
            p.setClipRect(band.intersected(QRectF(kLabelWidth, 0, width() - kLabelWidth, height())));
            if (!m_selImage.isNull()) {
                p.setRenderHint(QPainter::SmoothPixmapTransform, true);
                p.drawImage(band, m_selImage);
                // One outline around everything selected.
                p.setPen(QPen(sel, 1));
                for (const QLineF &l : m_selLines)
                    p.drawLine(QPointF(band.left() + l.x1() * band.width(), band.top() + l.y1() * band.height()),
                               QPointF(band.left() + l.x2() * band.width(), band.top() + l.y2() * band.height()));
            }
            // Handles on the outline's edges and corners to stretch it.
            if (stretchable() && b.valid) {
                const double x0 = timeToX(b.t0), x1 = timeToX(b.t1);
                const double y0 = toScreen(k, b.t0, b.u1).y(), y1 = toScreen(k, b.t0, b.u0).y();
                const double xm = (x0 + x1) / 2, ym = (y0 + y1) / 2;
                const QPointF handles[] = {{x0, y0}, {xm, y0}, {x1, y0}, {x1, ym},
                                           {x1, y1}, {xm, y1}, {x0, y1}, {x0, ym}};
                p.setPen(QPen(palette().color(QPalette::Base), 1));
                p.setBrush(sel);
                for (const QPointF &c : handles)
                    p.drawRect(QRectF(c.x() - 2.5, c.y() - 2.5, 5, 5));
            }
            p.restore();
        }
    }
    // The brush under the pointer.
    const auto tool = m_tools->tool();
    if ((tool == SpectralTools::BrushSelect || tool == SpectralTools::SpotRepair) && m_hover.x() > kLabelWidth && !overScale(m_hover)) {
        p.setPen(QPen(sel, 1));
        p.setBrush(Qt::NoBrush);
        const double r = m_tools->brushPx() / 2.0;
        p.drawEllipse(m_hover, r, r);
    }
}

void SpectralView::placeBar() {
    const SpecBounds b = m_session->specBounds();
    const bool show = b.valid && m_session->isLoaded() && m_gesture != Gesture::Drawing &&
                      m_tools->tool() != SpectralTools::SpotRepair;
    if (!show) {
        m_bar->hide();
        return;
    }
    m_bar->adjustSize();
    const QSize s = m_bar->size();
    // At the selection's top right, kept inside the view.
    const QPointF tr = toScreen(0, b.t1, b.u1);
    const int x = std::clamp(static_cast<int>(tr.x()) - s.width(), int(kLabelWidth),
                             std::max(int(kLabelWidth), width() - int(kScaleW) - 4 - s.width()));
    const int y = std::clamp(static_cast<int>(tr.y()) - s.height() - 4, 0, std::max(0, height() - s.height()));
    m_bar->move(x, y);
    m_bar->show();
    m_bar->raise();
}

void SpectralView::runAction(int action, const QString &label) { m_session->runSpectral(action, label, false); }

void SpectralView::resizeEvent(QResizeEvent *e) {
    TimeLaneView::resizeEvent(e);
    m_selKey = {};
    placeBar();
}

// --- Pointer -----------------------------------------------------------------------

void SpectralView::mousePressEvent(QMouseEvent *e) {
    if (!m_tools->isSpectral() || !m_session->isLoaded() || e->position().x() < kLabelWidth ||
        overScale(e->position())) {
        TimeLaneView::mousePressEvent(e);
        return;
    }
    if (e->button() != Qt::LeftButton)
        return;
    m_pressPos = m_lastPos = e->position();
    m_shift = e->modifiers() & Qt::ShiftModifier;
    m_band = laneAt(e->position().y());
    const Edges edges = m_shift ? Edges{} : edgeAt(e->position());
    if (edges.any() &&
        m_session->editor().spec_stretch_begin(edges.l, edges.r, edges.t, edges.b, static_cast<uint8_t>(m_logStep))) {
        m_gesture = Gesture::Stretching;
        setCursor(edgeCursor(edges));
        return;
    }
    m_gesture = Gesture::Pending;
}

void SpectralView::mouseMoveEvent(QMouseEvent *e) {
    if (!m_tools->isSpectral()) {
        TimeLaneView::mouseMoveEvent(e);
        return;
    }
    m_hover = e->position();
    const QPointF pp = e->position();
    const double x = std::clamp<double>(pp.x(), kLabelWidth, width());
    const double t = std::clamp(xToTime(x), 0.0, m_session->duration());
    switch (m_gesture) {
    case Gesture::None: {
        const Edges ed = (e->modifiers() & Qt::ShiftModifier) ? Edges{} : edgeAt(pp);
        setCursor(ed.any() ? edgeCursor(ed) : (pp.x() < kLabelWidth || overScale(pp) ? Qt::ArrowCursor : Qt::CrossCursor));
        update();
        return;
    }
    case Gesture::Stretching: {
        const double h = bandHeight();
        const double ft = std::clamp(((m_band + 1) * h - pp.y()) / std::max(1.0, h), 0.0, 1.0);
        const double minT = std::max(m_view->length() * 0.002, 1e-4);
        m_session->editor().spec_stretch(t, ft, minT);
        m_session->specSelectionEdited();
        return;
    }
    case Gesture::Pending: {
        if (QLineF(pp, m_pressPos).length() < kDragThreshold)
            return;
        // The shape starts where the button went down.
        const auto tool = m_tools->tool();
        const int code = tool == SpectralTools::BoxSelect ? 0 : tool == SpectralTools::LassoSelect ? 1 : 2;
        const double t0 = std::clamp(xToTime(std::clamp<double>(m_pressPos.x(), kLabelWidth, width())), 0.0,
                                     m_session->duration());
        const double r = m_tools->brushPx() / 2.0;
        const double rt = std::max(1e-6, r / std::max(1.0, width() - double(kLabelWidth)) * m_view->length());
        const double ru =
            std::max(1e-4, std::abs(uAt(m_band, m_pressPos.y() - r) - uAt(m_band, m_pressPos.y() + r)) / 2);
        const quint64 harm = tool == SpectralTools::SpotRepair ? (1u << 1) : m_session->harmonics();
        m_session->editor().spec_begin(static_cast<uint8_t>(code), t0, uAt(m_band, m_pressPos.y()), rt, ru,
                                       m_shift && tool != SpectralTools::SpotRepair, harm);
        m_gesture = Gesture::Drawing;
        m_lastPos = m_pressPos;
        placeBar();
        [[fallthrough]];
    }
    case Gesture::Drawing: {
        const auto tool = m_tools->tool();
        const double spacing = tool == SpectralTools::LassoSelect ? 3.0 : std::max(m_tools->brushPx() / 6.0, 1.5);
        if (tool != SpectralTools::BoxSelect && QLineF(pp, m_lastPos).length() < spacing)
            return;
        m_lastPos = pp;
        m_session->editor().spec_extend(t, uAt(m_band, pp.y()));
        m_session->specSelectionEdited();
        return;
    }
    }
}

void SpectralView::mouseReleaseEvent(QMouseEvent *e) {
    if (m_gesture == Gesture::None) {
        TimeLaneView::mouseReleaseEvent(e);
        return;
    }
    if (e->button() != Qt::LeftButton)
        return;
    const Gesture g = m_gesture;
    m_gesture = Gesture::None;
    switch (g) {
    case Gesture::Stretching:
        m_session->editor().spec_stretch_end();
        break;
    case Gesture::Drawing: {
        const bool any = m_session->editor().spec_end();
        m_session->specSelectionEdited();
        if (any && m_tools->tool() == SpectralTools::SpotRepair)
            m_session->runSpectral(3, tr("Spot Repair"), true);
        break;
    }
    case Gesture::Pending:
        // A click: without Shift the spectral selection ends and the
        // cursor moves there.
        if (!m_shift) {
            m_session->clearSpecSelection();
            m_session->clearSelection();
            m_session->setCursor(xToTime(e->position().x()));
        }
        break;
    case Gesture::None:
        break;
    }
    placeBar();
    update();
}

void SpectralView::leaveEvent(QEvent *e) {
    m_hover = {-1, -1};
    update();
    TimeLaneView::leaveEvent(e);
}

QString SpectralView::pointerExtra(QPointF pos) const {
    if (!m_session->isLoaded())
        return {};
    const int band = std::clamp(static_cast<int>(pos.y() / bandHeight()), 0, laneCount() - 1);
    const double hz = Session::uToHz(uAt(band, pos.y()));
    if (!std::isfinite(hz) || hz < 0)
        return {};
    return hz >= 1000 ? tr("%1 kHz").arg(hz / 1000.0, 0, 'f', 2) : tr("%1 Hz").arg(std::lround(hz));
}
