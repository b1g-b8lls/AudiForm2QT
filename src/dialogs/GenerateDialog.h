// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.
#pragma once

#include <QDialog>
#include <QJsonObject>
#include <QList>
#include <array>

class Fader;
class QAbstractButton;
class QButtonGroup;
class QCheckBox;
class QComboBox;
class QDoubleSpinBox;
class QHBoxLayout;
class QLineEdit;
class QPushButton;
class QVBoxLayout;
class Session;

// Generate Noise's settings (upstream's NoiseUi; the same JSON keys, so
// presets move between the two programs).
struct NoiseSettings {
    int color = 1; // White, Pink, Brown, Grey, Blue, Violet
    int style = 1; // Spatial stereo, Independent, Mono, Inverse
    double delayMs = 5.0;
    double intensity = -20.0; // RMS dBFS
    double dc = 0.0;
    double secs = 5.0;
    QJsonObject toJson() const;
    static NoiseSettings fromJson(const QJsonObject &o);
    bool operator==(const NoiseSettings &) const = default;
};

// One end of Generate Tones' settings (upstream's ToneSetUi).
struct ToneSetSettings {
    struct Component {
        bool on = false;
        double db = -12.0;
        double mult = 1.0;
        bool operator==(const Component &) const = default;
    };
    double base = 440.0;
    double modDepth = 0.0;
    double modRate = 0.0;
    std::array<Component, 5> comps;
    double volume = -6.0;
    ToneSetSettings();
    QJsonObject toJson() const;
    static ToneSetSettings fromJson(const QJsonObject &o);
    bool operator==(const ToneSetSettings &) const = default;
};

// Generate Tones' settings (upstream's ToneUi).
struct ToneSettings {
    ToneSetSettings start, end;
    bool sweep = false;
    int wave = 0; // Sine, Triangle, Square, Saw, Inverse Saw
    double shape = 50.0;
    double dc = 0.0;
    double phase = 0.0;
    double channelPhase = 0.0;
    double secs = 5.0;
    QJsonObject toJson() const;
    static ToneSettings fromJson(const QJsonObject &o);
    bool operator==(const ToneSettings &) const = default;
};

// What the two generator windows share (upstream's footer and presets
// row): presets (built-in and saved), a duration, Replace / Insert /
// Overlap, which channels to write, Preview (plays the result without
// touching the file) and OK. Non-modal; closing keeps the settings for
// next time.
class GenerateDialog : public QDialog {
    Q_OBJECT
public:
    GenerateDialog(Session *session, const QString &kind, QWidget *parent = nullptr);

    // The settings as JSON (for presets and tests).
    virtual QJsonObject settingsJson() const = 0;
    virtual void setSettingsJson(const QJsonObject &o) = 0;
    // OK: generates into the file (for tests too).
    void accept() override;

protected:
    // Builds the window around `body`.
    void finish(QWidget *body);
    virtual double secs() const = 0;
    virtual void setSecs(double s) = 0;
    virtual void preview(double secs) = 0;
    virtual void generate(double secs, int place, const QList<bool> &keep) = 0;
    // The built-in presets: (name, settings).
    virtual QList<QPair<QString, QJsonObject>> builtins() const = 0;
    // Settings changed in the window: the presets row and footer follow.
    void settingsEdited();
    void showEvent(QShowEvent *) override;

    Session *m_session;

private:
    QString presetsDir() const;
    QStringList savedPresets() const;
    void refreshPresets();
    void refreshChannels();

    QString m_kind;
    QComboBox *m_presets = nullptr;
    QLineEdit *m_presetName = nullptr;
    QPushButton *m_deletePreset = nullptr;
    QDoubleSpinBox *m_secs = nullptr;
    QPushButton *m_fromSelection = nullptr;
    QButtonGroup *m_place = nullptr;
    QHBoxLayout *m_channelRow = nullptr;
    QList<QCheckBox *> m_channels;
    QPushButton *m_preview = nullptr;
    bool m_loading = false;
};

class NoiseDialog : public GenerateDialog {
    Q_OBJECT
public:
    explicit NoiseDialog(Session *session, QWidget *parent = nullptr);
    QJsonObject settingsJson() const override { return m_s.toJson(); }
    void setSettingsJson(const QJsonObject &o) override;

protected:
    double secs() const override { return m_s.secs; }
    void setSecs(double s) override { m_s.secs = s; }
    void preview(double secs) override;
    void generate(double secs, int place, const QList<bool> &keep) override;
    QList<QPair<QString, QJsonObject>> builtins() const override;

private:
    void load();
    NoiseSettings m_s;
    QButtonGroup *m_color = nullptr;
    QButtonGroup *m_style = nullptr;
    QDoubleSpinBox *m_delay = nullptr;
    Fader *m_intensity = nullptr;
    Fader *m_dc = nullptr;
    QWidget *m_graph = nullptr;
};

class TonesDialog : public GenerateDialog {
    Q_OBJECT
public:
    explicit TonesDialog(Session *session, QWidget *parent = nullptr);
    QJsonObject settingsJson() const override { return m_s.toJson(); }
    void setSettingsJson(const QJsonObject &o) override;
    const ToneSettings &settings() const { return m_s; }

protected:
    double secs() const override { return m_s.secs; }
    void setSecs(double s) override { m_s.secs = s; }
    void preview(double secs) override;
    void generate(double secs, int place, const QList<bool> &keep) override;
    QList<QPair<QString, QJsonObject>> builtins() const override;

private:
    ToneSetSettings &editing();
    void load();
    ToneSettings m_s;
    bool m_editingEnd = false;
    QCheckBox *m_sweep = nullptr;
    QButtonGroup *m_end = nullptr;
    QPushButton *m_copyStart = nullptr;
    QDoubleSpinBox *m_base = nullptr, *m_modDepth = nullptr, *m_modRate = nullptr;
    QButtonGroup *m_wave = nullptr;
    QDoubleSpinBox *m_shape = nullptr;
    QWidget *m_wavePreview = nullptr;
    struct CompWidgets {
        QCheckBox *on;
        Fader *db;
        QDoubleSpinBox *hz;
        QDoubleSpinBox *mult;
    };
    std::array<CompWidgets, 5> m_comps{};
    Fader *m_volume = nullptr;
    QDoubleSpinBox *m_dc = nullptr, *m_phase = nullptr, *m_channelPhase = nullptr;
};
