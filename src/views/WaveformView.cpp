// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.
#include "views/WaveformView.h"

#include <QEvent>
#include <QMouseEvent>
#include <QPainter>
#include <algorithm>
#include <cmath>

#include "Session.h"

namespace {
constexpr int kLabelWidth = 22;
} // namespace

WaveformView::WaveformView(Session *session, QWidget *parent)
    : QWidget(parent), m_session(session) {
    setAttribute(Qt::WA_OpaquePaintEvent);
    setMinimumHeight(120);
    setFocusPolicy(Qt::ClickFocus);

    connect(session, &Session::loaded, this, &WaveformView::invalidate);
    connect(session, &Session::cursorChanged, this, qOverload<>(&QWidget::update));
    connect(session, &Session::positionChanged, this, [this](double t) {
        m_playhead = t;
        update();
    });
    connect(session, &Session::playingChanged, this, [this](bool playing) {
        if (!playing) {
            m_playhead = -1.0;
            update();
        }
    });
}

void WaveformView::invalidate() {
    m_dirty = true;
    update();
}

void WaveformView::resizeEvent(QResizeEvent *) { m_dirty = true; }

void WaveformView::changeEvent(QEvent *e) {
    if (e->type() == QEvent::PaletteChange || e->type() == QEvent::StyleChange)
        m_dirty = true;
    QWidget::changeEvent(e);
}

QString WaveformView::channelName(int index, int count) const {
    if (count == 1)
        return QStringLiteral("M");
    if (count == 2)
        return index == 0 ? QStringLiteral("L") : QStringLiteral("R");
    // 5.1 / 7.1 in WAV order; anything else numbered.
    static const char *surround[] = {"L", "R", "C", "LFE", "Ls", "Rs", "Lb", "Rb"};
    if ((count == 6 || count == 8) && index < count)
        return QString::fromLatin1(surround[index]);
    return QString::number(index + 1);
}

void WaveformView::rebuild() {
    m_dirty = false;
    const qreal dpr = devicePixelRatioF();
    m_trace = QPixmap((size() * dpr).expandedTo({1, 1}));
    m_trace.setDevicePixelRatio(dpr);

    const QPalette &pal = palette();
    m_trace.fill(pal.color(QPalette::Base));
    QPainter p(&m_trace);

    const int channels = m_session->isLoaded() ? m_session->channels() : 0;
    if (channels == 0) {
        p.setPen(pal.color(QPalette::PlaceholderText));
        p.drawText(rect(), Qt::AlignCenter, tr("Open or drop an audio file"));
        return;
    }

    const QRectF area(kLabelWidth, 0, width() - kLabelWidth, height());
    const int columns = std::max(1, static_cast<int>(std::lround(area.width() * dpr)));
    const double laneH = area.height() / channels;
    const QColor wave = pal.color(QPalette::Highlight);
    const QColor grid = pal.color(QPalette::Mid);

    for (int ch = 0; ch < channels; ++ch) {
        const double top = ch * laneH;
        const double mid = top + laneH / 2.0;
        const double half = laneH / 2.0 - 2.0;

        if (ch > 0) {
            p.setPen(grid);
            p.drawLine(QPointF(0, top), QPointF(width(), top));
        }
        p.setPen(pal.color(QPalette::Text));
        p.drawText(QRectF(0, top, kLabelWidth, laneH), Qt::AlignCenter, channelName(ch, channels));

        p.setPen(QPen(grid, 0, Qt::DotLine));
        p.drawLine(QPointF(area.left(), mid), QPointF(area.right(), mid));

        const std::vector<float> mm = m_session->overview(ch, 0, m_session->frames(), columns);
        p.setPen(QPen(wave, 0)); // cosmetic: one device pixel wide
        for (int c = 0; c * 2 + 1 < static_cast<int>(mm.size()); ++c) {
            const double x = area.left() + c / dpr;
            const double lo = std::clamp(mm[c * 2], -1.0f, 1.0f);
            const double hi = std::clamp(mm[c * 2 + 1], -1.0f, 1.0f);
            // At least one device pixel tall, so silence still shows a line.
            const double y1 = mid - hi * half;
            const double y2 = std::max(mid - lo * half, y1 + 1.0 / dpr);
            p.drawLine(QPointF(x, y1), QPointF(x, y2));
        }
    }
}

double WaveformView::xToTime(double x) const {
    const double w = width() - kLabelWidth;
    if (w <= 0)
        return 0;
    return std::clamp((x - kLabelWidth) / w, 0.0, 1.0) * m_session->duration();
}

double WaveformView::timeToX(double t) const {
    const double d = m_session->duration();
    if (d <= 0)
        return kLabelWidth;
    return kLabelWidth + (t / d) * (width() - kLabelWidth);
}

void WaveformView::paintEvent(QPaintEvent *) {
    if (m_dirty)
        rebuild();
    QPainter p(this);
    p.drawPixmap(0, 0, m_trace);
    if (!m_session->isLoaded())
        return;

    const QPalette &pal = palette();
    const double cx = timeToX(m_session->cursor());
    p.setPen(QPen(pal.color(QPalette::Text), 0, Qt::DashLine));
    p.drawLine(QPointF(cx, 0), QPointF(cx, height()));

    if (m_playhead >= 0) {
        const double px = timeToX(m_playhead);
        p.setPen(QPen(pal.color(QPalette::Accent), 2));
        p.drawLine(QPointF(px, 0), QPointF(px, height()));
    }
}

void WaveformView::mousePressEvent(QMouseEvent *e) {
    if (e->button() == Qt::LeftButton && m_session->isLoaded())
        m_session->setCursor(xToTime(e->position().x()));
}

void WaveformView::mouseMoveEvent(QMouseEvent *e) {
    // Scrubbing the cursor while stopped; while playing a drag would
    // restart playback on every move, so it waits for the press.
    if ((e->buttons() & Qt::LeftButton) && m_session->isLoaded() && !m_session->isPlaying())
        m_session->setCursor(xToTime(e->position().x()));
}
