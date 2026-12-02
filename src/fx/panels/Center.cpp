// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.
// Ported from AudiForm 2's app/src/fx_windows (center.rs, and the
// faceplate parts it takes from space.rs: tinted, plate, key),
// © The Audiform2 contributors, GPL-3.0-or-later. Upstream ported
// center.rs from Audiform (Audiform/src/panels/voice-chain/
// CenterPanel.svelte), written by its author (AudiFormer) for Audiform
// and relicensed there by them.
//
// The Center Channel Extractor's window, on a cyan faceplate. At the top,
// the stereo stage seen from above: the listener at the bottom, left to
// right across, and the place being looked for lit up (its spread follows
// Amplitude discrimination; out-of-phase sound sits behind the listener).
// Drag the light to pick a pan of your own (the extractor turns to
// Custom, keeping the phase it had). Beside it, the Center and Side level
// faders: Center all the way down takes the vocal out, Side all the way
// down keeps only the vocal. Below, two tabs. Extraction: what to look
// for (Center, Left, Right, Surround or Custom, with its phase angle, pan
// and delay, live only for Custom) and the frequency range (its centre
// and width live only for Custom). Discrimination: how strict the match
// is. Advanced holds the FFT size.
#include "fx/panels/Panels.h"

#include <QGraphicsOpacityEffect>
#include <QHBoxLayout>
#include <QHelpEvent>
#include <QLabel>
#include <QLinearGradient>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QRadialGradient>
#include <QStackedWidget>
#include <QToolTip>
#include <QVBoxLayout>

#include <algorithm>
#include <array>
#include <cmath>
#include <functional>
#include <numbers>

#include "fx/FxModel.h"
#include "fx/FxParts.h"
#include "fx/FxWidgets.h"

namespace Fx::Panels {

namespace {

// Graphite with the extractor's cyan light (Audiform's colours).
const QColor kFace(0x17, 0x20, 0x28), kFace2(0x0e, 0x13, 0x18), kInk(0xd7, 0xf4, 0xf1), kGlow(0x3e, 0xd6, 0xd0);

constexpr int kCustom = 4;
// The named frequency ranges (Hz), as the effect has them.
constexpr std::array<std::pair<double, double>, 4> kRangeHz{{{20, 20000}, {20, 250}, {90, 10000}, {160, 12000}}};

// The face's width inside the plate's margin.
constexpr int kFaceW = std::max(520, kMinW);
// One fader's column (fader and its readout).
constexpr int kFaderW = 84;
// A value field's box.
constexpr int kFieldW = 86;
// The tab page's least height, so the window keeps its size across tabs.
constexpr int kPageH = 150;

// The stage, in its own units (scaled to fit, centred): an arc from left
// to right in front of the listener.
constexpr double kSW = 300, kSH = 150, kCX = kSW / 2, kCY = kSH - 18, kRad = 110;
// How far round the arc hard left and right are (degrees from ahead).
constexpr double kReach = 70;

double rad(double deg) { return deg * std::numbers::pi / 180; }

// Pan -100..100 to an angle on the arc (degrees from straight ahead).
double angOf(double pan) { return pan / 100 * kReach; }

// A point `r` from the listener at `deg` from straight ahead.
QPointF pt(double deg, double r) {
    const double a = rad(deg - 90);
    return {kCX + r * std::cos(a), kCY + r * std::sin(a)};
}

// The pan a point on the stage points to (whole steps, -100..100).
double panAt(const QPointF &p) {
    const double deg = std::atan2(p.x() - kCX, -(p.y() - kCY)) * 180 / std::numbers::pi;
    return std::round(std::clamp(deg / kReach * 100, -100.0, 100.0));
}

// The pan and phase being looked for.
std::pair<double, double> aim(int extract, double pan, double phase) {
    switch (extract) {
    case 0:
        return {0, 0};
    case 1:
        return {-100, 0};
    case 2:
        return {100, 0};
    case 3:
        return {0, 180};
    default:
        return {pan, phase};
    }
}

// The light's place: on the arc, or behind the listener for sound out of
// phase.
QPointF spotOf(double pan, double phase) {
    if (std::abs(phase) > 90)
        return {kCX + pan / 100 * 60, kCY + 6};
    return pt(angOf(pan), kRad);
}

// The frequency range taking part (Hz).
std::pair<double, double> band(int range, double centre, double width) {
    if (range >= 0 && range < static_cast<int>(kRangeHz.size()))
        return kRangeHz[range];
    const double half = std::pow(2.0, width / 2);
    return {centre / half, centre * half};
}

QString hz(double f) {
    if (f >= 1000)
        return QString::number(f / 1000, 'f', f >= 10000 ? 0 : 1) + QStringLiteral(" kHz");
    return QString::number(std::round(f)) + QStringLiteral(" Hz");
}

// A level fader's readout: "off" at the floor.
QString levelText(double v, double floor) {
    if (v <= floor + 1e-9)
        return QStringLiteral("off");
    return (v > 0 ? QStringLiteral("+") : QString()) + QString::number(v, 'f', 1) + QStringLiteral(" dB");
}

const char *const kExtract[5] = {"Center", "Left", "Right", "Surround", "Custom"};

// The line under the title: what it looks for and where.
QString subText(int extract, double pan, double phase, double lo, double hi) {
    QString what;
    if (extract == 3)
        what = QStringLiteral("out-of-phase sound");
    else if (extract == kCustom)
        what = QStringLiteral("pan %1%2, %3°")
                   .arg(pan > 0 ? QStringLiteral("+") : QString())
                   .arg(std::round(pan) + 0.0)
                   .arg(std::round(phase) + 0.0);
    else
        what = QStringLiteral("%1 of the mix").arg(QString::fromLatin1(kExtract[std::clamp(extract, 0, 4)]).toLower());
    return QStringLiteral("%1 · %2 to %3").arg(what, hz(lo), hz(hi));
}

int index(const FxModel *m, const QString &key, int n) {
    return std::min(static_cast<int>(std::lround(std::max(0.0, m->get(key)))), n - 1);
}

QFont px(const QFont &base, double size, bool bold = false) {
    QFont f = base;
    f.setPixelSize(std::max(7, static_cast<int>(std::lround(size))));
    f.setBold(bold);
    return f;
}

// The theme with the extractor's faceplate blended in (space.rs tinted).
// On a dark theme the face, ink and light are mostly the faceplate's; on
// a light theme the face takes a tint of the glow and the light is the
// glow darkened enough to read on it. The widgets inside take it from the
// palette.
QPalette tinted(const QPalette &base) {
    const Colors c = Colors::of(base);
    Colors t = c;
    const QColor black(0, 0, 0);
    if (c.dark) {
        t.raised = mix(c.raised, kFace, 0.8);
        t.background = mix(c.background, kFace2, 0.8);
        t.panel = mix(c.panel, kFace2, 0.6);
        t.well = mix(c.well, mix(kFace2, black, 0.55), 0.7);
        t.accent = mix(c.accent, kGlow, 0.85);
        t.accentAlt = mix(c.accentAlt, kGlow, 0.5);
        t.text = mix(c.text, kInk, 0.6);
        t.dim = mix(c.dim, mix(kInk, kFace, 0.45), 0.5);
        t.border = mix(c.border, kFace2, 0.3);
    } else {
        t.raised = mix(c.raised, kGlow, 0.12);
        t.background = mix(c.background, kGlow, 0.10);
        t.panel = mix(c.panel, kGlow, 0.08);
        t.well = mix(c.well, kGlow, 0.10);
        t.accent = mix(mix(kGlow, black, 0.45), c.accent, 0.2);
        t.accentAlt = mix(c.accentAlt, t.accent, 0.5);
    }
    QPalette p = base;
    p.setColor(QPalette::Window, t.panel);
    p.setColor(QPalette::WindowText, t.text);
    p.setColor(QPalette::Text, t.text);
    p.setColor(QPalette::ButtonText, t.text);
    p.setColor(QPalette::PlaceholderText, t.dim);
    p.setColor(QPalette::Highlight, t.accent);
    p.setColor(QPalette::Button, t.raised);
    p.setColor(QPalette::Dark, t.background);
    p.setColor(QPalette::Base, t.well);
    p.setColor(QPalette::Midlight, t.border);
    p.setColor(QPalette::LinkVisited, t.accentAlt);
    return p;
}

// The faceplate's palette on every widget on it. Under the app's style
// sheet a widget does not take its parent's palette, so each gets its own
// (labels in the ink at their own strength); and as polishing a widget
// can put its old palette back, it is laid on again when the plate shows.
void tint(QWidget *plate, const QPalette &pal) {
    plate->setPalette(pal);
    for (QWidget *w : plate->findChildren<QWidget *>()) {
        QPalette p = pal;
        const QVariant a = w->property("inkAlpha");
        if (a.isValid())
            p.setColor(QPalette::WindowText, alpha(pal.color(QPalette::WindowText), a.toInt()));
        w->setPalette(p);
    }
}

// The faceplate: its face blended from top to bottom, lit from the top in
// its glow.
class Plate : public QWidget {
public:
    using QWidget::QWidget;
    // The faceplate's palette, on the plate and everything on it.
    void setTint(const QPalette &pal) {
        m_tint = pal;
        tint(this, pal);
    }
    void retint() { tint(this, m_tint); }

protected:
    void showEvent(QShowEvent *) override { retint(); }

    void paintEvent(QPaintEvent *) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        const Colors c = Colors::of(palette());
        const QRectF r = QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5);
        constexpr double rad = 8;
        vgrad(p, r, rad, c.raised, c.background);
        // The glow from the top, gone by about halfway down.
        const QRectF g(QPointF(r.left() + rad, r.top() + 1), QPointF(r.right() - rad, r.top() + r.height() * 0.55));
        QLinearGradient lg(0, g.top(), 0, g.bottom());
        lg.setColorAt(0, alpha(c.accent, c.dark ? 26 : 18));
        lg.setColorAt(1, Qt::transparent);
        p.fillRect(g, lg);
        p.setPen(QPen(QColor(255, 255, 255, 18), 1));
        p.drawLine(QPointF(r.left() + rad, r.top() + 1), QPointF(r.right() - rad, r.top() + 1));
        p.setBrush(Qt::NoBrush);
        p.setPen(QPen(c.dark ? QColor(0, 0, 0, 230) : alpha(c.border, 230), 1));
        p.drawRoundedRect(r, rad, rad);
    }

private:
    QPalette m_tint;
};

// A thin lit line across the face.
class Rule : public QWidget {
public:
    Rule(int a, QWidget *parent) : QWidget(parent), m_alpha(a) { setFixedSize(kFaceW, 1); }

protected:
    void paintEvent(QPaintEvent *) override {
        QPainter p(this);
        p.fillRect(rect(), alpha(Colors::of(palette()).accent, m_alpha));
    }

private:
    int m_alpha;
};

// The title plate: the name and what it looks for.
class Title : public QWidget {
public:
    explicit Title(FxModel *m, QWidget *parent) : QWidget(parent), m_model(m) {
        setFixedSize(kFaceW, 22);
        connect(m, &FxModel::edited, this, [this] { update(); });
    }

protected:
    void paintEvent(QPaintEvent *) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        const Colors c = Colors::of(palette());
        QFont f = px(font(), 14, true);
        f.setLetterSpacing(QFont::AbsoluteSpacing, 1.4);
        p.setFont(f);
        p.setPen(c.accent);
        const QString title = QObject::tr("CENTER CHANNEL EXTRACTOR");
        p.drawText(QRectF(0, 0, width(), height()), Qt::AlignLeft | Qt::AlignVCenter, title);
        const double tw = QFontMetricsF(f).horizontalAdvance(title);
        const int extract = index(m_model, "extract", 5);
        const int range = index(m_model, "range", 5);
        const auto [pan, phase] = aim(extract, m_model->get("pan"), m_model->get("phase"));
        const auto [lo, hi] = band(range, m_model->get("center_freq"), m_model->get("width"));
        p.setFont(px(font(), 11));
        p.setPen(alpha(c.text, 150));
        p.drawText(QRectF(tw + 8, 0, width() - tw - 8, height()), Qt::AlignLeft | Qt::AlignVCenter,
                   subText(extract, pan, phase, lo, hi));
    }

private:
    FxModel *m_model;
};

// Points along an arc `r` from the listener, from `a0` to `a1` degrees.
QList<QPointF> arcPts(double r, double a0, double a1) {
    const int n = std::max(2, static_cast<int>(std::ceil(std::abs(a1 - a0) / 3)));
    QList<QPointF> out;
    for (int i = 0; i <= n; ++i)
        out << pt(a0 + (a1 - a0) * i / n, r);
    return out;
}

// The stage seen from above, with the light to drag.
class Stage : public QWidget {
public:
    Stage(FxModel *m, QSize size, QWidget *parent) : QWidget(parent), m_model(m) {
        setFixedSize(size);
        setMouseTracking(true);
        connect(m, &FxModel::edited, this, [this] { update(); });
    }

protected:
    double scale() const { return std::min(width() / kSW, height() / kSH); }
    QPointF origin() const { return QPointF(width(), height()) / 2 - QPointF(kSW, kSH) * scale() / 2; }
    QPointF at(const QPointF &q) const { return origin() + q * scale(); }
    std::pair<double, double> aimNow() const {
        return aim(index(m_model, "extract", 5), m_model->get("pan"), m_model->get("phase"));
    }
    QRectF hit() const {
        const auto [pan, phase] = aimNow();
        const QPointF s = at(spotOf(pan, phase));
        const double h = 22 * scale();
        return {s.x() - h, s.y() - h, 2 * h, 2 * h};
    }

    void paintEvent(QPaintEvent *) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        const Colors c = Colors::of(palette());
        const QRectF r(rect());
        const double s = scale();
        const auto [pan, phase] = aimNow();
        QPainterPath clip;
        clip.addRoundedRect(r, 4, 4);
        p.setClipPath(clip);

        // The floor: dark, lit from where the listener sits.
        p.fillRect(r, mix(c.well, QColor(0, 0, 0), 0.35));
        p.save();
        p.translate(r.center().x(), r.bottom());
        p.scale(r.width() * 0.9, r.height() * 1.2);
        QRadialGradient fan(0, 0, 1);
        fan.setColorAt(0, alpha(c.accent, 34));
        fan.setColorAt(1, Qt::transparent);
        p.setPen(Qt::NoPen);
        p.setBrush(fan);
        p.drawPie(QRectF(-1, -1, 2, 2), 0, 180 * 16);
        p.restore();
        auto poly = [&](const QList<QPointF> &pts) {
            QPainterPath path;
            for (int i = 0; i < pts.size(); ++i)
                i ? path.lineTo(at(pts[i])) : path.moveTo(at(pts[i]));
            return path;
        };
        // Rings and rays.
        p.setBrush(Qt::NoBrush);
        p.setPen(QPen(alpha(c.accent, 31), s));
        for (double k : {0.35, 0.6, 0.85})
            p.drawPath(poly(arcPts(kRad * k, -kReach, kReach)));
        p.setPen(QPen(alpha(c.accent, 26), s));
        for (double a : {-70.0, -35.0, 0.0, 35.0, 70.0})
            p.drawLine(at(QPointF(kCX, kCY)), at(pt(a, kRad)));
        // The lit wedge toward the spot (not for sound behind the listener).
        if (std::abs(phase) <= 90) {
            const double spread = 6 + m_model->get("amp_disc") / 20 * 40;
            const double a = angOf(pan);
            QPolygonF wedge;
            wedge << at(QPointF(kCX, kCY));
            for (const QPointF &q : arcPts(kRad + 16, a - spread / 2, a + spread / 2))
                wedge << at(q);
            const QRectF b = wedge.boundingRect();
            QLinearGradient g(0, b.top(), 0, b.bottom());
            g.setColorAt(0, alpha(c.accent, 82));
            g.setColorAt(1, alpha(c.accent, 5));
            p.setPen(Qt::NoPen);
            p.setBrush(g);
            p.drawPolygon(wedge);
        }
        // The arc, its ends' names and the listener.
        p.setBrush(Qt::NoBrush);
        p.setPen(QPen(alpha(c.accent, 140), 1.5 * s));
        p.drawPath(poly(arcPts(kRad, -kReach, kReach)));
        p.setFont(px(font(), 10 * s));
        p.setPen(alpha(c.text, 180));
        const QFontMetricsF fm(p.font());
        auto label = [&](const QPointF &q, Qt::Alignment al, const QString &t) {
            const double w = fm.horizontalAdvance(t), h = fm.height();
            const double x = al & Qt::AlignRight ? q.x() - w : al & Qt::AlignHCenter ? q.x() - w / 2 : q.x();
            const double y = al & Qt::AlignBottom ? q.y() - h : q.y() - h / 2;
            p.drawText(QRectF(x, y, w + 1, h), Qt::AlignLeft | Qt::AlignTop, t);
        };
        label(at(pt(-kReach, kRad + 10) - QPointF(4, 0)), Qt::AlignRight | Qt::AlignVCenter, QStringLiteral("L"));
        label(at(pt(kReach, kRad + 10) + QPointF(4, 0)), Qt::AlignLeft | Qt::AlignVCenter, QStringLiteral("R"));
        label(at(QPointF(kCX + 30, kCY - kRad + 4)), Qt::AlignHCenter | Qt::AlignBottom, QStringLiteral("C"));
        const QPointF head = at(QPointF(kCX, kCY));
        p.setBrush(mix(c.background, c.accent, 0.15));
        p.setPen(QPen(alpha(c.text, 153), s));
        p.drawEllipse(head, 7 * s, 7 * s);

        // The light, with its soft glow: bright in the middle, gone at its
        // edge.
        const QPointF spot = at(spotOf(pan, phase));
        const QColor core = mix(c.accent, QColor(255, 255, 255), 0.45);
        QRadialGradient glow(spot, 22 * s);
        glow.setColorAt(0, alpha(core, 242));
        glow.setColorAt(0.6, alpha(c.accent, 89));
        glow.setColorAt(1, Qt::transparent);
        p.setPen(Qt::NoPen);
        p.setBrush(glow);
        p.drawEllipse(spot, 22 * s, 22 * s);
        p.setBrush(mix(c.text, QColor(255, 255, 255), 0.6));
        p.setPen(QPen(mix(c.background, QColor(0, 0, 0), 0.4), s));
        p.drawEllipse(spot, 5 * s, 5 * s);
        p.setClipping(false);
        p.setBrush(Qt::NoBrush);
        p.setPen(QPen(alpha(c.accent, 46), 1));
        p.drawRoundedRect(r.adjusted(0.5, 0.5, -0.5, -0.5), 4, 4);
    }

    void moveTo(const QPointF &pos) {
        const QPointF here = (pos - origin()) / scale();
        const int extract = index(m_model, "extract", 5);
        const double phase = aimNow().second;
        m_model->setLive("pan", panAt(here));
        if (extract != kCustom) {
            // Dragging away from a named place makes it Custom, at the
            // phase it had: one step with the pan.
            m_model->setLive("extract", kCustom);
            m_model->setLive("phase", phase);
        }
    }
    void mousePressEvent(QMouseEvent *e) override {
        if (e->button() != Qt::LeftButton || !hit().contains(e->position()))
            return;
        m_drag = true;
        setCursor(Qt::ClosedHandCursor);
        moveTo(e->position());
    }
    void mouseMoveEvent(QMouseEvent *e) override {
        if (m_drag) {
            moveTo(e->position());
            return;
        }
        setCursor(hit().contains(e->position()) ? Qt::OpenHandCursor : Qt::ArrowCursor);
    }
    void mouseReleaseEvent(QMouseEvent *e) override {
        if (!m_drag)
            return;
        m_drag = false;
        m_model->release(m_model->k("pan"));
        setCursor(hit().contains(e->position()) ? Qt::OpenHandCursor : Qt::ArrowCursor);
    }
    bool event(QEvent *e) override {
        if (e->type() == QEvent::ToolTip) {
            auto *h = static_cast<QHelpEvent *>(e);
            if (hit().contains(h->pos()))
                QToolTip::showText(h->globalPos(), QObject::tr("Drag to look at another pan"), this);
            else
                QToolTip::hideText();
            return true;
        }
        return QWidget::event(e);
    }

private:
    FxModel *m_model;
    bool m_drag = false;
};

// A faceplate key: a dark switch, lit in the glow when on.
class Key : public QWidget {
public:
    Key(const QString &label, QWidget *parent) : QWidget(parent), m_label(label.toUpper()) {
        setFixedSize(static_cast<int>(std::ceil(QFontMetricsF(keyFont()).horizontalAdvance(m_label))) + 20, 24);
        setCursor(Qt::PointingHandCursor);
    }
    void setLit(bool on) {
        m_lit = on;
        update();
    }
    std::function<void()> clicked;

protected:
    QFont keyFont() const {
        QFont f = px(font(), 11);
        f.setLetterSpacing(QFont::AbsoluteSpacing, 0.9);
        return f;
    }
    void paintEvent(QPaintEvent *) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        const Colors c = Colors::of(palette());
        const QRectF r = QRectF(rect()).adjusted(2, 2, -2, -2);
        constexpr double rad = 4;
        const bool hot = underMouse();
        const QColor white(255, 255, 255), black(0, 0, 0);
        QColor top, bottom, ink;
        if (m_lit) {
            top = mix(c.accent, white, 0.12);
            bottom = c.accent;
            ink = c.dark ? QColor(17, 17, 17) : white;
        } else if (c.dark) {
            top = mix(c.raised, white, hot ? 0.16 : 0.10);
            bottom = mix(c.background, black, 0.25);
            ink = hot ? c.accent : alpha(c.text, 185);
        } else {
            top = mix(c.raised, white, hot ? 0.55 : 0.4);
            bottom = mix(c.raised, black, 0.12);
            ink = hot ? c.accent : c.text;
        }
        if (m_lit) {
            p.setBrush(Qt::NoBrush);
            p.setPen(QPen(alpha(c.accent, 80), 2));
            p.drawRoundedRect(r.adjusted(-1.5, -1.5, 1.5, 1.5), rad + 1.5, rad + 1.5);
        }
        vgrad(p, r, rad, top, bottom);
        p.setPen(QPen(QColor(255, 255, 255, m_lit ? 90 : 28), 1));
        p.drawLine(QPointF(r.left() + rad, r.top() + 1), QPointF(r.right() - rad, r.top() + 1));
        p.setBrush(Qt::NoBrush);
        p.setPen(QPen(c.dark ? QColor(0, 0, 0, 240) : alpha(c.border, 230), 1));
        p.drawRoundedRect(r, rad, rad);
        p.setFont(keyFont());
        p.setPen(ink);
        p.drawText(r, Qt::AlignCenter, m_label);
    }
    void mousePressEvent(QMouseEvent *e) override {
        if (e->button() == Qt::LeftButton && clicked)
            clicked();
    }
    void enterEvent(QEnterEvent *) override { update(); }
    void leaveEvent(QEvent *) override { update(); }

private:
    QString m_label;
    bool m_lit = false;
};

// A disclosure header: a small triangle and a name, opening what is
// under it.
class Disclosure : public QWidget {
public:
    Disclosure(const QString &label, QWidget *parent) : QWidget(parent), m_label(label) {
        setFixedSize(QFontMetrics(px(font(), 11)).horizontalAdvance(label) + 22, 18);
        setCursor(Qt::PointingHandCursor);
    }
    bool open() const { return m_open; }
    std::function<void(bool)> toggled;

protected:
    void paintEvent(QPaintEvent *) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        const Colors c = Colors::of(palette());
        const QColor col = alpha(c.text, underMouse() ? 230 : 180);
        const QPointF m(7, height() / 2.0);
        QPolygonF tri;
        if (m_open)
            tri << m + QPointF(-4, -2.5) << m + QPointF(4, -2.5) << m + QPointF(0, 3);
        else
            tri << m + QPointF(-2.5, -4) << m + QPointF(3, 0) << m + QPointF(-2.5, 4);
        p.setPen(Qt::NoPen);
        p.setBrush(col);
        p.drawPolygon(tri);
        p.setFont(px(font(), 11));
        p.setPen(col);
        p.drawText(QRectF(16, 0, width() - 16, height()), Qt::AlignLeft | Qt::AlignVCenter, m_label);
    }
    void mousePressEvent(QMouseEvent *e) override {
        if (e->button() != Qt::LeftButton)
            return;
        m_open = !m_open;
        update();
        if (toggled)
            toggled(m_open);
    }
    void enterEvent(QEnterEvent *) override { update(); }
    void leaveEvent(QEvent *) override { update(); }

private:
    QString m_label;
    bool m_open = false;
};

// A label in the faceplate's ink at `a` of 255.
QLabel *ink(const QString &s, int a, QWidget *parent, bool wrap = false) {
    auto *l = new QLabel(s, parent);
    l->setFont(px(l->font(), 11));
    l->setProperty("inkAlpha", a);
    l->setWordWrap(wrap);
    return l;
}

// A level fader's readout: its name and level, in the light (or the
// meter's red when off).
class LevelText : public QWidget {
public:
    LevelText(FxModel *m, const QString &key, const QString &name, QWidget *parent)
        : QWidget(parent), m_model(m), m_key(key), m_name(name) {
        setFixedSize(kFaderW, 16);
        connect(m, &FxModel::edited, this, [this] { update(); });
    }
    QString text() const {
        const FxCtl *c = m_model->ctl(m_key);
        return QStringLiteral("%1: %2").arg(m_name, levelText(m_model->get(m_key), c ? c->min : -1e9));
    }

protected:
    void paintEvent(QPaintEvent *) override {
        QPainter p(this);
        const Colors c = Colors::of(palette());
        const QString t = text();
        p.setFont(px(font(), 10));
        p.setPen(t.endsWith(QLatin1String(": off")) ? c.meterHigh : c.accent);
        p.drawText(rect(), Qt::AlignCenter, t);
    }

private:
    FxModel *m_model;
    QString m_key, m_name;
};

// Shown dimmed and still when `on` is false.
void enable(QWidget *w, bool on) {
    w->setEnabled(on);
    auto *fade = qobject_cast<QGraphicsOpacityEffect *>(w->graphicsEffect());
    if (!fade) {
        fade = new QGraphicsOpacityEffect(w);
        w->setGraphicsEffect(fade);
    }
    fade->setOpacity(on ? 1.0 : 0.4);
}

// A setting's name and its value box.
QWidget *field(FxModel *m, const QString &key, const QString &label, QWidget *parent) {
    const int k = m->k(key);
    if (k < 0)
        return nullptr;
    const FxCtl c = m->ctls()[k];
    auto *w = new QWidget(parent);
    w->setObjectName(QStringLiteral("Field:") + key);
    auto *h = new QHBoxLayout(w);
    h->setContentsMargins(0, 0, 0, 0);
    h->setSpacing(6);
    h->addWidget(ink(label, 190, w));
    const QString unit = c.unit;
    auto *box = new ValueBox(
        c.min, c.max, c.log,
        [unit](double v) {
            return unit == QLatin1String("ms") ? QString::number(v, 'f', 2) + QStringLiteral(" ms") : fmtUnit(v, unit);
        },
        w);
    box->setObjectName(QStringLiteral("Box:") + key);
    box->setBoxWidth(kFieldW);
    box->setValue(m->values()[k]);
    QObject::connect(box, &ValueBox::edited, m, [m, k](double v, bool final) { m->setAt(k, v, final); });
    QObject::connect(m, &FxModel::edited, box, [m, k, box](int which, bool) {
        if (which == k || which < 0)
            box->setValue(m->values()[k]);
    });
    h->addWidget(box);
    return w;
}

QHBoxLayout *fieldRow(const QList<QWidget *> &fields) {
    auto *h = new QHBoxLayout;
    h->setContentsMargins(0, 0, 0, 0);
    h->setSpacing(14);
    for (QWidget *f : fields)
        if (f)
            h->addWidget(f);
    h->addStretch(1);
    return h;
}

// A level fader with its readout under it.
QWidget *fader(FxModel *m, const QString &key, const QString &name, int h, QWidget *parent) {
    const FxCtl *ctl = m->ctl(key);
    if (!ctl)
        return nullptr;
    auto *col = new QWidget(parent);
    col->setFixedSize(kFaderW, h);
    auto *v = new QVBoxLayout(col);
    v->setContentsMargins(0, 0, 0, 0);
    v->setSpacing(2);
    VFader *f = VFader::bound(m, key, QSize(24, h - 18), {}, col);
    f->setToolTip(QObject::tr("%1: drag (Shift: fine), wheel, double-click for 0 dB").arg(ctl->name));
    v->addWidget(f, 0, Qt::AlignHCenter);
    auto *label = new LevelText(m, key, name, col);
    label->setObjectName(QStringLiteral("Level:") + key);
    v->addWidget(label, 0, Qt::AlignHCenter);
    v->addStretch(1);
    return col;
}

QWidget *extraction(FxModel *m, QWidget *parent) {
    auto *page = new QWidget(parent);
    auto *v = new QVBoxLayout(page);
    v->setContentsMargins(0, 0, 0, 0);
    v->setSpacing(0);
    v->addWidget(ink(QObject::tr("Extract"), 180, page));
    v->addSpacing(2);
    v->addWidget(Segmented::bound(m, "extract",
                                  {QObject::tr("The middle of the mix: usually the lead vocal"), QObject::tr("Hard left"),
                                   QObject::tr("Hard right"), QObject::tr("Out-of-phase sound, as from a surround mix"),
                                   QObject::tr("A pan, phase angle and delay of your own")},
                                  page),
                 0, Qt::AlignLeft);
    v->addSpacing(4);
    QWidget *phase = field(m, "phase", QObject::tr("Phase angle"), page);
    QWidget *pan = field(m, "pan", QObject::tr("Pan"), page);
    QWidget *delay = field(m, "delay", QObject::tr("Delay"), page);
    v->addLayout(fieldRow({phase, pan, delay}));
    v->addSpacing(kGapS);
    v->addWidget(ink(QObject::tr("Frequency range"), 180, page));
    v->addSpacing(2);
    v->addWidget(Segmented::bound(m, "range", {}, page), 0, Qt::AlignLeft);
    v->addSpacing(4);
    QWidget *centre = field(m, "center_freq", QObject::tr("Center frequency"), page);
    QWidget *width = field(m, "width", QObject::tr("Width"), page);
    v->addLayout(fieldRow({centre, width}));
    v->addStretch(1);
    // Pan, phase and delay are live only for Custom; the centre and width
    // only for a range of your own.
    auto sync = [m, phase, pan, delay, centre, width](int, bool) {
        const bool custom = index(m, "extract", 5) == kCustom;
        const bool own = index(m, "range", 5) == static_cast<int>(kRangeHz.size());
        for (QWidget *w : {phase, pan, delay})
            if (w)
                enable(w, custom);
        for (QWidget *w : {centre, width})
            if (w)
                enable(w, own);
    };
    QObject::connect(m, &FxModel::edited, page, sync);
    sync(-1, true);
    return page;
}

QWidget *discrimination(FxModel *m, QWidget *parent) {
    auto *page = new QWidget(parent);
    auto *v = new QVBoxLayout(page);
    v->setContentsMargins(0, 0, 0, 0);
    v->setSpacing(kGapS);
    const std::pair<const char *, const char *> knobs[5] = {{"bleed", "Crossover bleed"},
                                                            {"phase_disc", "Phase"},
                                                            {"amp_disc", "Amplitude"},
                                                            {"amp_band", "Amp. bandwidth"},
                                                            {"decay", "Spectral decay"}};
    QList<QWidget *> dials;
    for (const auto &[key, name] : knobs)
        dials << Dial::bound(m, QLatin1String(key), kKnob + 8, QObject::tr(name));
    QWidget *row = cells(dials, page);
    row->setFixedWidth(kFaceW);
    v->addWidget(row);
    QLabel *hint = ink(QObject::tr("Lower Phase and Amplitude find only sound right at the spot; higher catch more "
                                   "around it. Crossover bleed softens the edge. Spectral decay smooths a fluttery, "
                                   "watery sound."),
                       140, page, true);
    hint->setFixedWidth(kFaceW);
    v->addWidget(hint);
    v->addStretch(1);
    return page;
}

} // namespace

QWidget *center(FxModel *m, QWidget *parent) {
    for (const char *k : {"extract", "pan", "phase", "range", "center", "side", "amp_disc"})
        if (!m->has(QLatin1String(k)))
            return nullptr;
    auto *plate = new Plate(parent);
    plate->setObjectName("CenterExtractor");
    plate->setPalette(tinted(parent ? parent->palette() : plate->palette()));
    auto *v = new QVBoxLayout(plate);
    v->setContentsMargins(kGap + 2, kGap + 2, kGap + 2, kGap + 2);
    v->setSpacing(0);

    // The title plate.
    v->addWidget(new Title(m, plate));
    v->addWidget(new Rule(77, plate));
    v->addSpacing(kGapS);

    // The stage and the two faders beside it.
    const int stageW = kFaceW - 2 * kFaderW - kGapS;
    const int stageH = static_cast<int>(std::round(stageW * kSH / kSW));
    auto *top = new QHBoxLayout;
    top->setContentsMargins(0, 0, 0, 0);
    top->setSpacing(0);
    auto *stage = new Stage(m, QSize(stageW, stageH), plate);
    stage->setObjectName("CenterStage");
    top->addWidget(stage);
    top->addSpacing(kGapS);
    top->addWidget(fader(m, "center", QObject::tr("Center"), stageH, plate));
    top->addWidget(fader(m, "side", QObject::tr("Side"), stageH, plate));
    top->addStretch(1);
    v->addLayout(top);
    v->addSpacing(kGap);

    // The tabs.
    auto *pages = new QStackedWidget(plate);
    pages->setFixedWidth(kFaceW);
    pages->addWidget(extraction(m, pages));
    pages->addWidget(discrimination(m, pages));
    pages->setMinimumHeight(kPageH);
    auto *tabs = new QHBoxLayout;
    tabs->setContentsMargins(0, 0, 0, 0);
    tabs->setSpacing(4);
    QList<Key *> keys;
    for (const char *name : {"Extraction", "Discrimination"}) {
        auto *key = new Key(QObject::tr(name), plate);
        key->setObjectName(QStringLiteral("Tab:") + QLatin1String(name));
        keys << key;
        tabs->addWidget(key);
    }
    tabs->addStretch(1);
    for (int i = 0; i < keys.size(); ++i)
        keys[i]->clicked = [keys, pages, plate, i] {
            pages->setCurrentIndex(i);
            plate->retint();
            for (int j = 0; j < keys.size(); ++j)
                keys[j]->setLit(j == i);
        };
    keys[0]->setLit(true);
    v->addLayout(tabs);
    v->addSpacing(2);
    v->addWidget(new Rule(64, plate));
    v->addSpacing(kGapS);
    v->addWidget(pages);

    // Advanced: the FFT size.
    auto *adv = new Disclosure(QObject::tr("Advanced"), plate);
    adv->setObjectName("CenterAdvanced");
    v->addWidget(adv);
    auto *more = new QWidget(plate);
    auto *mv = new QVBoxLayout(more);
    mv->setContentsMargins(16, 2, 0, 0);
    mv->setSpacing(4);
    auto *fft = new QHBoxLayout;
    fft->setSpacing(6);
    fft->addWidget(ink(QObject::tr("FFT size"), 190, more));
    if (QWidget *list = boundList(m, "fft", more))
        fft->addWidget(list);
    fft->addStretch(1);
    mv->addLayout(fft);
    QLabel *hint = ink(
        QObject::tr("Larger sizes separate low frequencies better but smear quick sounds and add delay."), 140, more,
        true);
    hint->setFixedWidth(kFaceW - 16);
    mv->addWidget(hint);
    more->hide();
    adv->toggled = [more, plate](bool open) {
        more->setVisible(open);
        plate->retint();
    };
    v->addWidget(more);
    plate->setTint(plate->palette());
    return plate;
}

} // namespace Fx::Panels
