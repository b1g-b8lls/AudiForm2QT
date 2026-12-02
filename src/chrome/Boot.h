// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.
#pragma once

#include <QElapsedTimer>
#include <QJsonObject>
#include <QPointer>
#include <QRectF>
#include <QWidget>
#include <optional>

class QPainter;
class QPalette;
namespace af2 {
class Editor;
}

// The boot sequence (upstream's hud::boot): for the first moments after
// start-up, over the whole window, either the standard one (rings ripple
// out, a grid draws itself in, the mark builds up and AUDIFORM 2 decodes
// letter by letter) or the theme's own splash (Splash), with the theme's
// jingle (Jingles). Any key or click skips it with a short fade. Shown
// when the theme's `intro` is on and Preferences' splash screens are.
namespace Boot {

// The standard boot's length (seconds); a themed splash runs Splash::kLen.
constexpr double kStandardLen = 2.1;

// How long theme `look`'s boot runs.
double length(const QJsonObject &look);
// Draws theme `look`'s boot over `screen` at `t` seconds since its first
// frame: `fade` (0..1) dims all of it, `pulse` is the chrome's beat flash.
void paint(QPainter &p, const QRectF &screen, const QJsonObject &look, double t, double fade, double pulse = 0.0);
// The standard boot (themes without a splash of their own).
void paintStandard(QPainter &p, const QRectF &screen, const QJsonObject &look, double t, double fade, double pulse = 0.0);
// What the System theme (whose look is empty) shows: its palette's colours.
QJsonObject systemLook(const QPalette &pal);
// The current theme's look, for the boot (the System theme's included).
QJsonObject currentLook();

// Whether the boot shows at this start: the theme's intro and the
// splash-screens preference on, and not a test or screenshot run (the
// offscreen platform, AF2_NO_BOOT or AF2_SCREENSHOT set).
bool wanted(const QJsonObject &look);

// Starts it over `window` (and its jingle through `editor`, if any).
// Returns the overlay, or null when it is not to show. The jingle plays
// even then (upstream plays it at start-up whatever the intro).
QWidget *start(QWidget *window, af2::Editor *editor);

// The overlay itself: a child over the whole window, deleted when done.
class Overlay : public QWidget {
    Q_OBJECT
public:
    Overlay(QWidget *window, const QJsonObject &look, af2::Editor *editor);
    ~Overlay() override;
    // Skips it: fades out in Jingles::kSkipFade (and the jingle with it).
    void skip();
    bool skipped() const { return m_skippedAt.has_value(); }
    // Seconds since its first frame (0 before).
    double elapsed() const;

protected:
    void paintEvent(QPaintEvent *) override;
    void mousePressEvent(QMouseEvent *) override;
    bool eventFilter(QObject *o, QEvent *e) override;

private:
    void step();
    QJsonObject m_look;
    af2::Editor *m_editor;
    QElapsedTimer m_since;
    std::optional<double> m_skippedAt;
    bool m_jingled = false;
};

} // namespace Boot
