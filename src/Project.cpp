// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.
#include "Project.h"

#include <QColor>
#include <QDir>
#include <QFileInfo>
#include <QSettings>
#include <cmath>

namespace {
QString qs(const rust::String &s) { return QString::fromUtf8(s.data(), static_cast<qsizetype>(s.size())); }

QStringList qsl(const rust::Vec<rust::String> &v) {
    QStringList out;
    for (const rust::String &s : v)
        out << qs(s);
    return out;
}

rust::Str rs(const QByteArray &b) { return rust::Str(b.constData(), static_cast<size_t>(b.size())); }

QColor rgb(uint32_t c) { return QColor((c >> 16) & 0xff, (c >> 8) & 0xff, c & 0xff); }
} // namespace

Project::Project(Session *session, QObject *parent) : QObject(parent), m_s(session) {
    // A file edited in the Waveform editor changes the clips that play it.
    connect(session, &Session::audioChanged, this, &Project::changed);
    connect(session, &Session::documentsChanged, this, &Project::changed);
    connect(session, &Session::multitrackEdited, this, [this] {
        Q_EMIT changed();
        Q_EMIT selectionChanged();
        Q_EMIT cursorChanged(cursor());
    });
    // Opened, made or saved: the storage is its file's again.
    connect(this, &Project::loaded, this, [this] { m_wantStorage.clear(); });
}

QString Project::storage() const {
    if (!m_wantStorage.isEmpty())
        return m_wantStorage;
    const QString p = path();
    if (p.isEmpty())
        return QSettings().value("prefs/onefile", false).toBool() ? QStringLiteral("audpack") : QStringLiteral("audfrm");
    return p.endsWith(QLatin1String(".audpack"), Qt::CaseInsensitive) ? QStringLiteral("audpack") : QStringLiteral("audfrm");
}

void Project::setStorage(const QString &ext) {
    const QString was = storage();
    const QString p = path();
    const QString file = p.isEmpty() ? QString()
                         : p.endsWith(QLatin1String(".audpack"), Qt::CaseInsensitive) ? QStringLiteral("audpack")
                         : p.endsWith(QLatin1String(".audfrm"), Qt::CaseInsensitive) ? QStringLiteral("audfrm")
                                                                                       : QString();
    m_wantStorage = ext == file ? QString() : ext;
    if (!p.isEmpty() && was != ext) {
        m_s->editor().mt_mark_dirty();
        Q_EMIT historyChanged(); // the title and Save follow
    }
}

QString Project::switchedPath(const QString &path, const QString &ext) {
    const QFileInfo fi(path);
    const QString kind = fi.suffix().toLower();
    if ((kind != QLatin1String("audfrm") && kind != QLatin1String("audpack")) || kind == ext)
        return path;
    const QString stem = fi.completeBaseName().isEmpty() ? QStringLiteral("Session") : fi.completeBaseName();
    const QDir dir = fi.absoluteDir();
    for (int n = 1; n < 10000; ++n) {
        const QString c = dir.filePath(n == 1 ? QStringLiteral("%1.%2").arg(stem, ext)
                                              : QStringLiteral("%1 (%2).%3").arg(stem).arg(n).arg(ext));
        if (!QFileInfo::exists(c))
            return c;
    }
    return dir.filePath(stem + QLatin1Char('.') + ext);
}

QString Project::savePath() const {
    const QString p = path();
    return p.isEmpty() || m_wantStorage.isEmpty() ? p : switchedPath(p, m_wantStorage);
}

bool Project::hasSession() const { return m_s->editor().has_session(); }
QString Project::name() const { return qs(m_s->editor().mt_session_name()); }
QString Project::path() const { return qs(m_s->editor().mt_session_path()); }
bool Project::isDirty() const { return m_s->editor().mt_dirty(); }
quint64 Project::version() const { return m_s->editor().mt_version(); }
int Project::rate() const { return static_cast<int>(m_s->editor().mt_rate()); }
double Project::duration() const { return m_s->editor().mt_duration(); }

void Project::edited(bool did) {
    if (!did)
        return;
    Q_EMIT changed();
    Q_EMIT selectionChanged();
    Q_EMIT historyChanged();
}

// --- What to draw -------------------------------------------------------------------

QList<MtTrack> Project::tracks() const {
    QList<MtTrack> out;
    for (const af2::TrackInfo &t : m_s->editor().mt_tracks()) {
        MtTrack m;
        m.id = t.id;
        m.name = qs(t.name);
        m.kind = t.kind;
        m.color = rgb(t.color);
        m.volumeDb = t.volume_db;
        m.pan = t.pan;
        m.mute = t.mute;
        m.solo = t.solo;
        m.heard = t.heard;
        m.height = t.height;
        m.output = t.output;
        m.sends = static_cast<int>(t.sends);
        m.selected = t.selected;
        out << m;
    }
    return out;
}

QList<MtClip> Project::clips() const {
    QList<MtClip> out;
    for (const af2::ClipInfo &c : m_s->editor().mt_clips()) {
        MtClip m;
        m.id = c.id;
        m.track = static_cast<int>(c.track);
        m.name = qs(c.name);
        m.start = c.start;
        m.length = c.length;
        m.offset = c.offset;
        m.gainDb = c.gain_db;
        m.fadeIn = c.fade_in;
        m.fadeOut = c.fade_out;
        m.fadeInSkew = c.fade_in_skew;
        m.fadeOutSkew = c.fade_out_skew;
        m.muted = c.muted;
        m.locked = c.locked;
        m.selected = c.selected;
        m.missing = c.missing;
        m.color = rgb(c.color);
        m.channels = static_cast<int>(c.channels);
        m.midi = c.midi;
        m.layer = static_cast<int>(c.layer);
        m.layers = static_cast<int>(c.layers);
        m.covered = c.covered;
        out << m;
    }
    return out;
}

std::vector<float> Project::clipOverview(quint64 clip, int ch, double t0, double perCol, int columns) const {
    if (columns <= 0)
        return {};
    const rust::Vec<float> v =
        m_s->editor().mt_clip_overview(clip, static_cast<uint32_t>(std::max(0, ch)), t0, perCol,
                                       static_cast<uint32_t>(columns));
    return {v.begin(), v.end()};
}

QList<MtSend> Project::sends(quint64 track) const {
    QList<MtSend> out;
    for (const af2::SendInfo &s : m_s->editor().mt_sends(track))
        out << MtSend{s.bus, s.level_db, s.pan, s.pre_fader, s.enabled};
    return out;
}

double Project::trackTop(int i) const {
    double y = 0;
    const QList<MtTrack> ts = tracks();
    for (int k = 0; k < i && k < ts.size(); ++k)
        y += ts[k].height;
    return y;
}

// --- Time and selection ----------------------------------------------------------------

double Project::cursor() const { return m_s->editor().mt_cursor(); }
bool Project::hasSelection() const { return m_s->editor().mt_has_selection(); }
double Project::selectionStart() const { return m_s->editor().mt_selection_start(); }
double Project::selectionEnd() const { return m_s->editor().mt_selection_end(); }

QList<quint64> Project::selectedClips() const {
    QList<quint64> out;
    for (uint64_t id : m_s->editor().mt_selected_clips())
        out << id;
    return out;
}

qint64 Project::clipAt(int row, double t) const {
    return row < 0 ? -1 : m_s->editor().mt_clip_at(static_cast<uint32_t>(row), t);
}

double Project::snapLine() const { return m_s->editor().mt_snap_line(); }

void Project::setCursor(double t) {
    m_s->editor().mt_set_cursor(t);
    Q_EMIT cursorChanged(cursor());
    // Moving the cursor while playing restarts from there.
    if (m_s->isMultitrack() && m_s->isPlaying() && !m_s->isRecording()) // --- bugs-transport: not while recording
        m_s->play();
}

void Project::setSelection(double a, double b) {
    m_s->editor().mt_set_selection(a, b);
    Q_EMIT selectionChanged();
}

void Project::clearSelection() {
    m_s->editor().mt_clear_selection();
    Q_EMIT selectionChanged();
}

void Project::selectClip(qint64 clip) {
    m_s->editor().mt_select_clip(clip);
    Q_EMIT selectionChanged();
    Q_EMIT changed();
}

void Project::toggleClip(quint64 clip) {
    m_s->editor().mt_toggle_clip(clip);
    Q_EMIT selectionChanged();
    Q_EMIT changed();
}

void Project::selectTrack(qint64 track) {
    m_s->editor().mt_select_track(track);
    Q_EMIT changed();
}

// --- History ---------------------------------------------------------------------------

QString Project::undoLabel() const { return qs(m_s->editor().mt_undo_label()); }
QString Project::redoLabel() const { return qs(m_s->editor().mt_redo_label()); }
QStringList Project::undoLabels() const { return qsl(m_s->editor().mt_history_labels()); }
QStringList Project::redoLabels() const { return qsl(m_s->editor().mt_redo_labels()); }
bool Project::hasClipboard() const { return m_s->editor().mt_has_clipboard(); }

void Project::undo() { edited(m_s->editor().mt_undo()); }
void Project::redo() { edited(m_s->editor().mt_redo()); }

void Project::stepHistory(int steps) {
    bool did = false;
    for (; steps < 0 && m_s->editor().mt_undo(); ++steps)
        did = true;
    for (; steps > 0 && m_s->editor().mt_redo(); --steps)
        did = true;
    edited(did);
}

// --- Sessions ----------------------------------------------------------------------------

void Project::newSession() {
    m_s->editor().mt_new_session(0);
    Q_EMIT loaded();
    edited(true);
}

bool Project::open(const QString &path, QString *error) {
    try {
        const af2::SessionSummary sum = m_s->editor().mt_open_session(rs(path.toUtf8()));
        if (sum.missing_media > 0)
            Q_EMIT message(tr("%n file(s) of the session could not be opened.", nullptr,
                              static_cast<int>(sum.missing_media)));
        else if (!sum.notice.empty())
            Q_EMIT message(qs(sum.notice).section('\n', 0, 0));
    } catch (const rust::Error &e) {
        if (error)
            *error = QString::fromUtf8(e.what());
        return false;
    }
    m_s->multitrackOpened(); // the mode, and the files opened with it
    Q_EMIT loaded();
    edited(true);
    return true;
}

bool Project::save(const QString &path, QString *error) {
    try {
        m_s->editor().mt_save_session(rs(path.toUtf8()));
    } catch (const rust::Error &e) {
        if (error)
            *error = QString::fromUtf8(e.what());
        return false;
    }
    Q_EMIT message(tr("Saved %1").arg(QFileInfo(path).fileName()));
    Q_EMIT loaded();
    Q_EMIT historyChanged();
    return true;
}

bool Project::mixdown(const QString &path, int bits, bool selectionOnly, QString *error) {
    try {
        const af2::SaveReport r =
            m_s->editor().mt_mixdown(rs(path.toUtf8()), static_cast<uint32_t>(bits), selectionOnly);
        QString text = tr("Mixed down to %1").arg(QFileInfo(path).fileName());
        if (r.clipped > 0)
            text += tr(" (%n sample(s) clipped)", nullptr, static_cast<int>(r.clipped));
        Q_EMIT message(text);
    } catch (const rust::Error &e) {
        if (error)
            *error = QString::fromUtf8(e.what());
        return false;
    }
    return true;
}

// --- Gestures ------------------------------------------------------------------------------

bool Project::beginMove(quint64 clip, double t, bool copy) {
    const bool ok = m_s->editor().mt_begin_move(clip, t, copy);
    Q_EMIT selectionChanged();
    Q_EMIT changed();
    return ok;
}

void Project::dragMove(double t, int row, double tol, double step, bool objects, int layer) {
    m_s->editor().mt_drag_move_snap(t, row, layer, tol, step, objects);
    Q_EMIT changed();
}

bool Project::beginTrim(quint64 clip, bool left) {
    const bool ok = m_s->editor().mt_begin_trim(clip, left);
    Q_EMIT changed();
    return ok;
}

void Project::dragTrim(double t, double tol, double step, bool objects) {
    m_s->editor().mt_drag_trim_snap(t, tol, step, objects);
    Q_EMIT changed();
}

bool Project::beginFade(quint64 clip, bool fadeIn) {
    const bool ok = m_s->editor().mt_begin_fade(clip, fadeIn);
    Q_EMIT changed();
    return ok;
}

void Project::dragFade(double t, float dy) {
    m_s->editor().mt_drag_fade(t, dy);
    Q_EMIT changed();
}

bool Project::beginGain(quint64 clip) {
    const bool ok = m_s->editor().mt_begin_gain(clip);
    Q_EMIT changed();
    return ok;
}

void Project::dragGain(float px, bool fine) {
    m_s->editor().mt_drag_gain(px, fine);
    Q_EMIT changed();
}

void Project::beginLive() { m_s->editor().mt_begin_live(); }

void Project::endGesture(const QString &label) {
    const QByteArray b = label.toUtf8();
    const bool did = m_s->editor().mt_end_drag(rs(b));
    Q_EMIT changed();
    if (did)
        Q_EMIT historyChanged();
}

void Project::cancelGesture() {
    m_s->editor().mt_cancel_drag();
    Q_EMIT changed();
}

// --- Clip commands -----------------------------------------------------------------------------

bool Project::addFileClip(int docIndex, int row, double start) {
    if (docIndex < 0 || row < 0)
        return false;
    const bool ok = m_s->editor().mt_add_doc_clip(static_cast<uint32_t>(docIndex), static_cast<uint32_t>(row), start);
    edited(ok);
    return ok;
}

// --- drop-ghost
bool Project::placeDocs(const QList<int> &docs, int row, double start, bool alt) {
    std::vector<uint32_t> v;
    for (int d : docs)
        if (d >= 0)
            v.push_back(static_cast<uint32_t>(d));
    if (v.empty())
        return false;
    const bool ok = m_s->editor().mt_place_docs(rust::Slice<const uint32_t>(v.data(), v.size()), row, start, alt);
    edited(ok);
    return ok;
}
// --- end drop-ghost

void Project::selectClips(const QList<quint64> &ids) {
    std::vector<uint64_t> v(ids.begin(), ids.end());
    m_s->editor().mt_select_clips(rust::Slice<const uint64_t>(v.data(), v.size()));
    Q_EMIT selectionChanged();
    Q_EMIT changed();
}

void Project::resetHandle(quint64 clip, int which) { edited(m_s->editor().mt_reset_handle(clip, static_cast<uint8_t>(which))); }

int Project::layerCount(quint64 track) const { return static_cast<int>(m_s->editor().mt_layer_count(track)); }

bool Project::unfolded(quint64 track) const { return m_s->editor().mt_unfolded(track); }

void Project::toggleLayers(quint64 track) {
    if (m_s->editor().mt_toggle_layers(track))
        Q_EMIT changed();
}

void Project::split(quint64 clip, double t) { edited(m_s->editor().mt_split(clip, t)); }
void Project::splitAtCursor() { edited(m_s->editor().mt_split_at_cursor()); }

void Project::deleteClips() {
    if (!m_s->editor().mt_delete_clips())
        Q_EMIT message(tr("Select a clip to delete."));
    else
        edited(true);
}

void Project::copy() {
    if (m_s->editor().mt_copy())
        Q_EMIT historyChanged(); // Paste becomes available
    else
        Q_EMIT message(tr("Select a clip to copy."));
}

void Project::cut() {
    if (m_s->editor().mt_cut())
        edited(true);
    else
        Q_EMIT message(tr("Select a clip to cut."));
}

void Project::paste() {
    if (m_s->editor().mt_paste())
        edited(true);
    else
        Q_EMIT message(tr("Copy some clips first."));
}

void Project::duplicate() { edited(m_s->editor().mt_duplicate()); }
void Project::setClipMuted(quint64 clip, bool on) { edited(m_s->editor().mt_set_clip_muted(clip, on)); }
void Project::setClipLocked(quint64 clip, bool on) { edited(m_s->editor().mt_set_clip_locked(clip, on)); }
void Project::setClipGain(quint64 clip, float db) { edited(m_s->editor().mt_set_clip_gain(clip, db)); }

void Project::renameClip(quint64 clip, const QString &name) {
    const QByteArray b = name.toUtf8();
    edited(m_s->editor().mt_rename_clip(clip, rs(b)));
}

int Project::clipDocument(quint64 clip) const { return m_s->editor().mt_clip_doc(clip); }

// --- Tracks ----------------------------------------------------------------------------------

quint64 Project::addTrack(bool bus) {
    const quint64 id = m_s->editor().mt_add_track(bus);
    edited(true);
    return id;
}

quint64 Project::addTrackAt(NewTrack kind, int row) {
    const quint64 id = m_s->editor().mt_add_track_at(static_cast<uint8_t>(kind), row);
    edited(true);
    return id;
}

quint64 Project::addMidiTrack() {
    const quint64 id = m_s->editor().mt_add_midi_track();
    edited(true);
    return id;
}

quint64 Project::addMidiClip(quint64 track, double t, int bars) {
    const qint64 id = m_s->editor().mt_add_midi_clip(track, t, static_cast<uint32_t>(std::max(1, bars)));
    edited(id >= 0);
    return id < 0 ? 0 : static_cast<quint64>(id);
}

void Project::deleteTrack(quint64 track) { edited(m_s->editor().mt_delete_track(track)); }

void Project::moveTrack(quint64 track, int to) {
    edited(to >= 0 && m_s->editor().mt_move_track(track, static_cast<uint32_t>(to)));
}

void Project::duplicateTrack(quint64 track) { edited(m_s->editor().mt_duplicate_track(track)); }

void Project::renameTrack(quint64 track, const QString &name) {
    const QByteArray b = name.toUtf8();
    edited(m_s->editor().mt_rename_track(track, rs(b)));
}

void Project::setTrackColor(quint64 track, const QColor &c) {
    edited(m_s->editor().mt_set_track_color(track, (uint32_t(c.red()) << 16) | (uint32_t(c.green()) << 8) |
                                                       uint32_t(c.blue())));
}

void Project::setMute(quint64 track, bool on) { edited(m_s->editor().mt_set_mute(track, on)); }

void Project::setSolo(quint64 track, bool on, bool exclusive) {
    edited(m_s->editor().mt_set_solo(track, on, exclusive));
}

void Project::setVolume(quint64 track, float db) {
    m_s->editor().mt_set_volume(track, db);
    Q_EMIT changed();
}

void Project::setPan(quint64 track, float pan) {
    m_s->editor().mt_set_pan(track, pan);
    Q_EMIT changed();
}

void Project::setHeight(quint64 track, double h) {
    m_s->editor().mt_set_height(track, static_cast<float>(h));
    Q_EMIT changed();
}

float Project::masterDb() const { return m_s->editor().mt_master_db(); }

void Project::setMasterDb(float db) {
    m_s->editor().mt_set_master_db(db);
    Q_EMIT changed();
}

bool Project::setOutput(quint64 track, qint64 to) {
    const bool ok = m_s->editor().mt_set_output(track, to);
    if (!ok)
        Q_EMIT message(tr("That would feed the bus back into itself."));
    edited(ok);
    return ok;
}

void Project::addSend(quint64 track, quint64 bus) {
    const bool ok = m_s->editor().mt_add_send(track, bus);
    if (!ok)
        Q_EMIT message(tr("A send there would feed the bus back into itself (or there is one already)."));
    edited(ok);
}

void Project::removeSend(quint64 track, int index) {
    edited(index >= 0 && m_s->editor().mt_remove_send(track, static_cast<uint32_t>(index)));
}

void Project::setSend(quint64 track, int index, const MtSend &s) {
    if (index < 0)
        return;
    m_s->editor().mt_set_send(track, static_cast<uint32_t>(index),
                              af2::SendInfo{s.bus, s.levelDb, s.pan, s.preFader, s.enabled});
    Q_EMIT changed();
}

// --- Automation, options, properties ------------------------------------------------

static MtLane toLane(const af2::LaneInfo &l);

QList<MtLane> Project::lanes(qint64 owner) const {
    QList<MtLane> out;
    for (const af2::LaneInfo &l : m_s->editor().mt_lanes(owner))
        out << toLane(l);
    return out;
}

QList<Project::ClipLine> Project::clipLines(quint64 clip) const {
    QList<ClipLine> out;
    for (const af2::ClipLine &l : m_s->editor().mt_clip_lines(clip))
        out << ClipLine{l.lane, toLane(l.info)};
    return out;
}

QPair<int, int> Project::addClipPoint(quint64 clip, int target, double t, double v) {
    const rust::Vec<int32_t> r = m_s->editor().mt_add_clip_point(clip, static_cast<uint8_t>(target), t, v);
    edited(r.size() == 2);
    if (r.size() != 2)
        return {-1, -1};
    return {r[0], r[1]};
}

static MtLane toLane(const af2::LaneInfo &l) {
    MtLane m;
    {
        m.target = l.target;
        m.label = qs(l.label);
        m.enabled = l.enabled;
        m.min = l.min;
        m.max = l.max;
        m.value = l.value;
        for (size_t i = 0; i + 2 < l.points.size(); i += 3) {
            m.points << QPointF(l.points[i], l.points[i + 1]);
            m.curves << static_cast<int>(l.points[i + 2]);
        }
        for (size_t i = 0; i + 1 < l.draft.size(); i += 2)
            m.draft << QPointF(l.draft[i], l.draft[i + 1]);
    }
    return m;
}

af2::TrackOptions Project::trackOptions(quint64 track) const { return m_s->editor().mt_track_options(track); }
af2::MasterOpts Project::masterOptions() const { return m_s->editor().mt_master_opts(); }
af2::ClipProps Project::clipProps(quint64 clip) const { return m_s->editor().mt_clip_props(clip); }

int Project::sessionCount() const { return static_cast<int>(m_s->editor().mt_session_count()); }
QString Project::sessionTitle(int i) const { return qs(m_s->editor().mt_session_title(static_cast<uint32_t>(i))); }
bool Project::isSessionDirty(int i) const { return m_s->editor().mt_session_dirty_at(static_cast<uint32_t>(i)); }

void Project::nudge(double seconds) { edited(m_s->editor().mt_nudge(seconds)); }
void Project::rippleDeleteClips() { edited(m_s->editor().mt_ripple_delete_clips()); }

void Project::rippleDeleteTime(qint64 track) {
    const bool ok = m_s->editor().mt_ripple_delete_time(track);
    if (!ok)
        Q_EMIT message(tr("Select the time to take out first."));
    edited(ok);
    if (ok)
        Q_EMIT cursorChanged(cursor());
}

void Project::rippleDeleteGap(quint64 track, double t) { edited(m_s->editor().mt_ripple_delete_gap(track, t)); }
void Project::trimToCursor(quint64 clip, bool start) { edited(m_s->editor().mt_trim_to_cursor(clip, start)); }
void Project::quickFade(quint64 clip, bool fadeIn, bool on) { edited(m_s->editor().mt_quick_fade(clip, fadeIn, on)); }

int Project::setStereo(quint64 track, bool swap) {
    const int n = static_cast<int>(m_s->editor().mt_set_stereo(track, swap));
    edited(n > 0);
    return n;
}

void Project::deleteEmptyTracks() { edited(m_s->editor().mt_delete_empty_tracks()); }

void Project::setTrackFlag(quint64 track, int which, bool on) {
    edited(m_s->editor().mt_set_track_flag(track, static_cast<uint8_t>(which), on));
}

void Project::setMasterPan(float pan) {
    m_s->editor().mt_set_master_pan(pan);
    Q_EMIT changed();
}

void Project::setMasterFlag(bool invert, bool on) { edited(m_s->editor().mt_set_master_flag(invert, on)); }

void Project::setClipProps(quint64 clip, const af2::ClipProps &props) {
    af2::ClipProps copy = props;
    edited(m_s->editor().mt_set_clip_props(clip, std::move(copy)));
}

int Project::addLane(qint64 owner, int target) {
    const int i = m_s->editor().mt_add_lane(owner, static_cast<uint8_t>(target));
    edited(i >= 0);
    return i;
}

void Project::removeLane(qint64 owner, int lane) {
    edited(lane >= 0 && m_s->editor().mt_remove_lane(owner, static_cast<uint32_t>(lane)));
}

void Project::setLaneEnabled(qint64 owner, int lane, bool on) {
    edited(lane >= 0 && m_s->editor().mt_set_lane_enabled(owner, static_cast<uint32_t>(lane), on));
}

int Project::addPoint(qint64 owner, int lane, double t, double v) {
    const int i = lane < 0 ? -1 : m_s->editor().mt_add_point(owner, static_cast<uint32_t>(lane), t, v);
    edited(i >= 0);
    return i;
}

void Project::movePoint(qint64 owner, int lane, int index, double t, double v) {
    if (lane < 0 || index < 0)
        return;
    m_s->editor().mt_move_point(owner, static_cast<uint32_t>(lane), static_cast<uint32_t>(index), t, v);
    Q_EMIT changed();
}

void Project::deletePoint(qint64 owner, int lane, int index) {
    edited(lane >= 0 && index >= 0 &&
           m_s->editor().mt_delete_point(owner, static_cast<uint32_t>(lane), static_cast<uint32_t>(index)));
}

void Project::setPointCurve(qint64 owner, int lane, int index, int curve) {
    edited(lane >= 0 && index >= 0 &&
           m_s->editor().mt_set_point_curve(owner, static_cast<uint32_t>(lane), static_cast<uint32_t>(index),
                                            static_cast<uint8_t>(curve)));
}

void Project::clearLane(qint64 owner, int lane) {
    edited(lane >= 0 && m_s->editor().mt_clear_lane(owner, static_cast<uint32_t>(lane)));
}

void Project::setAutomationMode(quint64 track, int mode) {
    edited(m_s->editor().mt_set_automation_mode(track, static_cast<uint8_t>(mode)));
}

void Project::showLanes(quint64 track, bool on) { edited(m_s->editor().mt_show_lanes(track, on)); }

bool Project::exportStems(const QString &dir, const QString &ext, int bits, QStringList *files, QString *error) {
    try {
        const QByteArray d = dir.toUtf8(), e = ext.toUtf8();
        const rust::Vec<rust::String> out = m_s->editor().mt_export_stems(rs(d), rs(e), static_cast<uint32_t>(bits));
        if (files)
            *files = qsl(out);
        Q_EMIT message(tr("Exported %n stem(s)", nullptr, static_cast<int>(out.size())));
    } catch (const rust::Error &e) {
        if (error)
            *error = QString::fromUtf8(e.what());
        return false;
    }
    return true;
}

bool Project::bounceTrack(quint64 track, const QString &path, QString *error) {
    try {
        const QByteArray b = path.toUtf8();
        m_s->editor().mt_bounce_track(track, rs(b));
    } catch (const rust::Error &e) {
        if (error)
            *error = QString::fromUtf8(e.what());
        return false;
    }
    m_s->refreshAll(); // a file was opened for it
    Q_EMIT message(tr("Bounced to a new track"));
    edited(true);
    return true;
}

bool Project::mixdownToFile(bool selection, QString *error) {
    try {
        m_s->editor().mt_mixdown_to_doc(selection);
    } catch (const rust::Error &e) {
        if (error)
            *error = QString::fromUtf8(e.what());
        return false;
    }
    // The new file opens in the Waveform editor.
    m_s->setMultitrack(false);
    m_s->refreshAll();
    return true;
}

void Project::switchSession(int i) {
    if (i <= 0 || !m_s->editor().mt_switch_session(static_cast<uint32_t>(i)))
        return;
    Q_EMIT loaded();
    edited(true);
    Q_EMIT m_s->historyChanged();
    Q_EMIT m_s->markersChanged();
}

void Project::closeSession(int i) {
    if (i < 0 || !m_s->editor().mt_close_session(static_cast<uint32_t>(i)))
        return;
    Q_EMIT loaded();
    edited(true);
    Q_EMIT m_s->historyChanged();
    Q_EMIT m_s->markersChanged();
}

int Project::addEffectLane(qint64 owner, int slot, int param) {
    const int i = (slot < 0 || param < 0)
                      ? -1
                      : m_s->editor().mt_add_effect_lane(owner, static_cast<uint32_t>(slot), static_cast<uint32_t>(param));
    edited(i >= 0);
    return i;
}
