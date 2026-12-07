// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.
#pragma once

#include <QIcon>
#include <QWidget>

class QDockWidget;
class QLabel;
class QMainWindow;
class QTabBar;
class QToolButton;

// AudiForm 2's window chrome, after upstream's egui_dock look: every panel
// headed by a tab (an upper-case, letter-spaced title over an accent line,
// with its own close button), drawn glyph icons that follow the theme, and
// the style sheet that frames the panels.
namespace Chrome {

enum class Glyph {
    Stop, Play, Pause, ToStart, Rewind, Forward, ToEnd, Record, Loop, Down,
    Move, Razor, IBeam, Box, Lasso, Brush, Spot,
    Undo, Redo, Save, Trash, Power, ZoomSel, ZoomFull, Plus, Minus,
    // Track headers.
    Speaker, Headphones, Mono, Polarity, Wave, Midi, Bus, Volume, Pan, In, Out, Monitor,
    // The strip over them.
    Mix, Routing, Metronome, Snap,
    // The transport's zoom buttons (upstream's ZoomGlyph, ui.rs): drawn
    // 24 x 16, a magnifier and what it zooms.
    ZoomAmpIn, ZoomAmpOut, ZoomTimeIn, ZoomTimeOut, ZoomOutFull, ZoomToSelection, ZoomTracksIn, ZoomTracksOut,
};

// Whether `g` is drawn wide (24 x 16) rather than square.
bool isWide(Glyph g);

// An icon drawn in the palette's text colour (accent when checked, dim
// when disabled), so it follows theme changes.
QIcon icon(Glyph g);

// Text that reads on `ground`: near-black or white, whichever contrasts
// more (WCAG relative luminance).
QColor inkOn(const QColor &ground);

// `want` when it reads on `ground` (contrast 3:1 or more), else text that
// does: inkOn(ground) eased toward the ground by `soften` (0..1), so dim
// text stays dimmer than full text.
QColor readable(const QColor &want, const QColor &ground, double soften = 0.0);

// The tab font: upper case, letter-spaced.
QFont tabFont(const QFont &base);

// A tab's small close button (×).
QToolButton *closeButton(QWidget *parent);

// The style sheet for a drawn theme (empty for the system look).
QString styleSheet(bool system);

// Sets up a main window's docks to look like upstream's: tab bars on
// top, closable, in the tab font; a dock alone gets a tab-like title, a
// tabbed one none (its tab heads it). Call once after the docks exist;
// it keeps itself up to date as they move.
void installDockChrome(QMainWindow *window);

// The title bar a dock alone shows: one tab with a close button.
class DockTitle : public QWidget {
    Q_OBJECT
public:
    explicit DockTitle(QDockWidget *dock);
    QSize sizeHint() const override;
    QSize minimumSizeHint() const override { return sizeHint(); }

protected:
    void paintEvent(QPaintEvent *) override;
    bool event(QEvent *e) override;

private:
    void sync();
    QDockWidget *m_dock;
    QLabel *m_label;
    QToolButton *m_close;
};

} // namespace Chrome
