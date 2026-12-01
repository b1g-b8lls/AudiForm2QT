// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.
#pragma once

#include <QWheelEvent>
#include <cmath>

// A wheel event reduced to what the editors' wheel rules need (see
// upstream app/src/zoom.rs, wheel_action).
struct WheelInput {
    bool ctrl, shift, alt;
    // A sideways wheel or swipe whose sideways part is the larger, with
    // Shift up.
    bool sideways;
    // Notches (one wheel click = 1.0); positive is away from the user or
    // to the right.
    double notches;

    explicit WheelInput(const QWheelEvent *e) {
        const Qt::KeyboardModifiers m = e->modifiers();
        ctrl = m & Qt::ControlModifier;
        shift = m & Qt::ShiftModifier;
        alt = m & Qt::AltModifier;
        QPoint d = e->angleDelta();
        // Qt turns the vertical wheel sideways while Alt is held on some
        // platforms; Alt is the amplitude zoom here, so take either axis.
        if (alt && d.y() == 0)
            d = {0, d.x()};
        sideways = !shift && !alt && std::abs(d.x()) > std::abs(d.y());
        notches = (sideways ? -d.x() : d.y()) / 120.0;
    }

    // 25% per notch, in for a wheel away from the user.
    double zoomFactor() const { return std::pow(1.25, notches); }
    // A tenth of the view per notch; a wheel away from the user (or a
    // swipe to the left) goes back in time.
    double scrollFraction() const { return -notches * 0.1; }
};
