// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.
#pragma once

#include <QHash>
#include <QWidget>

#include "Project.h"

class Knob;
class QComboBox;
class QLabel;
class QLineEdit;
class QMenu;
class QPushButton;
class QTimer;
class QToolButton;
class TrackHeader;

// The track headers beside the Multitrack's lanes, scrolled with them:
// per track its name (double-click to rename), Mute and Solo (Ctrl+click
// Solo: this one only), volume and pan, and on right-click its output,
// sends, colour, order and Delete. Drag a header's bottom edge to resize
// the track (double-click it: the usual height). Drag a header by its
// name or an empty part up or down to move the track (upstream drags the
// colour tab; "Move track").
class TrackHeaders : public QWidget {
    Q_OBJECT
public:
    static constexpr int kWidth = 210;
    // What the headers show under the name, as upstream's strip picks:
    // the mix (level, pan, input, output), the routing, or the racks.
    enum View { Mix, Routing, Effects };
    static View view();
    void setView(View v);

    explicit TrackHeaders(Project *project, QWidget *parent = nullptr);
    QSize sizeHint() const override { return {kWidth, 200}; }
    void setScroll(int px);
    TrackHeader *header(int row) const;
    // --- hdr: moving a track by dragging its header
    void beginMove(TrackHeader *h, const QPoint &global);
    void dragMove(const QPoint &global);
    void endMove(bool drop);
    bool moving() const { return m_moving != nullptr; }
    // The gap the dragged track would land in, 0 (above all) .. n (below all).
    int dropGap() const { return m_gap; }

Q_SIGNALS:
    // Near the top or bottom edge while moving a track: scroll by `dy`.
    void scrollBy(int dy);
    // --- end hdr

protected:
    void paintEvent(QPaintEvent *) override;
    void contextMenuEvent(QContextMenuEvent *) override;
    void resizeEvent(QResizeEvent *) override;
    bool eventFilter(QObject *watched, QEvent *e) override; // --- hdr

private:
    void reload();
    void place();

    Project *m_project;
    QList<TrackHeader *> m_headers;
    int m_scroll = 0;
    // --- hdr
    void updateGap();
    int gapY(int gap) const;
    TrackHeader *m_moving = nullptr;
    QWidget *m_overlay = nullptr;
    QTimer *m_edgeScroll = nullptr;
    QPoint m_dragAt;  // the pointer, in this widget
    int m_grabDy = 0; // where on the header it was held
    int m_gap = -1;
    friend class MoveOverlay;
    // --- end hdr
};

// One track's header. Its top row: the name (cut short with "…" to fit),
// then Mute, Solo and Record as M, S and R (pictures on a theme that asks
// for them); a header one row high also gets small level and pan dials
// there. On its input row, as upstream's: Monitor Input (a dot with sound
// waves; Ctrl+Shift+click: every audio track), Pre-render ("P", its colour
// and fill saying how the render stands) and polarity. A track whose clips
// overlap gets a Layers key at the end of its level and pan row.
class TrackHeader : public QWidget {
    Q_OBJECT
public:
    TrackHeader(Project *project, QWidget *parent);
    void setTrack(const MtTrack &t, int row);
    quint64 trackId() const { return m_track.id; }
    QToolButton *muteButton() const { return m_mute; }
    QToolButton *soloButton() const { return m_solo; }
    QToolButton *armButton() const { return m_arm; }
    // Monitor Input (audio tracks) and Pre-render, on the input row.
    QToolButton *monitorButton() const { return m_monitor; }
    QToolButton *prerenderButton() const { return m_prerender; }
    QToolButton *layersButton() const { return m_layers; }
    Knob *miniVolume() const { return m_miniVolume; }
    // Monitor Input's and Pre-render's states, from the session now.
    void refreshLive();
    // Pre-render's tooltip for `status` (0 off, 1 rendered, 2 rendering,
    // 3 waiting) and a render's `progress` (0..1, or negative).
    static QString prerenderTip(int status, float progress);
    Knob *volume() const { return m_volume; }
    Knob *pan() const { return m_pan; }
    QComboBox *outputBox() const { return m_output; }
    // --- hdr: the readouts beside the dials, click to type a value
    QLabel *volumeReadout() const { return m_volumeText; }
    QLabel *panReadout() const { return m_panText; }
    void editVolume();
    void editPan();
    // --- end hdr

    // The track's menu (also from the lanes' header area).
    static void fillMenu(QMenu &menu, Project *project, const MtTrack &t, int row, QWidget *parent);
    // A plug-in instrument's own window (a message when it has none here).
    static void openInstrumentWindow(Project *project, quint64 track, const QString &trackName);

protected:
    bool eventFilter(QObject *watched, QEvent *e) override;
    void resizeEvent(QResizeEvent *) override;
    void paintEvent(QPaintEvent *) override;
    void mousePressEvent(QMouseEvent *) override;
    void mouseMoveEvent(QMouseEvent *) override;
    void mouseReleaseEvent(QMouseEvent *) override;
    void mouseDoubleClickEvent(QMouseEvent *) override;
    void contextMenuEvent(QContextMenuEvent *) override;

private:
    Project *m_project;
    MtTrack m_track;
    int m_row = 0;
    void fitRows();
    void showName();
    QLineEdit *m_name;
    QToolButton *m_layers;
    Knob *m_miniVolume, *m_miniPan;
    QLabel *m_kindIcon;
    QToolButton *m_mute, *m_solo, *m_arm, *m_mono, *m_polarity, *m_lanes, *m_lanesMenu, *m_send;
    QToolButton *m_monitor, *m_prerender;
    bool m_monitorOn = false, m_prerenderOn = false;
    Knob *m_volume, *m_pan;
    QLabel *m_volumeText, *m_panText, *m_fxList;
    QComboBox *m_input, *m_output, *m_auto;
    QPushButton *m_instrument;
    // The rows under the name, in the order they give way as it shrinks.
    QWidget *m_mixRow, *m_instRow, *m_inRow, *m_outRow, *m_optRow, *m_sendRow, *m_fxRow;
    bool m_resizing = false;
    double m_pressY = 0, m_pressH = 0;
    // --- hdr: a press that may become a move of the track
    bool dragPress(QMouseEvent *e);
    bool dragMove(QMouseEvent *e);
    bool dragRelease(QMouseEvent *e);
    bool m_dragArmed = false, m_dragging = false;
    QPoint m_dragFrom; // global
    // --- end hdr
};
