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
    // View > Multitrack > Enable Clip Keyframe Editing: every audio clip
    // shows its volume and pan lines (upstream's clip_lines, on).
    static bool clipKeyframes();
    static void setClipKeyframes(bool on);
    // View > MIDI Velocity on Clips: MIDI clips show their notes'
    // velocities (upstream's midi_velocity_lines, off).
    static bool midiVelocityLines();
    static void setMidiVelocityLines(bool on);
    static bool autoCrossfade();
    static bool linkCrossfades();
    static bool askBeforeSave();
    static bool startInMultitrack();
    // A drawn theme draws the window's title bar too (TitleBar).
    static bool customTitleBar();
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

    // Theme performance (upstream's visuals_mode, theme_motion, anim_fps).
    // Visual effects: Auto (every effect, cut back on its own when this
    // device draws slowly), Full, Lite (no moving backdrop, glow or scan
    // lines).
    enum Visuals { VisualsAuto, VisualsFull, VisualsLite };
    static int visualsMode();
    static void setVisualsMode(int m);
    // Auto chose Lite for this device (until the app starts again or the
    // mode is chosen again).
    static bool autoLite();
    static void setAutoLite();
    static bool liteEffects();
    // A theme's moving backdrop (wind, waves, drifting light); off holds
    // it still.
    static bool themeMotion();
    // Whether the theme's backdrop moves: motion on and effects not Lite.
    static bool themeAnimates();
    // Frames a second for the theme's own animation while nothing else
    // moves (0: as fast as the screen shows them).
    static int animFps();
    static QList<int> animFpsChoices();

    // Tells everything that reads these, after Preferences saved them.
    void notify();

Q_SIGNALS:
    void changed();

private:
    Prefs() = default;
};
