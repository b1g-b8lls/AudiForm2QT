// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.
// Ported from AudiForm 2's app/src/fx_windows (width.rs),
// © The Audiform2 contributors, GPL-3.0-or-later.
//
// Stereo Width: two sliders across the window, each with a notch dead in
// the middle where it leaves the sound alone. Center Pan runs left to
// right with the center at the notch; Width runs from mono (0%) on the
// left through 100% at the notch to 300% on the right. Near the notch the
// thumb settles onto it; double-click a slider to go back to the notch.
#include "fx/panels/Panels.h"

#include <QHBoxLayout>
#include <QLabel>
#include <QMouseEvent>
#include <QPainter>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>

#include "fx/FxModel.h"
#include "fx/FxParts.h"
#include "fx/FxWidgets.h"

namespace Fx::Panels {

namespace {

// How near the notch (as a share of the slider) the thumb settles on it.
constexpr double kDetent = 0.025;

// Where a value sits on its slider (0 left, 1 right), and back.
struct Scale {
    double (*toPos)(double);
    double (*toVal)(double);
    double notch;
};

// Center Pan: -100 (left) .. 100 (right), the center in the middle.
const Scale kPan{[](double v) { return (v + 100) / 200; }, [](double p) { return p * 200 - 100; }, 0};
// Width: 0% .. 100% across the left half, 100% .. 300% across the right.
const Scale kWidth{[](double v) { return v <= 100 ? v / 200 : 0.5 + (v - 100) / 400; },
                   [](double p) { return p <= 0.5 ? p * 200 : 100 + (p - 0.5) * 400; }, 100};

QString panText(double v) {
    const double n = std::round(v);
    if (std::abs(n) < 0.5)
        return QStringLiteral("C");
    return n < 0 ? QStringLiteral("L%1").arg(-n) : QStringLiteral("R%1").arg(n);
}

QString widthText(double v) {
    const double w = std::round(v);
    return w <= 0 ? QObject::tr("Mono") : QStringLiteral("%1%").arg(w);
}

// The slider: a track filled from the notch to the thumb, the notch's
// ticks, quarter ticks, the thumb, and the ends' names.
class NotchSlider : public QWidget {
public:
    NotchSlider(FxModel *m, int k, const Scale &sc, QString left, QString right, QWidget *parent)
        : QWidget(parent), m_model(m), m_k(k), m_sc(sc), m_left(std::move(left)), m_right(std::move(right)) {
        setMinimumWidth(120);
        setFixedHeight(30);
        setCursor(Qt::SizeHorCursor);
        connect(m, &FxModel::edited, this, [this](int which, bool) {
            if (which == m_k || which < 0)
                update();
        });
    }

protected:
    QRectF track() const { return QRectF(10, height() / 2.0 - 2, width() - 20, 4); }
    double value() const { return m_model->values()[m_k]; }

    void paintEvent(QPaintEvent *) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        const Colors c = Colors::of(palette());
        const QRectF t = track();
        auto x = [&](double pos) { return t.left() + std::clamp(pos, 0.0, 1.0) * t.width(); };
        p.setPen(Qt::NoPen);
        p.setBrush(alpha(c.dim, 60));
        p.drawRoundedRect(t, 2, 2);
        const double mid = x(0.5), at = x(m_sc.toPos(value()));
        p.setBrush(alpha(c.accent, 200));
        p.drawRoundedRect(QRectF(std::min(mid, at), t.top(), std::abs(at - mid), t.height()), 2, 2);
        // The notch: a tick above and below, dead in the middle.
        p.setPen(QPen(c.text, 2));
        p.drawLine(QPointF(mid, 2), QPointF(mid, t.top() - 3));
        p.drawLine(QPointF(mid, t.bottom() + 3), QPointF(mid, height() - 2));
        p.setPen(QPen(alpha(c.dim, 140), 1));
        for (double q : {0.0, 0.25, 0.75, 1.0})
            p.drawLine(QPointF(x(q), t.bottom() + 4), QPointF(x(q), height() - 6));
        const bool hot = underMouse() || m_drag;
        const QRectF thumb(at - 5, height() / 2.0 - 10, 10, 20);
        p.setBrush(hot ? c.accent : c.text);
        p.setPen(QPen(c.background, 1));
        p.drawRoundedRect(thumb, 2, 2);
        QFont f = font();
        f.setPixelSize(10);
        p.setFont(f);
        p.setPen(c.dim);
        p.drawText(QRectF(t.left(), 0, t.width(), height()), Qt::AlignLeft | Qt::AlignBottom, m_left);
        p.drawText(QRectF(t.left(), 0, t.width(), height()), Qt::AlignRight | Qt::AlignBottom, m_right);
    }

    void mousePressEvent(QMouseEvent *e) override {
        if (e->button() != Qt::LeftButton)
            return;
        m_drag = true;
        m_lastX = e->position().x();
        moveTo(e, false);
    }
    void mouseMoveEvent(QMouseEvent *e) override {
        if (m_drag)
            moveTo(e, true);
    }
    void mouseReleaseEvent(QMouseEvent *) override {
        if (m_drag) {
            m_drag = false;
            m_model->release(m_k);
        }
    }
    void mouseDoubleClickEvent(QMouseEvent *) override {
        m_drag = false;
        m_model->setAt(m_k, m_sc.notch, true);
    }
    void enterEvent(QEnterEvent *) override { update(); }
    void leaveEvent(QEvent *) override { update(); }

private:
    void moveTo(QMouseEvent *e, bool dragging) {
        const QRectF t = track();
        double pos = (e->position().x() - t.left()) / std::max(1.0, t.width());
        // Fine control with Ctrl or Shift held: a tenth of the movement.
        const bool fine = e->modifiers() & (Qt::ControlModifier | Qt::ShiftModifier);
        if (fine && dragging)
            pos = m_sc.toPos(value()) + (e->position().x() - m_lastX) / std::max(1.0, t.width()) * 0.1;
        m_lastX = e->position().x();
        pos = std::clamp(pos, 0.0, 1.0);
        if (!fine && std::abs(pos - 0.5) < kDetent)
            pos = 0.5;
        m_model->setAt(m_k, m_sc.toVal(pos), false);
    }

    FxModel *m_model;
    int m_k;
    Scale m_sc;
    QString m_left, m_right;
    bool m_drag = false;
    double m_lastX = 0;
};

void slider(QVBoxLayout *v, FxModel *m, const QString &key, const QString &name, const QString &left,
            const QString &right, const Scale &sc, QString (*text)(double), const QString &tip, QWidget *parent) {
    const int k = m->k(key);
    if (k < 0)
        return;
    const FxCtl c = m->ctls()[k];
    auto *head = new QHBoxLayout;
    head->addWidget(new QLabel(name, parent));
    head->addStretch(1);
    // A value box: drag it, or double-click it to type a value.
    auto *box = new ValueBox(c.min, c.max, false, [text](double x) { return text(x); }, parent);
    box->setBoxWidth(76);
    box->setValue(m->values()[k]);
    QObject::connect(box, &ValueBox::edited, m, [m, k](double x, bool final) { m->setAt(k, x, final); });
    QObject::connect(m, &FxModel::edited, box, [m, k, box](int which, bool) {
        if (which == k || which < 0)
            box->setValue(m->values()[k]);
    });
    head->addWidget(box);
    v->addLayout(head);
    auto *s = new NotchSlider(m, k, sc, left, right, parent);
    s->setObjectName(QStringLiteral("Slider:") + key);
    s->setToolTip(tip);
    v->addWidget(s);
}

} // namespace

QWidget *width(FxModel *m, QWidget *parent) {
    if (!m->has("pan") || !m->has("width"))
        return nullptr;
    auto *face = new QWidget(parent);
    face->setMinimumWidth(kMinW);
    auto *v = new QVBoxLayout(face);
    v->setContentsMargins(0, 4, 0, 4);
    v->setSpacing(4);
    slider(v, m, "pan", QObject::tr("Center Pan"), "L", "R", kPan, panText,
           QObject::tr("Moves what both sides share left or right. The notch is the center."), face);
    v->addSpacing(10);
    slider(v, m, "width", QObject::tr("Width"), QObject::tr("Mono"), "300%", kWidth, widthText,
           QObject::tr("Narrower to the left (down to mono), wider to the right. The notch is 100%: unchanged."),
           face);
    return face;
}

} // namespace Fx::Panels
