// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.
#include "widgets/Knob.h"

#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QMouseEvent>
#include <QPainter>
#include <QWheelEvent>

#include <algorithm>
#include <cmath>
#include <limits>

namespace {
constexpr double kSweepDeg = 270.0; // from 7:30 round to 4:30
constexpr double kPxPerRange = 160.0;
} // namespace

Knob::Knob(QWidget *parent) : QAbstractSlider(parent) {
    setFocusPolicy(Qt::WheelFocus);
    setCursor(Qt::SizeVerCursor);
    connect(this, &QAbstractSlider::valueChanged, this, &Knob::syncLabel);
}

QString panText(int v) {
    return v == 0 ? QStringLiteral("C") : v < 0 ? QStringLiteral("L%1").arg(-v) : QStringLiteral("R%1").arg(v);
}

// --- hdr: typed values
bool parsePan(const QString &text, int *pan) {
    QString t = text.trimmed().toUpper();
    t.remove(QLatin1Char(' '));
    if (t.isEmpty())
        return false;
    if (t == QLatin1String("C") || t == QLatin1String("CENTRE") || t == QLatin1String("CENTER")) {
        *pan = 0;
        return true;
    }
    // L or R in front or behind; alone, all the way.
    int side = 0;
    if (t.startsWith('L') || t.startsWith('R')) {
        side = t.startsWith('L') ? -1 : 1;
        t.remove(0, 1);
    } else if (t.endsWith('L') || t.endsWith('R')) {
        side = t.endsWith('L') ? -1 : 1;
        t.chop(1);
    }
    double v = 100;
    if (!t.isEmpty()) {
        bool ok = false;
        v = t.toDouble(&ok);
        if (!ok || !std::isfinite(v))
            return false;
    } else if (side == 0) {
        return false;
    }
    if (side != 0)
        v = side * std::abs(v);
    *pan = std::clamp(static_cast<int>(std::lround(v)), -100, 100);
    return true;
}

bool parseDb(const QString &text, double *db) {
    QString t = text.trimmed().toLower();
    if (t.endsWith(QLatin1String("db")))
        t.chop(2);
    t = t.trimmed();
    t.remove(QLatin1Char(' '));
    if (t == QLatin1String("-inf") || t == QLatin1String("inf") || t == QStringLiteral("-\u221e") ||
        t == QStringLiteral("\u221e")) {
        *db = -std::numeric_limits<double>::infinity();
        return true;
    }
    bool ok = false;
    const double v = t.toDouble(&ok);
    if (!ok || !std::isfinite(v))
        return false;
    *db = v;
    return true;
}

namespace {
class InlineEdit : public QLineEdit {
public:
    InlineEdit(QWidget *parent, std::function<void(const QString &)> apply)
        : QLineEdit(parent), m_apply(std::move(apply)) {}
    void finish(bool apply) {
        if (m_done)
            return;
        m_done = true;
        hide();
        deleteLater();
        if (apply && m_apply)
            m_apply(text());
    }

protected:
    bool event(QEvent *e) override {
        // Escape and Enter are the edit's own, not a window shortcut's.
        if (e->type() == QEvent::ShortcutOverride) {
            const int k = static_cast<QKeyEvent *>(e)->key();
            if (k == Qt::Key_Escape || k == Qt::Key_Return || k == Qt::Key_Enter) {
                e->accept();
                return true;
            }
        }
        return QLineEdit::event(e);
    }
    void keyPressEvent(QKeyEvent *e) override {
        if (e->key() == Qt::Key_Return || e->key() == Qt::Key_Enter)
            return finish(true);
        if (e->key() == Qt::Key_Escape)
            return finish(false);
        QLineEdit::keyPressEvent(e);
    }
    void focusOutEvent(QFocusEvent *e) override {
        QLineEdit::focusOutEvent(e);
        // A popup (the edit's own menu) does not end it.
        if (e->reason() != Qt::PopupFocusReason)
            finish(true);
    }

private:
    std::function<void(const QString &)> m_apply;
    bool m_done = false;
};
} // namespace

QLineEdit *editInline(QLabel *label, const QString &text, std::function<void(const QString &)> apply) {
    QWidget *host = label->parentWidget();
    auto *e = new InlineEdit(host, std::move(apply));
    e->setObjectName(QStringLiteral("ValueEdit"));
    e->setFont(label->font());
    e->setText(text);
    e->setAlignment(label->alignment() & Qt::AlignHorizontal_Mask);
    // At least wide enough for "-inf" or "R100" and a cursor, never past the host.
    QRect r = label->geometry();
    const int w = std::max(r.width() + 8, e->fontMetrics().horizontalAdvance(QStringLiteral("-00.0 dB")) + 10);
    r.setWidth(std::min(w, host->width() - r.left()));
    const int h = std::max(r.height(), e->sizeHint().height());
    r.setTop(r.center().y() - h / 2);
    r.setHeight(std::min(h, host->height()));
    if (r.top() < 0)
        r.moveTop(0);
    e->setGeometry(r);
    e->selectAll();
    e->show();
    e->raise();
    e->setFocus(Qt::MouseFocusReason);
    return e;
}
// --- end hdr

void Knob::setValueLabel(QLabel *label, std::function<QString(int)> format) {
    m_label = label;
    m_format = std::move(format);
    syncLabel();
}

void Knob::syncLabel() {
    if (m_label && m_format)
        m_label->setText(m_format(value()));
}

void Knob::paintEvent(QPaintEvent *) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const QPalette &pal = palette();
    const double side = std::min(width(), height()) - 3.0;
    const QRectF r((width() - side) / 2.0, (height() - side) / 2.0, side, side);
    const double f = maximum() > minimum() ? double(value() - minimum()) / (maximum() - minimum()) : 0.0;
    p.setPen(QPen(pal.color(QPalette::Mid), 1.4));
    p.setBrush(pal.color(QPalette::Base));
    p.drawEllipse(r);
    // The arc from the default to the value, in the accent.
    const double fd = maximum() > minimum() ? double(m_default - minimum()) / (maximum() - minimum()) : 0.0;
    const auto angle = [](double t) { return 225.0 - t * kSweepDeg; };
    p.setPen(QPen(pal.color(QPalette::Highlight), 1.6));
    p.setBrush(Qt::NoBrush);
    p.drawArc(r, static_cast<int>(angle(fd) * 16), static_cast<int>((angle(f) - angle(fd)) * 16));
    // The pointer.
    const double a = angle(f) * M_PI / 180.0;
    const QPointF c = r.center();
    p.setPen(QPen(pal.color(QPalette::Text), 1.5, Qt::SolidLine, Qt::RoundCap));
    p.drawLine(c, c + QPointF(std::cos(a), -std::sin(a)) * side * 0.42);
}

void Knob::mousePressEvent(QMouseEvent *e) {
    if (e->button() != Qt::LeftButton)
        return QAbstractSlider::mousePressEvent(e);
    m_pressY = e->position().y();
    m_pressValue = value();
    setSliderDown(true);
}

void Knob::mouseMoveEvent(QMouseEvent *e) {
    if (!isSliderDown())
        return;
    const double fine = (e->modifiers() & Qt::ShiftModifier) ? 0.2 : 1.0;
    const double dv = (m_pressY - e->position().y()) / kPxPerRange * (maximum() - minimum()) * fine;
    setSliderPosition(std::clamp(m_pressValue + static_cast<int>(std::lround(dv)), minimum(), maximum()));
}

void Knob::mouseReleaseEvent(QMouseEvent *) {
    if (isSliderDown())
        setSliderDown(false);
}

void Knob::mouseDoubleClickEvent(QMouseEvent *) {
    setSliderDown(true);
    setValue(m_default);
    setSliderDown(false);
}

void Knob::wheelEvent(QWheelEvent *e) {
    const int steps = e->angleDelta().y() / 120;
    if (steps == 0)
        return;
    setValue(std::clamp(value() + steps * std::max(1, singleStep()), minimum(), maximum()));
    e->accept();
}
