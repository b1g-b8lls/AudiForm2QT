// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.
// Adapted from AudiForm 2's app/src/inspector.rs (and the spot controls
// of app/src/space.rs), © The Audiform2 contributors, GPL-3.0-or-later.
#pragma once

#include <QSet>
#include <QStringList> // --- p2-sess // --- end p2-sess
#include <QWidget>
#include <functional>
#include <memory>

class Project;
class QLabel;
class QSlider;
class QVBoxLayout;

// The Inspector (a dock panel, Window > Inspector in upstream; View here):
// everything about the selected track (its name, level and pan, mono,
// polarity and solo safe, automation mode, output, sends, its place in a
// 3D Space session, its MIDI instrument: the built-in synth's main
// controls, AF2 Drums, a SoundFont's file, preset and level) and how many
// effects its rack holds; with no track selected, the master's level and
// rack. Changes are heard at once; each drag is one undo step.
class Inspector : public QWidget {
    Q_OBJECT
public:
    explicit Inspector(Project *project, QWidget *parent = nullptr);

    // The track shown (0: the master).
    quint64 track() const { return m_track; }

Q_SIGNALS:
    // Open Rack: the Effects panel on the track's rack (0) or the master's (1).
    void rackRequested(int kind);

private:
    // A slider with its name and value, as upstream's Slider widget.
    struct Row {
        QWidget *w = nullptr;
        QSlider *slider = nullptr;
        QLabel *value = nullptr;
        double lo = 0, hi = 1;
        bool log = false;
        std::function<QString(double)> text;
        double at(int pos) const;
        int pos(double v) const;
        void set(double v);
    };

    void refresh();
    void rebuild();
    QString signature() const;
    void buildMaster();
    // --- p2-sess: FILE INFO (upstream's file_info): in the Waveform view,
    // the open file's tags and the markers found in it, read once per file.
    void buildFileInfo();
    QString m_infoKey;
    QStringList m_infoRows; // label, value in turn
    int m_infoCues = 0, m_infoRanges = 0, m_infoChapters = 0;
    // --- end p2-sess
    void buildTrack();
    void buildSends(QVBoxLayout *box);
    void buildSpace(QVBoxLayout *box);
    void buildInstrument(QVBoxLayout *box);
    void buildSynth(QVBoxLayout *box);
    void rackLink(int kind);
    // A slider row: `set` live within one gesture per drag, named `label`.
    Row *slider(QVBoxLayout *box, const QString &name, double lo, double hi, bool log,
                std::function<QString(double)> text, std::function<double()> get,
                std::function<void(double)> set, const QString &label, const QString &tip = {});
    // A section that folds (open state kept by `key`).
    QVBoxLayout *section(QVBoxLayout *box, const QString &key, const QString &title, bool open = false);

    Project *m_project;
    QWidget *m_body;
    QVBoxLayout *m_box;
    quint64 m_track = 0;
    QString m_sig;
    bool m_gesture = false;
    QSet<QString> m_open, m_closed;
    QList<std::function<void()>> m_updaters;
    QList<std::shared_ptr<Row>> m_rows;
};
