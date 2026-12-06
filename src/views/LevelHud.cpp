// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.
// Adapted from AudiForm 2's app/src/level_hud.rs, © The Audiform2
// contributors, GPL-3.0-or-later.
#include "views/LevelHud.h"

#include "Session.h"
#include "Theme.h"
#include "chrome/Skin.h"
#include "views/Readable.h"
#include "views/WaveformView.h"

#include <QApplication>
#include <QEvent>
#include <QHelpEvent>
#include <QKeyEvent>
#include <QLineEdit>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QToolTip>
#include <QWheelEvent>
#include <algorithm>
#include <cmath>

namespace {
// Dragging moves this many dB a pixel (Shift: a tenth of it).
constexpr double kDbPerPx = 0.1;
// A wheel notch, in dB (Shift: 0.1 dB).
constexpr double kDbPerNotch = 0.5;
// After the last wheel notch the level applies once the wheel rests.
constexpr int kWheelRestMs = 600;

QString qs(const rust::String &s) { return QString::fromUtf8(s.data(), static_cast<qsizetype>(s.size())); }

// A theme colour, or the palette's stand-in (the System theme).
QColor col(const char *key, const QColor &fallback) {
    const QColor c = Theme::instance()->lookColor(key);
    return c.isValid() ? c : fallback;
}

QColor alpha(QColor c, int a) {
    c.setAlpha(a);
    return c;
}

QColor lerp(const QColor &a, const QColor &b, double t) {
    return QColor::fromRgbF(a.redF() + (b.redF() - a.redF()) * t, a.greenF() + (b.greenF() - a.greenF()) * t,
                            a.blueF() + (b.blueF() - a.blueF()) * t);
}

bool square() { return Theme::instance()->look().value("bevel").isArray(); }

double rounding() {
    return square() ? 0.0 : std::max(4.0, Theme::instance()->lookNumber("rounding", 4.0));
}
} // namespace

LevelHud::LevelHud(Session *session, QWidget *area, WaveformView *wave, QWidget *parent)
    : QWidget(parent), m_session(session), m_area(area), m_wave(wave) {
    setObjectName("LevelHud");
    setFixedSize(kWidth, kHeight);
    setMouseTracking(true);
    setAttribute(Qt::WA_Hover);
    const af2::HudState p = af2::hud_prefs();
    m_shown = p.shown;
    m_pinned = p.pinned;
    m_offset = QPointF(p.x, p.y);
    const rust::Vec<double> travel = af2::hud_travel();
    if (travel.size() == 2) {
        m_min = travel[0];
        m_max = travel[1];
    }
    m_wheelRest.setSingleShot(true);
    m_wheelRest.setInterval(kWheelRestMs);
    connect(&m_wheelRest, &QTimer::timeout, this, [this] {
        if (m_drag != Drag::Knob)
            release();
    });
    // Over the editor view or not (an unpinned HUD shows only then); it
    // follows the view's size.
    area->installEventFilter(this);
    for (QWidget *w : area->findChildren<QWidget *>())
        w->installEventFilter(this);
    auto refresh = [this] {
        place();
        update();
    };
    connect(session, &Session::currentChanged, this, refresh);
    connect(session, &Session::loaded, this, refresh);
    connect(session, &Session::documentsChanged, this, refresh);
    connect(session, &Session::selectionChanged, this, [this] {
        update();
        showPending();
    });
    connect(session, &Session::channelsChanged, this, &LevelHud::showPending);
    connect(Theme::instance(), &Theme::changed, this, qOverload<>(&QWidget::update));
    place();
}

bool LevelHud::busy() const { return m_drag == Drag::Knob || m_wheelRest.isActive() || std::abs(m_db) >= 1e-9 || m_edit; }

void LevelHud::place() {
    if (!m_area)
        return;
    const QRect a(m_area->mapTo(parentWidget(), QPoint(0, 0)), m_area->size());
    const bool fits = a.width() >= kWidth + 20 && a.height() >= kHeight + 10;
    const bool up = m_shown && m_session->isLoaded() && m_area->isVisible() && fits &&
                    (m_pinned || m_overArea || busy() || underMouse());
    if (!up) {
        hide();
        return;
    }
    // Moved by its grip from the top centre, kept inside the view.
    const double maxX = std::max(0.0, (a.width() - kWidth) / 2.0);
    const double maxY = std::max(0.0, a.height() - kHeight - 8.0);
    m_offset = QPointF(std::clamp(m_offset.x(), -maxX, maxX), std::clamp(m_offset.y(), -8.0, maxY));
    const double x = a.center().x() + 0.5 + m_offset.x() - kWidth / 2.0;
    const double y = a.top() + 8 + m_offset.y();
    move(static_cast<int>(std::lround(x)), static_cast<int>(std::lround(y)));
    show();
    raise();
}

bool LevelHud::eventFilter(QObject *o, QEvent *e) {
    if (m_edit && o == m_edit) {
        // Escape leaves the typed value; Enter sets it.
        if (e->type() == QEvent::KeyPress && static_cast<QKeyEvent *>(e)->key() == Qt::Key_Escape) {
            finishTyping(false);
            return true;
        }
        return false;
    }
    switch (e->type()) {
    case QEvent::Enter:
    case QEvent::HoverEnter:
    case QEvent::MouseMove:
        if (!m_overArea) {
            m_overArea = true;
            place();
        }
        break;
    case QEvent::Leave:
        if (o == m_area) {
            // Left the view (the HUD is over it: still "over").
            const QPoint at = m_area->mapFromGlobal(QCursor::pos());
            m_overArea = m_area->rect().contains(at);
            place();
        }
        break;
    case QEvent::Resize:
    case QEvent::Show:
    case QEvent::Hide:
        if (o == m_area)
            QMetaObject::invokeMethod(this, &LevelHud::place, Qt::QueuedConnection);
        break;
    case QEvent::ChildAdded:
        if (auto *c = static_cast<QChildEvent *>(e)->child(); c && c->isWidgetType())
            c->installEventFilter(this);
        break;
    default:
        break;
    }
    return false;
}

void LevelHud::setShownPref(bool on) {
    if (m_shown == on)
        return;
    m_shown = on;
    savePrefs();
    place();
    Q_EMIT shownPrefChanged(on);
}

void LevelHud::setPinned(bool on) {
    if (m_pinned == on)
        return;
    m_pinned = on;
    savePrefs();
    place();
    update();
}

void LevelHud::savePrefs() const {
    af2::hud_set_prefs(af2::HudState{m_shown, m_pinned, static_cast<float>(m_offset.x()), static_cast<float>(m_offset.y())});
}

void LevelHud::setPending(double db) {
    db = std::clamp(db, m_min, m_max);
    if (db == m_db)
        return;
    m_db = db;
    showPending();
    update();
}

void LevelHud::showPending() {
    // Drawn over what it changes, unless a spectral selection keeps it to
    // some of the sound (scaling the whole waveform would mislead).
    const bool preview = std::abs(m_db) >= 1e-9 && m_session->editor().hud_previews();
    m_wave->setPendingGain(preview ? static_cast<float>(std::pow(10.0, m_db / 20.0)) : 1.0f);
}

bool LevelHud::release() {
    const double db = m_db;
    m_db = 0.0;
    m_wheelRest.stop();
    showPending();
    update();
    const bool changed = m_session->applyLevel(db);
    place();
    return changed;
}

// --- Geometry ---------------------------------------------------------------

QRectF LevelHud::gripRect() const { return QRectF(8 - 5.5, 4, 11, kHeight - 8); }
QRectF LevelHud::knobRect() const { return QRectF(kKnobX - 14, kHeight / 2.0 - 14, 28, 28); }
QRectF LevelHud::readoutRect() const { return QRectF(96 - 27, kHeight / 2.0 - 9, 54, 18); }
QRectF LevelHud::pinRect() const { return QRectF(kWidth - 12 - 9, kHeight / 2.0 - 9, 18, 18); }

// --- Input ------------------------------------------------------------------

void LevelHud::mousePressEvent(QMouseEvent *e) {
    if (e->button() != Qt::LeftButton)
        return QWidget::mousePressEvent(e);
    const QPointF p = e->position();
    m_last = e->globalPosition();
    if (gripRect().contains(p)) {
        m_drag = Drag::Grip;
        setCursor(Qt::ClosedHandCursor);
    } else if (knobRect().contains(p)) {
        m_drag = Drag::Knob;
    } else if (pinRect().contains(p)) {
        setPinned(!m_pinned);
    }
    e->accept();
}

void LevelHud::mouseMoveEvent(QMouseEvent *e) {
    const QPointF d = e->globalPosition() - m_last;
    m_last = e->globalPosition();
    if (m_drag == Drag::Grip) {
        m_offset += d;
        place();
    } else if (m_drag == Drag::Knob) {
        const bool fine = e->modifiers() & Qt::ShiftModifier;
        setPending(m_db + (d.x() - d.y()) * kDbPerPx * (fine ? 0.1 : 1.0));
    } else {
        const QPointF p = e->position();
        if (gripRect().contains(p))
            setCursor(Qt::OpenHandCursor);
        else if (knobRect().contains(p) || readoutRect().contains(p))
            setCursor(Qt::SizeVerCursor);
        else
            unsetCursor();
        update();
    }
}

void LevelHud::mouseReleaseEvent(QMouseEvent *e) {
    if (e->button() != Qt::LeftButton)
        return;
    const Drag was = m_drag;
    m_drag = Drag::None;
    if (was == Drag::Grip) {
        setCursor(Qt::OpenHandCursor);
        savePrefs();
    } else if (was == Drag::Knob) {
        release();
    }
}

void LevelHud::mouseDoubleClickEvent(QMouseEvent *e) {
    if (knobRect().contains(e->position()) || readoutRect().contains(e->position())) {
        m_drag = Drag::None;
        startTyping();
    }
}

void LevelHud::wheelEvent(QWheelEvent *e) {
    // Over the knob or the readout it turns the knob; the editor under
    // the HUD must not zoom with it.
    const QPointF p = e->position();
    if (!knobRect().contains(p) && !readoutRect().contains(p)) {
        e->accept();
        return;
    }
    const int dy = e->angleDelta().y() != 0 ? e->angleDelta().y() : e->angleDelta().x();
    if (dy != 0) {
        const bool fine = e->modifiers() & Qt::ShiftModifier;
        setPending(m_db + (dy > 0 ? 1 : -1) * (fine ? 0.1 : kDbPerNotch));
        m_wheelRest.start();
    }
    e->accept();
}

bool LevelHud::event(QEvent *e) {
    if (e->type() == QEvent::ToolTip) {
        const QPointF p = static_cast<QHelpEvent *>(e)->pos();
        QString tip;
        if (gripRect().contains(p))
            tip = tr("Drag to move the HUD");
        else if (knobRect().contains(p))
            tip = tr("Level of the selection (or the whole file): drag, or turn the wheel (Shift: fine). Double-click "
                     "to type a value. Applies on release as one undo step.");
        else if (readoutRect().contains(p))
            tip = m_session->editor().hud_would_clip(m_db)
                      ? tr("Over 0 dBFS: the loudest part will clip. Turn it down, or Normalize instead.")
                      : tr("Double-click to type a level");
        else if (pinRect().contains(p))
            tip = m_pinned ? tr("Pinned: the HUD stays up. Click to show it only while the pointer is over the waveform.")
                           : tr("Pin the HUD so it stays up");
        if (tip.isEmpty())
            QToolTip::hideText();
        else
            QToolTip::showText(static_cast<QHelpEvent *>(e)->globalPos(), tip, this);
        return true;
    }
    if (e->type() == QEvent::Leave || e->type() == QEvent::HoverLeave) {
        update();
        QMetaObject::invokeMethod(this, &LevelHud::place, Qt::QueuedConnection);
    }
    return QWidget::event(e);
}

void LevelHud::startTyping() {
    if (m_edit)
        return;
    m_edit = new QLineEdit(this);
    m_edit->setObjectName("LevelHudValue");
    m_edit->setAlignment(Qt::AlignCenter);
    QFont f = font();
    f.setPixelSize(10);
    m_edit->setFont(f);
    m_edit->setGeometry(readoutRect().toRect());
    m_edit->setText(QString::number(m_db, 'f', 1));
    m_edit->selectAll();
    m_edit->installEventFilter(this);
    connect(m_edit, &QLineEdit::returnPressed, this, [this] { finishTyping(true); });
    connect(m_edit, &QLineEdit::editingFinished, this, [this] {
        if (m_edit && !m_edit->hasFocus())
            finishTyping(true);
    });
    m_edit->show();
    m_edit->setFocus();
    update();
}

void LevelHud::finishTyping(bool keep) {
    if (!m_edit)
        return;
    QString text = m_edit->text().trimmed();
    QLineEdit *edit = m_edit;
    m_edit = nullptr;
    edit->deleteLater();
    // "3", "+3.5", "-6 dB": the number in it.
    text.remove(QStringLiteral("dB"), Qt::CaseInsensitive);
    text.replace(QChar(0x2212), QLatin1Char('-'));
    text.replace(QLatin1Char(','), QLatin1Char('.'));
    bool ok = false;
    const double v = text.trimmed().toDouble(&ok);
    if (keep && ok && std::isfinite(v)) {
        setPending(v);
        release();
    }
    update();
}

// --- Drawing ----------------------------------------------------------------

void LevelHud::paintEvent(QPaintEvent *) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const QPalette &pal = palette();
    const QColor panelRaised = col("panel_raised", pal.color(QPalette::Button));
    const QColor panel = col("panel", pal.color(QPalette::Window));
    const QColor ground = col("background", pal.color(QPalette::Base));
    const QColor border = col("border", pal.color(QPalette::Mid));
    const QColor accent = col("accent", pal.color(QPalette::Highlight));
    const QColor text = col("text", pal.color(QPalette::WindowText));
    const QColor dim = col("text_dim", pal.color(QPalette::PlaceholderText));
    const QColor waveBg = col("wave_background", pal.color(QPalette::Base));
    const QColor waveCentre = col("wave_centre", Theme::instance()->colors().wave);
    const QColor high = col("meter_high", QColor(230, 60, 50));
    const double glow = Theme::instance()->colors().glow;
    const bool dark = panel.lightnessF() < 0.5;
    const QPointF mouse = mapFromGlobal(QCursor::pos());
    const bool over = rect().contains(mouse.toPoint());

    // The glass card, in the theme's panel colours.
    const QRectF r(0.5, 0.5, kWidth - 1, kHeight - 3);
    const double round = rounding();
    p.setPen(Qt::NoPen);
    p.setBrush(QColor(0, 0, 0, 70));
    p.drawRoundedRect(r.translated(0, 2), round, round);
    p.setBrush(alpha(panelRaised, 236));
    p.drawRoundedRect(r, round, round);
    if (!Skin::bevel(p, r, false)) {
        p.setBrush(Qt::NoBrush);
        p.setPen(QPen(alpha(border, 230), 1));
        p.drawRoundedRect(r, round, round);
    }
    const double mid = r.center().y();

    // The grip's dots.
    const QRectF grip = gripRect();
    const bool gripHot = m_drag == Drag::Grip || (over && grip.contains(mouse));
    p.setPen(Qt::NoPen);
    p.setBrush(alpha(gripHot ? accent : dim, 200));
    for (int row = 0; row < 4; ++row)
        for (int k = 0; k < 2; ++k)
            p.drawEllipse(QPointF(grip.center().x() - 2.5 + 5 * k, mid - 7.5 + 5 * row), 1.2, 1.2);

    // A speaker with two waves: level.
    {
        const QPointF c(25, mid);
        QPolygonF body;
        body << c + QPointF(-7, -2.5) << c + QPointF(-4, -2.5) << c + QPointF(0, -6) << c + QPointF(0, 6)
             << c + QPointF(-4, 2.5) << c + QPointF(-7, 2.5);
        p.setBrush(dim);
        p.drawPolygon(body);
        p.setBrush(Qt::NoBrush);
        p.setPen(QPen(dim, 1.3));
        for (auto [rad, a] : {std::pair{4.0, 0.9}, std::pair{7.5, 0.75}}) {
            QPolygonF arc;
            for (int k = 0; k <= 8; ++k) {
                const double t = -a + 2 * a * k / 8.0;
                arc << c + QPointF(1 + rad * std::cos(t), rad * std::sin(t));
            }
            p.drawPolyline(arc);
        }
    }

    // The knob: the arc lit from 0 dB to the level, a cap and a lit pointer.
    {
        const QRectF kr = knobRect();
        const bool hot = m_drag == Drag::Knob || (over && kr.contains(mouse));
        const QPointF c = kr.center();
        const double rad = kr.width() / 2 - 2;
        const double a0 = M_PI * 0.75, sweep = M_PI * 1.5;
        auto at = [&](double f, double rr) {
            const double a = a0 + sweep * f;
            return c + QPointF(std::cos(a), std::sin(a)) * rr;
        };
        auto pos = [&](double v) { return std::clamp((v - m_min) / (m_max - m_min), 0.0, 1.0); };
        auto arc = [&](double from, double to, double rr) {
            QPolygonF pts;
            for (int k = 0; k <= 24; ++k)
                pts << at(from + (to - from) * k / 24.0, rr);
            return pts;
        };
        p.setBrush(Qt::NoBrush);
        p.setPen(QPen(alpha(border, 200), 2));
        p.drawPolyline(arc(0, 1, rad));
        const double f = pos(m_db), f0 = pos(0);
        const double lo = std::min(f, f0), hi = std::max(f, f0);
        if (hi - lo > 1e-3) {
            if (dark && glow > 0) {
                p.setPen(QPen(alpha(accent, int(30 * glow)), 5));
                p.drawPolyline(arc(lo, hi, rad));
            }
            p.setPen(QPen(accent, 2.5));
            p.drawPolyline(arc(lo, hi, rad));
        }
        // The 0 dB tick at the top.
        p.setPen(QPen(alpha(dim, 200), 1));
        p.drawLine(at(f0, rad + 1), at(f0, rad + 3.5));
        p.setPen(Qt::NoPen);
        p.setBrush(QColor(0, 0, 0, 80));
        p.drawEllipse(c + QPointF(0.5, 1.5), rad - 3, rad - 3);
        p.setBrush(lerp(panel, ground, 0.5));
        p.setPen(QPen(alpha(border, 230), 1));
        p.drawEllipse(c, rad - 3, rad - 3);
        const double cap = (rad - 3) * 0.72;
        p.setBrush(lerp(panelRaised, text, hot ? 0.16 : 0.08));
        p.setPen(square() ? QPen(alpha(text, 90), 1) : QPen(Qt::NoPen));
        p.drawEllipse(c, cap, cap);
        p.setPen(QPen(accent, 2));
        p.drawLine(at(f, cap * 0.2), at(f, rad - 4));
        if (hot && glow > 0) {
            p.setBrush(Qt::NoBrush);
            p.setPen(QPen(alpha(accent, int(40 * glow)), 2));
            p.drawEllipse(c, rad + 1, rad + 1);
        }
    }

    // The readout, recessed, red when the level would clip.
    if (!m_edit) {
        const QRectF br = readoutRect();
        const bool clip = m_session->editor().hud_would_clip(m_db);
        const bool hot = over && br.contains(mouse);
        const double rr = square() ? 0 : 2;
        p.setPen(Qt::NoPen);
        p.setBrush(waveBg);
        p.drawRoundedRect(br, rr, rr);
        if (!Skin::bevel(p, br, true)) {
            p.setBrush(Qt::NoBrush);
            p.setPen(QPen(clip ? high : hot ? accent : alpha(border, 230), 1));
            p.drawRoundedRect(br, rr, rr);
        }
        QFont f(QStringLiteral("monospace"));
        f.setStyleHint(QFont::Monospace);
        f.setPixelSize(10);
        p.setFont(f);
        // The accent where it reads on the readout's ground, else the
        // waveform's colour, else the theme's text.
        p.setPen(clip ? high : Readable::pick({waveBg}, {accent, waveCentre, text, panel}));
        p.drawText(br, Qt::AlignCenter, qs(af2::hud_readout(m_db)));
    }

    // The pin: upright and lit when pinned, leaning when not.
    {
        const QRectF pr = pinRect();
        const bool hot = over && pr.contains(mouse);
        const QColor c = m_pinned ? accent : hot ? text : dim;
        if (m_pinned || hot) {
            p.setPen(Qt::NoPen);
            p.setBrush(alpha(accent, m_pinned ? 40 : 20));
            p.drawRoundedRect(pr, 3, 3);
        }
        p.save();
        p.translate(pr.center());
        p.rotate(m_pinned ? 0 : 0.5 * 180 / M_PI);
        p.setPen(Qt::NoPen);
        p.setBrush(c);
        p.drawEllipse(QPointF(0, -3), 3.6, 3.6);
        p.setPen(QPen(c, 1.5));
        p.drawLine(QPointF(0, 0), QPointF(0, 7));
        p.restore();
    }
}
