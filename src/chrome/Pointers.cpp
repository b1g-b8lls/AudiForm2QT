// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.
// After AudiForm 2's app/src/pointers.rs and hwcursor.rs (the sets, their
// hotspots, the cursor mapping, density and scale picking); © The
// Audiform2 contributors, GPL-3.0-or-later.
#include "chrome/Pointers.h"

#include "Theme.h"

#include <QApplication>
#include <QEvent>
#include <QHash>
#include <QImage>
#include <QPixmap>
#include <QPointer>
#include <QSet>
#include <QSettings>
#include <QWidget>
#include <cmath>

namespace Pointers {

namespace {

struct Pic {
    Kind kind;
    const char *file; // its name in :/af2/pointers/<set>-<file>@Nx.png
    int x, y;         // hotspot, CSS pixels of the 1x picture
};
struct Set {
    const char *name;
    bool pixel; // pixel art: whole screen pixels, nearest-neighbour
    QList<Pic> pics;
};

// Hotspots from Audiform's theme files, as upstream lists them.
const QList<Set> &sets() {
    static const QList<Set> s{
        {"glass",
         false,
         {{Kind::Arrow, "arrow", 3, 2},
          {Kind::Text, "text", 10, 10},
          {Kind::Ew, "ew", 10, 10},
          {Kind::Ns, "ns", 10, 10},
          {Kind::Nwse, "nwse", 10, 10},
          {Kind::Nesw, "nesw", 10, 10},
          {Kind::Grab, "grab", 10, 10},
          {Kind::Grabbing, "grabbing", 10, 10},
          {Kind::Move, "move", 10, 10},
          {Kind::TrimLeft, "trim-left", 8, 8},
          {Kind::TrimRight, "trim-right", 8, 8}}},
        {"phosphor",
         true,
         {{Kind::Arrow, "arrow", 2, 2},
          {Kind::Text, "text", 7, 10},
          {Kind::Ew, "ew", 11, 5},
          {Kind::Ns, "ns", 5, 11},
          {Kind::Nwse, "nwse", 9, 9},
          {Kind::Nesw, "nesw", 9, 9},
          {Kind::Grab, "grab", 10, 9},
          {Kind::Grabbing, "grabbing", 10, 7},
          {Kind::Move, "move", 10, 10},
          {Kind::TrimLeft, "trim-left", 8, 8},
          {Kind::TrimRight, "trim-right", 8, 8}}},
        {"mall",
         false,
         {{Kind::Arrow, "arrow", 2, 1},
          {Kind::Text, "text", 8, 8},
          {Kind::Ew, "ew", 8, 8},
          {Kind::Ns, "ns", 8, 8},
          {Kind::Nwse, "nwse", 8, 8},
          {Kind::Nesw, "nesw", 8, 8},
          {Kind::Grab, "grab", 8, 8},
          {Kind::Grabbing, "grabbing", 8, 8},
          {Kind::Busy, "busy", 8, 8},
          {Kind::Move, "move", 8, 8},
          {Kind::TrimLeft, "trim-left", 8, 8},
          {Kind::TrimRight, "trim-right", 8, 8}}},
    };
    return s;
}

const Set *findSet(const QString &name) {
    for (const Set &s : sets())
        if (name == QLatin1String(s.name))
            return &s;
    return nullptr;
}

// The picture for `kind`, or the set's arrow when it has none.
const Pic *pic(const Set &s, Kind kind) {
    for (const Pic &p : s.pics)
        if (p.kind == kind)
            return &p;
    for (const Pic &p : s.pics)
        if (p.kind == Kind::Arrow)
            return &p;
    return nullptr;
}

// Screen pixels per CSS pixel of the picture (hwcursor.rs density): pixel
// art in whole or half steps.
double density(const Set &s, qreal dpr) {
    const double d = dpr;
    return s.pixel ? std::max(std::round(d * 2.0), 1.0) / 2.0 : d;
}

const char *kOriginal = "af2PointerShape"; // the standard shape a widget asked for
const char *kAuto = "af2PointerAuto";      // a window's arrow, put there by us

QString g_active;
bool g_installed = false;
QSet<qint64> g_ours; // our cursors' pictures (QPixmap::cacheKey)

bool ours(const QCursor &c) { return c.shape() == Qt::BitmapCursor && g_ours.contains(c.pixmap().cacheKey()); }

class Watcher : public QObject {
public:
    using QObject::QObject;

    bool eventFilter(QObject *o, QEvent *e) override {
        if (m_busy || (e->type() != QEvent::CursorChange && e->type() != QEvent::Show) || !o->isWidgetType())
            return false;
        auto *w = static_cast<QWidget *>(o);
        if (e->type() == QEvent::Show) {
            if (plainWindow(w))
                windowArrow(w);
            return false;
        }
        if (!w->testAttribute(Qt::WA_SetCursor)) { // unsetCursor()
            w->setProperty(kOriginal, QVariant());
            w->setProperty(kAuto, QVariant());
            if (w->isWindow())
                windowArrow(w);
            return false;
        }
        const Qt::CursorShape shape = w->cursor().shape();
        if (ours(w->cursor())) // ours again (Qt re-announces a cursor at times)
            return false;
        if (!kindFor(shape)) { // a picture of its own, or a blank
            w->setProperty(kOriginal, QVariant());
            w->setProperty(kAuto, QVariant());
            return false;
        }
        w->setProperty(kOriginal, int(shape));
        w->setProperty(kAuto, QVariant());
        if (!g_active.isEmpty())
            put(w, cursor(shape));
        return false;
    }

    // A window showing the standard arrow, none of its own (Qt keeps
    // WA_SetCursor on a window even after unsetCursor()).
    static bool plainWindow(QWidget *w) {
        return w->isWindow() && !w->property(kOriginal).isValid() &&
               (!w->testAttribute(Qt::WA_SetCursor) || w->cursor().shape() == Qt::ArrowCursor);
    }

    // The theme's arrow on a window that has no cursor of its own.
    void windowArrow(QWidget *w) {
        if (g_active.isEmpty())
            return;
        put(w, cursor(Qt::ArrowCursor));
        w->setProperty(kOriginal, int(Qt::ArrowCursor));
        w->setProperty(kAuto, true);
    }

    // Every widget again, for the set in use now.
    void refresh() {
        const QString want = activeSet();
        if (want == g_active)
            return;
        g_active = want;
        for (QWidget *w : QApplication::allWidgets()) {
            const QVariant orig = w->property(kOriginal);
            if (!orig.isValid()) {
                if (plainWindow(w))
                    windowArrow(w);
                continue;
            }
            if (w->property(kAuto).toBool() && g_active.isEmpty()) {
                m_busy = true;
                w->unsetCursor();
                m_busy = false;
                w->setProperty(kOriginal, QVariant());
                w->setProperty(kAuto, QVariant());
                continue;
            }
            put(w, cursor(static_cast<Qt::CursorShape>(orig.toInt())));
        }
    }

private:
    void put(QWidget *w, const QCursor &c) {
        m_busy = true;
        w->setCursor(c);
        m_busy = false;
    }
    bool m_busy = false;
};

Watcher *g_watcher = nullptr;

} // namespace

std::optional<Kind> kindFor(Qt::CursorShape shape) {
    switch (shape) {
    case Qt::BlankCursor:
    case Qt::BitmapCursor:
    case Qt::CustomCursor: return std::nullopt;
    case Qt::IBeamCursor: return Kind::Text;
    case Qt::SizeHorCursor:
    case Qt::SplitHCursor: return Kind::Ew;
    case Qt::SizeVerCursor:
    case Qt::SplitVCursor: return Kind::Ns;
    case Qt::SizeFDiagCursor: return Kind::Nwse;
    case Qt::SizeBDiagCursor: return Kind::Nesw;
    case Qt::OpenHandCursor: return Kind::Grab;
    case Qt::ClosedHandCursor: return Kind::Grabbing;
    case Qt::SizeAllCursor: return Kind::Move;
    case Qt::WaitCursor:
    case Qt::BusyCursor: return Kind::Busy;
    default: return Kind::Arrow; // upstream: everything else is the arrow
    }
}

bool has(const QString &set, Kind kind) {
    const Set *s = findSet(set);
    if (!s)
        return false;
    for (const Pic &p : s->pics)
        if (p.kind == kind)
            return true;
    return false;
}

QPoint hotspot(const QString &set, Kind kind) {
    const Set *s = findSet(set);
    const Pic *p = s ? pic(*s, kind) : nullptr;
    return p ? QPoint(p->x, p->y) : QPoint(-1, -1);
}

QCursor themed(const QString &set, Kind kind, qreal dpr) {
    const Set *s = findSet(set);
    const Pic *p = s ? pic(*s, kind) : nullptr;
    if (!p)
        return QCursor(Qt::ArrowCursor);
    const double d = density(*s, dpr);
    const QString key = QStringLiteral("%1-%2@%3").arg(set, QLatin1String(p->file)).arg(d);
    static QHash<QString, QCursor> cache;
    if (auto it = cache.constFind(key); it != cache.constEnd())
        return *it;
    // The 2x picture up to twice the CSS size, the 3x above (scale_index).
    const int f = d <= 2.0 ? 2 : 3;
    QImage src(QStringLiteral(":/af2/pointers/%1-%2@%3x.png").arg(set, QLatin1String(p->file)).arg(f));
    if (src.isNull())
        return QCursor(Qt::ArrowCursor);
    const QSize px(std::max(1, int(std::lround(src.width() / double(f) * d))),
                   std::max(1, int(std::lround(src.height() / double(f) * d))));
    if (px != src.size())
        src = src.scaled(px, Qt::IgnoreAspectRatio, s->pixel ? Qt::FastTransformation : Qt::SmoothTransformation);
    QPixmap pm = QPixmap::fromImage(src);
    pm.setDevicePixelRatio(dpr);
    const QCursor c(pm, int(std::lround(p->x * d / dpr)), int(std::lround(p->y * d / dpr)));
    cache.insert(key, c);
    g_ours.insert(c.pixmap().cacheKey());
    return c;
}

QCursor cursor(Qt::CursorShape shape) {
    const std::optional<Kind> k = kindFor(shape);
    if (g_active.isEmpty() || !k)
        return QCursor(shape);
    const qreal dpr = qApp ? qApp->devicePixelRatio() : 1.0;
    return themed(g_active, *k, dpr);
}

bool enabled() { return QSettings().value(QStringLiteral("view/themePointers"), true).toBool(); }

void setEnabled(bool on) {
    QSettings().setValue(QStringLiteral("view/themePointers"), on);
    if (g_watcher)
        g_watcher->refresh();
}

QString activeSet() {
    if (!g_installed)
        return {};
    const QString set = Theme::instance()->lookString("pointers");
    return enabled() && findSet(set) ? set : QString();
}

void install() {
    if (g_installed || !qApp)
        return;
    g_installed = true;
    g_watcher = new Watcher(qApp);
    qApp->installEventFilter(g_watcher);
    QObject::connect(Theme::instance(), &Theme::changed, g_watcher, [] { g_watcher->refresh(); });
    g_watcher->refresh();
}

} // namespace Pointers
