// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.
#pragma once

#include <QDialog>

#include "Session.h"

class QButtonGroup;
class QCheckBox;
class QComboBox;
class QDoubleSpinBox;
class QLabel;
class QLineEdit;
class QPushButton;
class QSlider;
class QWidget;

// The export dialog (upstream's export.rs): Save Audio As, Save Selection
// As, Export Multitrack Mixdown and Track Stems. File name, location (the
// folders used lately) and format; for a mixdown, the whole session, the
// time selection or the selected clips; sample rate, channels, bit depth
// and dither (MP3: CBR bitrate or VBR quality), FLAC compression, and a
// loudness target with a true-peak ceiling. A line underneath says what
// will be written and about how big. Settings are remembered per format,
// apart for saving and for exporting.
class ExportDialog : public QDialog {
    Q_OBJECT
public:
    enum Purpose { SaveAs = 0, SaveSelection = 1, Mixdown = 2, Stems = 3 };

    ExportDialog(Session *session, Purpose purpose, const QString &name, const QString &folder,
                 QWidget *parent = nullptr);

    // What the dialog has chosen (for Save to write again without asking).
    af2::ExportOptions options() const;
    QString folder() const;
    QString fileName() const;
    int range() const;
    // The files it would write, and the summary line (for tests too).
    af2::ExportPlan plan() const;
    QLabel *summary() const { return m_summary; }

    void accept() override;

private:
    void load();
    void save() const;
    void loadFormat();
    void storeFormat();
    void update();
    QString key() const; // the settings group

    Session *m_session;
    Purpose m_purpose;
    QLineEdit *m_name = nullptr;
    QComboBox *m_folder;
    QComboBox *m_container;
    QButtonGroup *m_range = nullptr;
    QComboBox *m_rate, *m_channels, *m_bits;
    QCheckBox *m_dither;
    QLabel *m_bitsLabel, *m_ditherLabel, *m_modeLabel, *m_kbpsLabel, *m_qualityLabel, *m_flacLabel;
    QComboBox *m_mp3Mode, *m_kbps;
    QSlider *m_quality, *m_flac;
    QComboBox *m_loudness;
    QWidget *m_custom;
    QDoubleSpinBox *m_lufs, *m_peak;
    QLabel *m_summary;
    QPushButton *m_go;
    int m_shownContainer = -1;
    bool m_loading = false;
};
