// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.
#include "Chrome.h"
#include "chrome/Hud.h" // the glass panels
#include "chrome/Skin.h" // the skin's bevels and bars
#include "chrome/Backlit.h" // retro: backlit buttons
#include "chrome/Retro.h" // retro: the win95 chrome
#include "chrome/Marker.h" // --- chrome: felt-tip pen buttons (upstream marker.rs)
#include "Theme.h"

#include <QApplication>
#include <QDockWidget>
#include <QTabWidget>
#include <QEvent>
#include <QHBoxLayout>
#include <QHash>
#include <QIconEngine>
#include <QLabel>
#include <QMainWindow>
#include <QPainter>
#include <QPainterPath>
#include <QPointer>
#include <QSet>
#include <QTabBar>
#include <QTimer>
#include <QToolButton>

#include <array>
#include <cmath>

namespace Chrome {
namespace {

QColor mix(const QColor &a, const QColor &b, double t) {
    return QColor::fromRgbF(a.redF() + (b.redF() - a.redF()) * t, a.greenF() + (b.greenF() - a.greenF()) * t,
                            a.blueF() + (b.blueF() - a.blueF()) * t);
}

// A zoom button's picture in a 24 x 16 box, as upstream's zoom_glyph
// (ui.rs): a magnifier (with + or − in it), and beside or over it what it
// zooms: an up-down arrow for the amplitude, a left-right one for time,
// corners for the whole, braces for the selection, lanes for the track
// heights.
void drawZoom(QPainter &p, Glyph z, const QColor &col) {
    const QPointF c(12, 8);
    const QPen thin(col, 1.3, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin);
    p.setPen(thin);
    p.setBrush(Qt::NoBrush);
    auto arrow = [&](QPointF a, QPointF b) {
        p.drawLine(a, b);
        QPointF d = b - a;
        const double len = std::hypot(d.x(), d.y());
        d = d / len * 3.0;
        const QPointF n(-d.y(), d.x());
        for (const auto &[tip, back] : {std::pair{b, -d}, std::pair{a, d}}) {
            p.drawLine(tip, tip + back + n);
            p.drawLine(tip, tip + back - n);
        }
    };
    QPointF lens = c;
    int sign = 0; // 1 plus, -1 minus, 0 none
    switch (z) {
    case Glyph::ZoomAmpIn: case Glyph::ZoomTracksIn: lens = c + QPointF(3, 0); sign = 1; break;
    case Glyph::ZoomAmpOut: case Glyph::ZoomTracksOut: lens = c + QPointF(3, 0); sign = -1; break;
    case Glyph::ZoomTimeIn: lens = c + QPointF(0, 3); sign = 1; break;
    case Glyph::ZoomTimeOut: lens = c + QPointF(0, 3); sign = -1; break;
    default: break;
    }
    const double r = 4.2;
    p.drawEllipse(lens, r, r);
    const QPointF h0 = lens + QPointF(r, r) * M_SQRT1_2;
    p.setPen(QPen(col, 2.0, Qt::SolidLine, Qt::RoundCap));
    p.drawLine(h0, h0 + QPointF(3.2, 3.2));
    p.setPen(thin);
    if (sign != 0) {
        p.drawLine(lens - QPointF(2.2, 0), lens + QPointF(2.2, 0));
        if (sign > 0)
            p.drawLine(lens - QPointF(0, 2.2), lens + QPointF(0, 2.2));
    }
    switch (z) {
    case Glyph::ZoomAmpIn: case Glyph::ZoomAmpOut:
        arrow(c + QPointF(-7, -7), c + QPointF(-7, 7));
        break;
    case Glyph::ZoomTimeIn: case Glyph::ZoomTimeOut:
        arrow(c + QPointF(-8, -6.5), c + QPointF(8, -6.5));
        break;
    case Glyph::ZoomTracksIn: case Glyph::ZoomTracksOut:
        for (double y : {-5.0, 0.0, 5.0})
            p.drawLine(c + QPointF(-10, y), c + QPointF(-4, y));
        break;
    case Glyph::ZoomOutFull:
        // Four corners pointing out.
        for (const auto &[sx, sy] : {std::pair{-1.0, -1.0}, std::pair{1.0, -1.0}, std::pair{-1.0, 1.0}, std::pair{1.0, 1.0}}) {
            const QPointF k = c + QPointF(10 * sx, 7 * sy);
            p.drawLine(k, k - QPointF(3.5 * sx, 0));
            p.drawLine(k, k - QPointF(0, 3.5 * sy));
        }
        break;
    case Glyph::ZoomToSelection:
        // Braces either side: tips toward the lens, points away.
        for (double sx : {-1.0, 1.0}) {
            const double x = c.x() + 10 * sx, tip = x - 2 * sx, point = x + 1.5 * sx;
            p.drawPolyline(QPolygonF({QPointF(tip, c.y() - 7), QPointF(x, c.y() - 5), QPointF(x, c.y() - 1.5),
                                      QPointF(point, c.y()), QPointF(x, c.y() + 1.5), QPointF(x, c.y() + 5),
                                      QPointF(tip, c.y() + 7)}));
        }
        break;
    default:
        break;
    }
}

// Draws glyph `g` in a 16 x 16 box.
void drawGlyph(QPainter &p, Glyph g, const QColor &c) {
    if (isWide(g)) {
        drawZoom(p, g, c);
        return;
    }
    QPen pen(c, 1.4, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin);
    p.setPen(pen);
    p.setBrush(Qt::NoBrush);
    auto fill = [&](const QPolygonF &poly) {
        p.setPen(Qt::NoPen);
        p.setBrush(c);
        p.drawPolygon(poly);
        p.setBrush(Qt::NoBrush);
        p.setPen(pen);
    };
    auto arrowHead = [&](QPointF tip, double angleDeg, double size = 3.2) {
        const double a = angleDeg * M_PI / 180.0;
        const QPointF back(-std::cos(a) * size, std::sin(a) * size);
        const QPointF side(std::sin(a) * size * 0.75, std::cos(a) * size * 0.75);
        fill(QPolygonF({tip, tip + back + side, tip + back - side}));
    };
    switch (g) {
    case Glyph::Stop:
        fill(QPolygonF(QRectF(4, 4, 8, 8)));
        break;
    case Glyph::Play:
        fill(QPolygonF({QPointF(5, 3), QPointF(13, 8), QPointF(5, 13)}));
        break;
    case Glyph::Pause:
        fill(QPolygonF(QRectF(4, 3.5, 3, 9)));
        fill(QPolygonF(QRectF(9, 3.5, 3, 9)));
        break;
    case Glyph::ToStart:
        fill(QPolygonF(QRectF(3, 4, 2, 8)));
        fill(QPolygonF({QPointF(13, 4), QPointF(6, 8), QPointF(13, 12)}));
        break;
    case Glyph::ToEnd:
        fill(QPolygonF(QRectF(11, 4, 2, 8)));
        fill(QPolygonF({QPointF(3, 4), QPointF(10, 8), QPointF(3, 12)}));
        break;
    case Glyph::Rewind:
        fill(QPolygonF({QPointF(8, 4), QPointF(2.5, 8), QPointF(8, 12)}));
        fill(QPolygonF({QPointF(13.5, 4), QPointF(8, 8), QPointF(13.5, 12)}));
        break;
    case Glyph::Forward:
        fill(QPolygonF({QPointF(2.5, 4), QPointF(8, 8), QPointF(2.5, 12)}));
        fill(QPolygonF({QPointF(8, 4), QPointF(13.5, 8), QPointF(8, 12)}));
        break;
    case Glyph::Record:
        p.setPen(Qt::NoPen);
        p.setBrush(c);
        p.drawEllipse(QPointF(8, 8), 4.6, 4.6);
        break;
    case Glyph::Down:
        fill(QPolygonF({QPointF(4.5, 6), QPointF(11.5, 6), QPointF(8, 10.5)}));
        break;
    case Glyph::Loop:
        p.drawArc(QRectF(3, 3, 10, 10), 60 * 16, 290 * 16);
        arrowHead(QPointF(10.6, 3.6), -20);
        break;
    case Glyph::Move:
        p.drawLine(QPointF(8, 2.5), QPointF(8, 13.5));
        p.drawLine(QPointF(2.5, 8), QPointF(13.5, 8));
        arrowHead(QPointF(8, 1.5), 90, 2.8);
        arrowHead(QPointF(8, 14.5), -90, 2.8);
        arrowHead(QPointF(1.5, 8), 180, 2.8);
        arrowHead(QPointF(14.5, 8), 0, 2.8);
        break;
    case Glyph::Razor:
        p.drawPolygon(QPolygonF({QPointF(2.5, 11), QPointF(11, 2.5), QPointF(13.5, 5), QPointF(5, 13.5)}));
        p.drawLine(QPointF(5.5, 10.5), QPointF(10.5, 5.5));
        break;
    case Glyph::IBeam:
        p.drawLine(QPointF(8, 3), QPointF(8, 13));
        p.drawLine(QPointF(5.5, 2.5), QPointF(10.5, 2.5));
        p.drawLine(QPointF(5.5, 13.5), QPointF(10.5, 13.5));
        break;
    case Glyph::Box: {
        QPen d = pen;
        d.setDashPattern({1.6, 1.4});
        d.setCapStyle(Qt::FlatCap);
        p.setPen(d);
        p.drawRect(QRectF(2.5, 3.5, 11, 9));
        p.setPen(pen);
        break;
    }
    case Glyph::Lasso:
        p.drawEllipse(QRectF(2.5, 2.5, 11, 7.5));
        p.drawLine(QPointF(5.5, 9.5), QPointF(4.5, 13.5));
        break;
    case Glyph::Brush: {
        p.drawLine(QPointF(13.5, 2.5), QPointF(7.5, 8.5));
        QPainterPath tip;
        tip.moveTo(7.8, 7.0);
        tip.cubicTo(5.0, 7.5, 5.5, 11.5, 2.5, 13.5);
        tip.cubicTo(6.5, 13.5, 9.5, 12.0, 9.2, 8.6);
        tip.closeSubpath();
        p.setBrush(c);
        p.drawPath(tip);
        p.setBrush(Qt::NoBrush);
        break;
    }
    case Glyph::Spot:
        p.drawEllipse(QPointF(8, 8), 5, 5);
        p.drawLine(QPointF(8, 1.5), QPointF(8, 4.5));
        p.drawLine(QPointF(8, 11.5), QPointF(8, 14.5));
        p.drawLine(QPointF(1.5, 8), QPointF(4.5, 8));
        p.drawLine(QPointF(11.5, 8), QPointF(14.5, 8));
        p.setBrush(c);
        p.drawEllipse(QPointF(8, 8), 1.2, 1.2);
        break;
    case Glyph::Undo:
        p.drawArc(QRectF(3, 3.5, 10, 10), 160 * 16, -250 * 16);
        arrowHead(QPointF(3.2, 6.2), -110, 3.0);
        break;
    case Glyph::Redo:
        p.drawArc(QRectF(3, 3.5, 10, 10), 20 * 16, 250 * 16);
        arrowHead(QPointF(12.8, 6.2), -70, 3.0);
        break;
    case Glyph::Save:
        p.drawRoundedRect(QRectF(2.5, 2.5, 11, 11), 1.2, 1.2);
        p.drawRect(QRectF(5, 2.5, 6, 3.5));
        p.drawRect(QRectF(4.5, 8.5, 7, 5));
        break;
    case Glyph::Trash:
        p.drawLine(QPointF(2.5, 4.5), QPointF(13.5, 4.5));
        p.drawLine(QPointF(6.5, 4.5), QPointF(6.5, 2.5));
        p.drawLine(QPointF(6.5, 2.5), QPointF(9.5, 2.5));
        p.drawLine(QPointF(9.5, 2.5), QPointF(9.5, 4.5));
        p.drawPolyline(QPolygonF({QPointF(4, 4.5), QPointF(4.8, 13.5), QPointF(11.2, 13.5), QPointF(12, 4.5)}));
        break;
    case Glyph::Power:
        p.drawArc(QRectF(3, 3.5, 10, 10), 125 * 16, -250 * 16);
        p.drawLine(QPointF(8, 2), QPointF(8, 7.5));
        break;
    case Glyph::ZoomSel:
        p.drawPolyline(QPolygonF({QPointF(6, 2.5), QPointF(3.5, 2.5), QPointF(3.5, 13.5), QPointF(6, 13.5)}));
        p.drawPolyline(QPolygonF({QPointF(10, 2.5), QPointF(12.5, 2.5), QPointF(12.5, 13.5), QPointF(10, 13.5)}));
        break;
    case Glyph::ZoomFull:
        for (const auto &[x, y, dx, dy] : {std::array{2.5, 2.5, 1.0, 1.0}, std::array{13.5, 2.5, -1.0, 1.0},
                                           std::array{2.5, 13.5, 1.0, -1.0}, std::array{13.5, 13.5, -1.0, -1.0}})
            p.drawPolyline(QPolygonF({QPointF(x + 4 * dx, y), QPointF(x, y), QPointF(x, y + 4 * dy)}));
        break;
    case Glyph::Speaker:
        fill(QPolygonF(QRectF(2.5, 6, 3, 4)));
        fill(QPolygonF({QPointF(5.5, 6), QPointF(9, 3), QPointF(9, 13), QPointF(5.5, 10)}));
        p.drawLine(QPointF(10.8, 6), QPointF(14, 10));
        p.drawLine(QPointF(10.8, 10), QPointF(14, 6));
        break;
    case Glyph::Headphones:
        p.drawArc(QRectF(3, 3, 10, 10), 0, 180 * 16);
        fill(QPolygonF(QRectF(2.3, 8, 3, 5)));
        fill(QPolygonF(QRectF(10.7, 8, 3, 5)));
        break;
    case Glyph::Mono:
        p.drawEllipse(QPointF(8, 8), 4.6, 4.6);
        p.setBrush(c);
        p.drawEllipse(QPointF(8, 8), 1.2, 1.2);
        p.setBrush(Qt::NoBrush);
        break;
    case Glyph::Polarity:
        p.drawEllipse(QPointF(8, 8), 4.4, 4.4);
        p.drawLine(QPointF(3, 13), QPointF(13, 3));
        break;
    case Glyph::Monitor:
        p.setBrush(c);
        p.drawEllipse(QPointF(8, 8), 1.6, 1.6);
        p.setBrush(Qt::NoBrush);
        p.drawArc(QRectF(4, 4, 8, 8), -50 * 16, 100 * 16);
        p.drawArc(QRectF(4, 4, 8, 8), 130 * 16, 100 * 16);
        p.drawArc(QRectF(1.5, 1.5, 13, 13), -50 * 16, 100 * 16);
        p.drawArc(QRectF(1.5, 1.5, 13, 13), 130 * 16, 100 * 16);
        break;
    case Glyph::Wave:
        for (int i = 0; i < 6; ++i) {
            static const double hs[] = {3, 7, 11, 8, 5, 2.5};
            const double x = 3 + i * 2;
            p.drawLine(QPointF(x, 8 - hs[i] / 2), QPointF(x, 8 + hs[i] / 2));
        }
        break;
    case Glyph::Midi:
        p.drawRoundedRect(QRectF(2.5, 4, 11, 8), 1, 1);
        for (double x : {5.5, 8.0, 10.5})
            p.drawLine(QPointF(x, 4), QPointF(x, 9));
        break;
    case Glyph::Bus:
        p.drawLine(QPointF(2.5, 4), QPointF(8, 8));
        p.drawLine(QPointF(2.5, 12), QPointF(8, 8));
        p.drawLine(QPointF(8, 8), QPointF(13.5, 8));
        break;
    case Glyph::Volume:
        for (int i = 0; i < 4; ++i) {
            const double x = 3.5 + i * 3, h = 3 + i * 3;
            p.drawLine(QPointF(x, 13), QPointF(x, 13 - h));
        }
        break;
    case Glyph::Pan:
        p.drawLine(QPointF(2.5, 4), QPointF(2.5, 12));
        p.drawLine(QPointF(13.5, 4), QPointF(13.5, 12));
        p.drawEllipse(QPointF(8, 8), 2.2, 2.2);
        break;
    case Glyph::In:
        p.drawLine(QPointF(2.5, 8), QPointF(12, 8));
        arrowHead(QPointF(13.5, 8), 0, 3.2);
        break;
    case Glyph::Out:
        p.drawLine(QPointF(4, 8), QPointF(13.5, 8));
        arrowHead(QPointF(2.5, 8), 180, 3.2);
        break;
    case Glyph::Mix:
        for (int i = 0; i < 3; ++i) {
            const double x = 4 + i * 4;
            static const double knob[] = {10, 5, 8};
            p.drawLine(QPointF(x, 2.5), QPointF(x, 13.5));
            fill(QPolygonF(QRectF(x - 1.6, knob[i] - 1.2, 3.2, 2.4)));
        }
        break;
    case Glyph::Routing:
        p.drawLine(QPointF(2.5, 5.5), QPointF(12, 5.5));
        arrowHead(QPointF(13.5, 5.5), 0, 2.8);
        p.drawLine(QPointF(4, 10.5), QPointF(13.5, 10.5));
        arrowHead(QPointF(2.5, 10.5), 180, 2.8);
        break;
    case Glyph::Metronome:
        p.drawPolygon(QPolygonF({QPointF(5.5, 2.5), QPointF(10.5, 2.5), QPointF(13, 13.5), QPointF(3, 13.5)}));
        p.drawLine(QPointF(8, 11), QPointF(11.5, 4));
        break;
    case Glyph::Snap:
        p.drawArc(QRectF(3.5, 2.5, 9, 9), 180 * 16, 180 * 16);
        p.drawLine(QPointF(3.5, 7), QPointF(3.5, 3));
        p.drawLine(QPointF(12.5, 7), QPointF(12.5, 3));
        p.drawLine(QPointF(2, 3), QPointF(5, 3));
        p.drawLine(QPointF(11, 3), QPointF(14, 3));
        break;
    case Glyph::Plus:
        p.drawLine(QPointF(8, 3.5), QPointF(8, 12.5));
        [[fallthrough]];
    case Glyph::Minus:
        p.drawLine(QPointF(3.5, 8), QPointF(12.5, 8));
        break;
    default: // the wide zoom pictures (drawZoom)
        break;
    }
}

class GlyphEngine : public QIconEngine {
public:
    explicit GlyphEngine(Glyph g) : m_g(g) {}
    void paint(QPainter *p, const QRect &rect, QIcon::Mode mode, QIcon::State state) override {
        const QPalette pal = QApplication::palette();
        QColor c = pal.color(QPalette::ButtonText);
        if (mode == QIcon::Disabled)
            c = pal.color(QPalette::Disabled, QPalette::ButtonText);
        else if (state == QIcon::On)
            c = pal.color(QPalette::Highlight);
        p->save();
        p->setRenderHint(QPainter::Antialiasing);
        // Square glyphs in 16 x 16, the zoom pictures in 24 x 16.
        const double boxW = isWide(m_g) ? 24.0 : 16.0;
        const double k = std::min(rect.width() / boxW, rect.height() / 16.0);
        p->translate(rect.x() + (rect.width() - boxW * k) / 2.0, rect.y() + (rect.height() - 16.0 * k) / 2.0);
        p->scale(k, k);
        drawGlyph(*p, m_g, c);
        p->restore();
    }
    QPixmap pixmap(const QSize &size, QIcon::Mode mode, QIcon::State state) override {
        return scaledPixmap(size, mode, state, 1.0);
    }
    QPixmap scaledPixmap(const QSize &size, QIcon::Mode mode, QIcon::State state, qreal scale) override {
        QPixmap pm(size * scale);
        pm.setDevicePixelRatio(scale);
        pm.fill(Qt::transparent);
        QPainter p(&pm);
        paint(&p, QRect(QPoint(0, 0), size), mode, state);
        return pm;
    }
    QIconEngine *clone() const override { return new GlyphEngine(m_g); }
    // Not cached by key: the colours come from the palette at paint time.
    QString key() const override { return QStringLiteral("af2glyph"); }

private:
    Glyph m_g;
};

} // namespace

bool isWide(Glyph g) {
    switch (g) {
    case Glyph::ZoomAmpIn: case Glyph::ZoomAmpOut: case Glyph::ZoomTimeIn: case Glyph::ZoomTimeOut:
    case Glyph::ZoomOutFull: case Glyph::ZoomToSelection: case Glyph::ZoomTracksIn: case Glyph::ZoomTracksOut:
        return true;
    default:
        return false;
    }
}

// A small close button, as on upstream's tabs.
QToolButton *closeButton(QWidget *parent) {
    auto *b = new QToolButton(parent);
    b->setObjectName("TabClose");
    b->setAutoRaise(true);
    b->setText(QStringLiteral("✕"));
    b->setCursor(Qt::PointingHandCursor);
    b->setFixedSize(16, 16);
    b->setFocusPolicy(Qt::NoFocus);
    return b;
}

namespace {

// Keeps a main window's dock chrome right as docks move, tab and float.
class DockChrome : public QObject {
public:
    explicit DockChrome(QMainWindow *w) : QObject(w), m_window(w) {
        w->setTabPosition(Qt::AllDockWidgetAreas, QTabWidget::North);
        w->installEventFilter(this);
        connect(Theme::instance(), &Theme::changed, this, &DockChrome::schedule);
        for (QDockWidget *d : w->findChildren<QDockWidget *>())
            adopt(d);
        schedule();
    }

    bool eventFilter(QObject *o, QEvent *e) override {
        if (o == m_window && (e->type() == QEvent::ChildAdded || e->type() == QEvent::LayoutRequest ||
                              e->type() == QEvent::Show || e->type() == QEvent::StyleChange ||
                              e->type() == QEvent::FontChange))
            schedule();
        return false;
    }

private:
    void adopt(QDockWidget *d) {
        if (m_titles.contains(d))
            return;
        if (d->widget())
            d->widget()->setAttribute(Qt::WA_StyledBackground); // its frame from the style sheet
        auto *title = new DockTitle(d);
        auto *none = new QWidget(d);
        none->setFixedHeight(0);
        none->hide();
        m_titles.insert(d, {title, none});
        d->setTitleBarWidget(title);
        connect(d, &QDockWidget::topLevelChanged, this, &DockChrome::schedule);
        connect(d, &QDockWidget::dockLocationChanged, this, &DockChrome::schedule);
        connect(d, &QDockWidget::visibilityChanged, this, &DockChrome::schedule);
        connect(d, &QDockWidget::windowTitleChanged, this, &DockChrome::schedule);
    }

    void schedule() {
        if (m_pending)
            return;
        m_pending = true;
        QTimer::singleShot(0, this, [this] {
            m_pending = false;
            refresh();
        });
    }

    QDockWidget *dockTitled(const QString &title) const {
        for (auto it = m_titles.cbegin(); it != m_titles.cend(); ++it)
            if (it.key() && it.key()->windowTitle() == title && !it.key()->isFloating())
                return it.key();
        return nullptr;
    }

    void refresh() {
        for (QDockWidget *d : m_window->findChildren<QDockWidget *>())
            adopt(d);
        QSet<QString> tabbed;
        // The centre tabs (editor, Mixer, Piano Roll) the same way.
        if (auto *center = m_window->findChild<QTabWidget *>(QStringLiteral("CenterTabs"))) {
            QTabBar *cb = center->tabBar();
            if (!Retro::on() && cb->font().capitalization() != QFont::AllUppercase)
                cb->setFont(tabFont(cb->font()));
        }
        for (QTabBar *bar : m_window->findChildren<QTabBar *>(Qt::FindDirectChildrenOnly)) {
            // The tab font again whenever it was lost: a new style sheet
            // (every theme switch) puts widgets' own fonts back to the
            // application's. Not under the win95 chrome, whose tabs are plain.
            if (!Retro::on() && bar->font().capitalization() != QFont::AllUppercase)
                bar->setFont(tabFont(bar->font()));
            if (!bar->property("af2Chrome").toBool()) {
                bar->setProperty("af2Chrome", true);
                bar->setFont(tabFont(bar->font()));
                bar->setDrawBase(false);
                bar->setExpanding(false);
                bar->setElideMode(Qt::ElideNone);
                bar->setUsesScrollButtons(true);
            }
            if (bar->isHidden() || bar->count() < 2)
                continue;
            for (int i = 0; i < bar->count(); ++i) {
                tabbed.insert(bar->tabText(i));
                if (bar->tabButton(i, QTabBar::RightSide))
                    continue;
                QToolButton *b = closeButton(bar);
                b->setToolTip(tr("Close %1").arg(bar->tabText(i)));
                connect(b, &QToolButton::clicked, this, [this, bar, b] {
                    for (int k = 0; k < bar->count(); ++k)
                        if (bar->tabButton(k, QTabBar::RightSide) == b) {
                            if (QDockWidget *d = dockTitled(bar->tabText(k)))
                                d->close();
                            return;
                        }
                });
                bar->setTabButton(i, QTabBar::RightSide, b);
            }
        }
        for (auto it = m_titles.begin(); it != m_titles.end(); ++it) {
            QDockWidget *d = it.key();
            if (!d)
                continue;
            QWidget *want = !d->isFloating() && tabbed.contains(d->windowTitle()) ? it->second : it->first;
            if (d->titleBarWidget() != want) {
                d->titleBarWidget()->hide();
                d->setTitleBarWidget(want);
                want->show();
            }
        }
    }

    static QString tr(const char *s) { return QApplication::translate("Chrome", s); }

    QMainWindow *m_window;
    QHash<QDockWidget *, std::pair<QWidget *, QWidget *>> m_titles;
    bool m_pending = false;
};

} // namespace

QIcon icon(Glyph g) { return QIcon(new GlyphEngine(g)); }

QColor inkOn(const QColor &ground) {
    auto lin = [](double v) { return v <= 0.03928 ? v / 12.92 : std::pow((v + 0.055) / 1.055, 2.4); };
    const double l = 0.2126 * lin(ground.redF()) + 0.7152 * lin(ground.greenF()) + 0.0722 * lin(ground.blueF());
    // Contrast with white (1.05 / (l + 0.05)) against with near-black (#141418, l ~ 0.007).
    const double withWhite = 1.05 / (l + 0.05), withDark = (l + 0.05) / 0.057;
    return withWhite >= withDark ? QColor(255, 255, 255) : QColor(20, 20, 24);
}

namespace {
double luminance(const QColor &c) {
    auto lin = [](double v) { return v <= 0.03928 ? v / 12.92 : std::pow((v + 0.055) / 1.055, 2.4); };
    return 0.2126 * lin(c.redF()) + 0.7152 * lin(c.greenF()) + 0.0722 * lin(c.blueF());
}
} // namespace

QColor readable(const QColor &want, const QColor &ground, double soften) {
    double a = luminance(want), b = luminance(ground);
    if (a < b)
        std::swap(a, b);
    if ((a + 0.05) / (b + 0.05) >= 3.0)
        return want;
    const QColor ink = inkOn(ground);
    return QColor::fromRgbF(ink.redF() + (ground.redF() - ink.redF()) * soften, ink.greenF() + (ground.greenF() - ink.greenF()) * soften,
                            ink.blueF() + (ground.blueF() - ink.blueF()) * soften);
}

QFont tabFont(const QFont &base) {
    QFont f = base;
    f.setCapitalization(QFont::AllUppercase);
    f.setLetterSpacing(QFont::AbsoluteSpacing, 1.2);
    f.setPointSizeF(std::max(7.0, base.pointSizeF() * 0.92));
    return f;
}

QString styleSheet(bool system) {
    if (system)
        return {};
    // Retro: the win95 chrome draws the widgets itself (src/chrome/Retro);
    // only the desktop, its wells and the skin's own pieces come from here.
    if (Retro::on())
        return Retro::styleSheet() + Skin::styleSheet();
    const QPalette p = QApplication::palette();
    const QColor window = p.color(QPalette::Window), text = p.color(QPalette::WindowText);
    const QColor accent = p.color(QPalette::Highlight), back = p.color(QPalette::Dark);
    const QColor button = p.color(QPalette::Button), base = p.color(QPalette::Base);
    const QColor border = mix(window, accent, 0.36), dim = p.color(QPalette::PlaceholderText);
    const QColor hover = mix(button, accent, 0.18);
    auto n = [](const QColor &c) { return c.name(); };
    return QStringLiteral(R"(
QMainWindow { background: %1; }
QTabWidget#CenterTabs::pane { top: -1px; }
QMainWindow::separator { background: %1; width: 5px; height: 5px; }
QDockWidget > QWidget, QTabWidget#CenterTabs::pane {
    background: %2; border: 1px solid %3; border-top: none;
}
Chrome--DockTitle { background: %2; border: 1px solid %3; border-bottom: none; }
QTabBar { background: transparent; }
QTabBar::tab {
    background: transparent; color: %4; border: 1px solid transparent;
    border-bottom: 2px solid transparent; padding: 3px 8px 2px 8px; margin: 2px 1px 0 2px;
}
QTabBar::tab:selected { color: %5; border: 1px solid %3; border-bottom: 2px solid %5; background: %6; }
QTabBar::tab:hover:!selected { color: %5; }
QTabWidget#CenterTabs > QTabBar { background: %2; }
QToolButton#TabClose { border: none; color: %4; padding: 0; font-size: 9pt; }
QToolButton#TabClose:hover { color: %5; }
QToolBar { background: %1; border: none; spacing: 2px; padding: 2px 4px; }
QToolBar QToolButton { border: 1px solid transparent; border-radius: 2px; padding: 3px; }
QToolBar QToolButton:hover { background: %7; border-color: %3; }
QToolBar QToolButton:checked { background: %8; border-color: %5; color: %5; }
QToolButton#ModeButton { padding: 2px 8px; color: %9; border: 1px solid %3; border-radius: 0; }
QToolButton#ModeButton:checked { color: %5; background: %8; border-color: %5; }
QPushButton, QToolButton#Flat {
    background: %6; border: 1px solid %3; border-radius: 2px; padding: 3px 8px; color: %4;
}
QPushButton:hover, QToolButton#Flat:hover { background: %7; }
QPushButton:pressed, QPushButton:checked { background: %8; border-color: %5; }
QPushButton:disabled { color: %9; }
QStatusBar { background: %1; color: %9; }
QStatusBar::item { border: none; }
QLineEdit, QComboBox, QSpinBox, QDoubleSpinBox { border: 1px solid %3; border-radius: 2px; padding: 2px 4px; background: %10; }
QHeaderView::section { background: %2; color: %9; border: none; padding: 2px 4px; }
QLabel#Hint { color: %9; }
QLabel#Accent { color: %5; }
QToolButton#HeadKey { background: %6; border: 1px solid %3; border-radius: 2px; padding: 0; }
QToolButton#HeadKey:hover { background: %7; }
QToolButton#HeadKey:checked { background: %8; border-color: %5; }
QWidget#HeaderStrip, QWidget#MasterHeader { background: %2; }
QWidget#MasterHeader { border-top: 1px solid %3; }
QFrame#TransportBar { background: %2; border-top: 1px solid %3; }
QFrame#TransportBar QToolButton { background: %6; border: 1px solid %3; border-radius: 2px; padding: 3px; min-width: 22px; }
QFrame#TransportBar QToolButton:hover { background: %7; }
QFrame#TransportBar QToolButton:checked { border-color: %5; background: %8; }
QFrame#TransportBar QLabel#Clock {
    color: %5; background: %10; border: 1px solid %3; border-radius: 3px; padding: 2px 8px; font-size: 12pt;
}
QFrame#TransportBar QLabel#Readout { color: %4; background: %6; border: 1px solid %3; border-radius: 2px; padding: 3px 8px; }
QFrame#TransportBar QLabel#Dim { color: %9; padding: 0 4px; }
QToolButton#RackTab { border: 1px solid transparent; border-radius: 2px; padding: 2px 8px; color: %4; }
QToolButton#RackTab:hover { color: %5; }
QToolButton#RackTab:checked { background: %8; color: %5; border-color: %3; }
QToolButton#RackPower { background: %6; border: 1px solid %3; border-radius: 2px; padding: 2px; }
QToolButton#RackPower:checked { background: %8; border-color: %5; }
QPushButton#RackApply { background: %5; color: %1; border-color: %5; padding: 3px 14px; }
QPushButton#RackApply:disabled { background: %6; color: %9; border-color: %3; }
QFrame#RackLine { border: none; border-top: 1px solid %3; max-height: 1px; }
)")
        .arg(n(back), n(window), n(border), n(text), n(accent), n(button), n(hover), n(mix(button, accent, 0.32)),
             n(dim), n(base))
           // The HUD's glass panels (src/chrome/Hud).
           + Hud::styleSheet()
           // The skin's bevels, bars, clock and tabs (src/chrome/Skin).
           + Skin::styleSheet()
           // Retro: the Analog theme's smoky plastic buttons (src/chrome/Backlit).
           + Backlit::styleSheet()
           // --- chrome: a marker theme's paper and ink (src/chrome/Marker)
           + MarkerChrome::styleSheet();
}

void installDockChrome(QMainWindow *window) { new DockChrome(window); }

DockTitle::DockTitle(QDockWidget *dock) : QWidget(dock), m_dock(dock) {
    setAttribute(Qt::WA_StyledBackground);
    m_label = new QLabel(this);
    m_label->setFont(tabFont(font()));
    m_close = closeButton(this);
    auto *h = new QHBoxLayout(this);
    h->setContentsMargins(8, 3, 4, 3);
    h->setSpacing(6);
    h->addWidget(m_label);
    h->addWidget(m_close);
    h->addStretch(1);
    connect(m_close, &QToolButton::clicked, dock, &QDockWidget::close);
    connect(dock, &QDockWidget::windowTitleChanged, this, &DockTitle::sync);
    sync();
}

void DockTitle::sync() {
    m_label->setText(m_dock->windowTitle());
    m_close->setToolTip(QApplication::translate("Chrome", "Close %1").arg(m_dock->windowTitle()));
    m_close->setVisible(m_dock->features() & QDockWidget::DockWidgetClosable);
    QPalette p = m_label->palette();
    p.setColor(QPalette::WindowText, palette().color(QPalette::Highlight));
    m_label->setPalette(p);
}

bool DockTitle::event(QEvent *e) {
    if (e->type() == QEvent::PaletteChange || e->type() == QEvent::StyleChange)
        sync();
    return QWidget::event(e);
}

QSize DockTitle::sizeHint() const {
    const QSize s = layout()->sizeHint();
    return {s.width(), std::max(s.height(), 24)};
}

void DockTitle::paintEvent(QPaintEvent *e) {
    QWidget::paintEvent(e);
    // The tab: a box round the title and its close button, the accent
    // line under it.
    QPainter p(this);
    const QPalette &pal = palette();
    const int right = m_close->isVisible() ? m_close->geometry().right() + 5 : m_label->geometry().right() + 7;
    const QRect tab(2, 2, right - 1, height() - 2);
    p.fillRect(tab, pal.color(QPalette::Button));
    p.setPen(mix(pal.color(QPalette::Window), pal.color(QPalette::Highlight), 0.28));
    p.drawRect(tab.adjusted(0, 0, 0, -1));
    p.fillRect(QRect(tab.left(), height() - 2, tab.width() + 1, 2), pal.color(QPalette::Highlight));
}

} // namespace Chrome
