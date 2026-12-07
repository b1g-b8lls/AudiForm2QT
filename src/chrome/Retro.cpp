// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.
// After AudiForm 2's app/src/retro.rs (and where ui.rs, hud.rs and
// skin.rs check retro::on), © The Audiform2 contributors,
// GPL-3.0-or-later.
#include "chrome/Retro.h"

#include "Theme.h"
#include "widgets/Chrome.h"

#include <QAbstractItemView>
#include <QAbstractSpinBox>
#include <QApplication>
#include <QComboBox>
#include <QDockWidget>
#include <QEvent>
#include <QLabel>
#include <QLayout>
#include <QLineEdit>
#include <QMainWindow>
#include <QMenu>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPlainTextEdit>
#include <QPointer>
#include <QProxyStyle>
#include <QStyleFactory>
#include <QStyleOption>
#include <QTabBar>
#include <QTabWidget>
#include <QTextEdit>
#include <QTimer>
#include <QToolBar>
#include <QToolButton>

#include <cmath>

namespace Retro {
namespace {

// --- p2-motion: a disabled widget's ink (its text, check mark, arrows):
// black faded halfway to the face, as egui greys out a disabled widget
// (upstream draws no etched text).
const QColor kOffInk{96, 96, 96};
// --- end p2-motion

// The four colours of an edge: outer top-left, outer bottom-right, inner
// top-left, inner bottom-right (inner invalid: one pixel only).
struct Colours {
    QColor tl, br, tl2, br2;
};

Colours colours(Edge e) {
    switch (e) {
    case Edge::Raised:
        return {kLight, kDark, kWhite, kShadow};
    case Edge::Button:
        return {kWhite, kDark, kLight, kShadow};
    case Edge::Pressed:
        return {kDark, kWhite, kShadow, kLight};
    case Edge::Well:
        return {kShadow, kWhite, kDark, kLight};
    case Edge::Groove:
        return {kShadow, kWhite, kWhite, kShadow};
    case Edge::ThinRaised:
        return {kWhite, kShadow, {}, {}};
    case Edge::ThinSunken:
        return {kShadow, kWhite, {}, {}};
    }
    return {};
}

// One ring: bottom and right whole, top and left stopping short of them.
void ring(QPainter &p, const QRect &r, const QColor &tl, const QColor &br) {
    if (r.width() <= 0 || r.height() <= 0)
        return;
    const int x = r.x(), y = r.y(), w = r.width(), h = r.height();
    p.fillRect(QRect(x, y + h - 1, w, 1), br);
    p.fillRect(QRect(x + w - 1, y, 1, h), br);
    p.fillRect(QRect(x, y, w - 1, 1), tl);
    p.fillRect(QRect(x, y, 1, h - 1), tl);
}

// An etched line from `a` to `b` (horizontal or vertical): grey, then
// white beside it.
void etched(QPainter &p, int x0, int y0, int length, bool horizontal) {
    if (horizontal) {
        p.fillRect(QRect(x0, y0, length, 1), kShadow);
        p.fillRect(QRect(x0, y0 + 1, length, 1), kWhite);
    } else {
        p.fillRect(QRect(x0, y0, 1, length), kShadow);
        p.fillRect(QRect(x0 + 1, y0, 1, length), kWhite);
    }
}

// A solid black arrow head pointing `dir` in the middle of `r`.
void arrow(QPainter &p, const QRect &r, Qt::ArrowType dir, const QColor &c) {
    const int n = std::max(2, std::min(r.width(), r.height()) / 4); // rows of the head
    const QPoint m = r.center();
    for (int i = 0; i < n; ++i) {
        const int half = i;
        switch (dir) {
        case Qt::DownArrow:
            p.fillRect(QRect(m.x() - (n - 1) + i, m.y() - n / 2 + i, 2 * (n - 1 - i) + 1, 1), c);
            break;
        case Qt::UpArrow:
            p.fillRect(QRect(m.x() - half, m.y() - n / 2 + i, 2 * half + 1, 1), c);
            break;
        case Qt::RightArrow:
            p.fillRect(QRect(m.x() - n / 2 + i, m.y() - (n - 1) + i, 1, 2 * (n - 1 - i) + 1), c);
            break;
        case Qt::LeftArrow:
            p.fillRect(QRect(m.x() - n / 2 + i, m.y() - half, 1, 2 * half + 1), c);
            break;
        default:
            break;
        }
    }
}

bool isMenu(const QWidget *w) { return qobject_cast<const QMenu *>(w) != nullptr; }

// A tab strip that heads a panel (1: with its own caption; 2: under its
// tab widget's caption).
int barKind(const QWidget *w) { return w ? w->property("af2RetroBar").toInt() : 0; }

// A tool button drawn as a push button (the Waveform | Multitrack pair:
// "push buttons side by side, the current one held down").
bool isPushLike(const QWidget *w) { return w && w->objectName() == QLatin1String("ModeButton"); }

// A raised win95 tab in `r` (its bottom the page's top edge); the chosen
// one covers the page's edge beneath it.
void paintTab(QPainter &p, QRect r, bool chosen) {
    if (!chosen)
        r.adjust(1, 2, -1, 0);
    if (r.width() < 4)
        return;
    const int L = r.left(), T = r.top(), R = r.left() + r.width(), B = r.top() + r.height();
    p.fillRect(QRect(L + 1, T + 1, r.width() - 2, r.height() - 1 + (chosen ? 1 : 0)), kFace);
    // Left and top in white, a pixel cut from the corners; right in grey
    // then black.
    p.fillRect(QRect(L, T + 2, 1, B - T - 2 + (chosen ? 1 : 0)), kWhite);
    p.fillRect(QRect(L + 1, T + 1, 1, 1), kWhite);
    p.fillRect(QRect(L + 2, T, R - L - 4, 1), kWhite);
    p.fillRect(QRect(R - 2, T + 1, 1, B - T - 1), kShadow);
    p.fillRect(QRect(R - 1, T + 2, 1, B - T - 2), kDark);
}

// The tab's own shape: under the caption for a panel's strip, the first
// tab moved in off the window's border.
QRect tabShape(const QStyleOptionTab *tab, const QWidget *w) {
    QRect r = tab->rect;
    const bool chosen = tab->state & QStyle::State_Selected;
    if (barKind(w)) {
        const bool first = tab->position == QStyleOptionTab::Beginning || tab->position == QStyleOptionTab::OnlyOneTab;
        r.setLeft(r.left() + (first && barKind(w) == 1 ? 4 : 0));
        r.setTop(tab->rect.top() + kCaption + 5);
        r.setBottom(tab->rect.top() + kTabBar - 3); // the page's edge at kTabBar - 2
    } else {
        r.setTop(r.top() + 2);
    }
    if (!chosen)
        return r;
    return r;
}

// --- The style ---------------------------------------------------------------------------

class Style : public QProxyStyle {
public:
    Style() : QProxyStyle(QStyleFactory::create(QStringLiteral("Fusion"))) { setObjectName("win95"); }

    void drawPrimitive(PrimitiveElement pe, const QStyleOption *opt, QPainter *p, const QWidget *w) const override {
        const bool enabled = opt->state & State_Enabled;
        const bool sunken = opt->state & State_Sunken, checked = opt->state & State_On;
        switch (pe) {
        case PE_PanelButtonCommand:
        case PE_PanelButtonBevel: {
            QRect r = opt->rect;
            bool isDefault = false;
            if (const auto *b = qstyleoption_cast<const QStyleOptionButton *>(opt))
                isDefault = b->features & QStyleOptionButton::DefaultButton;
            if (isDefault || (opt->state & State_HasFocus && qobject_cast<const QAbstractButton *>(w) &&
                              !qobject_cast<const QToolButton *>(w))) {
                // The default button's black ring.
                p->setPen(kDark);
                p->setBrush(Qt::NoBrush);
                p->drawRect(r.adjusted(0, 0, -1, -1));
                r.adjust(1, 1, -1, -1);
            }
            if (sunken || checked)
                paintPanel(*p, r, kLight, Edge::Pressed);
            else
                paintPanel(*p, r, kFace, Edge::Button);
            return;
        }
        case PE_FrameDefaultButton:
            return;
        case PE_PanelButtonTool:
        case PE_IndicatorButtonDropDown: {
            const bool raise = opt->state & State_AutoRaise;
            if (!raise || isPushLike(w)) {
                if (sunken || checked)
                    paintPanel(*p, opt->rect, kLight, Edge::Pressed);
                else
                    paintPanel(*p, opt->rect, kFace, Edge::Button);
                return;
            }
            // A flat tool button: a navy bar when chosen, sunken while
            // held, a thin raised edge under the pointer.
            if (checked)
                p->fillRect(opt->rect, kNavy);
            else if (sunken)
                paintEdge(*p, opt->rect, Edge::ThinSunken);
            else if (opt->state & State_MouseOver && enabled)
                paintEdge(*p, opt->rect, Edge::ThinRaised);
            return;
        }
        case PE_FrameFocusRect: {
            if (qobject_cast<const QAbstractItemView *>(w))
                return; // the navy row says it
            QPen pen(kDark, 1, Qt::DotLine);
            p->save();
            p->setPen(pen);
            p->setBrush(Qt::NoBrush);
            p->drawRect(opt->rect.adjusted(0, 0, -1, -1));
            p->restore();
            return;
        }
        case PE_PanelLineEdit: {
            p->fillRect(opt->rect, enabled ? opt->palette.color(QPalette::Base) : kFace);
            const auto *f = qstyleoption_cast<const QStyleOptionFrame *>(opt);
            if (f && f->lineWidth > 0)
                paintEdge(*p, opt->rect, Edge::Well);
            return;
        }
        case PE_FrameLineEdit:
        case PE_Frame:
            paintEdge(*p, opt->rect, Edge::Well);
            return;
        case PE_FrameGroupBox:
            paintEdge(*p, opt->rect, Edge::Groove);
            return;
        case PE_FrameTabWidget:
        case PE_FrameDockWidget:
        case PE_FrameWindow:
            paintEdge(*p, opt->rect, Edge::Raised);
            return;
        case PE_FrameTabBarBase:
        case PE_FrameStatusBarItem:
        case PE_IndicatorToolBarHandle:
            return;
        case PE_FrameMenu:
            paintEdge(*p, opt->rect, Edge::Raised);
            return;
        case PE_PanelMenu:
            paintPanel(*p, opt->rect, kFace, Edge::Raised);
            return;
        case PE_PanelMenuBar:
            p->fillRect(opt->rect, kFace);
            return;
        case PE_PanelToolBar:
            paintPanel(*p, opt->rect, kFace, Edge::ThinRaised);
            return;
        case PE_PanelStatusBar:
            // The status line in a sunken field.
            p->fillRect(opt->rect, kFace);
            paintEdge(*p, opt->rect.adjusted(2, 2, -2, -1), Edge::ThinSunken);
            return;
        case PE_IndicatorToolBarSeparator: {
            const QRect r = opt->rect;
            if (opt->state & State_Horizontal)
                etched(*p, r.center().x(), r.top() + 2, r.height() - 4, false);
            else
                etched(*p, r.left() + 2, r.center().y(), r.width() - 4, true);
            return;
        }
        case PE_PanelTipLabel:
            p->fillRect(opt->rect, kTooltip);
            p->setPen(kDark);
            p->setBrush(Qt::NoBrush);
            p->drawRect(opt->rect.adjusted(0, 0, -1, -1));
            return;
        case PE_IndicatorCheckBox: {
            const QRect r = opt->rect;
            const bool inMenu = isMenu(w);
            const QColor ink = inMenu && (opt->state & State_Selected) ? kWhite : enabled ? kDark : kOffInk;
            if (!inMenu)
                paintPanel(*p, r, !enabled ? kLight : !sunken ? kWhite : kFace, Edge::Well); // disabled: faded white (p2-motion)
            if (checked || (opt->state & State_NoChange)) {
                // The tick: three pixels thick, seven wide.
                const QColor c = opt->state & State_NoChange ? kShadow : ink;
                const int x = r.center().x() - 3, y = r.center().y() - 1;
                for (int i = 0; i < 7; ++i) {
                    const int dy = i < 3 ? i : 4 - i;
                    p->fillRect(QRect(x + i, y + dy, 1, 3), c);
                }
            }
            return;
        }
        case PE_IndicatorRadioButton: {
            const QRectF r = QRectF(opt->rect).adjusted(0.5, 0.5, -0.5, -0.5);
            const bool inMenu = isMenu(w);
            p->save();
            p->setRenderHint(QPainter::Antialiasing);
            if (!inMenu) {
                // A round well: upper left dark, lower right light.
                p->setPen(Qt::NoPen);
                p->setBrush(enabled ? kWhite : kFace);
                p->drawEllipse(r);
                auto arc = [&](double inset, int from, const QColor &c) {
                    p->setPen(QPen(c, 1));
                    p->setBrush(Qt::NoBrush);
                    p->drawArc(r.adjusted(inset, inset, -inset, -inset), from * 16, 180 * 16);
                };
                arc(0, 45, kShadow);
                arc(1, 45, kDark);
                arc(0, 225, kWhite);
                arc(1, 225, kLight);
            }
            if (checked) {
                p->setPen(Qt::NoPen);
                p->setBrush(inMenu && (opt->state & State_Selected) ? kWhite : enabled ? kDark : kOffInk);
                p->drawEllipse(r.center(), 2.0, 2.0);
            }
            p->restore();
            return;
        }
        case PE_IndicatorArrowDown:
        case PE_IndicatorArrowUp:
        case PE_IndicatorArrowLeft:
        case PE_IndicatorArrowRight: {
            const Qt::ArrowType a = pe == PE_IndicatorArrowDown ? Qt::DownArrow
                                    : pe == PE_IndicatorArrowUp ? Qt::UpArrow
                                    : pe == PE_IndicatorArrowLeft ? Qt::LeftArrow
                                                                  : Qt::RightArrow;
            const bool white = isMenu(w) && (opt->state & State_Selected);
            arrow(*p, opt->rect, a, white ? kWhite : enabled ? kDark : kOffInk);
            return;
        }
        default:
            break;
        }
        QProxyStyle::drawPrimitive(pe, opt, p, w);
    }

    void drawControl(ControlElement ce, const QStyleOption *opt, QPainter *p, const QWidget *w) const override {
        switch (ce) {
        case CE_MenuBarItem: {
            const auto *mi = qstyleoption_cast<const QStyleOptionMenuItem *>(opt);
            if (!mi)
                break;
            p->fillRect(opt->rect, kFace);
            // An open menu title sinks; one under the pointer rises.
            if (opt->state & State_Sunken)
                paintEdge(*p, opt->rect, Edge::ThinSunken);
            else if (opt->state & State_Selected && opt->state & State_Enabled)
                paintEdge(*p, opt->rect, Edge::ThinRaised);
            QStyleOptionMenuItem o = *mi;
            o.state &= ~(State_Selected | State_Sunken);
            o.palette.setColor(QPalette::ButtonText, kDark);
            o.palette.setColor(QPalette::WindowText, kDark);
            QCommonStyle::drawControl(CE_MenuBarItem, &o, p, w);
            return;
        }
        case CE_MenuBarEmptyArea:
            p->fillRect(opt->rect, kFace);
            return;
        case CE_MenuEmptyArea:
            return;
        case CE_MenuItem: {
            const auto *mi = qstyleoption_cast<const QStyleOptionMenuItem *>(opt);
            if (!mi)
                break;
            if (mi->menuItemType == QStyleOptionMenuItem::Separator) {
                const QRect r = opt->rect;
                etched(*p, r.left() + 2, r.center().y() - 1, r.width() - 4, true);
                return;
            }
            // The item under the pointer: a navy bar, its text white.
            QStyleOptionMenuItem o = *mi;
            o.palette.setColor(QPalette::Highlight, kNavy);
            o.palette.setColor(QPalette::HighlightedText, kWhite);
            o.palette.setColor(QPalette::Text, kDark);
            o.palette.setColor(QPalette::WindowText, kDark);
            o.palette.setColor(QPalette::ButtonText, kDark);
            if (o.state & State_Selected && o.state & State_Enabled) {
                p->fillRect(o.rect, kNavy);
                o.palette.setColor(QPalette::Highlight, Qt::transparent);
            }
            QProxyStyle::drawControl(CE_MenuItem, &o, p, w);
            return;
        }
        case CE_TabBarTab: {
            const auto *tab = qstyleoption_cast<const QStyleOptionTab *>(opt);
            if (!tab)
                break;
            proxy()->drawControl(CE_TabBarTabShape, tab, p, w);
            proxy()->drawControl(CE_TabBarTabLabel, tab, p, w);
            return;
        }
        case CE_TabBarTabShape: {
            const auto *tab = qstyleoption_cast<const QStyleOptionTab *>(opt);
            if (!tab)
                break;
            paintTab(*p, tabShape(tab, w), tab->state & State_Selected);
            return;
        }
        case CE_TabBarTabLabel: {
            const auto *tab = qstyleoption_cast<const QStyleOptionTab *>(opt);
            if (!tab)
                break;
            // The title (and icon) in the middle of the tab, left of its
            // close button; not clipped to the tab's padding.
            QRect r = tabShape(tab, w);
            if (!(tab->state & State_Selected))
                r.adjust(1, 2, -1, 0);
            const int pad = 6;
            QRect tr = r.adjusted(pad, 0, -pad, 0);
            if (!tab->leftButtonSize.isEmpty())
                tr.setLeft(tr.left() + tab->leftButtonSize.width() + 2);
            if (!tab->rightButtonSize.isEmpty())
                tr.setRight(tr.right() - tab->rightButtonSize.width() - 2);
            if (!tab->icon.isNull()) {
                const QSize is = tab->iconSize.isValid() ? tab->iconSize : QSize(16, 16);
                const QPixmap pm = tab->icon.pixmap(is, w ? w->devicePixelRatioF() : 1.0,
                                                    (tab->state & State_Enabled) ? QIcon::Normal : QIcon::Disabled);
                p->drawPixmap(QPoint(tr.left(), tr.center().y() - is.height() / 2 + 1), pm);
                tr.setLeft(tr.left() + is.width() + 4);
            }
            p->save();
            p->setPen((tab->state & State_Enabled) ? kDark : kOffInk);
            p->setFont(w ? w->font() : QApplication::font());
            p->drawText(tr.translated(0, 1), Qt::AlignCenter | Qt::TextShowMnemonic | Qt::TextDontClip, tab->text);
            p->restore();
            return;
        }
        case CE_HeaderSection:
            p->fillRect(opt->rect, kFace);
            return;
        case CE_HeaderEmptyArea:
            p->fillRect(opt->rect, kFace);
            return;
        case CE_ProgressBarGroove:
            p->fillRect(opt->rect, kFace);
            paintEdge(*p, opt->rect, Edge::ThinSunken);
            return;
        case CE_ProgressBarContents: {
            const auto *pb = qstyleoption_cast<const QStyleOptionProgressBar *>(opt);
            if (!pb)
                break;
            const QRect r = opt->rect.adjusted(2, 2, -2, -2);
            const qint64 span = qint64(pb->maximum) - pb->minimum;
            if (span <= 0) {
                p->fillRect(r, kNavy);
                return;
            }
            const double f = std::clamp(double(qint64(pb->progress) - pb->minimum) / double(span), 0.0, 1.0);
            // Navy blocks, as the 1995 bar filled.
            const int block = std::max(4, r.height() * 2 / 3), fillTo = int(r.width() * f);
            for (int x = 0; x + 1 < fillTo; x += block + 2)
                p->fillRect(QRect(r.left() + x, r.top(), std::min(block, fillTo - x), r.height()), kNavy);
            return;
        }
        case CE_ShapedFrame: {
            const auto *f = qstyleoption_cast<const QStyleOptionFrame *>(opt);
            if (!f)
                break;
            const QRect r = opt->rect;
            switch (f->frameShape) {
            case QFrame::NoFrame:
                return;
            case QFrame::HLine:
                etched(*p, r.left(), r.center().y(), r.width(), true);
                return;
            case QFrame::VLine:
                etched(*p, r.center().x(), r.top(), r.height(), false);
                return;
            case QFrame::Box:
                paintEdge(*p, r, f->state & State_Sunken ? Edge::Groove : Edge::ThinRaised);
                return;
            default:
                if (f->state & State_Sunken)
                    paintEdge(*p, r, Edge::Well);
                else if (f->state & State_Raised)
                    paintEdge(*p, r, Edge::Raised);
                else {
                    p->setPen(kShadow);
                    p->setBrush(Qt::NoBrush);
                    p->drawRect(r.adjusted(0, 0, -1, -1));
                }
                return;
            }
        }
        case CE_Splitter:
            p->fillRect(opt->rect, kFace);
            return;
        case CE_ToolButtonLabel: {
            const auto *tb = qstyleoption_cast<const QStyleOptionToolButton *>(opt);
            if (!tb)
                break;
            // Icons in black (the chosen one's in white, on its navy bar).
            QStyleOptionToolButton o = *tb;
            const bool navy = (o.state & State_AutoRaise) && (o.state & State_On) && !isPushLike(w);
            // --- p2-motion: or a button on a navy row (`onNavy`, the Files list's close cross)
            const bool onRow = w && w->property("onNavy").toBool();
            const QColor ink = navy || onRow ? kWhite : (o.state & State_Enabled) ? kDark : kOffInk;
            // --- end p2-motion
            o.palette.setColor(QPalette::ButtonText, ink);
            o.palette.setColor(QPalette::WindowText, ink);
            if (!o.icon.isNull()) {
                const qreal dpr = w ? w->devicePixelRatioF() : qApp->devicePixelRatio();
                QPixmap pm = o.icon.pixmap(o.iconSize, dpr, (o.state & State_Enabled) ? QIcon::Normal : QIcon::Disabled,
                                           QIcon::Off);
                if (!pm.isNull() && navy) {
                    QPainter t(&pm);
                    t.setCompositionMode(QPainter::CompositionMode_SourceIn);
                    t.fillRect(pm.rect(), kWhite);
                }
                o.icon = QIcon(pm);
            }
            // Held down, the label moves a pixel down and right.
            if ((o.state & State_Sunken) || ((o.state & State_On) && !(o.state & State_AutoRaise)) ||
                ((o.state & State_On) && isPushLike(w)))
                o.rect.translate(1, 1);
            o.state &= ~(State_Sunken | State_On);
            QProxyStyle::drawControl(CE_ToolButtonLabel, &o, p, w);
            return;
        }
        case CE_PushButtonLabel: {
            const auto *b = qstyleoption_cast<const QStyleOptionButton *>(opt);
            if (!b)
                break;
            QStyleOptionButton o = *b;
            o.palette.setColor(QPalette::ButtonText, (o.state & State_Enabled) ? kDark : kOffInk);
            if (o.state & (State_Sunken | State_On))
                o.rect.translate(1, 1);
            o.state &= ~(State_Sunken | State_On);
            QProxyStyle::drawControl(CE_PushButtonLabel, &o, p, w);
            return;
        }
        default:
            break;
        }
        QProxyStyle::drawControl(ce, opt, p, w);
    }

    void drawComplexControl(ComplexControl cc, const QStyleOptionComplex *opt, QPainter *p,
                            const QWidget *w) const override {
        switch (cc) {
        case CC_ToolButton:
            if (const auto *tb = qstyleoption_cast<const QStyleOptionToolButton *>(opt); tb && isPushLike(w)) {
                // Always a raised push button, never flat.
                QStyleOptionToolButton o = *tb;
                o.state = (o.state & ~State_AutoRaise) | State_Raised;
                QProxyStyle::drawComplexControl(cc, &o, p, w);
                return;
            }
            break;
        case CC_ScrollBar: {
            const auto *sb = qstyleoption_cast<const QStyleOptionSlider *>(opt);
            if (!sb)
                break;
            // A light track and a raised thumb, as upstream's solid bars.
            p->fillRect(opt->rect, kLight);
            const QRect thumb = subControlRect(cc, sb, SC_ScrollBarSlider, w);
            if (thumb.isValid() && sb->maximum > sb->minimum)
                paintPanel(*p, thumb, kFace, Edge::Button);
            return;
        }
        case CC_Slider: {
            const auto *s = qstyleoption_cast<const QStyleOptionSlider *>(opt);
            if (!s)
                break;
            const QRect groove = subControlRect(cc, s, SC_SliderGroove, w);
            const QRect handle = subControlRect(cc, s, SC_SliderHandle, w);
            // A thin sunken groove and a raised handle.
            const QPoint c = groove.center();
            const QRect g = s->orientation == Qt::Horizontal ? QRect(groove.left(), c.y() - 2, groove.width(), 4)
                                                             : QRect(c.x() - 2, groove.top(), 4, groove.height());
            paintEdge(*p, g, Edge::Well);
            if (s->subControls & SC_SliderTickmarks && s->tickPosition != QSlider::NoTicks && s->maximum > s->minimum) {
                const int interval = s->tickInterval > 0 ? s->tickInterval : std::max(1, s->pageStep);
                for (int v = s->minimum; v <= s->maximum; v += interval) {
                    const int pos = sliderPositionFromValue(s->minimum, s->maximum, v,
                                                            (s->orientation == Qt::Horizontal ? groove.width()
                                                                                             : groove.height()) -
                                                                proxy()->pixelMetric(PM_SliderLength, s, w),
                                                            s->upsideDown) +
                                    proxy()->pixelMetric(PM_SliderLength, s, w) / 2;
                    if (s->orientation == Qt::Horizontal)
                        p->fillRect(QRect(groove.left() + pos, opt->rect.bottom() - 3, 1, 3), kDark);
                    else
                        p->fillRect(QRect(opt->rect.right() - 3, groove.top() + pos, 3, 1), kDark);
                }
            }
            paintPanel(*p, handle, kFace, Edge::Button);
            return;
        }
        case CC_SpinBox: {
            const auto *s = qstyleoption_cast<const QStyleOptionSpinBox *>(opt);
            if (!s)
                break;
            const bool enabled = opt->state & State_Enabled;
            if (s->frame)
                paintPanel(*p, opt->rect, enabled ? opt->palette.color(QPalette::Base) : kFace, Edge::Well);
            else
                p->fillRect(opt->rect, enabled ? opt->palette.color(QPalette::Base) : kFace);
            if (s->buttonSymbols == QAbstractSpinBox::NoButtons)
                return;
            for (auto [sc, dir, flag] :
                 {std::tuple{SC_SpinBoxUp, Qt::UpArrow, QAbstractSpinBox::StepUpEnabled},
                  std::tuple{SC_SpinBoxDown, Qt::DownArrow, QAbstractSpinBox::StepDownEnabled}}) {
                const QRect r = subControlRect(cc, s, sc, w);
                const bool down = (s->activeSubControls & sc) && (opt->state & State_Sunken);
                paintPanel(*p, r, kFace, down ? Edge::Pressed : Edge::Button);
                arrow(*p, r.translated(down ? 1 : 0, down ? 1 : 0), dir,
                      enabled && (s->stepEnabled & flag) ? kDark : kOffInk);
            }
            return;
        }
        case CC_ComboBox: {
            const auto *c = qstyleoption_cast<const QStyleOptionComboBox *>(opt);
            if (!c)
                break;
            const bool enabled = opt->state & State_Enabled;
            // A white field in a sunken edge, the drop button inside it.
            if (c->frame)
                paintPanel(*p, opt->rect, enabled ? opt->palette.color(QPalette::Base) : kFace, Edge::Well);
            else
                p->fillRect(opt->rect, enabled ? opt->palette.color(QPalette::Base) : kFace);
            const QRect r = subControlRect(cc, c, SC_ComboBoxArrow, w);
            const bool down = (c->activeSubControls & SC_ComboBoxArrow) && (opt->state & State_Sunken);
            paintPanel(*p, r, kFace, down ? Edge::Pressed : Edge::Button);
            arrow(*p, r.translated(down ? 1 : 0, down ? 1 : 0), Qt::DownArrow, enabled ? kDark : kOffInk);
            return;
        }
        default:
            break;
        }
        QProxyStyle::drawComplexControl(cc, opt, p, w);
    }

    QRect subControlRect(ComplexControl cc, const QStyleOptionComplex *opt, SubControl sc,
                         const QWidget *w) const override {
        if (cc == CC_ScrollBar) {
            // No arrow buttons: the whole bar is the track.
            if (const auto *sb = qstyleoption_cast<const QStyleOptionSlider *>(opt)) {
                const QRect r = opt->rect;
                const bool horizontal = sb->orientation == Qt::Horizontal;
                const int length = horizontal ? r.width() : r.height();
                const qint64 range = qint64(sb->maximum) - sb->minimum;
                int thumb = length;
                if (range > 0)
                    thumb = int(qint64(length) * sb->pageStep / (range + sb->pageStep));
                thumb = std::clamp(thumb, std::min(length, proxy()->pixelMetric(PM_ScrollBarSliderMin, sb, w)), length);
                const int at = sliderPositionFromValue(sb->minimum, sb->maximum, sb->sliderPosition, length - thumb,
                                                       sb->upsideDown);
                auto along = [&](int from, int len) {
                    return horizontal ? QRect(r.left() + from, r.top(), len, r.height())
                                      : QRect(r.left(), r.top() + from, r.width(), len);
                };
                switch (sc) {
                case SC_ScrollBarAddLine:
                case SC_ScrollBarSubLine:
                    return {};
                case SC_ScrollBarGroove:
                    return r;
                case SC_ScrollBarSlider:
                    return along(at, thumb);
                case SC_ScrollBarSubPage:
                    return along(0, at);
                case SC_ScrollBarAddPage:
                    return along(at + thumb, length - at - thumb);
                default:
                    break;
                }
            }
        }
        if (cc == CC_ComboBox && sc == SC_ComboBoxArrow) {
            // A square button inside the field's sunken edge.
            const QRect r = opt->rect.adjusted(2, 2, -2, -2);
            const int side = std::min(16, r.height());
            return QRect(r.right() - side + 1, r.top(), side, r.height());
        }
        if (cc == CC_ComboBox && sc == SC_ComboBoxEditField) {
            const QRect r = opt->rect.adjusted(4, 2, -2, -2);
            return r.adjusted(0, 0, -std::min(16, r.height()) - 1, 0);
        }
        return QProxyStyle::subControlRect(cc, opt, sc, w);
    }

    QRect subElementRect(SubElement se, const QStyleOption *opt, const QWidget *w) const override {
        switch (se) {
        case SE_TabBarTabText:
        case SE_TabBarTabLeftButton:
        case SE_TabBarTabRightButton:
            if (const auto *tab = qstyleoption_cast<const QStyleOptionTab *>(opt)) {
                QStyleOptionTab o = *tab;
                QRect r = tabShape(tab, w);
                if (!(tab->state & State_Selected))
                    r.adjust(1, 2, -1, 0);
                o.rect = r;
                return QProxyStyle::subElementRect(se, &o, w);
            }
            break;
        case SE_TabWidgetTabBar:
        case SE_TabWidgetTabPane:
        case SE_TabWidgetTabContents:
            if (w && w->property("af2RetroWindow").toBool()) {
                // A window: the tabs under its caption, the page inside its
                // border.
                const QRect r = opt->rect;
                if (se == SE_TabWidgetTabBar) {
                    int width = r.width() - 4;
                    if (const auto *f = qstyleoption_cast<const QStyleOptionTabWidgetFrame *>(opt))
                        width = std::min(width, f->tabBarSize.width());
                    return QRect(r.left() + 6, r.top(), width, kTabBar);
                }
                if (se == SE_TabWidgetTabPane)
                    return r;
                return QRect(r.left() + 2, r.top() + kTabBar, r.width() - 4, r.height() - kTabBar - 2);
            }
            break;
        default:
            break;
        }
        return QProxyStyle::subElementRect(se, opt, w);
    }

    QSize sizeFromContents(ContentsType ct, const QStyleOption *opt, const QSize &size,
                           const QWidget *w) const override {
        QSize s = QProxyStyle::sizeFromContents(ct, opt, size, w);
        if (ct == CT_TabBarTab && barKind(w)) {
            s.setHeight(kTabBar);
            if (const auto *tab = qstyleoption_cast<const QStyleOptionTab *>(opt))
                if (barKind(w) == 1 &&
                    (tab->position == QStyleOptionTab::Beginning || tab->position == QStyleOptionTab::OnlyOneTab))
                    s.rwidth() += 4;
        }
        return s;
    }

    int pixelMetric(PixelMetric pm, const QStyleOption *opt, const QWidget *w) const override {
        switch (pm) {
        case PM_ScrollBarExtent:
            return 16;
        case PM_ScrollBarSliderMin:
            return 16;
        case PM_DefaultFrameWidth:
        case PM_ComboBoxFrameWidth:
        case PM_SpinBoxFrameWidth:
            return 2;
        case PM_ButtonShiftHorizontal:
        case PM_ButtonShiftVertical:
        case PM_TabBarTabShiftHorizontal:
        case PM_TabBarTabShiftVertical:
        case PM_TabBarTabOverlap:
        case PM_MenuBarPanelWidth:
        case PM_MenuBarItemSpacing:
            return 0;
        case PM_MenuPanelWidth:
            return 3;
        case PM_ToolBarFrameWidth:
            return 2;
        case PM_IndicatorWidth:
        case PM_IndicatorHeight:
            return 13;
        case PM_ExclusiveIndicatorWidth:
        case PM_ExclusiveIndicatorHeight:
            return 12;
        default:
            break;
        }
        return QProxyStyle::pixelMetric(pm, opt, w);
    }

    int styleHint(StyleHint sh, const QStyleOption *opt, const QWidget *w, QStyleHintReturn *ret) const override {
        switch (sh) {
        case SH_ComboBox_Popup:
        case SH_Menu_FlashTriggeredItem:
        case SH_ScrollBar_Transient:
            return 0;
        case SH_Widget_Animation_Duration:
            return 0;
        case SH_TabBar_Alignment:
            return Qt::AlignLeft;
        default:
            break;
        }
        return QProxyStyle::styleHint(sh, opt, w, ret);
    }

    void polish(QWidget *w) override {
        QProxyStyle::polish(w);
        if (qobject_cast<QAbstractButton *>(w) || qobject_cast<QTabBar *>(w))
            w->setAttribute(Qt::WA_Hover);
    }
    using QProxyStyle::polish;
};

// --- Windows of panels ---------------------------------------------------------------------

void matchViewport(QAbstractItemView *v);

// The editor's caption as upstream's: "<file> - Editor".
QString centerCaption(const QString &tab) {
    static const QString prefix = QStringLiteral("Editor: ");
    if (tab.startsWith(prefix))
        return tab.mid(prefix.size()) + QStringLiteral(" - Editor");
    return tab;
}

// Turns a main window's panels into windows while the chrome is on: each
// dock or tab group gets a caption and raised tabs, a raised border, and
// the panel last used has the navy caption.
class Windows : public QObject {
public:
    Windows(QMainWindow *w, QTabWidget *center) : QObject(w), m_win(w), m_center(center), m_focus(center) {
        m_center->setProperty("af2RetroWindow", true);
        m_center->tabBar()->setProperty("af2RetroBar", 2);
        // One filter on the application sees the window, its panels and
        // every press and focus change.
        qApp->installEventFilter(this);
        connect(Theme::instance(), &Theme::changed, this, &Windows::refresh);
        scan();
        refresh();
    }

    bool eventFilter(QObject *o, QEvent *e) override {
        const QEvent::Type t = e->type();
        if (o == m_win) {
            if (t == QEvent::ChildAdded || t == QEvent::LayoutRequest)
                schedule();
            return false;
        }
        if (!m_on)
            return false;
        if (t == QEvent::Polish) {
            if (auto *v = qobject_cast<QAbstractItemView *>(o))
                matchViewport(v);
            return false;
        }
        if (t == QEvent::MouseButtonPress || t == QEvent::FocusIn) {
            if (auto *wd = qobject_cast<QWidget *>(o); wd && wd->window() == m_win)
                follow(wd, t == QEvent::MouseButtonPress ? static_cast<QMouseEvent *>(e)->position().toPoint()
                                                         : QPoint(-1, -1));
            return false;
        }
        if (t != QEvent::Paint)
            return false;
        if (o == m_center) {
            paintCenter();
            return true;
        }
        if (!o->property("af2RetroSeen").toBool() && barKind(qobject_cast<QWidget *>(o)) != 1)
            return false; // not one of this window's
        if (auto *dock = qobject_cast<QDockWidget *>(o)) {
            paintDock(dock);
            return false;
        }
        if (auto *bar = qobject_cast<QTabBar *>(o); bar && barKind(bar) == 1) {
            paintBar(bar);
            return false;
        }
        if (auto *title = qobject_cast<Chrome::DockTitle *>(o)) {
            paintTitle(title);
            return true;
        }
        return false;
    }

private:
    void schedule() {
        if (m_pending)
            return;
        m_pending = true;
        QTimer::singleShot(0, this, [this] {
            m_pending = false;
            scan();
            if (m_on)
                plainFonts();
        });
    }

    // Watches docks, their titles and the main window's tab strips.
    void scan() {
        for (QDockWidget *d : m_win->findChildren<QDockWidget *>()) {
            d->setProperty("af2RetroSeen", true);
            if (auto *title = qobject_cast<Chrome::DockTitle *>(d->titleBarWidget()))
                adoptTitle(title);
            for (auto *title : d->findChildren<Chrome::DockTitle *>(Qt::FindDirectChildrenOnly))
                adoptTitle(title);
            const QMargins want = m_on ? QMargins(2, 0, 2, 2) : QMargins();
            if (d->contentsMargins() != want)
                d->setContentsMargins(want);
        }
        for (QTabBar *bar : m_win->findChildren<QTabBar *>(Qt::FindDirectChildrenOnly)) {
            if (barKind(bar) == 1)
                continue;
            bar->setProperty("af2RetroBar", 1);
            bar->setIconSize(bar->iconSize()); // its tabs measured again
        }
    }

    void adoptTitle(Chrome::DockTitle *title) {
        title->setProperty("af2RetroSeen", true);
        // The title and close button in a tab under the caption.
        if (QLayout *l = title->layout()) {
            const QMargins want = m_on ? QMargins(8, kCaption + 7, 4, 3) : QMargins(8, 3, 4, 3);
            if (l->contentsMargins() != want) {
                l->setContentsMargins(want);
                title->updateGeometry();
            }
        }
        if (m_on)
            if (auto *label = title->findChild<QLabel *>()) {
                QPalette p = label->palette();
                p.setColor(QPalette::WindowText, kDark);
                label->setPalette(p);
            }
    }

    void refresh() {
        m_on = on();
        scan();
        if (m_on) {
            plainFonts();
        } else {
            // The fonts the chrome had made plain, back as they were.
            for (QWidget *wd : m_win->findChildren<QWidget *>()) {
                const QVariant was = wd->property("af2RetroFont");
                if (was.isValid()) {
                    wd->setFont(was.value<QFont>());
                    wd->setProperty("af2RetroFont", QVariant());
                }
            }
            for (auto *title : m_win->findChildren<Chrome::DockTitle *>()) {
                QEvent ev(QEvent::PaletteChange); // its title's colour again
                QApplication::sendEvent(title, &ev);
            }
        }
        for (QWidget *wd : m_win->findChildren<QWidget *>())
            if (qobject_cast<QTabBar *>(wd) || qobject_cast<QDockWidget *>(wd))
                wd->update();
        m_center->update();
    }

    // As a 1995 program titled its tabs: as written, unspaced (upstream's
    // tab_text with `plain`). Fonts set in capitals become the plain font.
    void plainFonts() {
        for (QWidget *wd : m_win->findChildren<QWidget *>()) {
            const QFont f = wd->font();
            if (!(f.resolveMask() & QFont::CapitalizationResolved) || f.capitalization() != QFont::AllUppercase)
                continue;
            if (!wd->property("af2RetroFont").isValid())
                wd->setProperty("af2RetroFont", QVariant::fromValue(f));
            wd->setFont(QFont());
        }
        for (auto *title : m_win->findChildren<Chrome::DockTitle *>())
            adoptTitle(title);
    }

    QDockWidget *dockOf(QTabBar *bar, int i) const {
        if (i < 0)
            return nullptr;
        const auto id = bar->tabData(i).value<quintptr>();
        for (QDockWidget *d : m_win->findChildren<QDockWidget *>())
            if (reinterpret_cast<quintptr>(d) == id || (!id && d->windowTitle() == bar->tabText(i)))
                return d;
        return nullptr;
    }

    // The panel `wd` (pressed at `at`) belongs to becomes the focused one.
    void follow(QWidget *wd, QPoint at) {
        QWidget *got = nullptr;
        for (QWidget *x = wd; x && x != m_win; x = x->parentWidget()) {
            if (auto *bar = qobject_cast<QTabBar *>(x); bar && barKind(bar) == 1) {
                got = dockOf(bar, at.x() >= 0 && x == wd ? bar->tabAt(at) : bar->currentIndex());
                break;
            }
            if (qobject_cast<QDockWidget *>(x) || x == m_center) {
                got = x;
                break;
            }
        }
        if (!got || got == m_focus)
            return;
        m_focus = got;
        for (QWidget *x : m_win->findChildren<QWidget *>())
            if (barKind(x) == 1 || qobject_cast<Chrome::DockTitle *>(x))
                x->update();
        m_center->update();
    }

    // The page's top edge at `y` from `x0` to `x1`, broken under the chosen
    // tab (`gap`).
    static void pageEdge(QPainter &p, int x0, int x1, int y, QRect gap) {
        auto line = [&](int a, int b) {
            if (b > a)
                p.fillRect(QRect(a, y, b - a, 1), kWhite);
        };
        if (gap.isValid()) {
            line(x0, std::max(x0, gap.left()));
            x0 = gap.left() + gap.width();
        }
        line(x0, x1);
    }

    void paintCenter() {
        QPainter p(m_center);
        const QRect r = m_center->rect();
        p.fillRect(r, kFace);
        QTabBar *bar = m_center->tabBar();
        const int i = bar->currentIndex();
        paintCaption(p, QRect(3, 3, r.width() - 6, kCaption), centerCaption(bar->tabText(i)), m_focus == m_center);
        QRect gap;
        if (i >= 0)
            gap = bar->tabRect(i).translated(bar->pos());
        pageEdge(p, 2, r.width() - 2, kTabBar - 2, gap);
        paintEdge(p, r, Edge::Raised);
    }

    void paintDock(QDockWidget *dock) {
        QPainter p(dock);
        const QRect r = dock->rect();
        p.fillRect(r, kFace);
        const bool titled = qobject_cast<Chrome::DockTitle *>(dock->titleBarWidget()) &&
                            dock->titleBarWidget()->isVisible();
        // Under a tab strip the window's top is the strip's.
        p.setClipRect(r);
        paintEdge(p, titled ? r : r.adjusted(0, -4, 0, 0), Edge::Raised);
    }

    void paintBar(QTabBar *bar) {
        QPainter p(bar);
        const QRect r = bar->rect();
        p.fillRect(r, kFace);
        const int i = bar->currentIndex();
        QDockWidget *shown = dockOf(bar, i);
        bool focused = false;
        for (int k = 0; k < bar->count(); ++k)
            focused |= m_focus && dockOf(bar, k) == m_focus;
        paintCaption(p, QRect(3, 3, r.width() - 6, kCaption), shown ? shown->windowTitle() : bar->tabText(i),
                     focused);
        QRect gap;
        if (i >= 0) {
            gap = bar->tabRect(i);
            if (i == 0)
                gap.setLeft(gap.left() + 4);
        }
        pageEdge(p, 2, r.width() - 2, kTabBar - 2, gap);
        p.setClipRect(r);
        paintEdge(p, r.adjusted(0, 0, 0, 8), Edge::Raised);
    }

    void paintTitle(Chrome::DockTitle *title) {
        auto *dock = qobject_cast<QDockWidget *>(title->parentWidget());
        QPainter p(title);
        const QRect r = title->rect();
        paintCaption(p, QRect(1, 3, r.width() - 2, kCaption), dock ? dock->windowTitle() : QString(),
                     dock && dock == m_focus);
        // One tab round the title and its close button.
        int left = 2, right = 60;
        if (auto *label = title->findChild<QLabel *>()) {
            left = label->geometry().left() - 6;
            right = label->geometry().right() + 8;
        }
        for (auto *b : title->findChildren<QToolButton *>())
            if (b->isVisible())
                right = std::max(right, b->geometry().right() + 6);
        const QRect tab(left, kCaption + 5, right - left, kTabBar - 2 - (kCaption + 5));
        pageEdge(p, 0, r.width(), kTabBar - 2, tab);
        paintTab(p, tab, true);
    }

    QMainWindow *m_win;
    QTabWidget *m_center;
    QPointer<QWidget> m_focus;
    bool m_on = false;
    bool m_pending = false;
};

// An item view's viewport in its view's colours while the chrome is on
// (left alone where the code set its own).
void matchViewport(QAbstractItemView *v) {
    QWidget *vp = v->viewport();
    const bool ours = vp->property("af2RetroViewport").toBool();
    if (on()) {
        if (vp->testAttribute(Qt::WA_SetPalette) && !ours)
            return;
        QPalette pal = v->palette();
        pal.setResolveMask(~QPalette::ResolveMask(0)); // every role its own
        vp->setPalette(pal);
        vp->setProperty("af2RetroViewport", true);
    } else if (ours) {
        vp->setPalette(QPalette());
        vp->setProperty("af2RetroViewport", QVariant());
    }
}

} // namespace

bool on() { return Theme::instance()->lookString("chrome") == QLatin1String("win95"); }

void paintEdge(QPainter &p, const QRect &r, Edge e) {
    const Colours c = colours(e);
    ring(p, r, c.tl, c.br);
    if (c.tl2.isValid())
        ring(p, r.adjusted(1, 1, -1, -1), c.tl2, c.br2);
}

void paintPanel(QPainter &p, const QRect &r, const QColor &face, Edge e) {
    p.fillRect(r, face);
    paintEdge(p, r, e);
}

void paintCaption(QPainter &p, const QRect &r, const QString &title, bool focused) {
    if (r.width() < 8 || r.height() < 8)
        return;
    p.save();
    const QColor a = focused ? kNavy : kShadow, b = focused ? kCaptionEnd : QColor(181, 181, 181);
    const QColor text = focused ? kWhite : QColor(212, 208, 200);
    QLinearGradient g(r.topLeft(), r.topRight());
    g.setColorAt(0, a);
    g.setColorAt(1, b);
    p.fillRect(r, g);
    // Three buttons, 16 by 14, the close one set apart.
    const int bh = std::max(8, r.height() - 4), bw = bh + 2, y = r.top() + 2;
    const QRect close(r.left() + r.width() - 2 - bw, y, bw, bh);
    const QRect max = close.translated(-bw - 2, 0), min = max.translated(-bw, 0);
    int k = 0;
    for (const QRect &bt : {min, max, close}) {
        paintPanel(p, bt, kFace, Edge::Button);
        const QRect c = bt.adjusted(4, 3, -4, -3);
        switch (k++) {
        case 0:
            p.fillRect(QRect(c.left(), c.bottom() - 1, int(c.width() * 0.6), 2), kDark);
            break;
        case 1:
            p.setPen(kDark);
            p.setBrush(Qt::NoBrush);
            p.drawRect(c.adjusted(0, 0, -1, -1));
            p.fillRect(QRect(c.left(), c.top(), c.width(), 2), kDark);
            break;
        default: {
            p.save();
            p.setRenderHint(QPainter::Antialiasing);
            p.setPen(QPen(kDark, 1.6));
            const QRectF cf = QRectF(c).adjusted(0.5, 0, -0.5, 0);
            p.drawLine(cf.topLeft(), cf.bottomRight());
            p.drawLine(cf.topRight(), cf.bottomLeft());
            p.restore();
            break;
        }
        }
    }
    // Bold white type.
    const QRect room(r.left() + 6, r.top(), min.left() - 4 - (r.left() + 6), r.height());
    if (room.width() > 4) {
        QFont f = QApplication::font();
        f.setBold(true);
        f.setCapitalization(QFont::MixedCase);
        f.setLetterSpacing(QFont::PercentageSpacing, 100);
        f.setPixelSize(11);
        p.setFont(f);
        p.setPen(text);
        p.setClipRect(room);
        p.drawText(room, Qt::AlignLeft | Qt::AlignVCenter,
                   QFontMetrics(f).elidedText(title, Qt::ElideRight, room.width()));
    }
    p.restore();
}

QStyle *createStyle() { return new Style; }

QString styleSheet() {
    QColor desk = Theme::instance()->lookColor("backdrop_top");
    if (!desk.isValid())
        desk = QColor(0, 128, 128);
    // Only what the style cannot draw: the desktop between the windows,
    // the time display's well and the readouts' raised boxes.
    return QStringLiteral(R"(
QMainWindow { background: %1; }
QMainWindow::separator { background: %1; width: 4px; height: 4px; }
QFrame#TransportBar QLabel#Clock {
    background: #ffffff; color: #000000; padding: 1px 6px;
    border: 2px solid; border-color: #808080 #ffffff #ffffff #808080;
}
QFrame#TransportBar QLabel#Readout {
    padding: 2px 6px; border: 2px solid; border-color: #ffffff #000000 #000000 #ffffff;
}
)")
        .arg(desk.name());
}

// --- p2-motion: colour `c` in a disabled widget: halfway to the face, as
// egui's tint_color_towards (each channel halved, plus half the face's).
static QColor faded(const QColor &c) {
    return QColor(c.red() / 2 + kFace.red() / 2, c.green() / 2 + kFace.green() / 2, c.blue() / 2 + kFace.blue() / 2);
}
// --- end p2-motion

void applyPalettes() {
    // Item views' viewports don't inherit their view's class palette (under
    // a style sheet nothing is inherited): theirs is set while the chrome
    // is on, and dropped again after.
    auto viewports = [] {
        QTimer::singleShot(0, qApp, [] {
            for (QWidget *w : QApplication::allWidgets())
                if (auto *v = qobject_cast<QAbstractItemView *>(w))
                    matchViewport(v);
        });
    };
    if (!on()) {
        viewports();
        return;
    }
    // --- p2-motion: text on a navy highlight white (upstream's restyle turns
    // any text over one white), and a disabled widget's colours faded
    // halfway to the face as egui fades them (black text to grey 96, a white
    // field to 223). First: setting the application palette clears the
    // class palettes set below.
    const QColor offText = faded(kDark), offField = faded(kWhite);
    {
        QPalette app = QApplication::palette();
        for (QPalette::ColorGroup g : {QPalette::Active, QPalette::Inactive, QPalette::Disabled}) {
            app.setColor(g, QPalette::Highlight, kNavy);
            app.setColor(g, QPalette::HighlightedText, kWhite);
        }
        for (QPalette::ColorRole r : {QPalette::WindowText, QPalette::Text, QPalette::ButtonText})
            app.setColor(QPalette::Disabled, r, offText);
        QApplication::setPalette(app);
    }
    // --- end p2-motion
    QPalette field = QApplication::palette();
    for (QPalette::ColorGroup g : {QPalette::Active, QPalette::Inactive, QPalette::Disabled}) {
        const bool off = g == QPalette::Disabled;
        field.setColor(g, QPalette::Base, off ? offField : kWhite); // --- p2-motion: faded, as upstream's
        field.setColor(g, QPalette::Text, off ? offText : kDark);
        field.setColor(g, QPalette::Window, kFace);
        field.setColor(g, QPalette::Button, kFace);
        field.setColor(g, QPalette::ButtonText, off ? offText : kDark); // --- end p2-motion
        field.setColor(g, QPalette::Highlight, kNavy);
        field.setColor(g, QPalette::HighlightedText, kWhite);
        field.setColor(g, QPalette::PlaceholderText, kShadow);
    }
    for (const char *cls : {"QLineEdit", "QAbstractSpinBox", "QComboBox", "QComboBoxListView", "QTextEdit",
                            "QPlainTextEdit"})
        QApplication::setPalette(field, cls);
    // Lists and tables on the grey of the window, as upstream's.
    QPalette list = field;
    for (QPalette::ColorGroup g : {QPalette::Active, QPalette::Inactive, QPalette::Disabled}) {
        list.setColor(g, QPalette::Base, kFace);
        list.setColor(g, QPalette::AlternateBase, kLight);
    }
    QApplication::setPalette(list, "QAbstractItemView");
    viewports();
}

void install(QMainWindow *window, QTabWidget *center) { new Windows(window, center); }

} // namespace Retro
