// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.
// Drawn after AudiForm 2's app/src/fx_windows/parts.rs and
// app/src/graph.rs, © The Audiform2 contributors, GPL-3.0-or-later.
#include "fx/FxParts.h"

#include <QFontDatabase>
#include <QHBoxLayout>
#include <QHelpEvent>
#include <QLinearGradient>
#include <QMouseEvent>
#include <QPainter>
#include <QTimer>
#include <QToolTip>
#include <QVBoxLayout>
#include <QWheelEvent>

#include <algorithm>
#include <cmath>
#include <memory>

#include "fx/FxModel.h"

namespace Fx {

namespace {
QFont px(const QFont &base, double size, bool bold = false) {
    QFont f = base;
    f.setPixelSize(std::max(7, static_cast<int>(std::lround(size))));
    f.setBold(bold);
    return f;
}

void text(QPainter &p, const QPointF &at, Qt::Alignment align, const QString &s) {
    const QFontMetricsF fm(p.font());
    const double w = fm.horizontalAdvance(s), h = fm.height();
    double x = at.x(), y = at.y();
    if (align & Qt::AlignHCenter)
        x -= w / 2;
    else if (align & Qt::AlignRight)
        x -= w;
    if (align & Qt::AlignVCenter)
        y -= h / 2;
    else if (align & Qt::AlignBottom)
        y -= h;
    p.drawText(QRectF(x, y, w + 1, h), Qt::AlignLeft | Qt::AlignTop, s);
}
} // namespace

// ---------------------------------------------------------------- Plot

double Plot::x(double f) const {
    const double t =
        linear ? (f - fLo) / (fHi - fLo) : std::log(std::max(f, 1e-9) / fLo) / std::log(fHi / fLo);
    return rect.left() + rect.width() * std::clamp(t, 0.0, 1.0);
}

double Plot::hz(double px) const {
    const double t = std::clamp((px - rect.left()) / rect.width(), 0.0, 1.0);
    return linear ? fLo + t * (fHi - fLo) : fLo * std::pow(fHi / fLo, t);
}

double Plot::y(double v) const {
    const double t = (v - yLo) / (yHi - yLo);
    return rect.bottom() - rect.height() * std::clamp(t, 0.0, 1.0);
}

double Plot::value(double py) const {
    const double t = std::clamp((rect.bottom() - py) / rect.height(), 0.0, 1.0);
    return yLo + t * (yHi - yLo);
}

void backdrop(QPainter &p, const QRectF &r, const Colors &c) {
    p.save();
    p.setRenderHint(QPainter::Antialiasing);
    p.setBrush(c.well);
    p.setPen(QPen(alpha(c.border, 230), 1));
    p.drawRoundedRect(r, 3, 3);
    p.restore();
}

void grid(QPainter &p, const Plot &plot, const Colors &c, const QList<double> &yTicks, const QString &unit) {
    const QRectF r = plot.rect;
    const QPen faint(alpha(c.grid, 70), 1), strong(alpha(c.grid, 140), 1);
    p.save();
    p.setFont(px(p.font(), 9));
    QList<double> ticks;
    if (plot.linear) {
        const double step = std::max(1.0, (plot.fHi - plot.fLo) / 10);
        for (int k = 0; k <= 10; ++k)
            ticks << plot.fLo + k * step;
    } else {
        for (double f : {20.0, 50.0, 100.0, 200.0, 500.0, 1000.0, 2000.0, 5000.0, 10000.0, 20000.0})
            if (f >= plot.fLo && f <= plot.fHi)
                ticks << f;
    }
    for (double f : ticks) {
        const double x = plot.x(f);
        p.setPen(f == 100 || f == 1000 || f == 10000 ? strong : faint);
        p.drawLine(QPointF(x, r.top()), QPointF(x, r.bottom()));
        p.setPen(c.dim);
        const Qt::Alignment a = x <= r.left() + 4    ? Qt::AlignLeft
                                : x >= r.right() - 4 ? Qt::AlignRight
                                                     : Qt::AlignHCenter;
        text(p, QPointF(x, r.bottom() + 2), a | Qt::AlignTop,
             f >= 1000 ? QString::number(f / 1000) + 'k' : QString::number(f));
    }
    for (double v : yTicks) {
        const double y = plot.y(v);
        p.setPen(std::abs(v) < 1e-9 ? strong : faint);
        p.drawLine(QPointF(r.left(), y), QPointF(r.right(), y));
        p.setPen(c.dim);
        text(p, QPointF(r.right() + 3, y), Qt::AlignLeft | Qt::AlignVCenter, QString::number(v) + unit);
    }
    p.restore();
}

void curve(QPainter &p, const Plot &plot, const QList<QPointF> &pts, const Colors &c, bool fill) {
    if (pts.size() < 2)
        return;
    p.save();
    p.setRenderHint(QPainter::Antialiasing);
    if (fill) {
        QPainterPath area;
        area.moveTo(pts.first().x(), plot.rect.bottom());
        for (const QPointF &q : pts)
            area.lineTo(q);
        area.lineTo(pts.last().x(), plot.rect.bottom());
        area.closeSubpath();
        QLinearGradient g(0, plot.rect.top(), 0, plot.rect.bottom());
        g.setColorAt(0, alpha(c.accent, 115));
        g.setColorAt(1, alpha(c.accent, 15));
        p.fillPath(area, g);
    }
    QPainterPath line;
    line.moveTo(pts.first());
    for (int i = 1; i < pts.size(); ++i)
        line.lineTo(pts[i]);
    p.setBrush(Qt::NoBrush);
    if (c.dark) {
        p.setPen(QPen(alpha(c.accent, 35), 5, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        p.drawPath(line);
    }
    p.setPen(QPen(c.accent, 2, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    p.drawPath(line);
    p.restore();
}

void handle(QPainter &p, const QPointF &at, const Colors &c, bool hot, const QString &label) {
    p.save();
    p.setRenderHint(QPainter::Antialiasing);
    const QRectF r(at.x() - 4.5, at.y() - 4.5, 9, 9);
    p.setBrush(hot ? c.accent : mix(c.raised, c.text, 0.6));
    p.setPen(QPen(QColor(0, 0, 0, 160), 1));
    p.drawRoundedRect(r, 1.5, 1.5);
    if (!label.isEmpty()) {
        p.setFont(px(p.font(), 9));
        p.setPen(c.text);
        text(p, at + QPointF(0, -9), Qt::AlignHCenter | Qt::AlignBottom, label);
    }
    p.restore();
}

void tag(QPainter &p, const QPointF &at, const QString &s, const Colors &c, const QRectF &bounds) {
    p.save();
    p.setRenderHint(QPainter::Antialiasing);
    p.setFont(px(p.font(), 10.5));
    const QFontMetricsF fm(p.font());
    const QSizeF size(fm.horizontalAdvance(s) + 10, fm.height() + 4);
    QRectF r(at + QPointF(8, -size.height() - 6), size);
    if (r.right() > bounds.right())
        r.translate(-(size.width() + 16), 0);
    if (r.top() < bounds.top())
        r.translate(0, size.height() + 12);
    p.setBrush(alpha(c.background, 230));
    p.setPen(QPen(alpha(c.accent, 160), 1));
    p.drawRoundedRect(r, 2, 2);
    p.setPen(c.text);
    p.drawText(r, Qt::AlignCenter, s);
    p.restore();
}

void vgrad(QPainter &p, const QRectF &r, double rad, const QColor &top, const QColor &bottom) {
    p.save();
    p.setRenderHint(QPainter::Antialiasing);
    QLinearGradient g(0, r.top(), 0, r.bottom());
    g.setColorAt(0, top);
    g.setColorAt(1, bottom);
    p.setPen(Qt::NoPen);
    p.setBrush(g);
    p.drawRoundedRect(r, rad, rad);
    p.restore();
}

// ---------------------------------------------------------------- icons

namespace {
struct PathReader {
    const QString &d;
    int i = 0;
    void skip() {
        while (i < d.size() && (d[i].isSpace() || d[i] == ','))
            ++i;
    }
    bool number(double *out) {
        skip();
        const int start = i;
        if (i < d.size() && (d[i] == '-' || d[i] == '+'))
            ++i;
        bool dot = false, digits = false;
        while (i < d.size()) {
            const QChar ch = d[i];
            if (ch.isDigit()) {
                digits = true;
                ++i;
            } else if (ch == '.' && !dot) {
                dot = true;
                ++i;
            } else if ((ch == 'e' || ch == 'E') && digits) {
                ++i;
                if (i < d.size() && (d[i] == '-' || d[i] == '+'))
                    ++i;
            } else {
                break;
            }
        }
        if (!digits) {
            i = start;
            return false;
        }
        *out = d.mid(start, i - start).toDouble();
        return true;
    }
    bool flag(bool *out) {
        skip();
        if (i < d.size() && (d[i] == '0' || d[i] == '1')) {
            *out = d[i] == '1';
            ++i;
            return true;
        }
        return false;
    }
};

// An SVG arc as cubic pieces (the endpoint form turned into a centre and
// sweep, as the SVG spec gives it).
void arcTo(QPainterPath &path, QPointF a, QPointF b, double rx, double ry, double rot, bool large, bool sweep) {
    if (rx == 0 || ry == 0) {
        path.lineTo(b);
        return;
    }
    rx = std::abs(rx);
    ry = std::abs(ry);
    const double phi = rot * M_PI / 180, cs = std::cos(phi), sn = std::sin(phi);
    const double dx = (a.x() - b.x()) / 2, dy = (a.y() - b.y()) / 2;
    const double x1 = cs * dx + sn * dy, y1 = -sn * dx + cs * dy;
    const double lam = x1 * x1 / (rx * rx) + y1 * y1 / (ry * ry);
    if (lam > 1) {
        rx *= std::sqrt(lam);
        ry *= std::sqrt(lam);
    }
    const double num = rx * rx * ry * ry - rx * rx * y1 * y1 - ry * ry * x1 * x1;
    const double den = rx * rx * y1 * y1 + ry * ry * x1 * x1;
    double co = std::sqrt(std::max(0.0, num / den));
    if (large == sweep)
        co = -co;
    const double cxp = co * rx * y1 / ry, cyp = -co * ry * x1 / rx;
    const double cx = cs * cxp - sn * cyp + (a.x() + b.x()) / 2, cy = sn * cxp + cs * cyp + (a.y() + b.y()) / 2;
    auto ang = [](double ux, double uy, double vx, double vy) {
        return std::atan2(ux * vy - uy * vx, ux * vx + uy * vy);
    };
    const double t1 = ang(1, 0, (x1 - cxp) / rx, (y1 - cyp) / ry);
    double dt = ang((x1 - cxp) / rx, (y1 - cyp) / ry, (-x1 - cxp) / rx, (-y1 - cyp) / ry);
    if (!sweep && dt > 0)
        dt -= 2 * M_PI;
    else if (sweep && dt < 0)
        dt += 2 * M_PI;
    const int n = std::max(2, static_cast<int>(std::ceil(std::abs(dt) / (2 * M_PI) * 32)));
    for (int s = 1; s <= n; ++s) {
        const double t = t1 + dt * s / n;
        const double x = rx * std::cos(t), y = ry * std::sin(t);
        path.lineTo(cs * x - sn * y + cx, sn * x + cs * y + cy);
    }
}
} // namespace

QPainterPath svgPath(const QString &d) {
    QPainterPath path;
    PathReader r{d};
    QPointF cur, start, lastCtl;
    QChar cmd, prev;
    while (true) {
        r.skip();
        if (r.i >= d.size())
            break;
        if (d[r.i].isLetter()) {
            cmd = d[r.i];
            ++r.i;
        } else if (cmd.isNull()) {
            break;
        }
        const bool rel = cmd.isLower();
        const QChar up = cmd.toUpper();
        auto pt = [&](double x, double y) { return rel ? cur + QPointF(x, y) : QPointF(x, y); };
        double a = 0, b = 0, c2 = 0, d2 = 0, e = 0, f = 0;
        bool ok = true;
        if (up == 'Z') {
            path.closeSubpath();
            cur = start;
            prev = up;
            cmd = QChar();
            continue;
        } else if (up == 'M') {
            ok = r.number(&a) && r.number(&b);
            if (ok) {
                cur = pt(a, b);
                start = cur;
                path.moveTo(cur);
                cmd = rel ? 'l' : 'L'; // more pairs after M are lines
            }
        } else if (up == 'L' || up == 'T') {
            ok = r.number(&a) && r.number(&b);
            if (ok) {
                cur = pt(a, b);
                path.lineTo(cur);
            }
        } else if (up == 'H') {
            ok = r.number(&a);
            if (ok) {
                cur.setX(rel ? cur.x() + a : a);
                path.lineTo(cur);
            }
        } else if (up == 'V') {
            ok = r.number(&a);
            if (ok) {
                cur.setY(rel ? cur.y() + a : a);
                path.lineTo(cur);
            }
        } else if (up == 'C') {
            ok = r.number(&a) && r.number(&b) && r.number(&c2) && r.number(&d2) && r.number(&e) && r.number(&f);
            if (ok) {
                const QPointF p1 = pt(a, b), p2 = pt(c2, d2), p3 = pt(e, f);
                path.cubicTo(p1, p2, p3);
                lastCtl = p2;
                cur = p3;
            }
        } else if (up == 'S') {
            ok = r.number(&a) && r.number(&b) && r.number(&c2) && r.number(&d2);
            if (ok) {
                const QPointF p1 = (prev == 'C' || prev == 'S') ? cur * 2 - lastCtl : cur;
                const QPointF p2 = pt(a, b), p3 = pt(c2, d2);
                path.cubicTo(p1, p2, p3);
                lastCtl = p2;
                cur = p3;
            }
        } else if (up == 'Q') {
            ok = r.number(&a) && r.number(&b) && r.number(&c2) && r.number(&d2);
            if (ok) {
                const QPointF p1 = pt(a, b), p2 = pt(c2, d2);
                path.quadTo(p1, p2);
                cur = p2;
            }
        } else if (up == 'A') {
            bool large = false, sweep = false;
            ok = r.number(&a) && r.number(&b) && r.number(&c2) && r.flag(&large) && r.flag(&sweep) && r.number(&e) &&
                 r.number(&f);
            if (ok) {
                const QPointF to = pt(e, f);
                arcTo(path, cur, to, a, b, c2, large, sweep);
                cur = to;
            }
        } else {
            break;
        }
        if (!ok)
            break;
        prev = up;
    }
    return path;
}

void icon(QPainter &p, const QString &d, const QSizeF &vb, const QRectF &r, const QPen &pen) {
    p.save();
    p.setRenderHint(QPainter::Antialiasing);
    p.translate(r.topLeft());
    p.scale(r.width() / vb.width(), r.height() / vb.height());
    QPen scaled = pen;
    scaled.setWidthF(pen.widthF() * vb.width() / r.width());
    scaled.setCapStyle(Qt::RoundCap);
    scaled.setJoinStyle(Qt::RoundJoin);
    p.setPen(scaled);
    p.setBrush(Qt::NoBrush);
    p.drawPath(svgPath(d));
    p.restore();
}

// ---------------------------------------------------------------- dynamics

double compGr(double input, double thr, double ratio, double knee) {
    const double over = input - thr;
    const double slope = 1.0 - 1.0 / std::max(ratio, 1.0);
    if (knee > 0 && std::abs(over) <= knee / 2)
        return slope * (over + knee / 2) * (over + knee / 2) / (2 * knee);
    if (over > 0)
        return slope * over;
    return 0;
}

double needlePos(double db, double lo, double hi) {
    auto g = [&](double d) { return std::pow(10.0, std::clamp(d, lo, hi) / 20); };
    return (g(db) - g(lo)) / (g(hi) - g(lo));
}

double Easer::step(double target, double tauUp, double tauDown) {
    if (!m_started) {
        m_started = true;
        m_t.start();
        m_v = target;
        return m_v;
    }
    const double dt = std::clamp(m_t.restart() / 1000.0, 0.0, 0.1);
    const double tau = std::max(target > m_v ? tauUp : tauDown, 1e-3);
    m_v += (target - m_v) * (1 - std::exp(-dt / tau));
    return m_v;
}

// ---------------------------------------------------------------- Faceplate

Faceplate::Faceplate(const QString &title, const QString &sub, QWidget *parent)
    : QFrame(parent), m_title(title), m_sub(sub) {
    m_body = new QVBoxLayout(this);
    m_body->setContentsMargins(kGap, kGap + (title.isEmpty() ? 0 : 24), kGap, kGap);
    m_body->setSpacing(kGapS);
}

void Faceplate::paintEvent(QPaintEvent *) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const Colors c = Colors::of(palette());
    p.setBrush(mix(c.raised, c.background, 0.35));
    p.setPen(QPen(alpha(c.border, 220), 1));
    p.drawRoundedRect(QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5), 6, 6);
    if (m_title.isEmpty())
        return;
    QFont f = px(font(), 13, true);
    f.setLetterSpacing(QFont::AbsoluteSpacing, 3);
    p.setFont(f);
    p.setPen(c.accent);
    const QString t = m_title.toUpper();
    p.drawText(QPointF(kGap, kGap + 13), t);
    const double tw = QFontMetricsF(f).horizontalAdvance(t);
    if (!m_sub.isEmpty()) {
        QFont s = px(font(), 10.5);
        s.setItalic(true);
        p.setFont(s);
        p.setPen(c.dim);
        p.drawText(QPointF(kGap + tw + 8, kGap + 13), m_sub);
    }
    p.setPen(QPen(alpha(c.accent, 70), 1));
    p.drawLine(QPointF(kGap, kGap + 19.5), QPointF(width() - kGap, kGap + 19.5));
}

// ---------------------------------------------------------------- Canvas

Canvas::Canvas(FxModel *model, QSize size, Paint paint, QWidget *parent)
    : QWidget(parent), m_model(model), m_size(size), m_paint(std::move(paint)) {
    setFixedSize(size);
    setMouseTracking(true);
    connect(model, &FxModel::edited, this, [this] { update(); });
    connect(model, &FxModel::levelsChanged, this, [this] { update(); });
    auto *t = new QTimer(this);
    t->setInterval(33);
    connect(t, &QTimer::timeout, this, &Canvas::tick);
    t->start();
}

void Canvas::tick() {
    if (isVisible() && (m_model->playing || (moving && moving())))
        update();
}

void Canvas::paintEvent(QPaintEvent *) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    m_paint(p, QRectF(rect()), Colors::of(palette()));
}

void Canvas::mousePressEvent(QMouseEvent *e) {
    if (onPress)
        onPress(e);
}
void Canvas::mouseMoveEvent(QMouseEvent *e) {
    if (onMove)
        onMove(e);
}
void Canvas::mouseReleaseEvent(QMouseEvent *e) {
    if (onRelease)
        onRelease(e);
}
void Canvas::mouseDoubleClickEvent(QMouseEvent *e) {
    if (onDouble)
        onDouble(e);
    else if (onPress)
        onPress(e);
}
void Canvas::wheelEvent(QWheelEvent *e) {
    if (onWheel)
        onWheel(e);
    else
        e->ignore();
}

bool Canvas::event(QEvent *e) {
    if (e->type() == QEvent::ToolTip && tip) {
        auto *h = static_cast<QHelpEvent *>(e);
        const QString t = tip(h->pos());
        if (t.isEmpty())
            QToolTip::hideText();
        else
            QToolTip::showText(h->globalPos(), t, this);
        return true;
    }
    return QWidget::event(e);
}

// ---------------------------------------------------------------- needle

Canvas *needle(FxModel *model, std::function<double()> reading, const QString &caption, int width,
               QWidget *parent) {
    const int h = static_cast<int>(width * 0.52);
    auto ease = std::make_shared<Easer>();
    auto *cv = new Canvas(
        model, QSize(width, h),
        [ease, reading, caption, width, h](QPainter &p, const QRectF &rect, const Colors &c) {
            const double shown = ease->step(reading(), 0.12);
            p.save();
            QPainterPath clip;
            clip.addRoundedRect(rect.adjusted(0.5, 0.5, -0.5, -0.5), 5, 5);
            p.setClipPath(clip);
            p.fillRect(rect, mix(c.raised, c.accent, c.dark ? 0.10 : 0.18));
            QLinearGradient g(0, rect.top(), 0, rect.bottom());
            g.setColorAt(0, alpha(c.accent, 6));
            g.setColorAt(1, alpha(c.accent, c.dark ? 40 : 25));
            p.fillRect(rect, g);
            const QPointF pivot(rect.center().x(), rect.top() + h * 1.45);
            const double radius = h * 1.08;
            auto ang = [](double u) { return (-48.0 + u * 96.0 - 90.0) * M_PI / 180; };
            auto at = [&](double u, double r) { return pivot + QPointF(std::cos(ang(u)), std::sin(ang(u))) * r; };
            const double lo = -20, hi = 3, zero = needlePos(0, lo, hi);
            auto arc = [&](double from, double to, double r) {
                QPainterPath path;
                for (int k = 0; k <= 40; ++k) {
                    const QPointF q = at(from + (to - from) * k / 40.0, r);
                    k ? path.lineTo(q) : path.moveTo(q);
                }
                return path;
            };
            p.setBrush(Qt::NoBrush);
            p.setPen(QPen(c.dim, 1.5));
            p.drawPath(arc(0, zero, radius));
            p.setPen(QPen(c.meterHigh, 3));
            p.drawPath(arc(zero, 1, radius));
            p.setFont(px(p.font(), 9));
            for (double m : {-20.0, -10.0, -7.0, -5.0, -3.0, -2.0, -1.0, 0.0, 1.0, 2.0, 3.0}) {
                const double u = needlePos(m, lo, hi);
                const QColor col = m > 0 ? c.meterHigh : c.text;
                p.setPen(QPen(col, 1));
                p.drawLine(at(u, radius), at(u, radius + 6));
                if ((m != -1 && m != -2) || width > 220)
                    text(p, at(u, radius + 13), Qt::AlignCenter,
                         m > 0 ? QStringLiteral("+%1").arg(m) : QString::number(m));
            }
            const double u = needlePos(shown, lo, hi);
            const QPointF tip = at(u, radius + 3);
            const QPointF start = pivot + (tip - pivot) * 0.55;
            p.setPen(QPen(QColor(0, 0, 0, 70), 2));
            p.drawLine(start + QPointF(1, 1.5), tip + QPointF(1, 1.5));
            p.setPen(QPen(c.text, 1.6));
            p.drawLine(start, tip);
            const QRectF hood(rect.left(), rect.bottom() - 14, rect.width(), 14);
            p.fillRect(hood, mix(c.raised, c.background, 0.5));
            p.setPen(c.dim);
            p.drawText(hood, Qt::AlignCenter, caption);
            p.restore();
            p.setPen(QPen(alpha(c.border, 230), 1));
            p.setBrush(Qt::NoBrush);
            p.drawRoundedRect(rect.adjusted(0.5, 0.5, -0.5, -0.5), 5, 5);
        },
        parent);
    cv->moving = [ease, reading] { return !ease->settled(reading()); };
    return cv;
}

// ---------------------------------------------------------------- level bar

Canvas *levelBar(FxModel *model, bool out, int height, QWidget *parent) {
    auto *cv = new Canvas(
        model, QSize(26, height + 28),
        [model, out, height](QPainter &p, const QRectF &, const Colors &c) {
            const float v = out ? model->levelOut() : model->levelIn();
            const QRectF r(2, 0, 16, height);
            p.setBrush(c.well);
            p.setPen(Qt::NoPen);
            p.drawRoundedRect(r, 2, 2);
            const double db = FxModel::db(v);
            const double f = std::clamp((db + 60) / 60, 0.0, 1.0);
            if (f > 0) {
                const QRectF lit(r.left() + 2, r.bottom() - r.height() * f, r.width() - 4, r.height() * f - 1);
                const QColor top = db > -6 ? c.meterHigh : db > -18 ? c.meterMid : c.meterLow;
                QLinearGradient g(0, lit.top(), 0, lit.bottom());
                g.setColorAt(0, top);
                g.setColorAt(1, c.meterLow);
                p.fillRect(lit, g);
            }
            p.setPen(QPen(alpha(c.dim, 140), 1));
            for (double mark : {0.0, -6.0, -12.0, -24.0, -48.0}) {
                const double y = r.bottom() - r.height() * (mark + 60) / 60;
                p.drawLine(QPointF(r.right(), y), QPointF(r.right() + 3, y));
            }
            p.setBrush(Qt::NoBrush);
            p.setPen(QPen(alpha(c.border, 220), 1));
            p.drawRoundedRect(r, 2, 2);
            p.setFont(px(p.font(), 9));
            p.setPen(c.dim);
            text(p, QPointF(r.left(), r.bottom() + 2), Qt::AlignLeft | Qt::AlignTop, out ? "OUT" : "IN");
            QFont mono = QFontDatabase::systemFont(QFontDatabase::FixedFont);
            mono.setPixelSize(9);
            p.setFont(mono);
            p.setPen(c.accent);
            text(p, QPointF(r.left(), r.bottom() + 14), Qt::AlignLeft | Qt::AlignTop,
                 db <= -89 ? QStringLiteral("-∞") : QString::number(db, 'f', 0));
        },
        parent);
    cv->setToolTip(out ? QObject::tr("The rack's output (dBFS)") : QObject::tr("The rack's input (dBFS)"));
    return cv;
}

// ---------------------------------------------------------------- transfer

Canvas *transfer(FxModel *model, int size, std::function<double(double)> curveFn, std::function<double()> threshold,
                 QWidget *parent) {
    return new Canvas(
        model, QSize(size + 2, size + 2),
        [model, curveFn, threshold](QPainter &p, const QRectF &area, const Colors &c) {
            const QRectF rect = area.adjusted(1, 1, -1, -1);
            backdrop(p, rect, c);
            const double lo = -60, hi = 0;
            auto x = [&](double db) { return rect.left() + rect.width() * std::clamp((db - lo) / (hi - lo), 0.0, 1.0); };
            auto y = [&](double db) {
                return rect.bottom() - rect.height() * std::clamp((db - lo) / (hi - lo), 0.0, 1.0);
            };
            p.setPen(QPen(alpha(c.grid, 70), 1));
            for (double g : {-48.0, -36.0, -24.0, -12.0}) {
                p.drawLine(QPointF(x(g), rect.top()), QPointF(x(g), rect.bottom()));
                p.drawLine(QPointF(rect.left(), y(g)), QPointF(rect.right(), y(g)));
            }
            p.setPen(QPen(alpha(c.dim, 70), 1));
            p.drawLine(QPointF(x(lo), y(lo)), QPointF(x(hi), y(hi)));
            if (threshold) {
                const double t = threshold();
                if (!std::isnan(t)) {
                    p.setPen(QPen(alpha(c.accentAlt, 150), 1));
                    p.drawLine(QPointF(x(t), rect.top()), QPointF(x(t), rect.bottom()));
                }
            }
            QPainterPath line;
            for (int k = 0; k <= 60; ++k) {
                const double i = lo + k;
                const QPointF q(x(i), y(curveFn(i)));
                k ? line.lineTo(q) : line.moveTo(q);
            }
            p.save();
            p.setClipRect(rect);
            p.setBrush(Qt::NoBrush);
            if (c.dark) {
                p.setPen(QPen(alpha(c.accent, 35), 5));
                p.drawPath(line);
            }
            p.setPen(QPen(c.accent, 2));
            p.drawPath(line);
            const double in = FxModel::db(model->levelIn());
            if (model->playing && model->hasLevels() && in > lo) {
                p.setPen(Qt::NoPen);
                p.setBrush(c.text);
                p.drawEllipse(QPointF(x(in), y(curveFn(in))), 4, 4);
            }
            p.restore();
            p.setFont(px(p.font(), 9));
            p.setPen(c.dim);
            text(p, rect.topLeft() + QPointF(4, 3), Qt::AlignLeft | Qt::AlignTop, "out");
            text(p, rect.bottomRight() - QPointF(4, 3), Qt::AlignRight | Qt::AlignBottom, "in");
        },
        parent);
}

// ---------------------------------------------------------------- VFader

VFader::VFader(double lo, double hi, double def, QSize size, QColor lit, QWidget *parent)
    : QWidget(parent), m_lo(lo), m_hi(hi), m_def(def), m_v(def), m_size(size), m_lit(lit) {
    setFixedSize(size);
    setCursor(Qt::SizeVerCursor);
}

VFader *VFader::bound(FxModel *model, const QString &key, QSize size, QColor lit, QWidget *parent) {
    const int k = model->k(key);
    if (k < 0)
        return nullptr;
    const FxCtl c = model->ctls()[k];
    auto *f = new VFader(c.min, c.max, c.def, size, lit, parent);
    f->setObjectName(QStringLiteral("Fader:") + c.key);
    f->setToolTip(c.name);
    f->setValue(model->values()[k]);
    QObject::connect(f, &VFader::edited, model, [model, k](double v, bool final) { model->setAt(k, v, final); });
    QObject::connect(model, &FxModel::edited, f, [model, k, f](int which, bool) {
        if (which == k || which < 0)
            f->setValue(model->values()[k]);
    });
    return f;
}

void VFader::setValue(double v) {
    if (v != m_v) {
        m_v = v;
        update();
    }
}

void VFader::paintEvent(QPaintEvent *) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const Colors c = Colors::of(palette());
    const QColor lit = m_lit.isValid() ? m_lit : c.accent;
    const QRectF rect(0, 0, width(), height());
    const QRectF travel = rect.adjusted(0, 5, 0, -5);
    const double span = std::max(m_hi - m_lo, 1e-9);
    auto y = [&](double v) { return travel.bottom() - travel.height() * (v - m_lo) / span; };
    const QRectF groove(rect.center().x() - 2, travel.top() - 2, 4, travel.height() + 4);
    p.setBrush(c.well);
    p.setPen(QPen(alpha(c.border, 200), 1));
    p.drawRoundedRect(groove, 2, 2);
    const double ya = y(m_def), yb = y(m_v);
    if (std::abs(ya - yb) > 0.5) {
        p.setPen(Qt::NoPen);
        p.setBrush(lit);
        p.drawRoundedRect(QRectF(groove.left() + 1, std::min(ya, yb), groove.width() - 2, std::abs(ya - yb)), 1, 1);
    }
    const bool hot = underMouse() || m_drag;
    const QRectF cap(1, yb - 4.5, width() - 2, 9);
    p.setPen(Qt::NoPen);
    p.setBrush(QColor(0, 0, 0, 80));
    p.drawRoundedRect(cap.translated(0, 1.5), 2, 2);
    p.setBrush(mix(c.raised, c.text, hot ? 0.30 : 0.18));
    p.setPen(QPen(alpha(c.border, 230), 1));
    p.drawRoundedRect(cap, 2, 2);
    p.setPen(QPen(lit, 1.5));
    p.drawLine(QPointF(cap.left() + 3, cap.center().y()), QPointF(cap.right() - 3, cap.center().y()));
}

void VFader::mousePressEvent(QMouseEvent *e) {
    if (e->button() == Qt::LeftButton) {
        m_drag = true;
        m_lastY = e->position().y();
    }
}

void VFader::mouseMoveEvent(QMouseEvent *e) {
    if (!m_drag)
        return;
    const double dy = (e->position().y() - m_lastY) * ((e->modifiers() & Qt::ShiftModifier) ? 0.1 : 1.0);
    m_lastY = e->position().y();
    const double v = std::clamp(m_v - dy / std::max(1, height() - 10) * (m_hi - m_lo), m_lo, m_hi);
    if (v != m_v) {
        setValue(v);
        Q_EMIT edited(v, false);
    }
}

void VFader::mouseReleaseEvent(QMouseEvent *) {
    if (m_drag) {
        m_drag = false;
        Q_EMIT edited(m_v, true);
    }
}

void VFader::mouseDoubleClickEvent(QMouseEvent *) {
    m_drag = false;
    setValue(m_def);
    Q_EMIT edited(m_def, true);
}

void VFader::wheelEvent(QWheelEvent *e) {
    const int dy = e->angleDelta().y();
    e->accept();
    if (dy == 0)
        return;
    const double v = std::clamp(m_v + (dy > 0 ? 1 : -1) * (m_hi - m_lo) / 100, m_lo, m_hi);
    if (v != m_v) {
        setValue(v);
        Q_EMIT edited(v, true);
    }
}

// ---------------------------------------------------------------- rows

QWidget *cells(const QList<QWidget *> &widgets, QWidget *parent, int cellWidth) {
    auto *row = new QWidget(parent);
    auto *h = new QHBoxLayout(row);
    h->setContentsMargins(0, 0, 0, 0);
    h->setSpacing(0);
    for (QWidget *w : widgets) {
        auto *cell = new QWidget(row);
        if (cellWidth > 0)
            cell->setMinimumWidth(cellWidth);
        auto *ch = new QHBoxLayout(cell);
        ch->setContentsMargins(0, 0, 0, 0);
        if (w) {
            w->setParent(cell);
            ch->addWidget(w, 0, Qt::AlignCenter);
        }
        h->addWidget(cell, 1);
    }
    return row;
}

QWidget *hero(QWidget *left, QWidget *middle, QWidget *right, QWidget *parent, int side) {
    auto *row = new QWidget(parent);
    auto *h = new QHBoxLayout(row);
    h->setContentsMargins(0, 0, 0, 0);
    h->setSpacing(0);
    auto put = [&](QWidget *w, int width) {
        auto *cell = new QWidget(row);
        if (width > 0)
            cell->setMinimumWidth(width);
        auto *ch = new QHBoxLayout(cell);
        ch->setContentsMargins(0, 0, 0, 0);
        if (w) {
            w->setParent(cell);
            ch->addWidget(w, 0, Qt::AlignCenter);
        }
        h->addWidget(cell, width > 0 ? 0 : 1);
    };
    put(left, side);
    put(middle, 0);
    put(right, side);
    return row;
}

QWidget *centredRow(const QList<QWidget *> &widgets, QWidget *parent, int spacing) {
    auto *row = new QWidget(parent);
    auto *h = new QHBoxLayout(row);
    h->setContentsMargins(0, 0, 0, 0);
    h->setSpacing(spacing);
    h->addStretch(1);
    for (QWidget *w : widgets)
        if (w) {
            w->setParent(row);
            h->addWidget(w, 0, Qt::AlignVCenter);
        }
    h->addStretch(1);
    return row;
}

QWidget *groupRow(const QList<QWidget *> &groups, const QList<int> &weights, QWidget *parent) {
    auto *row = new QWidget(parent);
    auto *h = new QHBoxLayout(row);
    h->setContentsMargins(0, 0, 0, 0);
    h->setSpacing(kGap);
    for (int i = 0; i < groups.size(); ++i) {
        groups[i]->setParent(row);
        h->addWidget(groups[i], weights.value(i, 1));
    }
    return row;
}

} // namespace Fx
