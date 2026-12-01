// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.
#include "dialogs/EffectDialog.h"

#include "widgets/EqGraph.h"
#include "MainWindow.h"

#include <QApplication>

#include <QCheckBox>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QFormLayout>
#include <QMessageBox>
#include <QFileDialog>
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
        m_data = qs(session->editor().rack_slot_data(static_cast<uint8_t>(kind), id, static_cast<uint32_t>(index)));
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
    // The response curve (Parametric EQ with its band nodes; the filters).
    {
        std::vector<float> v(m_values.begin(), m_values.end());
        const double probe = 1000.0;
        if (!af2::fx_response(rs(idb), rust::Slice<const float>(v.data(), v.size()), 48000,
                              rust::Slice<const double>(&probe, 1))
                 .empty()) {
            m_graph = new EqGraph(
                m_effect, m_session->isLoaded() ? m_session->rate() : 48000, [this] { return m_values; },
                [this](int k, float x, bool final) {
                    changed(k, x, final);
                    if (k >= 0 && k < m_setters.size())
                        m_setters[k](x);
                },
                this);
            static_cast<QVBoxLayout *>(layout())->addWidget(m_graph);
        }
    }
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
    // Effects that play a file: the Amp Model's capture and cabinet, the
    // Convolution Reverb's impulse response.
    const uint8_t fileKind = af2::fx_data_kind(rs(idb));
    if (fileKind) {
        auto *box = new QGroupBox(fileKind == 1 ? tr("Capture and cabinet") : tr("Impulse response"), inner);
        auto *bv = new QVBoxLayout(box);
        m_fileLabel = new QLabel(box);
        m_fileLabel->setObjectName("EffectFile");
        m_fileLabel->setWordWrap(true);
        bv->addWidget(m_fileLabel);
        auto *row = new QHBoxLayout;
        auto button = [&](const QString &text, std::function<void()> f) {
            auto *b = new QPushButton(text, box);
            connect(b, &QPushButton::clicked, this, std::move(f));
            row->addWidget(b);
        };
        if (fileKind == 1) {
            button(tr("Load Capture…"), [this] { loadFile(0); });
            button(tr("Load Cabinet…"), [this] { loadFile(1); });
            button(tr("No Cabinet"), [this] {
                const QByteArray p = m_data.toUtf8();
                setData(qs(af2::fx_data_clear(rs(p), 1)));
            });
        } else {
            button(tr("Load Impulse Response…"), [this] { loadFile(2); });
            button(tr("Built-in Room"), [this] { setData(QString()); });
        }
        row->addStretch();
        bv->addLayout(row);
        iv->addWidget(box);
        setData(m_data);
    }
    if (controls.empty() && !fileKind)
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
                m_session->previewEffect(m_effect, m_values, m_data);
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
            if (m_session->applyEffect(m_effect, m_values, m_data))
                accept();
        });
        buttons->addWidget(apply);
    }
    // ☆: a favorite, on the Favorites bar and menu.
    auto *fav = new QPushButton(this);
    fav->setObjectName("EffectFavorite");
    fav->setCheckable(true);
    fav->setFlat(true);
    for (QWidget *w : QApplication::topLevelWidgets())
        if (auto *mw = qobject_cast<MainWindow *>(w))
            fav->setChecked(mw->favorites().contains(m_effect));
    auto showFav = [fav](bool on) {
        fav->setText(on ? QStringLiteral("★") : QStringLiteral("☆"));
        fav->setToolTip(on ? tr("A favorite: on the Favorites bar and menu (click to remove)") : tr("Add to Favorites"));
    };
    showFav(fav->isChecked());
    connect(fav, &QPushButton::toggled, this, [this, showFav](bool on) {
        showFav(on);
        for (QWidget *w : QApplication::topLevelWidgets())
            if (auto *mw = qobject_cast<MainWindow *>(w))
                mw->setFavorite(m_effect, on);
    });
    buttons->insertWidget(0, fav);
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
    if (m_graph)
        m_graph->update();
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

void EffectDialog::setData(const QString &data) {
    const bool changed = data != m_data;
    m_data = data;
    if (m_fileLabel) {
        const QByteArray id = m_effect.toUtf8(), d = m_data.toUtf8();
        const QString text = qs(af2::fx_data_summary(rs(id), rs(d)));
        m_fileLabel->setText(text.isEmpty() ? tr("Nothing loaded.") : text);
    }
    if (changed && m_slot) {
        const QByteArray d = m_data.toUtf8();
        if (m_session->editor().rack_set_slot_data(static_cast<uint8_t>(m_kind), m_id, static_cast<uint32_t>(m_index), rs(d)) &&
            m_project && m_kind != 3)
            m_project->notifyEdited();
        else if (m_kind == 3)
            Q_EMIT m_session->fileRackChanged();
    }
}

bool EffectDialog::loadFilePath(int which, const QString &path, QString *error) {
    try {
        const QByteArray prev = m_data.toUtf8(), p = path.toUtf8();
        setData(qs(af2::fx_data_load(rs(prev), static_cast<uint8_t>(which), rs(p))));
        return true;
    } catch (const rust::Error &e) {
        if (error)
            *error = QString::fromUtf8(e.what());
        return false;
    }
}

void EffectDialog::loadFile(int which) {
    const QString filter = which == 0 ? tr("Neural amp captures (*.nam)")
                                      : tr("Audio files (*.wav *.flac *.aif *.aiff *.mp3 *.ogg *.m4a)");
    const QString path = QFileDialog::getOpenFileName(this, which == 0 ? tr("Load Capture") : tr("Load Impulse Response"),
                                                      QString(), filter);
    if (path.isEmpty())
        return;
    QString error;
    if (!loadFilePath(which, path, &error))
        QMessageBox::warning(this, windowTitle(), error);
}
