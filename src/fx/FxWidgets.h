// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.
#pragma once

#include <QColor>
#include <QFrame>
#include <QPalette>
#include <QString>
#include <QStringList>
#include <QWidget>
#include <functional>

class FxModel;
class QLineEdit;
class QVBoxLayout;

// The parts every effect face is built from (upstream's widgets.rs knob,
// value box, segmented and switch, and fx_windows/layout.rs's group
// frame), drawn in the theme's colours.
namespace Fx {

using Format = std::function<QString(double)>;

// The theme's roles as upstream names them.
struct Colors {
    QColor text, dim, accent, accentAlt, border, panel, raised, background, well, grid;
    QColor meterLow, meterMid, meterHigh;
    bool dark = true;
    static Colors of(const QPalette &p);
};
QColor mix(const QColor &a, const QColor &b, double t);
QColor alpha(const QColor &c, int a);

// Position 0..1 for a value and back (logarithmic when asked).
double toPos(double v, double lo, double hi, bool log);
double fromPos(double p, double lo, double hi, bool log);
// "1.50 kHz", "350 ms", "-6.0 dB"...
QString fmtUnit(double v, const QString &unit);
// A typed value: "1.5k" is 1500, "-6 dB" is -6, "2,5" is 2.5.
bool parseValue(const QString &text, double *out);
// A tick label: "2k", "-12", "0.5".
QString tickLabel(double t);

// Dial sizes and the layout grid's spacing (layout.rs).
constexpr int kGapS = 8, kGap = 12, kGapL = 16, kPad = 8;
constexpr int kKnob = 56, kCell = 78, kHero = 104, kSide = 124, kMinW = 344;

// A value readout: drag up or down or turn the wheel (Shift: fine),
// double-click to type.
class ValueBox : public QWidget {
    Q_OBJECT
public:
    ValueBox(double lo, double hi, bool log, Format fmt, QWidget *parent = nullptr);
    void setValue(double v);
    double value() const { return m_v; }
    QSize sizeHint() const override { return {m_w, 18}; }
    void setBoxWidth(int w) { m_w = w; setFixedSize(w, 18); }

Q_SIGNALS:
    void edited(double v, bool final);

protected:
    void paintEvent(QPaintEvent *) override;
    void mousePressEvent(QMouseEvent *e) override;
    void mouseMoveEvent(QMouseEvent *e) override;
    void mouseReleaseEvent(QMouseEvent *e) override;
    void mouseDoubleClickEvent(QMouseEvent *e) override;
    void wheelEvent(QWheelEvent *e) override;
    void enterEvent(QEnterEvent *) override { update(); }
    void leaveEvent(QEvent *) override { update(); }

private:
    void finishEdit(bool keep);
    double m_lo, m_hi, m_v = 0;
    bool m_log;
    Format m_fmt;
    int m_w = 64;
    double m_lastY = 0;
    bool m_drag = false;
    QLineEdit *m_edit = nullptr;
};

// A dial (upstream's hardware knob): ticks round it with numbers at
// `marks`, a knurled skirt, a cap with a lit pointer, the arc lit from
// the default to the value; its name under it and a value box under
// that. Drag (Shift: fine), wheel, double-click for the default.
class Dial : public QWidget {
    Q_OBJECT
public:
    Dial(double lo, double hi, double def, bool log, int size, const QString &label, const QList<double> &marks,
         Format fmt, QWidget *parent = nullptr);
    // Bound to control `key` of `model` (follows it and sets it).
    static Dial *bound(FxModel *model, const QString &key, int size = kKnob, const QString &label = {},
                       const QList<double> &marks = {}, Format fmt = {}, QWidget *parent = nullptr);
    void setValue(double v);
    double value() const { return m_v; }
    QSize sizeHint() const override;
    QSize minimumSizeHint() const override { return sizeHint(); }

Q_SIGNALS:
    void edited(double v, bool final);

protected:
    void paintEvent(QPaintEvent *) override;
    void mousePressEvent(QMouseEvent *e) override;
    void mouseMoveEvent(QMouseEvent *e) override;
    void mouseReleaseEvent(QMouseEvent *e) override;
    void mouseDoubleClickEvent(QMouseEvent *e) override;
    void wheelEvent(QWheelEvent *e) override;
    void enterEvent(QEnterEvent *) override { update(); }
    void leaveEvent(QEvent *) override { update(); }
    void resizeEvent(QResizeEvent *) override;

private:
    QRectF dialRect() const;
    int topPad() const;
    double m_lo, m_hi, m_def, m_v;
    bool m_log;
    int m_size;
    QString m_label;
    QList<double> m_marks;
    ValueBox *m_box;
    QPointF m_last;
    bool m_drag = false;
};

// A row of lit buttons, one of them chosen (a stepped switch).
class Segmented : public QWidget {
    Q_OBJECT
public:
    Segmented(const QStringList &names, const QStringList &tips = {}, QWidget *parent = nullptr);
    // Bound to choice control `key` of `model`.
    static Segmented *bound(FxModel *model, const QString &key, const QStringList &tips = {}, QWidget *parent = nullptr);
    void setCurrent(int i);
    int current() const { return m_cur; }
    QSize sizeHint() const override;
    QSize minimumSizeHint() const override { return sizeHint(); }

Q_SIGNALS:
    void picked(int i);

protected:
    void paintEvent(QPaintEvent *) override;
    void mousePressEvent(QMouseEvent *e) override;
    void mouseMoveEvent(QMouseEvent *e) override;
    void leaveEvent(QEvent *) override;
    bool event(QEvent *e) override;

private:
    int at(const QPoint &p) const;
    QStringList m_names, m_tips;
    int m_cur = 0, m_hover = -1;
};

// A lit on/off switch with its name.
class Lamp : public QWidget {
    Q_OBJECT
public:
    explicit Lamp(const QString &label, QWidget *parent = nullptr);
    // Bound to toggle control `key` of `model` (`label` empty: its name).
    static Lamp *bound(FxModel *model, const QString &key, const QString &label = {}, QWidget *parent = nullptr);
    void setOn(bool on);
    bool isOn() const { return m_on; }
    QSize sizeHint() const override;
    QSize minimumSizeHint() const override { return sizeHint(); }

Q_SIGNALS:
    void toggled(bool on);

protected:
    void paintEvent(QPaintEvent *) override;
    void mousePressEvent(QMouseEvent *e) override;
    void enterEvent(QEnterEvent *) override { update(); }
    void leaveEvent(QEvent *) override { update(); }

private:
    QString m_label;
    bool m_on = false;
};

// A pick from a long list (a combo box bound to choice control `key`).
QWidget *boundList(FxModel *model, const QString &key, QWidget *parent = nullptr);

// The frame and heading a group of controls shares; lay its contents
// out in body().
class Group : public QFrame {
    Q_OBJECT
public:
    explicit Group(const QString &title, QWidget *parent = nullptr);
    QVBoxLayout *body() const { return m_body; }

protected:
    void paintEvent(QPaintEvent *) override;

private:
    QString m_title;
    QVBoxLayout *m_body;
};

// A small muted text line.
QWidget *note(const QString &text, QWidget *parent = nullptr);

} // namespace Fx
