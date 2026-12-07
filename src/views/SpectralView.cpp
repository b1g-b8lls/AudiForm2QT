// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.
#include "views/SpectralView.h"

#include "Theme.h"

#include <QActionGroup>
#include <QContextMenuEvent>
#include <QDoubleSpinBox>
#include <QFormLayout>
#include <QWheelEvent>
#include <QWidgetAction>
#include <QCoreApplication>
#include <QFrame>
#include <QGuiApplication>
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
#include "views/Readable.h"
#include "views/TimeView.h"
#include "views/WheelInput.h"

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
        const QString name = QString::fromLatin1(a.name); // the undo label, in English (translated where shown)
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
    // A file opened since: its effects keep to a selection at this size.
    connect(session, &Session::currentChanged, this, [this] { m_session->setSpectralFft(m_fft); });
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
    af2::spectral_settle_floor(static_cast<uint8_t>(step)); // --- chrome: a zoom below a log scale's floor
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
    k.zoom = af2::spectral_zoom_version(); // --- chrome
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

// The frequency scale, as upstream (and Audiform 1) draws it: a short
// mark and the label beside it, and a heading at the top of each band.
// Since upstream 2.5 nothing is drawn behind it: flush to the right edge
// (as the waveform's dB scale is), the words sit on the spectrogram, each
// in the colour that reads on what is under it there.
void SpectralView::drawScale(QPainter &p, double top, double h) {
    const QPalette &pal = palette();
    const double x = width();
    auto wordCol = [&](double y, QList<QColor> picks) {
        picks << QColor(Qt::white) << QColor(Qt::black);
        return Readable::pick(groundAt(y), picks);
    };
    QFont f = font();
    f.setPixelSize(10);
    p.setFont(f);
    p.setPen(wordCol(top + 8, {pal.color(QPalette::Highlight), pal.color(QPalette::WindowText)}));
    p.drawText(QRectF(x - 8 - kScaleW, top + 2, kScaleW, 14), Qt::AlignRight | Qt::AlignTop,
               af2::spectral_notes() ? tr("Note") : tr("Hz")); // --- p2-spat
    const bool labels = h >= 40;
    const double ny = nyquist();
    for (const af2::SpecTick &t :
         af2::spectral_ticks(ny, static_cast<uint8_t>(m_logStep), static_cast<float>(h), 16.0f)) {
        const double y = top + h - af2::spectral_pos(t.hz, ny, static_cast<uint8_t>(m_logStep)) * h;
        const double fromTop = y - top;
        if (fromTop < 18 || fromTop > h - 6)
            continue; // clear of the heading and of the band's foot
        p.setPen(wordCol(y, {pal.color(QPalette::PlaceholderText), pal.color(QPalette::WindowText)}));
        p.drawLine(QPointF(x - 6, y), QPointF(x, y));
        if (labels)
            p.drawText(QRectF(x - 8 - kScaleW, y - 7, kScaleW, 14), Qt::AlignRight | Qt::AlignVCenter, qs(t.label));
    }
    p.setFont(font());
}

QList<QColor> SpectralView::groundAt(double y) const {
    if (m_edge.empty() || height() <= 0)
        return {Theme::instance()->colors().quiet.isValid() ? Theme::instance()->colors().quiet : QColor(Qt::black)};
    const int n = static_cast<int>(m_edge.size());
    auto row = [&](double yy) { return std::clamp(static_cast<int>(yy / height() * n), 0, n - 1); };
    const int a = row(y - 6), b = row(y + 6);
    QList<QColor> out;
    for (int r = std::min(a, b); r <= std::max(a, b); ++r)
        out << m_edge[static_cast<size_t>(r)];
    return out;
}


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
    // The colour under the frequency scale, row by row (the picture's
    // right-hand columns the scale covers).
    m_edge.clear();
    if (!image.isNull() && width() > kLabelWidth) {
        const int cols = image.width();
        const int edge = std::clamp(static_cast<int>(kScaleW / (width() - kLabelWidth) * cols), 1, cols);
        m_edge.reserve(static_cast<size_t>(image.height()));
        for (int y = 0; y < image.height(); ++y) {
            const auto *line = reinterpret_cast<const QRgb *>(image.constScanLine(y));
            quint64 r = 0, g = 0, b = 0;
            for (int x = cols - edge; x < cols; ++x) {
                r += qRed(line[x]);
                g += qGreen(line[x]);
                b += qBlue(line[x]);
            }
            m_edge.emplace_back(int(r / edge), int(g / edge), int(b / edge));
        }
    }
    invalidate(); // shows it, and asks again if the view moved meanwhile
    Q_EMIT rendered();
}

void SpectralView::contextMenuEvent(QContextMenuEvent *e) {
    QMenu menu(this);
    if (m_session->hasSpecSelection()) {
        menu.addAction(tr("Play Selected Area"), m_session, &Session::playSelectedArea);
        addEdgeEditors(menu);
        menu.addSeparator();
    }
    // --- chrome: the frequency zoom, around where the menu opened (its
    // zooms keep that frequency in place, as Audiform 1's do).
    {
        const QPointF at = e->pos();
        const double hz = m_session->isLoaded() && at.x() >= kLabelWidth
                              ? Session::uToHz(uAt(laneAt(at.y()), at.y()))
                              : -1.0;
        const double ny = nyquist();
        const auto step = static_cast<uint8_t>(m_logStep);
        QAction *in = menu.addAction(tr("Zoom In (Frequency)"), this, [this, hz, ny, step] {
            af2::spectral_zoom_step(true, hz, ny, step);
            frequencyZoomed();
        });
        in->setObjectName("ZoomInFrequency");
        QAction *out = menu.addAction(tr("Zoom Out (Frequency)"), this, [this, hz, ny, step] {
            af2::spectral_zoom_step(false, hz, ny, step);
            frequencyZoomed();
        });
        out->setEnabled(af2::spectral_zoomed());
        QAction *reset = menu.addAction(tr("Zoom Reset (Frequency)"), this, [this] {
            af2::spectral_zoom_reset();
            frequencyZoomed();
        });
        reset->setEnabled(af2::spectral_zoomed());
        menu.addSeparator();
    }
    // --- end chrome
    // --- p2-spat: the scale's labels in Hertz or note names (upstream's
    // st.spec.notes: for the run of the program, every file)
    {
        auto *units = new QActionGroup(&menu);
        const bool notes = af2::spectral_notes();
        for (int i = 0; i < 2; ++i) {
            QAction *a = menu.addAction(i == 0 ? tr("Hertz") : tr("Notes"));
            a->setObjectName(i == 0 ? "ScaleHertz" : "ScaleNotes");
            a->setCheckable(true);
            a->setChecked((i == 1) == notes);
            units->addAction(a);
            connect(a, &QAction::triggered, this, [this, i] {
                af2::spectral_set_notes(i == 1);
                invalidate(); // the scale is in the cached layer
            });
        }
        menu.addSeparator();
    }
    // --- end p2-spat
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

// Upstream 2.5.0: the selection's frequency edges, typed in (a box's
// edges are set; other shapes stretch to fit between them).
void SpectralView::addEdgeEditors(QMenu &menu) {
    const rust::Vec<double> edges = m_session->editor().spec_freq_edges();
    if (edges.size() < 2)
        return;
    const double ny = nyquist();
    auto *box = new QWidget(&menu);
    auto *form = new QFormLayout(box);
    form->setContentsMargins(8, 2, 8, 2);
    QDoubleSpinBox *spins[2];
    for (int i = 0; i < 2; ++i) {
        auto *sp = new QDoubleSpinBox(box);
        sp->setObjectName(i == 0 ? "LowEdge" : "HighEdge");
        sp->setRange(0, ny);
        sp->setDecimals(0);
        sp->setSingleStep(10);
        sp->setSuffix(QStringLiteral(" Hz"));
        sp->setValue(i == 0 ? std::round(edges[0]) : std::min(std::round(edges[1]), ny));
        form->addRow(i == 0 ? tr("Low edge") : tr("High edge"), sp);
        spins[i] = sp;
    }
    auto apply = [this, spins, ny](int which) {
        double l = spins[0]->value(), h = spins[1]->value();
        if (which == 0)
            l = std::max(0.0, std::min(l, h - 1.0));
        else
            h = std::min(ny, std::max(h, l + 1.0));
        m_session->editor().spec_set_freq_edges(l, h);
        m_session->specSelectionEdited();
    };
    connect(spins[0], &QDoubleSpinBox::editingFinished, this, [apply] { apply(0); });
    connect(spins[1], &QDoubleSpinBox::editingFinished, this, [apply] { apply(1); });
    auto *action = new QWidgetAction(&menu);
    action->setDefaultWidget(box);
    menu.addAction(action);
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
    return m_tools->isSpectral() && m_tools->tool() != SpectralTools::SpotRepair && !m_erase;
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
    key.zoom = af2::spectral_zoom_version(); // --- chrome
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
            // Only the channels switched on (soloed) are edited, so only
            // they show the selection.
            if (!m_session->isChannelOn(k))
                continue;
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
    if ((tool == SpectralTools::BrushSelect || tool == SpectralTools::SpotRepair) && m_hover.x() > kLabelWidth) {
        // Alt (erase): the outline in the second accent, a minus sign in it.
        const bool erasing = tool == SpectralTools::BrushSelect &&
                             (m_gesture == Gesture::Drawing ? m_erase
                                                            : bool(QGuiApplication::queryKeyboardModifiers() & Qt::AltModifier));
        const QColor col = erasing ? palette().color(QPalette::LinkVisited) : sel;
        p.setPen(QPen(col, 1));
        p.setBrush(Qt::NoBrush);
        const double r = m_tools->brushPx() / 2.0;
        p.drawEllipse(m_hover, r, r);
        if (erasing)
            p.drawLine(m_hover - QPointF(r / 2, 0), m_hover + QPointF(r / 2, 0));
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
    // --- chrome: dragging the frequency scale slides through the
    // frequencies when zoomed in, unless the selection tools take the
    // pointer there (shapes reach behind the scale; upstream's
    // takes_pointer).
    if (e->button() == Qt::LeftButton && m_session->isLoaded() && af2::spectral_zoomed() &&
        e->position().x() >= width() - kScaleW && !toolsTake(e->position())) {
        m_panning = true;
        m_panY = e->position().y();
        setCursor(Qt::ClosedHandCursor);
        return;
    }
    // --- end chrome
    if (!m_tools->isSpectral() || !m_session->isLoaded() || e->position().x() < kLabelWidth) {
        TimeLaneView::mousePressEvent(e);
        return;
    }
    if (e->button() != Qt::LeftButton)
        return;
    m_pressPos = m_lastPos = e->position();
    m_shift = e->modifiers() & Qt::ShiftModifier;
    // Alt with the brush paints the selection away.
    m_erase = m_tools->tool() == SpectralTools::BrushSelect && (e->modifiers() & Qt::AltModifier);
    m_band = laneAt(e->position().y());
    const Edges edges = m_shift ? Edges{} : edgeAt(e->position());
    if (edges.any() &&
        m_session->editor().spec_stretch_begin(edges.l, edges.r, edges.t, edges.b, static_cast<uint8_t>(m_logStep))) {
        m_gesture = Gesture::Stretching;
        setCursor(edgeCursor(edges));
        return;
    }
    // Dragging from inside the selection moves it.
    if (stretchable() && !m_shift) {
        const double t = std::clamp(xToTime(e->position().x()), 0.0, m_session->duration());
        if (m_session->editor().spec_move_begin(t, uAt(m_band, e->position().y()))) {
            m_gesture = Gesture::Moving;
            setCursor(Qt::ClosedHandCursor);
            return;
        }
    }
    m_gesture = Gesture::Pending;
}

void SpectralView::mouseMoveEvent(QMouseEvent *e) {
    // --- chrome: the frequency scale's drag, and its hand when it can slide
    if (m_panning) {
        const double dy = e->position().y() - m_panY;
        m_panY = e->position().y();
        if (dy != 0) {
            af2::spectral_pan(dy / std::max(1.0, bandHeight()), nyquist(), static_cast<uint8_t>(m_logStep));
            frequencyZoomed();
        }
        return;
    }
    if (e->buttons() == Qt::NoButton && m_gesture == Gesture::None && af2::spectral_zoomed() &&
        e->position().x() >= width() - kScaleW && !toolsTake(e->position())) {
        m_hover = e->position();
        setCursor(Qt::OpenHandCursor);
        update();
        return;
    }
    // --- end chrome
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
        m_erase = m_tools->tool() == SpectralTools::BrushSelect && (e->modifiers() & Qt::AltModifier);
        const Edges ed = (e->modifiers() & Qt::ShiftModifier) ? Edges{} : edgeAt(pp);
        const bool inSel = !ed.any() && stretchable() && !(e->modifiers() & Qt::ShiftModifier) &&
                           pp.x() >= kLabelWidth && m_session->editor().spec_covers(t, uAt(laneAt(pp.y()), pp.y()));
        setCursor(ed.any()                ? edgeCursor(ed)
                  : inSel                 ? Qt::OpenHandCursor
                  : pp.x() < kLabelWidth ? Qt::ArrowCursor
                                          : Qt::CrossCursor);
        update();
        return;
    }
    case Gesture::Moving:
        m_session->editor().spec_move(t, uAt(m_band, pp.y()));
        m_session->specSelectionEdited();
        return;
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
        // (Code 3: the brush erasing, with Alt.)
        m_session->editor().spec_begin(static_cast<uint8_t>(m_erase ? 3 : code), t0, uAt(m_band, m_pressPos.y()), rt,
                                       ru, m_shift && tool != SpectralTools::SpotRepair, harm);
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
    // --- chrome: the frequency scale's drag ends
    if (m_panning && e->button() == Qt::LeftButton) {
        m_panning = false;
        setCursor(Qt::OpenHandCursor);
        return;
    }
    // --- end chrome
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
    case Gesture::Moving:
        m_session->editor().spec_move_end();
        setCursor(Qt::OpenHandCursor);
        break;
    case Gesture::Drawing: {
        const bool any = m_session->editor().spec_end();
        m_session->specSelectionEdited();
        if (any && m_tools->tool() == SpectralTools::SpotRepair)
            m_session->runSpectral(3, QStringLiteral("Spot Repair"), true);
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

// With the brush (or Spot Repair) the plain wheel sizes the brush, 15 %
// a notch within 4..120 px, away from you bigger (upstream's brush_wheel).
void SpectralView::wheelEvent(QWheelEvent *e) {
    const auto tool = m_tools->tool();
    const WheelInput w(e);
    if (m_session->isLoaded() && (tool == SpectralTools::BrushSelect || tool == SpectralTools::SpotRepair) &&
        !w.ctrl && !w.shift && !w.alt && !w.sideways && w.notches != 0) {
        const int px = m_tools->brushPx();
        int next = static_cast<int>(std::lround(px * std::pow(1.15, w.notches)));
        if (next == px)
            next += w.notches > 0 ? 1 : -1;
        m_tools->setBrushPx(next);
        e->accept();
        return;
    }
    // --- chrome: the wheel zooms the frequencies (upstream zoom.rs
    // wheel_action): over the frequency scale with any modifier (not a
    // sideways swipe), over the picture without one (Ctrl still zooms
    // time, Alt the level, Shift and sideways scroll).
    if (m_session->isLoaded() && w.notches != 0) {
        const bool onScale = e->position().x() >= width() - kScaleW;
        const bool zoomFreq = onScale ? !(w.sideways && !w.ctrl) : !w.ctrl && !w.alt && !w.shift && !w.sideways;
        if (zoomFreq && e->position().x() >= kLabelWidth) {
            zoomFrequencyAt(e->position().y(), w.notches);
            e->accept();
            return;
        }
    }
    // --- end chrome
    TimeLaneView::wheelEvent(e);
}

// --- chrome: the frequency zoom ----------------------------------------------------

void SpectralView::zoomFrequencyAt(double y, double notches) {
    const double hz = Session::uToHz(uAt(laneAt(y), y));
    af2::spectral_zoom_wheel(notches, hz, nyquist(), static_cast<uint8_t>(m_logStep));
    frequencyZoomed();
}

void SpectralView::frequencyZoomed() {
    invalidate();
    updateSelectionPicture();
    placeBar();
    update();
}

bool SpectralView::toolsTake(const QPointF &pos) const {
    if (!m_tools->isSpectral() || !stretchable())
        return false;
    if (edgeAt(pos).any())
        return true;
    const double t = std::clamp(xToTime(pos.x()), 0.0, m_session->duration());
    return m_session->editor().spec_covers(t, uAt(laneAt(pos.y()), pos.y()));
}
// --- end chrome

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
