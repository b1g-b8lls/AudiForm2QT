// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.
// Ported from AudiForm 2's app/src/fx_windows (studio.rs),
// © The Audiform2 contributors, GPL-3.0-or-later.
//
// The Studio Reverb's window: its ten controls as long sliders in two
// groups, Characteristics and Output Level, each with a scale of its own
// printed over it (log scales for Decay and the two cuts) and its value
// at the end. Drag, or click anywhere on a slider to jump there;
// Ctrl or Shift for fine moves; double-click for the control's default.
// (The Reverb's Studio kind shows the same sliders.)
#include "fx/panels/Panels.h"

#include <QCoreApplication>
#include <QHelpEvent>
#include <QMouseEvent>
#include <QPainter>
#include <QToolTip>
#include <QVBoxLayout>

#include <algorithm>
#include <array>
#include <cmath>

#include "fx/FxModel.h"
#include "fx/FxParts.h"
#include "fx/FxWidgets.h"

namespace Fx::Panels {

namespace {

// A control's scale: its ends, log or not, and the marks printed over it.
struct Row {
    const char *key;
    const char *name;
    bool log;
    double lo, hi;
    QList<double> marks;
    const char *unit;

    double pos(double v) const {
        const double t = log ? (std::log(std::max(v, lo)) - std::log(lo)) / (std::log(hi) - std::log(lo))
                             : (v - lo) / (hi - lo);
        return std::clamp(t, 0.0, 1.0);
    }
    double val(double p) const {
        p = std::clamp(p, 0.0, 1.0);
        const double v = log ? std::exp(std::log(lo) + p * (std::log(hi) - std::log(lo))) : lo + p * (hi - lo);
        // Whole numbers, as the controls step.
        return std::round(v);
    }
};

const QList<double> kPct = {0, 20, 40, 60, 80, 100};

const std::array<Row, 8> &character() {
    static const std::array<Row, 8> rows = {{
        {"size", QT_TRANSLATE_NOOP("Fx", "Room Size"), false, 0, 100, kPct, ""},
        {"decay", QT_TRANSLATE_NOOP("Fx", "Decay"), true, 200, 10000, {200, 500, 1000, 2000, 4000, 8000}, "ms"},
        {"early", QT_TRANSLATE_NOOP("Fx", "Early Reflections"), false, 0, 100, kPct, "%"},
        {"width", QT_TRANSLATE_NOOP("Fx", "Width"), false, 0, 100, kPct, ""},
        {"high_cut", QT_TRANSLATE_NOOP("Fx", "High Frequency Cut"), true, 20, 20000,
         {20, 80, 200, 800, 2000, 6000, 16000}, "Hz"},
        {"low_cut", QT_TRANSLATE_NOOP("Fx", "Low Frequency Cut"), true, 20, 4000, {20, 60, 200, 600, 2000, 4000}, "Hz"},
        {"damping", QT_TRANSLATE_NOOP("Fx", "Damping"), false, 0, 100, kPct, "%"},
        {"diffusion", QT_TRANSLATE_NOOP("Fx", "Diffusion"), false, 0, 100, kPct, "%"},
    }};
    return rows;
}

const std::array<Row, 2> &output() {
    static const std::array<Row, 2> rows = {{
        {"dry", QT_TRANSLATE_NOOP("Fx", "Dry"), false, 0, 100, kPct, "%"},
        {"wet", QT_TRANSLATE_NOOP("Fx", "Wet"), false, 0, 100, kPct, "%"},
    }};
    return rows;
}

// A scale mark's label: 8000 as "8000", 16000 as "16k" when tight.
QString markText(double v) {
    if (v >= 10000)
        return QStringLiteral("%1k").arg(std::round(v / 1000));
    return QString::number(std::round(v));
}

// The name column's width and the value column's.
constexpr double kNameW = 132, kValueW = 74, kRowH = 34;

// One group: a recessed card with its heading and a slider per row.
class SliderGroup : public QWidget {
public:
    SliderGroup(FxModel *m, QString title, QList<Row> rows, QWidget *parent)
        : QWidget(parent), m_model(m), m_title(std::move(title)), m_rows(std::move(rows)) {
        setMouseTracking(true);
        setMinimumWidth(420);
        setFixedHeight(static_cast<int>(26 + kRowH * m_rows.size() + 8));
        setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
        for (const Row &row : m_rows) {
            const int k = m->k(row.key);
            ValueBox *box = nullptr;
            if (k >= 0) {
                const FxCtl c = m->ctls()[k];
                const QString unit = QString::fromLatin1(row.unit);
                // A value box: drag it, or double-click it to type a value.
                box = new ValueBox(
                    c.min, c.max, c.log,
                    [unit](double x) {
                        return unit.isEmpty() ? QString::number(std::round(x))
                                              : QStringLiteral("%1 %2").arg(std::round(x)).arg(unit);
                    },
                    this);
                box->setObjectName(QStringLiteral("StudioBox:") + c.key);
                box->setBoxWidth(static_cast<int>(kValueW));
                box->setValue(m->values()[k]);
                connect(box, &ValueBox::edited, m, [m, k](double x, bool final) { m->setAt(k, x, final); });
            }
            m_boxes << box;
        }
        connect(m, &FxModel::edited, this, [this](int, bool) {
            for (int i = 0; i < m_rows.size(); ++i)
                if (m_boxes[i])
                    m_boxes[i]->setValue(m_model->get(m_rows[i].key));
            update();
        });
    }

protected:
    QRectF rowRect(int i) const { return QRectF(0, 26 + kRowH * i, width(), kRowH); }
    QRectF track(int i) const {
        const QRectF r = rowRect(i);
        return QRectF(QPointF(r.left() + kNameW + 16, r.center().y() + 3),
                      QPointF(r.right() - kValueW - 14, r.center().y() + 7));
    }
    // The hit area: the track's row, generous in height.
    QRectF hit(int i) const {
        const QRectF r = rowRect(i), t = track(i);
        return QRectF(QPointF(t.left() - 8, r.top() + 4), QPointF(t.right() + 8, r.bottom()));
    }
    int rowAt(const QPointF &p) const {
        for (int i = 0; i < m_rows.size(); ++i)
            if (hit(i).contains(p))
                return i;
        return -1;
    }

    void resizeEvent(QResizeEvent *) override {
        for (int i = 0; i < m_rows.size(); ++i)
            if (m_boxes[i]) {
                const QRectF r = rowRect(i);
                m_boxes[i]->move(static_cast<int>(r.right() - kValueW - 6), static_cast<int>(r.center().y() - 4));
            }
    }

    void paintEvent(QPaintEvent *) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        const Colors c = Colors::of(palette());
        const QRectF frame = QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5);
        p.setBrush(alpha(c.background, 150));
        p.setPen(QPen(alpha(c.border, 200), 1));
        p.drawRoundedRect(frame, 6, 6);
        p.setPen(QPen(alpha(c.accent, 90), 1));
        p.drawLine(QPointF(frame.left() + 8, frame.top() + 0.5), QPointF(frame.right() - 8, frame.top() + 0.5));
        QFont head = font();
        head.setPixelSize(11);
        p.setFont(head);
        p.setPen(alpha(c.accent, 220));
        p.drawText(QRectF(12, 6, width() - 24, 16), Qt::AlignLeft | Qt::AlignTop, m_title.toUpper());
        for (int i = 0; i < m_rows.size(); ++i)
            paintRow(p, c, i);
    }

    void paintRow(QPainter &p, const Colors &c, int i) {
        const Row &row = m_rows[i];
        const QRectF r = rowRect(i), t = track(i);
        const double v = m_model->get(row.key);
        // The name, right-aligned to the slider.
        QFont f = font();
        f.setPixelSize(12);
        p.setFont(f);
        p.setPen(c.text);
        p.drawText(QRectF(r.left(), r.center().y() + 5 - 10, kNameW, 20), Qt::AlignRight | Qt::AlignVCenter,
                   QCoreApplication::translate("Fx", row.name));
        auto x = [&](double pos) { return t.left() + pos * t.width(); };
        // The scale over the track: ticks and their numbers.
        QFont small = font();
        small.setPixelSize(9);
        p.setFont(small);
        const QFontMetricsF fm(small);
        for (double mk : row.marks) {
            const double mx = x(row.pos(mk));
            p.setPen(QPen(alpha(c.dim, 170), 1));
            p.drawLine(QPointF(mx, t.top() - 5), QPointF(mx, t.top() - 1));
            const QString s = markText(mk);
            const double w = fm.horizontalAdvance(s);
            p.setPen(alpha(c.dim, 200));
            p.drawText(QRectF(mx - w / 2 - 1, t.top() - 6 - fm.height(), w + 2, fm.height()), Qt::AlignCenter, s);
        }
        // Finer ticks between, on the linear scales.
        if (!row.log) {
            p.setPen(QPen(alpha(c.dim, 90), 1));
            for (int k = 0; k <= 20; ++k) {
                const double mx = x(k / 20.0);
                p.drawLine(QPointF(mx, t.top() - 3), QPointF(mx, t.top() - 1));
            }
        }
        const double at = row.pos(v);
        p.setPen(Qt::NoPen);
        p.setBrush(alpha(c.dim, 55));
        p.drawRoundedRect(t, 2, 2);
        p.setBrush(alpha(c.accent, 210));
        p.drawRoundedRect(QRectF(t.topLeft(), QPointF(x(at), t.bottom())), 2, 2);
        const bool hot = m_drag == i || (m_drag < 0 && m_hover == i);
        const QPointF knob(x(at), t.center().y());
        const double rad = hot ? 7.5 : 6.5;
        p.setBrush(c.raised);
        p.setPen(QPen(hot ? c.accent : c.text, 2));
        p.drawEllipse(knob, rad, rad);
        if (hot) {
            p.setPen(Qt::NoPen);
            p.setBrush(c.accent);
            p.drawEllipse(knob, 2, 2);
        }
    }

    void setFrom(QMouseEvent *e, bool dragging) {
        const Row &row = m_rows[m_drag];
        const QRectF t = track(m_drag);
        const bool fine = e->modifiers() & (Qt::ControlModifier | Qt::ShiftModifier);
        const double px = e->position().x();
        const double pos = fine && dragging ? row.pos(m_model->get(row.key)) + (px - m_lastX) / std::max(1.0, t.width()) * 0.1
                                            : (px - t.left()) / std::max(1.0, t.width());
        m_lastX = px;
        m_model->setAt(m_model->k(row.key), row.val(pos), false);
    }

    void mousePressEvent(QMouseEvent *e) override {
        if (e->button() != Qt::LeftButton)
            return;
        m_drag = rowAt(e->position());
        if (m_drag < 0)
            return;
        m_lastX = e->position().x();
        setFrom(e, false);
    }
    void mouseMoveEvent(QMouseEvent *e) override {
        if (m_drag >= 0) {
            setFrom(e, true);
            return;
        }
        const int h = rowAt(e->position());
        if (h != m_hover) {
            m_hover = h;
            setCursor(h >= 0 ? Qt::SizeHorCursor : Qt::ArrowCursor);
            update();
        }
    }
    void mouseReleaseEvent(QMouseEvent *) override {
        if (m_drag >= 0) {
            m_model->release(m_model->k(m_rows[m_drag].key));
            m_drag = -1;
            update();
        }
    }
    void mouseDoubleClickEvent(QMouseEvent *e) override {
        const int i = rowAt(e->position());
        m_drag = -1;
        if (i < 0)
            return;
        if (const FxCtl *c = m_model->ctl(m_rows[i].key))
            m_model->set(c->key, c->def);
    }
    void leaveEvent(QEvent *) override {
        m_hover = -1;
        update();
    }
    bool event(QEvent *e) override {
        if (e->type() == QEvent::ToolTip) {
            auto *h = static_cast<QHelpEvent *>(e);
            const int i = rowAt(h->pos());
            if (i < 0) {
                QToolTip::hideText();
            } else {
                QToolTip::showText(
                    h->globalPos(),
                    QObject::tr("%1: drag or click; Ctrl or Shift for fine steps; double-click for the default")
                        .arg(QCoreApplication::translate("Fx", m_rows[i].name)),
                    this);
            }
            return true;
        }
        return QWidget::event(e);
    }

private:
    FxModel *m_model;
    QString m_title;
    QList<Row> m_rows;
    QList<ValueBox *> m_boxes;
    int m_drag = -1, m_hover = -1;
    double m_lastX = 0;
};

} // namespace

QWidget *studio(FxModel *m, QWidget *parent) {
    if (!m->has("size") || !m->has("decay") || !m->has("wet"))
        return nullptr;
    auto *face = new QWidget(parent);
    face->setMinimumWidth(420);
    auto *v = new QVBoxLayout(face);
    v->setContentsMargins(0, 0, 0, 0);
    v->setSpacing(8);
    v->addWidget(new SliderGroup(m, QObject::tr("Characteristics"),
                                 QList<Row>(character().begin(), character().end()), face));
    v->addWidget(new SliderGroup(m, QObject::tr("Output Level"), QList<Row>(output().begin(), output().end()), face));
    return face;
}

} // namespace Fx::Panels
