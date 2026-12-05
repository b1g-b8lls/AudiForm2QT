// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.
#pragma once

#include <QList>
#include <QObject>
#include <QString>

class Session;

// The preferences views and the transport read (saved in QSettings under
// "prefs/", set in Edit > Preferences), with upstream's defaults.
class Prefs : public QObject {
    Q_OBJECT
public:
    enum TimeFormat { MinSec, Seconds, BarsBeats, Samples, Timecode };

    static Prefs *instance();

    static bool followPlayhead();
    static bool returnOnStop();
    static bool stopAtSelectionEnd();
    static bool hoverTime();
    static bool hoverFreq();
    static bool exclusiveSolo();
    static bool clipTails();
    static bool autoCrossfade();
    static bool linkCrossfades();
    static bool askBeforeSave();
    static bool startInMultitrack();
    static TimeFormat timeFormat();
    static void setTimeFormat(TimeFormat f);
    static QString formatName(TimeFormat f);
    // Interface Size (upstream's ui_scale and UI_SCALES): the window drawn
    // this many times its usual size, from the next start.
    static QList<double> uiScales();
    static double uiScale();
    static void setUiScale(double z);
    // Backups come on, once, for settings saved before they were on for
    // everyone (upstream's backups_on_once).
    static void carryBackupsOn();

    // `secs` as the clock shows it, in the time format chosen.
    static QString clock(Session *session, double secs);

    // Tells everything that reads these, after Preferences saved them.
    void notify() { Q_EMIT changed(); }

Q_SIGNALS:
    void changed();

private:
    Prefs() = default;
};
