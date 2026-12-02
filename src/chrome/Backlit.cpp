// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.
// After AudiForm 2's app/src/backlit.rs and hud::transport_button,
// © The Audiform2 contributors, GPL-3.0-or-later.
#include "chrome/Backlit.h"

#include "Theme.h"

#include <QEvent>
#include <QLinearGradient>
#include <QPainter>
#include <QPainterPath>
#include <QToolButton>

#include <algorithm>

namespace Backlit {
namespace {

// A colour's brightness scaled by `k`.
QColor shade(const QColor &c, double k) {
    auto f = [k](int v) { return std::clamp(int(std::lround(v * k)), 0, 255); };
    return QColor(f(c.red()), f(c.green()), f(c.blue()));
}

QColor tint() {
    const QColor a = Theme::instance()->lookColor("accent");
    return a.isValid() ? a : QColor(255, 181, 71);
}

void gradient(QPainter &p, const QRectF &r, const QColor &top, const QColor &bottom, double radius) {
    QLinearGradient g(r.topLeft(), r.bottomLeft());
    g.setColorAt(0, top);
    g.setColorAt(1, bottom);
    p.setPen(Qt::NoPen);
    p.setBrush(g);
    p.drawRoundedRect(r, radius, radius);
}

// Paints the adopted transport buttons as caps while the chrome is on.
class Painter : public QObject {
public:
    static Painter *instance() {
        static auto *p = new Painter;
        return p;
    }
    bool eventFilter(QObject *o, QEvent *e) override {
        if (e->type() != QEvent::Paint || !on())
            return false;
        auto *b = qobject_cast<QToolButton *>(o);
        if (!b)
            return false;
        QPainter p(b);
        p.setRenderHint(QPainter::Antialiasing);
        const QColor col = Theme::instance()->lookColor(b->property("af2BacklitKey").toByteArray().constData());
        const bool down = b->isDown();
        const bool lit = (b->isChecked() || down) && b->isEnabled();
        // Room round the cap for the light it throws.
        const QRectF rect = QRectF(b->rect()).adjusted(2.5, 2.5, -2.5, -2.5);
        QPointF at;
        const QColor legend = paintCap(p, rect, lit ? (col.isValid() ? col : tint()) : QColor(),
                                       b->underMouse() ? 1.0 : 0.0, down, tint(), &at);
        const QSize is = b->iconSize();
        const qreal dpr = b->devicePixelRatioF();
        QPixmap pm = b->icon().pixmap(is, dpr, QIcon::Normal, QIcon::Off);
        if (!pm.isNull()) {
            {
                QPainter t(&pm);
                t.setCompositionMode(QPainter::CompositionMode_SourceIn);
                t.fillRect(pm.rect(), b->isEnabled() ? legend : shade(legend, 0.6));
            }
            const QSizeF s = QSizeF(pm.size()) / pm.devicePixelRatio();
            p.drawPixmap(QPointF(at.x() - s.width() / 2, at.y() - s.height() / 2), pm);
        } else {
            p.setPen(legend);
            p.drawText(rect, Qt::AlignCenter, b->text());
        }
        return true;
    }
};

} // namespace

bool on() { return Theme::instance()->lookString("chrome") == QLatin1String("backlit"); }

QColor paintCap(QPainter &p, const QRectF &rect, const QColor &lit, double hover, bool down, const QColor &tint,
                QPointF *centre) {
    p.save();
    p.setPen(Qt::NoPen);
    const QPointF push(0, down ? 1 : 0);
    // The light it throws around itself.
    if (lit.isValid()) {
        for (auto [grow, a] : {std::pair{3.0, 18}, std::pair{2.0, 34}, std::pair{1.0, 60}}) {
            QColor c = lit;
            c.setAlpha(a);
            p.setBrush(c);
            const QRectF g = rect.adjusted(-grow, -grow, grow, grow);
            p.drawRoundedRect(g, 4 + grow, 4 + grow);
        }
    }
    // The bezel the cap sits in.
    p.setBrush(QColor(10, 9, 8));
    p.drawRoundedRect(rect, 3, 3);
    const QRectF cap = rect.adjusted(2, 2, -2, -2).translated(push);
    if (lit.isValid()) {
        // Lit from behind: bright in the middle, deeper at the rim.
        gradient(p, cap, shade(lit, 1.08), shade(lit, 0.78), 2);
        const QRectF core = cap.adjusted(cap.width() * 0.18, cap.height() * 0.22, -cap.width() * 0.18,
                                         -cap.height() * 0.22);
        p.setBrush(QColor(255, 246, 220, 70));
        p.drawRoundedRect(core, 3, 3);
    } else {
        // Smoky plastic, the lamp behind it off (or barely warm).
        const double k = 0.20 + 0.10 * hover;
        gradient(p, cap, shade(tint, k + 0.06), shade(tint, k - 0.04), 2);
    }
    // The gloss across the top of the plastic, and its moulded edge.
    const QRectF gloss(cap.left() + 1, cap.top() + 1, cap.width() - 2, cap.height() * 0.42 - 1);
    gradient(p, gloss, QColor(255, 255, 255, lit.isValid() ? 70 : 34), QColor(255, 255, 255, 4), 1.5);
    p.setBrush(Qt::NoBrush);
    p.setPen(QPen(QColor(0, 0, 0, 140), 1));
    p.drawRoundedRect(cap.adjusted(0.5, 0.5, -0.5, -0.5), 2, 2);
    p.restore();
    if (centre)
        *centre = cap.center();
    // The legend lit through: darker than the glowing cap.
    return lit.isValid() ? shade(lit, 0.32) : shade(tint, 0.8 + 0.2 * hover);
}

QString styleSheet() {
    if (!on())
        return {};
    const QColor t = tint();
    auto n = [&](double k) { return shade(t, k).name(); };
    return QStringLiteral(R"(
QPushButton, QToolButton#Flat, QFrame#TransportBar QToolButton, QToolButton#HeadKey, QToolButton#RackPower {
    background: qlineargradient(x1:0, y1:0, x2:0, y2:1, stop:0 %1, stop:1 %2);
    border: 1px solid #0a0908; border-radius: 3px;
}
QPushButton:hover, QToolButton#Flat:hover, QFrame#TransportBar QToolButton:hover, QToolButton#HeadKey:hover {
    background: %3; border-color: %4;
}
QPushButton:pressed, QToolButton#Flat:pressed, QFrame#TransportBar QToolButton:pressed, QToolButton#HeadKey:pressed {
    background: %5; border-color: #0a0908; color: %6;
}
QPushButton:checked, QFrame#TransportBar QToolButton:checked, QToolButton#HeadKey:checked, QToolButton#RackPower:checked {
    background: %7; border-color: %8; color: %8;
}
)")
        .arg(n(0.26), n(0.18), n(0.34), n(0.6), n(1.0), n(0.3), n(0.85), n(0.25));
}

void adopt(QWidget *button, const char *litKey) {
    button->setProperty("af2BacklitKey", QByteArray(litKey));
    button->setAttribute(Qt::WA_Hover);
    button->installEventFilter(Painter::instance());
}

} // namespace Backlit
