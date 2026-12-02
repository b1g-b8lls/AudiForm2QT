// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.
// Drawn after AudiForm 2's app/src/widgets.rs (knob, value_box,
// segmented, switch) and app/src/fx_windows/layout.rs (group_frame),
// © The Audiform2 contributors, GPL-3.0-or-later.
#include "fx/FxWidgets.h"

#include <QComboBox>
#include <QFontDatabase>
#include <QEnterEvent>
#include <QHelpEvent>
#include <QLabel>
#include <QLineEdit>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QSignalBlocker>
#include <QToolTip>
#include <QVBoxLayout>
#include <QWheelEvent>

#include <algorithm>
#include <cmath>

#include "Theme.h"
#include "fx/FxModel.h"

namespace Fx {

QColor mix(const QColor &a, const QColor &b, double t) {
    return QColor::fromRgbF(static_cast<float>(a.redF() + (b.redF() - a.redF()) * t),
                            static_cast<float>(a.greenF() + (b.greenF() - a.greenF()) * t),
                            static_cast<float>(a.blueF() + (b.blueF() - a.blueF()) * t));
}

QColor alpha(const QColor &c, int a) {
    QColor k = c;
    k.setAlpha(std::clamp(a, 0, 255));
    return k;
}

Colors Colors::of(const QPalette &p) {
    Colors c;
    c.text = p.color(QPalette::WindowText);
    c.dim = p.color(QPalette::PlaceholderText);
    c.accent = p.color(QPalette::Highlight);
    c.panel = p.color(QPalette::Window);
    c.raised = p.color(QPalette::Button);
    c.background = p.color(QPalette::Dark);
    c.well = p.color(QPalette::Base);
    const Theme::Colors &tc = Theme::instance()->colors();
    c.border = tc.system ? mix(c.panel, c.accent, 0.36) : p.color(QPalette::Midlight);
    c.accentAlt = tc.system ? mix(c.accent, c.text, 0.45) : p.color(QPalette::LinkVisited);
    c.grid = tc.grid;
    c.meterLow = tc.meterLow;
    c.meterMid = tc.meterMid;
    c.meterHigh = tc.meterHigh;
    c.dark = c.panel.lightnessF() < 0.5;
    return c;
}

double toPos(double v, double lo, double hi, bool log) {
    if (hi <= lo)
        return 0.0;
    v = std::clamp(v, lo, hi);
    if (log && lo >= 0.0) {
        const double l = std::max(lo, std::max(hi * 1e-4, 1e-300));
        if (v <= l)
            return 0.0;
        return std::clamp(std::log(v / l) / std::log(hi / l), 0.0, 1.0);
    }
    return (v - lo) / (hi - lo);
}

double fromPos(double p, double lo, double hi, bool log) {
    p = std::clamp(p, 0.0, 1.0);
    if (hi <= lo)
        return lo;
    if (log && lo >= 0.0) {
        const double l = std::max(lo, std::max(hi * 1e-4, 1e-300));
        if (p <= 0.0)
            return lo;
        return l * std::pow(hi / l, p);
    }
    return lo + p * (hi - lo);
}

QString fmtUnit(double v, const QString &unit) {
    if (unit == QLatin1String("Hz"))
        return std::abs(v) >= 1000 ? QStringLiteral("%1 kHz").arg(v / 1000, 0, 'f', 2)
                                   : QStringLiteral("%1 Hz").arg(v, 0, 'f', 0);
    if (unit == QLatin1String("ms"))
        return std::abs(v) >= 1000 ? QStringLiteral("%1 s").arg(v / 1000, 0, 'f', 2)
                                   : QStringLiteral("%1 ms").arg(v, 0, 'f', 0);
    if (unit == QLatin1String("s"))
        return QStringLiteral("%1 s").arg(v, 0, 'f', 2);
    if (unit == QLatin1String("dB") || unit == QLatin1String("dBFS") || unit == QLatin1String("LUFS"))
        return QStringLiteral("%1 %2").arg(v, 0, 'f', 1).arg(unit);
    if (unit == QLatin1String("%"))
        return QStringLiteral("%1%").arg(v, 0, 'f', 0);
    if (unit == QStringLiteral("°"))
        return QStringLiteral("%1°").arg(v, 0, 'f', 1);
    if (unit.isEmpty())
        return QString::number(v, 'f', 2);
    return QStringLiteral("%1 %2").arg(v, 0, 'f', 1).arg(unit);
}

bool parseValue(const QString &text, double *out) {
    const QString t = text.trimmed().replace(',', '.');
    int end = 0;
    while (end < t.size()) {
        const QChar ch = t[end];
        if (!(ch.isDigit() || ch == '.' || ((ch == '-' || ch == '+') && end == 0)))
            break;
        ++end;
    }
    bool ok = false;
    double v = t.left(end).toDouble(&ok);
    if (!ok)
        return false;
    if (t.mid(end).trimmed().toLower().startsWith('k'))
        v *= 1000;
    if (!std::isfinite(v))
        return false;
    *out = v;
    return true;
}

QString tickLabel(double t) {
    if (std::abs(t) >= 1000)
        return QString::number(t / 1000) + 'k';
    if (t == std::floor(t))
        return QString::number(t, 'f', 0);
    return QString::number(t, 'f', 1);
}

namespace {
// One wheel notch moves a control 1% of its way (Shift: 0.2%).
double wheelStep(QWheelEvent *e, double v, double lo, double hi, bool log) {
    const int dy = e->angleDelta().y();
    if (dy == 0)
        return v;
    const double step = ((e->modifiers() & Qt::ShiftModifier) ? 0.002 : 0.01) * (dy > 0 ? 1 : -1);
    return fromPos(toPos(v, lo, hi, log) + step, lo, hi, log);
}

QFont sized(const QFont &base, double px) {
    QFont f = base;
    f.setPixelSize(std::max(7, static_cast<int>(std::lround(px))));
    return f;
}
} // namespace

// ---------------------------------------------------------------- ValueBox

ValueBox::ValueBox(double lo, double hi, bool log, Format fmt, QWidget *parent)
    : QWidget(parent), m_lo(lo), m_hi(hi), m_log(log), m_fmt(std::move(fmt)) {
    setFixedSize(m_w, 18);
    setCursor(Qt::SizeVerCursor);
    setFocusPolicy(Qt::WheelFocus);
    setToolTip(tr("Drag up or down, or turn the wheel (Shift: fine). Double-click to type."));
}

void ValueBox::setValue(double v) {
    if (v != m_v) {
        m_v = v;
        update();
    }
}

void ValueBox::paintEvent(QPaintEvent *) {
    if (m_edit)
        return;
    QPainter p(this);
    const Colors c = Colors::of(palette());
    p.setRenderHint(QPainter::Antialiasing);
    const QRectF r = QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5);
    p.setBrush(c.well);
    p.setPen(QPen(underMouse() || m_drag ? c.accent : alpha(c.border, 230), 1));
    p.drawRoundedRect(r, 2, 2);
    QFont f = QFontDatabase::systemFont(QFontDatabase::FixedFont);
    f.setPixelSize(11);
    p.setFont(f);
    p.setPen(c.accent);
    p.drawText(rect(), Qt::AlignCenter, m_fmt ? m_fmt(m_v) : QString::number(m_v));
}

void ValueBox::mousePressEvent(QMouseEvent *e) {
    if (e->button() != Qt::LeftButton)
        return;
    m_drag = true;
    m_lastY = e->position().y();
}

void ValueBox::mouseMoveEvent(QMouseEvent *e) {
    if (!m_drag)
        return;
    const double fine = (e->modifiers() & Qt::ShiftModifier) ? 0.1 : 1.0;
    const double dy = (m_lastY - e->position().y()) * fine;
    m_lastY = e->position().y();
    if (dy == 0)
        return;
    const double v = fromPos(toPos(m_v, m_lo, m_hi, m_log) + dy / 250.0, m_lo, m_hi, m_log);
    if (v != m_v) {
        m_v = v;
        update();
        Q_EMIT edited(v, false);
    }
}

void ValueBox::mouseReleaseEvent(QMouseEvent *) {
    if (m_drag) {
        m_drag = false;
        Q_EMIT edited(m_v, true);
    }
}

void ValueBox::mouseDoubleClickEvent(QMouseEvent *) {
    m_drag = false;
    m_edit = new QLineEdit(this);
    m_edit->setAlignment(Qt::AlignCenter);
    m_edit->setFrame(false);
    m_edit->setGeometry(rect());
    m_edit->setText(m_fmt ? m_fmt(m_v) : QString::number(m_v));
    m_edit->selectAll();
    m_edit->show();
    m_edit->setFocus();
    connect(m_edit, &QLineEdit::returnPressed, this, [this] { finishEdit(true); });
    connect(m_edit, &QLineEdit::editingFinished, this, [this] { finishEdit(true); });
    update();
}

void ValueBox::finishEdit(bool keep) {
    if (!m_edit)
        return;
    QLineEdit *e = m_edit;
    m_edit = nullptr;
    double v = 0;
    if (keep && parseValue(e->text(), &v)) {
        v = std::clamp(v, std::min(m_lo, m_hi), std::max(m_lo, m_hi));
        m_v = v;
        Q_EMIT edited(v, true);
    }
    e->hide();
    e->deleteLater();
    update();
}

void ValueBox::wheelEvent(QWheelEvent *e) {
    const double v = wheelStep(e, m_v, m_lo, m_hi, m_log);
    e->accept();
    if (v != m_v) {
        m_v = v;
        update();
        Q_EMIT edited(v, true);
    }
}

// ---------------------------------------------------------------- Dial

namespace {
constexpr double kA0 = M_PI * 0.75, kSweep = M_PI * 1.5;
constexpr int kLabelH = 13, kSpace = 2;
} // namespace

Dial::Dial(double lo, double hi, double def, bool log, int size, const QString &label, const QList<double> &marks,
           Format fmt, QWidget *parent)
    : QWidget(parent), m_lo(lo), m_hi(hi), m_def(def), m_v(def), m_log(log), m_size(size), m_label(label),
      m_marks(marks) {
    m_box = new ValueBox(lo, hi, log, std::move(fmt), this);
    const int w = std::max(size, 66);
    m_box->setBoxWidth(std::clamp(w - 6, 56, 86));
    m_box->setValue(def);
    connect(m_box, &ValueBox::edited, this, [this](double v, bool final) {
        m_v = v;
        update();
        Q_EMIT edited(v, final);
    });
    setFocusPolicy(Qt::WheelFocus);
    setFixedSize(sizeHint());
}

Dial *Dial::bound(FxModel *model, const QString &key, int size, const QString &label, const QList<double> &marks,
                  Format fmt, QWidget *parent) {
    const int k = model->k(key);
    if (k < 0)
        return nullptr;
    const FxCtl c = model->ctls()[k];
    if (!fmt) {
        const QString unit = c.unit;
        fmt = [unit](double v) { return fmtUnit(v, unit); };
    }
    auto *d = new Dial(c.min, c.max, c.def, c.log, size, label.isEmpty() ? c.name : label, marks, fmt, parent);
    d->setObjectName(QStringLiteral("Dial:") + c.key);
    d->setValue(model->values()[k]);
    connect(d, &Dial::edited, model, [model, k](double v, bool final) { model->setAt(k, v, final); });
    connect(model, &FxModel::edited, d, [model, k, d](int which, bool) {
        if (which == k || which < 0)
            d->setValue(model->values()[k]);
    });
    return d;
}

// Room above the dial for the numbers round a small one (they sit
// outside its square).
int Dial::topPad() const {
    return m_marks.isEmpty() ? 0 : std::max(0, static_cast<int>(std::ceil(21 - 0.19 * m_size)));
}

QSize Dial::sizeHint() const {
    const int label = QFontMetrics(sized(font(), m_size >= 80 ? 11.5 : 10.5)).horizontalAdvance(m_label) + 4;
    const int marks = m_marks.isEmpty() ? 0 : static_cast<int>(2 * (0.31 * m_size + 22));
    return {std::max({m_size, 66, label, marks}), topPad() + m_size + kSpace + kLabelH + kSpace + 18};
}

QRectF Dial::dialRect() const { return QRectF((width() - m_size) / 2.0, topPad(), m_size, m_size); }

void Dial::resizeEvent(QResizeEvent *) {
    m_box->move((width() - m_box->width()) / 2, topPad() + m_size + kSpace + kLabelH + kSpace);
}

void Dial::setValue(double v) {
    m_box->setValue(v);
    if (v != m_v) {
        m_v = v;
        update();
    }
}

void Dial::paintEvent(QPaintEvent *) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const Colors c = Colors::of(palette());
    const bool hot = underMouse() || m_drag;
    const QRectF dr = dialRect();
    const QPointF ctr = dr.center();
    const bool big = m_size >= 80;
    const double rad = m_size * (m_marks.isEmpty() ? 0.38 : 0.31);
    auto at = [&](double f, double r) {
        const double a = kA0 + kSweep * f;
        return ctr + QPointF(std::cos(a), std::sin(a)) * r;
    };
    const int n = big ? 20 : 10;
    for (int k = 0; k <= n; ++k) {
        const double f = double(k) / n;
        const bool longTick = k % 2 == 0;
        p.setPen(QPen(alpha(c.dim, longTick ? 200 : 120), 1));
        p.drawLine(at(f, rad + 3), at(f, rad + (longTick ? 7 : 5)));
    }
    p.setFont(sized(font(), big ? 9.5 : 8.5));
    p.setPen(c.dim);
    for (double m : m_marks) {
        const QPointF q = at(toPos(m, m_lo, m_hi, m_log), rad + 14);
        p.drawText(QRectF(q.x() - 20, q.y() - 7, 40, 14), Qt::AlignCenter, tickLabel(m));
    }
    const double f = toPos(m_v, m_lo, m_hi, m_log), fd = toPos(m_def, m_lo, m_hi, m_log);
    const QRectF ring(ctr.x() - rad - 1, ctr.y() - rad - 1, 2 * (rad + 1), 2 * (rad + 1));
    // Qt's angles: degrees, counter-clockwise from 3 o'clock; ours run
    // clockwise (screen y down).
    auto qtAngle = [](double f0) { return -(kA0 + kSweep * f0) * 180.0 / M_PI; };
    p.setPen(QPen(alpha(c.border, 200), 2, Qt::SolidLine, Qt::FlatCap));
    p.drawArc(ring, static_cast<int>(qtAngle(0) * 16), static_cast<int>(-kSweep * 180 / M_PI * 16));
    const double a = std::min(f, fd), b = std::max(f, fd);
    if (b - a > 1e-3) {
        p.setPen(QPen(c.accent, 2.5, Qt::SolidLine, Qt::FlatCap));
        p.drawArc(ring, static_cast<int>(qtAngle(a) * 16), static_cast<int>(-(b - a) * kSweep * 180 / M_PI * 16));
    }
    // Skirt, knurls and cap.
    p.setPen(Qt::NoPen);
    p.setBrush(QColor(0, 0, 0, 90));
    p.drawEllipse(ctr + QPointF(1, 2), rad - 2, rad - 2);
    p.setBrush(mix(c.panel, c.background, 0.5));
    p.setPen(QPen(alpha(c.border, 230), 1));
    p.drawEllipse(ctr, rad - 2, rad - 2);
    const double capR = rad * 0.68;
    const int grips = big ? 24 : 16;
    p.setPen(QPen(alpha(c.dim, 60), 1));
    for (int k = 0; k < grips; ++k) {
        const double g = 2 * M_PI * k / grips;
        const QPointF d(std::cos(g), std::sin(g));
        p.drawLine(ctr + d * (capR + 1), ctr + d * (rad - 4));
    }
    p.setPen(Qt::NoPen);
    p.setBrush(mix(c.raised, c.text, hot ? 0.16 : 0.08));
    p.drawEllipse(ctr, capR, capR);
    p.setPen(QPen(c.accent, big ? 3.0 : 2.0, Qt::SolidLine, Qt::RoundCap));
    p.drawLine(at(f, capR * 0.25), at(f, rad - 3));
    // The name.
    p.setFont(sized(font(), big ? 11.5 : 10.5));
    p.setPen(c.text);
    p.drawText(QRectF(0, topPad() + m_size + kSpace, width(), kLabelH), Qt::AlignCenter, m_label);
}

void Dial::mousePressEvent(QMouseEvent *e) {
    if (e->button() != Qt::LeftButton || !dialRect().contains(e->position()))
        return;
    m_drag = true;
    m_last = e->position();
}

void Dial::mouseMoveEvent(QMouseEvent *e) {
    if (!m_drag)
        return;
    const QPointF d = e->position() - m_last;
    m_last = e->position();
    const double px = (d.x() - d.y()) * ((e->modifiers() & Qt::ShiftModifier) ? 0.1 : 1.0);
    if (px == 0)
        return;
    const double v = fromPos(toPos(m_v, m_lo, m_hi, m_log) + px / 220.0, m_lo, m_hi, m_log);
    if (v != m_v) {
        setValue(v);
        Q_EMIT edited(v, false);
    }
}

void Dial::mouseReleaseEvent(QMouseEvent *) {
    if (m_drag) {
        m_drag = false;
        Q_EMIT edited(m_v, true);
        update();
    }
}

void Dial::mouseDoubleClickEvent(QMouseEvent *e) {
    if (!dialRect().contains(e->position()))
        return;
    m_drag = false;
    setValue(m_def);
    Q_EMIT edited(m_def, true);
}

void Dial::wheelEvent(QWheelEvent *e) {
    const double v = wheelStep(e, m_v, m_lo, m_hi, m_log);
    e->accept();
    if (v != m_v) {
        setValue(v);
        Q_EMIT edited(v, true);
    }
}

// ---------------------------------------------------------------- Segmented

namespace {
constexpr int kSegH = 22, kSegPad = 18;
QFont segFont(const QFont &base) { return sized(base, 11.5); }
} // namespace

Segmented::Segmented(const QStringList &names, const QStringList &tips, QWidget *parent)
    : QWidget(parent), m_names(names), m_tips(tips) {
    setMouseTracking(true);
    setFixedSize(sizeHint());
}

Segmented *Segmented::bound(FxModel *model, const QString &key, const QStringList &tips, QWidget *parent) {
    const int k = model->k(key);
    if (k < 0)
        return nullptr;
    const FxCtl c = model->ctls()[k];
    auto *s = new Segmented(c.choices, tips, parent);
    s->setObjectName(QStringLiteral("Pick:") + c.key);
    const double lo = c.min;
    auto show = [s, model, k, lo] { s->setCurrent(static_cast<int>(std::lround(model->values()[k] - lo))); };
    show();
    connect(s, &Segmented::picked, model, [model, k, lo](int i) { model->setAt(k, lo + i, true); });
    connect(model, &FxModel::edited, s, [show, k](int which, bool) {
        if (which == k || which < 0)
            show();
    });
    return s;
}

QSize Segmented::sizeHint() const {
    const QFontMetrics fm(segFont(font()));
    int w = 0;
    for (const QString &n : m_names)
        w += fm.horizontalAdvance(n) + kSegPad;
    return {std::max(w, 10), kSegH};
}

void Segmented::setCurrent(int i) {
    i = std::clamp(i, 0, std::max(0, static_cast<int>(m_names.size()) - 1));
    if (i != m_cur) {
        m_cur = i;
        update();
    }
}

int Segmented::at(const QPoint &p) const {
    const QFontMetrics fm(segFont(font()));
    int x = 0;
    for (int i = 0; i < m_names.size(); ++i) {
        const int w = fm.horizontalAdvance(m_names[i]) + kSegPad;
        if (p.x() >= x && p.x() < x + w)
            return i;
        x += w;
    }
    return -1;
}

void Segmented::paintEvent(QPaintEvent *) {
    QPainter p(this);
    const Colors c = Colors::of(palette());
    const QFont f = segFont(font());
    p.setFont(f);
    const QFontMetrics fm(f);
    int x = 0;
    for (int i = 0; i < m_names.size(); ++i) {
        const int w = fm.horizontalAdvance(m_names[i]) + kSegPad;
        const QRect r(x, 0, w - 1, kSegH - 1);
        const bool on = i == m_cur && isEnabled();
        p.fillRect(r, on ? alpha(c.accent, 55) : i == m_hover ? mix(c.raised, c.text, 0.10) : c.well);
        p.setPen(on ? c.accent : alpha(c.border, 220));
        p.drawRect(r);
        if (on) {
            p.setPen(QPen(c.accent, 2));
            p.drawLine(r.left() + 4, r.bottom() - 2, r.right() - 4, r.bottom() - 2);
        }
        p.setPen(!isEnabled() ? c.dim : on ? c.accent : c.text);
        p.drawText(r, Qt::AlignCenter, m_names[i]);
        x += w;
    }
}

void Segmented::mousePressEvent(QMouseEvent *e) {
    const int i = at(e->position().toPoint());
    if (e->button() == Qt::LeftButton && i >= 0 && i != m_cur) {
        m_cur = i;
        update();
        Q_EMIT picked(i);
    }
}

void Segmented::mouseMoveEvent(QMouseEvent *e) {
    const int i = at(e->position().toPoint());
    if (i != m_hover) {
        m_hover = i;
        update();
    }
}

void Segmented::leaveEvent(QEvent *) {
    m_hover = -1;
    update();
}

bool Segmented::event(QEvent *e) {
    if (e->type() == QEvent::ToolTip) {
        auto *h = static_cast<QHelpEvent *>(e);
        const int i = at(h->pos());
        if (i >= 0 && i < m_tips.size() && !m_tips[i].isEmpty())
            QToolTip::showText(h->globalPos(), m_tips[i], this);
        else
            QToolTip::hideText();
        return true;
    }
    return QWidget::event(e);
}

// ---------------------------------------------------------------- Lamp

Lamp::Lamp(const QString &label, QWidget *parent) : QWidget(parent), m_label(label) {
    setCursor(Qt::PointingHandCursor);
    setFixedSize(sizeHint());
}

Lamp *Lamp::bound(FxModel *model, const QString &key, const QString &label, QWidget *parent) {
    const int k = model->k(key);
    if (k < 0)
        return nullptr;
    const FxCtl c = model->ctls()[k];
    auto *l = new Lamp(label.isEmpty() ? c.name : label, parent);
    l->setObjectName(QStringLiteral("Switch:") + c.key);
    l->setOn(model->values()[k] >= 0.5f);
    connect(l, &Lamp::toggled, model, [model, k](bool on) { model->setAt(k, on ? 1.0 : 0.0, true); });
    connect(model, &FxModel::edited, l, [model, k, l](int which, bool) {
        if (which == k || which < 0)
            l->setOn(model->values()[k] >= 0.5f);
    });
    return l;
}

QSize Lamp::sizeHint() const {
    const QFontMetrics fm(segFont(font()));
    return {fm.horizontalAdvance(m_label) + (m_label.isEmpty() ? 18 : 26), 20};
}

void Lamp::setOn(bool on) {
    if (on != m_on) {
        m_on = on;
        update();
    }
}

void Lamp::paintEvent(QPaintEvent *) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const Colors c = Colors::of(palette());
    const QRectF lamp(8 - 5.5, height() / 2.0 - 5.5, 11, 11);
    p.setBrush(m_on ? c.accent : c.well);
    p.setPen(QPen(m_on ? c.accent : alpha(c.border, 230), 1));
    p.drawRoundedRect(lamp, 6, 6);
    p.setFont(segFont(font()));
    p.setPen(!isEnabled() ? c.dim : underMouse() ? c.accent : c.text);
    p.drawText(QRectF(lamp.right() + 6, 0, width(), height()), Qt::AlignLeft | Qt::AlignVCenter, m_label);
}

void Lamp::mousePressEvent(QMouseEvent *e) {
    if (e->button() != Qt::LeftButton)
        return;
    m_on = !m_on;
    update();
    Q_EMIT toggled(m_on);
}

QWidget *boundList(FxModel *model, const QString &key, QWidget *parent) {
    const int k = model->k(key);
    if (k < 0)
        return nullptr;
    const FxCtl c = model->ctls()[k];
    auto *box = new QComboBox(parent);
    box->setObjectName(QStringLiteral("List:") + c.key);
    box->addItems(c.choices);
    box->setFixedWidth(130);
    const double lo = c.min;
    auto show = [box, model, k, lo] {
        const QSignalBlocker b(box);
        box->setCurrentIndex(std::clamp(static_cast<int>(std::lround(model->values()[k] - lo)), 0, box->count() - 1));
    };
    show();
    QObject::connect(box, &QComboBox::activated, model, [model, k, lo](int i) { model->setAt(k, lo + i, true); });
    QObject::connect(model, &FxModel::edited, box, [show, k](int which, bool) {
        if (which == k || which < 0)
            show();
    });
    return box;
}

// ---------------------------------------------------------------- Group

namespace {
constexpr int kTitleH = 16;
}

Group::Group(const QString &title, QWidget *parent) : QFrame(parent), m_title(title) {
    m_body = new QVBoxLayout(this);
    m_body->setContentsMargins(kPad, kPad + (title.isEmpty() ? 0 : kTitleH), kPad, kPad);
    m_body->setSpacing(kGapS / 2);
}

void Group::paintEvent(QPaintEvent *) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const Colors c = Colors::of(palette());
    p.setBrush(alpha(c.background, 70));
    p.setPen(QPen(alpha(c.border, 150), 1));
    p.drawRoundedRect(QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5), 4, 4);
    if (m_title.isEmpty())
        return;
    QFont f = sized(font(), 9.5);
    f.setLetterSpacing(QFont::AbsoluteSpacing, 1.5);
    p.setFont(f);
    p.setPen(c.dim);
    p.drawText(QRectF(kPad, kPad - 2, width() - 2 * kPad, kTitleH), Qt::AlignLeft | Qt::AlignTop,
               m_title.toUpper());
}

QWidget *note(const QString &text, QWidget *parent) {
    auto *l = new QLabel(text, parent);
    l->setObjectName("Hint");
    l->setWordWrap(true);
    l->setAlignment(Qt::AlignCenter);
    return l;
}

} // namespace Fx
