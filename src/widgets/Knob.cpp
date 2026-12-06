// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.
#include "widgets/Knob.h"

#include <QLabel>
#include <QMouseEvent>
#include <QPainter>
#include <QWheelEvent>

#include <algorithm>
#include <cmath>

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
