// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.
#include "Session.h"

#include "Prefs.h"

#include <QFileInfo>
#include <QStandardPaths>
#include <QtGlobal>
#include <algorithm>

namespace {
constexpr int kTickMs = 16; // ~60 Hz: playhead, meters, device health
constexpr int kRetryTicks = 3000 / kTickMs;

QString toQString(const rust::String &s) {
    return QString::fromUtf8(s.data(), static_cast<qsizetype>(s.size()));
}

rust::String toRust(const QString &s) {
    const QByteArray utf8 = s.toUtf8();
    return rust::String(utf8.constData(), static_cast<size_t>(utf8.size()));
}

QStringList toQStringList(const rust::Vec<rust::String> &v) {
    QStringList out;
    out.reserve(static_cast<qsizetype>(v.size()));
    for (const rust::String &s : v)
        out << toQString(s);
    return out;
}
} // namespace

Session::Session(QObject *parent)
    : QObject(parent), m_editor(af2::new_editor()) {
    connect(&m_timer, &QTimer::timeout, this, &Session::tick);
    m_timer.setTimerType(Qt::PreciseTimer);
    m_timer.start(kTickMs);
    if (!m_editor->has_engine())
        m_retryTicks = kRetryTicks;
    const QByteArray dir =
        (QStandardPaths::writableLocation(QStandardPaths::AppDataLocation) + "/recordings").toUtf8();
    m_editor->rec_set_dir(rust::Str(dir.constData(), static_cast<size_t>(dir.size())));
    const QByteArray cache =
        (QStandardPaths::writableLocation(QStandardPaths::CacheLocation) + "/prerender").toUtf8();
    m_editor->mt_set_prerender_dir(rust::Str(cache.constData(), static_cast<size_t>(cache.size())));
}

// --- Open documents ------------------------------------------------------------

void Session::emitAll() {
    if (!isPlaying()) // --- wave: a save landing leaves playback going
        playingStopped();
    Q_EMIT currentChanged();
    Q_EMIT documentsChanged();
    Q_EMIT audioChanged();
    Q_EMIT cursorChanged(cursor());
    Q_EMIT selectionChanged();
    Q_EMIT historyChanged();
    Q_EMIT markersChanged();
    Q_EMIT channelsChanged();
    Q_EMIT specSelectionChanged();
}

bool Session::load(const QString &path, QString *error) {
    bool already = false;
    try {
        const QByteArray utf8 = path.toUtf8();
        af2::FileSummary s = m_editor->load(rust::Str(utf8.constData(), utf8.size()));
        m_notice = toQString(s.notice);
        already = s.already_open;
    } catch (const rust::Error &e) {
        if (error)
            *error = QString::fromUtf8(e.what());
        return false;
    }
    emitAll();
    if (!already)
        Q_EMIT loaded();
    if (!m_notice.isEmpty())
        Q_EMIT message(m_notice);
    return true;
}

// --- step2-open: opening in the background
quint64 Session::loadAsync(const QString &path) {
    const QByteArray utf8 = path.toUtf8();
    const quint64 id = m_editor->load_async(rust::Str(utf8.constData(), static_cast<size_t>(utf8.size())));
    if (id == 0) {
        // Open already: it came to the front, as load() does.
        m_notice.clear();
        emitAll();
    } else {
        Q_EMIT loadingChanged();
    }
    return id;
}

QStringList Session::loading() const { return toQStringList(m_editor->loading_names()); }
// --- end step2-open

void Session::newDocument(int rate, int channels) {
    m_editor->new_document(static_cast<uint32_t>(rate), static_cast<uint32_t>(channels));
    m_notice.clear();
    emitAll();
    Q_EMIT loaded();
}

int Session::documentCount() const { return static_cast<int>(m_editor->doc_count()); }
int Session::currentIndex() const { return m_editor->current_doc(); }

void Session::setCurrentIndex(int index) {
    if (index == currentIndex() || index < 0)
        return;
    if (m_editor->set_current_doc(static_cast<uint32_t>(index)))
        emitAll();
}

void Session::closeDocument(int index) {
    if (index < 0)
        return;
    const bool front = index == currentIndex();
    if (!m_editor->close_doc(static_cast<uint32_t>(index)))
        return;
    if (front)
        emitAll();
    else
        Q_EMIT documentsChanged();
}

QString Session::documentName(int index) const {
    return index < 0 ? QString() : toQString(m_editor->doc_name(static_cast<uint32_t>(index)));
}

double Session::documentDuration(int index) const {
    return index < 0 ? 0.0 : m_editor->doc_duration(static_cast<uint32_t>(index));
}

QString Session::documentPath(int index) const {
    return index < 0 ? QString() : toQString(m_editor->doc_path(static_cast<uint32_t>(index)));
}

bool Session::isDocumentDirty(int index) const {
    return index >= 0 && m_editor->doc_dirty(static_cast<uint32_t>(index));
}

qint64 Session::documentId(int index) const {
    return index < 0 ? -1 : m_editor->doc_id(static_cast<uint32_t>(index));
}

// --- The document in front -------------------------------------------------------

bool Session::saveAs(const QString &path, int bits, QString *error) {
    try {
        const QByteArray utf8 = path.toUtf8();
        af2::SaveReport r = m_editor->save_as(rust::Str(utf8.constData(), utf8.size()),
                                              static_cast<uint32_t>(bits));
        QString text = tr("Saved %1").arg(QFileInfo(path).fileName());
        if (r.clipped > 0)
            text += tr(" (%n sample(s) clipped)", nullptr, static_cast<int>(r.clipped));
        Q_EMIT message(text);
    } catch (const rust::Error &e) {
        if (error)
            *error = QString::fromUtf8(e.what());
        return false;
    }
    Q_EMIT loaded(); // the path and name changed
    Q_EMIT documentsChanged();
    Q_EMIT historyChanged();
    return true;
}

bool Session::isLoaded() const { return m_editor->is_loaded(); }
QString Session::name() const { return toQString(m_editor->name()); }
QString Session::path() const { return toQString(m_editor->path()); }
bool Session::isDirty() const { return m_editor->is_dirty(); }
quint64 Session::version() const { return m_editor->version(); }
double Session::duration() const { return m_editor->duration(); }
int Session::channels() const { return static_cast<int>(m_editor->channels()); }
quint64 Session::frames() const { return m_editor->frames(); }
int Session::rate() const { return static_cast<int>(m_editor->rate()); }

std::vector<float> Session::overview(int channel, double startFrame, double perColumn, int columns) const {
    if (channel < 0 || columns <= 0)
        return {};
    rust::Vec<float> v = m_editor->overview(static_cast<uint32_t>(channel), startFrame, perColumn,
                                            static_cast<uint32_t>(columns));
    return {v.begin(), v.end()};
}

std::vector<float> Session::samples(int channel, quint64 start, int count) const {
    if (channel < 0 || count <= 0)
        return {};
    rust::Vec<float> v = m_editor->samples(static_cast<uint32_t>(channel), start, static_cast<uint32_t>(count));
    return {v.begin(), v.end()};
}

// --- Cursor and selection ----------------------------------------------------

double Session::cursor() const { return m_editor->cursor(); }
bool Session::hasSelection() const { return m_editor->has_selection(); }
double Session::selectionStart() const { return m_editor->selection_start(); }
double Session::selectionEnd() const { return m_editor->selection_end(); }

void Session::setCursor(double seconds) {
    const double before = cursor();
    m_editor->set_cursor(seconds);
    if (cursor() == before)
        return;
    Q_EMIT cursorChanged(cursor());
    // Moving the cursor while playing restarts from there, as upstream does
    // (--- wave: not while a preview plays: it isn't the file playing).
    if (isPlaying() && !m_editor->is_previewing() && !isRecording()) // --- bugs-transport: not while recording
        play();
}

void Session::setSelection(double a, double b) {
    m_editor->set_selection(a, b);
    Q_EMIT selectionChanged();
}

void Session::clearSelection() {
    if (!hasSelection())
        return;
    m_editor->clear_selection();
    Q_EMIT selectionChanged();
}

void Session::selectAll() {
    m_editor->select_all();
    Q_EMIT selectionChanged();
}

// --- Edits ---------------------------------------------------------------------

void Session::afterEdit(bool changed, const QString &nothingDone) {
    if (!changed) {
        if (!nothingDone.isEmpty())
            Q_EMIT message(nothingDone);
        return;
    }
    // Playing carries on through an edit, as upstream's (the engine takes
    // the new audio where it is); a recording or a preview stopped.
    if (!m_editor->is_playing())
        playingStopped();
    Q_EMIT audioChanged();
    Q_EMIT cursorChanged(cursor());
    Q_EMIT selectionChanged();
    Q_EMIT historyChanged();
    Q_EMIT markersChanged(); // they move with the audio, and undo with it
    Q_EMIT channelsChanged(); // an undo past a channel change resets them
    Q_EMIT documentsChanged(); // the dirty flag
}

void Session::copy() {
    if (m_editor->copy())
        Q_EMIT historyChanged(); // Paste becomes available
    else
        Q_EMIT message(tr("Select some audio to copy."));
}

void Session::cut() { afterEdit(m_editor->cut(), tr("Select some audio to cut.")); }
void Session::paste() { afterEdit(m_editor->paste(), tr("Nothing to paste: copy some audio first.")); }
void Session::deleteSelection() {
    // --- wave: Delete with a spectral selection removes the selected area
    // (upstream spectral_select.rs delete_key).
    if (hasSpecSelection()) {
        if (!isSpecBusy())
            runSpectral(2, QStringLiteral("Remove Selected Area")); // --- p2-trans: kept in English, translated where shown
        return;
    }
    // --- end wave
    afterEdit(m_editor->delete_selection(), tr("Select some audio to delete."));
}
void Session::crop() { afterEdit(m_editor->crop(), tr("Select the audio to keep.")); }
void Session::silence() { afterEdit(m_editor->silence(), tr("Select some audio to silence.")); }
void Session::insertSilence(double seconds) { afterEdit(m_editor->insert_silence(seconds)); }
// --- chrome: the level knob (upstream level_hud.rs release)
bool Session::applyLevel(double db) {
    const bool changed = !m_multitrack && m_editor->hud_apply(db);
    afterEdit(changed);
    return changed;
}
// --- end chrome
void Session::undo() {
    if (m_multitrack)
        return mtEdited(m_editor->mt_undo());
    afterEdit(m_editor->undo());
}

void Session::redo() {
    if (m_multitrack)
        return mtEdited(m_editor->mt_redo());
    afterEdit(m_editor->redo());
}

void Session::mtEdited(bool changed) {
    if (!changed)
        return;
    Q_EMIT multitrackEdited();
    Q_EMIT historyChanged();
    Q_EMIT markersChanged();
}

void Session::stepHistory(int steps) {
    bool changed = false;
    if (m_multitrack) {
        for (; steps < 0 && m_editor->mt_undo(); ++steps)
            changed = true;
        for (; steps > 0 && m_editor->mt_redo(); --steps)
            changed = true;
        return mtEdited(changed);
    }
    for (; steps < 0 && m_editor->undo(); ++steps)
        changed = true;
    for (; steps > 0 && m_editor->redo(); --steps)
        changed = true;
    afterEdit(changed);
}

bool Session::canUndo() const { return !undoLabel().isEmpty(); }
bool Session::canRedo() const { return !redoLabel().isEmpty(); }

QString Session::undoLabel() const {
    return toQString(m_multitrack ? m_editor->mt_undo_label() : m_editor->undo_label());
}

QString Session::redoLabel() const {
    return toQString(m_multitrack ? m_editor->mt_redo_label() : m_editor->redo_label());
}

QStringList Session::undoLabels() const {
    return toQStringList(m_multitrack ? m_editor->mt_history_labels() : m_editor->history_labels());
}

QStringList Session::redoLabels() const {
    return toQStringList(m_multitrack ? m_editor->mt_redo_labels() : m_editor->redo_labels());
}

bool Session::hasHistoryTarget() const { return m_multitrack ? m_editor->has_session() : isLoaded(); }
bool Session::hasClipboard() const { return m_editor->has_clipboard(); }

// --- Channels ---------------------------------------------------------------------

bool Session::isChannelOn(int k) const { return k < 0 || m_editor->channel_on(static_cast<uint32_t>(k)); }
QString Session::channelName(int k) const { return toQString(m_editor->channel_name(static_cast<uint32_t>(k))); }

QString Session::channelLongName(int k) const {
    return toQString(m_editor->channel_long_name(static_cast<uint32_t>(k)));
}

void Session::toggleChannel(int k) {
    if (k < 0 || channels() < 2)
        return;
    m_editor->toggle_channel(static_cast<uint32_t>(k));
    Q_EMIT channelsChanged();
}

void Session::soloChannel(int k) {
    if (k < 0 || channels() < 2)
        return;
    m_editor->solo_channel(static_cast<uint32_t>(k));
    Q_EMIT channelsChanged();
}

// --- wave: a surround channel's speaker (upstream speakers.rs) ---
QStringList Session::speakerNames() { return toQStringList(af2::speaker_names()); }
bool Session::speakersAssignable() const { return !m_multitrack && m_editor->speakers_assignable(); }
int Session::channelSpeaker(int k) const { return k < 0 ? -1 : m_editor->channel_speaker(static_cast<uint32_t>(k)); }
void Session::assignSpeaker(int k, int bit) {
    if (k < 0 || bit < 0)
        return;
    afterEdit(m_editor->assign_speaker(static_cast<uint32_t>(k), static_cast<uint32_t>(bit)));
}
// --- end wave

// --- Markers -----------------------------------------------------------------------

QList<Marker> Session::markers() const {
    QList<Marker> out;
    for (const af2::MarkerInfo &m : (m_multitrack ? m_editor->mt_markers() : m_editor->markers()))
        out.append({toQString(m.name), m.time, m.length, m.kind});
    return out;
}

QStringList Session::markerKindNames() { return toQStringList(af2::marker_kind_names()); }

void Session::addMarker(double seconds) {
    if (m_multitrack)
        return mtEdited(m_editor->mt_add_marker(seconds, static_cast<uint8_t>(m_newMarkerKind)));
    if (!isLoaded())
        return;
    if (m_editor->add_marker(seconds, static_cast<uint8_t>(m_newMarkerKind))) {
        Q_EMIT markersChanged();
        Q_EMIT historyChanged();
        Q_EMIT documentsChanged();
    }
}

void Session::addMarkerAtPlayhead() {
    addMarker(isPlaying() ? position() : m_multitrack ? m_editor->mt_cursor() : cursor());
}

void Session::updateMarker(int index, const Marker &m) {
    af2::MarkerInfo info{toRust(m.name), m.time, m.length, static_cast<uint8_t>(std::clamp(m.kind, 0, 255))};
    if (m_multitrack) {
        if (index >= 0)
            mtEdited(m_editor->mt_update_marker(static_cast<uint32_t>(index), std::move(info)));
        return;
    }
    if (index >= 0 && m_editor->update_marker(static_cast<uint32_t>(index), std::move(info))) {
        Q_EMIT markersChanged();
        Q_EMIT historyChanged();
        Q_EMIT documentsChanged();
    }
}

void Session::removeMarker(int index) {
    if (m_multitrack) {
        if (index >= 0)
            mtEdited(m_editor->mt_remove_marker(static_cast<uint32_t>(index)));
        return;
    }
    if (index >= 0 && m_editor->remove_marker(static_cast<uint32_t>(index))) {
        Q_EMIT markersChanged();
        Q_EMIT historyChanged();
        Q_EMIT documentsChanged();
    }
}

void Session::goToMarker(int index) {
    const QList<Marker> ms = markers();
    if (index < 0 || index >= ms.size())
        return;
    const Marker &m = ms[index];
    if (m_multitrack) {
        if (m.length > 1e-6)
            m_editor->mt_set_selection(m.time, m.time + m.length);
        else
            m_editor->mt_clear_selection();
        m_editor->mt_set_cursor(m.time);
        Q_EMIT multitrackEdited();
        Q_EMIT revealRequested(m.time);
        if (isPlaying() && !isRecording()) // --- bugs-transport: not while recording
            play();
        return;
    }
    if (m.length > 1e-6) {
        setSelection(m.time, m.time + m.length);
    } else {
        clearSelection();
    }
    setCursor(m.time);
    Q_EMIT revealRequested(m.time);
}

// --- Mode ------------------------------------------------------------------------------

void Session::setMultitrack(bool on) {
    if (on == m_multitrack)
        return;
    stop();
    m_editor->set_multitrack(on);
    m_multitrack = on;
    Q_EMIT modeChanged(on);
    Q_EMIT historyChanged();
    Q_EMIT markersChanged();
}

void Session::multitrackOpened() {
    // Opening a session opens its files and brings the Multitrack forward.
    const bool was = m_multitrack;
    m_multitrack = true;
    emitAll();
    if (!was)
        Q_EMIT modeChanged(true);
}

// --- Spectral selection -----------------------------------------------------------

double Session::hzToU(double hz) { return af2::hz_to_u(hz); }
double Session::uToHz(double u) { return af2::u_to_hz(u); }
bool Session::hasSpecSelection() const { return !m_editor->spec_is_empty(); }
quint64 Session::specVersion() const { return m_editor->spec_version(); }

SpecBounds Session::specBounds() const {
    const af2::SpecBounds b = m_editor->spec_bounds();
    return {b.valid, b.t0, b.t1, b.u0, b.u1};
}

void Session::specSelectionEdited() {
    Q_EMIT specSelectionChanged();
    Q_EMIT selectionChanged(); // drawing a shape clears the time selection
}

void Session::clearSpecSelection() {
    if (!hasSpecSelection())
        return;
    m_editor->spec_clear();
    Q_EMIT specSelectionChanged();
}

void Session::setHarmonics(quint64 set) {
    constexpr quint64 kAll = ~quint64(1);
    if ((set & kAll) == 0)
        set = 1u << 1; // never none at all: the shape itself
    m_harmonics = set;
    if (hasSpecSelection()) {
        m_editor->spec_set_harmonics(set);
        Q_EMIT specSelectionChanged();
    }
}

void Session::setSpectralFft(int fft) { m_editor->set_spectral_fft(static_cast<uint32_t>(std::max(0, fft))); }

void Session::runSpectral(int action, const QString &label, bool clearAfter) {
    const QByteArray utf8 = label.toUtf8();
    const QString why = toQString(m_editor->spec_run(static_cast<uint8_t>(action),
                                                     rust::Str(utf8.constData(), utf8.size()), clearAfter));
    if (!why.isEmpty()) {
        Q_EMIT message(why);
        return;
    }
    m_wasBusy = true;
    Q_EMIT specProgress(0.0f);
}

void Session::playSelectedArea() {
    const SpecBounds b = specBounds();
    if (!b.valid)
        return;
    const double a = std::clamp(b.t0, 0.0, duration());
    const double e = std::clamp(b.t1, 0.0, duration());
    if (e - a <= 1e-6)
        return;
    if (isPlaying())
        stop();
    m_editor->set_cursor(a);
    Q_EMIT cursorChanged(cursor());
    play();
}

// --- Generate ---------------------------------------------------------------------

rust::Vec<uint8_t> Session::keepVec(const QList<bool> &keep) {
    rust::Vec<uint8_t> v;
    for (bool k : keep)
        v.push_back(k ? 1 : 0);
    return v;
}

void Session::generateNoise(const af2::NoiseParams &p, double secs, int place, const QList<bool> &keep) {
    const bool had = isLoaded();
    const rust::Vec<uint8_t> k = keepVec(keep);
    const bool changed = m_editor->generate_noise(p, secs, static_cast<uint8_t>(place),
                                                  rust::Slice<const uint8_t>(k.data(), k.size()));
    if (!had && changed) {
        emitAll();
        Q_EMIT loaded();
    } else {
        afterEdit(changed);
    }
}

void Session::generateTones(const af2::ToneParams &p, double secs, int place, const QList<bool> &keep) {
    const bool had = isLoaded();
    const rust::Vec<uint8_t> k = keepVec(keep);
    const bool changed = m_editor->generate_tones(p, secs, static_cast<uint8_t>(place),
                                                  rust::Slice<const uint8_t>(k.data(), k.size()));
    if (!had && changed) {
        emitAll();
        Q_EMIT loaded();
    } else {
        afterEdit(changed);
    }
}

void Session::previewNoise(const af2::NoiseParams &p, double secs) {
    if (!m_editor->has_engine()) {
        Q_EMIT message(deviceDescription());
        return;
    }
    m_editor->preview_noise(p, secs);
    m_wasPlaying = true;
    m_playingFile = false; // --- bugs-transport
    Q_EMIT playingChanged(true);
}

void Session::previewTones(const af2::ToneParams &p, double secs) {
    if (!m_editor->has_engine()) {
        Q_EMIT message(deviceDescription());
        return;
    }
    m_editor->preview_tones(p, secs);
    m_wasPlaying = true;
    m_playingFile = false; // --- bugs-transport
    Q_EMIT playingChanged(true);
}

// --- Effects ----------------------------------------------------------------------

namespace {
rust::Vec<float> toVec(const QList<float> &v) {
    rust::Vec<float> out;
    for (float x : v)
        out.push_back(x);
    return out;
}
} // namespace

bool Session::applyEffect(const QString &id, const QList<float> &values, const QString &data) {
    const QByteArray b = id.toUtf8(), d = data.toUtf8();
    const rust::Vec<float> v = toVec(values);
    const bool ok = m_editor->apply_effect(rust::Str(b.constData(), static_cast<size_t>(b.size())),
                                           rust::Slice<const float>(v.data(), v.size()),
                                           rust::Str(d.constData(), static_cast<size_t>(d.size())));
    // --- fx: an effect that changes the length can't keep to a spectral selection
    if (const rust::String why = af2::fx_take_toast(); !why.empty()) {
        Q_EMIT message(QString::fromUtf8(why.data(), static_cast<qsizetype>(why.size())));
        return false;
    }
    // --- end fx
    afterEdit(ok, tr("Open a file and select the audio first."));
    if (ok) { // --- menus: for Repeat Last Effect
        m_lastEffect = id;
        m_lastValues = values;
        m_lastData = data;
    }
    return ok;
}

void Session::previewEffect(const QString &id, const QList<float> &values, const QString &data) {
    if (!m_editor->has_engine()) {
        Q_EMIT message(deviceDescription());
        return;
    }
    const QByteArray b = id.toUtf8(), d = data.toUtf8();
    const rust::Vec<float> v = toVec(values);
    if (m_editor->preview_effect(rust::Str(b.constData(), static_cast<size_t>(b.size())),
                                 rust::Slice<const float>(v.data(), v.size()),
                                 rust::Str(d.constData(), static_cast<size_t>(d.size())))) {
        m_wasPlaying = true;
        m_playingFile = false; // --- bugs-transport
        Q_EMIT playingChanged(true);
    }
}

void Session::applyFileRack() {
    // --- fx: the toast when it can't keep to a spectral selection
    const bool applied = m_editor->rack_apply_file();
    const rust::String why = af2::fx_take_toast();
    afterEdit(applied, why.empty() ? tr("The rack has no effects to apply.")
                                   : QString::fromUtf8(why.data(), static_cast<qsizetype>(why.size())));
    // --- end fx
    Q_EMIT fileRackChanged();
}

// --- Device and transport ---------------------------------------------------

bool Session::hasDevice() const { return m_editor->has_engine(); }

QString Session::deviceDescription() const {
    if (!m_editor->has_engine())
        return tr("No audio output: %1").arg(toQString(m_editor->engine_error()));
    return tr("%1 · %2 Hz").arg(toQString(m_editor->device_name())).arg(m_editor->device_rate());
}

bool Session::isPlaying() const { return m_editor->is_playing(); }
double Session::position() const { return m_editor->position(); }

void Session::play() {
    // --- p2-trans: upstream's start marker goes where playback begins; a
    // restart while playing (the playhead moved, Loop toggled: upstream's
    // jump_to) or Play after Pause keeps the one it has.
    const bool resumed = m_paused;
    const bool keepMarker = !std::isnan(m_startMarker) && (resumed || (m_editor->is_playing() && !m_editor->is_previewing()));
    // After Pause, a selection plays on from the playhead inside it.
    auto fromIn = [this, resumed](double a, double b) {
        const double c = m_multitrack ? m_editor->mt_cursor() : cursor();
        return resumed && c > a && c < b ? c : a;
    };
    auto playRange = [this, keepMarker](double from, double to, bool loop) {
        m_editor->play_range(from, to, loop);
        if (!keepMarker)
            m_startMarker = std::clamp(from, 0.0, m_multitrack ? m_editor->mt_duration() : duration());
        m_paused = false;
    };
    // --- menus: Skip Selection (upstream plan_for: starting inside it
    // starts at its end).
    auto playSkip = [this, keepMarker](double from, double a, double b) {
        m_editor->play_skip(from, a, b);
        if (!keepMarker)
            m_startMarker = std::clamp(from >= a && from < b ? b : from, 0.0,
                                       m_multitrack ? m_editor->mt_duration() : duration());
        m_paused = false;
    };
    // --- end p2-trans
    if (m_multitrack) {
        if (!m_editor->has_engine()) {
            Q_EMIT message(deviceDescription());
            return;
        }
        const double len = m_editor->mt_duration();
        if (m_skip && m_editor->mt_has_selection()) {
            // --- menus: Skip Selection, from the playhead to the end.
            const double c = m_editor->mt_cursor();
            playSkip(!resumed && len > 0.0 && c >= len - 0.01 ? 0.0 : c, m_editor->mt_selection_start(),
                     m_editor->mt_selection_end());
        } else if (m_editor->mt_has_selection() && !m_loop && !Prefs::stopAtSelectionEnd()) {
            playRange(fromIn(m_editor->mt_selection_start(), m_editor->mt_selection_end()), 0.0, false);
        } else if (m_editor->mt_has_selection()) {
            const double a = m_editor->mt_selection_start(), b = m_editor->mt_selection_end();
            playRange(m_loop ? a : fromIn(a, b), b, m_loop);
        } else {
            const double c = m_editor->mt_cursor();
            playRange(!resumed && len > 0.0 && c >= len - 0.01 ? 0.0 : c, 0.0, m_loop); // --- bugs-transport: upstream fresh_start
        }
        m_wasPlaying = true;
        m_playingFile = true; // --- bugs-transport
        Q_EMIT playingChanged(true);
        return;
    }
    if (!isLoaded())
        return;
    if (!m_editor->has_engine()) {
        Q_EMIT message(deviceDescription());
        return;
    }
    const SpecBounds spec = specBounds();
    if (spec.valid) {
        // A spectral selection plays its sounds alone, over its time.
        const double a = std::clamp(spec.t0, 0.0, duration());
        const double b = std::clamp(spec.t1, 0.0, duration());
        const double from = (cursor() > a && cursor() < b) ? cursor() : a;
        playRange(from, b, m_loop);
    } else if (m_skip && hasSelection()) {
        // --- menus: Skip Selection, from the playhead to the end.
        playSkip(!resumed && cursor() >= duration() - 0.01 ? 0.0 : cursor(), selectionStart(), selectionEnd());
    } else if (hasSelection() && (m_loop || Prefs::stopAtSelectionEnd())) {
        // A selection plays (or loops) just itself.
        playRange(m_loop ? selectionStart() : fromIn(selectionStart(), selectionEnd()), selectionEnd(), m_loop);
    } else if (hasSelection()) {
        // Stop at End of Selection off: from its start on to the end.
        playRange(fromIn(selectionStart(), selectionEnd()), 0.0, false);
    } else {
        // From the very end, start over (--- p2-trans: not after Pause:
        // it continues from the playhead, as upstream's).
        const double from = !resumed && cursor() >= duration() - 0.01 ? 0.0 : cursor(); // --- bugs-transport: upstream fresh_start
        playRange(from, 0.0, m_loop);
    }
    m_wasPlaying = true;
    m_playingFile = true; // --- bugs-transport
    Q_EMIT playingChanged(true);
}

void Session::stop() {
    if (isRecording()) {
        stopRecording();
        return;
    }
    // Where Stop leaves the playhead: where playback reached, or (Return
    // to Start on Stop) where it started.
    // (--- wave: a preview isn't the file playing: the cursor stays.)
    const bool was = m_editor->is_playing() && !m_editor->is_previewing();
    const double reached = m_editor->position();
    m_editor->stop();
    // --- p2-trans: stopped while paused, it ends there too (upstream's).
    const bool paused = m_paused;
    if (was || paused)
        finishAt(was ? reached : (m_multitrack ? m_editor->mt_cursor() : cursor()));
    if (paused && !was)
        Q_EMIT playingChanged(false); // Pause goes out
    // --- end p2-trans
    playingStopped();
}

// --- p2-trans
void Session::finishAt(double reached) {
    // upstream's transport::stop_position: the start marker folds into the
    // playhead, which stays where playback reached or goes back to the
    // marker with Return to Start on Stop.
    const double t = (Prefs::returnOnStop() && !std::isnan(m_startMarker)) ? m_startMarker : reached;
    m_startMarker = std::numeric_limits<double>::quiet_NaN();
    m_paused = false;
    if (m_multitrack) {
        m_editor->mt_set_cursor(t);
        Q_EMIT cursorChanged(m_editor->mt_cursor());
    } else if (isLoaded()) {
        setCursor(std::clamp(t, 0.0, duration()));
    }
}

void Session::togglePause() {
    if (isRecording())
        return;
    if (m_paused) {
        play();
    } else if (m_editor->is_playing() && !m_editor->is_previewing()) {
        const double pos = m_editor->position();
        m_editor->stop();
        m_paused = true;
        if (m_multitrack) {
            m_editor->mt_set_cursor(pos);
            Q_EMIT cursorChanged(m_editor->mt_cursor());
        } else if (isLoaded()) {
            setCursor(std::clamp(pos, 0.0, duration()));
        }
        playingStopped();
    }
}
// --- end p2-trans

void Session::record() {
    if (isRecording())
        return;
    const bool hadDoc = isLoaded();
    try {
        m_editor->record_start();
    } catch (const rust::Error &e) {
        Q_EMIT message(QString::fromUtf8(e.what()));
        return;
    }
    if (!hadDoc && !m_multitrack)
        emitAll(); // a new file to record into
    Q_EMIT recordingChanged(true);
    if (m_multitrack) {
        // --- p2-trans: recording onto tracks plays from the playhead, which
        // is where playback began (upstream's play() under start_recording).
        if (!(m_paused && !std::isnan(m_startMarker)))
            m_startMarker = m_editor->mt_cursor();
        m_paused = false;
        // --- end p2-trans
        m_wasPlaying = true;
        m_playingFile = true; // --- bugs-transport
        Q_EMIT playingChanged(true);
    }
}

void Session::stopRecording() {
    if (!isRecording())
        return;
    const double reached = m_editor->position(); // --- p2-trans
    const QString msg = toQString(m_editor->record_stop());
    // --- p2-trans: onto tracks, the playhead ends as Stop leaves it
    // (upstream's stop_recording → finish).
    if (m_multitrack && !std::isnan(m_startMarker))
        finishAt(reached);
    // --- end p2-trans
    playingStopped();
    Q_EMIT recordingChanged(false);
    if (m_multitrack) {
        Q_EMIT documentsChanged();
        Q_EMIT multitrackEdited();
        Q_EMIT historyChanged();
    } else {
        afterEdit(true);
        emitAll();
    }
    if (!msg.isEmpty())
        Q_EMIT message(msg);
}

void Session::toggleRecord() {
    if (isRecording())
        stopRecording();
    else
        record();
}

void Session::playingStopped() {
    if (m_wasPlaying) {
        m_wasPlaying = false;
        Q_EMIT playingChanged(false);
    }
}

void Session::togglePlay() {
    if (isPlaying() || isRecording()) // --- bugs-transport: Space stops a recording too
        stop();
    else
        play();
}

// --- menus
void Session::setSkipping(bool on) {
    if (m_skip == on)
        return;
    m_skip = on;
    if (on)
        m_loop = false;
    Q_EMIT playModeChanged();
    if (isPlaying() && !isRecording())
        play();
}
// --- end menus

void Session::setLooping(bool on) {
    if (m_loop == on)
        return;
    m_loop = on;
    if (on)
        m_skip = false; // --- menus
    Q_EMIT playModeChanged(); // --- menus
    if (isPlaying() && !isRecording()) // --- bugs-transport: not while recording
        play(); // pick the new mode up from the start of the range
}

void Session::tick() {
    const QString problem = toQString(m_editor->tick());
    if (!problem.isEmpty()) {
        Q_EMIT message(problem);
        // --- bugs-transport: stopped as Stop does (a recording's take
        // lands) before the old stream goes, as upstream's reopen_audio.
        if (isPlaying() || isRecording())
            stop();
        playingStopped();
        m_editor->reopen();
        Q_EMIT deviceChanged();
        if (!m_editor->has_engine())
            m_retryTicks = kRetryTicks;
    } else if (m_retryTicks >= 0 && --m_retryTicks < 0) {
        if (m_editor->reopen()) {
            Q_EMIT deviceChanged();
            Q_EMIT message(tr("Audio output reopened: %1").arg(deviceDescription()));
        } else {
            m_retryTicks = kRetryTicks;
        }
    }

    // --- step2-open: files read in the background open as load() opens
    // them, with its signals.
    {
        const af2::LoadPoll lp = m_editor->load_poll();
        for (const af2::LoadDone &d : lp.done) {
            if (d.ok) {
                m_notice = toQString(d.notice);
                emitAll();
                Q_EMIT loaded();
                if (!m_notice.isEmpty())
                    Q_EMIT message(m_notice);
            }
            Q_EMIT loadFinished(toQString(d.path), d.ok, d.cancelled, toQString(d.error));
        }
        if (!lp.done.empty())
            Q_EMIT loadingChanged();
        if (lp.separated)
            Q_EMIT separationReady(); // the stems of clips opened: offer tracks
    }
    // --- end step2-open
    const af2::JobEvent ev = m_editor->poll_jobs();
    if (ev.applied) {
        afterEdit(true);
        Q_EMIT specSelectionChanged(); // Spot Repair clears it after
    }
    if (!ev.message.empty())
        Q_EMIT message(toQString(ev.message));
    if (ev.exported) {
        // A file saved under a new name, or a mixdown opened (in the
        // Waveform editor).
        const bool mt = m_editor->is_multitrack();
        if (mt != m_multitrack) {
            m_multitrack = mt;
            Q_EMIT modeChanged(mt);
        }
        emitAll();
        Q_EMIT loaded();
    }
    if (m_exporting) {
        const float p = m_editor->export_progress();
        Q_EMIT exportProgress(p);
        if (p < 0)
            m_exporting = false;
    }
    if (ev.separated)
        Q_EMIT separationReady(); // stems of clips: offer tracks
    if (ev.session_changed) {
        // Automation written while playing landed as one step.
        Q_EMIT multitrackEdited();
        Q_EMIT historyChanged();
    }
    // Input monitoring (the inputs heard, the feedback guard) and the
    // pre-renders (finished ones play, changed tracks render again).
    const af2::LivePoll live = m_editor->mt_poll_live();
    if (live.session_changed) {
        Q_EMIT multitrackEdited();
        Q_EMIT historyChanged();
    }
    if (live.changed)
        Q_EMIT trackLiveChanged();
    if (!live.message.empty())
        Q_EMIT message(toQString(live.message));
    const float progress = m_editor->spec_progress();
    if (progress >= 0.0f) {
        m_wasBusy = true;
        Q_EMIT specProgress(progress);
    } else if (m_wasBusy) {
        m_wasBusy = false;
        Q_EMIT specProgress(-1.0f);
    }

    if (m_editor->is_recording())
        Q_EMIT recordingProgress(m_editor->recording_secs(), m_editor->recording_level());
    // --- bugs-transport: a preview isn't the file playing (no playhead);
    // playback that ran to its end leaves the playhead there, as Stop does.
    if (m_editor->is_playing()) {
        m_playingFile = !m_editor->is_previewing();
        if (m_playingFile)
            Q_EMIT positionChanged(m_editor->position());
    } else {
        if (m_wasPlaying && m_playingFile && !isRecording())
            finishAt(m_editor->position()); // --- p2-trans: as Stop
        else if (!m_paused && !isRecording())
            m_startMarker = std::numeric_limits<double>::quiet_NaN(); // --- p2-trans
        m_playingFile = false;
        playingStopped(); // reached the end
    }
    // --- end bugs-transport
    if (m_multitrack) {
        const rust::Vec<float> m = m_editor->mt_track_meters();
        QList<float> faded, rack;
        faded.reserve(static_cast<qsizetype>(m.size() / 3));
        rack.reserve(static_cast<qsizetype>(m.size() / 3 * 2));
        for (size_t i = 0; i + 2 < m.size(); i += 3) {
            rack << m[i] << m[i + 1];
            faded << m[i + 2];
        }
        Q_EMIT trackLevels(faded);
        Q_EMIT rackLevels(rack);
    }
    const af2::Peaks p = m_editor->take_peaks();
    Q_EMIT levels(p.left, p.right);
}

bool Session::setDevices(const af2::DeviceSetup &setup) {
    const bool was = m_editor->is_playing();
    if (was || isRecording()) // --- bugs-transport: a recording's take lands first
        stop();
    const bool ok = m_editor->set_devices(setup);
    m_retryTicks = ok ? -1 : kRetryTicks;
    Q_EMIT deviceChanged();
    return ok;
}
