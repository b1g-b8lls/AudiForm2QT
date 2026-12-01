// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.
#pragma once

#include <QDialog>
#include <QHash>
#include <QList>
#include <functional>

class Project;
class QComboBox;
class QLabel;
class Session;

// An effect's window, built from its controls (upstream's effect windows
// and Inspector): numbers as a slider and a box (logarithmic where the
// effect says so), choices as a list, switches as a tick box, grouped
// under their headings; the effect's own presets at the top.
//
// Apply mode (the Waveform editor's Effects menu): Preview plays the
// selection as it would sound, Apply changes it (one undo step); the
// values are remembered for next time. Slot mode (a rack's effect): every
// change goes to the rack, and the playing mix, at once (one undo step
// per gesture).
class EffectDialog : public QDialog {
    Q_OBJECT
public:
    // Apply mode.
    EffectDialog(Session *session, const QString &effect, QWidget *parent = nullptr);
    // Slot mode: slot `index` of rack (`kind`, `id`) (see af2_bridge).
    EffectDialog(Session *session, Project *project, int kind, quint64 id, int index, QWidget *parent = nullptr);

    QList<float> values() const { return m_values; }
    void setValues(const QList<float> &v);
    QString effect() const { return m_effect; }

    // The values last used with each effect (Apply mode remembers them).
    static QHash<QString, QList<float>> &remembered();

private:
    void build();
    void changed(int k, float v, bool final);

    Session *m_session;
    Project *m_project = nullptr;
    QString m_effect;
    bool m_slot = false;
    int m_kind = 0, m_index = 0;
    quint64 m_id = 0;
    QList<float> m_values;
    QList<std::function<void(float)>> m_setters; // show a value in its control
    bool m_loading = false;
    QString m_data; // the capture or impulse response loaded (Apply mode)
    QLabel *m_fileLabel = nullptr;
    class EqGraph *m_graph = nullptr;
    void loadFile(int which);
    void setData(const QString &data);

public:
    QString data() const { return m_data; }
    // Loads a file into the effect (tests; the buttons ask for one).
    bool loadFilePath(int which, const QString &path, QString *error = nullptr);
    bool m_gesture = false;
};
