// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.
// Adapted from AudiForm 2's app/src/generate_ui.rs (settings, presets,
// the windows' layout), © The Audiform2 contributors, GPL-3.0-or-later.
#include "dialogs/GenerateDialog.h"

#include <QButtonGroup>
#include <QCheckBox>
#include <QComboBox>
#include <QDir>
#include <QDoubleSpinBox>
#include <QFile>
#include <QFormLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QJsonArray>
#include <QJsonDocument>
#include <QLabel>
#include <QLineEdit>
#include <QPainter>
#include <QPainterPath>
#include <QPushButton>
#include <QRegularExpression>
#include <QSignalBlocker>
#include <QSlider>
#include <QStandardPaths>
#include <QToolButton>
#include <QVBoxLayout>
#include <cmath>
#include <functional>
#include <vector>

#include "Session.h"

namespace {
QString toQString(const rust::String &s) { return QString::fromUtf8(s.data(), static_cast<qsizetype>(s.size())); }

QStringList names(const rust::Vec<rust::String> &v) {
    QStringList out;
    for (const rust::String &s : v)
        out << toQString(s);
    return out;
}

// A row of checkable buttons, one chosen (upstream's segmented control).
QButtonGroup *segmented(QWidget *parent, QHBoxLayout *row, const QStringList &labels,
                        const QStringList &tips = {}) {
    auto *group = new QButtonGroup(parent);
    group->setExclusive(true);
    for (int i = 0; i < labels.size(); ++i) {
        auto *b = new QToolButton(parent);
        b->setText(labels[i]);
        b->setCheckable(true);
        if (i < tips.size())
            b->setToolTip(tips[i]);
        group->addButton(b, i);
        row->addWidget(b);
    }
    row->addStretch(1);
    return group;
}

QDoubleSpinBox *spin(QWidget *parent, double lo, double hi, int decimals, const QString &suffix, double step = 1.0) {
    auto *s = new QDoubleSpinBox(parent);
    s->setRange(lo, hi);
    s->setDecimals(decimals);
    s->setSuffix(suffix);
    s->setSingleStep(step);
    s->setKeyboardTracking(false);
    return s;
}

QString safeName(const QString &name) {
    QString n = name.trimmed();
    n.replace(QRegularExpression(QStringLiteral("[/\\\\:*?\"<>|]")), QStringLiteral("_"));
    return n;
}

// Interleaves a set's components into the bridge's struct.
af2::ToneSetParams toParams(const ToneSetSettings &s) {
    af2::ToneSetParams p;
    p.base = s.base;
    p.mod_depth = s.modDepth;
    p.mod_rate = s.modRate;
    p.volume = s.volume;
    for (const auto &c : s.comps) {
        p.comp_on.push_back(c.on ? 1 : 0);
        p.comp_db.push_back(c.db);
        p.comp_mult.push_back(c.mult);
    }
    return p;
}

af2::ToneParams toParams(const ToneSettings &s) {
    return af2::ToneParams{toParams(s.start), toParams(s.end), s.sweep,         static_cast<uint8_t>(s.wave),
                           s.shape,           s.dc,            s.phase,         s.channelPhase};
}

af2::NoiseParams toParams(const NoiseSettings &s) {
    return af2::NoiseParams{static_cast<uint8_t>(s.color), static_cast<uint8_t>(s.style), s.delayMs, s.intensity,
                            s.dc};
}

double num(const QJsonObject &o, const char *key, double fallback) {
    const QJsonValue v = o.value(QLatin1String(key));
    return v.isDouble() ? v.toDouble() : fallback;
}
} // namespace

// --- Settings as JSON (upstream's serde field names) -------------------------------

QJsonObject NoiseSettings::toJson() const {
    return {{"color", color}, {"style", style}, {"delay_ms", delayMs}, {"intensity", intensity},
            {"dc", dc},       {"secs", secs}};
}

NoiseSettings NoiseSettings::fromJson(const QJsonObject &o) {
    NoiseSettings d;
    d.color = std::clamp(static_cast<int>(num(o, "color", d.color)), 0, 5);
    d.style = std::clamp(static_cast<int>(num(o, "style", d.style)), 0, 3);
    d.delayMs = num(o, "delay_ms", d.delayMs);
    d.intensity = num(o, "intensity", d.intensity);
    d.dc = num(o, "dc", d.dc);
    d.secs = num(o, "secs", d.secs);
    return d;
}

ToneSetSettings::ToneSetSettings() {
    for (size_t k = 0; k < comps.size(); ++k)
        comps[k].mult = static_cast<double>(k + 1);
    comps[0].on = true;
    comps[0].db = 0.0;
}

QJsonObject ToneSetSettings::toJson() const {
    QJsonArray cs;
    for (const auto &c : comps)
        cs.append(QJsonObject{{"on", c.on}, {"db", c.db}, {"mult", c.mult}});
    return {{"base", base}, {"mod_depth", modDepth}, {"mod_rate", modRate}, {"comps", cs}, {"volume", volume}};
}

ToneSetSettings ToneSetSettings::fromJson(const QJsonObject &o) {
    ToneSetSettings d;
    d.base = num(o, "base", d.base);
    d.modDepth = num(o, "mod_depth", d.modDepth);
    d.modRate = num(o, "mod_rate", d.modRate);
    d.volume = num(o, "volume", d.volume);
    const QJsonArray cs = o.value("comps").toArray();
    for (qsizetype k = 0; k < std::min<qsizetype>(cs.size(), 5); ++k) {
        const QJsonObject c = cs[k].toObject();
        auto &dc = d.comps[static_cast<size_t>(k)];
        dc.on = c.value("on").toBool(dc.on);
        dc.db = num(c, "db", dc.db);
        dc.mult = num(c, "mult", dc.mult);
    }
    return d;
}

QJsonObject ToneSettings::toJson() const {
    return {{"start", start.toJson()}, {"end", end.toJson()}, {"sweep", sweep},
            {"wave", wave},           {"shape", shape},      {"dc", dc},
            {"phase", phase},         {"channel_phase", channelPhase}, {"secs", secs}};
}

ToneSettings ToneSettings::fromJson(const QJsonObject &o) {
    ToneSettings d;
    if (o.contains("start"))
        d.start = ToneSetSettings::fromJson(o.value("start").toObject());
    if (o.contains("end"))
        d.end = ToneSetSettings::fromJson(o.value("end").toObject());
    d.sweep = o.value("sweep").toBool(d.sweep);
    d.wave = std::clamp(static_cast<int>(num(o, "wave", d.wave)), 0, 4);
    d.shape = num(o, "shape", d.shape);
    d.dc = num(o, "dc", d.dc);
    d.phase = num(o, "phase", d.phase);
    d.channelPhase = num(o, "channel_phase", d.channelPhase);
    d.secs = num(o, "secs", d.secs);
    return d;
}

// --- A vertical fader with its value ---------------------------------------------

class Fader : public QWidget {
    Q_OBJECT
public:
    Fader(const QString &title, double lo, double hi, double fallback, const QString &unit, QWidget *parent)
        : QWidget(parent), m_lo(lo), m_hi(hi), m_default(fallback) {
        auto *v = new QVBoxLayout(this);
        v->setContentsMargins(0, 0, 0, 0);
        v->setSpacing(2);
        if (!title.isEmpty()) {
            auto *l = new QLabel(title, this);
            l->setAlignment(Qt::AlignHCenter);
            v->addWidget(l);
        }
        m_slider = new QSlider(Qt::Vertical, this);
        m_slider->setRange(static_cast<int>(lo * 10), static_cast<int>(hi * 10));
        m_slider->setMinimumHeight(110);
        m_slider->setToolTip(tr("Double-click the value to type; default %1 %2").arg(fallback).arg(unit));
        v->addWidget(m_slider, 1, Qt::AlignHCenter);
        m_spin = spin(this, lo, hi, 1, QStringLiteral(" ") + unit);
        v->addWidget(m_spin);
        connect(m_slider, &QSlider::valueChanged, this, [this](int x) {
            const QSignalBlocker b(m_spin);
            m_spin->setValue(x / 10.0);
            Q_EMIT valueChanged(x / 10.0);
        });
        connect(m_spin, &QDoubleSpinBox::valueChanged, this, [this](double x) {
            const QSignalBlocker b(m_slider);
            m_slider->setValue(static_cast<int>(std::lround(x * 10)));
            Q_EMIT valueChanged(x);
        });
    }
    double value() const { return m_spin->value(); }
    void setValue(double x) {
        const QSignalBlocker b1(m_slider), b2(m_spin);
        m_spin->setValue(x);
        m_slider->setValue(static_cast<int>(std::lround(x * 10)));
    }

Q_SIGNALS:
    void valueChanged(double v);

protected:
    void mouseDoubleClickEvent(QMouseEvent *) override {
        setValue(m_default);
        Q_EMIT valueChanged(m_default);
    }

private:
    double m_lo, m_hi, m_default;
    QSlider *m_slider;
    QDoubleSpinBox *m_spin;
};

// --- Pictures: the noise's spectrum, the tone's waveform --------------------------

namespace {
class Plot : public QWidget {
public:
    Plot(QSize size, std::function<void(QPainter &, const QRectF &)> draw, QWidget *parent)
        : QWidget(parent), m_draw(std::move(draw)) {
        setFixedSize(size);
    }

protected:
    void paintEvent(QPaintEvent *) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        p.fillRect(rect(), palette().color(QPalette::Base));
        p.setPen(palette().color(QPalette::Mid));
        p.drawRect(rect().adjusted(0, 0, -1, -1));
        m_draw(p, QRectF(rect()).adjusted(4, 4, -4, -4));
    }

private:
    std::function<void(QPainter &, const QRectF &)> m_draw;
};
} // namespace

// --- The shared window -------------------------------------------------------------

GenerateDialog::GenerateDialog(Session *session, const QString &kind, QWidget *parent)
    : QDialog(parent), m_session(session), m_kind(kind) {
    setModal(false);
    connect(session, &Session::playingChanged, this, [this](bool playing) {
        if (m_preview)
            m_preview->setText(playing ? tr("■ Stop") : tr("▶ Preview"));
    });
    connect(session, &Session::selectionChanged, this, [this] {
        if (m_fromSelection)
            m_fromSelection->setVisible(m_session->hasSelection());
    });
    connect(session, &Session::currentChanged, this, &GenerateDialog::refreshChannels);
}

QString GenerateDialog::presetsDir() const {
    return QStandardPaths::writableLocation(QStandardPaths::AppDataLocation) + "/generate-presets/" + m_kind;
}

QStringList GenerateDialog::savedPresets() const {
    QStringList out;
    for (const QFileInfo &f : QDir(presetsDir()).entryInfoList({"*.json"}, QDir::Files, QDir::Name))
        out << f.completeBaseName();
    return out;
}

void GenerateDialog::finish(QWidget *body) {
    auto *v = new QVBoxLayout(this);

    // Presets: built-in ones, then saved ones; a name, Save and Delete.
    auto *presets = new QHBoxLayout;
    presets->addWidget(new QLabel(tr("Presets"), this));
    m_presets = new QComboBox(this);
    m_presets->setObjectName("Presets");
    m_presets->setMinimumWidth(200);
    presets->addWidget(m_presets);
    m_presetName = new QLineEdit(this);
    m_presetName->setPlaceholderText(tr("Name"));
    m_presetName->setMaximumWidth(140);
    presets->addWidget(m_presetName);
    auto *save = new QPushButton(tr("Save"), this);
    save->setToolTip(tr("Save these settings as a preset"));
    presets->addWidget(save);
    m_deletePreset = new QPushButton(tr("Delete"), this);
    m_deletePreset->setToolTip(tr("Delete the saved preset of this name"));
    presets->addWidget(m_deletePreset);
    presets->addStretch(1);
    v->addLayout(presets);
    connect(m_presets, &QComboBox::activated, this, [this](int i) {
        const QVariant data = m_presets->itemData(i);
        if (data.typeId() == QMetaType::QJsonObject) {
            setSettingsJson(data.toJsonObject());
        } else if (data.typeId() == QMetaType::QString) {
            QFile f(presetsDir() + '/' + data.toString() + ".json");
            if (f.open(QIODevice::ReadOnly)) {
                setSettingsJson(QJsonDocument::fromJson(f.readAll()).object());
                m_presetName->setText(data.toString());
            }
        }
        settingsEdited();
    });
    connect(save, &QPushButton::clicked, this, [this] {
        const QString n = safeName(m_presetName->text());
        if (n.isEmpty())
            return;
        QDir().mkpath(presetsDir());
        QFile f(presetsDir() + '/' + n + ".json");
        if (f.open(QIODevice::WriteOnly | QIODevice::Truncate))
            f.write(QJsonDocument(settingsJson()).toJson());
        refreshPresets();
    });
    connect(m_deletePreset, &QPushButton::clicked, this, [this] {
        QFile::remove(presetsDir() + '/' + safeName(m_presetName->text()) + ".json");
        refreshPresets();
    });
    connect(m_presetName, &QLineEdit::textChanged, this, &GenerateDialog::refreshPresets);

    v->addWidget(body);

    // Duration, placement, channels.
    auto *line = new QFrame(this);
    line->setFrameShape(QFrame::HLine);
    v->addWidget(line);
    auto *footer = new QHBoxLayout;
    footer->addWidget(new QLabel(tr("Duration"), this));
    m_secs = spin(this, 0.01, 3600.0, 2, tr(" s"), 0.5);
    m_secs->setObjectName("Duration");
    footer->addWidget(m_secs);
    connect(m_secs, &QDoubleSpinBox::valueChanged, this, [this](double s) {
        if (!m_loading)
            setSecs(s);
    });
    m_fromSelection = new QPushButton(tr("Selection"), this);
    m_fromSelection->setToolTip(tr("Make it as long as the selection"));
    m_fromSelection->setVisible(m_session->hasSelection());
    connect(m_fromSelection, &QPushButton::clicked, this, [this] {
        if (m_session->hasSelection())
            m_secs->setValue(std::max(0.01, m_session->selectionEnd() - m_session->selectionStart()));
    });
    footer->addWidget(m_fromSelection);
    footer->addSpacing(12);
    auto *placeRow = new QHBoxLayout;
    placeRow->setSpacing(0);
    m_place = segmented(this, placeRow, {tr("Replace"), tr("Insert"), tr("Overlap")},
                        {tr("Replace the selected audio (or insert at the playhead with no selection)"),
                         tr("Insert at the playhead (or the start of the selection), pushing the rest later"),
                         tr("Mix into the audio from the playhead (or the selection) on")});
    m_place->button(0)->setChecked(true);
    footer->addLayout(placeRow);
    footer->addSpacing(12);
    footer->addWidget(new QLabel(tr("Channels"), this));
    m_channelRow = new QHBoxLayout;
    footer->addLayout(m_channelRow);
    footer->addStretch(1);
    v->addLayout(footer);

    auto *buttons = new QHBoxLayout;
    m_preview = new QPushButton(tr("▶ Preview"), this);
    m_preview->setToolTip(tr("Play what would be generated (the file is not changed)"));
    connect(m_preview, &QPushButton::clicked, this, [this] {
        if (m_session->isPlaying())
            m_session->stop();
        else
            preview(std::min(secs(), 15.0));
    });
    buttons->addWidget(m_preview);
    buttons->addStretch(1);
    auto *ok = new QPushButton(tr("OK"), this);
    ok->setObjectName("OkButton");
    ok->setDefault(true);
    ok->setToolTip(tr("Generate into the file"));
    connect(ok, &QPushButton::clicked, this, &GenerateDialog::accept);
    auto *close = new QPushButton(tr("Close"), this);
    connect(close, &QPushButton::clicked, this, &QDialog::reject);
    buttons->addWidget(ok);
    buttons->addWidget(close);
    v->addLayout(buttons);

    refreshChannels();
    settingsEdited();
}

void GenerateDialog::refreshChannels() {
    if (!m_channelRow)
        return;
    const int n = m_session->isLoaded() ? m_session->channels() : 2;
    QStringList labels;
    for (int k = 0; k < n; ++k)
        labels << (n == 1 ? tr("Mono") : m_session->isLoaded() ? m_session->channelName(k) : (k == 0 ? tr("L") : tr("R")));
    QStringList now;
    for (QCheckBox *c : std::as_const(m_channels))
        now << c->text();
    if (now == labels)
        return; // the same channels: keep what is ticked
    qDeleteAll(m_channels);
    m_channels.clear();
    for (const QString &label : labels) {
        auto *c = new QCheckBox(label, this);
        c->setChecked(true);
        m_channelRow->addWidget(c);
        c->show();
        m_channels << c;
    }
}

void GenerateDialog::refreshPresets() {
    const QSignalBlocker block(m_presets);
    m_presets->clear();
    const QJsonObject cur = settingsJson();
    int shown = -1;
    const auto builtin = builtins();
    for (const auto &[name, s] : builtin) {
        m_presets->addItem(name, s);
        if (s == cur)
            shown = m_presets->count() - 1;
    }
    const QStringList saved = savedPresets();
    if (!saved.isEmpty())
        m_presets->insertSeparator(m_presets->count());
    for (const QString &n : saved)
        m_presets->addItem(tr("%1 (yours)").arg(n), n);
    if (shown < 0) {
        m_presets->insertItem(0, tr("(custom)"));
        shown = 0;
    }
    m_presets->setCurrentIndex(shown);
    m_deletePreset->setEnabled(saved.contains(safeName(m_presetName->text())));
}

void GenerateDialog::settingsEdited() {
    if (!m_secs)
        return;
    m_loading = true;
    m_secs->setValue(secs());
    m_loading = false;
    refreshPresets();
}

void GenerateDialog::showEvent(QShowEvent *e) {
    refreshChannels();
    m_fromSelection->setVisible(m_session->hasSelection());
    QDialog::showEvent(e);
}

void GenerateDialog::accept() {
    QList<bool> keep;
    for (QCheckBox *c : std::as_const(m_channels))
        keep << c->isChecked();
    generate(secs(), std::max(0, m_place->checkedId()), keep);
    QDialog::accept();
}

// --- Noise ---------------------------------------------------------------------------

NoiseDialog::NoiseDialog(Session *session, QWidget *parent) : GenerateDialog(session, "noise", parent) {
    setWindowTitle(tr("Generate Noise"));
    auto *body = new QWidget(this);
    auto *cols = new QHBoxLayout(body);
    cols->setContentsMargins(0, 0, 0, 0);
    auto *left = new QVBoxLayout;

    auto *colorBox = new QGroupBox(tr("Color"), body);
    auto *colorRow = new QHBoxLayout(colorBox);
    colorRow->setSpacing(0);
    m_color = segmented(colorBox, colorRow, names(af2::generator_noise_names()));
    left->addWidget(colorBox);

    auto *styleBox = new QGroupBox(tr("Style"), body);
    auto *styleV = new QVBoxLayout(styleBox);
    auto *styleRow = new QHBoxLayout;
    styleRow->setSpacing(0);
    m_style = segmented(styleBox, styleRow, {tr("Spatial stereo"), tr("Independent"), tr("Mono"), tr("Inverse")},
                        {tr("One noise reaching each channel a little later than the one before: wide and airy"),
                         tr("A noise of its own on every channel"), tr("The same noise on every channel"),
                         tr("The same noise, upside down on every other channel")});
    styleV->addLayout(styleRow);
    auto *delayRow = new QHBoxLayout;
    delayRow->addWidget(new QLabel(tr("Delay"), styleBox));
    m_delay = spin(styleBox, 0.0, 100.0, 1, tr(" ms"), 0.5);
    m_delay->setToolTip(tr("How much later each channel hears the noise"));
    delayRow->addWidget(m_delay);
    delayRow->addStretch(1);
    styleV->addLayout(delayRow);
    left->addWidget(styleBox);

    auto *psdBox = new QGroupBox(tr("Power spectral density"), body);
    auto *psdV = new QVBoxLayout(psdBox);
    m_graph = new Plot(
        QSize(420, 150),
        [this](QPainter &p, const QRectF &r) {
            // Levels per hertz against the level at 1 kHz, moved by the
            // intensity so the fader moves the curve.
            const double yLo = -100, yHi = 20;
            auto x = [&](double f) { return r.left() + std::log(f / 20.0) / std::log(1000.0) * r.width(); };
            auto y = [&](double db) { return r.bottom() - (db - yLo) / (yHi - yLo) * r.height(); };
            p.setPen(QPen(palette().color(QPalette::Mid), 0, Qt::DotLine));
            for (double db : {0.0, -20.0, -40.0, -60.0, -80.0})
                p.drawLine(QPointF(r.left(), y(db)), QPointF(r.right(), y(db)));
            for (double f : {100.0, 1000.0, 10000.0})
                p.drawLine(QPointF(x(f), r.top()), QPointF(x(f), r.bottom()));
            QPainterPath path;
            const double offset = m_s.intensity - 30.0;
            for (int k = 0; k <= 96; ++k) {
                const double f = 20.0 * std::pow(1000.0, k / 96.0);
                const QPointF pt(x(f), y(af2::noise_psd_db(static_cast<uint8_t>(m_s.color), f) + offset));
                k == 0 ? path.moveTo(pt) : path.lineTo(pt);
            }
            p.setPen(QPen(palette().color(QPalette::Highlight), 1.8));
            p.drawPath(path);
            p.setPen(palette().color(QPalette::PlaceholderText));
            const QStringList n = names(af2::generator_noise_names());
            p.drawText(r.adjusted(4, 2, 0, 0), Qt::AlignLeft | Qt::AlignTop,
                       tr("%1 noise · dB").arg(n.value(m_s.color)));
        },
        psdBox);
    psdV->addWidget(m_graph);
    left->addWidget(psdBox);
    cols->addLayout(left);

    auto *levels = new QGroupBox(tr("Levels"), body);
    auto *lv = new QHBoxLayout(levels);
    m_intensity = new Fader(tr("Intensity"), -60.0, 0.0, -20.0, tr("dB"), levels);
    m_intensity->setToolTip(tr("The noise's RMS level (dBFS)"));
    m_dc = new Fader(tr("DC Offset"), -100.0, 100.0, 0.0, tr("%"), levels);
    m_dc->setToolTip(tr("A steady offset added to every sample, % of full scale"));
    lv->addWidget(m_intensity);
    lv->addWidget(m_dc);
    cols->addWidget(levels);

    connect(m_color, &QButtonGroup::idClicked, this, [this](int id) {
        m_s.color = id;
        m_graph->update();
        settingsEdited();
    });
    connect(m_style, &QButtonGroup::idClicked, this, [this](int id) {
        m_s.style = id;
        m_delay->setEnabled(id == 0);
        settingsEdited();
    });
    connect(m_delay, &QDoubleSpinBox::valueChanged, this, [this](double v) {
        m_s.delayMs = v;
        settingsEdited();
    });
    connect(m_intensity, &Fader::valueChanged, this, [this](double v) {
        m_s.intensity = v;
        m_graph->update();
        settingsEdited();
    });
    connect(m_dc, &Fader::valueChanged, this, [this](double v) {
        m_s.dc = v;
        settingsEdited();
    });
    load();
    finish(body);
}

void NoiseDialog::load() {
    m_color->button(m_s.color)->setChecked(true);
    m_style->button(m_s.style)->setChecked(true);
    const QSignalBlocker b(m_delay);
    m_delay->setValue(m_s.delayMs);
    m_delay->setEnabled(m_s.style == 0);
    m_intensity->setValue(m_s.intensity);
    m_dc->setValue(m_s.dc);
    m_graph->update();
}

void NoiseDialog::setSettingsJson(const QJsonObject &o) {
    m_s = NoiseSettings::fromJson(o);
    load();
    settingsEdited();
}

void NoiseDialog::preview(double secs) { m_session->previewNoise(toParams(m_s), secs); }

void NoiseDialog::generate(double secs, int place, const QList<bool> &keep) {
    m_session->generateNoise(toParams(m_s), secs, place, keep);
}

QList<QPair<QString, QJsonObject>> NoiseDialog::builtins() const {
    const NoiseSettings d;
    NoiseSettings white = d, spatial = d, brown = d, grey = d, violet = d;
    white.color = 0;
    spatial.style = 0;
    spatial.delayMs = 8.0;
    brown.color = 2;
    brown.style = 2;
    brown.intensity = -18.0;
    grey.color = 3;
    grey.intensity = -24.0;
    violet.color = 5;
    violet.intensity = -30.0;
    return {{tr("Default"), d.toJson()},
            {tr("White, independent"), white.toJson()},
            {tr("Pink, spatial"), spatial.toJson()},
            {tr("Brown rumble"), brown.toJson()},
            {tr("Grey (even loudness)"), grey.toJson()},
            {tr("Violet hiss"), violet.toJson()}};
}

// --- Tones ---------------------------------------------------------------------------

TonesDialog::TonesDialog(Session *session, QWidget *parent) : GenerateDialog(session, "tones", parent) {
    setWindowTitle(tr("Generate Tones"));
    auto *body = new QWidget(this);
    auto *v = new QVBoxLayout(body);
    v->setContentsMargins(0, 0, 0, 0);

    // Sweep, and which end is being edited.
    auto *sweepRow = new QHBoxLayout;
    m_sweep = new QCheckBox(tr("Sweep Frequencies"), body);
    m_sweep->setToolTip(tr("Glide from the Start settings to the End settings over the duration"));
    sweepRow->addWidget(m_sweep);
    sweepRow->addSpacing(10);
    auto *endRow = new QHBoxLayout;
    endRow->setSpacing(0);
    m_end = segmented(body, endRow, {tr("Start"), tr("End")},
                      {tr("The settings it starts with"), tr("The settings it reaches at the end")});
    sweepRow->addLayout(endRow);
    m_copyStart = new QPushButton(tr("Copy Start to End"), body);
    sweepRow->addWidget(m_copyStart);
    sweepRow->addStretch(1);
    v->addLayout(sweepRow);

    auto *cols = new QHBoxLayout;
    auto *left = new QVBoxLayout;
    auto *baseBox = new QGroupBox(tr("Base"), body);
    auto *baseForm = new QFormLayout(baseBox);
    m_base = spin(baseBox, 1.0, 20000.0, 1, tr(" Hz"), 10.0);
    m_base->setObjectName("BaseFrequency");
    m_modDepth = spin(baseBox, 0.0, 5000.0, 1, tr(" Hz"), 10.0);
    m_modDepth->setToolTip(tr("How far the frequency swings (Hz)"));
    m_modRate = spin(baseBox, 0.0, 100.0, 2, tr(" Hz"), 0.1);
    m_modRate->setToolTip(tr("How fast it swings (Hz)"));
    baseForm->addRow(tr("Base Frequency"), m_base);
    baseForm->addRow(tr("Mod Depth"), m_modDepth);
    baseForm->addRow(tr("Mod Rate"), m_modRate);
    left->addWidget(baseBox);

    auto *waveBox = new QGroupBox(tr("Waveform"), body);
    auto *waveV = new QVBoxLayout(waveBox);
    auto *waveRow = new QHBoxLayout;
    waveRow->setSpacing(0);
    m_wave = segmented(waveBox, waveRow, names(af2::generator_wave_names()));
    waveV->addLayout(waveRow);
    auto *shapeRow = new QHBoxLayout;
    m_shape = spin(waveBox, 1.0, 99.0, 0, tr("%"), 1.0);
    m_shape->setToolTip(tr("The square's duty cycle, or how far the triangle leans"));
    auto *shapeLabel = new QLabel(tr("Shape"), waveBox);
    shapeRow->addWidget(shapeLabel);
    shapeRow->addWidget(m_shape);
    m_wavePreview = new Plot(
        QSize(230, 92),
        [this](QPainter &p, const QRectF &r) {
            // Two cycles of the tone (every component on, at its level).
            const ToneSetSettings &set = m_editingEnd && m_s.sweep ? m_s.end : m_s.start;
            const double mid = r.center().y();
            p.setPen(QPen(palette().color(QPalette::Mid), 0));
            p.drawLine(QPointF(r.left(), mid), QPointF(r.right(), mid));
            QList<QPair<double, double>> amps;
            for (const auto &c : set.comps)
                if (c.on && c.db > -120.0)
                    amps.append({std::pow(10.0, c.db / 20.0), c.mult});
            constexpr int n = 180;
            std::vector<double> vals(n + 1);
            double peak = 1e-9;
            for (int i = 0; i <= n; ++i) {
                const double t = 2.0 * i / n;
                double s = 0;
                for (const auto &[a, m] : amps)
                    s += a * af2::wave_at(static_cast<uint8_t>(m_s.wave), t * m, m_s.shape / 100.0);
                vals[static_cast<size_t>(i)] = s;
                peak = std::max(peak, std::abs(s));
            }
            QPainterPath path;
            for (int i = 0; i <= n; ++i) {
                const QPointF pt(r.left() + r.width() * i / n,
                                 mid - (r.height() / 2 - 4) * vals[static_cast<size_t>(i)] / peak);
                i == 0 ? path.moveTo(pt) : path.lineTo(pt);
            }
            p.setPen(QPen(palette().color(QPalette::Highlight), 1.8));
            p.drawPath(path);
            p.setPen(palette().color(QPalette::PlaceholderText));
            p.drawText(r.adjusted(3, 1, 0, 0), Qt::AlignLeft | Qt::AlignTop,
                       QStringLiteral("%1 · %2 Hz")
                           .arg(names(af2::generator_wave_names()).value(m_s.wave))
                           .arg(set.base, 0, 'g', 5));
        },
        waveBox);
    shapeRow->addWidget(m_wavePreview);
    waveV->addLayout(shapeRow);
    left->addWidget(waveBox);
    cols->addLayout(left);

    auto *compBox = new QGroupBox(tr("Frequency components"), body);
    auto *compRow = new QHBoxLayout(compBox);
    for (int k = 0; k < 5; ++k) {
        auto *col = new QVBoxLayout;
        CompWidgets &w = m_comps[static_cast<size_t>(k)];
        w.on = new QCheckBox(QString::number(k + 1), compBox);
        w.on->setToolTip(tr("Turn this component on or off"));
        w.db = new Fader(QString(), -120.0, 0.0, 0.0, tr("dB"), compBox);
        w.hz = spin(compBox, 1.0, 96000.0, 1, tr(" Hz"), 10.0);
        w.hz->setToolTip(tr("This component's frequency"));
        w.mult = spin(compBox, 0.01, 100.0, 3, QString(), 0.1);
        w.mult->setPrefix(QStringLiteral("× "));
        w.mult->setToolTip(tr("Its multiple of the base frequency"));
        col->addWidget(w.on, 0, Qt::AlignHCenter);
        col->addWidget(w.db, 1);
        col->addWidget(w.hz);
        col->addWidget(w.mult);
        compRow->addLayout(col);
        connect(w.on, &QCheckBox::toggled, this, [this, k](bool on) {
            editing().comps[static_cast<size_t>(k)].on = on;
            load();
            settingsEdited();
        });
        connect(w.db, &Fader::valueChanged, this, [this, k](double db) {
            editing().comps[static_cast<size_t>(k)].db = db;
            m_wavePreview->update();
            settingsEdited();
        });
        connect(w.hz, &QDoubleSpinBox::valueChanged, this, [this, k](double hz) {
            editing().comps[static_cast<size_t>(k)].mult = hz / std::max(1e-6, editing().base);
            load();
            settingsEdited();
        });
        connect(w.mult, &QDoubleSpinBox::valueChanged, this, [this, k](double m) {
            editing().comps[static_cast<size_t>(k)].mult = m;
            load();
            settingsEdited();
        });
    }
    compRow->addSpacing(8);
    m_volume = new Fader(tr("Volume"), -60.0, 0.0, -6.0, tr("dB"), compBox);
    compRow->addWidget(m_volume);
    cols->addWidget(compBox, 1);
    v->addLayout(cols);

    // Advanced: folded away until asked for.
    auto *advanced = new QWidget(body);
    auto *advV = new QVBoxLayout(advanced);
    advV->setContentsMargins(0, 0, 0, 0);
    auto *fold = new QToolButton(advanced);
    fold->setText(tr("Advanced"));
    fold->setCheckable(true);
    fold->setAutoRaise(true);
    fold->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    fold->setArrowType(Qt::RightArrow);
    advV->addWidget(fold);
    auto *advInner = new QWidget(advanced);
    auto *advForm = new QHBoxLayout(advInner);
    advForm->setContentsMargins(12, 0, 0, 0);
    m_dc = spin(advInner, -100.0, 100.0, 1, tr("%"), 1.0);
    m_phase = spin(advInner, 0.0, 360.0, 0, tr("°"), 5.0);
    m_channelPhase = spin(advInner, -180.0, 180.0, 0, tr("°"), 5.0);
    m_channelPhase->setToolTip(tr("Each channel starts this far after the one before"));
    advForm->addWidget(new QLabel(tr("DC Offset"), advInner));
    advForm->addWidget(m_dc);
    advForm->addWidget(new QLabel(tr("Start Phase"), advInner));
    advForm->addWidget(m_phase);
    advForm->addWidget(new QLabel(tr("Channel Phase"), advInner));
    advForm->addWidget(m_channelPhase);
    advForm->addStretch(1);
    advV->addWidget(advInner);
    advInner->setVisible(false);
    connect(fold, &QToolButton::toggled, this, [fold, advInner](bool on) {
        fold->setArrowType(on ? Qt::DownArrow : Qt::RightArrow);
        advInner->setVisible(on);
    });
    v->addWidget(advanced);

    connect(m_sweep, &QCheckBox::toggled, this, [this](bool on) {
        m_s.sweep = on;
        if (on && m_s.end == ToneSetSettings())
            m_s.end = m_s.start;
        if (!on)
            m_editingEnd = false;
        load();
        settingsEdited();
    });
    connect(m_end, &QButtonGroup::idClicked, this, [this](int id) {
        m_editingEnd = id == 1;
        load();
    });
    connect(m_copyStart, &QPushButton::clicked, this, [this] {
        m_s.end = m_s.start;
        load();
        settingsEdited();
    });
    auto setField = [this](QDoubleSpinBox *s, double ToneSetSettings::*field) {
        connect(s, &QDoubleSpinBox::valueChanged, this, [this, field](double x) {
            editing().*field = x;
            load();
            settingsEdited();
        });
    };
    setField(m_base, &ToneSetSettings::base);
    setField(m_modDepth, &ToneSetSettings::modDepth);
    setField(m_modRate, &ToneSetSettings::modRate);
    connect(m_volume, &Fader::valueChanged, this, [this](double x) {
        editing().volume = x;
        settingsEdited();
    });
    connect(m_wave, &QButtonGroup::idClicked, this, [this](int id) {
        m_s.wave = id;
        load();
        settingsEdited();
    });
    auto setTop = [this](QDoubleSpinBox *s, double ToneSettings::*field) {
        connect(s, &QDoubleSpinBox::valueChanged, this, [this, field](double x) {
            m_s.*field = x;
            m_wavePreview->update();
            settingsEdited();
        });
    };
    setTop(m_shape, &ToneSettings::shape);
    setTop(m_dc, &ToneSettings::dc);
    setTop(m_phase, &ToneSettings::phase);
    setTop(m_channelPhase, &ToneSettings::channelPhase);
    load();
    finish(body);
}

ToneSetSettings &TonesDialog::editing() { return m_editingEnd && m_s.sweep ? m_s.end : m_s.start; }

void TonesDialog::load() {
    // Every widget shows the settings, none of them telling the others.
    std::vector<QSignalBlocker> blocks;
    for (QObject *o : std::initializer_list<QObject *>{m_sweep, m_base, m_modDepth, m_modRate, m_shape, m_dc,
                                                       m_phase, m_channelPhase})
        blocks.emplace_back(o);
    for (auto &w : m_comps) {
        blocks.emplace_back(w.on);
        blocks.emplace_back(w.hz);
        blocks.emplace_back(w.mult);
    }
    m_sweep->setChecked(m_s.sweep);
    for (QAbstractButton *b : m_end->buttons())
        b->setEnabled(m_s.sweep);
    m_end->button(m_editingEnd && m_s.sweep ? 1 : 0)->setChecked(true);
    m_copyStart->setVisible(m_s.sweep);
    const ToneSetSettings &set = editing();
    m_base->setValue(set.base);
    m_modDepth->setValue(set.modDepth);
    m_modRate->setValue(set.modRate);
    m_volume->setValue(set.volume);
    m_wave->button(m_s.wave)->setChecked(true);
    m_shape->setValue(m_s.shape);
    m_shape->setEnabled(m_s.wave == 1 || m_s.wave == 2); // triangle, square
    for (size_t k = 0; k < m_comps.size(); ++k) {
        const auto &c = set.comps[k];
        auto &w = m_comps[k];
        w.on->setChecked(c.on);
        w.db->setValue(c.db);
        w.hz->setValue(set.base * c.mult);
        w.mult->setValue(c.mult);
        for (QWidget *x : std::initializer_list<QWidget *>{w.db, w.hz, w.mult})
            x->setEnabled(c.on);
    }
    m_dc->setValue(m_s.dc);
    m_phase->setValue(m_s.phase);
    m_channelPhase->setValue(m_s.channelPhase);
    m_wavePreview->update();
}

void TonesDialog::setSettingsJson(const QJsonObject &o) {
    m_s = ToneSettings::fromJson(o);
    if (!m_s.sweep)
        m_editingEnd = false;
    load();
    settingsEdited();
}

void TonesDialog::preview(double secs) { m_session->previewTones(toParams(m_s), secs); }

void TonesDialog::generate(double secs, int place, const QList<bool> &keep) {
    m_session->generateTones(toParams(m_s), secs, place, keep);
}

QList<QPair<QString, QJsonObject>> TonesDialog::builtins() const {
    const ToneSettings d;
    ToneSettings test = d, sweep = d, siren = d, organ = d, dial = d, square = d;
    test.start.base = 1000.0;
    test.start.volume = -18.0;
    sweep.start.base = 20.0;
    sweep.end = sweep.start;
    sweep.end.base = 20000.0;
    sweep.sweep = true;
    sweep.secs = 10.0;
    siren.start.base = 700.0;
    siren.start.modDepth = 250.0;
    siren.start.modRate = 0.5;
    const double organDb[] = {0.0, -6.0, -10.0, -14.0, -18.0};
    const double organMult[] = {1.0, 2.0, 3.0, 4.0, 6.0};
    for (size_t k = 0; k < 5; ++k)
        organ.start.comps[k] = {true, organDb[k], organMult[k]};
    organ.start.base = 220.0;
    organ.start.volume = -14.0;
    dial.start.base = 350.0;
    dial.start.comps[1] = {true, 0.0, 440.0 / 350.0};
    dial.start.volume = -12.0;
    square.wave = 2;
    square.start.base = 110.0;
    square.start.volume = -18.0;
    return {{tr("Default (440 Hz sine)"), d.toJson()},     {tr("1 kHz test tone, -18 dB"), test.toJson()},
            {tr("Sweep 20 Hz to 20 kHz"), sweep.toJson()}, {tr("Siren"), siren.toJson()},
            {tr("Organ (harmonics)"), organ.toJson()},     {tr("Dial tone (350 + 440 Hz)"), dial.toJson()},
            {tr("Square bass"), square.toJson()}};
}

#include "GenerateDialog.moc"
