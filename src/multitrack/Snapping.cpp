// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.
// Adapted from AudiForm 2's app/src/ruler.rs (snap_items, reach) and
// app/src/settings.rs (SnapStrength), © The Audiform2 contributors,
// GPL-3.0-or-later.
#include "multitrack/Snapping.h"

#include <QActionGroup>
#include <algorithm>
#include <QMenu>
#include <QSettings>

namespace {
// "multitrack/snap" has been the Snapping button's key from the start.
constexpr char kRuler[] = "multitrack/snap";
constexpr char kObjects[] = "multitrack/snapObjects";
constexpr char kStrength[] = "multitrack/snapStrength";
} // namespace

Snapping *Snapping::instance() {
    static Snapping *s = new Snapping;
    return s;
}

bool Snapping::ruler() { return QSettings().value(kRuler, true).toBool(); }
bool Snapping::objects() { return QSettings().value(kObjects, true).toBool(); }

Snapping::Strength Snapping::strength() {
    return static_cast<Strength>(std::clamp(QSettings().value(kStrength, int(Normal)).toInt(), 0, 2));
}

void Snapping::setRuler(bool on) {
    QSettings().setValue(kRuler, on);
    Q_EMIT instance()->changed();
}

void Snapping::setObjects(bool on) {
    QSettings().setValue(kObjects, on);
    Q_EMIT instance()->changed();
}

void Snapping::setStrength(Strength s) {
    QSettings().setValue(kStrength, int(s));
    Q_EMIT instance()->changed();
}

double Snapping::reach(double px) {
    switch (strength()) {
    case Weak:
        return px * 0.5;
    case Strong:
        return px * 2.0;
    case Normal:
        break;
    }
    return px;
}

void Snapping::fillMenu(QMenu *menu) {
    QAction *r = menu->addAction(tr("Snap to Ruler Marks"), [](bool on) { setRuler(on); });
    r->setCheckable(true);
    r->setChecked(ruler());
    r->setObjectName("SnapRuler");
    QAction *o = menu->addAction(tr("Snap to Clips, Markers and Playhead"), [](bool on) { setObjects(on); });
    o->setCheckable(true);
    o->setChecked(objects());
    o->setObjectName("SnapObjects");
    menu->addSeparator();
    menu->addSection(tr("Snap Strength"));
    auto *group = new QActionGroup(menu);
    const char *names[] = {QT_TR_NOOP("Weak"), QT_TR_NOOP("Normal"), QT_TR_NOOP("Strong")};
    for (int i = 0; i < 3; ++i) {
        QAction *a = menu->addAction(tr(names[i]), [i] { setStrength(static_cast<Strength>(i)); });
        a->setCheckable(true);
        a->setChecked(strength() == i);
        a->setActionGroup(group);
        a->setObjectName(QStringLiteral("SnapStrength%1").arg(i));
        a->setToolTip(tr("How near an edge has to come before it jumps to a mark"));
    }
    menu->setToolTipsVisible(true);
}
