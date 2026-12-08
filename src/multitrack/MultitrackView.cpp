// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.
// Adapted from AudiForm 2's app/src/multitrack.rs (the clip handles, the
// gestures and the wheel), © The Audiform2 contributors, GPL-3.0-or-later.
#include "multitrack/MultitrackView.h"
#include "Prefs.h"
#include "Theme.h"
#include "chrome/ChromeFx.h"
#include "chrome/Hud.h"
#include "chrome/Skin.h"
#include "widgets/Chrome.h" // --- legible: inkOn

#include <QDateTime>
#include <QFileInfo> // --- drop-ghost
#include <QContextMenuEvent>
#include <QInputDialog>
#include <QKeyEvent>
#include <QMenu>
#include <QMimeData>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QSettings>
#include <QUrl>
#include <QVarLengthArray>
#include <QWheelEvent>
#include <cmath>
#include <optional>

#include "TimeFormat.h"
#include "dialogs/MissingFilesDialog.h"
#include "dialogs/ClipPropertiesDialog.h"
#include "views/TimeRuler.h"
#include "views/TimeView.h"
#include "views/WheelInput.h"
#include "multitrack/Snapping.h"
#include "sessions/SessionFiles.h" // --- sessions: session clips
#include "widgets/FilesPanel.h" // --- p2-sess: kSessionMime // --- end p2-sess

namespace {
// Room under the last track.
constexpr int kTail = 40;
// Pixels from a clip's end that grab it to trim.
constexpr double kEdgePx = 6.0;
// Clip name strip.
constexpr double kNameH = 15.0;
// Handle size.
constexpr double kHandle = 7.0;
// How far a press must move to start a drag.
constexpr double kDragThreshold = 3.0;
// Snapping reach (upstream: 8 px).
constexpr double kSnapPx = 8.0;
// Track heights by wheel.
constexpr double kMinTrackH = 30.0, kMaxTrackH = 600.0;
// The master's automation row.
constexpr double kMasterH = 64.0;
// How near a lane's line or point the pointer must be to take it.
constexpr double kLanePx = 5.0;

// A lane's value at `t` (none with no points): straight lines between
// points, steps after a Hold point (splines drawn straight).
std::optional<double> laneValueAt(const MtLane &l, double t) {
    if (l.points.isEmpty())
        return std::nullopt;
    if (t <= l.points.first().x())
        return l.points.first().y();
    for (int i = 0; i + 1 < l.points.size(); ++i) {
        const QPointF a = l.points[i], b = l.points[i + 1];
        if (t < b.x()) {
            if (l.curves.value(i) == 1 || b.x() - a.x() < 1e-12)
                return a.y();
            return a.y() + (b.y() - a.y()) * (t - a.x()) / (b.x() - a.x());
        }
    }
    return l.points.last().y();
}
} // namespace

MultitrackView::MultitrackView(Project *project, TimeView *view, QWidget *parent)
    : QWidget(parent), m_project(project), m_view(view) {
    setAttribute(Qt::WA_OpaquePaintEvent);
    setFocusPolicy(Qt::ClickFocus);
    setMouseTracking(true);
    setAcceptDrops(true);
    m_heightRest.setSingleShot(true);
    m_heightRest.setInterval(400);
    connect(&m_heightRest, &QTimer::timeout, this, [this] { m_project->endGesture(QStringLiteral("Track height")); });
    // --- drop-ghost: what the reader found, taken in while files are dragged
    m_peekTick.setInterval(30);
    connect(&m_peekTick, &QTimer::timeout, this, &MultitrackView::refreshPeeks);
    // --- end drop-ghost

    connect(project, &Project::changed, this, &MultitrackView::reload);
    // The theme's confetti drifts over the lane art (src/chrome/Skin).
    connect(ChromeFx::instance(), &ChromeFx::tick, this, [this] {
        if (Skin::confettiOn() && isVisible())
            update();
    });
    auto holdConfetti = [this] { ChromeFx::instance()->hold(this, Skin::confettiOn()); };
    connect(Theme::instance(), &Theme::changed, this, holdConfetti);
    connect(Theme::instance(), &Theme::changed, this, &MultitrackView::invalidateClips);
    holdConfetti();
    connect(this, &QObject::destroyed, ChromeFx::instance(), [self = static_cast<const void *>(this)] {
        ChromeFx::instance()->hold(self, false);
    });
    m_prerenderTick.setInterval(33);
    connect(&m_prerenderTick, &QTimer::timeout, this, qOverload<>(&QWidget::update));
    connect(project->session(), &Session::trackLiveChanged, this, qOverload<>(&QWidget::update));
    connect(project, &Project::loaded, this, &MultitrackView::reload);
    // Clip keyframe lines and MIDI velocity show as View says.
    connect(Prefs::instance(), &Prefs::changed, this, &MultitrackView::reload);
    connect(project, &Project::cursorChanged, this, qOverload<>(&QWidget::update));
    connect(project, &Project::selectionChanged, this, qOverload<>(&QWidget::update));
    connect(view, &TimeView::changed, this, qOverload<>(&QWidget::update));
    Session *s = project->session();
    connect(s, &Session::markersChanged, this, qOverload<>(&QWidget::update));
    connect(s, &Session::positionChanged, this, [this](double t) { movePlayhead(t); });
    // While recording onto tracks, the takes grow behind the playhead.
    m_recTick.setInterval(50);
    connect(&m_recTick, &QTimer::timeout, this, qOverload<>(&QWidget::update));
    connect(s, &Session::recordingChanged, this, [this](bool on) {
        if (on && m_project->session()->isMultitrack())
            m_recTick.start();
        else
            m_recTick.stop();
        update();
    });
    connect(Snapping::instance(), &Snapping::changed, this, qOverload<>(&QWidget::update));
    connect(s, &Session::playingChanged, this, [this](bool on) {
        if (!on)
            movePlayhead(-1);
    });
    reload();
}

void MultitrackView::reload() {
    m_tracks = m_project->tracks();
    m_clips = m_project->clips();
    m_trackLanes.clear();
    for (const MtTrack &t : std::as_const(m_tracks))
        if (m_project->trackOptions(t.id).show_lanes)
            m_trackLanes.insert(t.id, m_project->lanes(static_cast<qint64>(t.id)));
    m_masterLanes = m_project->hasSession() ? m_project->lanes(-1) : QList<MtLane>();
    m_clipLanes.clear();
    for (quint64 c : m_project->clipsShowingLanes())
        m_clipLanes.insert(c, m_project->lanes(Project::clipOwner(c)));
    // Enable Clip Keyframe Editing: every audio clip's volume and pan
    // lines, but for clips showing a lane picked from their menu or
    // whose lines were hidden there.
    m_clipLines.clear();
    if (Prefs::clipKeyframes())
        for (const MtClip &c : std::as_const(m_clips))
            if (!c.midi && !m_project->clipLanesShown(c.id) && !m_project->clipLinesHidden(c.id))
                m_clipLines.insert(c.id, m_project->clipLines(c.id));
    // MIDI Velocity on Clips: the notes' velocities, a dot per start and
    // velocity (upstream's velocity_dots).
    m_velDots.clear();
    if (Prefs::midiVelocityLines() && m_project->hasSession()) {
        af2::Editor &ed = m_project->session()->editor();
        for (const MtClip &c : std::as_const(m_clips)) {
            if (!c.midi)
                continue;
            QList<VelDot> dots;
            QList<double> beats;
            uint32_t i = 0;
            for (const af2::NoteInfo &n : ed.mt_midi_notes(c.id)) {
                const double t = ed.mt_midi_secs(c.id, n.start);
                if (n.start >= 0 && t >= c.start - 1e-9 && t < c.end()) {
                    int k = 0;
                    for (; k < dots.size(); ++k)
                        if (beats[k] == n.start && dots[k].velocity == n.velocity)
                            break;
                    if (k == dots.size()) {
                        dots << VelDot{t, n.velocity, n.pitch, {}};
                        beats << n.start;
                    }
                    dots[k].notes.push_back(i);
                }
                ++i;
            }
            if (!dots.isEmpty())
                m_velDots.insert(c.id, dots);
        }
    }
    setScroll(m_scroll); // the content may have shrunk
    invalidateClips();
}

void MultitrackView::invalidateClips() {
    m_layerDirty = true;
    update();
}

void MultitrackView::movePlayhead(double t) {
    // Only the strips the playhead leaves and enters are drawn again (the
    // HUD laser's glow reaches 16 px either side); a page turn while it is
    // followed redraws everything through the view's change.
    constexpr int kReach = 18;
    QRegion r;
    for (double s : {m_playhead, t})
        if (s >= 0) {
            const int x = int(std::lround(timeToX(s)));
            r += QRect(x - kReach, 0, 2 * kReach, height());
        }
    m_playhead = t;
    if (!r.isEmpty())
        update(r);
}

void MultitrackView::resizeEvent(QResizeEvent *e) {
    m_layerDirty = true;
    QWidget::resizeEvent(e);
}

void MultitrackView::changeEvent(QEvent *e) {
    if (e->type() == QEvent::PaletteChange || e->type() == QEvent::StyleChange || e->type() == QEvent::FontChange)
        m_layerDirty = true;
    QWidget::changeEvent(e);
}

void MultitrackView::setTool(Tool t) {
    if (t == m_tool)
        return;
    m_tool = t;
    setCursor(t == Razor ? Qt::CrossCursor : Qt::ArrowCursor);
    Q_EMIT toolChanged(t);
    invalidateClips(); // the clips' handles show with the Move tool only
}

int MultitrackView::contentHeight() const {
    double h = kTail + (hasMasterRow() ? kMasterH : 0);
    for (const MtTrack &t : m_tracks)
        h += t.height;
    return static_cast<int>(std::ceil(h));
}

void MultitrackView::setScroll(int px) {
    px = std::clamp(px, 0, std::max(0, contentHeight() - height()));
    if (px == m_scroll)
        return;
    m_scroll = px;
    Q_EMIT scrolled(px);
    update();
}

double MultitrackView::timeToX(double t) const {
    return (t - m_view->start()) / std::max(1e-12, m_view->length()) * width();
}

double MultitrackView::xToTime(double x) const { return m_view->start() + x / std::max(1, width()) * m_view->length(); }

double MultitrackView::rowTop(int row) const {
    double y = -m_scroll;
    for (int i = 0; i < row && i < m_tracks.size(); ++i)
        y += m_tracks[i].height;
    if (row > m_tracks.size())
        y += (row - m_tracks.size()) * 84.0;
    return y;
}

int MultitrackView::rowAt(double y) const {
    double top = -m_scroll;
    for (int i = 0; i < m_tracks.size(); ++i) {
        if (y < top + m_tracks[i].height)
            return y < top ? -1 : i;
        top += m_tracks[i].height;
    }
    return static_cast<int>(m_tracks.size()) + std::max(0, static_cast<int>((y - top) / 84.0));
}

int MultitrackView::rowLayers(int row) const {
    int n = 0;
    for (const MtClip &c : m_clips)
        if (c.track == row)
            n = std::max(n, c.layers);
    return n;
}

QRectF MultitrackView::clipRect(const MtClip &c) const {
    double top = rowTop(c.track);
    double h = c.track < m_tracks.size() ? m_tracks[c.track].height : 84.0;
    if (c.layers > 0) {
        // Its band on an unfolded track, the top layer at the top
        // (upstream's layers::band).
        const int n = c.layers;
        const double bh = h / n;
        top += (n - 1 - std::min(c.layer, n - 1)) * bh;
        h = bh;
    }
    const double x0 = timeToX(c.start), x1 = timeToX(c.end());
    return QRectF(x0, top + 2, std::max(1.0, x1 - x0), std::max(4.0, h - 4));
}

QRectF MultitrackView::masterRow() const {
    double y = -m_scroll;
    for (const MtTrack &t : m_tracks)
        y += t.height;
    return QRectF(0, y, width(), kMasterH);
}

QRectF MultitrackView::laneArea(const QRectF &row) { return row.adjusted(0, 6, 0, -6); }

double MultitrackView::valueToY(const QRectF &a, const MtLane &l, double v) {
    const double f = (v - l.min) / std::max(1e-9, l.max - l.min);
    return a.bottom() - std::clamp(f, 0.0, 1.0) * a.height();
}

double MultitrackView::yToValue(const QRectF &a, const MtLane &l, double y) {
    const double f = (a.bottom() - y) / std::max(1.0, a.height());
    return l.min + std::clamp(f, 0.0, 1.0) * (l.max - l.min);
}

QList<MultitrackView::ShownLane> MultitrackView::shownLanes() const {
    QList<ShownLane> out;
    // Clips' own lanes first: over their clip, they take the mouse.
    for (const MtClip &c : m_clips) {
        const auto it = m_clipLanes.constFind(c.id);
        if (it == m_clipLanes.constEnd() || it->isEmpty())
            continue;
        const qint64 owner = Project::clipOwner(c.id);
        const int lane = std::clamp(m_project->shownLane(owner), 0, int(it->size()) - 1);
        const MtLane &l = (*it)[lane];
        const QRectF r = clipRect(c);
        out << ShownLane{owner, lane, l, r.height() >= 34 ? r.adjusted(0, kNameH, 0, 0) : r, l.value};
    }
    // Keyframe editing's lines (upstream's clip_lanes.rs lines): volume
    // in the theme's second light, pan in its main light, the rest in
    // turn.
    if (!m_clipLines.isEmpty()) {
        const Theme *th = Theme::instance();
        QColor alt = th->lookColor("accent_alt");
        if (!alt.isValid())
            alt = th->colors().playhead;
        const QColor accent = palette().color(QPalette::Highlight);
        const QColor others[] = {th->colors().marker.isValid() ? th->colors().marker : QColor(230, 200, 90),
                                 QColor(120, 205, 160), QColor(215, 140, 230), QColor(235, 175, 80)};
        for (const MtClip &c : m_clips) {
            const auto it = m_clipLines.constFind(c.id);
            if (it == m_clipLines.constEnd())
                continue;
            const QRectF r = clipRect(c);
            const QRectF row = r.height() >= 34 ? r.adjusted(0, kNameH, 0, 0) : r;
            int n = 0;
            for (int k = 0; k < it->size(); ++k) {
                const Project::ClipLine &l = (*it)[k];
                ShownLane sl{Project::clipOwner(c.id), l.lane, l.data, row, l.data.value};
                sl.keyframes = true;
                sl.stack = k;
                sl.color = l.data.target == 0 ? alt : l.data.target == 1 ? accent : others[n++ % 4];
                out << sl;
            }
        }
    }
    for (int i = 0; i < m_tracks.size(); ++i) {
        const MtTrack &t = m_tracks[i];
        const auto it = m_trackLanes.constFind(t.id);
        if (it == m_trackLanes.constEnd() || it->isEmpty())
            continue;
        const int lane = std::clamp(m_project->shownLane(static_cast<qint64>(t.id)), 0, int(it->size()) - 1);
        const MtLane &l = (*it)[lane];
        const double fb = l.value;
        out << ShownLane{static_cast<qint64>(t.id), lane, l, QRectF(0, rowTop(i), width(), t.height), fb};
    }
    if (hasMasterRow()) {
        const int lane = std::clamp(m_project->shownLane(-1), 0, int(m_masterLanes.size()) - 1);
        out << ShownLane{-1, lane, m_masterLanes[lane], masterRow(), m_masterLanes[lane].value};
    }
    return out;
}

MultitrackView::HitResult MultitrackView::laneHit(const QPointF &pp) const {
    if (m_tool != Move)
        return {};
    for (const ShownLane &s : shownLanes()) {
        if (!s.row.contains(pp) || s.data.target == 255)
            continue;
        const QRectF a = laneArea(s.row);
        HitResult h;
        h.owner = s.owner;
        h.lane = s.lane;
        h.value = yToValue(a, s.data, pp.y());
        h.target = s.data.target;
        for (int i = 0; i < s.data.points.size(); ++i) {
            const QPointF q(timeToX(s.data.points[i].x()), valueToY(a, s.data, s.data.points[i].y()));
            if (QLineF(q, pp).length() <= kLanePx + 1) {
                h.hit = Hit::LanePoint;
                h.point = i;
                return h;
            }
        }
        const double v = laneValueAt(s.data, xToTime(pp.x())).value_or(s.fallback);
        if (std::abs(valueToY(a, s.data, v) - pp.y()) <= kLanePx) {
            h.hit = Hit::LaneLine;
            return h;
        }
        if (s.owner == -1) {
            h.hit = Hit::None; // the master row has no clips under it
            return h;
        }
    }
    return {};
}

void MultitrackView::drawLane(QPainter &p, const ShownLane &s) {
    const QRectF a = laneArea(s.row);
    const MtLane &l = s.data;
    QColor line = s.color.isValid() ? s.color : palette().color(QPalette::Highlight).darker(110);
    if (!l.enabled)
        line = palette().color(QPalette::PlaceholderText);
    p.setPen(QPen(line, 1.5));
    p.setBrush(Qt::NoBrush);
    QPainterPath path;
    if (l.points.isEmpty()) {
        const double y = valueToY(a, l, s.fallback);
        path.moveTo(0, y);
        path.lineTo(width(), y);
    } else {
        path.moveTo(0, valueToY(a, l, l.points.first().y()));
        for (int i = 0; i < l.points.size(); ++i) {
            const QPointF q(timeToX(l.points[i].x()), valueToY(a, l, l.points[i].y()));
            if (i > 0 && l.curves.value(i - 1) == 1) // hold: a step
                path.lineTo(q.x(), path.currentPosition().y());
            path.lineTo(q);
        }
        path.lineTo(width(), path.currentPosition().y());
    }
    p.drawPath(path);
    // Points.
    p.setPen(QPen(palette().color(QPalette::Base), 1));
    p.setBrush(line);
    for (int i = 0; i < l.points.size(); ++i) {
        const QPointF q(timeToX(l.points[i].x()), valueToY(a, l, l.points[i].y()));
        if (q.x() < -6 || q.x() > width() + 6)
            continue;
        if (l.curves.value(i) == 1)
            p.drawRect(QRectF(q.x() - 3, q.y() - 3, 6, 6));
        else
            p.drawEllipse(q, 3.5, 3.5);
    }
    // What is being written while playing.
    if (l.draft.size() > 1) {
        QPainterPath d;
        for (int i = 0; i < l.draft.size(); ++i) {
            const QPointF q(timeToX(l.draft[i].x()), valueToY(a, l, l.draft[i].y()));
            i == 0 ? d.moveTo(q) : d.lineTo(q);
        }
        p.setPen(QPen(QColor(230, 80, 60), 2));
        p.setBrush(Qt::NoBrush);
        p.drawPath(d);
    }
    if (s.keyframes) {
        // One label under another, in the line's colour, where there is room.
        if (s.row.width() > 60 && (s.stack + 1) * 11 < s.row.height()) {
            QFont f = p.font();
            f.setPointSizeF(f.pointSizeF() * 0.8);
            p.setFont(f);
            p.setPen(line);
            p.drawText(QPointF(s.row.left() + 4, s.row.top() + 10 + 11 * s.stack), l.label);
        }
        return;
    }
    p.setPen(palette().color(QPalette::PlaceholderText));
    p.drawText(a.adjusted(4, 0, 0, 0), Qt::AlignLeft | Qt::AlignTop, l.label + (l.enabled ? QString() : tr(" (off)")));
}

// --- MIDI velocity on clips ----------------------------------------------------------

QRectF MultitrackView::velBody(const MtClip &c) const {
    // Under the clip's name, clear of its bottom edge (upstream: 21 and 7).
    const QRectF r = clipRect(c);
    return QRectF(r.left(), r.top() + kNameH + 4, r.width(), r.height() - kNameH - 11);
}

QPair<quint64, int> MultitrackView::velHit(const QPointF &pp) const {
    if (m_velDots.isEmpty())
        return {0, -1};
    for (const MtClip &c : m_clips) {
        const auto it = m_velDots.constFind(c.id);
        if (it == m_velDots.constEnd())
            continue;
        const QRectF b = velBody(c);
        if (b.width() < 10 || b.height() < 12 || !b.adjusted(-5, -5, 5, 5).contains(pp))
            continue;
        for (int k = 0; k < it->size(); ++k) {
            const VelDot &d = (*it)[k];
            const QPointF q(timeToX(d.t), b.bottom() - d.velocity / 127.0 * b.height());
            if (std::abs(q.x() - pp.x()) <= 5 && std::abs(q.y() - pp.y()) <= 5)
                return {c.id, k};
        }
    }
    return {0, -1};
}

void MultitrackView::drawVelocity(QPainter &p) {
    if (m_velDots.isEmpty())
        return;
    p.save();
    p.setRenderHint(QPainter::Antialiasing);
    for (const MtClip &c : std::as_const(m_clips)) {
        const auto it = m_velDots.constFind(c.id);
        if (it == m_velDots.constEnd())
            continue;
        const QRectF b = velBody(c);
        if (b.width() < 10 || b.height() < 12 || b.bottom() < 0 || b.top() > height())
            continue;
        p.setClipRect(b.adjusted(0, -5, 0, 5));
        const QColor col = c.color.isValid() ? c.color.lighter(160) : palette().color(QPalette::Highlight);
        QColor stem = col;
        stem.setAlphaF(0.75);
        for (const VelDot &d : *it) {
            const double x = timeToX(d.t);
            if (x < -6 || x > width() + 6)
                continue;
            const QPointF at(x, b.bottom() - d.velocity / 127.0 * b.height());
            p.setPen(QPen(stem, 1.5));
            p.drawLine(QPointF(x, b.bottom()), at);
            p.setPen(Qt::NoPen);
            p.setBrush(col);
            p.drawEllipse(at, 2.5, 2.5);
        }
        if (m_gesture == Gesture::Velocity && c.id == m_velClip) {
            const QPointF at(timeToX(m_velX), b.bottom() - m_velNow / 127.0 * b.height());
            p.setClipping(false);
            p.setBrush(Qt::NoBrush);
            p.setPen(QPen(col, 1.5));
            p.drawEllipse(at, 5, 5);
            p.setPen(palette().color(QPalette::Text));
            p.drawText(at + QPointF(8, -6), tr("Velocity %1").arg(m_velNow));
        }
    }
    p.restore();
}

// --- end MIDI velocity

double MultitrackView::snapTol() const {
    // Upstream's ruler::reach: the strength scales the 8 px.
    if (!Snapping::ruler() && !Snapping::objects())
        return 0.0;
    return Snapping::reach(kSnapPx) * m_view->length() / std::max(1, width());
}
// Ruler marks only with Snap to Ruler Marks on (the Snapping button).
double MultitrackView::rulerStep() const {
    return Snapping::ruler() ? TimeRuler::labelStep(m_view->length(), width()) : 0.0;
}

// --- Painting -----------------------------------------------------------------------------

void MultitrackView::drawClip(QPainter &p, const MtClip &c, const QRectF &r) {
    const QPalette &pal = palette();
    QColor base = c.color;
    if (c.muted || (c.track < m_tracks.size() && !m_tracks[c.track].heard))
        base = QColor::fromHsv(base.hsvHue(), base.hsvSaturation() / 4, base.value());
    QColor fill = base;
    fill.setAlpha(c.selected ? 120 : 80);
    p.fillRect(r, fill);
    if (c.missing) {
        p.fillRect(r, QBrush(QColor(200, 40, 40, 70), Qt::BDiagPattern));
    }

    // The audio, channel by channel, under the name strip.
    const bool strip = r.height() >= 34;
    const QRectF body = r.adjusted(0, strip ? kNameH : 0, 0, 0);
    const int chans = std::clamp(c.channels, 1, 8);
    const QRectF vis = body.intersected(QRectF(0, 0, width(), height()));
    const int cols = static_cast<int>(vis.width());
    if (c.midi) {
        // The notes, between the clip's lowest and highest.
        af2::Editor &ed = m_project->session()->editor();
        const rust::Vec<af2::NoteInfo> notes = ed.mt_midi_notes(c.id);
        int lo = 127, hi = 0;
        for (const af2::NoteInfo &n : notes)
            lo = std::min<int>(lo, n.pitch), hi = std::max<int>(hi, n.pitch);
        const int span = std::max(12, hi - lo + 1);
        const int bottom = lo + (span - (hi - lo + 1)) / 2 - (span - (hi - lo + 1));
        const double rowH = std::max(1.0, (body.height() - 4) / span);
        p.setPen(Qt::NoPen);
        p.setBrush(base.darker(c.selected ? 190 : 160));
        for (const af2::NoteInfo &n : notes) {
            const double x0 = timeToX(ed.mt_midi_secs(c.id, n.start));
            const double x1 = timeToX(ed.mt_midi_secs(c.id, n.start + n.length));
            const double y = body.bottom() - 2 - (n.pitch - bottom + 1) * rowH;
            p.drawRect(QRectF(x0, y, std::max(1.5, x1 - x0), std::max(1.0, rowH - 0.5)));
        }
        p.setBrush(Qt::NoBrush);
    } else if (cols > 0 && !c.missing) {
        const double t0 = xToTime(vis.left());
        const double perCol = m_view->length() / std::max(1, width());
        QColor wave = base.darker(c.selected ? 190 : 160);
        p.setPen(QPen(wave, 1));
        const double laneH = body.height() / chans;
        // Every channel in one call, each drawn in one batch of lines.
        const rust::Vec<float> mm = m_project->session()->editor().mt_clip_overviews(
            static_cast<uint32_t>(std::max(0, int(c.track))), c.id, static_cast<uint32_t>(chans), t0, perCol,
            static_cast<uint32_t>(cols));
        const int n = static_cast<int>(mm.size());
        QVarLengthArray<QLineF, 1024> lines;
        for (int ch = 0; ch < chans; ++ch) {
            const double mid = body.top() + laneH * (ch + 0.5);
            const double half = laneH / 2 - 1;
            const int base0 = ch * cols * 2;
            lines.clear();
            for (int k = 0; k < cols && base0 + 2 * k + 1 < n; ++k) {
                const float lo = mm[base0 + 2 * k], hi = mm[base0 + 2 * k + 1];
                if (std::isnan(lo))
                    continue;
                const double x = vis.left() + k + 0.5;
                lines.append(QLineF(x, mid - std::clamp(hi, -1.0f, 1.0f) * half, x,
                                    mid - std::clamp(lo, -1.0f, 1.0f) * half - 0.5));
            }
            if (!lines.isEmpty())
                p.drawLines(lines.constData(), static_cast<int>(lines.size()));
        }
    }

    // Fades: the curve from the silent corner.
    auto fadeCurve = [&](bool in) {
        const double len = in ? c.fadeIn : c.fadeOut;
        if (len <= 0)
            return;
        const double skew = in ? c.fadeInSkew : c.fadeOutSkew;
        QPainterPath path;
        const int n = 24;
        for (int i = 0; i <= n; ++i) {
            const double f = static_cast<double>(i) / n; // 0 silent .. 1 full
            // Bowed up for positive skew (louder sooner), as playback hears.
            const double g = skew == 0 ? f : std::pow(f, std::pow(2.0, -skew / 50.0));
            const double t = in ? c.start + f * len : c.end() - f * len;
            const QPointF pt(timeToX(t), body.bottom() - g * body.height());
            i == 0 ? path.moveTo(pt) : path.lineTo(pt);
        }
        p.setPen(QPen(pal.color(QPalette::WindowText), 1));
        p.drawPath(path);
    };
    fadeCurve(true);
    fadeCurve(false);

    // Name strip, handles.
    if (strip) {
        QColor bar = base;
        bar.setAlpha(c.selected ? 230 : 170);
        p.fillRect(QRectF(r.left(), r.top(), r.width(), kNameH), bar);
        // --- legible: the name in black or white, whichever reads on the
        // strip as it shows (the track colour over the lane).
        {
            const QColor under = pal.color(QPalette::Base);
            const double a = bar.alphaF();
            const QColor shown = QColor::fromRgbF(bar.redF() * a + under.redF() * (1 - a), bar.greenF() * a + under.greenF() * (1 - a),
                                                  bar.blueF() * a + under.blueF() * (1 - a));
            p.setPen(Chrome::inkOn(shown));
        }
        // --- end legible
        QString label = c.name;
        if (c.locked)
            label = QStringLiteral("\U0001F512 ") + label;
        if (c.gainDb != 0)
            label += QStringLiteral("  %1%2 dB").arg(c.gainDb > 0 ? "+" : "").arg(c.gainDb, 0, 'f', 1);
        if (c.missing)
            label += tr("  (file missing)");
        p.drawText(QRectF(r.left() + 4, r.top(), std::max(0.0, r.width() - 8), kNameH),
                   Qt::AlignLeft | Qt::AlignVCenter, p.fontMetrics().elidedText(label, Qt::ElideRight,
                                                                                std::max(0, int(r.width()) - 8)));
        if (m_tool == Move && r.width() > 3 * kHandle) {
            p.setPen(QPen(pal.color(QPalette::Base), 1));
            p.setBrush(pal.color(QPalette::WindowText));
            const double fi = std::clamp(timeToX(c.start + c.fadeIn), r.left(), r.right() - kHandle);
            const double fo = std::clamp(timeToX(c.end() - c.fadeOut) - kHandle, r.left(), r.right() - kHandle);
            p.drawRect(QRectF(fi, r.top() + kNameH, kHandle, kHandle));
            p.drawRect(QRectF(fo, r.top() + kNameH, kHandle, kHandle));
            p.drawEllipse(QRectF(r.center().x() - kHandle / 2, r.top() + kNameH, kHandle, kHandle));
        }
    }
    p.setBrush(Qt::NoBrush);
    p.setPen(QPen(c.selected ? pal.color(QPalette::Highlight) : base.darker(130), c.selected ? 2 : 1));
    p.drawRect(r.adjusted(0.5, 0.5, -0.5, -0.5));
}

// --- The clip layer ---------------------------------------------------------------------

void MultitrackView::ensureClipLayer() {
    const qreal dpr = devicePixelRatioF();
    const LayerKey key{size(), dpr, m_view->start(), m_view->length(), m_scroll};
    if (!m_layerDirty && key == m_layerKey && !m_clipLayer.isNull())
        return;
    m_layerDirty = false;
    m_layerKey = key;
    ++m_layerBuilds;
    const QSize px = (QSizeF(size()) * dpr).toSize().expandedTo(QSize(1, 1));
    if (m_clipLayer.size() != px)
        m_clipLayer = QPixmap(px);
    m_clipLayer.setDevicePixelRatio(dpr);
    m_clipLayer.fill(Qt::transparent);
    QPainter p(&m_clipLayer);
    p.setFont(font());
    const QPalette &pal = palette();

    // Unfolded tracks: a band per layer under the clips, a line between
    // each and its name at its left (upstream's layers::draw_bands).
    for (int i = 0; i < m_tracks.size(); ++i) {
        const int n = rowLayers(i);
        if (n <= 0)
            continue;
        const QRectF row(0, rowTop(i), width(), m_tracks[i].height);
        if (row.bottom() < 0 || row.top() > height())
            continue;
        QFont f = font();
        f.setPixelSize(10);
        p.setFont(f);
        const double bh = row.height() / n;
        for (int l = 0; l < n; ++l) {
            const QRectF r(row.left(), row.top() + (n - 1 - l) * bh, row.width(), bh);
            QColor tint = pal.color(QPalette::Text);
            if (l % 2 == 1) {
                tint.setAlpha(6);
                p.fillRect(r, tint);
            }
            if (l + 1 < n) {
                QColor line = pal.color(QPalette::Mid);
                line.setAlpha(200);
                p.setPen(line);
                p.drawLine(r.topLeft(), r.topRight());
            }
            QColor dim = pal.color(QPalette::PlaceholderText);
            dim.setAlpha(200);
            p.setPen(dim);
            p.drawText(r.adjusted(6, 0, 0, -3), Qt::AlignLeft | Qt::AlignBottom,
                       l + 1 == n ? tr("Layer %1 (top)").arg(l + 1) : tr("Layer %1").arg(l + 1));
        }
    }

    // Clips in stacking order (a later clip lies on top). A clip lying
    // over others hides them, the lane's ground drawn under it again; one
    // wholly under others shows nothing (upstream 2.5.0).
    for (int k = 0; k < m_clips.size(); ++k) {
        const MtClip &c = m_clips[k];
        if (c.covered)
            continue;
        const QRectF r = clipRect(c);
        if (r.right() < 0 || r.left() > width() || r.bottom() < 0 || r.top() > height())
            continue;
        p.save();
        p.setClipRect(r.adjusted(-1, -1, 1, 1));
        if (c.layers == 0 && !c.midi) {
            const bool covers = std::any_of(m_clips.cbegin(), m_clips.cbegin() + k, [&c](const MtClip &u) {
                return !u.midi && u.track == c.track && u.start < c.end() && c.start < u.end();
            });
            if (covers)
                p.fillRect(r, c.track % 2 ? pal.color(QPalette::AlternateBase) : pal.color(QPalette::Base));
        }
        drawClip(p, c, r);
        p.restore();
    }
}

void MultitrackView::paintEvent(QPaintEvent *e) {
    QPainter p(this);
    const QPalette &pal = palette();
    p.fillRect(e->rect(), pal.color(QPalette::Base));
    if (!m_project->hasSession()) {
        Skin::paintLaneArt(p, this, true); // the theme's art behind the lanes (src/chrome/Skin)
        return;
    }

    // Track rows.
    for (int i = 0; i < m_tracks.size(); ++i) {
        const MtTrack &t = m_tracks[i];
        const QRectF row(0, rowTop(i), width(), t.height);
        if (!row.adjusted(0, -1, 0, 1).intersects(e->rect()))
            continue;
        QColor bg = i % 2 ? pal.color(QPalette::AlternateBase) : pal.color(QPalette::Base);
        if (t.isBus())
            bg = bg.darker(108);
        if (t.selected)
            bg = bg.darker(104);
        p.fillRect(row, bg);
        p.setPen(pal.color(QPalette::Midlight));
        p.drawLine(row.bottomLeft(), row.bottomRight());
        if (t.isBus()) {
            p.setPen(pal.color(QPalette::PlaceholderText));
            p.drawText(row.adjusted(8, 0, 0, 0), Qt::AlignLeft | Qt::AlignVCenter,
                       tr("Bus: route tracks here from their headers or the Mixer"));
        }
    }

    // The theme's art behind the clips (src/chrome/Skin).
    Skin::paintLaneArt(p, this, false);

    // The clip layer, drawn again only when out of date.
    ensureClipLayer();
    const qreal dpr = m_clipLayer.devicePixelRatio();
    for (const QRect &r : e->region())
        p.drawPixmap(QRectF(r), m_clipLayer, QRectF(r.x() * dpr, r.y() * dpr, r.width() * dpr, r.height() * dpr));
    drawLiveTakes(p);

    // The master's row, then every lane shown, over the clips.
    if (hasMasterRow()) {
        const QRectF r = masterRow();
        p.fillRect(r, pal.color(QPalette::Window).darker(104));
        p.setPen(pal.color(QPalette::Midlight));
        p.drawLine(r.bottomLeft(), r.bottomRight());
    }
    for (const ShownLane &l : shownLanes()) {
        if (l.row.bottom() < 0 || l.row.top() > height())
            continue;
        if (l.owner <= -2) {
            // A clip's own lane: within the clip.
            p.save();
            p.setClipRect(l.row);
            drawLane(p, l);
            p.restore();
        } else {
            drawLane(p, l);
        }
    }

    drawVelocity(p); // --- MIDI velocity
    drawPrerender(p);
    drawGhosts(p); // --- drop-ghost

    // Time selection.
    if (m_project->hasSelection()) {
        const double a = timeToX(m_project->selectionStart()), b = timeToX(m_project->selectionEnd());
        QColor sel = pal.color(QPalette::Highlight);
        sel.setAlpha(55);
        p.fillRect(QRectF(a, 0, b - a, height()), sel);
        p.setPen(QPen(pal.color(QPalette::Highlight), 0));
        p.drawLine(QPointF(a, 0), QPointF(a, height()));
        p.drawLine(QPointF(b, 0), QPointF(b, height()));
    }

    // Markers.
    QColor mc = pal.color(QPalette::Link);
    mc.setAlpha(170);
    p.setPen(QPen(mc, 0));
    for (const Marker &m : m_project->session()->markers())
        p.drawLine(QPointF(timeToX(m.time), 0), QPointF(timeToX(m.time), height()));

    // The Move tool's box.
    if (m_gesture == Gesture::Marquee && !m_box.isNull()) {
        QColor fill = pal.color(QPalette::Accent);
        fill.setAlpha(28);
        p.fillRect(m_box, fill);
        QColor edge = pal.color(QPalette::Accent);
        edge.setAlpha(200);
        p.setPen(QPen(edge, 1));
        p.setBrush(Qt::NoBrush);
        p.drawRect(m_box);
    }

    // Snap line, razor line, cursor, playhead.
    const double snap = m_project->snapLine();
    if (!std::isnan(snap) && m_gesture == Gesture::Clip) {
        p.setPen(QPen(QColor(240, 200, 40), 1, Qt::DashLine));
        p.drawLine(QPointF(timeToX(snap), 0), QPointF(timeToX(snap), height()));
    }
    if (m_tool == Razor && m_hoverX >= 0) {
        p.setPen(QPen(pal.color(QPalette::Highlight), 1));
        p.drawLine(QPointF(m_hoverX, 0), QPointF(m_hoverX, height()));
    }
    const double cx = timeToX(m_project->cursor());
    p.setPen(QPen(pal.color(QPalette::Text), 0, Qt::DashLine));
    p.drawLine(QPointF(cx, 0), QPointF(cx, height()));
    if (m_playhead >= 0) {
        if (!Hud::laser(p, timeToX(m_playhead), 0, height())) { // the HUD's laser (src/chrome/Hud)
            p.setPen(QPen(pal.color(QPalette::Accent), 2));
            p.drawLine(QPointF(timeToX(m_playhead), 0), QPointF(timeToX(m_playhead), height()));
        }
    }
    // An empty session: what to do, as upstream's.
    if (m_clips.isEmpty() && !m_dragOn) { // --- drop-ghost: not under the ghosts
        p.setPen(pal.color(QPalette::PlaceholderText));
        p.drawText(rect(), Qt::AlignCenter,
                   tr("Drag files here from the Files panel or the file manager, or open a .sesx / .audfrm / .af2 session"));
    }
}

// While recording onto tracks: each take so far, drawn as a clip that
// grows behind the playhead on every track it goes to, over its stretch
// for a track punched in or out with R (upstream's live_takes).
void MultitrackView::drawLiveTakes(QPainter &p) {
    if (!m_project->session()->isRecording())
        return;
    af2::Editor &ed = m_project->session()->editor();
    const rust::Vec<af2::LiveTake> takes = ed.mt_live_takes();
    if (takes.empty())
        return;
    const QColor rec(230, 70, 70);
    const double perCol = m_view->length() / std::max(1, width());
    for (const af2::LiveTake &lt : takes) {
        int row = -1;
        for (int i = 0; i < m_tracks.size(); ++i)
            if (m_tracks[i].id == lt.track)
                row = i;
        if (row < 0)
            continue;
        const double x0 = timeToX(lt.start), x1 = std::max(timeToX(lt.end), x0 + 1);
        const QRectF r(x0, rowTop(row) + 2, x1 - x0, std::max(4.0, m_tracks[row].height - 4));
        if (r.right() < 0 || r.left() > width() || r.bottom() < 0 || r.top() > height())
            continue;
        p.save();
        p.setRenderHint(QPainter::Antialiasing);
        QColor bg = palette().color(QPalette::Window);
        bg.setAlpha(220);
        p.setPen(Qt::NoPen);
        p.setBrush(bg);
        p.drawRoundedRect(r, 4, 4);
        QColor tint = rec;
        tint.setAlpha(46);
        p.setBrush(tint);
        p.drawRoundedRect(r, 4, 4);
        p.setPen(QPen(rec, 1));
        p.setBrush(Qt::NoBrush);
        p.drawRoundedRect(r, 4, 4);
        p.setRenderHint(QPainter::Antialiasing, false);
        // The sound so far.
        const QRectF body = r.adjusted(0, 4, 0, -4);
        const int left = static_cast<int>(std::floor(std::max(0.0, r.left())));
        const int right = static_cast<int>(std::ceil(std::min<double>(width(), r.right())));
        if (right > left) {
            const rust::Vec<float> mm = ed.mt_live_peaks(lt.take, xToTime(left), perCol, static_cast<uint32_t>(right - left));
            const double mid = body.center().y(), half = body.height() / 2;
            const Theme::Colors &tc = Theme::instance()->colors();
            p.setPen(QPen(tc.waveCentre.isValid() ? tc.waveCentre : palette().color(QPalette::Text), 1));
            for (int k = 0; k < right - left && 2 * k + 1 < static_cast<int>(mm.size()); ++k) {
                if (std::isnan(mm[2 * k]))
                    continue;
                const double x = left + k + 0.5;
                if (x < r.left() || x > r.right())
                    continue;
                const double y0 = mid - std::min(1.0f, mm[2 * k + 1]) * half;
                const double y1 = mid - std::max(-1.0f, mm[2 * k]) * half;
                p.drawLine(QPointF(x, y0), QPointF(x, std::max(y1, y0 + 1)));
            }
        }
        QFont f = font();
        f.setPixelSize(11);
        p.setFont(f);
        p.setPen(rec);
        p.drawText(r.adjusted(6, 3, -2, 0), Qt::AlignLeft | Qt::AlignTop, tr("Recording"));
        p.restore();
    }
}

// Pre-render states on the lanes, as upstream's: a line along the lane's
// top (green when the render plays, amber with a light running along it
// while rendering, grey while waiting) and a label at its top left on a
// dark chip.
void MultitrackView::drawPrerender(QPainter &p) {
    af2::Editor &ed = m_project->session()->editor();
    const double t = QDateTime::currentMSecsSinceEpoch() / 1000.0;
    bool animating = false;
    for (int i = 0; i < m_tracks.size(); ++i) {
        const MtTrack &trk = m_tracks[i];
        if (trk.isBus())
            continue;
        const af2::TrackLive l = ed.mt_track_live(trk.id);
        if (l.status == 0)
            continue;
        const QRectF row(0, rowTop(i), width(), trk.height);
        if (row.bottom() < 0 || row.top() > height())
            continue;
        // (upstream's status_rgb and status_label)
        // (4, a failed render, in red: step2-jobs)
        const QColor col = l.status == 1   ? QColor(90, 210, 120)
                           : l.status == 2 ? QColor(240, 175, 55)
                           : l.status == 4 ? QColor(230, 80, 70)
                                           : QColor(170, 170, 170);
        const QString text = l.status == 1   ? tr("Rendered")
                             : l.status == 2 ? tr("Rendering\u2026")
                             : l.status == 4 ? tr("Pre-render failed")
                                             : tr("Pre-render waiting");
        auto alpha = [](QColor c, int a) {
            c.setAlpha(a);
            return c;
        };
        const QRectF top(row.left(), row.top(), row.width(), 2.0);
        if (l.status == 2) {
            animating = true;
            p.fillRect(top, alpha(col, 70));
            // A bright run sweeping left to right, about a second a pass.
            const double w = std::clamp(top.width() * 0.18, 40.0, 220.0);
            const double x = top.left() - w + std::fmod(t * 0.9, 1.0) * (top.width() + w);
            p.fillRect(QRectF(x, top.top(), w, top.height()).intersected(top), col);
        } else {
            p.fillRect(top, l.status == 1 ? col : alpha(col, 120));
        }
        QFont f = font();
        f.setPixelSize(10);
        const QFontMetricsF fm(f);
        const QSizeF pad(5, 2);
        const QRectF chip(row.left() + 6, row.top() + 5, fm.horizontalAdvance(text) + pad.width() * 2 + 9,
                          fm.height() + pad.height() * 2);
        if (chip.bottom() > row.bottom())
            continue;
        p.save();
        p.setRenderHint(QPainter::Antialiasing);
        p.setPen(Qt::NoPen);
        p.setBrush(QColor(0, 0, 0, 170));
        p.drawRoundedRect(chip, 3, 3);
        const QPointF dot(chip.left() + pad.width() + 3, chip.center().y());
        QColor dc = col;
        if (l.status == 2) // a pulsing dot while it works
            dc.setAlphaF(0.45 + 0.55 * std::abs(std::sin(t * 4.0)));
        p.setBrush(dc);
        p.drawEllipse(dot, 3, 3);
        p.setFont(f);
        p.setPen(col);
        p.drawText(QRectF(dot.x() + 6, chip.top(), chip.right() - dot.x() - 6, chip.height()),
                   Qt::AlignLeft | Qt::AlignVCenter, text);
        p.restore();
    }
    if (animating && !m_prerenderTick.isActive())
        m_prerenderTick.start();
    else if (!animating && m_prerenderTick.isActive())
        m_prerenderTick.stop();
}

// --- Hit testing ------------------------------------------------------------------------

MultitrackView::HitResult MultitrackView::hitTest(const QPointF &pp) const {
    if (const HitResult lh = laneHit(pp); lh.hit != Hit::None)
        return lh;
    const int row = rowAt(pp.y());
    // The topmost clip under the pointer, in stacking order (on an
    // unfolded track, the one whose band it is in); a clip wholly under
    // others offers nothing.
    int found = -1;
    for (int i = static_cast<int>(m_clips.size()) - 1; i >= 0; --i) {
        const MtClip &c = m_clips[i];
        if (c.track != row || c.covered)
            continue;
        if (clipRect(c).adjusted(-kEdgePx / 2, 0, kEdgePx / 2, 0).contains(pp)) {
            found = i;
            break;
        }
    }
    if (found < 0)
        return {};
    const MtClip &c = m_clips[found];
    const QRectF r = clipRect(c);
    HitResult h{Hit::Body, found};
    if (m_tool != Move)
        return h;
    if (r.height() >= 34 && r.width() > 3 * kHandle) {
        const double fi = std::clamp(timeToX(c.start + c.fadeIn), r.left(), r.right() - kHandle);
        const double fo = std::clamp(timeToX(c.end() - c.fadeOut) - kHandle, r.left(), r.right() - kHandle);
        const double hy = r.top() + kNameH;
        if (QRectF(fi - 2, hy - 2, kHandle + 4, kHandle + 4).contains(pp))
            return {Hit::FadeIn, found};
        if (QRectF(fo - 2, hy - 2, kHandle + 4, kHandle + 4).contains(pp))
            return {Hit::FadeOut, found};
        if (QRectF(r.center().x() - kHandle / 2 - 2, hy - 2, kHandle + 4, kHandle + 4).contains(pp))
            return {Hit::Gain, found};
    }
    if (std::abs(pp.x() - r.left()) <= kEdgePx && r.width() > 2 * kEdgePx)
        return {Hit::LeftEdge, found};
    if (std::abs(pp.x() - r.right()) <= kEdgePx && r.width() > 2 * kEdgePx)
        return {Hit::RightEdge, found};
    return h;
}

Qt::CursorShape MultitrackView::cursorFor(const HitResult &h) const {
    if (m_tool == Razor)
        return Qt::CrossCursor;
    if (m_tool == TimeSelect)
        return Qt::IBeamCursor;
    switch (h.hit) {
    case Hit::LeftEdge:
    case Hit::RightEdge:
        return Qt::SizeHorCursor;
    case Hit::FadeIn:
    case Hit::FadeOut:
    case Hit::Gain:
        return Qt::PointingHandCursor;
    case Hit::Body:
        return m_clips[h.clip].locked ? Qt::ForbiddenCursor : Qt::OpenHandCursor;
    case Hit::LanePoint:
        return Qt::SizeAllCursor;
    case Hit::LaneLine:
        return Qt::CrossCursor;
    case Hit::None:
        break;
    }
    return Qt::ArrowCursor;
}

// --- Mouse --------------------------------------------------------------------------------

void MultitrackView::mousePressEvent(QMouseEvent *e) {
    if (!m_project->hasSession() || e->button() != Qt::LeftButton)
        return;
    m_pressPos = e->position();
    m_pressMods = e->modifiers();
    const double t = std::max(0.0, xToTime(e->position().x()));
    const HitResult h = hitTest(e->position());
    const int row = rowAt(e->position().y());
    if (row >= 0 && row < m_tracks.size())
        m_project->selectTrack(static_cast<qint64>(m_tracks[row].id));

    if (m_tool == Razor) {
        if (h.hit != Hit::None)
            m_project->split(m_clips[h.clip].id, t);
        return;
    }
    // --- MIDI velocity: a dot drags its notes' velocity.
    if (m_tool == Move) {
        if (const auto [clip, k] = velHit(e->position()); clip) {
            m_velClip = clip;
            m_velNotes = m_velDots[clip][k].notes;
            m_velNow = m_velDots[clip][k].velocity;
            m_velX = m_velDots[clip][k].t;
            m_project->selectClip(static_cast<qint64>(clip));
            m_project->beginLive();
            m_gesture = Gesture::Velocity;
            return;
        }
    }
    // --- end MIDI velocity
    if (h.hit == Hit::LanePoint || h.hit == Hit::LaneLine) {
        // A click on the line adds a point there; either way it drags.
        int point = h.point;
        int lane = h.lane;
        if (h.hit == Hit::LaneLine && lane < 0 && h.owner <= -2) {
            // A keyframe line with no lane yet: the point makes it.
            const auto [l, pt] = m_project->addClipPoint(static_cast<quint64>(-2 - h.owner), h.target, t, h.value);
            lane = l;
            point = pt;
        } else if (h.hit == Hit::LaneLine) {
            point = m_project->addPoint(h.owner, h.lane, t, h.value);
        }
        if (point < 0 || lane < 0)
            return;
        m_laneOwner = h.owner;
        m_laneIndex = lane;
        m_pointIndex = point;
        m_project->beginLive();
        m_gesture = Gesture::Point;
        return;
    }
    if (m_tool == Move && h.hit != Hit::None) {
        const quint64 id = m_clips[h.clip].id;
        if (e->modifiers() & Qt::ControlModifier) {
            m_project->toggleClip(id);
            return;
        }
        m_grab = h.hit;
        m_grabClip = id;
        m_gesture = Gesture::Pending;
        return;
    }
    // Empty space (or the Time Selection tool): select time; the Move
    // tool's drag there boxes clips instead (upstream 2.4).
    m_anchor = t;
    m_gesture = Gesture::Pending;
    m_grab = Hit::None;
    m_boxT0 = t;
    m_boxY0 = e->position().y() + m_scroll;
    m_boxBase = (e->modifiers() & (Qt::ControlModifier | Qt::ShiftModifier)) ? m_project->selectedClips() : QList<quint64>();
}

void MultitrackView::mouseMoveEvent(QMouseEvent *e) {
    const QPointF pp = e->position();
    m_hoverX = pp.x();
    if (m_gesture == Gesture::None) {
        if (m_tool == Move && velHit(pp).first)
            setCursor(Qt::SizeVerCursor);
        else
            setCursor(cursorFor(hitTest(pp)));
        if (m_tool == Razor)
            update();
        return;
    }
    if (m_gesture == Gesture::Velocity) {
        for (const MtClip &c : std::as_const(m_clips)) {
            if (c.id != m_velClip)
                continue;
            const QRectF b = velBody(c);
            const double f = std::clamp((b.bottom() - pp.y()) / std::max(1.0, b.height()), 0.0, 1.0);
            const int v = static_cast<int>(std::lround(1.0 + f * 126.0)); // upstream's velocity_of
            if (v != m_velNow) {
                m_velNow = v;
                m_project->session()->editor().mt_set_note_velocity(
                    m_velClip, rust::Slice<const uint32_t>(m_velNotes.data(), m_velNotes.size()), static_cast<uint8_t>(v));
                m_project->notifyLive();
            }
            break;
        }
        return;
    }
    const double t = std::max(0.0, xToTime(pp.x()));
    if (m_gesture == Gesture::Point) {
        for (const ShownLane &s : shownLanes()) {
            if (s.owner == m_laneOwner && s.lane == m_laneIndex) {
                m_project->movePoint(m_laneOwner, m_laneIndex, m_pointIndex, t,
                                     yToValue(laneArea(s.row), s.data, pp.y()));
                break;
            }
        }
        return;
    }
    if (m_gesture == Gesture::Pending) {
        if (QLineF(pp, m_pressPos).length() < kDragThreshold)
            return;
        const double t0 = std::max(0.0, xToTime(m_pressPos.x()));
        bool ok = false;
        switch (m_grab) {
        case Hit::Body:
            // Alt as the button went down: a copy moves.
            ok = m_project->beginMove(m_grabClip, t0, (m_pressMods | e->modifiers()) & Qt::AltModifier);
            if (!ok)
                Q_EMIT m_project->message(tr("This clip's position is locked (right-click > Unlock Position)."));
            break;
        case Hit::LeftEdge:
        case Hit::RightEdge:
            ok = m_project->beginTrim(m_grabClip, m_grab == Hit::LeftEdge);
            if (!ok)
                Q_EMIT m_project->message(tr("This clip's position is locked (right-click > Unlock Position)."));
            break;
        case Hit::FadeIn:
        case Hit::FadeOut:
            ok = m_project->beginFade(m_grabClip, m_grab == Hit::FadeIn);
            break;
        case Hit::Gain:
            ok = m_project->beginGain(m_grabClip);
            break;
        case Hit::None:
        case Hit::LanePoint:
        case Hit::LaneLine:
            if (m_tool == Move && m_grab == Hit::None) {
                m_gesture = Gesture::Marquee;
                break;
            }
            m_gesture = Gesture::Select;
            m_project->setSelection(m_anchor, t);
            return;
        }
        if (m_gesture == Gesture::Marquee)
            ok = true;
        else if (ok)
            m_gesture = Gesture::Clip;
        if (!ok) {
            m_gesture = Gesture::None;
            return;
        }
    }
    if (m_gesture == Gesture::Marquee) {
        // Every clip (audio and MIDI) the box touches: its time across
        // the rows it spans (upstream's clips_in_box).
        const double ta = std::min(m_boxT0, t), tb = std::max(m_boxT0, t);
        const double ya = std::min(m_boxY0, pp.y() + m_scroll), yb = std::max(m_boxY0, pp.y() + m_scroll);
        QList<quint64> ids = m_boxBase;
        for (const MtClip &c : std::as_const(m_clips)) {
            if (c.track >= m_tracks.size())
                continue;
            const double top = rowTop(c.track) + m_scroll, bottom = top + m_tracks[c.track].height;
            if (bottom > ya && top < yb && c.start < tb && c.end() > ta && !ids.contains(c.id))
                ids << c.id;
        }
        m_project->selectClips(ids);
        m_box = QRectF(QPointF(timeToX(m_boxT0), m_boxY0 - m_scroll), pp).normalized();
        update();
        return;
    }
    if (m_gesture == Gesture::Select) {
        // Dragging past an edge scrolls that way.
        if (pp.x() < 0)
            m_view->scrollBy(-m_view->length() * 0.02);
        else if (pp.x() > width())
            m_view->scrollBy(m_view->length() * 0.02);
        m_project->setSelection(m_anchor, std::max(0.0, xToTime(std::clamp<double>(pp.x(), 0, width()))));
        return;
    }
    switch (m_grab) {
    case Hit::Body: {
        // Over an unfolded track: the band under the pointer is the
        // layer the clip goes to (upstream's layers::layer_at).
        const int row = rowAt(pp.y());
        int layer = -1;
        if (const int n = row >= 0 && row < m_tracks.size() ? rowLayers(row) : 0; n > 0) {
            const double bh = m_tracks[row].height / n;
            const int k = std::clamp(static_cast<int>(std::floor((pp.y() - rowTop(row)) / bh)), 0, n - 1);
            layer = n - 1 - k;
        }
        m_project->dragMove(t, row, snapTol(), rulerStep(), Snapping::objects(), layer);
        break;
    }
    case Hit::LeftEdge:
    case Hit::RightEdge:
        m_project->dragTrim(t, snapTol(), rulerStep(), Snapping::objects());
        break;
    case Hit::FadeIn:
    case Hit::FadeOut:
        m_project->dragFade(t, static_cast<float>(m_pressPos.y() - pp.y()));
        break;
    case Hit::Gain: {
        const bool fine = e->modifiers() & Qt::ShiftModifier;
        m_project->dragGain(static_cast<float>((pp.x() - m_pressPos.x()) + (m_pressPos.y() - pp.y())), fine);
        break;
    }
    case Hit::None:
    case Hit::LanePoint:
    case Hit::LaneLine:
        break;
    }
}

void MultitrackView::mouseReleaseEvent(QMouseEvent *e) {
    if (e->button() != Qt::LeftButton)
        return;
    const Gesture g = m_gesture;
    m_gesture = Gesture::None;
    if (g == Gesture::Marquee) {
        m_box = QRectF();
    } else if (g == Gesture::Velocity) {
        m_project->endGesture(QStringLiteral("Set Velocity"));
        m_velClip = 0;
    } else if (g == Gesture::Point) {
        m_project->endGesture(m_laneOwner <= -2 ? QStringLiteral("Move Clip Automation Point") : QStringLiteral("Move Automation Point"));
    } else if (g == Gesture::Clip) {
        m_project->endGesture();
    } else if (g == Gesture::Pending) {
        // A click: a clip is selected; empty space clears the selection.
        const double t = std::max(0.0, xToTime(e->position().x()));
        if (m_grab != Hit::None) {
            m_project->selectClip(static_cast<qint64>(m_grabClip));
        } else {
            m_project->selectClip(-1);
            m_project->clearSelection();
        }
        if (!m_project->session()->isPlaying())
            m_project->setCursor(t);
    }
    setCursor(cursorFor(hitTest(e->position())));
    update();
}

void MultitrackView::mouseDoubleClickEvent(QMouseEvent *e) {
    const HitResult h = hitTest(e->position());
    if (h.hit == Hit::LanePoint) {
        m_project->deletePoint(h.owner, h.lane, h.point);
        return;
    }
    if (h.hit == Hit::LaneLine)
        return;
    // A fade handle: the fade goes; the gain handle: back to 0 dB.
    if (h.hit == Hit::FadeIn || h.hit == Hit::FadeOut || h.hit == Hit::Gain) {
        m_project->resetHandle(m_clips[h.clip].id, h.hit == Hit::FadeIn ? 0 : h.hit == Hit::FadeOut ? 1 : 2);
        return;
    }
    if (h.hit != Hit::None) {
        // --- sessions: a session clip opens its session (upstream multitrack.rs)
        if (auto *files = SessionFiles::forWidget(this); files && files->openClipSession(m_clips[h.clip].id))
            return;
        // --- end sessions
        Q_EMIT openClip(m_clips[h.clip].id);
        return;
    }
    // Empty space on a MIDI track: a new clip there, opened.
    const int row = rowAt(e->position().y());
    if (row >= 0 && row < m_tracks.size() && m_tracks[row].isMidi()) {
        if (const quint64 c = m_project->addMidiClip(m_tracks[row].id, std::max(0.0, xToTime(e->position().x()))))
            Q_EMIT openClip(c);
    }
}

void MultitrackView::keyPressEvent(QKeyEvent *e) {
    if (e->key() == Qt::Key_Escape && (m_gesture == Gesture::Clip || m_gesture == Gesture::Velocity)) {
        m_velClip = 0;
        m_gesture = Gesture::None;
        m_project->cancelGesture();
        return;
    }
    QWidget::keyPressEvent(e);
}

void MultitrackView::leaveEvent(QEvent *e) {
    m_hoverX = -1;
    update();
    QWidget::leaveEvent(e);
}

void MultitrackView::wheelEvent(QWheelEvent *e) {
    if (!m_project->hasSession())
        return;
    const WheelInput w(e);
    if (w.ctrl) {
        m_view->zoomAt(w.zoomFactor(), xToTime(e->position().x()));
    } else if (w.alt) {
        // The track under the pointer, taller or shorter.
        const int row = rowAt(e->position().y());
        if (row >= 0 && row < m_tracks.size()) {
            if (!m_heightRest.isActive())
                m_project->beginLive();
            const double h = std::clamp(m_tracks[row].height * std::pow(1.15, w.notches), kMinTrackH, kMaxTrackH);
            m_project->setHeight(m_tracks[row].id, h);
            m_heightRest.start();
        }
    } else if (w.shift || w.sideways) {
        m_view->scrollBy(w.scrollFraction() * m_view->length());
    } else {
        setScroll(m_scroll - static_cast<int>(std::lround(w.notches * 48)));
    }
    e->accept();
}

// --- Menus ------------------------------------------------------------------------------

void MultitrackView::contextMenuEvent(QContextMenuEvent *e) {
    if (!m_project->hasSession())
        return;
    const HitResult h = hitTest(e->pos());
    const double t = std::max(0.0, xToTime(e->pos().x()));
    QMenu menu(this);
    Project *p = m_project;
    if (h.hit == Hit::LanePoint) {
        const qint64 o = h.owner;
        const int lane = h.lane, pt = h.point;
        const QStringList curves = {tr("Linear"), tr("Hold"), tr("Smooth")};
        int cur = 0;
        for (const ShownLane &s : shownLanes())
            if (s.owner == o && s.lane == lane)
                cur = s.data.curves.value(pt);
        for (int c = 0; c < curves.size(); ++c) {
            QAction *a = menu.addAction(curves[c], this, [p, o, lane, pt, c] { p->setPointCurve(o, lane, pt, c); });
            a->setCheckable(true);
            a->setChecked(c == cur);
        }
        menu.addSeparator();
        menu.addAction(tr("Delete Point"), this, [p, o, lane, pt] { p->deletePoint(o, lane, pt); });
        menu.exec(e->globalPos());
        return;
    }
    if (h.hit != Hit::None && h.clip >= 0) {
        const MtClip c = m_clips[h.clip];
        if (!c.selected)
            p->selectClip(static_cast<qint64>(c.id));
        // --- sessions: a session clip's session (upstream lane_menu.rs clip_items)
        if (auto *files = SessionFiles::forWidget(this); files && files->isSessionClip(c.id)) {
            menu.addAction(tr("Open Session"), this, [files, c] { files->openClipSession(c.id); })
                ->setToolTip(tr("The session this clip stands in for; saving it updates the clip"));
            menu.addAction(tr("Render Session Again"), this, [files, c] { files->renderAgain(c.id); })
                ->setToolTip(tr("Renders that session's mix now (as it is here when it's open, unsaved edits included)"));
            menu.addSeparator();
        }
        // --- end sessions
        // A clip whose file could not be found: replaced or left blank.
        if (c.missing && !c.midi)
            menu.addAction(tr("Replace Missing File…"), this, [this, p] {
                if (!MissingFilesDialog::offer(p, window()))
                    Q_EMIT p->message(tr("No files of the session are missing"));
            });
        menu.addAction(tr("Clip Properties…"), this, [this, p, c] {
            ClipPropertiesDialog dlg(p, c.id, this);
            dlg.exec();
        });
        menu.addSeparator();
        menu.addAction(tr("Split Here"), this, [p, c, t] { p->split(c.id, t); });
        const double cur = p->cursor();
        const bool inside = cur > c.start && cur < c.end();
        menu.addAction(tr("Trim Start to Playhead"), this, [p, c] { p->trimToCursor(c.id, true); })->setEnabled(inside);
        menu.addAction(tr("Trim End to Playhead"), this, [p, c] { p->trimToCursor(c.id, false); })->setEnabled(inside);
        menu.addAction(c.fadeIn > 0 ? tr("Remove Fade In") : tr("Fade In"), this,
                       [p, c] { p->quickFade(c.id, true, c.fadeIn <= 0); });
        menu.addAction(c.fadeOut > 0 ? tr("Remove Fade Out") : tr("Fade Out"), this,
                       [p, c] { p->quickFade(c.id, false, c.fadeOut <= 0); });
        menu.addAction(tr("Duplicate"), p, &Project::duplicate);
        menu.addSeparator();
        menu.addAction(c.muted ? tr("Unmute Clip") : tr("Mute Clip"), this,
                       [p, c] { p->setClipMuted(c.id, !c.muted); });
        menu.addAction(c.locked ? tr("Unlock Position") : tr("Lock Position"), this,
                       [p, c] { p->setClipLocked(c.id, !c.locked); });
        menu.addAction(tr("Clip Gain…"), this, [this, p, c] {
            bool ok = false;
            const double db = QInputDialog::getDouble(this, tr("Clip Gain"), tr("Gain (dB):"), c.gainDb, -96, 24, 1, &ok);
            if (ok)
                p->setClipGain(c.id, static_cast<float>(db));
        });
        menu.addAction(tr("Rename…"), this, [this, p, c] {
            bool ok = false;
            const QString n = QInputDialog::getText(this, tr("Rename Clip"), tr("Name:"), QLineEdit::Normal, c.name, &ok);
            if (ok && !n.trimmed().isEmpty())
                p->renameClip(c.id, n.trimmed());
        });
        if (!c.midi) {
            // The clip's own automation: volume, pan, its effects' values.
            QMenu *autom = menu.addMenu(tr("Clip Automation"));
            const qint64 owner = Project::clipOwner(c.id);
            auto show = [this, p, c, owner](int lane) {
                if (lane < 0)
                    return;
                p->setShownLane(owner, lane);
                p->showClipLanes(c.id, true);
                p->hideClipLines(c.id, false);
                reload();
            };
            autom->addAction(tr("Volume"), this, [p, owner, show] { show(p->addLane(owner, 0)); });
            autom->addAction(tr("Pan"), this, [p, owner, show] { show(p->addLane(owner, 1)); });
            const rust::Vec<af2::SlotInfo> slots = p->session()->editor().rack_slots(2, c.id);
            for (size_t si = 0; si < slots.size(); ++si) {
                if (!slots[si].live)
                    continue;
                const QString effect = QString::fromUtf8(slots[si].effect.data(), static_cast<qsizetype>(slots[si].effect.size()));
                QMenu *fx = autom->addMenu(QString::fromUtf8(slots[si].name.data(), static_cast<qsizetype>(slots[si].name.size())));
                const QByteArray eb = effect.toUtf8();
                int k = 0;
                for (const af2::FxControl &ctl : af2::fx_controls(rust::Str(eb.constData(), static_cast<size_t>(eb.size())))) {
                    if (!ctl.hidden)
                        fx->addAction(QString::fromUtf8(ctl.name.data(), static_cast<qsizetype>(ctl.name.size())), this,
                                      [p, owner, show, si, k] { show(p->addEffectLane(owner, static_cast<int>(si), k)); });
                    ++k;
                }
            }
            const QList<MtLane> have = p->lanes(owner);
            if (!have.isEmpty()) {
                autom->addSeparator();
                for (int i = 0; i < have.size(); ++i) {
                    QAction *a = autom->addAction(tr("Show %1").arg(have[i].label), this, [show, i] { show(i); });
                    a->setCheckable(true);
                    a->setChecked(p->clipLanesShown(c.id) && p->shownLane(owner) == i);
                }
            }
            if (p->clipLanesShown(c.id) || m_clipLines.contains(c.id))
                autom->addAction(tr("Hide Clip Automation"), this, [this, p, c] {
                    p->showClipLanes(c.id, false);
                    p->hideClipLines(c.id, true);
                    reload();
                });
            else if (Prefs::clipKeyframes() && p->clipLinesHidden(c.id))
                autom->addAction(tr("Show Volume and Pan Lines"), this, [this, p, c] {
                    p->hideClipLines(c.id, false);
                    reload();
                });
        }
        menu.addSeparator();
        menu.addAction(c.midi ? tr("Open in Piano Roll") : tr("Open in Waveform Editor"), this,
                       [this, c] { Q_EMIT openClip(c.id); });
        menu.addSeparator();
        menu.addAction(tr("Delete"), p, &Project::deleteClips);
        menu.addAction(tr("Ripple Delete"), p, &Project::rippleDeleteClips)
            ->setToolTip(tr("Delete, and move what comes after it on its track back"));
    } else {
        menu.addAction(tr("Paste"), this, [p, t] {
            p->setCursor(t);
            p->paste();
        })->setEnabled(p->hasClipboard());
        const int row = rowAt(e->pos().y());
        QMenu *ripple = menu.addMenu(tr("Ripple Delete"));
        if (row >= 0 && row < m_tracks.size()) {
            const quint64 tid = m_tracks[row].id;
            ripple->addAction(tr("Gap Here"), this, [p, tid, t] { p->rippleDeleteGap(tid, t); });
            ripple->addAction(tr("Time Selection on This Track"), this, [p, tid] {
                p->rippleDeleteTime(static_cast<qint64>(tid));
            })->setEnabled(p->hasSelection());
        }
        ripple->addAction(tr("Time Selection on Every Track"), this, [p] { p->rippleDeleteTime(-1); })
            ->setEnabled(p->hasSelection());
        if (row >= 0 && row < m_tracks.size() && m_tracks[row].isMidi()) {
            const quint64 tid = m_tracks[row].id;
            menu.addAction(tr("New MIDI Clip Here"), this, [this, p, tid, t] {
                if (const quint64 c = p->addMidiClip(tid, t))
                    Q_EMIT openClip(c);
            });
        }
        menu.addSeparator();
        // Right below the track under the pointer (past the last: at the bottom).
        const int at = row >= 0 && row < m_tracks.size() ? row + 1 : static_cast<int>(m_tracks.size());
        menu.addAction(tr("Add Track"), this, [p, at] { p->addTrackAt(Project::AudioTrack, at); });
        menu.addAction(tr("Add MIDI Track"), this, [p, at] { p->addTrackAt(Project::MidiTrack, at); });
        menu.addAction(tr("Add Bus"), this, [p, at] { p->addTrackAt(Project::BusTrack, at); });
    }
    menu.exec(e->globalPos());
}

// --- Drops -----------------------------------------------------------------------------

// --- drop-ghost
namespace {
constexpr int kPeekBuckets = 1024;
// Files read for their ghosts at most, of one drag.
constexpr int kPeekFiles = 64;
QString fileNameOf(const QString &path) { return QFileInfo(path).fileName(); }
std::vector<rust::String> rustStrings(const QStringList &l) {
    std::vector<rust::String> v;
    for (const QString &s : l)
        v.emplace_back(s.toStdString());
    return v;
}
rust::Slice<const rust::String> slice(const std::vector<rust::String> &v) { return {v.data(), v.size()}; }
QStringList qStrings(const rust::Vec<rust::String> &v) {
    QStringList l;
    for (const rust::String &s : v)
        l << QString::fromUtf8(s.data(), static_cast<qsizetype>(s.size()));
    return l;
}
} // namespace

double MultitrackView::dropTime(double x) const {
    // Where it lands as upstream's file_drop has it: snapped as a dragged
    // edge, then onto the session start when close to it.
    return m_project->session()->editor().mt_drop_time(xToTime(x), snapTol(), rulerStep(), Snapping::objects(),
                                                       width() / std::max(1e-9, m_view->length()));
}

// What is coming: the open file from the Files panel, a set-aside session,
// or files from the file manager (loose ones; folders are searched once
// they land, as upstream's). False when none of it can go on the lanes.
bool MultitrackView::startDrag(const QMimeData *mime) {
    m_dragItems.clear();
    Session *s = m_project->session();
    if (mime->hasFormat(kDocMime)) {
        DragItem it;
        it.doc = mime->data(kDocMime).toInt();
        if (it.doc < 0 || it.doc >= s->documentCount())
            return false;
        it.name = s->documentName(it.doc);
        m_dragItems << it;
    } else if (mime->hasFormat(kSessionMime)) {
        DragItem it;
        it.parked = mime->data(kSessionMime).toInt();
        it.name = m_project->sessionTitle(it.parked);
        m_dragItems << it;
    } else if (mime->hasUrls()) {
        QStringList paths;
        bool folder = false;
        for (const QUrl &u : mime->urls()) {
            if (!u.isLocalFile())
                continue;
            const QString p = u.toLocalFile();
            if (QFileInfo(p).isDir())
                folder = true;
            else if (af2::drop_takes(rust::Str(p.toStdString())))
                paths << p;
        }
        if (paths.isEmpty())
            return folder; // a folder: no ghost, searched on the drop
        const std::vector<rust::String> in = rustStrings(paths);
        const af2::DropFiles f = af2::drop_expand(slice(in), false);
        for (const QString &p : qStrings(f.sessions)) {
            DragItem it;
            it.path = p;
            it.name = fileNameOf(p);
            it.session = true;
            m_dragItems << it;
        }
        QStringList unread;
        for (const QString &p : qStrings(f.audio)) {
            DragItem it;
            it.path = p;
            it.name = fileNameOf(p);
            it.doc = s->editor().doc_index_for_path(rust::Str(p.toStdString()));
            if (it.doc < 0 && unread.size() < kPeekFiles)
                unread << p; // a great many: the rest at a nominal width
            m_dragItems << it;
        }
        const std::vector<rust::String> want = rustStrings(unread);
        af2::drag_peek_want(slice(want));
    } else {
        return false;
    }
    // Open files: their length and sound are at hand.
    for (DragItem &it : m_dragItems) {
        if (it.doc < 0)
            continue;
        it.seconds = s->documentDuration(it.doc);
        it.known = it.done = true;
        const rust::Vec<float> pk = s->editor().mt_doc_peek(static_cast<uint32_t>(it.doc), kPeekBuckets);
        it.peaks = QList<float>(pk.begin(), pk.end());
    }
    m_dragOn = true;
    m_peekVersion = ~quint64(0);
    refreshPeeks();
    return true;
}

void MultitrackView::endDrag() {
    if (!m_dragOn)
        return;
    m_dragOn = false;
    m_dragItems.clear();
    m_peekTick.stop();
    af2::drag_peek_want({}); // stop reading what is no longer coming
    update();
}

// Takes in what the reader has found since; repaints when anything did.
void MultitrackView::refreshPeeks() {
    const quint64 v = af2::drag_peek_version();
    bool waiting = false;
    if (v != m_peekVersion) {
        m_peekVersion = v;
        for (DragItem &it : m_dragItems) {
            if (it.doc >= 0 || it.path.isEmpty() || it.session || it.done)
                continue;
            const std::string p = it.path.toStdString();
            const af2::DragPeek pk = af2::drag_peek_get(rust::Str(p));
            it.known = pk.known;
            it.seconds = pk.seconds;
            it.done = pk.done;
            if (pk.has_peaks) {
                const rust::Vec<float> mm = af2::drag_peek_peaks(rust::Str(p));
                it.peaks = QList<float>(mm.begin(), mm.end());
            }
        }
        update();
    }
    for (const DragItem &it : std::as_const(m_dragItems))
        waiting |= !it.done && it.doc < 0 && !it.path.isEmpty() && !it.session;
    if (waiting && m_dragOn && !m_peekTick.isActive())
        m_peekTick.start();
    else if (!waiting)
        m_peekTick.stop();
}

QList<MultitrackView::Ghost> MultitrackView::dropGhosts() const {
    QList<Ghost> out;
    if (!m_dragOn || m_dragItems.isEmpty() || !rect().contains(m_dragPos.toPoint()))
        return out;
    const int under = rowAt(m_dragPos.y());
    const int target = under >= 0 && under < m_tracks.size() ? under : -1;
    const double t = dropTime(m_dragPos.x());
    // Files not read yet show at a nominal width (upstream's 120 px).
    const double nominal = 120.0 * m_view->length() / std::max(1, width());
    auto place = [&](int item, int track, int newTrack, double start) {
        const DragItem &it = m_dragItems[item];
        Ghost g;
        g.item = item;
        g.name = it.name;
        g.start = start;
        g.known = it.known;
        g.length = it.known ? it.seconds : nominal;
        g.track = track;
        g.newTrack = newTrack;
        g.hasPeaks = !it.peaks.isEmpty();
        const int row = track >= 0 ? track : static_cast<int>(m_tracks.size()) + newTrack;
        const double top = rowTop(row);
        const double h = track >= 0 ? m_tracks[track].height : 84.0;
        const double x0 = timeToX(start);
        const double x1 = std::max(timeToX(start + g.length), x0 + 24.0);
        g.rect = QRectF(QPointF(x0, top + 3), QPointF(x1, top + h - 3));
        out << g;
    };
    // A set-aside session: on the audio track under the pointer, else on a
    // new track (SessionFiles::insertParkedSession).
    int sessionNew = 0;
    QList<double> lengths;
    QList<int> files, sessionFiles;
    for (int i = 0; i < m_dragItems.size(); ++i) {
        const DragItem &it = m_dragItems[i];
        if (it.parked >= 0) {
            const bool here = target >= 0 && !m_tracks[target].isBus() && !m_tracks[target].isMidi();
            if (here)
                place(i, target, -1, t);
            else
                place(i, -1, sessionNew++, t);
            continue;
        }
        if (it.session) {
            sessionFiles << i;
            continue;
        }
        files << i;
        lengths << (it.known ? it.seconds : nominal);
    }
    // Session files first, one per track; the audio from the lane after
    // them (SessionFiles::takeDroppedSessions, upstream's split_drop).
    int audioTarget = target;
    if (!sessionFiles.isEmpty()) {
        const af2::DropSplit split =
            m_project->session()->editor().mt_split_drop(static_cast<quint32>(sessionFiles.size()), target);
        for (qsizetype k = 0; k < sessionFiles.size() && k < static_cast<qsizetype>(split.sessions.size()); ++k) {
            const af2::DropPlace &pl = split.sessions[static_cast<size_t>(k)];
            if (pl.track >= 0)
                place(sessionFiles[k], pl.track, -1, t);
            else
                place(sessionFiles[k], -1, sessionNew++, t);
        }
        audioTarget = split.audio_track;
    }
    if (files.isEmpty())
        return out;
    std::vector<double> lv(lengths.begin(), lengths.end());
    const rust::Vec<af2::DropPlace> places = m_project->session()->editor().mt_layout_drop(
        rust::Slice<const double>(lv.data(), lv.size()), audioTarget, t, m_dragAlt);
    for (size_t i = 0; i < places.size() && i < static_cast<size_t>(files.size()); ++i)
        place(files[static_cast<qsizetype>(i)], places[i].track, places[i].track >= 0 ? -1 : places[i].new_track + sessionNew,
              places[i].start);
    return out;
}

void MultitrackView::drawGhosts(QPainter &p) {
    const QList<Ghost> ghosts = dropGhosts();
    if (ghosts.isEmpty())
        return;
    const QPalette &pal = palette();
    const QColor accent = pal.color(QPalette::Accent);
    const QColor base = pal.color(QPalette::Base);
    // The accent at `a` over the lanes, as it shows.
    auto over = [&](int a) {
        const double f = a / 255.0;
        return QColor::fromRgbF(accent.redF() * f + base.redF() * (1 - f), accent.greenF() * f + base.greenF() * (1 - f),
                                accent.blueF() * f + base.blueF() * (1 - f));
    };
    p.save();
    // New tracks: a lane each below the last, faintly.
    int newRows = 0;
    for (const Ghost &g : ghosts)
        newRows = std::max(newRows, g.newTrack + 1);
    QFont small = font();
    small.setPixelSize(10);
    for (int k = 0; k < newRows; ++k) {
        const QRectF row(0, rowTop(static_cast<int>(m_tracks.size()) + k), width(), 84.0);
        QColor band = accent;
        band.setAlpha(16);
        p.fillRect(row, band);
        QColor edge = accent;
        edge.setAlpha(120);
        p.setPen(QPen(edge, 1, Qt::DashLine));
        p.drawLine(row.topLeft(), row.topRight());
        p.setFont(small);
        p.setPen(Chrome::readable(pal.color(QPalette::PlaceholderText), over(16), 0.4));
        p.drawText(row.adjusted(8, 0, 0, -4), Qt::AlignLeft | Qt::AlignBottom, tr("New track"));
    }
    QFont label = font();
    label.setPixelSize(12);
    p.setFont(label);
    const QColor ground = over(46);
    // The sound: the accent itself when it reads on the ghost, else ink,
    // softened so the name stays on top.
    QColor waveInk = Chrome::readable(accent.darker(pal.color(QPalette::Base).lightness() > 128 ? 130 : 100), ground, 0.35);
    waveInk.setAlpha(190);
    const QColor ink = Chrome::inkOn(ground);
    for (const Ghost &g : ghosts) {
        const QRectF r = g.rect;
        if (r.right() < 0 || r.left() > width() || r.bottom() < 0 || r.top() > height())
            continue;
        p.setRenderHint(QPainter::Antialiasing);
        QColor fill = accent;
        fill.setAlpha(46);
        p.setPen(Qt::NoPen);
        p.setBrush(fill);
        p.drawRoundedRect(r, 4, 4);
        p.setRenderHint(QPainter::Antialiasing, false);
        // Its sound over its length, under the name.
        const DragItem *it = g.item >= 0 && g.item < m_dragItems.size() ? &m_dragItems[g.item] : nullptr;
        const QRectF body = r.adjusted(2, r.height() >= 34 ? 18 : 2, -2, -3);
        if (it && !it->peaks.isEmpty() && body.height() > 4 && body.width() > 1) {
            const int n = static_cast<int>(it->peaks.size() / 2);
            const int left = static_cast<int>(std::floor(std::max(0.0, body.left())));
            const int right = static_cast<int>(std::ceil(std::min<double>(width(), body.right())));
            const double mid = body.center().y(), half = body.height() / 2;
            QVarLengthArray<QLineF, 1024> lines;
            for (int x = left; x < right; ++x) {
                const int b0 = static_cast<int>((x - r.left()) / r.width() * n);
                const int b1 = std::max(b0 + 1, static_cast<int>((x + 1 - r.left()) / r.width() * n));
                float lo = 2, hi = -2;
                for (int b = std::max(0, b0); b < std::min(n, b1); ++b) {
                    const float l = it->peaks[2 * b], h = it->peaks[2 * b + 1];
                    if (std::isnan(l))
                        continue;
                    lo = std::min(lo, l);
                    hi = std::max(hi, h);
                }
                if (lo > hi)
                    continue;
                const double y0 = mid - std::clamp(hi, -1.0f, 1.0f) * half;
                const double y1 = mid - std::clamp(lo, -1.0f, 1.0f) * half;
                lines.append(QLineF(x + 0.5, y0, x + 0.5, std::max(y1, y0 + 1)));
            }
            p.setPen(QPen(waveInk, 1));
            if (!lines.isEmpty())
                p.drawLines(lines.constData(), static_cast<int>(lines.size()));
        }
        p.setRenderHint(QPainter::Antialiasing);
        p.setPen(QPen(accent, 1.5));
        p.setBrush(Qt::NoBrush);
        p.drawRoundedRect(r.adjusted(0.75, 0.75, -0.75, -0.75), 4, 4);
        p.setRenderHint(QPainter::Antialiasing, false);
        // "name  length", as upstream's.
        QString text = g.name;
        if (g.known)
            text += QStringLiteral("  ") + formatTime(g.length);
        const QRectF lr(r.left() + 6, r.top() + 2, std::max(0.0, r.width() - 10), 16);
        p.setPen(ink);
        p.drawText(lr, Qt::AlignLeft | Qt::AlignVCenter,
                   p.fontMetrics().elidedText(text, Qt::ElideRight, std::max(0, static_cast<int>(lr.width()))));
    }
    // Several files: how they will go, by the pointer.
    int files = 0;
    for (const DragItem &it : std::as_const(m_dragItems))
        files += it.parked < 0 && !it.session;
    if (files > 1) {
        const QString hint = m_dragAlt ? tr("One after another on one track (Alt)")
                                       : tr("One per track from here; hold Alt for one after another");
        // Over the ghosts (under them when there is no room), clear of them.
        double top = height(), bottom = 0;
        for (const Ghost &g : ghosts)
            top = std::min(top, g.rect.top()), bottom = std::max(bottom, g.rect.bottom());
        const double y = top - 22 >= 0 ? top - 22 : bottom + 4;
        const QRectF box(QPointF(m_dragPos.x() + 14, y), QSizeF(p.fontMetrics().horizontalAdvance(hint) + 10, 18));
        QColor bg = pal.color(QPalette::Window);
        bg.setAlpha(225);
        p.fillRect(box, bg);
        p.setPen(Chrome::readable(accent, pal.color(QPalette::Window)));
        p.drawText(box, Qt::AlignCenter, hint);
    }
    p.restore();
}
// --- end drop-ghost

void MultitrackView::dragEnterEvent(QDragEnterEvent *e) {
    // --- drop-ghost: only what can land here is taken, and shown coming.
    if (!m_project->hasSession() || !startDrag(e->mimeData())) {
        e->ignore();
        return;
    }
    m_dragPos = e->position();
    m_dragAlt = e->modifiers() & Qt::AltModifier;
    e->acceptProposedAction();
    update();
    // --- end drop-ghost
}

void MultitrackView::dragMoveEvent(QDragMoveEvent *e) {
    // --- drop-ghost: the ghosts follow the pointer and Alt.
    m_dragPos = e->position();
    m_dragAlt = e->modifiers() & Qt::AltModifier;
    update();
    // --- end drop-ghost
    e->acceptProposedAction();
}

void MultitrackView::dragLeaveEvent(QDragLeaveEvent *e) {
    endDrag(); // --- drop-ghost
    QWidget::dragLeaveEvent(e);
}

void MultitrackView::dropEvent(QDropEvent *e) {
    // --- drop-ghost: where the ghosts showed: the track under the pointer
    // (none below the last), the snapped time, Alt.
    const int under = rowAt(e->position().y());
    const int target = under >= 0 && under < m_tracks.size() ? under : -1;
    const double t = dropTime(e->position().x());
    const bool alt = e->modifiers() & Qt::AltModifier;
    endDrag();
    // --- end drop-ghost
    // A set-aside session from the Files panel goes in as a session clip:
    // on the audio track under the pointer, else on a new track.
    if (e->mimeData()->hasFormat(kSessionMime)) {
        const quint64 track = target >= 0 ? m_tracks[target].id : 0;
        if (SessionFiles *f = SessionFiles::forWidget(this))
            f->insertParkedSession(e->mimeData()->data(kSessionMime).toInt(), track, t);
        e->acceptProposedAction();
        return;
    }
    if (e->mimeData()->hasFormat(kDocMime)) {
        const int doc = e->mimeData()->data(kDocMime).toInt();
        m_project->placeDocs({doc}, target, t, alt);
    } else {
        QStringList paths;
        for (const QUrl &u : e->mimeData()->urls())
            if (u.isLocalFile())
                paths << u.toLocalFile();
        if (!paths.isEmpty())
            Q_EMIT filesDropped(paths, target, t, alt);
    }
    e->acceptProposedAction();
}
