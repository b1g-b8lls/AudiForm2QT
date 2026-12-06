// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.
#pragma once

#include <QImage>
#include <QPointer>
#include <vector>

#include "views/SpectralTools.h"
#include "views/TimeLaneView.h"

class QFrame;
class QMenu;
class QWheelEvent;
class QToolButton;

// Every channel's spectrogram, stacked, over the shown time. Pictures are
// rendered on a worker thread from a snapshot of the audio; until a new
// one arrives the last one is drawn stretched to where its time now
// falls, so zooming and scrolling never wait. Right-click for the
// frequency scale and analysis size.
//
// With a spectral tool chosen (upstream's spectral_select.rs): Box, Lasso
// and Brush Select draw shapes in time x frequency (Shift adds to the
// selection), Spot Repair paints and repairs on release, and dragging an
// edge or corner of the selection's outline stretches it, and dragging
// from inside it moves it (keeping its size in Hz). Alt with the brush
// paints the selection away; the wheel sizes the brush. Shapes reach
// behind the frequency scale. A selection drawn in one channel's band
// shows in every band switched on (only those are edited); a small bar
// over it offers Play and the edits.
class SpectralView : public TimeLaneView {
    Q_OBJECT
public:
    SpectralView(Session *session, TimeView *view, SpectralTools *tools, QWidget *parent = nullptr);
    QSize sizeHint() const override { return {800, 220}; }

    int logStep() const { return m_logStep; }
    void setLogStep(int step);
    int fftSize() const { return m_fft; }
    void setFftSize(int size);
    // A render is running (for tests).
    bool isRendering() const { return m_busy; }
    // The last picture and the state it shows (for tests).
    const QImage &image() const { return m_image; }
    // The selection's action bar (for tests).
    QFrame *actionBar() const { return m_bar; }

    // Screen <-> selection space, for band `k` (tests use them too).
    QPointF toScreen(int band, double t, double u) const;
    QString pointerExtra(QPointF pos) const override;
    double uAt(int band, double y) const;

Q_SIGNALS:
    void rendered();

protected:
    void drawContent(QPainter &p, qreal dpr) override;
    void paintOverlay(QPainter &p) override;
    int laneCount() const override;
    QColor cursorColor() const override { return QColor(255, 255, 255, 200); }
    QColor dimColor() const override { return QColor(0, 0, 0, 175); }
    void contextMenuEvent(QContextMenuEvent *) override;
    void mousePressEvent(QMouseEvent *) override;
    void mouseMoveEvent(QMouseEvent *) override;
    void mouseReleaseEvent(QMouseEvent *) override;
    void leaveEvent(QEvent *) override;
    void wheelEvent(QWheelEvent *) override;
    void resizeEvent(QResizeEvent *) override;

private:
    struct Key {
        qint64 doc = -1; // versions count per file: two files can share one
        quint64 version = 0;
        double start = 0, length = 0;
        int cols = 0, rows = 0, fft = 0, logStep = 0;
        quint64 zoom = 0; // --- chrome: the frequency zoom's version
        bool operator==(const Key &) const = default;
    };
    Key currentKey(qreal dpr) const;
    void request(const Key &key);
    void finished(const Key &key, const QImage &image);
    void drawScale(QPainter &p, double top, double h);
    // The colour of the picture under the frequency scale near `y`
    // (the right-hand columns, row by row: upstream's spectro_edge).
    QList<QColor> groundAt(double y) const;
    // Typed low and high edges of the selection, for the right-click menu.
    void addEdgeEditors(QMenu &menu);

    // --- The spectral selection ---
    struct Edges {
        bool l = false, r = false, t = false, b = false;
        bool any() const { return l || r || t || b; }
    };
    double bandHeight() const;
    double nyquist() const;
    bool stretchable() const;
    // The outline's edges under `pos`, if any.
    Edges edgeAt(const QPointF &pos) const;
    Qt::CursorShape edgeCursor(Edges e) const;
    void updateSelectionPicture();
    void placeBar();
    void runAction(int action, const QString &label);

    int m_logStep;
    int m_fft;
    QImage m_image;
    Key m_imageKey;
    bool m_busy = false;

    SpectralTools *m_tools;
    enum class Gesture { None, Pending, Drawing, Stretching, Moving };
    Gesture m_gesture = Gesture::None;
    int m_band = 0;           // the band the gesture started in
    QPointF m_pressPos;
    QPointF m_lastPos;        // last point added to a lasso or stroke
    bool m_shift = false;
    bool m_erase = false;     // Alt with the brush: paints the selection away
    std::vector<QColor> m_edge; // the picture's colour under the scale, per image row
    QPointF m_hover{-1, -1};  // for the brush outline

    // The selection drawn for one band, and what it was drawn for.
    QImage m_selImage;
    std::vector<QLineF> m_selLines; // 0..1 across and down
    struct SelKey {
        quint64 version = 0;
        double start = 0, length = 0;
        int cols = 0, rows = 0, logStep = 0;
        quint64 zoom = 0; // --- chrome: the frequency zoom's version
        bool operator==(const SelKey &) const = default;
    } m_selKey;

    QFrame *m_bar = nullptr;
    QList<QToolButton *> m_barEdits;

    // --- chrome: the frequency zoom (upstream waveform.rs over zoom.rs's
    // SpecView): the wheel over the spectrum zooms the frequencies at the
    // pointer, dragging the scale slides through them when zoomed in, and
    // the right-click menu zooms in, out and back.
public:
    // The frequencies shown changed: draw again.
    void frequencyZoomed();
    // Zooms the frequencies by wheel `notches` around the one at `y`.
    void zoomFrequencyAt(double y, double notches);
private:
    // The selection tools take the pointer at `pos` (an edge or the
    // inside of the spectral selection), not the frequency scale.
    bool toolsTake(const QPointF &pos) const;
    bool m_panning = false;
    double m_panY = 0;
    // --- end chrome
};
