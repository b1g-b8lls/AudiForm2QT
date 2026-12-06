// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.
// Adapted from AudiForm 2's app/src/level_hud.rs, © The Audiform2
// contributors, GPL-3.0-or-later.
#pragma once

#include <QElapsedTimer>
#include <QPointer>
#include <QTimer>
#include <QWidget>

class QLineEdit;
class Session;
class WaveformView;

// The heads-up level knob over the Waveform editor, as professional
// editors have it: a small floating panel at the top of the waveform with
// a level icon, a round knob, a "+0 dB" readout and a pin.
//
// Turning the knob (drag, the wheel over it, or a typed value after a
// double-click) changes the level of the time selection, or of the whole
// file when nothing is selected. While it turns the waveform is drawn
// scaled by the level waiting to be applied (nothing is processed); on
// release it applies as one undo step ("Amplify +3.0 dB") and the knob
// goes back to +0 dB. Like Amplify it may clip: the readout turns red
// when the loudest sample would go over 0 dBFS.
//
// Pinned (the default) it stays up; unpinned it shows while the pointer
// is over the editor view. It moves anywhere over the editor view (the
// waveform, and the spectrum too when it shows) by its grip; where it was
// left, the pin and View > Show HUD are kept in level_hud.json.
class LevelHud : public QWidget {
    Q_OBJECT
public:
    // `area` is the editor view (waveform and spectrum) it floats over;
    // `wave` draws the waiting level.
    LevelHud(Session *session, QWidget *area, WaveformView *wave, QWidget *parent);

    static constexpr int kWidth = 146, kHeight = 34;
    // Where the knob's centre is from the panel's left edge.
    static constexpr int kKnobX = 49;

    bool isShownPref() const { return m_shown; }
    bool isPinned() const { return m_pinned; }
    double pendingDb() const { return m_db; }
    // Sets the level waiting to apply (within the knob's travel).
    void setPending(double db);
    // Applies the waiting level (one undo step) and turns back to +0 dB.
    bool release();

public Q_SLOTS:
    // View > Show HUD.
    void setShownPref(bool on);
    void setPinned(bool on);
    // Shows or hides it and puts it where it belongs over the editor.
    void place();

Q_SIGNALS:
    void shownPrefChanged(bool on);

protected:
    void paintEvent(QPaintEvent *) override;
    void mousePressEvent(QMouseEvent *) override;
    void mouseMoveEvent(QMouseEvent *) override;
    void mouseReleaseEvent(QMouseEvent *) override;
    void mouseDoubleClickEvent(QMouseEvent *) override;
    void wheelEvent(QWheelEvent *) override;
    bool event(QEvent *) override;
    bool eventFilter(QObject *, QEvent *) override;

private:
    QRectF gripRect() const;
    QRectF knobRect() const;
    QRectF readoutRect() const;
    QRectF pinRect() const;
    void startTyping();
    void finishTyping(bool keep);
    void savePrefs() const;
    void showPending();
    bool busy() const;

    Session *m_session;
    QPointer<QWidget> m_area;
    WaveformView *m_wave;
    bool m_shown = true, m_pinned = true;
    QPointF m_offset; // from the top centre of the editor view
    double m_db = 0.0;
    double m_min = -40, m_max = 40;
    enum class Drag { None, Grip, Knob } m_drag = Drag::None;
    QPointF m_last;
    bool m_overArea = false;
    QTimer m_wheelRest;
    QLineEdit *m_edit = nullptr;
};
