// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.
#include "Prefs.h"

#include "Session.h"
#include "TimeFormat.h"
#include "rust/cxx.h"
#include "af2_bridge_cxx/lib.h"

#include <QCoreApplication>
#include <QSettings>

#include <cmath>

namespace {
bool flag(const char *key, bool def) { return QSettings().value(QLatin1String("prefs/") + QLatin1String(key), def).toBool(); }
} // namespace

Prefs *Prefs::instance() {
    static Prefs *p = [] {
        auto *x = new Prefs;
        x->setParent(QCoreApplication::instance());
        return x;
    }();
    return p;
}

bool Prefs::followPlayhead() { return flag("followPlayhead", true); }
bool Prefs::returnOnStop() { return flag("returnOnStop", false); }
bool Prefs::stopAtSelectionEnd() { return flag("stopAtSelectionEnd", true); }
bool Prefs::hoverTime() { return flag("hoverTime", true); }
bool Prefs::hoverFreq() { return flag("hoverFreq", true); }
bool Prefs::exclusiveSolo() { return flag("exclusiveSolo", false); }
bool Prefs::clipTails() { return flag("clipTails", true); }
bool Prefs::autoCrossfade() { return flag("autoCrossfade", true); }
bool Prefs::linkCrossfades() { return flag("linkCrossfades", true); }
bool Prefs::askBeforeSave() { return flag("askBeforeSave", false); }
bool Prefs::startInMultitrack() { return flag("startInMultitrack", false); }

Prefs::TimeFormat Prefs::timeFormat() {
    return static_cast<TimeFormat>(std::clamp(QSettings().value("prefs/timeFormat", 0).toInt(), 0, 4));
}

void Prefs::setTimeFormat(TimeFormat f) {
    QSettings().setValue("prefs/timeFormat", static_cast<int>(f));
    instance()->notify();
}

QString Prefs::formatName(TimeFormat f) {
    switch (f) {
    case MinSec: return QCoreApplication::translate("Prefs", "Minutes and Seconds");
    case Seconds: return QCoreApplication::translate("Prefs", "Seconds");
    case BarsBeats: return QCoreApplication::translate("Prefs", "Bars and Beats");
    case Samples: return QCoreApplication::translate("Prefs", "Samples");
    case Timecode: return QCoreApplication::translate("Prefs", "Timecode (30 fps)");
    }
    return {};
}

QString Prefs::clock(Session *session, double secs) {
    secs = std::isfinite(secs) ? std::max(0.0, secs) : 0.0;
    switch (timeFormat()) {
    case MinSec:
        return formatTime(secs);
    case Seconds:
        return QString::number(secs, 'f', 3);
    case BarsBeats: {
        const rust::String s = session->editor().format_bars(secs);
        return QString::fromUtf8(s.data(), static_cast<qsizetype>(s.size()));
    }
    case Samples: {
        const int rate = session->isMultitrack() ? static_cast<int>(session->editor().mt_rate())
                                                 : std::max(1, session->rate());
        return QString::number(static_cast<qint64>(std::llround(secs * std::max(1, rate))));
    }
    case Timecode: {
        const qint64 frames = static_cast<qint64>(std::floor(secs * 30.0 + 1e-6));
        const qint64 f = frames % 30, s = frames / 30;
        return QStringLiteral("%1:%2:%3:%4")
            .arg(s / 3600, 2, 10, QLatin1Char('0'))
            .arg((s / 60) % 60, 2, 10, QLatin1Char('0'))
            .arg(s % 60, 2, 10, QLatin1Char('0'))
            .arg(f, 2, 10, QLatin1Char('0'));
    }
    }
    return formatTime(secs);
}
