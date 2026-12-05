// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.
// Adapted from AudiForm 2's app/src/ruler.rs (snap_items, reach) and
// app/src/settings.rs (SnapStrength), © The Audiform2 contributors,
// GPL-3.0-or-later.
#pragma once

#include <QObject>

class QMenu;

// The Multitrack's snapping choices (upstream 2.5.2's Snapping options),
// kept in QSettings: what dragged clip edges snap to (ruler marks; other
// clips, markers and the playhead) and how strongly. The Snapping button
// on the header strip turns ruler marks on and off; it and the time
// ruler's right-click menu offer the rest.
class Snapping : public QObject {
    Q_OBJECT
public:
    enum Strength { Weak, Normal, Strong };

    static Snapping *instance();
    static bool ruler();   // Snap to Ruler Marks
    static bool objects(); // Snap to Clips, Markers and Playhead
    static Strength strength();
    static void setRuler(bool on);
    static void setObjects(bool on);
    static void setStrength(Strength s);
    // How many pixels snapping reaches from its usual `px`, scaled by the
    // strength (Weak 0.5, Normal 1, Strong 2).
    static double reach(double px);
    // Upstream's snap_items: the two choices, then Snap Strength.
    static void fillMenu(QMenu *menu);

Q_SIGNALS:
    void changed();

private:
    Snapping() = default;
};
