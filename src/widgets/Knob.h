// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.
#pragma once

#include <QAbstractSlider>
#include <functional>

class QLabel;

// A pan of -100..100 as text: "C" at the centre, else "L50" / "R50" (as
// upstream's mixer pan knob, multitrack.rs pan_knob, writes it).
QString panText(int v);

// --- hdr: typed values for the readouts beside the dials and faders.
// A typed pan: a number (-20 is left 20), or with L/R ("L20", "R50",
// "50R"), or "C" for the centre; clamped to -100..100. False when it
// does not read as one.
bool parsePan(const QString &text, int *pan);
// A typed level in dB ("-6", "+3.5", "-6 dB"); "-inf" (or "inf", "-∞")
// gives minus infinity. False when it does not read as one.
bool parseDb(const QString &text, double *db);
// Opens a small line edit over `label` holding `text`, all selected:
// Enter, or clicking elsewhere, passes what was typed to `apply`; Escape
// closes it unchanged.
class QLineEdit;
QLineEdit *editInline(QLabel *label, const QString &text, std::function<void(const QString &)> apply);
// --- end hdr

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
    // --- hdr: the label again (a value set with signals blocked skips it)
    void syncLabel();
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
    int m_default = 0;
    double m_pressY = 0;
    int m_pressValue = 0;
    QLabel *m_label = nullptr;
    std::function<QString(int)> m_format;
};
