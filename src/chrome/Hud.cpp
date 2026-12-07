// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.
#include "chrome/Hud.h"

#include <QJsonArray> // --- p2-look
#include <QLabel>     // --- p2-look
#include "chrome/Skin.h" // --- p2-look

#include <QApplication>
#include <QCursor>
#include <QDockWidget>
#include <QElapsedTimer>
#include <QEvent>
#include <QMainWindow>
#include <QPaintEvent>
#include <QPainter>
#include <QPixmap>
#include <QPointer>
#include <QTabBar>
#include <QTabWidget>
#include <QTimer>
#include <QToolButton>
#include <QLabel>

#include <algorithm>
#include <cmath>

#include "Theme.h"
#include "Prefs.h"
#include "chrome/ChromeFx.h"
#include "chrome/HudCaustics.h"
#include "chrome/HudPaint.h"
#include "chrome/HudPictures.h"
#include "widgets/Chrome.h"

namespace Hud {
namespace {

Look readLook() {
    const Theme *t = Theme::instance();
    Look l;
    if (t->look().isEmpty() || t->lookString("chrome") == QLatin1String("win95"))
        return l;
    l.on = true;
    l.background = t->lookColor("background");
    l.panel = t->lookColor("panel");
    l.panelRaised = t->lookColor("panel_raised");
    l.border = t->lookColor("border");
    l.text = t->lookColor("text");
    l.textDim = t->lookColor("text_dim");
    l.accent = t->lookColor("accent");
    l.accentAlt = t->lookColor("accent_alt");
    l.playhead = t->lookColor("playhead");
    l.top = t->lookColor("backdrop_top");
    l.mid = t->lookColor("backdrop_mid");
    l.bottom = t->lookColor("backdrop_bottom");
    l.gridGlow = t->lookColor("grid_glow");
    for (QColor *c : {&l.background, &l.panel, &l.panelRaised, &l.border, &l.text, &l.textDim, &l.accent, &l.accentAlt,
                      &l.playhead, &l.top, &l.bottom, &l.gridGlow})
        if (!c->isValid())
            *c = QColor(0, 0, 0);
    l.gridStyle = t->lookString("grid_style");
    l.picture = t->lookString("picture");
    l.gridStrength = t->lookNumber("grid_strength");
    l.glass = t->lookNumber("glass", 1);
    l.chamfer = t->lookNumber("chamfer");
    l.scanlines = t->lookNumber("scanlines");
    l.motion = Theme::instance()->colors().motion; // the preference may have stilled it
    l.reactive = t->lookNumber("reactive");
    l.pictureTile = t->lookNumber("picture_tile");
    l.pictureVeil = t->lookNumber("picture_veil");
    l.vignette = t->lookNumber("vignette");
    l.caustics = t->lookNumber("caustics");
    l.wind = t->lookNumber("wind");
    l.glow = t->lookNumber("glow");
    l.brackets = t->lookFlag("brackets");
    l.bevel = t->look().value(QLatin1String("bevel")).isArray();
    // --- p2-look: the bevel's third colour, its panels' hard shadow
    if (const QJsonArray b = t->look().value(QLatin1String("bevel")).toArray(); b.size() == 3 && b[2].toArray().size() >= 3)
        l.bevelShadow = QColor(b[2][0].toInt(), b[2][1].toInt(), b[2][2].toInt());
    // --- end p2-look
    l.mall = t->lookString("name").startsWith(QLatin1String("Mall Pastel"));
    l.pixel = t->lookFlag("pixel");
    // Visual effects (upstream's ui.rs): Lite draws no moving backdrop,
    // grid, scan lines or water light, and less glow; motion off stills
    // the wind.
    if (Prefs::liteEffects()) {
        l.gridStrength = 0;
        l.gridStyle = QStringLiteral("none");
        l.scanlines = 0;
        l.caustics = 0;
        l.glow = std::min(l.glow, 0.6);
    }
    if (!Prefs::themeAnimates())
        l.wind = 0;
    return l;
}

Look &mutableLook() {
    static Look look;
    static bool hooked = false;
    if (!hooked) {
        hooked = true;
        look = readLook();
        // First in line: everything else reading the look on a switch sees
        // the new one.
        QObject::connect(Theme::instance(), &Theme::changed, Theme::instance(), [] { look = readLook(); });
    }
    return look;
}

QString rgba(const QColor &c, double a) {
    return QStringLiteral("rgba(%1, %2, %3, %4)").arg(c.red()).arg(c.green()).arg(c.blue()).arg(int(std::clamp(a, 0.0, 1.0) * 255));
}

// A panel of the window as the HUD frames it: a dock (with its tab bar,
// when tabbed) or the middle.
struct Card {
    QRect rect;
    QPointer<QWidget> owner;
    QRect tab; // the active tab, if any
    int serial = 0;
    bool operator==(const Card &o) const { return rect == o.rect && owner == o.owner && tab == o.tab && serial == o.serial; }
};

class HudChrome;

// The backdrop under every panel, and the panels' glass.
class Backdrop : public QWidget {
public:
    Backdrop(HudChrome *hud, QWidget *parent) : QWidget(parent), m_hud(hud) {
        setAttribute(Qt::WA_TransparentForMouseEvents);
        setAttribute(Qt::WA_OpaquePaintEvent);
        setFocusPolicy(Qt::NoFocus);
        setObjectName(QStringLiteral("HudBackdrop"));
    }
    void invalidate() {
        m_base = {};
        update();
    }

protected:
    void paintEvent(QPaintEvent *e) override;
    void resizeEvent(QResizeEvent *) override { m_base = {}; }

private:
    HudChrome *m_hud;
    QPixmap m_base;
};

// The frames, the tab lights and the scanlines over everything.
class Overlay : public QWidget {
public:
    Overlay(HudChrome *hud, QWidget *parent) : QWidget(parent), m_hud(hud) {
        setAttribute(Qt::WA_TransparentForMouseEvents);
        setAttribute(Qt::WA_NoSystemBackground);
        setFocusPolicy(Qt::NoFocus);
        setObjectName(QStringLiteral("HudOverlay"));
    }

protected:
    void paintEvent(QPaintEvent *e) override;

private:
    HudChrome *m_hud;
};

class HudChrome : public QObject {
public:
    explicit HudChrome(QMainWindow *w) : QObject(w), m_window(w) {
        m_backdrop = new Backdrop(this, w);
        m_overlay = new Overlay(this, w);
        w->installEventFilter(this);
        connect(Theme::instance(), &Theme::changed, this, &HudChrome::themeChanged);
        connect(ChromeFx::instance(), &ChromeFx::tick, this, &HudChrome::tick);
        connect(qApp, &QApplication::focusChanged, this, [this](QWidget *, QWidget *now) {
            QWidget *card = cardOf(now);
            if (card && card != m_focused) {
                m_focused = card;
                fullUpdate();
            }
        });
        themeChanged();
    }

    QMainWindow *window() const { return m_window; }
    const QList<Card> &cards() const { return m_cards; }
    bool focused(const Card &c) const { return c.owner && c.owner == m_focused; }
    HudCaustics &caustics() { return m_caustics; }
    HudPictures::Wind &wind() { return m_wind; }
    const QImage &picture() const { return m_picture; }

    bool eventFilter(QObject *o, QEvent *e) override {
        switch (e->type()) {
        case QEvent::Resize:
            if (o == m_window)
                place();
            [[fallthrough]];
        case QEvent::Move:
        case QEvent::Show:
        case QEvent::Hide:
        case QEvent::LayoutRequest:
        case QEvent::ChildAdded:
        case QEvent::ChildRemoved:
            schedule();
            break;
        default:
            break;
        }
        return false;
    }

private:
    // The card a widget is in: its dock, or the middle.
    QWidget *cardOf(QWidget *w) const {
        for (; w && w != m_window; w = w->parentWidget()) {
            if (qobject_cast<QDockWidget *>(w) && w->parentWidget() == m_window)
                return w;
            if (w == m_window->centralWidget())
                return w;
        }
        return nullptr;
    }

    void place() {
        m_backdrop->setGeometry(m_window->rect());
        m_overlay->setGeometry(m_window->rect());
        m_backdrop->lower();
        m_overlay->raise();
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

    void fullUpdate() {
        m_backdrop->update();
        m_overlay->update();
    }

    void themeChanged() {
        const Look &th = look();
        m_backdrop->setVisible(th.on);
        m_overlay->setVisible(th.on);
        m_caustics.clear();
        m_wind.clear();
        m_picture = th.on ? HudPictures::picture(th.picture) : QImage();
        if (th.on && th.wind > 0 && th.pictureTile <= 0 && !m_picture.isNull())
            m_wind.prepare(m_picture, 1280);
        ChromeFx::instance()->hold(&m_wind, th.on && m_wind.ready());
        ChromeFx::instance()->hold(&m_caustics, th.on && th.caustics > 0);
        place();
        m_backdrop->invalidate();
        refresh();
        fullUpdate();
    }

    // Finds the panels: docks (with their tab bars) and the middle.
    void refresh() {
        if (!look().on)
            return;
        // Keep the layers at the bottom and the top as children come.
        m_backdrop->lower();
        m_overlay->raise();
        QList<Card> cards;
        QList<QTabBar *> bars;
        for (QTabBar *b : m_window->findChildren<QTabBar *>(Qt::FindDirectChildrenOnly))
            if (b->isVisible()) {
                bars << b;
                watch(b);
            }
        auto addTabbed = [&](QWidget *owner, QRect rect, QTabBar *bar) {
            Card c;
            c.owner = owner;
            c.rect = rect;
            if (bar && bar->currentIndex() >= 0)
                c.tab = QRect(bar->mapTo(m_window, bar->tabRect(bar->currentIndex()).topLeft()),
                              bar->tabRect(bar->currentIndex()).size());
            cards << c;
        };
        if (auto *center = qobject_cast<QTabWidget *>(m_window->centralWidget()); center && center->isVisible()) {
            watch(center);
            watch(center->tabBar());
            addTabbed(center, center->geometry(), center->tabBar());
        }
        for (QDockWidget *d : m_window->findChildren<QDockWidget *>(Qt::FindDirectChildrenOnly)) {
            watch(d);
            // (A dock tabbed away is moved off the window.)
            if (!d->isVisible() || d->isFloating() || !m_window->rect().intersects(d->geometry()))
                continue;
            QRect rect = d->geometry();
            QTabBar *mine = nullptr;
            bool behind = false; // a tab of a group, not the one showing
            for (QTabBar *b : bars) {
                const QRect g = b->geometry();
                if (std::abs(g.bottom() + 1 - rect.top()) > 3 || g.left() >= rect.right() || g.right() <= rect.left())
                    continue;
                for (int i = 0; i < b->count(); ++i) {
                    if (b->tabText(i) != d->windowTitle())
                        continue;
                    if (i == b->currentIndex()) {
                        mine = b;
                        rect = rect.united(g);
                    } else {
                        behind = true;
                    }
                }
                if (mine)
                    break;
            }
            if (behind && !mine)
                continue;
            if (mine) {
                addTabbed(d, rect, mine);
                continue;
            }
            Card c;
            c.owner = d;
            c.rect = rect;
            // A dock alone: the tab its title draws (Chrome::DockTitle).
            if (QWidget *title = d->titleBarWidget(); title && title->isVisible() && title->height() > 0) {
                int right = 0;
                for (QWidget *k : title->findChildren<QWidget *>(Qt::FindDirectChildrenOnly)) {
                    if (!k->isVisible())
                        continue;
                    if (qobject_cast<QToolButton *>(k))
                        right = std::max(right, k->geometry().right() + 5);
                    else if (qobject_cast<QLabel *>(k))
                        right = std::max(right, k->geometry().right() + 7);
                }
                if (right > 0)
                    c.tab = QRect(title->mapTo(m_window, QPoint(2, 2)), QSize(right - 1, title->height() - 2));
            }
            cards << c;
        }
        // Serials: column by column, top to bottom.
        std::sort(cards.begin(), cards.end(), [](const Card &a, const Card &b) {
            return a.rect.left() != b.rect.left() ? a.rect.left() < b.rect.left() : a.rect.top() < b.rect.top();
        });
        for (int i = 0; i < cards.size(); ++i)
            cards[i].serial = i + 1;
        // The views that paint all of themselves: the backdrop need not
        // redraw beneath them.
        m_opaque.clear();
        for (QWidget *w : m_window->findChildren<QWidget *>())
            if (w->testAttribute(Qt::WA_OpaquePaintEvent) && w != m_backdrop)
                m_opaque << w;
        if (cards != m_cards) {
            m_cards = cards;
            fullUpdate();
        }
    }

    void watch(QWidget *w) {
        if (!w || w->property("af2HudWatched").toBool())
            return;
        w->setProperty("af2HudWatched", true);
        w->installEventFilter(this);
        if (auto *bar = qobject_cast<QTabBar *>(w))
            connect(bar, &QTabBar::currentChanged, this, &HudChrome::schedule);
        if (auto *d = qobject_cast<QDockWidget *>(w))
            connect(d, &QDockWidget::topLevelChanged, this, [this, d](bool floating) {
                // Afloat, a dock is a window of its own: its glass opaque.
                d->setStyleSheet(floating && look().on
                                     ? QStringLiteral("QDockWidget > QWidget { background: %1; }").arg(look().panel.name())
                                     : QString());
                schedule();
            });
    }

    void tick() {
        const Look &th = look();
        if (!th.on || !m_window->isVisible())
            return;
        ChromeFx *cfx = ChromeFx::instance();
        cfx->setPointer(QCursor::pos());
        const HudPaint::Fx fx = HudPaint::currentFx(m_window->mapToGlobal(QPoint(0, 0)));
        const QRect all = m_window->rect();
        const bool pointerIn = fx.hasPointer && all.contains(fx.pointer.toPoint());
        // The backdrop: whenever its light moves. Without a grid, the
        // light is the aurora (HudPaint::backdropLive), drifting a couple of
        // pixels a second: the whole window is drawn again only once it has
        // moved half a pixel or its brightness has changed visibly, not on
        // every tick.
        const bool grid = !th.gridStyle.isEmpty() && th.gridStyle != QLatin1String("none");
        auto changed = [](double a, double b) { return std::abs(a - b) > 0.004 || ((a == 0) != (b == 0)); };
        const double drift = std::abs(fx.t - m_drawn.t) * HudPaint::kAuroraSpeed * std::max(all.width(), all.height());
        bool moved = (grid ? fx.t != m_drawn.t : drift >= 0.5) || changed(fx.level, m_drawn.level) ||
                     changed(fx.pulse, m_drawn.pulse);
        if (grid && (pointerIn || m_pointerWasIn) && fx.pointer != m_drawn.pointer)
            moved = true;
        m_pointerWasIn = pointerIn;
        if (th.caustics > 0) {
            if (m_caustics.advance(QSizeF(m_backdrop->size()), fx.t, th.caustics, th.accent, th.accentAlt, th.pixel,
                                   16000))
                moved = true;
        }
        if (m_wind.ready())
            moved = true;
        const bool lively = moved && (grid || th.glow > 0 || th.caustics > 0 || m_wind.ready());
        if (lively) {
            m_drawn = fx;
            QRegion r(all);
            for (const QPointer<QWidget> &w : std::as_const(m_opaque))
                if (w && w->isVisible() && w->window() == m_window)
                    r -= QRect(w->mapTo(m_window, QPoint(0, 0)), w->size());
            m_backdrop->update(r);
        }
        // The overlay: the scan band, the running light, the tab lights.
        const bool timeMoved = fx.t != m_last.t || fx.pulse != m_last.pulse;
        if (timeMoved) {
            QRegion r;
            if (th.scanlines > 0) {
                r += HudPaint::scanBand(all, th, m_last).toAlignedRect();
                r += HudPaint::scanBand(all, th, fx).toAlignedRect();
            }
            const int reach = int(std::ceil(HudPaint::kFrameReach));
            for (const Card &c : std::as_const(m_cards)) {
                if (focused(c) && th.motion > 0 && !th.bevel) {
                    const QRect o = c.rect.adjusted(-reach, -reach, reach, reach);
                    const QRect in = c.rect.adjusted(reach, reach, -reach, -reach);
                    r += QRegion(o).subtracted(QRegion(in));
                }
                if (!c.tab.isEmpty())
                    r += c.tab.adjusted(-1, -1, 1, 1);
            }
            if (!r.isEmpty())
                m_overlay->update(r);
        }
        m_last = fx;
        cfx->hold(&m_caustics, th.caustics > 0 && (th.motion > 0 || m_caustics.image().isNull()));
    }

    QMainWindow *m_window;
    Backdrop *m_backdrop;
    Overlay *m_overlay;
    QList<Card> m_cards;
    QList<QPointer<QWidget>> m_opaque;
    QPointer<QWidget> m_focused;
    HudCaustics m_caustics;
    HudPictures::Wind m_wind;
    QImage m_picture;
    HudPaint::Fx m_last;
    HudPaint::Fx m_drawn; // as the backdrop was last drawn
    bool m_pending = false, m_pointerWasIn = false;
};

void Backdrop::paintEvent(QPaintEvent *e) {
    const Look &th = look();
    static const bool trace = qEnvironmentVariableIsSet("AF2_TRACE");
    QElapsedTimer took;
    took.start();
    struct Report {
        QElapsedTimer &t;
        ~Report() {
            if (trace)
                qInfo("hud backdrop %.2f ms", t.nsecsElapsed() / 1e6);
        }
    } report{took};
    QPainter p(this);
    const QRectF all = rect();
    const bool wind = m_hud->wind().ready();
    // The still layers, kept until the size or the theme changes.
    const qreal dpr = devicePixelRatioF();
    if (m_base.isNull() || m_base.size() != (size() * dpr)) {
        m_base = QPixmap(size() * dpr);
        m_base.setDevicePixelRatio(dpr);
        QPainter b(&m_base);
        const QImage &pic = wind ? m_hud->wind().canopy() : m_hud->picture();
        HudPaint::backdropBase(b, all, th, pic.isNull() ? nullptr : &pic, !wind);
    }
    p.drawPixmap(e->rect(), m_base, QRectF(QPointF(e->rect().topLeft()) * dpr, QSizeF(e->rect().size()) * dpr));
    const HudPaint::Fx fx = HudPaint::currentFx(mapToGlobal(QPoint(0, 0)));
    if (wind) {
        const QImage &pic = m_hud->picture();
        m_hud->wind().drawTips(p, all, HudPaint::coverSource(all, pic.size()), th.wind, fx.clock);
        HudPaint::veil(p, all, th);
    }
    // Light through moving water, playing over the picture.
    if (const QImage &c = m_hud->caustics().image(); th.caustics > 0 && !c.isNull()) {
        p.save();
        p.setCompositionMode(QPainter::CompositionMode_Plus);
        p.setRenderHint(QPainter::SmoothPixmapTransform);
        p.drawImage(all, c);
        p.restore();
    }
    HudPaint::backdropLive(p, all, th, fx);
    HudPaint::vignette(p, all, th);
    // The panels as glass over it.
    for (const Card &c : m_hud->cards())
        if (c.rect.intersects(e->rect()))
            HudPaint::glass(p, c.rect, th);
}

void Overlay::paintEvent(QPaintEvent *e) {
    const Look &th = look();
    QPainter p(this);
    const HudPaint::Fx fx = HudPaint::currentFx(mapToGlobal(QPoint(0, 0)));
    const int reach = int(std::ceil(HudPaint::kFrameReach));
    for (const Card &c : m_hud->cards()) {
        if (!c.rect.adjusted(-reach, -reach, reach, reach).intersects(e->rect()))
            continue;
        const bool on = m_hud->focused(c);
        HudPaint::frame(p, c.rect, th, fx, on, c.serial);
        if (!c.tab.isEmpty()) { // --- p2-look: on bevelled themes too, as upstream
            const QRect t = c.tab.intersected(c.rect.adjusted(1, 0, -1, 0));
            if (t.width() > 2) {
                p.save();
                HudPaint::tabLight(p, t, th, fx, on);
                p.restore();
            }
        }
    }
    HudPaint::scanlines(p, rect(), e->rect(), th, fx);
}

} // namespace

const Look &look() { return mutableLook(); }

bool on() { return look().on; }

QString styleSheet() {
    // Read afresh: the style sheet is made while the theme switches.
    const Look th = readLook();
    if (!th.on)
        return {};
    const double bars = th.glass * 200.0 / 255.0;
    return QStringLiteral(R"(
/* Hud: the panels as glass over the backdrop (src/chrome/Hud). */
QMainWindow { background: %1; }
QMainWindow::separator { background: transparent; }
QDockWidget > QWidget, QTabWidget#CenterTabs::pane { background: transparent; border: none; }
Chrome--DockTitle { background: transparent; border: none; }
QTabWidget#CenterTabs > QTabBar, QTabWidget#CenterTabs > QWidget { background: transparent; }
QMenuBar, QToolBar, QStatusBar { background: %2; }
QFrame#TransportBar { background: transparent; }
QWidget#HeaderStrip, QWidget#MasterHeader { background: %3; }
QDockWidget QAbstractItemView, QDockWidget QAbstractScrollArea > QWidget#qt_scrollarea_viewport { background: transparent; }
QDockWidget QScrollArea, QDockWidget QScrollArea > QWidget > QWidget { background: transparent; }
/* p2-look: the Mixer tab's strips on the glass too, as upstream's (no ground of its own) */
QWidget#MixerPanel QScrollArea, QWidget#MixerPanel QScrollArea > QWidget > QWidget { background: transparent; }
QTabBar::tab:selected, Chrome--DockTitle QLabel { color: %4; }
)")
        .arg(th.bottom.name(), rgba(th.background, bars), rgba(th.panel, th.glass), th.text.name());
}

// --- p2-look: the time display as upstream's hud::readout draws it. A
// theme with a `clock`: the sunken face with bright digits, haloed in the
// theme's neon when it has one. Otherwise, with glow: a chamfered dark
// glass box, ghost segments ("8") behind the digits and the digits
// glowing in the accent (the second accent while recording). Painted
// only when the label repaints (its text changes), never per frame.
namespace {
class ClockGlow : public QObject {
public:
    using QObject::QObject;
    bool eventFilter(QObject *o, QEvent *e) override {
        if (e->type() != QEvent::Paint)
            return false;
        const Look &th = look();
        if (!th.on)
            return false;
        auto *label = static_cast<QLabel *>(o);
        const Theme *t = Theme::instance();
        const QJsonArray clock = t->look().value(QLatin1String("clock")).toArray();
        const QColor neon = t->lookColor("neon");
        const bool face = clock.size() == 2;
        if (!face && th.glow <= 0)
            return false;
        auto rgbAt = [&clock](int i) {
            const QJsonArray c = clock[i].toArray();
            return QColor(c[0].toInt(), c[1].toInt(), c[2].toInt());
        };
        const QString text = label->text();
        const QRectF rect = label->rect();
        QPainter p(label);
        p.setFont(label->font());
        const QRectF at = rect.adjusted(8, 0, 0, 0);
        const int align = Qt::AlignLeft | Qt::AlignVCenter;
        if (face) {
            const QColor digits = rgbAt(1);
            p.fillRect(rect, rgbAt(0));
            Skin::bevel(p, rect, true);
            if (neon.isValid()) {
                p.setPen(HudPaint::withAlpha(digits, 50));
                for (const double d : {-1.0, 1.0})
                    p.drawText(at.translated(d, 0), align, text);
            }
            p.setPen(digits);
            p.drawText(at, align, text);
            return true;
        }
        const bool rec = text.contains(QLatin1String("REC"));
        const QColor digits = rec ? th.accentAlt : th.accent;
        const HudPaint::Fx fx = HudPaint::currentFx();
        p.setRenderHint(QPainter::Antialiasing);
        const QPolygonF pts = HudPaint::chamfer(rect.adjusted(0.5, 0.5, -0.5, -0.5), 5.0);
        QLinearGradient g(rect.topLeft(), rect.bottomLeft());
        g.setColorAt(0, HudPaint::withAlpha(t->lookColor("wave_background"), 235));
        g.setColorAt(1, HudPaint::withAlpha(th.panel, 235));
        p.setPen(QPen(HudPaint::withAlpha(digits, rec ? 200 : 120), 1.0));
        p.setBrush(g);
        p.drawPolygon(pts);
        QString ghost = text;
        for (QChar &ch : ghost)
            if (ch.isDigit())
                ch = QLatin1Char('8');
        p.setPen(HudPaint::withAlpha(digits, 20));
        p.drawText(at, align, ghost);
        {
            p.save();
            p.setCompositionMode(QPainter::CompositionMode_Plus);
            p.setBrush(Qt::NoBrush);
            p.setPen(QPen(HudPaint::light(digits, 0.07 * th.glow), 4.0));
            p.drawPolygon(pts);
            p.setPen(HudPaint::light(digits, (0.2 + 0.2 * fx.pulse) * th.glow));
            for (const double d : {-1.0, 1.0})
                p.drawText(at.translated(d, 0), align, text);
            p.restore();
        }
        p.setPen(HudPaint::mix(digits, Qt::white, 0.25));
        p.drawText(at, align, text);
        return true;
    }
};
} // namespace
// --- end p2-look

void install(QMainWindow *window) {
    look(); // hooked to theme switches before anything that reads it
    new HudChrome(window);
    // --- p2-look: the time display's own drawing
    if (auto *clock = window->findChild<QLabel *>(QStringLiteral("Clock")))
        clock->installEventFilter(new ClockGlow(clock));
    // --- end p2-look
}

bool laser(QPainter &p, double x, double top, double bottom) {
    const Look &th = look();
    if (!th.on)
        return false;
    HudPaint::laser(p, x, top, bottom, th, HudPaint::currentFx());
    return true;
}

} // namespace Hud
