// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.
#include "Prefs.h"

#include "Session.h"
#include "TimeFormat.h"
#include "rust/cxx.h"
#include "af2_bridge_cxx/lib.h"

#include <QCoreApplication>
#include <QHash>
#include <QSettings>

#include "Theme.h"

#include <algorithm>
#include <cmath>

namespace {
// The settings read so far: the views ask for them every tick (opening
// the settings each time cost more than drawing). Everything that writes
// them calls notify(), which forgets them.
QHash<QString, QVariant> &cache() {
    static QHash<QString, QVariant> c;
    return c;
}
QVariant value(const QString &key, const QVariant &def) {
    auto it = cache().constFind(key);
    if (it == cache().cend())
        it = cache().insert(key, QSettings().value(key, def));
    return *it;
}
bool flag(const char *key, bool def) { return value(QLatin1String("prefs/") + QLatin1String(key), def).toBool(); }
bool g_autoLite = false;
} // namespace

void Prefs::notify() {
    cache().clear();
    Q_EMIT changed();
}

int Prefs::visualsMode() { return std::clamp(value(QStringLiteral("prefs/visuals"), 0).toInt(), 0, 2); }

void Prefs::setVisualsMode(int m) {
    QSettings().setValue("prefs/visuals", std::clamp(m, 0, 2));
    g_autoLite = false;
    instance()->notify();
    Theme::instance()->refreshEffects();
}

bool Prefs::autoLite() { return g_autoLite; }

void Prefs::setAutoLite() {
    if (g_autoLite)
        return;
    g_autoLite = true;
    instance()->notify();
    Theme::instance()->refreshEffects();
}

bool Prefs::liteEffects() {
    const int m = visualsMode();
    return m == VisualsLite || (m == VisualsAuto && g_autoLite);
}

bool Prefs::themeMotion() { return flag("themeMotion", true); }

bool Prefs::themeAnimates() { return themeMotion() && !liteEffects(); }

QList<int> Prefs::animFpsChoices() { return {15, 24, 30, 60, 0}; }

int Prefs::animFps() {
    const int f = value(QStringLiteral("prefs/animFps"), 30).toInt();
    return animFpsChoices().contains(f) ? f : 30;
}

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
bool Prefs::clipKeyframes() { return flag("clipKeyframes", true); }
void Prefs::setClipKeyframes(bool on) {
    QSettings().setValue("prefs/clipKeyframes", on);
    instance()->notify();
}
bool Prefs::midiVelocityLines() { return flag("midiVelocityLines", false); }
void Prefs::setMidiVelocityLines(bool on) {
    QSettings().setValue("prefs/midiVelocityLines", on);
    instance()->notify();
}
bool Prefs::autoCrossfade() { return flag("autoCrossfade", true); }
bool Prefs::linkCrossfades() { return flag("linkCrossfades", true); }
bool Prefs::askBeforeSave() { return flag("askBeforeSave", false); }
bool Prefs::startInMultitrack() { return flag("startInMultitrack", false); }
bool Prefs::customTitleBar() { return flag("customTitleBar", true); }

QList<double> Prefs::uiScales() { return {0.75, 0.9, 1.0, 1.1, 1.25, 1.5, 1.75, 2.0, 2.5}; }

double Prefs::uiScale() {
    // The listed size nearest the saved one.
    const double want = QSettings().value("prefs/uiScale", 1.0).toDouble();
    double best = 1.0;
    for (double z : uiScales())
        if (std::abs(z - want) < std::abs(best - want))
            best = z;
    return best;
}

void Prefs::setUiScale(double z) { QSettings().setValue("prefs/uiScale", z); }

void Prefs::carryBackupsOn() {
    QSettings s;
    if (!s.value("prefs/backupsOnOnce", false).toBool()) {
        s.setValue("prefs/backups", true);
        s.setValue("prefs/backupsOnOnce", true);
    }
}

Prefs::TimeFormat Prefs::timeFormat() {
    return static_cast<TimeFormat>(std::clamp(value(QStringLiteral("prefs/timeFormat"), 0).toInt(), 0, 4));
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
