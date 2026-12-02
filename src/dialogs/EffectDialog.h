// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.
#pragma once

#include <QDialog>
#include <QHash>
#include <QList>
#include <QPair>
#include <functional>

class FxModel;
class Project;
class QComboBox;
class QLabel;
class Session;

// An effect's window (upstream's effect windows): the presets row
// (Default, the effect's own, yours; ◀ ▶; Save…), then the effect's face
// (fx/FxFaces: its own panel, or the dial columns).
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

    QList<float> values() const;
    void setValues(const QList<float> &v);
    QString effect() const { return m_effect; }
    FxModel *model() const { return m_model; }

    // The values last used with each effect (Apply mode remembers them).
    static QHash<QString, QList<float>> &remembered();

    QString data() const { return m_data; }
    // Loads a file into the effect (tests; the buttons ask for one).
    bool loadFilePath(int which, const QString &path, QString *error = nullptr);

protected:
    bool eventFilter(QObject *o, QEvent *e) override;

private:
    void build(const QList<float> &start);
    void changed(int k, bool final);
    void loadFile(int which);
    // The window (and, for a rack's slot, the slot) becomes effect `id`.
    void switchEffect(const QString &id, const QList<QPair<QString, double>> &carry);
    void setData(const QString &data);
    // Presets.
    void fillPresets();
    void pickPreset(int item);
    void syncPresetShown();
    void savePreset();
    QStringList savedPresets() const;

    Session *m_session;
    Project *m_project = nullptr;
    QString m_effect;
    bool m_slot = false;
    int m_kind = 0, m_index = 0;
    quint64 m_id = 0;
    FxModel *m_model = nullptr;
    bool m_gesture = false;
    QString m_data; // the capture or impulse response loaded
    QLabel *m_fileLabel = nullptr;
    class EqGraph *m_graph = nullptr;
    QComboBox *m_presets = nullptr;
    QString m_loadedName;       // the preset last loaded
    QList<float> m_loadedVals;  // and its values, to tell "(edited)"
    bool m_settingPreset = false;
    QWidget *m_face = nullptr;
    std::function<void()> m_fitFace;
    bool m_faceOwnsData = false;
};
