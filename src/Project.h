// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.
#pragma once

#include <QColor>
#include <QHash>
#include <QSet>
#include <QList>
#include <QPointF>
#include <QObject>
#include <QString>
#include <QStringList>
#include <vector>

#include "Session.h"

// What a file dragged from the Files panel carries: its row.
inline constexpr char kDocMime[] = "application/x-af2qt-document";

struct MtTrack {
    quint64 id = 0;
    QString name;
    int kind = 0; // 0 audio, 1 bus, 2 MIDI
    QColor color;
    float volumeDb = 0, pan = 0;
    bool mute = false, solo = false, heard = true;
    double height = 84;
    qint64 output = -1; // a bus id, or -1 for the master
    int sends = 0;
    bool selected = false;
    bool isBus() const { return kind == 1; }
    bool isMidi() const { return kind == 2; }
};

struct MtClip {
    quint64 id = 0;
    int track = 0;
    QString name;
    double start = 0, length = 0, offset = 0;
    float gainDb = 0;
    double fadeIn = 0, fadeOut = 0;
    float fadeInSkew = 0, fadeOutSkew = 0;
    bool muted = false, locked = false, selected = false, missing = false;
    QColor color;
    int channels = 0;
    bool midi = false;
    // Unfolded layers (upstream layers.rs): its layer (0 the bottom) of
    // `layers`; `layers` 0 on a folded track. `covered`: wholly under the
    // clips on top of it, so nothing of it shows.
    int layer = 0, layers = 0;
    bool covered = false;
    double end() const { return start + length; }
};

struct MtLane {
    int target = 0; // 0 volume, 1 pan, 2 mute, 255 another kind
    QString label;
    bool enabled = true;
    double min = 0, max = 1;
    QList<QPointF> points; // (time, value)
    QList<int> curves;     // 0 linear, 1 hold, 2 spline
    QList<QPointF> draft;  // being written now
    double value = 0;      // the control now (an empty lane's line)
};

struct MtSend {
    quint64 bus = 0;
    float levelDb = 0, pan = 0;
    bool preFader = false, enabled = true;
};

// The Multitrack's session (one at a time), over the same Rust editor as
// Session: tracks of clips on a timeline, buses and sends, the mixer,
// sessions saved as `.audfrm`. Its clips play the files open in the
// editor, so Session's audio edits show here too. UI thread only.
class Project : public QObject {
    Q_OBJECT
public:
    // A new track, selected, at `row`, or (-1) right below the selected
    // track (the one you're on), else at the bottom.
    enum NewTrack { AudioTrack = 0, BusTrack = 1, MidiTrack = 2 };
    quint64 addTrackAt(NewTrack kind, int row = -1);
    explicit Project(Session *session, QObject *parent = nullptr);
    // (Session's undo and markers in the Multitrack reach here as changed().)

    Session *session() const { return m_s; }
    bool hasSession() const;
    QString name() const;
    QString path() const;
    bool isDirty() const;
    // How the session keeps its audio: "audfrm" (files in its folder) or
    // "audpack" (in its one file), as its file does, or as Session
    // Properties switched it (upstream's sessions.rs storage). A switch
    // counts as a change and takes effect at the next save, which writes
    // savePath(): the same name with the other extension, numbered when
    // another file has it (switching never overwrites one).
    QString storage() const;
    void setStorage(const QString &ext);
    QString savePath() const;
    static QString switchedPath(const QString &path, const QString &ext);
    quint64 version() const;
    int rate() const;
    double duration() const;

    // --- What to draw ---
    QList<MtTrack> tracks() const;
    QList<MtClip> clips() const;
    std::vector<float> clipOverview(quint64 clip, int ch, double t0, double perCol, int columns) const;
    QList<MtSend> sends(quint64 track) const;
    // The track at row `i`'s top (sum of the heights above).
    double trackTop(int i) const;

    // --- Time ---
    double cursor() const;
    bool hasSelection() const;
    double selectionStart() const;
    double selectionEnd() const;
    QList<quint64> selectedClips() const;
    qint64 clipAt(int row, double t) const;
    double snapLine() const; // NaN: none
    af2::Editor &editor() { return m_s->editor(); }

    // --- History ---
    bool canUndo() const { return !undoLabel().isEmpty(); }
    bool canRedo() const { return !redoLabel().isEmpty(); }
    QString undoLabel() const;
    QString redoLabel() const;
    QStringList undoLabels() const;
    QStringList redoLabels() const;
    bool hasClipboard() const;

    // --- Automation (owner: a track id, or -1 for the master) ---
    QList<MtLane> lanes(qint64 owner) const;
    af2::TrackOptions trackOptions(quint64 track) const;
    af2::MasterOpts masterOptions() const;
    af2::ClipProps clipProps(quint64 clip) const;

    // Which of an owner's lanes shows over its clips (view state).
    int shownLane(qint64 owner) const { return m_shownLane.value(owner, 0); }
    void setShownLane(qint64 owner, int lane) {
        m_shownLane.insert(owner, lane);
        Q_EMIT changed();
    }

    // Clip automation: lanes of a clip go by owner -2 - its id. Which
    // clips show theirs is view state.
    static qint64 clipOwner(quint64 clip) { return -2 - static_cast<qint64>(clip); }
    bool clipLanesShown(quint64 clip) const { return m_clipLanesShown.contains(clip); }
    void showClipLanes(quint64 clip, bool on) {
        if (on)
            m_clipLanesShown.insert(clip);
        else
            m_clipLanesShown.remove(clip);
        Q_EMIT changed();
    }
    QList<quint64> clipsShowingLanes() const { return m_clipLanesShown.values(); }
    // Enable Clip Keyframe Editing: an audio clip's volume and pan lines
    // (lane -1: not made yet) and any other lane with points; a point on
    // a line, its lane made first (one undo step): {lane, point} or {-1, -1}.
    struct ClipLine {
        int lane = -1;
        MtLane data;
    };
    QList<ClipLine> clipLines(quint64 clip) const;
    QPair<int, int> addClipPoint(quint64 clip, int target, double t, double v);
    // A clip whose lines were hidden from its menu while keyframe editing
    // shows every clip's (not saved, as upstream's).
    bool clipLinesHidden(quint64 clip) const { return m_clipLinesHidden.contains(clip); }
    void hideClipLines(quint64 clip, bool hide) {
        if (hide)
            m_clipLinesHidden.insert(clip);
        else
            m_clipLinesHidden.remove(clip);
    }

    // --- Several sessions (the one in front first) ---
    int sessionCount() const;
    QString sessionTitle(int i) const;
    bool isSessionDirty(int i) const;

public Q_SLOTS:
    void newSession();
    bool open(const QString &path, QString *error);
    bool save(const QString &path, QString *error);
    bool mixdown(const QString &path, int bits, bool selectionOnly, QString *error);

    void setCursor(double t);
    void setSelection(double a, double b);
    void clearSelection();
    void selectClip(qint64 clip); // -1: none
    void toggleClip(quint64 clip);
    void selectTrack(qint64 track);

    // Gestures (see af2_bridge): begin, drag, end as one undo step.
    bool beginMove(quint64 clip, double t, bool copy);
    // Snapping: edges (clips, markers, the playhead) with `objects`, ruler
    // marks `step` apart (0: none), within `tol` seconds; `layer` is the
    // band under the pointer on an unfolded track (-1 elsewhere).
    void dragMove(double t, int row, double tol, double step, bool objects = true, int layer = -1);
    bool beginTrim(quint64 clip, bool left);
    void dragTrim(double t, double tol, double step, bool objects = true);
    bool beginFade(quint64 clip, bool fadeIn);
    void dragFade(double t, float dy);
    bool beginGain(quint64 clip);
    void dragGain(float px, bool fine);
    void beginLive();
    void endGesture(const QString &label = {});
    void cancelGesture();

    bool addFileClip(int docIndex, int row, double start);
    // --- drop-ghost: open files dropped on track `row` (-1 or past the
    // last: below the tracks) at `start`, laid out as upstream's
    // layout_drop (one per audio track down, then new tracks; `alt`: one
    // after another on that track), as one undo step.
    bool placeDocs(const QList<int> &docs, int row, double start, bool alt);
    // --- end drop-ghost
    void split(quint64 clip, double t);
    void splitAtCursor();
    void deleteClips();
    void copy();
    void cut();
    void paste();
    void duplicate();
    void setClipMuted(quint64 clip, bool on);
    void setClipLocked(quint64 clip, bool on);
    void setClipGain(quint64 clip, float db);
    void renameClip(quint64 clip, const QString &name);
    int clipDocument(quint64 clip) const;
    // The Move tool's box selection.
    void selectClips(const QList<quint64> &ids);
    // A double-clicked handle back to a new clip's: 0 the fade in, 1 the
    // fade out, 2 the gain (one undo step).
    void resetHandle(quint64 clip, int which);
    // Unfolded layers: how many layers a track's clips make, whether it
    // is unfolded, and unfolding or folding it (a view change).
    int layerCount(quint64 track) const;
    bool unfolded(quint64 track) const;
    void toggleLayers(quint64 track);

    quint64 addTrack(bool bus);
    quint64 addMidiTrack();
    // A new empty MIDI clip on a MIDI track at the bar before `t` (0: none).
    quint64 addMidiClip(quint64 track, double t, int bars = 1);
    void deleteTrack(quint64 track);
    void moveTrack(quint64 track, int to);
    void duplicateTrack(quint64 track);
    void renameTrack(quint64 track, const QString &name);
    void setTrackColor(quint64 track, const QColor &c);
    void setMute(quint64 track, bool on);
    void setSolo(quint64 track, bool on, bool exclusive);
    // Live (between beginLive and endGesture).
    void setVolume(quint64 track, float db);
    void setPan(quint64 track, float pan);
    void setHeight(quint64 track, double h);
    float masterDb() const;
    void setMasterDb(float db);
    bool setOutput(quint64 track, qint64 to);
    void addSend(quint64 track, quint64 bus);
    void removeSend(quint64 track, int index);
    void setSend(quint64 track, int index, const MtSend &s);

    void undo();
    void redo();
    void stepHistory(int steps);

    // Nudge the selected clips `px` pixels at the zoom shown (`secsPerPx`).
    void nudge(double seconds);
    void rippleDeleteClips();
    void rippleDeleteTime(qint64 track); // -1: every track
    void rippleDeleteGap(quint64 track, double t);
    void trimToCursor(quint64 clip, bool start);
    void quickFade(quint64 clip, bool fadeIn, bool on);
    int setStereo(quint64 track, bool swap);
    void deleteEmptyTracks();
    void setTrackFlag(quint64 track, int which, bool on); // 0 mono, 1 polarity, 2 solo safe
    void setMasterPan(float pan);                          // live
    void setMasterFlag(bool invert, bool on);
    void setClipProps(quint64 clip, const af2::ClipProps &props);

    int addLane(qint64 owner, int target);
    void removeLane(qint64 owner, int lane);
    void setLaneEnabled(qint64 owner, int lane, bool on);
    int addPoint(qint64 owner, int lane, double t, double v);
    void movePoint(qint64 owner, int lane, int index, double t, double v); // live
    void deletePoint(qint64 owner, int lane, int index);
    void setPointCurve(qint64 owner, int lane, int index, int curve);
    void clearLane(qint64 owner, int lane);
    int addEffectLane(qint64 owner, int slot, int param);
    void setAutomationMode(quint64 track, int mode);
    void showLanes(quint64 track, bool on);

    bool exportStems(const QString &dir, const QString &ext, int bits, QStringList *files, QString *error);
    bool bounceTrack(quint64 track, const QString &path, QString *error);
    bool mixdownToFile(bool selection, QString *error);

    // A rack (or something else outside these slots) changed the session:
    // an undo step (notifyEdited) or a live move (notifyLive).
    void notifyEdited() { edited(true); }
    void notifyLive() { Q_EMIT changed(); }

    void switchSession(int i);
    void closeSession(int i);

Q_SIGNALS:
    void changed();          // tracks, clips, routing or mixer values
    void cursorChanged(double t);
    void selectionChanged(); // time or clip selection
    void historyChanged();
    void loaded();           // a session opened, saved or made new
    void message(const QString &text);

private:
    void edited(bool did);

    Session *m_s;
    quint64 m_lastVersion = 0;
    QHash<qint64, int> m_shownLane;
    QSet<quint64> m_clipLanesShown;
    QSet<quint64> m_clipLinesHidden;
    QString m_wantStorage; // Session Properties' switch, until saved
};
