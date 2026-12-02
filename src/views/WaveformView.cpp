// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.
#include "views/WaveformView.h"

#include "Theme.h"
#include "chrome/Skin.h"

#include <QPainter>
#include <algorithm>
#include <cmath>

#include "Session.h"
#include "views/TimeView.h"

namespace {
// Zoom stops at this many pixels per sample (upstream's limit).
constexpr double kMaxPxPerSample = 32.0;
// Samples get a dot from this many pixels per sample.
constexpr double kDotsFrom = 6.0;
constexpr float kMinAmp = 0.25f, kMaxAmp = 16.0f;
} // namespace

WaveformView::WaveformView(Session *session, TimeView *view, QWidget *parent)
    : TimeLaneView(session, view, parent) {
    setMinimumHeight(80);
    connect(session, &Session::audioChanged, this, &WaveformView::updateMinLength);
}

QString WaveformView::placeholderText() const { return tr("Open or drop an audio file"); }

void WaveformView::updateMinLength() {
    if (m_session->rate() > 0)
        m_view->setMinLength((width() - kLabelWidth) / (kMaxPxPerSample * m_session->rate()));
}

void WaveformView::resizeEvent(QResizeEvent *e) {
    TimeLaneView::resizeEvent(e);
    updateMinLength();
}

void WaveformView::zoomAmp(double notches) {
    const float a = std::clamp(m_amp * static_cast<float>(std::pow(std::sqrt(2.0), notches)), kMinAmp, kMaxAmp);
    if (a != m_amp) {
        m_amp = a;
        invalidate();
    }
}

void WaveformView::resetAmp() {
    m_amp = 1.0f;
    invalidate();
}

// The theme's art behind the lanes, and its inverted selection (Skin).
void WaveformView::paintBackdrop(QPainter &p, bool empty) { Skin::paintLaneArt(p, this, empty); }

bool WaveformView::invertsSelection() const { return Skin::invertSelection(); }

void WaveformView::drawContent(QPainter &p, qreal dpr) {
    const QPalette &pal = palette();
    const int channels = m_session->channels();
    const double laneH = laneHeight();
    const int columns = std::max(1, static_cast<int>(std::lround((width() - kLabelWidth) * dpr)));
    for (int ch = 0; ch < channels; ++ch) {
        const QRectF lane(kLabelWidth, ch * laneH, width() - kLabelWidth, laneH);
        if (ch > 0) {
            p.setPen(pal.color(QPalette::Mid));
            p.drawLine(QPointF(0, lane.top()), QPointF(width(), lane.top()));
        }
        p.setPen(pal.color(QPalette::WindowText));
        p.drawText(QRectF(0, lane.top(), kLabelWidth, laneH), Qt::AlignCenter, channelName(ch));
        drawChannel(p, ch, lane, columns, dpr);
        drawDbScale(p, ch, lane);
    }
    if (m_amp != 1.0f) {
        p.setPen(pal.color(QPalette::PlaceholderText));
        p.drawText(rect().adjusted(0, 2, -6, 0), Qt::AlignTop | Qt::AlignRight, tr("×%1").arg(m_amp, 0, 'g', 3));
    }
}

void WaveformView::drawDbScale(QPainter &p, int ch, const QRectF &lane) {
    // As upstream's: dB marks down the right edge of each channel, on the
    // upper half (the lower mirrors it), following the amplitude zoom.
    if (lane.height() < 60)
        return;
    const QPalette &pal = palette();
    QFont f = font();
    f.setPointSizeF(std::max(6.5, f.pointSizeF() * 0.72));
    p.save();
    p.setFont(f);
    const double mid = lane.center().y(), half = lane.height() / 2.0 - 2.0;
    const double right = lane.right() - 2;
    QColor c = pal.color(QPalette::PlaceholderText);
    p.setPen(c);
    double lastY = -100;
    for (int db : {0, -3, -6, -12, -24}) {
        const double a = std::pow(10.0, db / 20.0) * m_amp;
        if (a > 1.0)
            continue;
        const double y = mid - a * half;
        p.drawLine(QPointF(right - 4, y), QPointF(right, y));
        p.drawLine(QPointF(right - 4, 2 * mid - y), QPointF(right, 2 * mid - y));
        if (y - lastY >= p.fontMetrics().height() * 0.9 && mid - y >= p.fontMetrics().height() * 0.6) {
            p.drawText(QRectF(right - 40, y - 7, 34, 14), Qt::AlignRight | Qt::AlignVCenter, QString::number(db));
            lastY = y;
        }
    }
    p.drawText(QRectF(right - 64, lane.top() + 2, 30, 14), Qt::AlignRight | Qt::AlignTop, channelName(ch));
    p.restore();
}

void WaveformView::drawChannel(QPainter &p, int ch, const QRectF &lane, int columns, qreal dpr) {
    const QPalette &pal = palette();
    const double mid = lane.center().y();
    const double half = lane.height() / 2.0 - 2.0;
    const double rate = m_session->rate();
    auto yOf = [&](float s) { return mid - std::clamp(s * m_amp, -1.0f, 1.0f) * half; };

    p.save();
    p.setClipRect(lane);
    p.setPen(QPen(pal.color(QPalette::Mid), 0, Qt::DotLine));
    p.drawLine(QPointF(lane.left(), mid), QPointF(lane.right(), mid));

    const QColor wave = Theme::instance()->colors().system ? pal.color(QPalette::Highlight) : Theme::instance()->colors().wave;
    const double startFrame = m_view->start() * rate;
    const double perColumn = m_view->length() * rate / columns;

    if (perColumn >= 1.0) {
        // Zoomed out: a min/max bar per device pixel.
        const std::vector<float> mm = m_session->overview(ch, startFrame, perColumn, columns);
        p.setPen(QPen(wave, 0)); // cosmetic: one device pixel wide
        for (int c = 0; c * 2 + 1 < static_cast<int>(mm.size()); ++c) {
            if (std::isnan(mm[c * 2]))
                continue;
            const double x = lane.left() + c / dpr;
            const double y1 = yOf(mm[c * 2 + 1]);
            // At least one device pixel tall, so silence still shows a line.
            const double y2 = std::max(yOf(mm[c * 2]), y1 + 1.0 / dpr);
            p.drawLine(QPointF(x, y1), QPointF(x, y2));
        }
    } else {
        // Zoomed in: the samples joined up, with dots once they spread out.
        const quint64 first = static_cast<quint64>(std::max(0.0, std::floor(startFrame)));
        const int count = static_cast<int>(std::ceil(m_view->length() * rate)) + 2;
        const std::vector<float> s = m_session->samples(ch, first, count);
        QPolygonF line;
        line.reserve(static_cast<qsizetype>(s.size()));
        for (size_t i = 0; i < s.size(); ++i)
            line << QPointF(timeToX((first + i) / rate), yOf(s[i]));
        p.setRenderHint(QPainter::Antialiasing);
        p.setPen(QPen(wave, 1.25));
        p.drawPolyline(line);
        const double pxPerSample = lane.width() / (m_view->length() * rate);
        if (pxPerSample >= kDotsFrom) {
            p.setBrush(wave);
            p.setPen(Qt::NoPen);
            for (const QPointF &pt : line)
                p.drawEllipse(pt, 2.25, 2.25);
        }
    }
    p.restore();
}
