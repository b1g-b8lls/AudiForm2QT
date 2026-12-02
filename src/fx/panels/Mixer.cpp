// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.
// Ported from AudiForm 2's app/src/fx_windows (mixer.rs),
// © The Audiform2 contributors, GPL-3.0-or-later. Upstream ported it from
// Audiform (Audiform/src/panels/voice-chain/MixerPanel.svelte), written
// by its author (AudiFormer) for Audiform and relicensed there by them.
//
// The Channel Mixer's window: a small tab for each output side (L, R); on
// each, under an "Input Channel / Invert" header, one row per input
// channel: a long slider over a 0, 50, 100 scale for how much of it goes
// in, its value in a box to type into, and a box to tick to flip that
// part's polarity (Invert). Drag or click a slider (Ctrl or Shift for
// fine moves); double-click it for its default.
#include "fx/panels/Panels.h"

#include <QHelpEvent>
#include <QMouseEvent>
#include <QPainter>
#include <QToolTip>

#include <algorithm>
#include <array>
#include <cmath>

#include "fx/FxModel.h"
#include "fx/FxParts.h"
#include "fx/FxWidgets.h"

namespace Fx::Panels {

namespace {

// The output sides: key letter, tab name, and the side's name.
struct Side {
    const char *key, *name, *longName;
};
constexpr std::array<Side, 2> kSides{{{"l", "L", "left"}, {"r", "R", "right"}}};
// The numbers along each slider's scale.
constexpr double kMarks[3] = {0.0, 50.0, 100.0};

// The face's width inside the frame, and the frame's margins.
constexpr int kFaceW = std::max(380, kMinW);
constexpr int kMarginX = 14, kMarginTop = kGapS, kMarginBottom = kGap;
// The name column, the value box and the Invert column.
constexpr int kNameW = 14, kValueW = 64, kInvertW = 44, kRowH = 40;
// The tabs' and the header's heights.
constexpr int kTabH = 21, kHeadH = 16;

// The amount key for output `out` from input `inp` ("lr": left from right).
QString amountKey(int out, int inp) { return QLatin1String(kSides[out].key) + QLatin1String(kSides[inp].key); }
QString invertKey(int out, int inp) { return amountKey(out, inp) + QStringLiteral("_inv"); }

// Where an amount sits along its slider (0..1), and back (whole steps).
double posOf(double v, double lo, double hi) { return std::clamp((v - lo) / std::max(hi - lo, 1e-9), 0.0, 1.0); }
double valOf(double t, double lo, double hi) { return std::round(lo + std::clamp(t, 0.0, 1.0) * (hi - lo)); }

QString capital(const QString &s) { return s.isEmpty() ? s : s.left(1).toUpper() + s.mid(1); }

QFont px(const QFont &base, double size) {
    QFont f = base;
    f.setPixelSize(std::max(7, static_cast<int>(std::lround(size))));
    return f;
}

class MixerPanel : public QWidget {
public:
    explicit MixerPanel(FxModel *m, QWidget *parent) : QWidget(parent), m_model(m) {
        setFixedSize(kFaceW + 2 * kMarginX, kMarginTop + kTabH + 4 + kHeadH + 2 * kRowH + kMarginBottom);
        setMouseTracking(true);
        connect(m, &FxModel::edited, this, [this] { update(); });
        for (int inp = 0; inp < 2; ++inp) {
            auto *box = new ValueBox(0, 100, false, [](double v) { return fmtUnit(v, QStringLiteral("%")); }, this);
            box->setBoxWidth(kValueW);
            const QRectF r = sliderRect(inp);
            box->move(static_cast<int>(r.right() - kValueW), static_cast<int>(centreY(inp) - 9));
            connect(box, &ValueBox::edited, m, [this, inp](double v, bool final) {
                m_model->setAt(m_model->k(amountKey(m_side, inp)), v, final);
            });
            connect(m, &FxModel::edited, box, [this] { syncBoxes(); });
            m_boxes[inp] = box;
        }
        syncBoxes();
    }

protected:
    // A row's area, its slider part (without the Invert column), its
    // centre line, its track and its tick box.
    QRectF rowRect(int inp) const {
        return {double(kMarginX), double(kMarginTop + kTabH + 4 + kHeadH + inp * kRowH), double(kFaceW), double(kRowH)};
    }
    QRectF sliderRect(int inp) const { return rowRect(inp).adjusted(0, 0, -kInvertW, 0); }
    double centreY(int inp) const { return rowRect(inp).center().y() + 3; }
    QRectF track(int inp) const {
        const QRectF r = sliderRect(inp);
        const double cy = centreY(inp);
        return QRectF(QPointF(r.left() + kNameW + 10 + 7, cy - 2), QPointF(r.right() - kValueW - 10 - 7, cy + 2));
    }
    QRectF hitRect(int inp) const {
        const QRectF t = track(inp), r = rowRect(inp);
        return QRectF(QPointF(t.left() - 8, r.top() + 6), QPointF(t.right() + 8, r.bottom()));
    }
    QRectF checkRect(int inp) const {
        const QRectF r = rowRect(inp);
        return {r.right() - kInvertW / 2.0 - 7.5, r.center().y() + 3 - 7.5, 15, 15};
    }
    // The output tabs' rectangles.
    QRectF tabRect(int side) const {
        const QFontMetricsF fm(px(font(), 13));
        double x = kMarginX;
        for (int k = 0; k < side; ++k)
            x += fm.horizontalAdvance(QLatin1String(kSides[k].name)) + 4 + 14;
        return {x, double(kMarginTop), fm.horizontalAdvance(QLatin1String(kSides[side].name)) + 4,
                std::min<double>(kTabH, fm.height() + 4)};
    }
    void syncBoxes() {
        for (int inp = 0; inp < 2; ++inp)
            if (m_boxes[inp])
                m_boxes[inp]->setValue(m_model->get(amountKey(m_side, inp)));
    }
    const FxCtl *ctlOf(int inp) const { return m_model->ctl(amountKey(m_side, inp)); }

    void paintEvent(QPaintEvent *) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        const Colors c = Colors::of(palette());
        // The frame.
        p.setPen(QPen(alpha(c.border, 230), 1));
        p.setBrush(Qt::NoBrush);
        p.drawRoundedRect(QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5), 6, 6);
        // The output tabs: the name, underlined in the accent when shown.
        p.setFont(px(font(), 13));
        for (int k = 0; k < 2; ++k) {
            const QRectF r = tabRect(k);
            const bool on = k == m_side;
            const QColor col = on || k == m_hoverTab ? c.text : c.dim;
            p.setPen(col);
            // Twice, a hair apart: a heavier face.
            p.drawText(r.adjusted(0, 0, 0, 0), Qt::AlignHCenter | Qt::AlignTop, QLatin1String(kSides[k].name));
            p.drawText(r.translated(0.5, 0), Qt::AlignHCenter | Qt::AlignTop, QLatin1String(kSides[k].name));
            if (on) {
                p.setPen(QPen(c.accent, 2));
                p.drawLine(QPointF(r.left(), r.bottom() - 1), QPointF(r.right(), r.bottom() - 1));
            }
        }
        // The header over the rows.
        const QRectF head(kMarginX, kMarginTop + kTabH + 4, kFaceW, kHeadH);
        p.setFont(px(font(), 12));
        p.setPen(c.dim);
        p.drawText(QRectF(head.left() + 24, head.top(), 200, head.height()), Qt::AlignLeft | Qt::AlignVCenter,
                   QObject::tr("Input Channel"));
        p.drawText(QRectF(head.right() - kInvertW, head.top(), kInvertW, head.height()), Qt::AlignCenter,
                   QObject::tr("Invert"));
        for (int inp = 0; inp < 2; ++inp)
            paintRow(p, c, inp);
    }

    // One input's amount: its name, a long slider over a numbered scale
    // (its value box is a child), and the tick box.
    void paintRow(QPainter &p, const Colors &c, int inp) {
        const FxCtl *ctl = ctlOf(inp);
        if (!ctl)
            return;
        const QRectF r = sliderRect(inp), t = track(inp);
        const double cy = centreY(inp);
        p.setFont(px(font(), 12));
        p.setPen(c.dim);
        p.drawText(QRectF(r.left(), cy - 10, kNameW, 20), Qt::AlignRight | Qt::AlignVCenter,
                   QLatin1String(kSides[inp].name));
        auto x = [&](double pos) { return t.left() + pos * t.width(); };
        // The numbers over the track and the ticks under it.
        const QColor faint = alpha(c.dim, 170);
        p.setFont(px(font(), 10));
        for (double mk : kMarks) {
            const double mx = x(posOf(mk, ctl->min, ctl->max));
            p.setPen(faint);
            p.drawText(QRectF(mx - 20, t.top() - 8 - 14, 40, 14), Qt::AlignHCenter | Qt::AlignBottom,
                       QString::number(mk));
            p.drawLine(QPointF(mx, t.bottom() + 6), QPointF(mx, t.bottom() + 10));
        }
        const double at = posOf(m_model->get(amountKey(m_side, inp)), ctl->min, ctl->max);
        p.setPen(Qt::NoPen);
        p.setBrush(alpha(c.dim, 55));
        p.drawRoundedRect(t, 2, 2);
        p.setBrush(alpha(c.accent, 210));
        p.drawRoundedRect(QRectF(t.topLeft(), QPointF(x(at), t.bottom())), 2, 2);
        const bool hot = m_hoverRow == inp || m_drag == inp;
        const double rad = hot ? 7.5 : 6.5;
        p.setBrush(c.raised);
        p.setPen(QPen(hot ? c.accent : c.text, 2));
        p.drawEllipse(QPointF(x(at), t.center().y()), rad, rad);

        // The tick box.
        const QRectF bx = checkRect(inp);
        const bool on = m_model->on(invertKey(m_side, inp));
        const bool hotBox = m_hoverCheck == inp;
        p.setBrush(on ? c.accent : c.well);
        p.setPen(QPen(on || hotBox ? c.accent : alpha(c.border, 230), 1));
        p.drawRoundedRect(bx, 3, 3);
        if (on) {
            const QColor ink = c.dark ? mix(c.background, QColor(0, 0, 0), 0.3) : QColor(Qt::white);
            p.setPen(QPen(ink, 2));
            const QPointF a(bx.left() + 3.5, bx.center().y()), b(bx.left() + 6.5, bx.bottom() - 4),
                e(bx.right() - 3, bx.top() + 3.5);
            p.drawLine(a, b);
            p.drawLine(b, e);
        }
    }

    void setFrom(int inp, double posX, bool final) {
        const FxCtl *ctl = ctlOf(inp);
        if (!ctl)
            return;
        const QRectF t = track(inp);
        const double nv = valOf((posX - t.left()) / std::max(1.0, t.width()), ctl->min, ctl->max);
        m_model->setAt(m_model->k(amountKey(m_side, inp)), nv, final);
    }

    void mousePressEvent(QMouseEvent *e) override {
        if (e->button() != Qt::LeftButton)
            return;
        const QPointF pos = e->position();
        for (int k = 0; k < 2; ++k)
            if (tabRect(k).contains(pos) && k != m_side) {
                m_side = k;
                syncBoxes();
                update();
                return;
            }
        for (int inp = 0; inp < 2; ++inp) {
            if (checkRect(inp).adjusted(-3, -3, 3, 3).contains(pos)) {
                const QString key = invertKey(m_side, inp);
                m_model->set(key, m_model->on(key) ? 0.0 : 1.0);
                return;
            }
            if (hitRect(inp).contains(pos)) {
                m_drag = inp;
                m_moved = false;
                m_lastX = pos.x();
                update();
                return;
            }
        }
    }
    void mouseMoveEvent(QMouseEvent *e) override {
        const QPointF pos = e->position();
        if (m_drag >= 0) {
            const FxCtl *ctl = ctlOf(m_drag);
            if (!ctl)
                return;
            m_moved = true;
            // Fine control with Ctrl or Shift held: a tenth of the movement.
            if (e->modifiers() & (Qt::ControlModifier | Qt::ShiftModifier)) {
                const QRectF t = track(m_drag);
                const double at = posOf(m_model->get(amountKey(m_side, m_drag)), ctl->min, ctl->max);
                m_fine = (m_fineFor == m_drag ? m_fine : at) + (pos.x() - m_lastX) / std::max(1.0, t.width()) * 0.1;
                m_fineFor = m_drag;
                m_model->setAt(m_model->k(amountKey(m_side, m_drag)), valOf(m_fine, ctl->min, ctl->max), false);
            } else {
                m_fineFor = -1;
                setFrom(m_drag, pos.x(), false);
            }
            m_lastX = pos.x();
            return;
        }
        int tab = -1, row = -1, check = -1;
        for (int k = 0; k < 2; ++k) {
            if (tabRect(k).contains(pos))
                tab = k;
            if (hitRect(k).contains(pos))
                row = k;
            if (checkRect(k).adjusted(-3, -3, 3, 3).contains(pos))
                check = k;
        }
        if (tab != m_hoverTab || row != m_hoverRow || check != m_hoverCheck) {
            m_hoverTab = tab;
            m_hoverRow = row;
            m_hoverCheck = check;
            setCursor(tab >= 0 || check >= 0 ? Qt::PointingHandCursor : Qt::ArrowCursor);
            update();
        }
    }
    void mouseReleaseEvent(QMouseEvent *e) override {
        if (m_drag < 0)
            return;
        // A click puts the knob where it was clicked; a drag ends.
        if (!m_moved)
            setFrom(m_drag, e->position().x(), true);
        else
            m_model->release(m_model->k(amountKey(m_side, m_drag)));
        m_drag = -1;
        m_fineFor = -1;
        update();
    }
    void mouseDoubleClickEvent(QMouseEvent *e) override {
        const QPointF pos = e->position();
        for (int inp = 0; inp < 2; ++inp)
            if (hitRect(inp).contains(pos)) {
                m_drag = -1;
                if (const FxCtl *ctl = ctlOf(inp))
                    m_model->set(amountKey(m_side, inp), ctl->def);
                return;
            }
        mousePressEvent(e);
    }
    void leaveEvent(QEvent *) override {
        m_hoverTab = m_hoverRow = m_hoverCheck = -1;
        update();
    }
    bool event(QEvent *e) override {
        if (e->type() == QEvent::ToolTip) {
            const QPointF pos = static_cast<QHelpEvent *>(e)->pos();
            QString t;
            for (int k = 0; k < 2; ++k) {
                if (tabRect(k).contains(pos))
                    t = QObject::tr("%1 output: what goes into it").arg(capital(QLatin1String(kSides[k].longName)));
                else if (checkRect(k).adjusted(-3, -3, 3, 3).contains(pos))
                    t = QObject::tr("Flip the polarity of this part (invert %1 into %2)")
                            .arg(QLatin1String(kSides[k].longName), QLatin1String(kSides[m_side].longName));
                else if (hitRect(k).contains(pos))
                    if (const FxCtl *ctl = ctlOf(k))
                        t = QObject::tr("%1: drag or click; Ctrl or Shift for fine steps; double-click to reset")
                                .arg(ctl->name);
            }
            if (t.isEmpty())
                QToolTip::hideText();
            else
                QToolTip::showText(static_cast<QHelpEvent *>(e)->globalPos(), t, this);
            return true;
        }
        return QWidget::event(e);
    }

private:
    FxModel *m_model;
    ValueBox *m_boxes[2] = {nullptr, nullptr};
    int m_side = 0;
    int m_hoverTab = -1, m_hoverRow = -1, m_hoverCheck = -1, m_drag = -1, m_fineFor = -1;
    bool m_moved = false;
    double m_lastX = 0, m_fine = 0;
};

} // namespace

QWidget *channelMixer(FxModel *m, QWidget *parent) {
    for (int out = 0; out < 2; ++out)
        for (int inp = 0; inp < 2; ++inp)
            if (!m->has(amountKey(out, inp)) || !m->has(invertKey(out, inp)))
                return nullptr;
    auto *face = new MixerPanel(m, parent);
    face->setObjectName("ChannelMixer");
    return face;
}

} // namespace Fx::Panels
