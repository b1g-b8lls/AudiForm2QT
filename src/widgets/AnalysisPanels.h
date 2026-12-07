// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.
#pragma once

#include <QColor> // --- p2-look
#include <QPixmap>
#include <QWidget>
#include <functional>
#include <vector>

class LevelMeter;
class Project;
class QComboBox;
class QDoubleSpinBox;
class QLabel;
class QPushButton;
class QTimer;
class Session;

// The analysis panels (after AudiForm 2's). The live ones (Spectrum,
// Phase Wheel, Loudness) follow what is playing, and while stopped in the
// Waveform editor show the audio just before the cursor; they only work
// while they are shown.

// A panel that redraws on a timer while it is shown.
class LivePanel : public QWidget {
    Q_OBJECT
public:
    LivePanel(Session *session, int fps, QWidget *parent);

protected:
    virtual void refresh() = 0;
    void showEvent(QShowEvent *) override;
    void hideEvent(QHideEvent *) override;
    // The timer's pace: `fps` while sound moves (playing, recording),
    // slowly while stopped (the cursor moving refreshes it at once; the
    // slow tick picks up edits and the stopped Multitrack's mix landing).
    void retime();
    Session *m_session;
    QTimer *m_timer;
    int m_fps;
};

// Spectrum at the playhead: a line over a log frequency scale.
class SpectrumPanel : public LivePanel {
    Q_OBJECT
public:
    explicit SpectrumPanel(Session *session, QWidget *parent = nullptr);
    const std::vector<float> &bins() const { return m_bins; }
    int rate() const { return m_rate; }

protected:
    void refresh() override;
    void paintEvent(QPaintEvent *) override;
    QSize sizeHint() const override { return {320, 180}; }

private:
    std::vector<float> m_bins;
    int m_rate = 48000;
};

// --- p2-look: the user's own Phase Wheel colours (upstream's PhasePrefs
// `low` / `high`, kept in phase_wheel.json in the data folder). None
// chosen: the theme's (`phase_low` / `phase_high`), else red to magenta.
// The Visualizer's Theme colors take the user's own too.
namespace PhaseColors {
QColor userLow(); // invalid: none chosen
QColor userHigh();
void setUser(const QColor &low, const QColor &high); // invalid: back to the theme's
QColor low();
QColor high();
// From `low` to `high` up the colour wheel (hue rising), t in 0..1.
QColor ramp(const QColor &low, const QColor &high, double t);
} // namespace PhaseColors
// --- end p2-look

// Phase Wheel: each dot a band of frequencies, its distance from the
// centre the frequency, its angle the phase of "Compare to" against
// "Signal", its size the level; the bar under it the correlation.
class PhaseWheelPanel : public LivePanel {
    Q_OBJECT
public:
    explicit PhaseWheelPanel(Session *session, QWidget *parent = nullptr);
    float correlation() const { return m_correlation; }
    // The wheel's square and the correlation bar under it, for this size.
    QRectF wheelRect() const;
    QRectF correlationBar() const;

protected:
    void refresh() override;
    void paintEvent(QPaintEvent *) override;
    QSize sizeHint() const override { return {260, 300}; }

    void contextMenuEvent(QContextMenuEvent *) override; // --- p2-look: Colors...

private:
    QComboBox *m_a, *m_b;
    std::vector<float> m_bins;
    float m_correlation = 0;
    // The wheel's rings and cross, drawn once per size and colour.
    QPixmap m_grid;
    QString m_gridKey;
};

// Loudness: momentary, short-term and integrated loudness, range and
// true peak of what plays, against a delivery target, with the last
// minute of short-term loudness as a line.
class LoudnessPanel : public LivePanel {
    Q_OBJECT
public:
    explicit LoudnessPanel(Session *session, QWidget *parent = nullptr);

protected:
    void refresh() override;
    void paintEvent(QPaintEvent *) override;
    QSize sizeHint() const override { return {280, 240}; }

private:
    QComboBox *m_target;
    QLabel *m_values;
    std::vector<double> m_history; // short-term, newest last
};

// Level Statistics: Scan measures the selection or file (the mix in the
// Multitrack): integrated loudness, true and sample peak, RMS, DC offset.
class StatisticsPanel : public QWidget {
    Q_OBJECT
public:
    StatisticsPanel(Session *session, QWidget *parent = nullptr);
    void scan();
    QString resultText() const;

private:
    void updateButton();
    Session *m_session;
    QPushButton *m_scan;
    QLabel *m_result;
};

// Range: the selection and the view as start, end and duration, editable.
class RangePanel : public QWidget {
    Q_OBJECT
public:
    RangePanel(Session *session, Project *project, QWidget *parent = nullptr);

private:
    void load();
    void apply();
    Session *m_session;
    Project *m_project;
    QDoubleSpinBox *m_selA, *m_selB, *m_viewA, *m_viewB;
    QLabel *m_selLen, *m_viewLen;
    bool m_loading = false;

public:
    // The view of the editor in front (set by the main window).
    std::function<std::pair<double, double>()> viewRange;
    std::function<void(double, double)> setView;
};

// Levels: large stereo peak meters with a dB scale.
class LevelsPanel : public QWidget {
    Q_OBJECT
public:
    LevelsPanel(Session *session, QWidget *parent = nullptr);

private:
    LevelMeter *m_meter;
};
