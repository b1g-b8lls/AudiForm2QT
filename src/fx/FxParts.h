// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.
#pragma once

#include <QElapsedTimer>
#include <QFrame>
#include <QPainterPath>
#include <QPointF>
#include <QRectF>
#include <QWidget>
#include <functional>

#include "fx/FxWidgets.h"

class FxModel;
class QPainter;
class QVBoxLayout;

// Pieces the effect faces share (upstream's fx_windows/parts.rs and
// graph.rs): the faceplate, the needle meter, level bars, the dynamics
// transfer graph, the gain-reduction estimate, a short fader, plot
// drawing and line icons from SVG path data.
namespace Fx {

// ---- Plots (graph.rs)

// A plot: its area on screen and what its edges stand for.
struct Plot {
    QRectF rect;
    double fLo = 20, fHi = 20000;
    bool linear = false;
    double yLo = -24, yHi = 24;
    double x(double hz) const;
    double hz(double x) const;
    double y(double v) const;
    double value(double y) const;
};
// The recessed background of a plot.
void backdrop(QPainter &p, const QRectF &r, const Colors &c);
// The frequency grid with labels under the plot, and the value grid at
// `yTicks` with labels at the right (`unit` after each).
void grid(QPainter &p, const Plot &plot, const Colors &c, const QList<double> &yTicks, const QString &unit);
// A curve, filled down to the bottom of the plot when asked, stroked on top.
void curve(QPainter &p, const Plot &plot, const QList<QPointF> &pts, const Colors &c, bool fill);
// A small square handle (a graph point), lit when `hot`.
void handle(QPainter &p, const QPointF &at, const Colors &c, bool hot, const QString &label = {});
// A short readout in a dark tag (for the point under the pointer).
void tag(QPainter &p, const QPointF &at, const QString &text, const Colors &c, const QRectF &bounds);
// A vertical blend from `top` to `bottom`, corners rounded by `rad`.
void vgrad(QPainter &p, const QRectF &r, double rad, const QColor &top, const QColor &bottom);

// ---- Line icons

// SVG path data (M L H V C S Q T A Z, absolute and relative) as a path.
QPainterPath svgPath(const QString &d);
// The path drawn as lines, the box `vb` of its own units mapped onto `r`.
void icon(QPainter &p, const QString &d, const QSizeF &vb, const QRectF &r, const QPen &pen);

// ---- Dynamics

// A compressor's static gain reduction (dB, 0 or more) for an input in
// dB: threshold, ratio, soft knee width.
double compGr(double input, double thr, double ratio, double knee);
// Where on a needle scale (0..1) a reading in dB falls.
double needlePos(double db, double lo, double hi);

// A value eased toward a target over time: like a needle with weight
// (one time constant), or attack and release (different ones up and down).
class Easer {
public:
    double step(double target, double tauUp, double tauDown);
    double step(double target, double tau) { return step(target, tau, tau); }
    double value() const { return m_v; }
    bool settled(double target) const { return std::abs(target - m_v) <= 0.05; }

private:
    double m_v = 0;
    bool m_started = false;
    QElapsedTimer m_t;
};

// ---- Widgets

// The unit's faceplate: a raised plate with a title strip (none when
// `title` is empty); lay its rows out in body().
class Faceplate : public QFrame {
    Q_OBJECT
public:
    Faceplate(const QString &title, const QString &sub, QWidget *parent = nullptr);
    QVBoxLayout *body() const { return m_body; }

protected:
    void paintEvent(QPaintEvent *) override;

private:
    QString m_title, m_sub;
    QVBoxLayout *m_body;
};

// A widget drawn by a function, repainted when the model changes (and,
// with `animate`, a few times a second while sound plays or something is
// still moving).
class Canvas : public QWidget {
    Q_OBJECT
public:
    using Paint = std::function<void(QPainter &, const QRectF &, const Colors &)>;
    Canvas(FxModel *model, QSize size, Paint paint, QWidget *parent = nullptr);
    QSize sizeHint() const override { return m_size; }
    QSize minimumSizeHint() const override { return m_size; }
    // Keep drawing while true (a needle settling).
    std::function<bool()> moving;
    // Mouse handling, when the canvas takes it (press, move, release;
    // the position, buttons and modifiers).
    std::function<void(QMouseEvent *)> onPress, onMove, onRelease, onDouble;
    std::function<void(QWheelEvent *)> onWheel;
    std::function<QString(const QPointF &)> tip;

protected:
    void paintEvent(QPaintEvent *) override;
    void mousePressEvent(QMouseEvent *e) override;
    void mouseMoveEvent(QMouseEvent *e) override;
    void mouseReleaseEvent(QMouseEvent *e) override;
    void mouseDoubleClickEvent(QMouseEvent *e) override;
    void wheelEvent(QWheelEvent *e) override;
    bool event(QEvent *e) override;

private:
    void tick();
    FxModel *m_model;
    QSize m_size;
    Paint m_paint;
};

// A needle meter: a lit face, the scale from -20 to +3 (red above 0) and
// a smooth needle. `reading()` gives dB against the meter's 0 mark.
Canvas *needle(FxModel *model, std::function<double()> reading, const QString &caption, int width,
               QWidget *parent = nullptr);

// The rack's input (or, `out`, output) bar with its name and peak under it.
Canvas *levelBar(FxModel *model, bool out, int height, QWidget *parent = nullptr);

// A transfer graph: input level across, output level up (-60 to 0 dBFS),
// the curve lit, the threshold marked (NaN: none), and the input's level
// as a dot on the curve while sound plays.
Canvas *transfer(FxModel *model, int size, std::function<double(double)> curve, std::function<double()> threshold,
                 QWidget *parent = nullptr);

// A short upright fader for control `key`: drag (Shift: fine), wheel,
// double-click for the default; lit from the default to the value.
class VFader : public QWidget {
    Q_OBJECT
public:
    VFader(double lo, double hi, double def, QSize size, QColor lit = {}, QWidget *parent = nullptr);
    static VFader *bound(FxModel *model, const QString &key, QSize size, QColor lit = {}, QWidget *parent = nullptr);
    void setValue(double v);
    double value() const { return m_v; }
    QSize sizeHint() const override { return m_size; }

Q_SIGNALS:
    void edited(double v, bool final);

protected:
    void paintEvent(QPaintEvent *) override;
    void mousePressEvent(QMouseEvent *e) override;
    void mouseMoveEvent(QMouseEvent *e) override;
    void mouseReleaseEvent(QMouseEvent *e) override;
    void mouseDoubleClickEvent(QMouseEvent *e) override;
    void wheelEvent(QWheelEvent *e) override;

private:
    double m_lo, m_hi, m_def, m_v;
    QSize m_size;
    QColor m_lit;
    double m_lastY = 0;
    bool m_drag = false;
};

// Rows laid out the way layout.rs does: `widgets` centred in equal cells
// across the row (null: an empty cell).
QWidget *cells(const QList<QWidget *> &widgets, QWidget *parent, int cellWidth = 0);
// The hero row: a side column, the display, the other side column.
QWidget *hero(QWidget *left, QWidget *middle, QWidget *right, QWidget *parent, int side = kSide);
// A centred row.
QWidget *centredRow(const QList<QWidget *> &widgets, QWidget *parent, int spacing = kGapS);
// Framed groups side by side (each a Group), widths in proportion to
// `weights`.
QWidget *groupRow(const QList<QWidget *> &groups, const QList<int> &weights, QWidget *parent);

} // namespace Fx
