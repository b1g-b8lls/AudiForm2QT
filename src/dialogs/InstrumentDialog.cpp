// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.
#include "dialogs/InstrumentDialog.h"

#include "Project.h"
#include "Session.h"
#include "rust/cxx.h"
#include "af2_bridge_cxx/lib.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QDoubleSpinBox>
#include <QGridLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QScrollArea>
#include <QSlider>
#include <QSpinBox>
#include <QVBoxLayout>

#include <cmath>

namespace {
QString qs(const rust::String &s) { return QString::fromUtf8(s.data(), static_cast<qsizetype>(s.size())); }
struct Utf8 {
    QByteArray b;
    explicit Utf8(const QString &s) : b(s.toUtf8()) {}
    operator rust::Str() const { return rust::Str(b.constData(), static_cast<size_t>(b.size())); }
};
constexpr int kSteps = 1000;
double toPos(double v, double lo, double hi, bool log) {
    if (log && lo > 0)
        return std::log(v / lo) / std::log(hi / lo) * kSteps;
    return (v - lo) / (hi - lo) * kSteps;
}
double fromPos(int p, double lo, double hi, bool log) {
    const double f = p / double(kSteps);
    return log && lo > 0 ? lo * std::pow(hi / lo, f) : lo + f * (hi - lo);
}
} // namespace

InstrumentDialog::InstrumentDialog(Project *project, quint64 track, QWidget *parent)
    : QDialog(parent), m_project(project), m_track(track) {
    af2::Editor &ed = project->session()->editor();
    QString name;
    for (const MtTrack &t : project->tracks())
        if (t.id == track)
            name = t.name;
    setWindowTitle(tr("Instrument: %1").arg(name));
    auto *inner = new QWidget(this);
    auto *iv = new QVBoxLayout(inner);
    const rust::Vec<int32_t> inst = ed.mt_instrument(track);
    const bool drums = inst.size() == 2 && inst[1] >= 0;
    if (drums) {
        // A drum kit: each part's level and tuning.
        auto *box = new QGroupBox(tr("Drum kit"), inner);
        auto *g = new QGridLayout(box);
        g->addWidget(new QLabel(tr("Level"), box), 0, 1);
        g->addWidget(new QLabel(tr("Tuning"), box), 0, 2);
        int part = 0;
        for (const rust::String &p : af2::drum_parts()) {
            const rust::Vec<float> v = ed.mt_drum_part(track, static_cast<uint32_t>(part));
            auto *level = new QDoubleSpinBox(box);
            level->setRange(-24, 12);
            level->setSuffix(tr(" dB"));
            level->setDecimals(1);
            level->setValue(v[0]);
            level->setObjectName(QStringLiteral("DrumLevel%1").arg(part));
            auto *tune = new QDoubleSpinBox(box);
            tune->setRange(-12, 12);
            tune->setSuffix(tr(" st"));
            tune->setDecimals(1);
            tune->setValue(v[1]);
            auto apply = [this, part, level, tune] {
                editDrum(part, static_cast<float>(level->value()), static_cast<float>(tune->value()), true);
            };
            connect(level, &QDoubleSpinBox::valueChanged, this, apply);
            connect(tune, &QDoubleSpinBox::valueChanged, this, apply);
            g->addWidget(new QLabel(qs(p), box), part + 1, 0);
            g->addWidget(level, part + 1, 1);
            g->addWidget(tune, part + 1, 2);
            ++part;
        }
        iv->addWidget(box);
        iv->addWidget(new QLabel(tr("The synth's settings below are kept for when the track goes back to it."), inner));
    }
    // The synth, section by section.
    QHash<QString, QGridLayout *> sections;
    for (const af2::SynthParam &p : af2::synth_params()) {
        const QString sec = qs(p.section), key = qs(p.key), label = qs(p.label);
        QGridLayout *g = sections.value(sec);
        if (!g) {
            auto *box = new QGroupBox(sec, inner);
            g = new QGridLayout(box);
            g->setColumnStretch(1, 1);
            sections.insert(sec, g);
            iv->addWidget(box);
        }
        const int row = g->rowCount();
        const QString cur = qs(ed.mt_synth_get(track, Utf8(key)));
        g->addWidget(new QLabel(label, g->parentWidget()), row, 0);
        switch (p.kind) {
        case 0: {
            auto *slider = new QSlider(Qt::Horizontal, g->parentWidget());
            slider->setRange(0, kSteps);
            auto *spin = new QDoubleSpinBox(g->parentWidget());
            spin->setObjectName(QStringLiteral("Synth_") + key);
            spin->setRange(p.min, p.max);
            spin->setDecimals(p.max - p.min >= 100 ? 0 : p.max - p.min >= 10 ? 1 : 3);
            spin->setKeyboardTracking(false);
            const double lo = p.min, hi = p.max;
            const bool log = p.log;
            auto show = [slider, spin, lo, hi, log](const QString &t) {
                const QSignalBlocker b1(slider), b2(spin);
                const double v = t.toDouble();
                slider->setValue(static_cast<int>(std::lround(toPos(v, lo, hi, log))));
                spin->setValue(v);
            };
            show(cur);
            m_show.insert(key, show);
            connect(slider, &QSlider::valueChanged, this, [this, key, slider, spin, lo, hi, log](int pos) {
                const double v = fromPos(pos, lo, hi, log);
                {
                    const QSignalBlocker b(spin);
                    spin->setValue(v);
                }
                edit(key, QString::number(v, 'g', 8), !slider->isSliderDown());
            });
            connect(slider, &QSlider::sliderReleased, this, [this, key, spin] {
                edit(key, QString::number(spin->value(), 'g', 8), true);
            });
            connect(spin, &QDoubleSpinBox::valueChanged, this, [this, key, slider, lo, hi, log](double v) {
                {
                    const QSignalBlocker b(slider);
                    slider->setValue(static_cast<int>(std::lround(toPos(v, lo, hi, log))));
                }
                edit(key, QString::number(v, 'g', 8), true);
            });
            g->addWidget(slider, row, 1);
            g->addWidget(spin, row, 2);
            break;
        }
        case 1: {
            auto *spin = new QSpinBox(g->parentWidget());
            spin->setObjectName(QStringLiteral("Synth_") + key);
            spin->setRange(static_cast<int>(p.min), static_cast<int>(p.max));
            spin->setValue(cur.toInt());
            m_show.insert(key, [spin](const QString &t) {
                const QSignalBlocker b(spin);
                spin->setValue(t.toInt());
            });
            connect(spin, &QSpinBox::valueChanged, this, [this, key](int v) { edit(key, QString::number(v), true); });
            g->addWidget(spin, row, 2);
            break;
        }
        case 2: {
            auto *combo = new QComboBox(g->parentWidget());
            combo->setObjectName(QStringLiteral("Synth_") + key);
            for (const rust::String &c : p.choices) {
                const QString v = qs(c);
                combo->addItem(v.isEmpty() ? tr("Off") : v, v);
            }
            combo->setCurrentIndex(std::max(0, combo->findData(cur)));
            m_show.insert(key, [combo](const QString &t) {
                const QSignalBlocker b(combo);
                combo->setCurrentIndex(std::max(0, combo->findData(t)));
            });
            connect(combo, &QComboBox::currentIndexChanged, this,
                    [this, key, combo] { edit(key, combo->currentData().toString(), true); });
            g->addWidget(combo, row, 1, 1, 2);
            break;
        }
        default: {
            auto *check = new QCheckBox(g->parentWidget());
            check->setObjectName(QStringLiteral("Synth_") + key);
            check->setChecked(cur == QLatin1String("true"));
            m_show.insert(key, [check](const QString &t) {
                const QSignalBlocker b(check);
                check->setChecked(t == QLatin1String("true"));
            });
            connect(check, &QCheckBox::toggled, this, [this, key](bool on) { edit(key, on ? "true" : "false", true); });
            g->addWidget(check, row, 1);
        }
        }
    }
    iv->addStretch();
    auto *scroll = new QScrollArea(this);
    scroll->setWidgetResizable(true);
    scroll->setWidget(inner);
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Close, this);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::accept);
    auto *v = new QVBoxLayout(this);
    v->addWidget(scroll, 1);
    v->addWidget(buttons);
    resize(520, 640);
}

void InstrumentDialog::edit(const QString &key, const QString &value, bool final) {
    af2::Editor &ed = m_project->session()->editor();
    if (!m_gesture) {
        ed.mt_begin_live();
        m_gesture = true;
    }
    ed.mt_synth_set(m_track, Utf8(key), Utf8(value));
    m_project->notifyLive();
    if (final) {
        m_gesture = false;
        if (ed.mt_end_drag("Synth settings"))
            m_project->notifyEdited();
    }
}

void InstrumentDialog::editDrum(int part, float level, float tune, bool final) {
    af2::Editor &ed = m_project->session()->editor();
    if (!m_gesture) {
        ed.mt_begin_live();
        m_gesture = true;
    }
    ed.mt_set_drum_part(m_track, static_cast<uint32_t>(part), level, tune);
    if (final) {
        m_gesture = false;
        if (ed.mt_end_drag("Drum kit settings"))
            m_project->notifyEdited();
    }
}

void InstrumentDialog::setControl(const QString &key, const QString &value) {
    edit(key, value, true);
    const rust::String now = m_project->session()->editor().mt_synth_get(m_track, Utf8(key));
    if (auto f = m_show.value(key))
        f(qs(now));
}
