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
#include <QToolBar>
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
    QSize sizeHint() const override { return {44, 28}; }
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
    void paintEvent(QPaintEvent *) override {
        QPainter p(this);
        const QColor fg = ink(this);
        const bool hot = underMouse() || isDown();
        const bool red = m_kind == Close && hot;
        if (red) {
            p.fillRect(rect(), isDown() ? QColor(150, 30, 20) : QColor(196, 43, 28));
        } else if (hot) {
            QColor h = fg;
            h.setAlphaF(isDown() ? 0.28 : 0.16);
            p.fillRect(rect(), h);
        }
        p.setRenderHint(QPainter::Antialiasing);
        p.setPen(QPen(red ? QColor(Qt::white) : fg, 1.1));
        p.setBrush(Qt::NoBrush);
        const qreal s = std::clamp(height() * 0.36, 7.0, 11.0);
        const QPointF c = QRectF(rect()).center();
        const QRectF box(c.x() - s / 2, c.y() - s / 2, s, s);
        switch (m_kind) {
        case Minimize:
            p.drawLine(QPointF(box.left(), c.y() + 0.5), QPointF(box.right(), c.y() + 0.5));
            break;
        case Maximize:
            if (m_maximized) {
                // Two windows, one behind the other.
                const qreal o = s * 0.24;
                const QRectF back = box.adjusted(o, 0, 0, -o), front = box.adjusted(0, o, -o, 0);
                p.drawRect(front);
                const QPointF behind[] = {{back.left(), front.top()},
                                          back.topLeft(),
                                          back.topRight(),
                                          back.bottomRight(),
                                          {front.right(), back.bottom()}};
                p.drawPolyline(behind, 5);
            } else {
                p.drawRect(box);
            }
            break;
        case Close:
            p.drawLine(box.topLeft(), box.bottomRight());
            p.drawLine(box.topRight(), box.bottomLeft());
            break;
        }
    }

private:
    Kind m_kind;
    bool m_maximized = false;
};

// The window title in the menu bar's free middle (presses go through to
// the menu bar, so it moves the window too).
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

class Frame : public QObject {
public:
    explicit Frame(QMainWindow *w) : QObject(w), m_w(w), m_bar(w->menuBar()) {
        // The menu bar's right end: what was there (the Discord button),
        // then the window buttons. With the drawn title bar on, the window
        // buttons have that end to themselves and the Discord button moves
        // down to the tools bar's slot for it (DiscordSlot), when there is one.
        m_discord = m_bar->cornerWidget(Qt::TopRightCorner);
        m_corner = new QWidget(m_bar);
        m_corner->setObjectName("TitleBarCorner");
        m_cornerLayout = new QHBoxLayout(m_corner);
        m_cornerLayout->setContentsMargins(0, 0, 0, 0);
        m_cornerLayout->setSpacing(0);
        m_buttons = new QWidget(m_corner);
        m_buttons->setObjectName("TitleBarButtons");
        m_buttonsLayout = new QHBoxLayout(m_buttons);
        m_buttonsLayout->setContentsMargins(0, 0, 0, 0);
        m_buttonsLayout->setSpacing(0);
        m_min = new WindowButton(WindowButton::Minimize, m_buttons);
        m_max = new WindowButton(WindowButton::Maximize, m_buttons);
        m_close = new WindowButton(WindowButton::Close, m_buttons);
        for (QWidget *b : {static_cast<QWidget *>(m_min), static_cast<QWidget *>(m_max), static_cast<QWidget *>(m_close)})
            m_buttonsLayout->addWidget(b);
        m_cornerLayout->addWidget(m_buttons);
        m_bar->setCornerWidget(m_corner, Qt::TopRightCorner);
        m_title = new TitleText(m_bar);
        m_title->hide();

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
        m_buttons->setVisible(want);
        placeDiscord(want);
        if (want != m_on) {
            m_on = want;
            setFrameless(want);
        }
        if (!m_on)
            setEdgeCursor({});
        m_min->update();
        m_max->update();
        m_close->update();
        m_title->update();
        placeTitle();
    }

    // The Discord button: in the tools bar's slot under the window buttons
    // while the title bar is drawn, else at the menu bar's right end.
    void placeDiscord(bool down) {
        if (!m_discord)
            return;
        QWidget *slot = m_w->findChild<QWidget *>("DiscordSlot");
        if (!slot || !slot->layout())
            down = false;
        QWidget *home = down ? slot : m_corner;
        if (m_discord->parentWidget() != home) {
            if (down) {
                m_cornerLayout->removeWidget(m_discord);
                slot->layout()->addWidget(m_discord);
            } else {
                if (slot && slot->layout())
                    slot->layout()->removeWidget(m_discord);
                m_discord->setParent(m_corner);
                m_cornerLayout->insertWidget(0, m_discord, 0, Qt::AlignVCenter);
            }
        }
        m_discord->show();
        if (slot) {
            // A tools bar shows its widgets through their actions.
            if (auto *bar = qobject_cast<QToolBar *>(slot->parentWidget())) {
                for (QAction *a : bar->actions())
                    if (bar->widgetForAction(a) == slot)
                        a->setVisible(down);
            } else {
                slot->setVisible(down);
            }
        }
        m_buttonsLayout->setContentsMargins(down ? 0 : 6, 0, 0, 0);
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

    // The title in the free space between the last menu (or the theme's
    // own title) and the corner.
    void placeTitle() {
        if (!m_on) {
            m_title->hide();
            return;
        }
        int left = 0;
        for (QAction *a : m_bar->actions())
            if (a->isVisible()) {
                const QRect g = m_bar->actionGeometry(a);
                if (g.width() > 0)
                    left = std::max(left, g.right() + 1);
            }
        if (QWidget *lc = m_bar->cornerWidget(Qt::TopLeftCorner); lc && lc->isVisible())
            left = std::max(left, lc->geometry().right() + 1);
        const int right = m_corner->isVisible() ? m_corner->geometry().left() : m_bar->width();
        const QRect r(left + 16, 0, right - left - 32, m_bar->height());
        m_title->setGeometry(r);
        m_title->setVisible(r.width() > 40);
        m_title->raise();
    }

    // The menu bar's empty part: drag to move, double click to maximize.
    bool barEvent(QEvent *e) {
        switch (e->type()) {
        case QEvent::Resize:
        case QEvent::LayoutRequest:
        case QEvent::ActionAdded:
        case QEvent::ActionChanged:
        case QEvent::ActionRemoved:
        case QEvent::FontChange:
            placeTitle();
            return false;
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
    QWidget *m_corner, *m_buttons;
    QPointer<QWidget> m_discord;
    QHBoxLayout *m_cornerLayout, *m_buttonsLayout;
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
