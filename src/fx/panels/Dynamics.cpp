// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.
// Ported from AudiForm 2's app/src/fx_windows (dynamics.rs),
// © The Audiform2 contributors, GPL-3.0-or-later.
//
// The Vox Strip face after the lead's Audiform panel: a heading with the
// Low Cut switch, three numbered modules in signal order (Dynamics, Tone,
// Effects), each with a power light, a style stepper with the style's
// icon, its main controls and a trim, and the Input and Output dials
// either side of an output ladder. (Upstream's own Compressor, Limiter,
// Noise Gate and De-Esser faces are for built-in effects this app does
// not list.)
//
// The bars show the reduction worked out from the rack's input level and
// the unit's own curve and timing; the ladder shows the rack's output.
#include "fx/panels/Panels.h"

#include <QGraphicsOpacityEffect>
#include <QHBoxLayout>
#include <QHelpEvent>
#include <QLinearGradient>
#include <QMouseEvent>
#include <QPainter>
#include <QToolTip>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>
#include <memory>
#include <optional>
#include <tuple>

#include "fx/FxModel.h"
#include "fx/FxParts.h"
#include "fx/FxWidgets.h"

namespace Fx::Panels {

namespace {

QFont px(const QFont &base, double size, double spacing = 0) {
    QFont f = base;
    f.setPixelSize(std::max(7, static_cast<int>(std::lround(size))));
    if (spacing != 0)
        f.setLetterSpacing(QFont::AbsoluteSpacing, spacing);
    return f;
}

// Text in capitals, spaced out: its width.
double capsWidth(const QFont &base, const QString &text, double size, double spacing) {
    return QFontMetricsF(px(base, size, spacing)).horizontalAdvance(text.toUpper());
}

// Text in capitals, spaced out, its left end at `x` and centred on `y`.
void caps(QPainter &p, double x, double y, const QString &text, double size, double spacing, const QColor &col) {
    p.save();
    p.setFont(px(p.font(), size, spacing));
    p.setPen(col);
    const QFontMetricsF fm(p.font());
    const QString t = text.toUpper();
    p.drawText(QRectF(x, y - fm.height() / 2, fm.horizontalAdvance(t) + 4, fm.height()), Qt::AlignLeft | Qt::AlignVCenter,
               t);
    p.restore();
}

// An icon fitted into `r` keeping its box's shape, centred (parts.rs icon).
void fitIcon(QPainter &p, const QString &d, const QSizeF &vb, const QRectF &r, const QPen &pen) {
    const double s = std::min(r.width() / vb.width(), r.height() / vb.height());
    const QSizeF size = vb * s;
    icon(p, d, vb, QRectF(r.center() - QPointF(size.width() / 2, size.height() / 2), size), pen);
}

// A widget drawn by a function (told where the pointer is), repainted
// when the model changes; clicks and tips by position.
class Pad : public QWidget {
public:
    using Paint = std::function<void(QPainter &, const QRectF &, const Colors &, const std::optional<QPointF> &)>;
    Pad(FxModel *m, QSize size, Paint paint, QWidget *parent) : QWidget(parent), m_paint(std::move(paint)) {
        setFixedSize(size);
        setMouseTracking(true);
        connect(m, &FxModel::edited, this, [this] { update(); });
    }
    std::function<void(const QPointF &)> click;
    std::function<QString(const QPointF &)> tip;

protected:
    void paintEvent(QPaintEvent *) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        m_paint(p, QRectF(rect()), Colors::of(palette()), m_hover);
    }
    void mouseMoveEvent(QMouseEvent *e) override {
        m_hover = e->position();
        update();
    }
    void leaveEvent(QEvent *) override {
        m_hover.reset();
        update();
    }
    void mousePressEvent(QMouseEvent *e) override {
        if (e->button() == Qt::LeftButton && click)
            click(e->position());
    }
    void mouseDoubleClickEvent(QMouseEvent *e) override { mousePressEvent(e); }
    bool event(QEvent *e) override {
        if (e->type() == QEvent::ToolTip && tip) {
            auto *h = static_cast<QHelpEvent *>(e);
            const QString t = tip(h->pos());
            if (t.isEmpty())
                QToolTip::hideText();
            else
                QToolTip::showText(h->globalPos(), t, this);
            return true;
        }
        return QWidget::event(e);
    }

private:
    Paint m_paint;
    std::optional<QPointF> m_hover;
};

// A row of cells `width` wide, split by `weights`, each widget centred
// in its cell (layout.rs row).
QWidget *row(const QList<QWidget *> &widgets, const QList<double> &weights, int width, QWidget *parent) {
    auto *r = new QWidget(parent);
    auto *h = new QHBoxLayout(r);
    h->setContentsMargins(0, 0, 0, 0);
    h->setSpacing(0);
    double total = 0;
    for (double w : weights)
        total += w;
    for (int i = 0; i < widgets.size(); ++i) {
        auto *cell = new QWidget(r);
        cell->setMinimumWidth(static_cast<int>(width * weights.value(i, 1) / std::max(total, 1e-3)));
        auto *ch = new QHBoxLayout(cell);
        ch->setContentsMargins(0, 0, 0, 0);
        if (QWidget *w = widgets[i]) {
            w->setParent(cell);
            ch->addWidget(w, 0, Qt::AlignCenter);
        }
        h->addWidget(cell, static_cast<int>(weights.value(i, 1) * 100));
    }
    return r;
}

// A widget alone, centred across `width`.
QWidget *centred(QWidget *w, int width, QWidget *parent) { return row({w}, {1}, width, parent); }

// ---- Vox Strip

// A Vox Strip module: its name and its power, style and trim controls.
struct Module {
    const char *name, *power, *style, *trim;
};

// The modules in signal order.
const Module kModules[3] = {
    {"Dynamics", "dyn_on", "dyn_style", "dyn_trim"},
    {"Tone", "tone_on", "tone_style", "tone_trim"},
    {"Effects", "fx_on", "fx_style", "fx_trim"},
};

// Each style's line icon, as path data on a 30 by 28 box.
QString styleIcon(int module, const QString &style) {
    static const QList<std::tuple<int, const char *, const char *>> icons{
        {0, "Smooth + Fast", "M4 20c6 0 6-12 11-12M15 8l3 6 3-10 3 16"},
        {0, "Clean", "M4 20L15 9h11"},
        {0, "Warm", "M15 4c-4 6-7 9-7 13a7 7 0 0 0 14 0c0-4-3-7-7-13z"},
        {1, "Clean", "M3 16c6 0 6-6 12-6s6 6 12 6"},
        {1, "Vintage", "M15 5a9 9 0 1 0 0.01 0M15 9v5l3 2"},
        {1, "Modern", "M3 18l6-8 6 6 6-10 6 4"},
        {2, "Chorus", "M3 14c3-6 5-6 8 0s5 6 8 0 5-6 8 0"},
        {2, "Doubler", "M6 8h8v12H6zM16 8h8v12h-8z"},
        {2, "Saturate", "M3 20c4 0 5-12 12-12s8 12 12 12"},
        {2, "Radio", "M5 11h20v11H5zM8 7l9 4M19 16a2.5 2.5 0 1 0 0.01 0"},
        {2, "Widen", "M15 6v16M4 14h7M8 11l-4 3 4 3M26 14h-7M22 11l4 3-4 3"},
    };
    for (const auto &[m, s, d] : icons)
        if (m == module && style == QLatin1String(s))
            return QString::fromLatin1(d);
    return {};
}

// The strip's mark: a voice's wave.
const char *const kMark = "M2 12h4l3-8 4 16 4-12 3 6 2-2h4";
// The Low Cut switch's curve.
const char *const kLowCut = "M2 11c4 0 5-8 9-8h11";

// A module's width, and the whole strip's (three modules side by side).
constexpr int kModW = 228;
constexpr int kVoxW = 3 * kModW + 2 * kGapS;
// The inside of a module.
constexpr int kModIn = kModW - 2 * kPad;
// The height of a module's main controls (the same in all three, so the
// modules line up).
constexpr int kBodyH = 226;
// The Input and Output dials' columns.
constexpr int kIoSide = 84;
// About how far a voice's "s" band sits under its overall peak, for the
// de-essing estimate.
constexpr double kSibilanceDb = 15.0;

// The rack's input level in dB while playing.
std::optional<double> inputDb(const FxModel *m) {
    if (!m->playing || !m->hasLevels())
        return std::nullopt;
    return FxModel::db(m->levelIn());
}

double outputDb(const FxModel *m) {
    if (!m->playing || !m->hasLevels())
        return -90.0;
    return FxModel::db(m->levelOut());
}

// The Dynamics module's reduction and de-essing targets (dB) while
// playing, estimated from the rack's input level and the style's own
// curve and timing (the same settings af2_fx's Vox Strip uses), with the
// reduction's attack and release (ms). The effect reports its real
// reduction only to a meter the app does not read yet.
struct VoxEstimate {
    double gr = 0, ds = 0, att = 10, rel = 350;
};
VoxEstimate voxTargets(const FxModel *m) {
    std::optional<double> input = inputDb(m);
    if (input)
        *input += m->get("input");
    const bool on = m->on("dyn_on");
    const double c = m->get("comp") / 100;
    double thr, ratio, knee;
    VoxEstimate e;
    switch (static_cast<int>(std::lround(m->get("dyn_style")))) {
    case 0:
        thr = -8 - 30 * c, ratio = 3, knee = 12, e.att = 10, e.rel = 350;
        break;
    case 1:
        thr = -6 - 30 * c, ratio = 4, knee = 6, e.att = 4, e.rel = 120;
        break;
    default:
        thr = -8 - 28 * c, ratio = 2.5, knee = 14, e.att = 15, e.rel = 600;
        break;
    }
    if (input && on)
        e.gr = compGr(*input, thr, ratio, knee);
    const double d = m->get("deess") / 100;
    if (input && on && d > 0)
        e.ds = std::max(0.0, (*input - kSibilanceDb) - (-14 - 30 * d)) * (0.55 + 0.4 * d);
    return e;
}

// The strip's heading: its mark and name, and the Low Cut switch at the
// right (it runs before every module).
QWidget *brand(FxModel *m, QWidget *parent) {
    auto button = [](const QFont &f) {
        const double bw = 20 + 4 + capsWidth(f, "Low Cut", 10, 0.5) + 16;
        return QRectF(kVoxW - bw, 14 - 11, bw, 22);
    };
    auto *pad = new Pad(
        m, QSize(kVoxW, 32),
        [m, button](QPainter &p, const QRectF &, const Colors &c, const std::optional<QPointF> &hover) {
            const QRectF row(0, 0, kVoxW, 28);
            const QRectF mark(row.left() + 2, row.center().y() - 11, 36, 22);
            fitIcon(p, kMark, QSizeF(40, 24), mark, QPen(c.accent, 2.2));
            const double wx = mark.right() + 8;
            caps(p, wx, row.center().y(), "Vox Strip", 14, 3, c.text);
            const double ww = capsWidth(p.font(), "Vox Strip", 14, 3);
            caps(p, wx + ww + 10, row.center().y() + 1, QObject::tr("vocal chain"), 9, 0.8, c.dim);
            // Low Cut.
            const bool lit = m->on("low_cut");
            const QRectF br = button(p.font());
            const bool hot = hover && br.contains(*hover);
            p.setPen(Qt::NoPen);
            p.setBrush(mix(c.raised, c.text, hot ? 0.10 : 0.04));
            p.drawRoundedRect(br, 4, 4);
            p.setBrush(Qt::NoBrush);
            p.setPen(QPen(lit ? c.accent : alpha(c.border, 220), 1));
            p.drawRoundedRect(br.adjusted(0.5, 0.5, -0.5, -0.5), 4, 4);
            const QColor ink = lit ? c.text : c.dim;
            fitIcon(p, kLowCut, QSizeF(24, 12), QRectF(br.left() + 8, br.center().y() - 5, 20, 10),
                 QPen(lit ? c.accent : ink, 1.6));
            caps(p, br.left() + 32, br.center().y(), QObject::tr("Low Cut"), 10, 0.5, ink);
            // The line under the heading.
            p.setPen(QPen(alpha(c.text, 16), 1));
            p.drawLine(QPointF(row.left(), row.bottom() + 3.5), QPointF(row.right(), row.bottom() + 3.5));
        },
        parent);
    pad->setObjectName("Switch:low_cut");
    pad->click = [m, pad, button](const QPointF &at) {
        if (button(pad->font()).contains(at))
            m->set("low_cut", m->on("low_cut") ? 0 : 1);
    };
    pad->tip = [pad, button](const QPointF &at) {
        return button(pad->font()).contains(at) ? QObject::tr("Low Cut: removes rumble below 80 Hz before everything else")
                                                : QString();
    };
    return pad;
}

// A module's heading: the power light, its number and its name.
QWidget *header(FxModel *m, int mi, QWidget *parent) {
    const Module &md = kModules[mi];
    const QRectF led(0, 1, 16, 16);
    auto *pad = new Pad(
        m, QSize(kModIn, 18),
        [m, mi, led](QPainter &p, const QRectF &row, const Colors &c, const std::optional<QPointF> &hover) {
            const Module &md = kModules[mi];
            const bool live = m->on(md.power);
            const bool hot = hover && led.contains(*hover);
            p.setBrush(c.well);
            p.setPen(QPen(hot ? c.accent : alpha(c.border, 230), 1));
            p.drawEllipse(led.center(), 8, 8);
            p.setPen(Qt::NoPen);
            if (live) {
                if (c.dark) {
                    p.setBrush(alpha(c.accent, 60));
                    p.drawEllipse(led.center(), 6.5, 6.5);
                }
                p.setBrush(c.accent);
            } else {
                p.setBrush(mix(c.well, c.text, 0.15));
            }
            p.drawEllipse(led.center(), 4, 4);
            // The number in its box.
            const QRectF nb(led.right() + 6, row.center().y() - 7.5, 15, 15);
            p.setBrush(Qt::NoBrush);
            p.setPen(QPen(alpha(c.dim, 120), 1));
            p.drawRoundedRect(nb.adjusted(0.5, 0.5, -0.5, -0.5), 3, 3);
            p.setFont(px(p.font(), 9));
            p.setPen(c.dim);
            p.drawText(nb, Qt::AlignCenter, QString::number(mi + 1));
            caps(p, nb.right() + 6, row.center().y(), QObject::tr(md.name), 10, 1.4, c.text);
        },
        parent);
    pad->setObjectName(QStringLiteral("Switch:") + md.power);
    pad->click = [m, mi, led](const QPointF &at) {
        if (led.adjusted(-2, -1, 2, 1).contains(at))
            m->set(kModules[mi].power, m->on(kModules[mi].power) ? 0 : 1);
    };
    pad->tip = [m, mi, led](const QPointF &at) {
        if (!led.adjusted(-2, -1, 2, 1).contains(at))
            return QString();
        const Module &md = kModules[mi];
        return m->on(md.power) ? QObject::tr("%1: on (click to bypass)").arg(QObject::tr(md.name))
                               : QObject::tr("%1: bypassed (click to turn on)").arg(QObject::tr(md.name));
    };
    return pad;
}

// The style stepper: back and on through the module's styles, the
// style's icon, name and place among them in a lit window.
QWidget *stepper(FxModel *m, int mi, QWidget *parent) {
    const Module &md = kModules[mi];
    const FxCtl *ctl = m->ctl(md.style);
    if (!ctl)
        return nullptr;
    constexpr double bw = 18;
    auto current = [m, mi] {
        const FxCtl *ctl = m->ctl(kModules[mi].style);
        const int n = std::max<int>(1, ctl->choices.size());
        return std::clamp(static_cast<int>(std::lround(m->get(kModules[mi].style) - ctl->min)), 0, n - 1);
    };
    auto *pad = new Pad(
        m, QSize(kModIn, 54),
        [m, mi, current](QPainter &p, const QRectF &row, const Colors &c, const std::optional<QPointF> &hover) {
            const FxCtl *ctl = m->ctl(kModules[mi].style);
            const int n = std::max<int>(1, ctl->choices.size());
            const int cur = current();
            const QString style = ctl->choices.value(cur);
            constexpr double rad = 4;
            for (int d : {-1, 1}) {
                const QRectF r = d < 0 ? QRectF(row.left(), row.top(), bw, row.height())
                                       : QRectF(row.right() - bw, row.top(), bw, row.height());
                p.setBrush(mix(c.well, c.raised, 0.3));
                p.setPen(QPen(alpha(c.border, 200), 1));
                p.drawRoundedRect(r.adjusted(0.5, 0.5, -0.5, -0.5), rad, rad);
                const QColor col = hover && r.contains(*hover) ? c.accent : c.dim;
                const double cx = r.center().x(), cy = r.center().y(), s = -d * 3.0;
                p.setPen(QPen(col, 1.6, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
                p.setBrush(Qt::NoBrush);
                const QPointF pts[3] = {{cx + s, cy - 6}, {cx - s, cy}, {cx + s, cy + 6}};
                p.drawPolyline(pts, 3);
            }
            // The window.
            const QRectF win(row.left() + bw + 3, row.top(), row.width() - 2 * (bw + 3), row.height());
            p.setPen(Qt::NoPen);
            p.setBrush(c.well);
            p.drawRoundedRect(win, rad, rad);
            p.setPen(QPen(QColor(0, 0, 0, 110), 1));
            p.drawLine(QPointF(win.left() + rad, win.top() + 1.5), QPointF(win.right() - rad, win.top() + 1.5));
            p.setBrush(Qt::NoBrush);
            p.setPen(QPen(alpha(c.border, 160), 1));
            p.drawRoundedRect(win.adjusted(0.5, 0.5, -0.5, -0.5), rad, rad);
            const QRectF iconR(win.center().x() - 15, win.top() + 17 - 13, 30, 26);
            const QString d = styleIcon(mi, style);
            if (c.dark)
                fitIcon(p, d, QSizeF(30, 28), iconR, QPen(alpha(c.accent, 45), 4));
            fitIcon(p, d, QSizeF(30, 28), iconR, QPen(c.accent, 1.6));
            p.setFont(px(p.font(), 11));
            p.setPen(c.text);
            p.drawText(QRectF(win.left(), win.top() + 31, win.width(), 14), Qt::AlignCenter, style);
            const double dotsW = n * 4.0 + (n - 1) * 3.0;
            p.setPen(Qt::NoPen);
            for (int k = 0; k < n; ++k) {
                const double x = win.center().x() - dotsW / 2 + 2 + k * 7;
                p.setBrush(k == cur ? c.accent : mix(c.well, c.text, 0.22));
                p.drawEllipse(QPointF(x, win.bottom() - 6), 2, 2);
            }
        },
        parent);
    pad->setObjectName(QStringLiteral("Stepper:") + md.style);
    pad->click = [m, mi, current](const QPointF &at) {
        int step = 0;
        if (at.x() < bw)
            step = -1;
        else if (at.x() >= kModIn - bw)
            step = 1;
        if (!step)
            return;
        const FxCtl *ctl = m->ctl(kModules[mi].style);
        const int n = std::max<int>(1, ctl->choices.size());
        const int next = ((current() + step) % n + n) % n;
        m->set(kModules[mi].style, ctl->min + next);
    };
    pad->tip = [mi](const QPointF &at) {
        const QString name = QObject::tr(kModules[mi].name);
        if (at.x() < bw)
            return QObject::tr("Previous %1 style").arg(name);
        if (at.x() >= kModIn - bw)
            return QObject::tr("Next %1 style").arg(name);
        return QString();
    };
    return pad;
}

// A reduction bar: 0 to 24 dB, hanging from the top. `target` gives the
// estimate it eases to (attack and release in ms).
QWidget *reductionBar(FxModel *m, const QString &label, bool mid, std::function<VoxEstimate()> target,
                      bool ds, QWidget *parent) {
    auto ease = std::make_shared<Easer>();
    auto shown = std::make_shared<double>(0);
    auto value = [ease, target, ds] {
        const VoxEstimate e = target();
        return ds ? ease->step(e.ds, 0.002, 0.060) : ease->step(e.gr, e.att / 1000, e.rel / 1000);
    };
    auto *cv = new Canvas(
        m, QSize(12, 190),
        [value, shown, label, mid](QPainter &p, const QRectF &r, const Colors &c) {
            const double db = value();
            *shown = db;
            p.setPen(Qt::NoPen);
            p.setBrush(c.well);
            p.drawRoundedRect(r, 3, 3);
            const double f = std::clamp(db / 24, 0.0, 1.0);
            if (f > 0) {
                const QColor col = mid ? c.meterMid : c.accent;
                const QRectF lit = QRectF(r.left(), r.top(), r.width(), r.height() * f).adjusted(1, 1, -1, -1);
                QLinearGradient g(0, lit.top(), 0, lit.bottom());
                g.setColorAt(0, col);
                g.setColorAt(1, mix(col, Qt::black, 0.5));
                p.fillRect(lit, g);
            }
            p.setBrush(Qt::NoBrush);
            p.setPen(QPen(alpha(c.border, 200), 1));
            p.drawRoundedRect(r.adjusted(0.5, 0.5, -0.5, -0.5), 3, 3);
            p.setFont(px(p.font(), 8));
            p.setPen(c.dim);
            p.drawText(QRectF(r.left() - 4, r.bottom() - 14, r.width() + 8, 12), Qt::AlignHCenter | Qt::AlignBottom,
                       label);
        },
        parent);
    cv->setObjectName(QStringLiteral("Bar:") + label);
    cv->moving = [ease, target, ds] {
        const VoxEstimate e = target();
        return !ease->settled(ds ? e.ds : e.gr);
    };
    cv->tip = [shown, ds](const QPointF &) {
        return ds ? QObject::tr("De-essing: %1 dB (estimated from the input level)").arg(*shown, 0, 'f', 1)
                  : QObject::tr("Gain reduction: %1 dB (estimated from the input level)").arg(*shown, 0, 'f', 1);
    };
    return cv;
}

// One cookbook filter section's gain (dB) at `f` Hz (af2_fx's biquad
// Coeffs and response).
enum class Shape { LowShelf, Peak, HighShelf, HighPass };
double sectionDb(Shape shape, double rate, double freq, double q, double gainDb, double f) {
    const double fr = std::clamp(freq, 1e-3, rate * 0.475);
    q = q > 1e-6 ? q : 1e-6;
    const double w0 = 2 * M_PI * fr / rate, sw = std::sin(w0), cw = std::cos(w0);
    const double al = sw / (2 * q), a = std::pow(10.0, gainDb / 40);
    double b0, b1, b2, a0, a1, a2;
    switch (shape) {
    case Shape::HighPass:
        b0 = (1 + cw) / 2, b1 = -(1 + cw), b2 = (1 + cw) / 2, a0 = 1 + al, a1 = -2 * cw, a2 = 1 - al;
        break;
    case Shape::Peak:
        b0 = 1 + al * a, b1 = -2 * cw, b2 = 1 - al * a, a0 = 1 + al / a, a1 = -2 * cw, a2 = 1 - al / a;
        break;
    case Shape::LowShelf: {
        const double s = 2 * std::sqrt(a) * al;
        b0 = a * ((a + 1) - (a - 1) * cw + s), b1 = 2 * a * ((a - 1) - (a + 1) * cw);
        b2 = a * ((a + 1) - (a - 1) * cw - s), a0 = (a + 1) + (a - 1) * cw + s;
        a1 = -2 * ((a - 1) + (a + 1) * cw), a2 = (a + 1) + (a - 1) * cw - s;
        break;
    }
    case Shape::HighShelf:
    default: {
        const double s = 2 * std::sqrt(a) * al;
        b0 = a * ((a + 1) + (a - 1) * cw + s), b1 = -2 * a * ((a - 1) + (a + 1) * cw);
        b2 = a * ((a + 1) + (a - 1) * cw - s), a0 = (a + 1) - (a - 1) * cw + s;
        a1 = 2 * ((a - 1) - (a + 1) * cw), a2 = (a + 1) - (a - 1) * cw - s;
        break;
    }
    }
    b0 /= a0, b1 /= a0, b2 /= a0, a1 /= a0, a2 /= a0;
    const double w = 2 * M_PI * f / rate;
    const double nr = b0 + b1 * std::cos(w) + b2 * std::cos(2 * w), ni = -(b1 * std::sin(w) + b2 * std::sin(2 * w));
    const double dr = 1 + a1 * std::cos(w) + a2 * std::cos(2 * w), di = -(a1 * std::sin(w) + a2 * std::sin(2 * w));
    const double mag2 = (nr * nr + ni * ni) / std::max(dr * dr + di * di, 1e-30);
    return 10 * std::log10(std::max(mag2, 1e-30));
}

// The Tone module's curve: Low, Mid, High and Air as set, and the Low
// Cut (af2_fx's vocal tone_curve), `points` from 20 Hz to 20 kHz.
QList<QPointF> toneCurve(const FxModel *m, int points) {
    const double rate = 48000;
    double lf = 120, lq = 0.7, mf = 1200, mq = 0.8, hf = 5000, hq = 0.7;
    switch (static_cast<int>(std::lround(m->get("tone_style")))) {
    case 1:
        lf = 100, lq = 0.5, mf = 1600, mq = 0.6, hf = 8000, hq = 0.5;
        break;
    case 2:
        lf = 80, lq = 0.8, mf = 2500, mq = 1.0, hf = 6000, hq = 0.8;
        break;
    default:
        break;
    }
    const double air = m->get("air") / 100;
    const bool cut = m->get("low_cut") >= 0.5;
    QList<QPointF> out;
    const int n = std::max(points, 2);
    for (int i = 0; i < n; ++i) {
        const double f = 20 * std::pow(1000.0, double(i) / (n - 1));
        double db = sectionDb(Shape::LowShelf, rate, lf, lq, m->get("low"), f) +
                    sectionDb(Shape::Peak, rate, mf, mq, m->get("mid"), f) +
                    sectionDb(Shape::HighShelf, rate, hf, hq, m->get("high"), f) +
                    sectionDb(Shape::HighShelf, rate, 10000, 0.4, air * 4, f) +
                    sectionDb(Shape::HighShelf, rate, 16000, 0.5, air * 3, f);
        if (cut)
            db += sectionDb(Shape::HighPass, rate, 80, 0.707, 0, f);
        out << QPointF(f, db);
    }
    return out;
}

// The Tone module's curve (Low, Mid, High and Air as set, from 20 Hz to
// 20 kHz, -15 to +15 dB), worked out as the effect's own filters do.
QWidget *toneGraph(FxModel *m, QWidget *parent) {
    auto *cv = new Canvas(
        m, QSize(kModIn, 64),
        [m](QPainter &p, const QRectF &area, const Colors &c) {
            const QRectF r = area.adjusted(0.5, 0.5, -0.5, -0.5);
            p.setPen(Qt::NoPen);
            p.setBrush(c.well);
            p.drawRoundedRect(r, 4, 4);
            auto x = [&](double f) { return r.left() + r.width() * std::log10(f / 20) / 3; };
            auto y = [&](double db) { return r.center().y() - std::clamp(db, -15.0, 15.0) / 15 * (r.height() / 2 - 4); };
            p.setPen(QPen(alpha(c.text, 18), 1));
            p.drawLine(QPointF(r.left(), r.center().y()), QPointF(r.right(), r.center().y()));
            for (double f : {100.0, 1000.0, 10000.0})
                p.drawLine(QPointF(x(f), r.top()), QPointF(x(f), r.bottom()));
            const QList<QPointF> curve = toneCurve(m, 96);
            QPainterPath line;
            for (int i = 0; i < curve.size(); ++i) {
                const QPointF q(x(curve[i].x()), y(curve[i].y()));
                i ? line.lineTo(q) : line.moveTo(q);
            }
            p.setBrush(Qt::NoBrush);
            if (c.dark) {
                p.setPen(QPen(alpha(c.accent, 40), 5, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
                p.drawPath(line);
            }
            p.setPen(QPen(c.accent, 2, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
            p.drawPath(line);
            p.setPen(QPen(alpha(c.border, 160), 1));
            p.drawRoundedRect(r, 4, 4);
        },
        parent);
    cv->setObjectName("ToneCurve");
    cv->setToolTip(QObject::tr("The Tone curve: Low, Mid, High and Air as set (Air's lift on loud parts not shown)"));
    return cv;
}

// One of the Tone module's upright faders, its name and a value box
// (double-click it to type a value).
QWidget *toneSlider(FxModel *m, const QString &key, bool air, QWidget *parent) {
    const int k = m->k(key);
    if (k < 0)
        return nullptr;
    const FxCtl ctl = m->ctls()[k];
    constexpr int w = 50;
    auto *col = new QWidget(parent);
    col->setFixedWidth(w);
    auto *v = new QVBoxLayout(col);
    v->setContentsMargins(0, 0, 0, 0);
    v->setSpacing(2);
    auto *f = VFader::bound(m, key, QSize(22, 104), {}, col);
    auto tip = [f, m, k, ctl] {
        f->setToolTip(QObject::tr("%1: %2. Double-click for the default.").arg(ctl.name, fmtUnit(m->values()[k], ctl.unit)));
    };
    tip();
    QObject::connect(m, &FxModel::edited, f, [tip, k](int which, bool) {
        if (which == k || which < 0)
            tip();
    });
    v->addWidget(f, 0, Qt::AlignHCenter);
    const QString name = ctl.name;
    auto *label = new Pad(
        m, QSize(w, 12),
        [name, air](QPainter &p, const QRectF &r, const Colors &c, const std::optional<QPointF> &) {
            const double tw = capsWidth(p.font(), name, 9, 0.6);
            caps(p, r.center().x() - tw / 2, r.center().y(), name, 9, 0.6, air ? c.accent : c.text);
        },
        col);
    v->addWidget(label);
    const QString unit = ctl.unit;
    auto *box = new ValueBox(ctl.min, ctl.max, false, [unit](double x) { return fmtUnit(x, unit); }, col);
    box->setObjectName(QStringLiteral("Box:") + key);
    box->setBoxWidth(w);
    box->setValue(m->values()[k]);
    QObject::connect(box, &ValueBox::edited, m, [m, k](double x, bool final) { m->setAt(k, x, final); });
    QObject::connect(m, &FxModel::edited, box, [m, k, box](int which, bool) {
        if (which == k || which < 0)
            box->setValue(m->values()[k]);
    });
    v->addWidget(box);
    return col;
}

// A module's main controls, in a block of one height.
QWidget *body(FxModel *m, int mi, QWidget *parent) {
    auto *b = new QWidget(parent);
    b->setFixedSize(kModIn, kBodyH);
    auto *v = new QVBoxLayout(b);
    v->setContentsMargins(0, 0, 0, 0);
    v->setSpacing(6);
    if (mi == 0) {
        auto target = [m] { return voxTargets(m); };
        auto *inner = new QWidget(b);
        auto *h = new QHBoxLayout(inner);
        h->setContentsMargins(0, 0, 0, 0);
        h->setSpacing(5);
        h->addWidget(reductionBar(m, "GR", false, target, false, inner), 0, Qt::AlignTop);
        h->addWidget(reductionBar(m, "DS", true, target, true, inner), 0, Qt::AlignTop);
        h->addSpacing(3);
        auto *dials = new QVBoxLayout;
        dials->setSpacing(2);
        dials->addWidget(Dial::bound(m, "comp", 74, {}, {}, {}, inner));
        dials->addWidget(Dial::bound(m, "deess", 74, {}, {}, {}, inner));
        h->addLayout(dials);
        v->addWidget(centred(inner, kModIn, b));
    } else if (mi == 1) {
        v->addWidget(toneGraph(m, b));
        QList<QWidget *> sliders;
        const char *keys[4] = {"low", "mid", "high", "air"};
        for (int k = 0; k < 4; ++k)
            sliders << toneSlider(m, keys[k], k == 3, b);
        v->addWidget(row(sliders, {1, 1, 1, 1}, kModIn, b));
    } else {
        v->addSpacing((kBodyH - 112 - 36) / 2);
        v->addWidget(centred(Dial::bound(m, "fx", 112, {}, {}, {}, b), kModIn, b));
    }
    v->addStretch(1);
    return b;
}

// A module's frame: a soft blend with a thin border.
class ModuleFrame : public QWidget {
public:
    using QWidget::QWidget;

protected:
    void paintEvent(QPaintEvent *) override {
        QPainter p(this);
        const Colors c = Colors::of(palette());
        const QRectF r = QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5);
        vgrad(p, r, 6, mix(c.raised, c.text, 0.03), mix(c.raised, c.background, 0.55));
        p.setRenderHint(QPainter::Antialiasing);
        p.setPen(QPen(alpha(c.border, 170), 1));
        p.setBrush(Qt::NoBrush);
        p.drawRoundedRect(r, 6, 6);
    }
};

// One module: its power light, number and name; the style stepper; its
// main controls; its trim.
QWidget *module(FxModel *m, int mi, QWidget *parent) {
    const Module &md = kModules[mi];
    auto *frame = new ModuleFrame(parent);
    frame->setFixedWidth(kModW);
    auto *v = new QVBoxLayout(frame);
    v->setContentsMargins(kPad, kPad, kPad, kPad);
    v->setSpacing(6);
    v->addWidget(header(m, mi, frame));
    // The style and main controls, faded while the module is bypassed.
    auto *live = new QWidget(frame);
    auto *lv = new QVBoxLayout(live);
    lv->setContentsMargins(0, 0, 0, 0);
    lv->setSpacing(6);
    if (QWidget *s = stepper(m, mi, live))
        lv->addWidget(s);
    lv->addWidget(body(m, mi, live));
    auto *fade = new QGraphicsOpacityEffect(live);
    live->setGraphicsEffect(fade);
    const QString power = md.power;
    auto show = [m, fade, power] {
        const bool on = m->on(power);
        fade->setOpacity(on ? 1.0 : 0.45);
        fade->setEnabled(!on);
    };
    show();
    QObject::connect(m, &FxModel::edited, fade, show);
    v->addWidget(live);
    v->addWidget(centred(Dial::bound(m, md.trim, 40, QObject::tr("Trim"), {}, {}, frame), kModIn, frame));
    return frame;
}

// The output level as a row of 30 lamps (-60 to 0 dBFS, the last three
// hot).
QWidget *ladder(FxModel *m, int w, QWidget *parent) {
    auto *cv = new Canvas(
        m, QSize(w, 10),
        [m](QPainter &p, const QRectF &r, const Colors &c) {
            const double db = outputDb(m);
            constexpr int n = 30;
            constexpr double gap = 2;
            const double seg = (r.width() - gap * (n - 1)) / n;
            const double lit = std::clamp((db + 60) / 60, 0.0, 1.0) * n;
            p.setPen(Qt::NoPen);
            for (int k = 0; k < n; ++k) {
                const QRectF cell(r.left() + k * (seg + gap), r.top(), seg, r.height());
                p.setBrush(k < static_cast<int>(lit) ? (k >= 27 ? c.meterHigh : c.accent) : mix(c.raised, c.background, 0.2));
                p.drawRoundedRect(cell, 1, 1);
            }
        },
        parent);
    cv->setObjectName("OutputLadder");
    cv->tip = [m](const QPointF &) {
        const double db = outputDb(m);
        return db <= -89 ? QObject::tr("Output level (the rack's output)")
                         : QObject::tr("Output level: %1 dBFS (the rack's output)").arg(db, 0, 'f', 1);
    };
    return cv;
}

// The Input and Output dials' strip: a dark band behind them.
class IoFrame : public QWidget {
public:
    using QWidget::QWidget;

protected:
    void paintEvent(QPaintEvent *) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        const Colors c = Colors::of(palette());
        p.setPen(Qt::NoPen);
        p.setBrush(mix(c.well, c.background, 0.4));
        p.drawRoundedRect(QRectF(rect()), 6, 6);
    }
};

// The Input and Output dials either side of the output level.
QWidget *ioRow(FxModel *m, QWidget *parent) {
    auto *frame = new IoFrame(parent);
    auto *v = new QVBoxLayout(frame);
    v->setContentsMargins(kPad, 6, kPad, 6);
    const int w = kVoxW - 2 * kPad;
    const int lw = w - 2 * kIoSide - 2 * kGapS;
    v->addWidget(row({Dial::bound(m, "input", 44, {}, {}, {}, frame), ladder(m, lw, frame),
                      Dial::bound(m, "output", 44, {}, {}, {}, frame)},
                     {double(kIoSide), double(lw + 2 * kGapS), double(kIoSide)}, w, frame));
    return frame;
}

} // namespace

QWidget *vox(FxModel *m, QWidget *parent) {
    for (const char *k : {"dyn_on", "dyn_style", "tone_on", "tone_style", "fx_on", "fx_style", "input", "output"})
        if (!m->has(k))
            return nullptr;
    auto *face = new Faceplate(QString(), QString(), parent);
    QVBoxLayout *v = face->body();
    v->setSpacing(0);
    v->addWidget(brand(m, face));
    v->addSpacing(kGapS);
    auto *cols = new QWidget(face);
    auto *h = new QHBoxLayout(cols);
    h->setContentsMargins(0, 0, 0, 0);
    h->setSpacing(kGapS);
    for (int mi = 0; mi < 3; ++mi)
        h->addWidget(module(m, mi, cols), 0, Qt::AlignTop);
    v->addWidget(cols);
    v->addSpacing(kGapS);
    v->addWidget(ioRow(m, face));
    return face;
}

} // namespace Fx::Panels
