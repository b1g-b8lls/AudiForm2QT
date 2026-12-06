// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.
// Adapted from AudiForm 2's app/src/marker.rs (and hud.rs's marker
// transport and mode buttons), © The Audiform2 contributors,
// GPL-3.0-or-later.
#include "chrome/Marker.h"

#include "Theme.h"

#include <QAbstractButton>
#include <QAction>
#include <QApplication>
#include <QEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPushButton>
#include <QRegularExpression>
#include <QToolButton>
#include <QWidget>
#include <array>
#include <cmath>

namespace MarkerChrome {
namespace {

float hash(quint32 a) {
    quint32 x = a * 0x9E3779B9u ^ 0x85EBCA6Bu;
    x ^= x >> 15;
    x *= 0x2C1B3C6Du;
    x ^= x >> 12;
    return float(x & 0xFFFF) / 65535.0f;
}

quint32 seedOf(const QRectF &r) {
    return quint32(qint32(r.left())) * 73856093u ^ quint32(qint32(r.top())) * 19349663u;
}

QColor mix(const QColor &a, const QColor &b, double t) {
    auto f = [t](int x, int y) { return int(std::lround(x + (y - x) * t)); };
    return QColor(f(a.red(), b.red()), f(a.green(), b.green()), f(a.blue(), b.blue()));
}

// The box's corners, each a little off.
std::array<QPointF, 4> corners(const QRectF &r, quint32 s) {
    auto j = [s](quint32 k) { return (hash(s + k) - 0.5) * 2.4; };
    return {QPointF(r.left() + j(1), r.top() + j(2)), QPointF(r.right() + j(3), r.top() + j(4)),
            QPointF(r.right() + j(5), r.bottom() + j(6)), QPointF(r.left() + j(7), r.bottom() + j(8))};
}

// One hand-drawn line from `a` to `b`: a felt-tip stroke that swells and
// thins, and runs a little past each end.
void penLine(QPainter &p, QPointF a, QPointF b, double w, const QColor &col, quint32 s) {
    const QPointF d = b - a;
    const double len = std::max(1.0, std::hypot(d.x(), d.y()));
    const QPointF dir = d / len, n(-dir.y(), dir.x());
    const double over = 1.5 + hash(s) * 2.0;
    const int steps = std::clamp(int(len / 3.0), 4, 60);
    const double ph = hash(s + 9) * 6.28;
    const double bow = (hash(s + 5) - 0.5) * 1.6;
    QPointF prev;
    double prevW = 0;
    for (int i = 0; i <= steps; ++i) {
        const double t = double(i) / steps;
        const double along = -over + t * (len + 2.0 * over);
        const double sway = std::sin(t * M_PI) * bow;
        const QPointF pt = a + dir * along + n * sway;
        const double wt = w * (0.75 + 0.35 * std::abs(std::sin(t * 5.0 + ph))) *
                          (0.55 + 0.45 * std::max(0.35, std::sin(t * M_PI)));
        if (i > 0) {
            p.setPen(QPen(col, (prevW + wt) * 0.5, Qt::SolidLine, Qt::RoundCap));
            p.drawLine(prev, pt);
        }
        prev = pt;
        prevW = wt;
    }
}

QColor themed(const char *key, QPalette::ColorRole role) {
    const QColor c = Theme::instance()->lookColor(key);
    return c.isValid() ? c : QApplication::palette().color(role);
}

QColor paper() {
    const QColor m = Theme::instance()->lookColor("meander_bg");
    return m.isValid() ? m : themed("panel", QPalette::Window);
}

// Paints push buttons and boxed tool buttons as pen boxes while the
// chrome is on (upstream's sketch_frame redraws every box egui drew with
// the theme's ink edge, and the transport and mode switch draw their own).
class Painter : public QObject {
public:
    static void ensure() {
        static Painter *p = [] {
            auto *x = new Painter;
            qApp->installEventFilter(x);
            return x;
        }();
        Q_UNUSED(p);
    }

    bool eventFilter(QObject *o, QEvent *e) override {
        if (e->type() != QEvent::Paint || !o->isWidgetType())
            return false;
        auto *b = qobject_cast<QAbstractButton *>(o);
        if (!b || !on())
            return false;
        auto *tb = qobject_cast<QToolButton *>(b);
        const bool push = qobject_cast<QPushButton *>(b) != nullptr;
        const bool transport = b->property("af2BacklitKey").isValid();
        const bool mode = b->objectName().startsWith(QLatin1String("Mode"));
        if (!push && !(tb && (transport || mode || (b->isChecked() && b->isEnabled()))))
            return false;
        if (tb && tb->autoRaise() && !transport && !mode && !b->isChecked())
            return false;
        paintButton(b, tb, transport, mode);
        return true;
    }

    static void paintButton(QAbstractButton *b, QToolButton *tb, bool transport, bool mode) {
        QPainter p(b);
        p.setRenderHint(QPainter::Antialiasing);
        const bool down = b->isDown();
        const bool lit = (b->isChecked() || down) && b->isEnabled();
        const QColor ink = themed("border", QPalette::Mid);
        const QColor panel = themed("panel", QPalette::Window);
        const QColor accent = themed("accent", QPalette::Highlight);
        const QColor text = themed("text", QPalette::WindowText);
        QColor fill;
        if (lit) {
            fill = accent;
            if (transport) {
                const QColor own = Theme::instance()->lookColor(b->property("af2BacklitKey").toByteArray().constData());
                if (own.isValid())
                    fill = own;
            }
        }
        const QRectF r = QRectF(b->rect()).adjusted(2.5, 2.5, -2.5, -2.5);
        penBox(p, r, fill, panel, ink, b->underMouse() ? 1.0 : 0.0);
        // The label: paper on the coloured-in box, else the theme's text
        // (the record button in its own colour).
        QColor label = lit ? paper() : text;
        if (!lit && transport && b->property("af2BacklitKey").toByteArray() == "accent_alt") {
            const QColor rec = Theme::instance()->lookColor("accent_alt");
            if (rec.isValid())
                label = rec;
        }
        if (!b->isEnabled())
            label = mix(label, panel, 0.55);
        const QIcon icon = b->icon();
        const bool iconOnly = !icon.isNull() && (!tb || tb->toolButtonStyle() == Qt::ToolButtonIconOnly ||
                                                 b->text().isEmpty());
        if (iconOnly) {
            const QSize is = b->iconSize();
            QPixmap pm = icon.pixmap(is, b->devicePixelRatioF());
            {
                QPainter t(&pm);
                t.setCompositionMode(QPainter::CompositionMode_SourceIn);
                t.fillRect(pm.rect(), label);
            }
            const QSizeF s = QSizeF(pm.size()) / pm.devicePixelRatio();
            p.drawPixmap(QPointF(r.center().x() - s.width() / 2, r.center().y() - s.height() / 2), pm);
            return;
        }
        QString t = b->text();
        t.remove(QRegularExpression(QStringLiteral("&(?!&)")));
        QFont f = b->font();
        if (mode) {
            // Hand-lettered capitals, spaced (upstream's mode switch).
            t = t.toUpper();
            f.setLetterSpacing(QFont::AbsoluteSpacing, 1.5);
        }
        p.setFont(f);
        p.setPen(label);
        p.drawText(r, Qt::AlignCenter, t);
    }
};

} // namespace

bool on() { return Theme::instance()->lookString("chrome") == QLatin1String("marker"); }

void penBox(QPainter &p, const QRectF &rect, const QColor &fill, const QColor &paperCol, const QColor &inkCol,
            double hover) {
    p.save();
    const quint32 s = seedOf(rect);
    const auto k = corners(rect, s);
    const QColor base = fill.isValid() ? mix(fill, paperCol, 0.08 * hover) : mix(paperCol, inkCol, 0.06 * hover);
    QPolygonF poly;
    for (const QPointF &c : k)
        poly << c;
    p.setPen(Qt::NoPen);
    p.setBrush(base);
    p.drawPolygon(poly);
    // Coloured in with diagonal strokes, a shade apart, inside the box.
    if (fill.isValid()) {
        p.save();
        p.setClipRect(rect.adjusted(1, 1, -1, -1), Qt::IntersectClip);
        const QColor dark = mix(fill, Qt::black, 0.16), lite = mix(fill, Qt::white, 0.14);
        double x = rect.left() - rect.height();
        quint32 i = 0;
        while (x < rect.right()) {
            QColor c = hash(s + 100 + i) > 0.5 ? dark : lite;
            c.setAlpha(24);
            p.setPen(QPen(c, 1.2 + hash(s + 200 + i) * 1.0));
            p.drawLine(QPointF(x, rect.bottom() + 1), QPointF(x + rect.height() * 0.9, rect.top() - 1));
            x += 2.4 + hash(s + 300 + i) * 2.0;
            ++i;
        }
        p.restore();
    }
    for (quint32 e = 0; e < 4; ++e)
        penLine(p, k[e], k[(e + 1) % 4], 1.7, inkCol, s + e * 17);
    p.restore();
}

QString styleSheet() {
    if (!on())
        return {};
    Painter::ensure();
    const QColor ink = themed("border", QPalette::Mid);
    const QColor panel = themed("panel", QPalette::Window);
    const QColor raised = themed("panel_raised", QPalette::Button);
    const QColor accent = themed("accent", QPalette::Highlight);
    auto n = [](const QColor &c) { return c.name(); };
    // Paper widgets with an ink edge; chosen ones in the accent with
    // paper-yellow text.
    return QStringLiteral(R"(
QLineEdit, QComboBox, QSpinBox, QDoubleSpinBox, QGroupBox, QFrame#PluginFaceFrame {
    background: %1; border: 1px solid %2; border-radius: 0;
}
QLineEdit:hover, QComboBox:hover, QSpinBox:hover, QDoubleSpinBox:hover { background: %3; }
QPushButton, QToolButton#Flat, QFrame#TransportBar QToolButton, QToolButton#ModeButton {
    background: transparent; border: none; border-radius: 0; padding: 4px 10px;
}
QTabBar::tab:selected, QToolButton#RackTab:checked { background: %4; color: %5; border-radius: 0; }
QAbstractItemView { selection-background-color: %4; selection-color: %5; }
QMenu::item:selected { background: %4; color: %5; }
)")
        .arg(n(panel), n(ink), n(mix(panel, raised, 0.18)), n(accent), n(paper()));
}

} // namespace MarkerChrome
