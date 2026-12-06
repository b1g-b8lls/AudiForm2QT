// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.
#include "views/TimeLaneView.h"
#include "chrome/Hud.h"

#include "Prefs.h"
#include <QFontMetrics>
#include <QMouseEvent>

#include <QContextMenuEvent>
#include <QEvent>
#include <QHelpEvent>
#include <QMenu>
#include <QToolTip>
#include <QMouseEvent>
#include <QPainter>
#include <QWheelEvent>
#include <algorithm>
#include <cmath>

#include "Session.h"
#include "views/TimeView.h"
#include "views/WheelInput.h"

namespace {
// A press must move this far to start a selection.
constexpr double kDragThreshold = 3.0;
} // namespace

TimeLaneView::TimeLaneView(Session *session, TimeView *view, QWidget *parent)
    : QWidget(parent), m_session(session), m_view(view) {
    setAttribute(Qt::WA_OpaquePaintEvent);
    setFocusPolicy(Qt::ClickFocus);
    setMouseTracking(true); // the readout beside the mouse
    connect(Prefs::instance(), &Prefs::changed, this, qOverload<>(&QWidget::update));

    connect(view, &TimeView::changed, this, &TimeLaneView::invalidate);
    connect(session, &Session::audioChanged, this, &TimeLaneView::invalidate);
    connect(session, &Session::cursorChanged, this, qOverload<>(&QWidget::update));
    connect(session, &Session::selectionChanged, this, qOverload<>(&QWidget::update));
    connect(session, &Session::markersChanged, this, qOverload<>(&QWidget::update));
    connect(session, &Session::channelsChanged, this, &TimeLaneView::invalidate);
    connect(session, &Session::positionChanged, this, [this](double t) { movePlayhead(t); });
    connect(session, &Session::playingChanged, this, [this](bool playing) {
        if (!playing)
            movePlayhead(-1.0);
    });
}

void TimeLaneView::movePlayhead(double t) {
    // Only the strips the playhead leaves and enters are drawn again (the
    // HUD laser's glow reaches 16 px either side); a page turn while it is
    // followed redraws everything through the view's change.
    constexpr int kReach = 18;
    QRegion r;
    for (double s : {m_playhead, t})
        if (s >= 0) {
            const int x = int(std::lround(timeToX(s)));
            r += QRect(x - kReach, 0, 2 * kReach, height());
        }
    m_playhead = t;
    if (!r.isEmpty())
        update(r);
}

void TimeLaneView::invalidate() {
    m_dirty = true;
    update();
}

void TimeLaneView::resizeEvent(QResizeEvent *) { m_dirty = true; }

void TimeLaneView::changeEvent(QEvent *e) {
    if (e->type() == QEvent::PaletteChange || e->type() == QEvent::StyleChange)
        m_dirty = true;
    QWidget::changeEvent(e);
}

bool TimeLaneView::event(QEvent *e) {
    if (e->type() == QEvent::MouseMove) {
        m_pointer = static_cast<QMouseEvent *>(e)->position();
        if (Prefs::hoverTime() || Prefs::hoverFreq())
            update();
    } else if (e->type() == QEvent::Leave) {
        m_pointer = {-1, -1};
        update();
    }
    if (e->type() == QEvent::ToolTip && hasChannelSwitches() && m_session->isLoaded()) {
        auto *help = static_cast<QHelpEvent *>(e);
        if (help->pos().x() < kLabelWidth) {
            const int ch = laneAt(help->pos().y());
            const QString name = m_session->channelLongName(ch);
            // Upstream's waveform.rs: Alt+click solos too, and a surround
            // channel's right-click menu picks its speaker.
            QString tip;
            if (m_session->channels() < 2)
                tip = tr("Mono: the only channel, always on");
            else if (m_session->isChannelOn(ch))
                tip = tr("%1: click to switch this channel off (silent in playback; edits, effects and selections "
                         "pass it by). Alt+click or Ctrl+click: this channel alone.")
                          .arg(name);
            else
                tip = tr("%1 is off: click to switch it back on. Alt+click or Ctrl+click: this channel alone.")
                          .arg(name);
            if (m_session->speakersAssignable())
                tip += QLatin1Char(' ') + tr("Right-click: which speaker it is for.");
            QToolTip::showText(help->globalPos(), tip, this);
            return true;
        }
    }
    return QWidget::event(e);
}

QColor TimeLaneView::dimColor() const {
    QColor dim = palette().color(QPalette::Window);
    dim.setAlpha(170);
    return dim;
}

QColor TimeLaneView::cursorColor() const { return palette().color(QPalette::Text); }

QString TimeLaneView::channelName(int index) const { return m_session->channelName(index); }

int TimeLaneView::laneCount() const { return std::max(1, m_session->channels()); }

int TimeLaneView::laneAt(double y) const {
    const double h = static_cast<double>(height()) / laneCount();
    return std::clamp(static_cast<int>(y / std::max(1.0, h)), 0, laneCount() - 1);
}

double TimeLaneView::xToTime(double x) const {
    const double w = width() - kLabelWidth;
    return w > 0 ? m_view->start() + (x - kLabelWidth) / w * m_view->length() : 0.0;
}

double TimeLaneView::timeToX(double t) const {
    return kLabelWidth + (t - m_view->start()) / m_view->length() * (width() - kLabelWidth);
}

double TimeLaneView::laneHeight() const { return static_cast<double>(height()) / laneCount(); }

// --- Painting ----------------------------------------------------------------

void TimeLaneView::rebuild() {
    m_dirty = false;
    const qreal dpr = devicePixelRatioF();
    m_cache = QPixmap((size() * dpr).expandedTo({1, 1}));
    m_cache.setDevicePixelRatio(dpr);
    const QPalette &pal = palette();
    m_cache.fill(pal.color(QPalette::Base));
    QPainter p(&m_cache);
    paintBackdrop(p, !m_session->isLoaded());
    if (!m_session->isLoaded()) {
        p.setPen(pal.color(QPalette::PlaceholderText));
        p.drawText(rect(), Qt::AlignCenter, placeholderText());
        return;
    }
    p.fillRect(QRectF(0, 0, kLabelWidth, height()), pal.color(QPalette::Window));
    drawContent(p, dpr);
}

void TimeLaneView::paintEvent(QPaintEvent *) {
    if (m_dirty)
        rebuild();
    QPainter p(this);
    p.drawPixmap(0, 0, m_cache);
    if (!m_session->isLoaded())
        return;

    const QPalette &pal = palette();

    // A selection shown inverted: the lanes' colours turned over under it.
    const bool inverted = invertsSelection() && m_session->hasSelection();
    if (inverted) {
        const double a = std::max<double>(kLabelWidth, timeToX(m_session->selectionStart()));
        const double b = std::min<double>(width(), timeToX(m_session->selectionEnd()));
        if (b > a) {
            p.save();
            p.setCompositionMode(QPainter::RasterOp_SourceXorDestination);
            p.fillRect(QRectF(a, 0, b - a, height()), Qt::white);
            p.restore();
        }
    }

    // Channels switched off: dimmed, their names struck through.
    const int lanes = laneCount();
    const double laneH = laneHeight();
    for (int ch = 0; ch < lanes && m_session->channels() > 1; ++ch) {
        if (m_session->isChannelOn(ch))
            continue;
        p.fillRect(QRectF(0, ch * laneH, width(), laneH), dimColor());
        if (hasChannelSwitches()) {
            const double y = ch * laneH + laneH / 2;
            p.setPen(QPen(pal.color(QPalette::WindowText), 1));
            p.drawLine(QPointF(7, y), QPointF(kLabelWidth - 7, y));
        }
    }

    p.setClipRect(QRectF(kLabelWidth, 0, width() - kLabelWidth, height()));

    // Markers: a line each, ranges shaded.
    const QColor markerColor = pal.color(QPalette::Link);
    for (const Marker &m : m_session->markers()) {
        const double x = timeToX(m.time);
        if (m.length > 1e-9) {
            QColor band = markerColor;
            band.setAlpha(28);
            p.fillRect(QRectF(x, 0, timeToX(m.time + m.length) - x, height()), band);
        }
        QColor line = markerColor;
        line.setAlpha(170);
        p.setPen(QPen(line, 0));
        p.drawLine(QPointF(x, 0), QPointF(x, height()));
    }

    if (m_session->hasSelection()) {
        const double a = timeToX(m_session->selectionStart());
        const double b = timeToX(m_session->selectionEnd());
        QColor fill = pal.color(QPalette::Highlight);
        fill.setAlpha(60);
        if (!inverted)
            p.fillRect(QRectF(a, 0, b - a, height()), fill);
        p.setPen(QPen(pal.color(QPalette::Highlight), 0));
        p.drawLine(QPointF(a, 0), QPointF(a, height()));
        p.drawLine(QPointF(b, 0), QPointF(b, height()));
    }

    paintOverlay(p);

    const double cx = timeToX(m_session->cursor());
    p.setPen(QPen(cursorColor(), 0, Qt::DashLine));
    p.drawLine(QPointF(cx, 0), QPointF(cx, height()));

    if (m_playhead >= 0) {
        const double px = timeToX(m_playhead);
        if (!Hud::laser(p, px, 0, height())) { // the HUD's laser (src/chrome/Hud), else a line
            p.setPen(QPen(pal.color(QPalette::Accent), 2));
            p.drawLine(QPointF(px, 0), QPointF(px, height()));
        }
    }

    // Beside the mouse: the time under it (as the clock shows time), and
    // what the view adds (the frequency over the spectrum).
    if (m_pointer.x() > kLabelWidth && m_pointer.x() < width()) {
        QStringList parts;
        if (Prefs::hoverTime())
            parts << Prefs::clock(m_session, std::max(0.0, xToTime(m_pointer.x())));
        if (Prefs::hoverFreq()) {
            const QString extra = pointerExtra(m_pointer);
            if (!extra.isEmpty())
                parts << extra;
        }
        if (!parts.isEmpty()) {
            const QString text = parts.join(QStringLiteral("  "));
            const QFontMetrics fm(font());
            QRectF box(m_pointer + QPointF(12, 14), QSizeF(fm.horizontalAdvance(text) + 8, fm.height() + 4));
            if (box.right() > width())
                box.moveRight(m_pointer.x() - 8);
            if (box.bottom() > height())
                box.moveBottom(m_pointer.y() - 8);
            p.setClipping(false);
            QColor bg = pal.color(QPalette::ToolTipBase);
            bg.setAlpha(220);
            p.fillRect(box, bg);
            p.setPen(pal.color(QPalette::ToolTipText));
            p.drawText(box, Qt::AlignCenter, text);
        }
    }
}

// --- Mouse -------------------------------------------------------------------

void TimeLaneView::mousePressEvent(QMouseEvent *e) {
    if (e->button() != Qt::LeftButton || !m_session->isLoaded())
        return;
    if (hasChannelSwitches() && e->position().x() < kLabelWidth) {
        const int ch = laneAt(e->position().y());
        // Alt+click (as in Audition) or Ctrl+click: this channel alone.
        if (e->modifiers() & (Qt::ControlModifier | Qt::AltModifier))
            m_session->soloChannel(ch);
        else
            m_session->toggleChannel(ch);
        return;
    }
    const double t = xToTime(e->position().x());
    // A time selection or a click ends the spectral selection.
    m_session->clearSpecSelection();
    m_dragging = true;
    m_moved = false;
    m_pressPos = e->position();
    if (e->modifiers() & Qt::ShiftModifier) {
        // Extend: keep the end of the selection (or the cursor) farther
        // from the click.
        if (m_session->hasSelection()) {
            const double a = m_session->selectionStart(), b = m_session->selectionEnd();
            m_anchor = std::abs(t - a) < std::abs(t - b) ? b : a;
        } else {
            m_anchor = m_session->cursor();
        }
        m_moved = true;
        m_session->setSelection(m_anchor, t);
    } else {
        m_anchor = t;
    }
}

void TimeLaneView::mouseMoveEvent(QMouseEvent *e) {
    if (!m_dragging)
        return;
    const double x = e->position().x();
    if (!m_moved && std::abs(x - m_pressPos.x()) < kDragThreshold)
        return;
    m_moved = true;
    // Dragging past an edge scrolls that way.
    if (x < kLabelWidth)
        m_view->scrollBy(-m_view->length() * 0.02);
    else if (x > width())
        m_view->scrollBy(m_view->length() * 0.02);
    m_session->setSelection(m_anchor, xToTime(std::clamp<double>(x, kLabelWidth, width())));
}

void TimeLaneView::mouseReleaseEvent(QMouseEvent *e) {
    if (e->button() != Qt::LeftButton || !m_dragging)
        return;
    m_dragging = false;
    if (!m_moved) {
        m_session->clearSelection();
        m_session->setCursor(xToTime(e->position().x()));
    }
}

// Right-click a surround channel's name: the speaker it is for, as in
// Audition (upstream's waveform.rs and speakers.rs). The channels move
// into WAV order to match, as one undo step.
void TimeLaneView::contextMenuEvent(QContextMenuEvent *e) {
    if (!hasChannelSwitches() || e->pos().x() >= kLabelWidth || !m_session->speakersAssignable()) {
        QWidget::contextMenuEvent(e);
        return;
    }
    const int ch = laneAt(e->pos().y());
    const int current = m_session->channelSpeaker(ch);
    QMenu menu(this);
    QAction *head = menu.addAction(tr("Channel %1").arg(ch + 1));
    QFont bold = head->font();
    bold.setBold(true);
    head->setFont(bold);
    head->setEnabled(false);
    menu.addSeparator();
    const QStringList names = Session::speakerNames();
    for (int bit = 0; bit < names.size(); ++bit) {
        QAction *a = menu.addAction(tr(names[bit].toUtf8().constData()));
        a->setCheckable(true);
        a->setChecked(bit == current);
        a->setObjectName(QStringLiteral("Speaker%1").arg(bit));
        connect(a, &QAction::triggered, this, [this, ch, bit] { m_session->assignSpeaker(ch, bit); });
    }
    menu.exec(e->globalPos());
}

void TimeLaneView::wheelEvent(QWheelEvent *e) {
    if (!m_session->isLoaded())
        return;
    const WheelInput w(e);
    if (w.ctrl)
        m_view->zoomAt(w.zoomFactor(), xToTime(e->position().x()));
    else if (w.alt)
        wheelAlt(w.notches);
    else
        m_view->scrollBy(w.scrollFraction() * m_view->length());
    e->accept();
}
