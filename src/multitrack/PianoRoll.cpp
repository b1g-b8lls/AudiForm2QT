// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.
#include "multitrack/PianoRoll.h"

#include "Project.h"
#include "Session.h"
#include "rust/cxx.h"
#include "af2_bridge_cxx/lib.h"

#include <QComboBox>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QMouseEvent>
#include <QPainter>
#include <QToolButton>
#include <QVBoxLayout>
#include <QWheelEvent>

#include <algorithm>
#include <cmath>

namespace {
constexpr int kEdge = 6;          // how far an end grabs for stretching
const double kGrids[] = {1.0, 0.5, 0.25, 0.125, 1.0 / 3, 1.0 / 6};

bool isBlack(int pitch) {
    const int k = pitch % 12;
    return k == 1 || k == 3 || k == 6 || k == 8 || k == 10;
}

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
    m_gridBox = new QComboBox(this);
    m_gridBox->setObjectName("PianoGrid");
    m_gridBox->addItems({tr("1/4"), tr("1/8"), tr("1/16"), tr("1/32"), tr("1/8 triplet"), tr("1/16 triplet")});
    m_gridBox->setCurrentIndex(2);
    m_gridBox->setToolTip(tr("Where notes land (hold Alt to leave the grid)"));
    auto *quant = new QToolButton(this);
    quant->setText(tr("Quantize"));
    quant->setToolTip(tr("Pull the picked notes (or all) to the grid (Q)"));
    connect(quant, &QToolButton::clicked, this, &PianoRoll::quantize);
    m_grid = new PianoGrid(project, this);

    auto *bar = new QHBoxLayout;
    bar->addWidget(m_title, 1);
    bar->addWidget(new QLabel(tr("Tool:"), this));
    bar->addWidget(m_toolBox);
    bar->addWidget(new QLabel(tr("Grid:"), this));
    bar->addWidget(m_gridBox);
    bar->addWidget(quant);
    auto *v = new QVBoxLayout(this);
    v->setContentsMargins(4, 4, 4, 4);
    v->addLayout(bar);
    v->addWidget(m_grid, 1);

    connect(project, &Project::changed, this, &PianoRoll::refresh);
    connect(project, &Project::loaded, this, [this] { setClip(0); });
    connect(project->session(), &Session::positionChanged, m_grid, qOverload<>(&QWidget::update));
    setEnabled(false);
}

double PianoRoll::gridStep() const { return kGrids[std::clamp(m_gridBox->currentIndex(), 0, 5)]; }

bool PianoRoll::drawTool() const { return m_toolBox->currentIndex() == 0; }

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
    m_grid->reload();
}

void PianoRoll::quantize() {
    if (!m_clip)
        return;
    const std::vector<uint32_t> idx(m_grid->picked().begin(), m_grid->picked().end());
    if (m_project->session()->editor().mt_quantize_notes(m_clip, rust::Slice<const uint32_t>(idx.data(), idx.size()),
                                                          gridStep(), 1.0, 0.0))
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
            m_notes << PianoNote{n.pitch, n.start, n.length, n.velocity};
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
    return QRectF(x0, pitchToY(n.pitch), std::max(3.0, x1 - x0), m_keyH);
}

void PianoGrid::showPitch(int pitch) {
    const int rows = std::max(1, static_cast<int>(gridBottom() / m_keyH));
    m_topPitch = std::clamp(pitch + rows / 2, std::min(127, rows - 1), 127);
    update();
}

double PianoGrid::snapped(double beat, bool free) const {
    if (free)
        return beat;
    const double g = m_roll->gridStep();
    return std::round(beat / g) * g;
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
    // Rows: black keys darker; C lines stronger.
    for (int pitch = m_topPitch; pitch >= 0; --pitch) {
        const double y = pitchToY(pitch);
        if (y > bottom)
            break;
        const QRectF row(kKeysW, y, width() - kKeysW, m_keyH);
        if (isBlack(pitch))
            p.fillRect(row, pal.color(QPalette::AlternateBase));
        if (pitch % 12 == 0) {
            p.setPen(pal.color(QPalette::Mid));
            p.drawLine(QPointF(kKeysW, y + m_keyH), QPointF(width(), y + m_keyH));
        }
    }
    // Beats: grid lines, beat lines, bar lines (four beats).
    const double g = m_roll->gridStep();
    const double first = std::floor(m_beat0 / g) * g;
    for (double b = first; beatToX(b) < width(); b += g) {
        const double x = beatToX(b);
        if (x < kKeysW)
            continue;
        const bool bar = std::fmod(std::abs(b) + 1e-9, 4.0) < 1e-6;
        const bool beat = std::fmod(std::abs(b) + 1e-9, 1.0) < 1e-6;
        QColor c = pal.color(QPalette::Mid);
        c.setAlpha(bar ? 255 : beat ? 140 : 60);
        p.setPen(QPen(c, 0));
        p.drawLine(QPointF(x, 0), QPointF(x, bottom));
    }
    // Past the clip's end: shaded.
    const double endX = beatToX(m_length);
    if (endX < width())
        p.fillRect(QRectF(std::max<double>(endX, kKeysW), 0, width(), bottom), QColor(0, 0, 0, 40));

    // Notes.
    const QColor accent = pal.color(QPalette::Highlight);
    for (int i = 0; i < m_notes.size(); ++i) {
        const PianoNote &n = m_notes[i];
        const QRectF r = noteRect(n);
        if (r.right() < kKeysW || r.left() > width() || r.bottom() < 0 || r.top() > bottom)
            continue;
        QColor fill = accent;
        fill.setAlphaF(0.35 + 0.65 * n.velocity / 127.0);
        const bool sel = m_picked.contains(i);
        p.fillRect(r.adjusted(0, 1, 0, -1), sel ? fill.lighter(140) : fill);
        p.setPen(QPen(sel ? pal.color(QPalette::Text) : accent.darker(150), sel ? 1.5 : 1));
        p.drawRect(r.adjusted(0, 1, 0, -1));
        if (r.width() > 28 && m_keyH >= 9) {
            p.setPen(pal.color(QPalette::HighlightedText));
            p.drawText(r.adjusted(3, 0, 0, 0), Qt::AlignVCenter | Qt::AlignLeft, noteName(n.pitch));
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
        const double ph = ed.mt_midi_beats(m_clip, m_project->session()->position());
        if (ph >= 0 && ph <= m_length) {
            p.setPen(QPen(pal.color(QPalette::Accent), 2));
            p.drawLine(QPointF(beatToX(ph), 0), QPointF(beatToX(ph), height()));
        }
    }

    // Keys down the left.
    p.fillRect(QRectF(0, 0, kKeysW, bottom), pal.color(QPalette::Window));
    for (int pitch = m_topPitch; pitch >= 0; --pitch) {
        const double y = pitchToY(pitch);
        if (y > bottom)
            break;
        const QRectF key(0, y, kKeysW - 1, m_keyH);
        p.fillRect(key.adjusted(isBlack(pitch) ? 0 : 0, 0, isBlack(pitch) ? -16 : 0, 0),
                   isBlack(pitch) ? QColor(30, 30, 30) : QColor(240, 240, 240));
        p.setPen(QColor(120, 120, 120));
        p.drawLine(key.bottomLeft(), key.bottomRight());
        if (pitch % 12 == 0 && m_keyH >= 8) {
            p.setPen(QColor(40, 40, 40));
            p.drawText(key.adjusted(0, 0, -3, 0), Qt::AlignRight | Qt::AlignVCenter, noteName(pitch));
        }
    }

    // The velocity lane.
    const QRectF lane(kKeysW, bottom, width() - kKeysW, kLaneH);
    p.fillRect(QRectF(0, bottom, width(), kLaneH), pal.color(QPalette::Window).darker(105));
    p.setPen(pal.color(QPalette::Mid));
    p.drawLine(QPointF(0, bottom), QPointF(width(), bottom));
    p.setPen(pal.color(QPalette::PlaceholderText));
    p.drawText(QRectF(4, bottom, kKeysW - 6, kLaneH), Qt::AlignLeft | Qt::AlignVCenter, tr("Velocity"));
    for (int i = 0; i < m_notes.size(); ++i) {
        const PianoNote &n = m_notes[i];
        const double x = beatToX(n.start);
        if (x < kKeysW || x > width())
            continue;
        const double h = (lane.height() - 6) * n.velocity / 127.0;
        const bool sel = m_picked.contains(i);
        p.setPen(QPen(sel ? pal.color(QPalette::Text) : accent, 2));
        p.drawLine(QPointF(x, lane.bottom() - 2), QPointF(x, lane.bottom() - 2 - h));
        p.setBrush(sel ? pal.color(QPalette::Text) : accent);
        p.drawEllipse(QPointF(x, lane.bottom() - 2 - h), 2.5, 2.5);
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
    m_free = e->modifiers() & Qt::AltModifier;
    const bool shift = e->modifiers() & Qt::ShiftModifier;
    if (m_press.x() < kKeysW)
        return;
    if (m_press.y() >= gridBottom()) {
        if (e->button() == Qt::LeftButton) {
            ed.mt_begin_live();
            m_drag = Drag::Velocity;
            setVelocityAt(m_press.x(), m_press.y());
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
        m_pressBeat = part == Drag::End ? n.start + n.length : n.start;
        m_pressPitch = n.pitch;
        m_drag = part;
        ed.mt_begin_notes(m_clip);
        update();
        return;
    }
    if (m_roll->drawTool() && !shift) {
        // A new note one grid step long, at the grid line before the click.
        const double g = m_roll->gridStep();
        const double raw = xToBeat(m_press.x());
        const double b = m_free ? raw : std::floor(raw / g + 1e-9) * g;
        if (b < 0 || b >= m_length)
            return;
        const int pitch = yToPitch(m_press.y());
        const qint64 i = ed.mt_add_note(m_clip, static_cast<uint8_t>(pitch), b, g, 100);
        if (i < 0)
            return;
        reload();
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
        const int semis = yToPitch(m_now.y()) - yToPitch(m_press.y());
        ed.mt_drag_notes(slice, 0, to - m_pressBeat, semis);
        break;
    }
    case Drag::End:
    case Drag::Start: {
        const double to = snapped(m_pressBeat + dBeat, m_free);
        ed.mt_drag_notes(slice, m_drag == Drag::End ? 1 : 2, to - m_pressBeat, 0);
        break;
    }
    case Drag::Velocity:
        setVelocityAt(m_now.x(), m_now.y());
        return;
    case Drag::Box: {
        const QRectF b = QRectF(m_press, m_now).normalized();
        const rust::Vec<uint32_t> in = ed.mt_notes_in_box(m_clip, xToBeat(b.left()), xToBeat(b.right()),
                                                          yToPitch(b.bottom()), yToPitch(b.top()));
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
        ed.mt_end_drag("Velocity");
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
        m_beat0 = std::max(0.0, at - (e->position().x() - kKeysW) / m_pxPerBeat);
    } else if (e->modifiers() & Qt::ShiftModifier) {
        m_beat0 = std::max(0.0, m_beat0 - steps * 80 / m_pxPerBeat);
    } else {
        const int rows = static_cast<int>(gridBottom() / m_keyH);
        m_topPitch = std::clamp(m_topPitch + static_cast<int>(std::lround(steps * 3)), std::min(127, rows - 1), 127);
    }
    update();
    e->accept();
}

void PianoGrid::keyPressEvent(QKeyEvent *e) {
    af2::Editor &ed = m_project->session()->editor();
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
