// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.
#pragma once

#include <QColor>
#include <QJsonObject>
#include <QList>
#include <QObject>
#include <QPalette>
#include <QString>

// Themes (upstream's, plus the user's own `.af2theme` files in the data
// folder's `themes`): applied as the application's palette, plus the
// colours views draw that a palette has no role for. "System" keeps the
// desktop's own look.
class Theme : public QObject {
    Q_OBJECT
public:
    struct Entry {
        QString name, author, group;
    };
    struct Colors {
        bool system = true;
        QColor wave, waveCentre, playhead, marker, grid, selection;
        QColor meterLow, meterMid, meterHigh;
        QColor quiet; // the spectrum's quietest colour
        QList<QColor> trackColors;
        // Animation speed, reaction to the music, glow (0 = off each).
        double motion = 0, reactive = 0, glow = 0;
    };

    static Theme *instance();
    static QString dataDir();

    QList<Entry> list() const;
    QString current() const { return m_name; }
    // The widget style under the style sheet (Fusion for a drawn theme).
    QString styleName() const { return m_styleName; }
    const Colors &colors() const { return m_colors; }
    // The current theme whole, as upstream's theme file JSON (every field
    // the chrome draws from: backdrop, glass, pictures, title...). Empty
    // for the System theme, which draws no chrome of its own.
    const QJsonObject &look() const { return m_look; }
    // A field of it: a colour ([r, g, b]; invalid when absent or null), a
    // number, a string, a flag.
    QColor lookColor(const char *key) const;
    double lookNumber(const char *key, double fallback = 0) const;
    QString lookString(const char *key) const;
    bool lookFlag(const char *key) const;
    // Applies theme `name` (and remembers it). False when there is none.
    bool apply(const QString &name);
    void applySaved(); // the remembered theme, or System
    // Saves the current theme as a file of the user's own; its path, or
    // an error in `error`.
    QString saveCurrentAs(const QString &name, QString *error);
    // Copies a theme file in and applies it; its name ("" on failure).
    QString import(const QString &path, QString *error);
    // The visual effects preferences changed (Prefs::themeAnimates,
    // liteEffects): the theme's motion and glow follow them, and
    // everything drawing the chrome hears `changed`.
    void refreshEffects();
    // View > Theme Colors (upstream's hues): the current theme's main
    // light, second light and base tint (0..360), `own` true when they
    // are the user's own; setHues saves them for this theme and shows
    // them, an empty list going back to the theme's own colours.
    QList<double> hues(bool *own = nullptr) const;
    void setHues(const QList<double> &hues);

Q_SIGNALS:
    void changed();

private:
    Theme();
    QString m_name;
    void applyEffects();
    Colors m_colors;
    // The theme's own motion and glow, before the preferences still them.
    double m_motion = 0, m_glow = 0;
    QJsonObject m_look;
    QPalette m_systemPalette;
    QString m_systemStyle;
    QString m_styleName;
};
