// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.
#pragma once

#include <QAbstractSlider>
#include <functional>

class QLabel;

// A pan of -100..100 as text: "C" at the centre, else "L50" / "R50" (as
// upstream's mixer pan knob, multitrack.rs pan_knob, writes it).
QString panText(int v);

// A small dial, as upstream's track headers have (track_views.rs dial):
// drag up or down (Shift: finer), the wheel steps, double-click goes back
// to the default. With a value label beside it when given one.
class Knob : public QAbstractSlider {
    Q_OBJECT
public:
    explicit Knob(QWidget *parent = nullptr);
    void setDefaultValue(int v) { m_default = v; }
    int defaultValue() const { return m_default; }
    // The label showing the value, as `format` writes it.
    void setValueLabel(QLabel *label, std::function<QString(int)> format);
    QSize sizeHint() const override { return {18, 18}; }
    QSize minimumSizeHint() const override { return {14, 14}; }

protected:
    void paintEvent(QPaintEvent *) override;
    void mousePressEvent(QMouseEvent *e) override;
    void mouseMoveEvent(QMouseEvent *e) override;
    void mouseReleaseEvent(QMouseEvent *e) override;
    void mouseDoubleClickEvent(QMouseEvent *e) override;
    void wheelEvent(QWheelEvent *e) override;

private:
    void syncLabel();
    int m_default = 0;
    double m_pressY = 0;
    int m_pressValue = 0;
    QLabel *m_label = nullptr;
    std::function<QString(int)> m_format;
};
