// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.
#pragma once

#include <QElapsedTimer>
#include <QVector>
#include <QWidget>

class Knob;
class Project;
class QButtonGroup;
class QLabel;
class QMenu;
class QPushButton;
class QSlider;
class QToolButton;
class Session;

// A level across, -48..0 dB, falling back slowly between peaks; with its
// scale under it when asked.
class RackMeter : public QWidget {
    Q_OBJECT
public:
    explicit RackMeter(bool scale, QWidget *parent = nullptr);
    void setLevel(float linear);
    QSize sizeHint() const override { return {80, m_scale ? 22 : 12}; }
    QSize minimumSizeHint() const override { return {40, m_scale ? 22 : 12}; }

protected:
    void paintEvent(QPaintEvent *) override;

private:
    bool m_scale;
    float m_db = -100;
    QElapsedTimer m_since;
};

// The rack's sixteen rows, as upstream draws them: number, power switch,
// the effect's name, and an arrow for its menu. Slots keep their row (a
// rack can have gaps); drag a name to another row to move it.
class RackSlots : public QWidget {
    Q_OBJECT
public:
    struct Row {
        int slot = -1; // -1: empty
        QString name;
        bool bypass = false;
    };
    static constexpr int kRows = 16;
    static constexpr int kRowH = 22;

    explicit RackSlots(QWidget *parent = nullptr);
    void setRows(const QVector<Row> &rows);
    const QVector<Row> &rows() const { return m_rows; }
    int selectedRow() const { return m_selected; }
    void setSelectedRow(int row);
    QSize sizeHint() const override { return {200, kRows * kRowH + 1}; }
    QSize minimumSizeHint() const override { return {140, kRows * kRowH + 1}; }

Q_SIGNALS:
    void powerClicked(int slot);
    void openRequested(int slot);
    void menuRequested(int row, const QPoint &globalPos);   // the arrow
    void contextRequested(int slot, const QPoint &globalPos); // right-click
    void moveRequested(int slot, int row);

protected:
    void paintEvent(QPaintEvent *) override;
    void mousePressEvent(QMouseEvent *e) override;
    void mouseMoveEvent(QMouseEvent *e) override;
    void mouseReleaseEvent(QMouseEvent *e) override;
    void mouseDoubleClickEvent(QMouseEvent *e) override;
    void leaveEvent(QEvent *) override;
    bool event(QEvent *e) override;

private:
    enum Cell { None, Number, Power, Name, Arrow };
    int rowAt(const QPoint &p) const;
    Cell cellAt(const QPoint &p) const;

    QVector<Row> m_rows;
    int m_selected = -1;
    int m_hoverRow = -1;
    Cell m_hoverCell = None;
    int m_pressRow = -1;
    QPoint m_pressPos, m_dragPos;
    bool m_dragging = false;
};

// The Effects panel (upstream's rack.rs): in the Multitrack, Clip
// Effects / Track Effects / Master across the top; then presets, whose
// rack it is (a MIDI track's instrument heading it), the sixteen rows,
// and along the bottom the rack's input and output (dial and meter
// each), dry/wet mix and power. The Waveform editor shows the open
// file's rack, heard live until Apply puts it into the file.
class RackPanel : public QWidget {
    Q_OBJECT
public:
    RackPanel(Session *session, Project *project, QWidget *parent = nullptr);

    // Which rack shows: 0 track, 1 master, 2 clip, 3 the file.
    int kind() const { return m_kind; }
    quint64 targetId() const { return m_id; }
    void setTarget(int kind); // in the Multitrack: track, master or clip
    int slotCount() const { return m_slotCount; }
    RackSlots *slotGrid() const { return m_slots; }
    // Adds effect `id` to the rack shown (and opens its window when asked).
    int addEffect(const QString &id, bool open);
    // Adds it on row `row` (`replace`: in place of what is there).
    int addEffectAt(const QString &id, int row, bool replace, bool open);
    void openSlot(int index);

private:
    void follow();
    void refresh();
    void edited();
    void setRack(bool live);
    void buildEffectMenu();
    void showSlotMenu(int row, const QPoint &pos, bool withPicker);
    void savePreset();
    void showLevels(float in, float out);

    Session *m_session;
    Project *m_project;
    int m_kind = 3;
    quint64 m_id = 0;
    int m_slotCount = 0;
    int m_pickRow = -1;       // the row the effect menu adds to
    bool m_pickReplace = false;
    QString m_presetName;     // the preset last loaded ("" the default)

    QWidget *m_tabs;
    QButtonGroup *m_tabGroup;
    QLabel *m_empty;
    QWidget *m_body;
    QToolButton *m_presets, *m_save, *m_delete;
    QLabel *m_title;
    QPushButton *m_instrument;
    RackSlots *m_slots;
    QMenu *m_fxMenu;
    Knob *m_in, *m_out;
    QLabel *m_inText, *m_outText, *m_mixText, *m_applyText;
    RackMeter *m_inMeter, *m_outMeter;
    QSlider *m_mix;
    QToolButton *m_power;
    QPushButton *m_apply;
    QWidget *m_applyRow;
    bool m_loading = false;
};
