// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.
#include "TitleBar.h"

#include "../Prefs.h"
#include "../Theme.h"

#include <QAbstractButton>
#include <QAction>
#include <QApplication>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QMainWindow>
#include <QMenuBar>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPointer>
#include <QWindow>

#include <algorithm>

namespace {

// How far in from the window's edge a press resizes it.
constexpr int kEdge = 5;

// What the title bar draws in: the theme's text colour.
QColor ink(const QWidget *w) {
    const QColor c = Theme::instance()->lookColor("text");
    return c.isValid() ? c : w->palette().color(QPalette::WindowText);
}

// Minimize, maximize (restore when maximized) or close, as flat glyphs in
// the theme's colours; close turns red under the pointer as desktops do.
class WindowButton : public QAbstractButton {
public:
    enum Kind { Minimize, Maximize, Close };
    WindowButton(Kind kind, QWidget *parent) : QAbstractButton(parent), m_kind(kind) {
        setObjectName(kind == Minimize ? "TitleMinimize" : kind == Maximize ? "TitleMaximize" : "TitleClose");
        setFocusPolicy(Qt::NoFocus);
        setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Expanding);
        setToolTip(kind == Minimize ? QApplication::translate("TitleBar", "Minimize")
                   : kind == Maximize ? QApplication::translate("TitleBar", "Maximize")
                                      : QApplication::translate("TitleBar", "Close"));
    }
    void setMaximized(bool on) {
        if (on == m_maximized || m_kind != Maximize)
            return;
        m_maximized = on;
        setToolTip(on ? QApplication::translate("TitleBar", "Restore Down") : QApplication::translate("TitleBar", "Maximize"));
        update();
    }
    QSize sizeHint() const override { return {26, 24}; }
    QSize minimumSizeHint() const override { return sizeHint(); }

protected:
    void enterEvent(QEnterEvent *e) override {
        update();
        QAbstractButton::enterEvent(e);
    }
    void leaveEvent(QEvent *e) override {
        update();
        QAbstractButton::leaveEvent(e);
    }
    // Small glyphs as the desktop's own (KDE's Breeze): a chevron down to
    // minimize, up to maximize, a diamond to restore, a cross to close;
    // a round light under the pointer, red for close.
    void paintEvent(QPaintEvent *) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        const QColor fg = ink(this);
        const bool hot = underMouse() || isDown();
        const bool red = m_kind == Close && hot;
        const QPointF c = QRectF(rect()).center();
        const qreal r = std::min(width(), height()) / 2.0 - 2;
        if (red) {
            p.setPen(Qt::NoPen);
            p.setBrush(isDown() ? QColor(150, 30, 20) : QColor(218, 68, 83));
            p.drawEllipse(c, r, r);
        } else if (hot) {
            QColor h = fg;
            h.setAlphaF(isDown() ? 0.30 : 0.18);
            p.setPen(Qt::NoPen);
            p.setBrush(h);
            p.drawEllipse(c, r, r);
        }
        QPen pen(red ? QColor(Qt::white) : fg, 1.3);
        pen.setCapStyle(Qt::RoundCap);
        pen.setJoinStyle(Qt::RoundJoin);
        p.setPen(pen);
        p.setBrush(Qt::NoBrush);
        const qreal s = std::clamp(r * 0.55, 3.5, 6.0);
        switch (m_kind) {
        case Minimize: {
            const QPointF v[] = {{c.x() - s, c.y() - s / 2}, {c.x(), c.y() + s / 2}, {c.x() + s, c.y() - s / 2}};
            p.drawPolyline(v, 3);
            break;
        }
        case Maximize:
            if (m_maximized) {
                const QPointF v[] = {{c.x(), c.y() - s}, {c.x() + s, c.y()}, {c.x(), c.y() + s}, {c.x() - s, c.y()}};
                p.drawPolygon(v, 4);
            } else {
                const QPointF v[] = {{c.x() - s, c.y() + s / 2}, {c.x(), c.y() - s / 2}, {c.x() + s, c.y() + s / 2}};
                p.drawPolyline(v, 3);
            }
            break;
        case Close:
            p.drawLine(QPointF(c.x() - s * 0.85, c.y() - s * 0.85), QPointF(c.x() + s * 0.85, c.y() + s * 0.85));
            p.drawLine(QPointF(c.x() + s * 0.85, c.y() - s * 0.85), QPointF(c.x() - s * 0.85, c.y() + s * 0.85));
            break;
        }
    }

private:
    Kind m_kind;
    bool m_maximized = false;
};

// The window title, in the middle of the title strip (presses go through
// to the strip, so it moves the window too).
class TitleText : public QWidget {
public:
    explicit TitleText(QWidget *parent) : QWidget(parent) {
        setObjectName("TitleBarText");
        setAttribute(Qt::WA_TransparentForMouseEvents);
    }
    void setText(const QString &t) {
        if (t == m_text)
            return;
        m_text = t;
        update();
    }
    QString text() const { return m_text; }

protected:
    void paintEvent(QPaintEvent *) override {
        QPainter p(this);
        QColor c = ink(this);
        c.setAlphaF(0.75);
        p.setPen(c);
        p.drawText(rect(), Qt::AlignCenter, fontMetrics().elidedText(m_text, Qt::ElideMiddle, width()));
    }

private:
    QString m_text;
};

// The title strip over the menu bar: the title in its middle, the window
// buttons at its right end. A QMenuBar with no menus, so a theme's style
// sheet grounds it as it grounds the menu bar under it. Dragging it moves
// the window; a double click maximizes.
class TitleStrip : public QMenuBar {
public:
    explicit TitleStrip(QWidget *parent) : QMenuBar(parent) {
        setObjectName("TitleStrip");
        setNativeMenuBar(false);
        auto *h = new QHBoxLayout(this);
        h->setContentsMargins(6, 0, 6, 0);
        h->setSpacing(2);
        h->addStretch(1);
        m_buttons = new QWidget(this);
        m_buttons->setObjectName("TitleBarButtons");
        auto *bh = new QHBoxLayout(m_buttons);
        bh->setContentsMargins(0, 0, 0, 0);
        bh->setSpacing(4);
        min = new WindowButton(WindowButton::Minimize, m_buttons);
        max = new WindowButton(WindowButton::Maximize, m_buttons);
        close = new WindowButton(WindowButton::Close, m_buttons);
        for (QWidget *b : {static_cast<QWidget *>(min), static_cast<QWidget *>(max), static_cast<QWidget *>(close)})
            bh->addWidget(b, 0, Qt::AlignVCenter);
        h->addWidget(m_buttons, 0, Qt::AlignVCenter);
        title = new TitleText(this);
        title->lower();
    }
    int stripHeight() const { return std::max(26, fontMetrics().height() + 10); }

    WindowButton *min, *max, *close;
    TitleText *title;

protected:
    void resizeEvent(QResizeEvent *e) override {
        QMenuBar::resizeEvent(e);
        // The title centred on the strip, clear of the buttons.
        const int side = m_buttons->sizeHint().width() + 16;
        title->setGeometry(side, 0, std::max(0, width() - 2 * side), height());
    }
    void mousePressEvent(QMouseEvent *e) override {
        m_pressed = e->button() == Qt::LeftButton && !(window()->windowState() & Qt::WindowFullScreen);
        m_pressAt = e->position().toPoint();
    }
    void mouseMoveEvent(QMouseEvent *e) override {
        if (m_pressed && (e->buttons() & Qt::LeftButton) &&
            (e->position().toPoint() - m_pressAt).manhattanLength() >= QApplication::startDragDistance()) {
            m_pressed = false;
            if (QWindow *w = window()->windowHandle())
                w->startSystemMove();
        }
    }
    void mouseReleaseEvent(QMouseEvent *) override { m_pressed = false; }
    void mouseDoubleClickEvent(QMouseEvent *e) override {
        if (e->button() != Qt::LeftButton)
            return;
        m_pressed = false;
        QWidget *w = window();
        if (w->isMaximized())
            w->showNormal();
        else
            w->showMaximized();
    }

private:
    QWidget *m_buttons;
    bool m_pressed = false;
    QPoint m_pressAt;
};

class Frame : public QObject {
public:
    explicit Frame(QMainWindow *w) : QObject(w), m_w(w), m_bar(w->menuBar()) {
        // The strip goes over the menu bar, which keeps its menus and the
        // Discord button at its right end; the window's contents move down
        // to make room for it.
        m_strip = new TitleStrip(m_w);
        m_strip->hide();
        m_min = m_strip->min;
        m_max = m_strip->max;
        m_close = m_strip->close;
        m_title = m_strip->title;

        connect(m_min, &QAbstractButton::clicked, m_w, &QWidget::showMinimized);
        connect(m_max, &QAbstractButton::clicked, this, [this] { toggleMaximized(); });
        connect(m_close, &QAbstractButton::clicked, m_w, &QWidget::close);
        connect(Theme::instance(), &Theme::changed, this, [this] { apply(); });
        connect(Prefs::instance(), &Prefs::changed, this, [this] { apply(); });
        m_w->installEventFilter(this);
        m_bar->installEventFilter(this);
        updateTitle();
        apply();
    }

protected:
    bool eventFilter(QObject *o, QEvent *e) override {
        if (o == m_w) {
            switch (e->type()) {
            case QEvent::Show:
            case QEvent::WinIdChange:
                hookWindow();
                break;
            case QEvent::WindowStateChange:
                m_max->setMaximized(m_w->isMaximized());
                setEdgeCursor({});
                break;
            case QEvent::Resize:
            case QEvent::FontChange:
                if (m_on)
                    placeStrip();
                break;
            case QEvent::WindowTitleChange:
            case QEvent::ModifiedChange:
                updateTitle();
                break;
            default:
                break;
            }
            return false;
        }
        if (!m_on)
            return false;
        if (o == m_bar)
            return barEvent(e);
        if (o == m_win)
            return edgeEvent(e);
        return false;
    }

private:
    static bool wanted() {
#ifdef Q_OS_MACOS
        return false;
#else
        return !Theme::instance()->colors().system && Prefs::customTitleBar();
#endif
    }

    void apply() {
        const bool want = wanted();
        if (want != m_on) {
            m_on = want;
            setFrameless(want);
        }
        placeStrip();
        if (!m_on)
            setEdgeCursor({});
        m_min->update();
        m_max->update();
        m_close->update();
        m_title->update();
    }

    // The strip across the window's top, the contents under it.
    // The window's top margin carries the strip on top of whatever a skin
    // keeps there (its columns and band, src/chrome/Skin, which reads the
    // af2TitleStrip property for the strip's share).
    void placeStrip() {
        const int h = m_on ? m_strip->stripHeight() : 0;
        if (h != m_applied) {
            QMargins m = m_w->contentsMargins();
            m.setTop(std::max(0, m.top() - m_applied) + h);
            m_applied = h;
            m_w->setProperty("af2TitleStrip", h);
            m_w->setContentsMargins(m);
            // The skin places its pieces again under the strip.
            QCoreApplication::postEvent(m_w, new QEvent(QEvent::LayoutRequest));
        }
        if (!m_on) {
            m_strip->hide();
            return;
        }
        m_strip->setGeometry(0, 0, m_w->width(), h);
        m_strip->show();
        m_strip->raise();
    }

    // The one costly step (the window is made again): only when going
    // between System and a drawn theme, and free before the first show.
    void setFrameless(bool on) {
        if (!m_w->isVisible()) {
            m_w->setWindowFlag(Qt::FramelessWindowHint, on);
            return;
        }
        const Qt::WindowStates state = m_w->windowState();
        const QByteArray geometry = m_w->saveGeometry();
        m_w->setWindowFlag(Qt::FramelessWindowHint, on); // hides it
        if (!(state & (Qt::WindowMaximized | Qt::WindowFullScreen)))
            m_w->restoreGeometry(geometry);
        m_w->setWindowState(state);
        m_w->show();
    }

    void hookWindow() {
        QWindow *h = m_w->windowHandle();
        if (h == m_win)
            return;
        if (m_win)
            m_win->removeEventFilter(this);
        m_win = h;
        if (m_win)
            m_win->installEventFilter(this);
    }

    void toggleMaximized() {
        if (m_w->isMaximized())
            m_w->showNormal();
        else
            m_w->showMaximized();
    }

    void updateTitle() {
        QString t = m_w->windowTitle();
        t.replace(QLatin1String("[*]"), m_w->isWindowModified() ? QStringLiteral("*") : QString());
        m_title->setText(t);
    }

    // The menu bar's empty part: drag to move, double click to maximize.
    bool barEvent(QEvent *e) {
        switch (e->type()) {
        case QEvent::MouseButtonPress: {
            auto *me = static_cast<QMouseEvent *>(e);
            m_pressed = me->button() == Qt::LeftButton && !m_bar->actionAt(me->position().toPoint()) &&
                        !(m_w->windowState() & Qt::WindowFullScreen);
            m_pressAt = me->position().toPoint();
            return false;
        }
        case QEvent::MouseMove: {
            auto *me = static_cast<QMouseEvent *>(e);
            if (m_pressed && (me->buttons() & Qt::LeftButton) &&
                (me->position().toPoint() - m_pressAt).manhattanLength() >= QApplication::startDragDistance()) {
                m_pressed = false;
                if (m_win)
                    m_win->startSystemMove();
                return true;
            }
            return false;
        }
        case QEvent::MouseButtonRelease:
            m_pressed = false;
            return false;
        case QEvent::MouseButtonDblClick: {
            auto *me = static_cast<QMouseEvent *>(e);
            if (me->button() == Qt::LeftButton && !m_bar->actionAt(me->position().toPoint())) {
                m_pressed = false;
                toggleMaximized();
                return true;
            }
            return false;
        }
        default:
            return false;
        }
    }

    Qt::Edges edgesAt(QPointF p) const {
        Qt::Edges e;
        if (!m_win || (m_w->windowState() & (Qt::WindowMaximized | Qt::WindowFullScreen)))
            return e;
        if (p.x() < kEdge)
            e |= Qt::LeftEdge;
        else if (p.x() >= m_win->width() - kEdge)
            e |= Qt::RightEdge;
        if (p.y() < kEdge)
            e |= Qt::TopEdge;
        else if (p.y() >= m_win->height() - kEdge)
            e |= Qt::BottomEdge;
        return e;
    }

    // The window's own mouse events (before any widget's): near an edge
    // the pointer shows a resize arrow and a press resizes. One bounds
    // check a move.
    bool edgeEvent(QEvent *e) {
        switch (e->type()) {
        case QEvent::MouseMove: {
            auto *me = static_cast<QMouseEvent *>(e);
            if (me->buttons() == Qt::NoButton)
                setEdgeCursor(edgesAt(me->position()));
            return false;
        }
        case QEvent::MouseButtonPress: {
            auto *me = static_cast<QMouseEvent *>(e);
            const Qt::Edges edges = edgesAt(me->position());
            if (me->button() == Qt::LeftButton && edges) {
                m_win->startSystemResize(edges);
                return true;
            }
            return false;
        }
        case QEvent::Leave:
            setEdgeCursor({});
            return false;
        default:
            return false;
        }
    }

    void setEdgeCursor(Qt::Edges edges) {
        if (edges == m_cursorEdges)
            return;
        m_cursorEdges = edges;
        if (!edges) {
            if (m_overriding)
                QGuiApplication::restoreOverrideCursor();
            m_overriding = false;
            return;
        }
        const bool h = edges & (Qt::LeftEdge | Qt::RightEdge), v = edges & (Qt::TopEdge | Qt::BottomEdge);
        const bool falling = edges == (Qt::LeftEdge | Qt::TopEdge) || edges == (Qt::RightEdge | Qt::BottomEdge);
        const Qt::CursorShape shape = h && v ? (falling ? Qt::SizeFDiagCursor : Qt::SizeBDiagCursor)
                                      : h    ? Qt::SizeHorCursor
                                             : Qt::SizeVerCursor;
        if (m_overriding) {
            QGuiApplication::changeOverrideCursor(shape);
        } else {
            QGuiApplication::setOverrideCursor(shape);
            m_overriding = true;
        }
    }

    QMainWindow *m_w;
    QMenuBar *m_bar;
    TitleStrip *m_strip;
    int m_applied = 0; // the strip's share of the window's top margin
    WindowButton *m_min, *m_max, *m_close;
    TitleText *m_title;
    QPointer<QWindow> m_win;
    bool m_on = false;
    bool m_pressed = false;
    QPoint m_pressAt;
    Qt::Edges m_cursorEdges;
    bool m_overriding = false;
};

} // namespace

namespace TitleBar {

void install(QMainWindow *window) { new Frame(window); }

} // namespace TitleBar
