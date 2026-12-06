// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.
#include "multitrack/PianoRoll.h"

#include "Project.h"
#include "Session.h"
#include "multitrack/Snapping.h"
#include "rust/cxx.h"
#include "af2_bridge_cxx/lib.h"

#include <QActionGroup>
#include <QCheckBox>
#include <QComboBox>
#include <QMenu>
#include <QSettings>
#include <QInputDialog>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QToolButton>
#include <QVBoxLayout>
#include <QWheelEvent>

#include <algorithm>
#include <cmath>

namespace {
constexpr int kEdge = 6;          // how far an end grabs for stretching

bool isBlack(int pitch) {
    const int k = pitch % 12;
    return k == 1 || k == 3 || k == 6 || k == 8 || k == 10;
}

QString qs(const rust::String &s) { return QString::fromUtf8(s.data(), static_cast<qsizetype>(s.size())); }

QString noteName(int pitch) {
    const rust::String s = af2::midi_note_name(static_cast<uint8_t>(std::clamp(pitch, 0, 127)));
    return QString::fromUtf8(s.data(), static_cast<qsizetype>(s.size()));
}
} // namespace

// --- PianoRoll ------------------------------------------------------------------------

PianoRoll::PianoRoll(Project *project, QWidget *parent) : QWidget(parent), m_project(project) {
    m_title = new QLabel(tr("Double-click a MIDI clip to edit its notes."), this);
    m_toolBox = new QComboBox(this);
    m_toolBox->setObjectName("PianoTool");
    m_toolBox->addItems({tr("Draw"), tr("Select")});
    m_toolBox->setToolTip(tr("Draw: click for a note. Select: drag to pick notes in a box."));
    // --- mixwin: upstream's snap list (piano_snap.rs), kept as its
    // piano_snap preference is.
    m_snap = QSettings().value(QStringLiteral("piano/snap"), int(af2::piano_snap_default())).toInt();
    m_snapButton = new QToolButton(this);
    m_snapButton->setObjectName("PianoSnap");
    m_snapButton->setPopupMode(QToolButton::InstantPopup);
    m_snapButton->setToolTip(tr("Where notes land (hold Alt to leave the grid). Ctrl+G steps through the "
                                "common values (with Shift, back)"));
    auto *snapMenu = new QMenu(m_snapButton);
    snapMenu->setToolTipsVisible(true);
    auto *snapGroup = new QActionGroup(snapMenu);
    for (const af2::SnapItem &it : af2::piano_snap_items()) {
        if (it.code == 255) {
            snapMenu->addSeparator();
            continue;
        }
        const QString hint = qs(it.hint);
        QAction *a = snapMenu->addAction(hint.isEmpty() ? qs(it.label) : qs(it.label) + QStringLiteral("\t") + hint);
        a->setObjectName(QStringLiteral("PianoSnap:%1").arg(it.code));
        a->setCheckable(true);
        a->setData(int(it.code));
        snapGroup->addAction(a);
        connect(a, &QAction::triggered, this, [this, code = int(it.code)] { setSnap(code); });
    }
    connect(snapMenu, &QMenu::aboutToShow, this, [this, snapMenu] {
        for (QAction *a : snapMenu->actions())
            if (a->isCheckable())
                a->setChecked(a->data().toInt() == m_snap);
    });
    m_snapButton->setMenu(snapMenu);
    connect(Snapping::instance(), &Snapping::changed, this, [this] {
        showSnap();
        m_grid->update();
    });
    // The Drums view's switches (upstream pianoroll.rs).
    m_viewRow = new QWidget(this);
    auto *vr = new QHBoxLayout(m_viewRow);
    vr->setContentsMargins(0, 0, 0, 0);
    m_keysButton = new QToolButton(m_viewRow);
    m_keysButton->setObjectName("PianoViewKeys");
    m_keysButton->setText(tr("Keys"));
    m_keysButton->setCheckable(true);
    m_keysButton->setToolTip(tr("Piano keys, labelled with the drums they play on a drum track"));
    m_drumsButton = new QToolButton(m_viewRow);
    m_drumsButton->setObjectName("PianoViewDrums");
    m_drumsButton->setText(tr("Drums"));
    m_drumsButton->setCheckable(true);
    m_drumsButton->setToolTip(tr("The kit's drums as named rows; notes drawn as hits"));
    m_hideUnused = new QCheckBox(tr("Hide unused"), m_viewRow);
    m_hideUnused->setObjectName("PianoHideUnused");
    m_hideUnused->setToolTip(tr("Show only the drums this clip uses, and the core kit"));
    m_hideUnused->setChecked(QSettings().value(QStringLiteral("piano/drumsHide"), false).toBool());
    m_keyMap = new QComboBox(m_viewRow);
    m_keyMap->setObjectName("PianoKeyMap");
    for (const rust::String &m : af2::piano_key_maps())
        m_keyMap->addItem(tr("Key map: %1").arg(qs(m)));
    m_keyMap->setToolTip(tr("How the drums are named: General MIDI, or Addictive Drums 2's own default map "
                            "(picked for it by its name; AD2 can be set to GM itself). Keys off the map show "
                            "their note names"));
    vr->addWidget(new QLabel(tr("View:"), m_viewRow));
    vr->addWidget(m_keysButton);
    vr->addWidget(m_drumsButton);
    vr->addWidget(m_hideUnused);
    vr->addWidget(m_keyMap);
    connect(m_keysButton, &QToolButton::clicked, this, [this] { setDrumView(false); });
    connect(m_drumsButton, &QToolButton::clicked, this, [this] { setDrumView(true); });
    connect(m_hideUnused, &QCheckBox::toggled, this, [this](bool on) {
        QSettings().setValue(QStringLiteral("piano/drumsHide"), on);
        m_grid->reload();
    });
    connect(m_keyMap, &QComboBox::activated, this, [this](int i) {
        if (m_clip && m_project->session()->editor().mt_set_key_map(m_clip, static_cast<uint8_t>(i)))
            m_project->notifyEdited();
    });
    // --- end mixwin
    m_laneBox = new QComboBox(this);
    m_laneBox->setObjectName("PianoLane");
    m_laneBox->addItem(tr("Velocity"), -1);
    m_laneBox->addItem(tr("Pan"), -2);
    m_laneBox->addItem(tr("Tuning"), -3);
    for (const rust::String &c : af2::midi_controllers()) {
        const QString line = QString::fromUtf8(c.data(), static_cast<qsizetype>(c.size()));
        m_laneBox->addItem(line.section('\t', 1), line.section('\t', 0, 0).toInt());
    }
    auto *clearLane = new QToolButton(this);
    clearLane->setText(tr("Clear Lane"));
    clearLane->setToolTip(tr("Remove the controller's moves in this clip"));
    connect(clearLane, &QToolButton::clicked, this, [this] {
        if (!m_clip || lane() < 0)
            return;
        if (m_project->session()->editor().mt_clear_controls(m_clip, static_cast<uint8_t>(lane()), 0, 1e9))
            m_project->notifyEdited();
    });
    auto *quant = new QToolButton(this);
    quant->setText(tr("Quantize"));
    quant->setToolTip(tr("Pull the picked notes (or all) to the grid (Q)"));
    connect(quant, &QToolButton::clicked, this, &PianoRoll::quantize);
    m_grid = new PianoGrid(project, this);

    auto *bar = new QHBoxLayout;
    bar->addWidget(m_title, 1);
    bar->addWidget(m_viewRow);
    bar->addWidget(new QLabel(tr("Tool:"), this));
    bar->addWidget(m_toolBox);
    bar->addWidget(new QLabel(tr("Snap:"), this));
    bar->addWidget(m_snapButton);
    bar->addWidget(quant);
    // Tools: velocity, pan, tuning, channel, humanize; quantize settings.
    auto *tools = new QToolButton(this);
    tools->setText(tr("Tools"));
    tools->setObjectName("PianoTools");
    tools->setPopupMode(QToolButton::InstantPopup);
    auto *tm = new QMenu(tools);
    struct T { int tool; const char *name, *label; double def, lo, hi; int dec; };
    const T kTools[] = {
        {0, QT_TR_NOOP("Set Velocity…"), QT_TR_NOOP("Velocity (1–127):"), 100, 1, 127, 0},
        {1, QT_TR_NOOP("Scale Velocity…"), QT_TR_NOOP("Percent:"), 100, 1, 400, 0},
        {2, QT_TR_NOOP("Randomize Velocity…"), QT_TR_NOOP("Up to ± (velocity):"), 10, 0, 64, 0},
        {3, QT_TR_NOOP("Set Pan…"), QT_TR_NOOP("Pan (-1 left … 1 right):"), 0, -1, 1, 2},
        {4, QT_TR_NOOP("Randomize Pan…"), QT_TR_NOOP("Up to ±:"), 0.2, 0, 1, 2},
        {5, QT_TR_NOOP("Set Tuning…"), QT_TR_NOOP("Cents:"), 0, -1200, 1200, 1},
        {6, QT_TR_NOOP("Randomize Tuning…"), QT_TR_NOOP("Up to ± cents:"), 10, 0, 1200, 1},
        {7, QT_TR_NOOP("Set Channel…"), QT_TR_NOOP("MIDI channel (1–16):"), 1, 1, 16, 0},
        {8, QT_TR_NOOP("Humanize Timing…"), QT_TR_NOOP("Up to ± beats:"), 0.02, 0, 1, 3},
    };
    for (const T &t : kTools) {
        tm->addAction(tr(t.name), this, [this, t] {
            bool ok = false;
            double v = QInputDialog::getDouble(this, tr(t.name).remove(QStringLiteral("…")), tr(t.label), t.def, t.lo, t.hi, t.dec, &ok);
            if (!ok)
                return;
            if (t.tool == 7)
                v -= 1; // channels count from 0 inside
            noteTool(t.tool, v);
        });
        if (t.tool == 2 || t.tool == 4 || t.tool == 6 || t.tool == 7)
            tm->addSeparator();
    }
    tm->addAction(tr("Quantize Settings…"), this, [this] {
        bool ok = false;
        const double st = QInputDialog::getDouble(this, tr("Quantize"), tr("Strength (%):"), quantStrength * 100, 0, 100, 0, &ok);
        if (!ok)
            return;
        const double sw = QInputDialog::getDouble(this, tr("Quantize"), tr("Swing (%):"), quantSwing * 100, 0, 100, 0, &ok);
        if (!ok)
            return;
        quantStrength = st / 100;
        quantSwing = sw / 100;
    });
    tools->setMenu(tm);
    bar->addWidget(tools);
    bar->addWidget(new QLabel(tr("Lane:"), this));
    bar->addWidget(m_laneBox);
    bar->addWidget(clearLane);
    auto *v = new QVBoxLayout(this);
    v->setContentsMargins(4, 4, 4, 4);
    v->addLayout(bar);
    v->addWidget(m_grid, 1);
    connect(m_laneBox, &QComboBox::currentIndexChanged, m_grid, qOverload<>(&QWidget::update));

    connect(project, &Project::changed, this, &PianoRoll::refresh);
    connect(project, &Project::loaded, this, [this] { setClip(0); });
    connect(project->session(), &Session::positionChanged, m_grid, qOverload<>(&QWidget::update));
    showSnap();
    setEnabled(false);
}

// --- mixwin: snap and the Drums view
double PianoRoll::meterBeat() const {
    const af2::TempoInfo t = m_project->session()->editor().mt_tempo();
    return t.beat_unit > 0 ? 4.0 / t.beat_unit : 1.0;
}

double PianoRoll::meterBar() const {
    const af2::TempoInfo t = m_project->session()->editor().mt_tempo();
    return std::max(1u, t.beats_per_bar) * meterBeat();
}

double PianoRoll::gridStep() const {
    return af2::piano_snap_drawn_step(static_cast<uint8_t>(m_snap), static_cast<float>(m_grid->pxPerBeat()), meterBeat(),
                                      meterBar(), Snapping::ruler());
}

double PianoRoll::placed(double beat, bool down, bool free, const QList<double> &edges) const {
    const std::vector<double> e(edges.begin(), edges.end());
    return af2::piano_snap_place(static_cast<uint8_t>(m_snap), beat, static_cast<float>(m_grid->pxPerBeat()), meterBeat(),
                                 meterBar(), Snapping::ruler(), rust::Slice<const double>(e.data(), e.size()), down, free);
}

void PianoRoll::setSnap(int code) {
    m_snap = code;
    QSettings().setValue(QStringLiteral("piano/snap"), code);
    showSnap();
    m_grid->update();
}

void PianoRoll::showSnap() {
    m_snapButton->setText(qs(af2::piano_snap_short(static_cast<uint8_t>(m_snap), Snapping::ruler())));
}

bool PianoRoll::drumView() const { return m_grid->drumView(); }

bool PianoRoll::hideUnused() const { return m_hideUnused->isChecked(); }

void PianoRoll::setDrumView(bool on) {
    m_viewChoice = on ? 1 : 0;
    refresh();
}
// --- end mixwin

bool PianoRoll::drawTool() const { return m_toolBox->currentIndex() == 0; }

int PianoRoll::lane() const { return m_laneBox->currentData().toInt(); }

void PianoRoll::setLane(int lane) { m_laneBox->setCurrentIndex(std::max(0, m_laneBox->findData(lane))); }

void PianoRoll::setClip(quint64 clip) {
    m_clip = clip;
    m_grid->setClip(clip);
    refresh();
}

void PianoRoll::refresh() {
    if (m_clip && !m_project->session()->editor().mt_is_midi_clip(m_clip))
        m_clip = 0, m_grid->setClip(0); // deleted (or undone away)
    setEnabled(m_clip != 0);
    if (!m_clip) {
        m_title->setText(tr("Double-click a MIDI clip to edit its notes."));
        return;
    }
    for (const MtClip &c : m_project->clips())
        if (c.id == m_clip)
            m_title->setText(tr("<b>%1</b>").arg(c.name.toHtmlEscaped()));
    // --- mixwin: the view the clip shows (upstream drum_roll::view_for)
    af2::Editor &ed = m_project->session()->editor();
    const af2::RollInfo info = ed.mt_roll_info(m_clip);
    quint64 track = 0;
    const QList<MtTrack> tracks = m_project->tracks();
    for (const MtClip &c : m_project->clips())
        if (c.id == m_clip && c.track < tracks.size())
            track = tracks[c.track].id;
    if (track != m_viewTrack) {
        m_viewTrack = track;
        m_viewChoice = -1;
    }
    const bool drums = info.can_switch && (m_viewChoice < 0 ? info.drum_track : m_viewChoice == 1);
    m_viewRow->setVisible(info.can_switch);
    m_keysButton->setChecked(!drums);
    m_drumsButton->setChecked(drums);
    m_hideUnused->setVisible(drums);
    m_keyMap->setVisible(info.plugin && (info.drum_track || drums));
    m_keyMap->setCurrentIndex(info.key_map);
    const bool switched = m_grid->drumView() != drums;
    m_grid->setDrumView(drums);
    // --- end mixwin
    m_grid->reload();
    if (switched) // the Drums view from its top row; the keys about middle C
        m_grid->showPitch(drums ? 127 : 60);
}

void PianoRoll::quantize() {
    if (!m_clip)
        return;
    const std::vector<uint32_t> idx(m_grid->picked().begin(), m_grid->picked().end());
    if (m_project->session()->editor().mt_quantize_notes(m_clip, rust::Slice<const uint32_t>(idx.data(), idx.size()),
                                                          gridStep(), quantStrength, quantSwing))
        m_project->notifyEdited();
}

void PianoRoll::copyNotes() {
    if (!m_clip)
        return;
    const std::vector<uint32_t> idx(m_grid->picked().begin(), m_grid->picked().end());
    m_project->session()->editor().mt_copy_notes(m_clip, rust::Slice<const uint32_t>(idx.data(), idx.size()));
}

void PianoRoll::cutNotes() {
    if (!m_clip || m_grid->picked().isEmpty())
        return;
    copyNotes();
    const std::vector<uint32_t> idx(m_grid->picked().begin(), m_grid->picked().end());
    if (m_project->session()->editor().mt_delete_notes(m_clip, rust::Slice<const uint32_t>(idx.data(), idx.size()))) {
        m_grid->setPicked({});
        m_project->notifyEdited();
    }
}

void PianoRoll::pasteNotes() {
    if (!m_clip)
        return;
    af2::Editor &ed = m_project->session()->editor();
    const rust::Vec<double> span = ed.mt_midi_span(m_clip);
    // The playhead: where playback is, or the cursor while stopped.
    const double t = m_project->session()->isPlaying() ? m_project->session()->position() : m_project->cursor();
    const double ph = ed.mt_midi_beats(m_clip, t);
    const double at = span.size() >= 3 && ph >= 0 && ph < span[2] ? ph : lastBeat;
    const rust::Vec<uint32_t> in = ed.mt_paste_notes(m_clip, at);
    if (in.empty())
        return;
    m_project->notifyEdited();
    QList<int> picked;
    for (uint32_t i : in)
        picked << static_cast<int>(i);
    m_grid->setPicked(picked);
}

void PianoRoll::duplicateNotes() {
    // A copy of the picked notes right after the last of them ends.
    if (!m_clip || m_grid->picked().isEmpty())
        return;
    double end = 0;
    for (int i : m_grid->picked())
        end = std::max(end, m_grid->notes()[i].start + m_grid->notes()[i].length);
    copyNotes();
    const rust::Vec<uint32_t> in = m_project->session()->editor().mt_paste_notes(m_clip, end);
    if (in.empty())
        return;
    m_project->notifyEdited();
    QList<int> picked;
    for (uint32_t i : in)
        picked << static_cast<int>(i);
    m_grid->setPicked(picked);
}

void PianoRoll::noteTool(int tool, double amount) {
    if (!m_clip)
        return;
    const std::vector<uint32_t> idx(m_grid->picked().begin(), m_grid->picked().end());
    if (m_project->session()->editor().mt_note_tool(m_clip, rust::Slice<const uint32_t>(idx.data(), idx.size()),
                                                    static_cast<uint8_t>(tool), amount))
        m_project->notifyEdited();
}

// --- PianoGrid ------------------------------------------------------------------------

PianoGrid::PianoGrid(Project *project, PianoRoll *roll) : QWidget(roll), m_project(project), m_roll(roll) {
    setObjectName("PianoRollGrid");
    setFocusPolicy(Qt::StrongFocus);
    setMouseTracking(true);
    setMinimumHeight(kLaneH + 120);
}

void PianoGrid::setClip(quint64 clip) {
    const bool other = clip != m_clip;
    m_clip = clip;
    if (other) {
        m_picked.clear();
        m_beat0 = 0;
    }
    reload();
    if (other && !m_notes.isEmpty()) {
        int lo = 127, hi = 0;
        for (const PianoNote &n : std::as_const(m_notes))
            lo = std::min(lo, n.pitch), hi = std::max(hi, n.pitch);
        showPitch((lo + hi) / 2);
    } else if (other) {
        showPitch(60);
    }
}

void PianoGrid::reload() {
    m_notes.clear();
    if (m_clip) {
        af2::Editor &ed = m_project->session()->editor();
        for (const af2::NoteInfo &n : ed.mt_midi_notes(m_clip))
            m_notes << PianoNote{n.pitch, n.start, n.length, n.velocity, n.pan, n.cents};
        m_track = 0;
        const QList<MtTrack> tracks = m_project->tracks();
        for (const MtClip &c : m_project->clips())
            if (c.id == m_clip && c.track < tracks.size())
                m_track = tracks[c.track].id;
        // --- mixwin: drum tracks and the Drums view's rows (drum_roll.rs)
        const af2::RollInfo info = ed.mt_roll_info(m_clip);
        m_drums = info.drum_track;
        m_keyMap = info.key_map;
        m_rowKeys.clear();
        m_rowGroups.clear();
        m_rowLabels.clear();
        m_keyLabels.clear();
        if (m_drums || m_drumView)
            for (const rust::String &l : ed.mt_drum_labels(m_clip))
                m_keyLabels << qs(l);
        if (m_drumView)
            for (const af2::DrumRowInfo &r : ed.mt_drum_rows(m_clip, m_roll->hideUnused())) {
                m_rowKeys << r.key;
                m_rowGroups << r.group;
                m_rowLabels << qs(r.label);
            }
        // --- end mixwin
        const rust::Vec<double> span = ed.mt_midi_span(m_clip);
        if (span.size() >= 3)
            m_length = span[2];
    }
    m_picked.erase(std::remove_if(m_picked.begin(), m_picked.end(), [this](int i) { return i >= m_notes.size(); }),
                   m_picked.end());
    update();
}

void PianoGrid::setPicked(const QList<int> &p) {
    m_picked = p;
    update();
}

int PianoGrid::yToPitch(double y) const {
    return std::clamp(m_topPitch - static_cast<int>(std::floor(y / m_keyH)), 0, 127);
}

QRectF PianoGrid::noteRect(const PianoNote &n) const {
    const double x0 = beatToX(n.start), x1 = beatToX(n.start + n.length);
    return QRectF(x0, pitchToY(shownPitch(n.pitch)), std::max(3.0, x1 - x0), m_keyH);
}

int PianoGrid::shownPitch(int key) const {
    if (!m_drumView || m_rowKeys.isEmpty())
        return key;
    const int r = static_cast<int>(m_rowKeys.indexOf(key));
    return r < 0 ? -1 : 128 - static_cast<int>(m_rowKeys.size()) + r;
}

int PianoGrid::keyAt(int shown) const {
    if (!m_drumView || m_rowKeys.isEmpty())
        return shown;
    const int n = static_cast<int>(m_rowKeys.size());
    return m_rowKeys[std::clamp(shown - (128 - n), 0, n - 1)];
}

void PianoGrid::showPitch(int pitch) {
    const int rows = std::max(1, static_cast<int>(gridBottom() / m_keyH));
    if (m_drumView && !m_rowKeys.isEmpty()) {
        // Never past the top row, nor so low that space shows under the kick.
        const int base = 128 - static_cast<int>(m_rowKeys.size());
        m_topPitch = std::clamp(pitch + rows / 2, std::min(127, base + rows - 1), 127);
        update();
        return;
    }
    m_topPitch = std::clamp(pitch + rows / 2, std::min(127, rows - 1), 127);
    update();
}

double PianoGrid::snapped(double beat, bool free) const { return m_roll->placed(beat, false, free, edges()); }

QList<double> PianoGrid::edges() const {
    QList<double> e;
    for (int i = 0; i < m_notes.size(); ++i)
        if (!m_picked.contains(i))
            e << m_notes[i].start << m_notes[i].start + m_notes[i].length;
    return e;
}

std::vector<uint32_t> PianoGrid::pickedIdx() const {
    return std::vector<uint32_t>(m_picked.begin(), m_picked.end());
}

int PianoGrid::noteAt(QPointF pos, Drag *part) const {
    for (int i = static_cast<int>(m_notes.size()) - 1; i >= 0; --i) {
        const QRectF r = noteRect(m_notes[i]);
        if (pos.y() < r.top() || pos.y() >= r.bottom() || pos.x() < r.left() - 2 || pos.x() > r.right() + 2)
            continue;
        if (part) {
            const double edge = std::min<double>(kEdge, r.width() / 3);
            *part = pos.x() >= r.right() - edge ? Drag::End : pos.x() <= r.left() + edge ? Drag::Start : Drag::Move;
        }
        return i;
    }
    return -1;
}

void PianoGrid::paintEvent(QPaintEvent *) {
    QPainter p(this);
    const QPalette &pal = palette();
    const double bottom = gridBottom();
    p.fillRect(rect(), pal.color(QPalette::Base));
    // Rows: black keys darker; C lines stronger. The Drums view: its
    // groups shaded in turn, a line where each begins.
    const int base = m_drumView ? 128 - static_cast<int>(m_rowKeys.size()) : 0;
    for (int pitch = m_topPitch; pitch >= base; --pitch) {
        const double y = pitchToY(pitch);
        if (y > bottom)
            break;
        const QRectF row(keysW(), y, width() - keysW(), m_keyH);
        if (m_drumView) {
            const int r = pitch - base;
            if (r < 0 || r >= m_rowKeys.size())
                continue;
            if (m_rowGroups[r] % 2)
                p.fillRect(row, pal.color(QPalette::AlternateBase));
            if (r > 0 && m_rowGroups[r] != m_rowGroups[r - 1]) {
                p.setPen(pal.color(QPalette::Mid));
                p.drawLine(QPointF(keysW(), y + m_keyH), QPointF(width(), y + m_keyH));
            }
            continue;
        }
        if (isBlack(pitch))
            p.fillRect(row, pal.color(QPalette::AlternateBase));
        if (pitch % 12 == 0) {
            p.setPen(pal.color(QPalette::Mid));
            p.drawLine(QPointF(keysW(), y + m_keyH), QPointF(width(), y + m_keyH));
        }
    }
    // Beats: grid lines, beat lines, bar lines (four beats).
    const double g = std::max(1e-3, m_roll->gridStep());
    const af2::TempoInfo meter = m_project->session()->editor().mt_tempo();
    const double barLen = std::max(1u, meter.beats_per_bar) * (meter.beat_unit > 0 ? 4.0 / meter.beat_unit : 1.0);
    const double first = std::floor(m_beat0 / g) * g;
    for (double b = first; beatToX(b) < width(); b += g) {
        const double x = beatToX(b);
        if (x < keysW())
            continue;
        const bool bar = std::fmod(std::abs(b) + 1e-9, barLen) < 1e-6;
        const bool beat = std::fmod(std::abs(b) + 1e-9, 1.0) < 1e-6;
        QColor c = pal.color(QPalette::Mid);
        c.setAlpha(bar ? 255 : beat ? 140 : 60);
        p.setPen(QPen(c, 0));
        p.drawLine(QPointF(x, 0), QPointF(x, bottom));
    }
    // Past the clip's end: shaded.
    const double endX = beatToX(m_length);
    if (endX < width())
        p.fillRect(QRectF(std::max<double>(endX, keysW()), 0, width(), bottom), QColor(0, 0, 0, 40));

    // Notes.
    const QColor accent = pal.color(QPalette::Highlight);
    for (int i = 0; i < m_notes.size(); ++i) {
        const PianoNote &n = m_notes[i];
        const QRectF r = noteRect(n);
        if (r.right() < keysW() || r.left() > width() || r.bottom() < 0 || r.top() > bottom)
            continue;
        QColor fill = accent;
        fill.setAlphaF(0.35 + 0.65 * n.velocity / 127.0);
        const bool sel = m_picked.contains(i);
        p.fillRect(r.adjusted(0, 1, 0, -1), sel ? fill.lighter(140) : fill);
        p.setPen(QPen(sel ? pal.color(QPalette::Text) : accent.darker(150), sel ? 1.5 : 1));
        p.drawRect(r.adjusted(0, 1, 0, -1));
        if (r.width() > 28 && m_keyH >= 9) {
            p.setPen(pal.color(QPalette::HighlightedText));
            p.drawText(r.adjusted(3, 0, 0, 0), Qt::AlignVCenter | Qt::AlignLeft,
                       m_drums && n.pitch < m_keyLabels.size() ? m_keyLabels[n.pitch] : noteName(n.pitch));
        }
    }

    // The box being dragged.
    if (m_drag == Drag::Box) {
        QColor b = accent;
        b.setAlpha(50);
        p.fillRect(QRectF(m_press, m_now).normalized(), b);
        p.setPen(QPen(accent, 0, Qt::DashLine));
        p.drawRect(QRectF(m_press, m_now).normalized());
    }

    // Playhead (when it's inside the clip).
    if (m_clip) {
        af2::Editor &ed = m_project->session()->editor();
        // The playhead: where playback is, or the cursor while stopped.
        const double t = m_project->session()->isPlaying() ? m_project->session()->position() : m_project->cursor();
        const double ph = ed.mt_midi_beats(m_clip, t);
        if (ph >= 0 && ph <= m_length) {
            p.setPen(QPen(pal.color(QPalette::Accent), 2));
            p.drawLine(QPointF(beatToX(ph), 0), QPointF(beatToX(ph), height()));
        }
    }

    // Keys down the left (the Drums view: its rows' names).
    p.fillRect(QRectF(0, 0, keysW(), bottom), pal.color(QPalette::Window));
    if (m_drumView) {
        for (int pitch = m_topPitch; pitch >= base; --pitch) {
            const double y = pitchToY(pitch);
            if (y > bottom)
                break;
            const int r = pitch - base;
            if (r < 0 || r >= m_rowKeys.size())
                continue;
            const QRectF key(0, y, keysW() - 1, m_keyH);
            p.fillRect(key, m_rowGroups[r] % 2 ? QColor(225, 225, 225) : QColor(240, 240, 240));
            p.setPen(QColor(120, 120, 120));
            p.drawLine(key.bottomLeft(), key.bottomRight());
            if (m_keyH >= 8) {
                p.setPen(QColor(40, 40, 40));
                p.drawText(key.adjusted(3, 0, -3, 0), Qt::AlignLeft | Qt::AlignVCenter, m_rowLabels[r]);
            }
        }
    }
    for (int pitch = m_drumView ? -1 : m_topPitch; pitch >= 0; --pitch) {
        const double y = pitchToY(pitch);
        if (y > bottom)
            break;
        const QRectF key(0, y, keysW() - 1, m_keyH);
        p.fillRect(key.adjusted(isBlack(pitch) ? 0 : 0, 0, isBlack(pitch) ? -16 : 0, 0),
                   isBlack(pitch) ? QColor(30, 30, 30) : QColor(240, 240, 240));
        p.setPen(QColor(120, 120, 120));
        p.drawLine(key.bottomLeft(), key.bottomRight());
        if (m_drums && m_keyH >= 8) {
            // A drum track: each key named by its drum (the key map's).
            const QString name = pitch < m_keyLabels.size() ? m_keyLabels[pitch] : QString();
            p.setPen(isBlack(pitch) ? QColor(230, 230, 230) : QColor(40, 40, 40));
            p.drawText(key.adjusted(3, 0, -3, 0), Qt::AlignLeft | Qt::AlignVCenter, name.isEmpty() ? noteName(pitch) : name);
        } else if (pitch % 12 == 0 && m_keyH >= 8) {
            p.setPen(QColor(40, 40, 40));
            p.drawText(key.adjusted(0, 0, -3, 0), Qt::AlignRight | Qt::AlignVCenter, noteName(pitch));
        }
    }

    // The lane under the notes.

    p.fillRect(QRectF(0, bottom, width(), kLaneH), pal.color(QPalette::Window).darker(105));
    p.setPen(pal.color(QPalette::Mid));
    p.drawLine(QPointF(0, bottom), QPointF(width(), bottom));
    p.setPen(pal.color(QPalette::PlaceholderText));
    const int lane = m_roll->lane();
    p.drawText(QRectF(4, bottom, keysW() - 6, kLaneH), Qt::AlignLeft | Qt::AlignVCenter | Qt::TextWordWrap,
               m_roll->findChild<QComboBox *>("PianoLane")->currentText());
    auto yOf = [&](double frac) { return bottom + kLaneH - 2 - frac * (kLaneH - 6); };
    if (lane == -2 || lane == -3) {
        // Pan and tuning: a centre line, each note up or down from it.
        p.setPen(QPen(pal.color(QPalette::Mid), 0, Qt::DotLine));
        p.drawLine(QPointF(keysW(), yOf(0.5)), QPointF(width(), yOf(0.5)));
    }
    if (lane >= 0) {
        // A controller: its moves as steps.
        rust::Vec<double> c;
        if (m_clip)
            c = m_project->session()->editor().mt_midi_controls(m_clip, static_cast<uint8_t>(lane));
        QPainterPath path;
        p.setPen(Qt::NoPen);
        p.setBrush(accent);
        for (size_t i = 0; i + 1 < c.size(); i += 2) {
            const QPointF pt(beatToX(c[i]), yOf(c[i + 1]));
            if (i == 0) {
                path.moveTo(pt);
            } else {
                path.lineTo(QPointF(pt.x(), path.currentPosition().y()));
                path.lineTo(pt);
            }
            p.drawEllipse(pt, 2.5, 2.5);
        }
        if (!c.empty())
            path.lineTo(QPointF(width(), path.currentPosition().y()));
        p.setBrush(Qt::NoBrush);
        p.setPen(QPen(accent, 1.5));
        p.drawPath(path);
        return;
    }
    for (int i = 0; i < m_notes.size(); ++i) {
        const PianoNote &n = m_notes[i];
        const double x = beatToX(n.start);
        if (x < keysW() || x > width())
            continue;
        // The tuning lane on upstream's scale (piano_tune::lane_pos).
        const double frac = lane == -1   ? n.velocity / 127.0
                            : lane == -2 ? (n.pan + 1) / 2
                                         : (af2::piano_tune_pos(n.cents) + 1) / 2;
        const double base = lane == -1 ? yOf(0) : yOf(0.5);
        const bool sel = m_picked.contains(i);
        p.setPen(QPen(sel ? pal.color(QPalette::Text) : accent, 2));
        p.drawLine(QPointF(x, base), QPointF(x, yOf(frac)));
        p.setBrush(sel ? pal.color(QPalette::Text) : accent);
        p.drawEllipse(QPointF(x, yOf(frac)), 2.5, 2.5);
        if (lane == -3 && n.cents != 0 && (sel || noteRect(n).width() > 40)) {
            // Its tag: "+33.5 ct", "−1 st".
            p.setPen(pal.color(QPalette::Text));
            p.drawText(QPointF(x + 4, frac >= 0.5 ? yOf(frac) + 10 : yOf(frac) - 2), qs(af2::piano_tune_text(n.cents)));
        }
    }
}

void PianoGrid::setVelocityAt(double x, double y) {
    const int v = std::clamp(static_cast<int>(std::lround((height() - 2 - y) / (kLaneH - 6) * 127)), 1, 127);
    std::vector<uint32_t> idx;
    if (!m_picked.isEmpty()) {
        idx = pickedIdx();
    } else {
        // The note nearest the pointer.
        int best = -1;
        double bestD = 8;
        for (int i = 0; i < m_notes.size(); ++i) {
            const double d = std::abs(beatToX(m_notes[i].start) - x);
            if (d < bestD)
                bestD = d, best = i;
        }
        if (best < 0)
            return;
        idx.push_back(static_cast<uint32_t>(best));
    }
    m_project->session()->editor().mt_set_note_velocity(m_clip, rust::Slice<const uint32_t>(idx.data(), idx.size()),
                                                        static_cast<uint8_t>(v));
    m_project->notifyLive();
    reload();
}

void PianoGrid::mousePressEvent(QMouseEvent *e) {
    setFocus();
    if (!m_clip)
        return;
    af2::Editor &ed = m_project->session()->editor();
    m_press = m_now = e->position();
    m_roll->lastBeat = std::max(0.0, xToBeat(m_press.x()));
    m_free = e->modifiers() & Qt::AltModifier;
    const bool shift = e->modifiers() & Qt::ShiftModifier;
    if (m_press.x() < keysW()) {
        // The keys play when clicked.
        if (e->button() == Qt::LeftButton && m_press.y() < gridBottom())
            audition(keyAt(yToPitch(m_press.y())));
        return;
    }
    if (m_press.y() >= gridBottom()) {
        if (e->button() == Qt::LeftButton) {
            ed.mt_begin_live();
            m_drag = Drag::Velocity;
            m_laneFrom = std::max(0.0, xToBeat(m_press.x()));
            // A Shift tuning drag goes on from the first note's tuning.
            m_tuneFrom = 0;
            if (!m_picked.isEmpty())
                m_tuneFrom = m_notes[m_picked.first()].cents;
            else
                for (const PianoNote &n : std::as_const(m_notes))
                    if (std::abs(beatToX(n.start) - m_press.x()) < 8)
                        m_tuneFrom = n.cents;
            setLaneAt(m_press.x(), m_press.y());
        }
        return;
    }
    Drag part = Drag::Move;
    const int hit = noteAt(m_press, &part);
    if (e->button() == Qt::RightButton) {
        if (hit >= 0) {
            const uint32_t i = static_cast<uint32_t>(hit);
            if (ed.mt_delete_notes(m_clip, rust::Slice<const uint32_t>(&i, 1))) {
                m_picked.clear();
                m_project->notifyEdited();
            }
        }
        return;
    }
    if (e->button() != Qt::LeftButton)
        return;
    if (hit >= 0) {
        if (shift) {
            if (m_picked.contains(hit))
                m_picked.removeAll(hit);
            else
                m_picked << hit;
            update();
            return;
        }
        if (!m_picked.contains(hit))
            m_picked = {hit};
        const PianoNote &n = m_notes[hit];
        audition(n.pitch, n.velocity);
        m_pressBeat = part == Drag::End ? n.start + n.length : n.start;
        m_pressPitch = n.pitch;
        m_drag = part;
        ed.mt_begin_notes(m_clip);
        update();
        return;
    }
    if (m_roll->drawTool() && !shift) {
        // A new note one grid step long, in the snap step it is put in.
        const double g = m_roll->gridStep();
        const double raw = xToBeat(m_press.x());
        const double b = m_roll->placed(raw, true, m_free, edges());
        if (b < 0 || b >= m_length)
            return;
        const int pitch = keyAt(yToPitch(m_press.y()));
        const qint64 i = ed.mt_add_note(m_clip, static_cast<uint8_t>(pitch), b, g, 100);
        if (i < 0)
            return;
        reload();
        audition(pitch);
        m_picked = {static_cast<int>(i)};
        m_pressBeat = b;
        m_pressPitch = pitch;
        m_drag = Drag::Move;
        ed.mt_begin_notes(m_clip);
        m_project->notifyEdited();
        return;
    }
    if (!shift)
        m_picked.clear();
    m_drag = Drag::Box;
    update();
}

void PianoGrid::mouseMoveEvent(QMouseEvent *e) {
    m_now = e->position();
    if (m_drag == Drag::None) {
        Drag part = Drag::None;
        const int hit = m_now.y() < gridBottom() ? noteAt(m_now, &part) : -1;
        setCursor(hit < 0 ? Qt::ArrowCursor : part == Drag::Move ? Qt::OpenHandCursor : Qt::SizeHorCursor);
        return;
    }
    af2::Editor &ed = m_project->session()->editor();
    const std::vector<uint32_t> idx = pickedIdx();
    const rust::Slice<const uint32_t> slice(idx.data(), idx.size());
    const double dBeat = xToBeat(m_now.x()) - xToBeat(m_press.x());
    switch (m_drag) {
    case Drag::Move: {
        const double to = snapped(m_pressBeat + dBeat, m_free);
        const int steps = yToPitch(m_now.y()) - yToPitch(m_press.y());
        if (m_drumView) {
            // Row by row (upstream DrumRows::move_rows).
            ed.mt_drag_note_rows(m_clip, slice, to - m_pressBeat, steps, m_roll->hideUnused());
            const int sp = shownPitch(m_pressPitch);
            audition(sp < 0 ? m_pressPitch : keyAt(sp + steps));
            break;
        }
        ed.mt_drag_notes(slice, 0, to - m_pressBeat, steps);
        audition(std::clamp(m_pressPitch + steps, 0, 127)); // heard at its new pitch
        break;
    }
    case Drag::End:
    case Drag::Start: {
        const double to = snapped(m_pressBeat + dBeat, m_free);
        ed.mt_drag_notes(slice, m_drag == Drag::End ? 1 : 2, to - m_pressBeat, 0);
        break;
    }
    case Drag::Velocity:
        setLaneAt(m_now.x(), m_now.y());
        return;
    case Drag::Box: {
        const QRectF b = QRectF(m_press, m_now).normalized();
        const rust::Vec<uint32_t> in =
            m_drumView ? ed.mt_drum_notes_in_box(m_clip, xToBeat(b.left()), xToBeat(b.right()), yToPitch(b.bottom()),
                                                 yToPitch(b.top()), m_roll->hideUnused())
                       : ed.mt_notes_in_box(m_clip, xToBeat(b.left()), xToBeat(b.right()), yToPitch(b.bottom()),
                                            yToPitch(b.top()));
        QList<int> picked;
        for (uint32_t i : in)
            picked << static_cast<int>(i);
        if (e->modifiers() & Qt::ShiftModifier)
            for (int i : std::as_const(m_picked))
                if (!picked.contains(i))
                    picked << i;
        m_picked = picked;
        update();
        return;
    }
    default:
        return;
    }
    m_project->notifyLive();
    reload();
}

void PianoGrid::mouseReleaseEvent(QMouseEvent *) {
    auditionOff();
    const Drag d = std::exchange(m_drag, Drag::None);
    af2::Editor &ed = m_project->session()->editor();
    switch (d) {
    case Drag::Move:
        ed.mt_end_drag(m_picked.size() > 1 ? "Move notes" : "Move note");
        break;
    case Drag::End:
    case Drag::Start:
        ed.mt_end_drag(m_picked.size() > 1 ? "Stretch notes" : "Stretch note");
        break;
    case Drag::Velocity:
        ed.mt_end_drag(m_roll->lane() == -1 ? "Velocity" : m_roll->lane() == -2 ? "Note pan" : m_roll->lane() == -3 ? "Note tuning" : "Controller");
        break;
    default:
        update();
        return;
    }
    m_project->notifyEdited();
}

void PianoGrid::wheelEvent(QWheelEvent *e) {
    const double steps = e->angleDelta().y() / 120.0;
    if (e->modifiers() & Qt::ControlModifier) {
        const double at = xToBeat(e->position().x());
        m_pxPerBeat = std::clamp(m_pxPerBeat * std::pow(1.2, steps), 8.0, 600.0);
        m_beat0 = std::max(0.0, at - (e->position().x() - keysW()) / m_pxPerBeat);
    } else if (e->modifiers() & Qt::ShiftModifier) {
        m_beat0 = std::max(0.0, m_beat0 - steps * 80 / m_pxPerBeat);
    } else {
        const int rows = static_cast<int>(gridBottom() / m_keyH);
        const int base = m_drumView ? 128 - static_cast<int>(m_rowKeys.size()) : 0;
        m_topPitch = std::clamp(m_topPitch + static_cast<int>(std::lround(steps * 3)), std::min(127, base + rows - 1), 127);
    }
    update();
    e->accept();
}

bool PianoGrid::event(QEvent *e) {
    // While the roll has the keys, its edit keys act on notes, whatever
    // they do elsewhere (Ctrl+D duplicates notes, not clips).
    if (e->type() == QEvent::ShortcutOverride) {
        auto *k = static_cast<QKeyEvent *>(e);
        if (k->matches(QKeySequence::Copy) || k->matches(QKeySequence::Cut) || k->matches(QKeySequence::Paste) ||
            k->matches(QKeySequence::SelectAll) || k->key() == Qt::Key_Delete || k->key() == Qt::Key_Backspace ||
            (k->key() == Qt::Key_D && k->modifiers() == Qt::ControlModifier)) {
            e->accept();
            return true;
        }
    }
    return QWidget::event(e);
}

void PianoGrid::keyPressEvent(QKeyEvent *e) {
    af2::Editor &ed = m_project->session()->editor();
    if (e->matches(QKeySequence::Copy)) {
        m_roll->copyNotes();
        return;
    }
    if (e->matches(QKeySequence::Cut)) {
        m_roll->cutNotes();
        return;
    }
    if (e->matches(QKeySequence::Paste)) {
        m_roll->pasteNotes();
        return;
    }
    if (e->key() == Qt::Key_D && e->modifiers() == Qt::ControlModifier) {
        m_roll->duplicateNotes();
        return;
    }
    if ((e->key() == Qt::Key_Delete || e->key() == Qt::Key_Backspace) && !m_picked.isEmpty()) {
        const std::vector<uint32_t> idx = pickedIdx();
        if (ed.mt_delete_notes(m_clip, rust::Slice<const uint32_t>(idx.data(), idx.size()))) {
            m_picked.clear();
            m_project->notifyEdited();
        }
        return;
    }
    if (e->matches(QKeySequence::SelectAll)) {
        m_picked.clear();
        for (int i = 0; i < m_notes.size(); ++i)
            m_picked << i;
        update();
        return;
    }
    // --- mixwin: Ctrl+G steps through the common snap values (Shift: back).
    if (e->key() == Qt::Key_G && (e->modifiers() & Qt::ControlModifier)) {
        m_roll->setSnap(af2::piano_snap_cycled(static_cast<uint8_t>(m_roll->snap()), e->modifiers() & Qt::ShiftModifier));
        return;
    }
    // --- end mixwin
    if (e->key() == Qt::Key_Q && e->modifiers() == Qt::NoModifier) {
        m_roll->quantize();
        return;
    }
    if (e->key() == Qt::Key_Escape && !m_picked.isEmpty()) {
        m_picked.clear();
        update();
        return;
    }
    QWidget::keyPressEvent(e);
}

void PianoGrid::mouseDoubleClickEvent(QMouseEvent *e) {
    // A double-clicked tuning stem: no tuning (one undo step).
    const QPointF pos = e->position();
    if (m_clip && m_roll->lane() == -3 && pos.y() >= gridBottom() && pos.x() >= keysW()) {
        m_drag = Drag::None;
        for (int i = 0; i < m_notes.size(); ++i)
            if (std::abs(beatToX(m_notes[i].start) - pos.x()) < 8 && m_notes[i].cents != 0) {
                af2::Editor &ed = m_project->session()->editor();
                const uint32_t idx = static_cast<uint32_t>(i);
                ed.mt_begin_live();
                ed.mt_set_note_cents(m_clip, rust::Slice<const uint32_t>(&idx, 1), 0.0f);
                ed.mt_end_drag("Note tuning");
                m_project->notifyEdited();
                return;
            }
        return;
    }
    QWidget::mouseDoubleClickEvent(e);
}

double PianoGrid::laneValueAt(double y) const { return std::clamp((height() - 2 - y) / (kLaneH - 6), 0.0, 1.0); }

void PianoGrid::setLaneAt(double x, double y) {
    const int lane = m_roll->lane();
    if (lane == -1) {
        setVelocityAt(x, y);
        return;
    }
    af2::Editor &ed = m_project->session()->editor();
    const double frac = laneValueAt(y);
    if (lane >= 0) {
        // A controller: drawn where the mouse passes.
        const double b = std::max(0.0, xToBeat(x));
        ed.mt_paint_control(m_clip, static_cast<uint8_t>(lane), m_laneFrom, b, static_cast<float>(frac));
        m_laneFrom = b;
        m_project->notifyLive();
        update();
        return;
    }
    std::vector<uint32_t> idx = pickedIdx();
    if (idx.empty()) {
        int best = -1;
        double bestD = 8;
        for (int i = 0; i < m_notes.size(); ++i) {
            const double d = std::abs(beatToX(m_notes[i].start) - x);
            if (d < bestD)
                bestD = d, best = i;
        }
        if (best < 0)
            return;
        idx.push_back(static_cast<uint32_t>(best));
    }
    const rust::Slice<const uint32_t> sl(idx.data(), idx.size());
    if (lane == -2) {
        ed.mt_set_note_pan(m_clip, sl, static_cast<float>(frac * 2 - 1));
    } else {
        // Upstream's tuning drag (piano_tune::dragged_cents): to the cent;
        // Shift finely from where it was, Ctrl semitones, Alt quarter tones.
        const Qt::KeyboardModifiers mods = QGuiApplication::keyboardModifiers();
        const float u = static_cast<float>(frac * 2 - 1);
        const float dyUp = static_cast<float>(m_press.y() - y);
        ed.mt_set_note_cents(m_clip, sl,
                             af2::piano_tune_dragged(u, m_tuneFrom, dyUp, mods & Qt::ShiftModifier,
                                                     mods & Qt::ControlModifier, mods & Qt::AltModifier));
    }
    m_project->notifyLive();
    reload();
}

void PianoGrid::audition(int pitch, int velocity) {
    if (!m_track || pitch == m_sounding)
        return;
    auditionOff();
    m_project->session()->editor().mt_audition_on(m_track, static_cast<uint8_t>(std::clamp(pitch, 0, 127)),
                                                  static_cast<uint8_t>(std::clamp(velocity, 1, 127)), 0.0f);
    m_sounding = pitch;
}

void PianoGrid::auditionOff() {
    if (m_sounding >= 0)
        m_project->session()->editor().mt_audition_off(static_cast<uint8_t>(m_sounding));
    m_sounding = -1;
}
