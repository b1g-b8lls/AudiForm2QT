// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.
#pragma once

#include <QList>
#include <QWidget>
#include <functional>

// An effect's response curve (after AudiForm 2's EQ editor): for the
// Parametric EQ each band is a node to drag, left and right for frequency,
// up and down for gain (the high-pass and low-pass move sideways only);
// turn the wheel over a node (or hold Alt and drag up and down) for its
// width (Q); double-click a node to switch its band on or off. For the
// filters, the curve alone. Every drag is one undoable step (in a rack).
class EqGraph : public QWidget {
    Q_OBJECT
public:
    using Values = std::function<QList<float>()>;
    using Set = std::function<void(int index, float value, bool final)>;
    EqGraph(const QString &effect, int rate, Values values, Set set, QWidget *parent = nullptr);

    // Where band `b`'s node is drawn now (tests).
    QPointF nodePos(int b) const;
    int bandCount() const { return static_cast<int>(m_bands.size()); }
    double freqAt(double x) const;
    double xAt(double hz) const;
    double yAt(double db) const;

protected:
    void paintEvent(QPaintEvent *) override;
    void mousePressEvent(QMouseEvent *e) override;
    void mouseMoveEvent(QMouseEvent *e) override;
    void mouseReleaseEvent(QMouseEvent *e) override;
    void mouseDoubleClickEvent(QMouseEvent *e) override;
    void wheelEvent(QWheelEvent *e) override;
    QSize sizeHint() const override { return {520, 220}; }

private:
    struct Band {
        QString label;
        int kind, on, freq, gain, q;
    };
    int bandAt(QPointF p) const;
    float value(int k) const;
    double dbAt(double y) const;
    float clamp(int k, float v) const;

    QString m_effect;
    int m_rate;
    Values m_values;
    Set m_set;
    std::vector<Band> m_bands;
    QList<QPair<float, float>> m_ranges; // each value's min and max
    double m_range = 24;                  // dB either way on the graph
    int m_drag = -1;
    bool m_alt = false;
    QPointF m_press;
    float m_pressQ = 1;
};
