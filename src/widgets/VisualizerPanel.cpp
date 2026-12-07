// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.
// Adapted from AudiForm 2's app/src/visualizer.rs (`panel`), © The
// Audiform2 contributors, GPL-3.0-or-later.
#include "widgets/VisualizerPanel.h"
#include "widgets/AnalysisPanels.h" // --- p2-look: PhaseColors

#include <QCheckBox>
#include <QComboBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QMouseEvent>
#include <QPainter>
#include <QSignalBlocker>
#include <QSlider>
#include <QTimer>

#include "Session.h"
#include "Theme.h"
#include "af2_bridge_cxx/lib.h"

#include <algorithm>
#include <cmath>

namespace {
QString qs(const rust::String &s) { return QString::fromUtf8(s.data(), static_cast<qsizetype>(s.size())); }
std::string utf8(const QString &s) { return s.toStdString(); }
uint32_t rgb(const QColor &c) { return (uint32_t(c.red()) << 16) | (uint32_t(c.green()) << 8) | uint32_t(c.blue()); }
constexpr int kMargin = 4, kRowGap = 4;
} // namespace

VisualizerPanel::VisualizerPanel(Session *session, QWidget *parent)
    : QWidget(parent), m_session(session), m_viz(af2::viz_new()), m_timer(new QTimer(this)) {
    setObjectName("VisualizerPanel");
    setMinimumSize(160, 120);
    setMouseTracking(true);
    // The controls, each label kept with its control; rows wrap by width
    // as upstream packs them.
    auto pair = [this](const QString &text, QWidget *control, const QString &tip = {}) {
        auto *w = new QWidget(this);
        auto *h = new QHBoxLayout(w);
        h->setContentsMargins(0, 0, 0, 0);
        h->setSpacing(4);
        if (!text.isEmpty()) {
            auto *l = new QLabel(text, w);
            l->setObjectName("Hint");
            l->setToolTip(tip);
            h->addWidget(l);
        }
        control->setParent(w);
        h->addWidget(control);
        m_pairs << w;
    };
    m_look = new QComboBox;
    m_look->setObjectName("VizLook");
    m_look->setMinimumWidth(110);
    for (const af2::VizChoice &c : af2::viz_looks())
        m_look->addItem(tr(qPrintable(qs(c.name))), qs(c.id));
    m_scheme = new QComboBox;
    m_scheme->setObjectName("VizColors");
    m_scheme->setMinimumWidth(110);
    for (const af2::VizChoice &c : af2::viz_schemes())
        m_scheme->addItem(tr(qPrintable(qs(c.name))), qs(c.id));
    m_sens = new QSlider(Qt::Horizontal);
    m_sens->setObjectName("VizReaction");
    m_sens->setRange(4, 25); // 0.4 to 2.5 in tenths
    m_sens->setFixedWidth(80);
    m_fps = new QComboBox;
    m_fps->setObjectName("VizFps");
    for (uint32_t f : af2::viz_rates())
        m_fps->addItem(QString::number(f), f);
    m_auto = new QCheckBox(tr("Change every 30 seconds"));
    m_auto->setObjectName("VizAuto");
    pair(tr("Look"), m_look);
    pair(tr("Colors"), m_scheme);
    pair(tr("Reaction"), m_sens, tr("How strongly the picture reacts to the sound."));
    pair(tr("Pictures a second"), m_fps, tr("15 and 30 are lighter on slower computers."));
    pair({}, m_auto);
    syncControls();

    connect(m_look, &QComboBox::activated, this, [this](int i) {
        m_viz->set_look(utf8(m_look->itemData(i).toString()));
        syncCursor();
    });
    connect(m_scheme, &QComboBox::activated, this,
            [this](int i) { m_viz->set_scheme(utf8(m_scheme->itemData(i).toString())); });
    connect(m_sens, &QSlider::valueChanged, this, [this](int v) { m_viz->set_sens(v / 10.0f); });
    connect(m_fps, &QComboBox::activated, this, [this](int i) { m_viz->set_fps(m_fps->itemData(i).toUInt()); });
    connect(m_auto, &QCheckBox::toggled, this, [this](bool on) { m_viz->set_auto(on); });

    m_timer->setSingleShot(true);
    connect(m_timer, &QTimer::timeout, this, &VisualizerPanel::tick);
}

VisualizerPanel::~VisualizerPanel() = default;

void VisualizerPanel::syncControls() {
    const af2::VizPrefsInfo p = m_viz->prefs();
    const QSignalBlocker a(m_look), b(m_scheme), c(m_sens), d(m_fps), e(m_auto);
    m_look->setCurrentIndex(std::max(0, m_look->findData(qs(p.look))));
    m_scheme->setCurrentIndex(std::max(0, m_scheme->findData(qs(p.scheme))));
    m_sens->setValue(int(std::lround(p.sens * 10)));
    m_fps->setCurrentIndex(std::max(0, m_fps->findData(p.fps)));
    m_auto->setChecked(p.auto_change);
}

void VisualizerPanel::layoutControls() {
    // A new row starts when the next pair would not fit.
    const int room = width() - 2 * kMargin, gap = 12;
    int x = 0, y = kMargin, rowH = 0;
    for (QWidget *w : std::as_const(m_pairs)) {
        const QSize s = w->sizeHint();
        if (x > 0 && x + s.width() > room) {
            x = 0;
            y += rowH + kRowGap;
            rowH = 0;
        }
        w->setGeometry(kMargin + x, y, s.width(), s.height());
        x += s.width() + gap;
        rowH = std::max(rowH, s.height());
    }
    m_controlsH = y + rowH + kRowGap;
}

QRect VisualizerPanel::pictureRect() const {
    return QRect(0, m_controlsH, width(), std::max(0, height() - m_controlsH));
}

void VisualizerPanel::resizeEvent(QResizeEvent *e) {
    layoutControls();
    QWidget::resizeEvent(e);
}

void VisualizerPanel::showEvent(QShowEvent *e) {
    layoutControls();
    syncControls();
    QWidget::showEvent(e);
    m_timer->start(0);
}

void VisualizerPanel::hideEvent(QHideEvent *e) {
    m_timer->stop();
    QWidget::hideEvent(e);
}

af2::VizColors VisualizerPanel::colors() const {
    // The theme's accent and second accent on its waveform background
    // (the System theme: the palette's).
    const Theme *th = Theme::instance();
    auto pick = [th](const char *key, const QColor &fallback) {
        const QColor c = th->lookColor(key);
        return c.isValid() ? c : fallback;
    };
    const QPalette &pal = palette();
    // --- p2-look: the user's own Phase Wheel colours come first, as
    // upstream's Palette::for_theme (only Theme colors uses the two ends).
    const QColor low = PhaseColors::userLow(), high = PhaseColors::userHigh();
    return af2::VizColors{rgb(low.isValid() ? low : pick("accent", pal.color(QPalette::Highlight))),
                          rgb(high.isValid() ? high : pick("accent_alt", pal.color(QPalette::Link))),
                          rgb(pick("wave_background", pal.color(QPalette::Base)))};
    // --- end p2-look
}

void VisualizerPanel::tick() {
    const QRect r = pictureRect();
    if (m_viz->due() && r.width() > 0 && r.height() > 0) {
        const QString look = qs(m_viz->prefs().look);
        const QPointF at = m_pointer - QPointF(r.topLeft());
        const bool over = (m_hover || m_held) && r.contains(m_pointer.toPoint());
        const af2::VizColors c = colors();
        if (m_viz->step(m_session->editor(), float(r.width()), float(r.height()), float(devicePixelRatioF()),
                        float(at.x()), float(at.y()), over || m_held, m_held, c)) {
            const int w = int(m_viz->width()), h = int(m_viz->height());
            if (m_image.size() != QSize(w, h))
                m_image = QImage(w, h, QImage::Format_RGB888);
            // One row after another, no padding: a row of RGB888 may be padded.
            std::vector<uint8_t> rgbBytes(size_t(w) * size_t(h) * 3);
            if (m_viz->rgb_into(rust::Slice<uint8_t>(rgbBytes.data(), rgbBytes.size())))
                for (int y = 0; y < h; ++y)
                    std::copy_n(rgbBytes.data() + size_t(y) * size_t(w) * 3, size_t(w) * 3, m_image.scanLine(y));
            update(r);
        }
        // "Change every 30 seconds" moved it on.
        if (qs(m_viz->prefs().look) != look) {
            syncControls();
            syncCursor();
        }
    }
    if (isVisible())
        m_timer->start(int(std::max<uint32_t>(1, m_viz->next_in_ms())));
}

void VisualizerPanel::paintEvent(QPaintEvent *) {
    QPainter p(this);
    const QRect r = pictureRect();
    const uint32_t a = m_viz->area(colors());
    p.fillRect(r, QColor((a >> 16) & 0xff, (a >> 8) & 0xff, a & 0xff));
    if (m_image.isNull() || r.isEmpty())
        return;
    p.setRenderHint(QPainter::SmoothPixmapTransform);
    p.drawImage(r, m_image);
}

// Ragdoll can be grabbed and thrown: the pointer over the picture, and
// whether a button is held, go to the look.
void VisualizerPanel::syncCursor() {
    if (m_viz->grabbable() && pictureRect().contains(m_pointer.toPoint()))
        setCursor(m_held ? Qt::ClosedHandCursor : Qt::OpenHandCursor);
    else
        unsetCursor();
}

void VisualizerPanel::mouseMoveEvent(QMouseEvent *e) {
    m_pointer = e->position();
    m_hover = true;
    syncCursor();
}

void VisualizerPanel::mousePressEvent(QMouseEvent *e) {
    m_pointer = e->position();
    if (e->button() == Qt::LeftButton && pictureRect().contains(m_pointer.toPoint()))
        m_held = true;
    syncCursor();
}

void VisualizerPanel::mouseReleaseEvent(QMouseEvent *e) {
    m_pointer = e->position();
    if (e->button() == Qt::LeftButton)
        m_held = false;
    syncCursor();
}

void VisualizerPanel::leaveEvent(QEvent *e) {
    m_hover = false;
    QWidget::leaveEvent(e);
}
