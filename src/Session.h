// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.
#pragma once

#include <QList>
#include <QObject>
#include <QString>
#include <QStringList>
#include <QTimer>
#include <limits> // --- p2-trans
#include <vector>

#include "rust/cxx.h" // before the bridge header: it inlines only part of cxx.h
#include "af2_bridge_cxx/lib.h"

// One marker of the file in front.
struct Marker {
    QString name;
    double time = 0;
    double length = 0; // 0 for a point
    int kind = 0;      // index into Session::markerKindNames(); past it: kept as is
};

// The spectral selection's outline: seconds, and the internal frequency
// axis (Session::hzToU).
struct SpecBounds {
    bool valid = false;
    double t0 = 0, t1 = 0, u0 = 0, u1 = 0;
};

// The open files, their edits and playback. Owns the Rust editor and
// turns its state, and what it polls (position, meters, device health,
// background jobs), into Qt signals. UI thread only.
//
// Several files can be open; every per-file call works on the one in
// front, and switching emits currentChanged() followed by every change
// signal, so views can simply redraw.
class Session : public QObject {
    Q_OBJECT
public:
    explicit Session(QObject *parent = nullptr);

    // --- Open documents ---
    // Decodes `path` and brings it to the front (a file open already just
    // comes forward). On failure nothing changes and `error` says why.
    bool load(const QString &path, QString *error);
    // --- step2-open: opening without holding up the window (upstream's
    // Job::Load). Starts reading `path` on a background task (listed in
    // the Tasks view); when it lands the same signals as load() follow,
    // then loadFinished(). Returns the task, or 0 when the file was open
    // already (it came to the front now, its signals sent). A file being
    // read already is not read again (its task is returned).
    quint64 loadAsync(const QString &path);
    // The names of the files being read, oldest first.
    QStringList loading() const;
    // --- end step2-open
    void newDocument(int rate, int channels);
    int documentCount() const;
    int currentIndex() const; // -1: nothing open
    void setCurrentIndex(int index);
    void closeDocument(int index);
    QString documentName(int index) const;
    QString documentPath(int index) const;
    double documentDuration(int index) const;
    bool isDocumentDirty(int index) const;
    qint64 documentId(int index) const;
    qint64 currentId() const { return documentId(currentIndex()); }

    // --- The document in front ---
    // `bits`: 16, 24 or 32 (float); ignored for MP3.
    bool saveAs(const QString &path, int bits, QString *error);
    bool isLoaded() const;
    QString name() const;
    QString path() const;
    QString notice() const { return m_notice; }
    bool isDirty() const;
    quint64 version() const;
    double duration() const;
    int channels() const;
    quint64 frames() const;
    int rate() const;

    // Drawing data: see af2_bridge's overview() and samples().
    std::vector<float> overview(int channel, double startFrame, double perColumn, int columns) const;
    std::vector<float> samples(int channel, quint64 start, int count) const;
    // A snapshot of the audio for rendering on another thread.
    rust::Box<af2::SpectrumJob> spectrumJob() const { return m_editor->spectrum_job(); }

    // --- Cursor and selection (seconds) ---
    double cursor() const;
    bool hasSelection() const;
    double selectionStart() const;
    double selectionEnd() const;

    // --- History ---
    bool canUndo() const;
    bool canRedo() const;
    QString undoLabel() const;
    QString redoLabel() const;
    QStringList undoLabels() const; // oldest first
    QStringList redoLabels() const; // next first
    bool hasClipboard() const;

    // --- Channels switched on (heard and edited) ---
    bool isChannelOn(int k) const;
    QString channelName(int k) const;     // "L", "R", "C"...
    QString channelLongName(int k) const; // "Left", "Right"...

    // --- Markers ---
    QList<Marker> markers() const;
    static QStringList markerKindNames();
    int newMarkerKind() const { return m_newMarkerKind; }
    void setNewMarkerKind(int kind) { m_newMarkerKind = kind; }

    // --- Spectral selection ---
    static double hzToU(double hz);
    static double uToHz(double u);
    bool hasSpecSelection() const;
    quint64 specVersion() const;
    SpecBounds specBounds() const;
    // A spectral edit is running.
    bool isSpecBusy() const { return m_editor->spec_progress() >= 0.0f; }
    // Drawing calls straight through (the view keeps the gesture).
    af2::Editor &editor() { return *m_editor; }
    const af2::Editor &editor() const { return *m_editor; }

    // --- Mode: the Waveform editor or the Multitrack ---
    // In the Multitrack, the transport, history and markers are the
    // session's (Project has the rest).
    bool isMultitrack() const { return m_multitrack; }
    void setMultitrack(bool on);
    // A session was opened: its files are open now, the Multitrack in front.
    void multitrackOpened();
    // Files were opened behind the scenes (a bounce, a mixdown): every
    // view follows.
    void refreshAll() { emitAll(); }
    // There is something whose history the History panel shows.
    bool hasHistoryTarget() const;

    // --- Device and transport ---
    bool hasDevice() const;
    QString deviceDescription() const;
    // Opens the devices Preferences asks for; false when they won't open.
    bool setDevices(const af2::DeviceSetup &setup);
    bool isPlaying() const;
    double position() const;
    bool isLooping() const { return m_loop; }
    // --- menus: Skip Selection (upstream PlayMode::Skip): playback jumps
    // over the time selection. Loop and Skip are one or the other.
    bool isSkipping() const { return m_skip; }
    void setSkipping(bool on);
    // --- end menus
    bool isRecording() const { return m_editor->is_recording(); }
    // --- p2-trans: where playback began (upstream's start marker; NaN when
    // stopped), and Pause holding it.
    double startMarker() const { return m_startMarker; }
    bool isPaused() const { return m_paused; }
    // --- end p2-trans

public Q_SLOTS:
    void setCursor(double seconds);
    void setSelection(double a, double b);
    void clearSelection();
    void selectAll();

    void copy();
    void cut();
    void paste();
    void deleteSelection();
    void crop();
    void silence();
    void insertSilence(double seconds);
    // --- chrome: the level knob over the Waveform (src/views/LevelHud):
    // `db` on the selection (or the whole file), one undo step.
    bool applyLevel(double db);
    // --- end chrome
    void undo();
    void redo();
    // Jumps through the history: negative undoes, positive redoes.
    void stepHistory(int steps);

    void toggleChannel(int k);
    void soloChannel(int k);
    // --- wave: a surround channel's speaker (upstream speakers.rs)
    static QStringList speakerNames();      // index = WAV mask bit
    bool speakersAssignable() const;        // three channels or more
    int channelSpeaker(int k) const;        // -1: none
    void assignSpeaker(int k, int bit);     // reorders the channels; one undo step
    // --- end wave

    // Markers: each one undo step.
    void addMarker(double seconds);
    void addMarkerAtPlayhead();
    void updateMarker(int index, const Marker &m);
    void removeMarker(int index);
    // A marker picked: a range selects its span, a point clears the
    // selection and puts the cursor there.
    void goToMarker(int index);

    // The spectral selection changed through editor(): tell the views.
    void specSelectionEdited();
    void clearSpecSelection();
    void setHarmonics(quint64 set);
    quint64 harmonics() const { return m_harmonics; }
    void setSpectralFft(int fft);
    // 0 Reduce 12 dB, 1 Reduce 24 dB, 2 Remove, 3 Repair.
    void runSpectral(int action, const QString &label, bool clearAfter = false);
    // Plays the spectral selection's stretch of time, its sounds alone.
    void playSelectedArea();

    // Generate: `place` 0 Replace, 1 Insert, 2 Overlap; `keep` the
    // channels written (missing: on).
    void generateNoise(const af2::NoiseParams &p, double secs, int place, const QList<bool> &keep);
    void generateTones(const af2::ToneParams &p, double secs, int place, const QList<bool> &keep);
    void previewNoise(const af2::NoiseParams &p, double secs);
    // Effects (Waveform editor): applied to the selection as one step, or
    // previewed without touching the file.
    // `data`: a capture or impulse response loaded for the effect ("" none).
    bool applyEffect(const QString &id, const QList<float> &values, const QString &data = QString());
    // --- menus: Effects > Repeat Last Effect (upstream's last_effect): the
    // effect last applied, with its values.
    QString lastEffect() const { return m_lastEffect; }
    QList<float> lastEffectValues() const { return m_lastValues; }
    bool repeatLastEffect() { return !m_lastEffect.isEmpty() && applyEffect(m_lastEffect, m_lastValues, m_lastData); }
    // --- end menus
    void previewEffect(const QString &id, const QList<float> &values, const QString &data = QString());
    // An export was started (ExportDialog): its progress is reported.
    void exportStarted() {
        m_exporting = true;
        Q_EMIT exportProgress(0.0f);
    }
    bool isExporting() const { return m_editor->export_progress() >= 0.0f; }
    // The open file's rack into the file.
    void applyFileRack();
    // The file rack changed (it is heard live): tell the views.
    void fileRackEdited() { Q_EMIT fileRackChanged(); }
    void previewTones(const af2::ToneParams &p, double secs);

    void play();
    void stop();
    void togglePlay();
    // --- p2-trans: Pause: the playhead and start marker stay; Pause or
    // Play continues (upstream's toggle_pause).
    void togglePause();
    // --- end p2-trans
    // Recording: into the open file at the cursor (Waveform editor), or
    // onto the armed tracks while the session plays (Multitrack).
    void record();
    void stopRecording();
    void toggleRecord();
    void setLooping(bool on);

Q_SIGNALS:
    void playModeChanged(); // --- menus: Loop or Skip went on or off
    void documentsChanged(); // opened, closed, renamed, dirty flag
    void currentChanged();   // another file came to the front (or none)
    void loaded();           // a file was opened, or saved under a new name
    void audioChanged();     // the samples changed (an edit, undo, redo)
    void cursorChanged(double seconds);
    void selectionChanged();
    void historyChanged(); // undo/redo state, dirty flag, clipboard
    void markersChanged();
    void revealRequested(double seconds); // show this time (a marker gone to)
    void channelsChanged();
    void specSelectionChanged();
    void specProgress(float progress); // 0..1; negative: none running
    void playingChanged(bool playing);
    void positionChanged(double seconds);
    void levels(float left, float right);
    void deviceChanged();
    void message(const QString &text);
    void modeChanged(bool multitrack);
    void fileRackChanged();
    void exportProgress(float progress); // 0..1; negative: done
    void recordingChanged(bool on);
    void separationReady(); // stems of clips are ready: offer tracks for them
    void recordingProgress(double seconds, float level);
    void multitrackEdited(); // the session changed through Session (undo, markers)
    void trackLevels(const QList<float> &peaks); // per track, while in the Multitrack
    // Per track, while in the Multitrack: its rack's input and output peaks
    // (two values each, before the fader).
    void rackLevels(const QList<float> &peaks);
    // A track header's Monitor Input or Pre-render state shows differently
    // (a render's progress, a render ready).
    void trackLiveChanged();
    // --- step2-open: a background open landed (ok, or `error` in load()'s
    // words; neither when it was cancelled), and what is being read changed.
    void loadFinished(const QString &path, bool ok, bool cancelled, const QString &error);
    void loadingChanged();
    // --- end step2-open

private:
    void mtEdited(bool changed);
    void tick();
    // After an edit attempt: the signals for whatever changed.
    void afterEdit(bool changed, const QString &nothingDone = {});
    // Everything about the file in front changed (a switch).
    void emitAll();
    void playingStopped();
    static rust::Vec<uint8_t> keepVec(const QList<bool> &keep);

    rust::Box<af2::Editor> m_editor;
    QTimer m_timer;
    QString m_notice;
    bool m_loop = false;
    bool m_skip = false; // --- menus
    QString m_lastEffect, m_lastData; // --- menus
    QList<float> m_lastValues;
    bool m_wasPlaying = false;
    bool m_playingFile = false; // --- bugs-transport: what last played was the file or the session
    bool m_wasBusy = false;
    // --- p2-trans: upstream's start marker and paused state
    double m_startMarker = std::numeric_limits<double>::quiet_NaN();
    bool m_paused = false;
    // Where Stop (or the end) leaves the playhead: `reached`, or the start
    // marker with Return to Start on Stop. Clears the marker.
    void finishAt(double reached);
    // --- end p2-trans
    int m_retryTicks = -1; // counting down to the next device reopen
    int m_newMarkerKind = 0;
    quint64 m_harmonics = 1u << 1; // just the shape drawn
    bool m_multitrack = false;
    bool m_exporting = false;
};
