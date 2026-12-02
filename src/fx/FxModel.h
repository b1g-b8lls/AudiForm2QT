// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.
#pragma once

#include <QList>
#include <QObject>
#include <QPair>
#include <functional>
#include <QString>
#include <QStringList>

// One control of an effect (af2_bridge's FxControl, by key).
struct FxCtl {
    QString key, name, unit, group;
    double min = 0, max = 1, def = 0;
    bool log = false, toggle = false, hidden = false;
    QStringList choices;
};

// A Tube Master's own meter reading (see af2_bridge's TubeMeterInfo).
struct FxTubeReading {
    int channels = 0; // 0: never built yet
    quint32 passed = 0; // bit c: channel c passes untouched (the LFE)
    bool ms = false;    // a stereo pair running in Mid-Side
    QList<float> inputDb, grDb;
    float lufs = -120, peakDb = -120;
};

// The effect a face draws (upstream's fx_windows Fx and Env): its
// controls and values, what a change does, and what the face knows of
// where it runs. Faces read and set values by key; the window passes the
// changes on (to the rack live, or keeps them for Apply).
class FxModel : public QObject {
    Q_OBJECT
public:
    explicit FxModel(const QString &id, QObject *parent = nullptr);

    QString id() const { return m_id; }
    const QList<FxCtl> &ctls() const { return m_ctls; }
    const QList<float> &values() const { return m_vals; }

    // The index of a control by key (or name); -1 when there is none.
    int k(const QString &key) const;
    bool has(const QString &key) const { return k(key) >= 0; }
    const FxCtl *ctl(const QString &key) const;
    double get(const QString &key) const;
    bool on(const QString &key) const { return get(key) >= 0.5; }

    // A finished change (clamped), or one mid-gesture (live; a final
    // one follows on release).
    void set(const QString &key, double v) { setAt(k(key), v, true); }
    void setLive(const QString &key, double v) { setAt(k(key), v, false); }
    void setAt(int k, double v, bool final);
    // The gesture that set values live is over.
    void release(int k) { Q_EMIT edited(k, true); }
    // Every value at once (a preset): shown, then one change.
    void setAll(const QList<float> &vals);

    // Where it runs.
    void setLevels(float in, float out);
    float levelIn() const { return m_in; }
    float levelOut() const { return m_out; }
    bool hasLevels() const { return m_hasLevels; }
    void setHasLevels(bool on) { m_hasLevels = on; }
    bool playing = false;
    bool spatial = false;
    int rate = 48000;
    double tempo = 0; // the session's BPM; 0 in the Waveform editor

    // dBFS of a linear level (floored at -90).
    static double db(float v);

    // The slot's data: a loaded capture, cabinet or impulse response (the
    // window keeps it; faces show it and ask for changes).
    QString data() const { return m_data; }
    void setData(const QString &data);
    // Why the last file did not load ("" when it did).
    QString loadError() const { return m_loadError; }
    void setLoadError(const QString &e);
    // Faces ask the window: load a file (0 capture, 1 cabinet, 2 impulse
    // response; the window asks which), clear one, or turn the slot into
    // another effect, carrying values over by key.
    void requestLoad(int which) { Q_EMIT loadRequested(which); }
    void requestClear(int which) { Q_EMIT clearRequested(which); }
    void requestEffect(const QString &id, const QList<QPair<QString, double>> &carry) {
        Q_EMIT effectRequested(id, carry);
    }
    // Effect `id`'s values: its defaults, `carry` laid over by key (each
    // kept in range).
    static QList<float> valuesFor(const QString &id, const QList<QPair<QString, double>> &carry);

    // What plays now: the spectrum (dB per bin from 0 Hz to Nyquist, the
    // rate last; empty when there is none), and a Tube Master's meter.
    std::function<QList<float>()> spectrum;
    std::function<FxTubeReading()> tubeMeter;

Q_SIGNALS:
    // Value `k` changed (-1: all of them); `final` ends a gesture.
    void edited(int k, bool final);
    void levelsChanged();
    void dataChanged();
    void loadRequested(int which);
    void clearRequested(int which);
    void effectRequested(const QString &id, const QList<QPair<QString, double>> &carry);

private:
    QString m_id;
    QList<FxCtl> m_ctls;
    QList<float> m_vals;
    float m_in = 0, m_out = 0;
    bool m_hasLevels = false;
    QString m_data, m_loadError;
};
