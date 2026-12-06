// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.
// Adapted from AudiForm 2's app/src/visualizer.rs (the panel).
#pragma once

#include <QImage>
#include <QWidget>

#include "rust/cxx.h"

class QCheckBox;
class QComboBox;
class QSlider;
class QTimer;
class Session;
namespace af2 {
struct Viz;
struct VizColors;
}

// The Visualizer (Window > Visualizer): moving pictures that follow what
// is playing. A look (Lava Lamp, Bars, Waves, Plasma, Ripples, Starfield,
// Radial, TV Dancer, Ragdoll), a set of colours, how strongly it reacts,
// how many pictures a second; "Change every 30 seconds" steps through the
// looks. While stopped it keeps moving gently and shows the audio just
// before the playhead. It only draws while shown. Upstream's own looks
// draw each picture (af2_upstream_app); this shows it and the controls.
class VisualizerPanel : public QWidget {
    Q_OBJECT
public:
    explicit VisualizerPanel(Session *session, QWidget *parent = nullptr);
    ~VisualizerPanel() override;

    // For tests.
    const QImage &picture() const { return m_image; }
    QRect pictureRect() const;
    void tick();

protected:
    void paintEvent(QPaintEvent *) override;
    void resizeEvent(QResizeEvent *) override;
    void showEvent(QShowEvent *) override;
    void hideEvent(QHideEvent *) override;
    void mouseMoveEvent(QMouseEvent *) override;
    void mousePressEvent(QMouseEvent *) override;
    void mouseReleaseEvent(QMouseEvent *) override;
    void leaveEvent(QEvent *) override;
    QSize sizeHint() const override { return {360, 260}; }

private:
    void layoutControls();
    void syncControls();
    void syncCursor();
    af2::VizColors colors() const;
    Session *m_session;
    rust::Box<af2::Viz> m_viz;
    QTimer *m_timer;
    QList<QWidget *> m_pairs; // each label with its control
    int m_controlsH = 0;
    QComboBox *m_look, *m_scheme, *m_fps;
    QSlider *m_sens;
    QCheckBox *m_auto;
    QImage m_image;
    QPointF m_pointer;
    bool m_hover = false, m_held = false;
};
