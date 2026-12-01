// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.
#include "dialogs/EffectDialog.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QFormLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QScrollArea>
#include <QSignalBlocker>
#include <QSlider>
#include <QVBoxLayout>
#include <cmath>

#include "Project.h"
#include "Session.h"

namespace {
constexpr int kSteps = 1000;

QString qs(const rust::String &s) { return QString::fromUtf8(s.data(), static_cast<qsizetype>(s.size())); }

rust::Str rs(const QByteArray &b) { return rust::Str(b.constData(), static_cast<size_t>(b.size())); }

// Slider position (0..kSteps) for a value and back, logarithmic when asked.
double toPos(const af2::FxControl &c, double v) {
    if (c.log && c.min > 0)
        return std::log(v / c.min) / std::log(double(c.max) / c.min) * kSteps;
    return (v - c.min) / std::max(1e-9, double(c.max) - c.min) * kSteps;
}

double fromPos(const af2::FxControl &c, double p) {
    const double f = std::clamp(p / kSteps, 0.0, 1.0);
    if (c.log && c.min > 0)
        return c.min * std::pow(double(c.max) / c.min, f);
    return c.min + f * (double(c.max) - c.min);
}

int decimalsFor(const af2::FxControl &c) {
    const double span = double(c.max) - c.min;
    return span >= 1000 ? 0 : span >= 50 ? 1 : 2;
}
} // namespace

QHash<QString, QList<float>> &EffectDialog::remembered() {
    static QHash<QString, QList<float>> values;
    return values;
}

EffectDialog::EffectDialog(Session *session, const QString &effect, QWidget *parent)
    : QDialog(parent), m_session(session), m_effect(effect) {
    build();
}

EffectDialog::EffectDialog(Session *session, Project *project, int kind, quint64 id, int index, QWidget *parent)
    : QDialog(parent), m_session(session), m_project(project), m_slot(true), m_kind(kind), m_index(index), m_id(id) {
    const rust::Vec<af2::SlotInfo> slots = session->editor().rack_slots(static_cast<uint8_t>(kind), id);
    if (index >= 0 && static_cast<size_t>(index) < slots.size()) {
        m_effect = qs(slots[index].effect);
        for (float v : slots[index].values)
            m_values << v;
    }
    build();
}

void EffectDialog::build() {
    const QByteArray idb = m_effect.toUtf8();
    setWindowTitle(qs(af2::fx_name(rs(idb))));
    const rust::Vec<af2::FxControl> controls = af2::fx_controls(rs(idb));
    if (m_values.size() != static_cast<qsizetype>(controls.size())) {
        m_values = m_slot ? QList<float>() : remembered().value(m_effect);
        if (m_values.size() != static_cast<qsizetype>(controls.size())) {
            m_values.clear();
            for (const af2::FxControl &c : controls)
                m_values << c.default_value;
        }
    }
    auto *v = new QVBoxLayout(this);
    const QString desc = qs(af2::fx_description(rs(idb)));
    if (!desc.isEmpty()) {
        auto *d = new QLabel(desc, this);
        d->setWordWrap(true);
        d->setMaximumWidth(460);
        v->addWidget(d);
    }

    // Presets: Default, then the effect's own.
    const rust::Vec<af2::FxPreset> presets = af2::fx_presets(rs(idb));
    auto *presetRow = new QHBoxLayout;
    presetRow->addWidget(new QLabel(tr("Preset"), this));
    auto *presetBox = new QComboBox(this);
    presetBox->setObjectName("EffectPresets");
    presetBox->addItem(tr("Default"));
    for (const af2::FxPreset &p : presets)
        presetBox->addItem(qs(p.name));
    presetRow->addWidget(presetBox, 1);
    v->addLayout(presetRow);
    connect(presetBox, &QComboBox::activated, this, [this](int i) {
        const QByteArray b = m_effect.toUtf8();
        QList<float> vals;
        if (i == 0) {
            for (const af2::FxControl &c : af2::fx_controls(rs(b)))
                vals << c.default_value;
        } else {
            const rust::Vec<af2::FxPreset> ps = af2::fx_presets(rs(b));
            if (static_cast<size_t>(i - 1) < ps.size())
                for (float x : ps[i - 1].values)
                    vals << x;
        }
        if (vals.size() == m_values.size()) {
            if (m_slot)
                m_project->beginLive();
            setValues(vals);
            for (int k = 0; k < vals.size(); ++k)
                changed(k, vals[k], false);
            if (m_slot)
                m_project->endGesture(tr("Effect preset"));
        }
    });
    if (presets.empty())
        presetBox->setEnabled(false);

    // The controls, under their headings.
    auto *scroll = new QScrollArea(this);
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    auto *inner = new QWidget(scroll);
    auto *iv = new QVBoxLayout(inner);
    QHash<QString, QFormLayout *> groups;
    auto formFor = [&](const QString &g) {
        if (QFormLayout *f = groups.value(g))
            return f;
        QFormLayout *f;
        if (g.isEmpty()) {
            auto *w = new QWidget(inner);
            f = new QFormLayout(w);
            f->setContentsMargins(0, 0, 0, 0);
            iv->addWidget(w);
        } else {
            auto *box = new QGroupBox(g, inner);
            f = new QFormLayout(box);
            iv->addWidget(box);
        }
        groups.insert(g, f);
        return f;
    };
    m_setters.clear();
    for (size_t k = 0; k < controls.size(); ++k) {
        const af2::FxControl c = controls[k];
        const int ki = static_cast<int>(k);
        if (c.hidden) {
            m_setters << [](float) {};
            continue;
        }
        QFormLayout *f = formFor(qs(c.group));
        const QString label = qs(c.name);
        if (c.toggle) {
            auto *box = new QCheckBox(inner);
            box->setChecked(m_values[ki] >= 0.5f);
            connect(box, &QCheckBox::toggled, this, [this, ki](bool on) { changed(ki, on ? 1.0f : 0.0f, true); });
            m_setters << [box](float x) {
                const QSignalBlocker b(box);
                box->setChecked(x >= 0.5f);
            };
            f->addRow(label, box);
        } else if (!c.choices.empty()) {
            auto *combo = new QComboBox(inner);
            for (const rust::String &ch : c.choices)
                combo->addItem(qs(ch));
            combo->setCurrentIndex(std::clamp(static_cast<int>(std::lround(m_values[ki] - c.min)), 0,
                                              combo->count() - 1));
            connect(combo, &QComboBox::activated, this,
                    [this, ki, c](int i) { changed(ki, std::min(c.min + float(i), c.max), true); });
            m_setters << [combo, c](float x) {
                const QSignalBlocker b(combo);
                combo->setCurrentIndex(std::clamp(static_cast<int>(std::lround(x - c.min)), 0, combo->count() - 1));
            };
            f->addRow(label, combo);
        } else {
            auto *row = new QWidget(inner);
            auto *h = new QHBoxLayout(row);
            h->setContentsMargins(0, 0, 0, 0);
            auto *slider = new QSlider(Qt::Horizontal, row);
            slider->setRange(0, kSteps);
            slider->setMinimumWidth(180);
            auto *spin = new QDoubleSpinBox(row);
            spin->setRange(c.min, c.max);
            spin->setDecimals(decimalsFor(c));
            spin->setSuffix(c.unit.empty() ? QString() : QStringLiteral(" ") + qs(c.unit));
            spin->setKeyboardTracking(false);
            spin->setMinimumWidth(96);
            h->addWidget(slider, 1);
            h->addWidget(spin);
            auto show = [slider, spin, c](float x) {
                const QSignalBlocker b1(slider), b2(spin);
                slider->setValue(static_cast<int>(std::lround(toPos(c, x))));
                spin->setValue(x);
            };
            show(m_values[ki]);
            connect(slider, &QSlider::valueChanged, this, [this, ki, c, spin, slider](int p) {
                const float x = static_cast<float>(fromPos(c, p));
                {
                    const QSignalBlocker b(spin);
                    spin->setValue(x);
                }
                changed(ki, x, !slider->isSliderDown());
            });
            connect(slider, &QSlider::sliderReleased, this, [this, ki] { changed(ki, m_values[ki], true); });
            connect(spin, &QDoubleSpinBox::valueChanged, this, [this, ki, c, slider](double x) {
                {
                    const QSignalBlocker b(slider);
                    slider->setValue(static_cast<int>(std::lround(toPos(c, x))));
                }
                changed(ki, static_cast<float>(x), true);
            });
            // Double-click the label: back to the default.
            auto *lab = new QLabel(label, inner);
            lab->setToolTip(tr("Default: %1 %2").arg(c.default_value).arg(qs(c.unit)));
            m_setters << show;
            f->addRow(lab, row);
        }
    }
    if (controls.empty())
        iv->addWidget(new QLabel(tr("This effect has no settings."), inner));
    iv->addStretch(1);
    scroll->setWidget(inner);
    scroll->setMinimumSize(480, std::min(520, 80 + 34 * static_cast<int>(controls.size())));
    v->addWidget(scroll, 1);

    auto *buttons = new QHBoxLayout;
    if (!m_slot) {
        auto *preview = new QPushButton(tr("▶ Preview"), this);
        preview->setToolTip(tr("Play the selection (its first 30 seconds) as the effect would make it"));
        connect(preview, &QPushButton::clicked, this, [this] {
            if (m_session->isPlaying())
                m_session->stop();
            else
                m_session->previewEffect(m_effect, m_values);
        });
        connect(m_session, &Session::playingChanged, preview,
                [preview](bool on) { preview->setText(on ? tr("■ Stop") : tr("▶ Preview")); });
        buttons->addWidget(preview);
    }
    buttons->addStretch(1);
    if (!m_slot) {
        auto *apply = new QPushButton(tr("Apply"), this);
        apply->setObjectName("ApplyEffect");
        apply->setDefault(true);
        apply->setToolTip(tr("Change the selection (the whole file without one)"));
        connect(apply, &QPushButton::clicked, this, [this] {
            remembered().insert(m_effect, m_values);
            if (m_session->isPlaying())
                m_session->stop();
            if (m_session->applyEffect(m_effect, m_values))
                accept();
        });
        buttons->addWidget(apply);
    }
    auto *close = new QPushButton(tr("Close"), this);
    connect(close, &QPushButton::clicked, this, &QDialog::reject);
    buttons->addWidget(close);
    v->addLayout(buttons);
}

void EffectDialog::setValues(const QList<float> &vals) {
    m_values = vals;
    for (int k = 0; k < m_values.size() && k < m_setters.size(); ++k)
        m_setters[k](m_values[k]);
}

void EffectDialog::changed(int k, float v, bool final) {
    if (k < 0 || k >= m_values.size())
        return;
    m_values[k] = v;
    if (!m_slot) {
        remembered().insert(m_effect, m_values);
        return;
    }
    // Slot mode: to the rack (and the playing mix) now; a gesture is one
    // undo step for a session rack.
    const bool session = m_kind != 3;
    if (session && !m_gesture) {
        m_project->beginLive();
        m_gesture = true;
    }
    rust::Vec<float> vals;
    for (float x : m_values)
        vals.push_back(x);
    m_session->editor().rack_set_values(static_cast<uint8_t>(m_kind), m_id, static_cast<uint32_t>(m_index),
                                        rust::Slice<const float>(vals.data(), vals.size()));
    if (session)
        m_project->notifyLive();
    else
        m_session->fileRackEdited();
    if (final && m_gesture) {
        m_gesture = false;
        m_project->endGesture(tr("Effect settings"));
    }
}
