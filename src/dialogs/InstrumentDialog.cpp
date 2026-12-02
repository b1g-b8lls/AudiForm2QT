// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.
#include "dialogs/InstrumentDialog.h"

#include "Project.h"
#include "Session.h"
#include "fx/FxWidgets.h"
#include "rust/cxx.h"
#include "af2_bridge_cxx/lib.h"

#include <QAbstractButton>
#include <QCheckBox>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QDoubleSpinBox>
#include <QGridLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QPainter>
#include <QPainterPath>
#include <QPushButton>
#include <QScrollArea>
#include <QSlider>
#include <QSpinBox>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>
#include <complex>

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

// A picture drawn by a function (the waveform, the filter curve, the
// envelopes), a fixed height and as wide as it is given.
class Drawing : public QWidget {
public:
    using Paint = std::function<void(QPainter &, const QRectF &)>;
    Drawing(QSize hint, Paint paint, QWidget *parent) : QWidget(parent), m_hint(hint), m_paint(std::move(paint)) {
        setMinimumSize(hint.width() / 2, hint.height());
        setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    }
    QSize sizeHint() const override { return m_hint; }

protected:
    void paintEvent(QPaintEvent *) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        m_paint(p, QRectF(rect()));
    }

private:
    QSize m_hint;
    Paint m_paint;
};

// The drawings' height (upstream's two dial rows and the gap between)
// and the filter curve's width.
constexpr int kDrawH = 150, kCurveW = 138;

void setPx(QPainter &p, double px) {
    QFont f = p.font();
    f.setPixelSize(static_cast<int>(px));
    p.setFont(f);
}

// The drawing's frame: a dark screen with a faint grid (synth_ui.rs `screen`).
void drawScreen(QPainter &p, const QRectF &r, const Fx::Colors &c) {
    p.setPen(QPen(Fx::alpha(c.border, 200), 1));
    p.setBrush(c.well);
    p.drawRoundedRect(r.adjusted(0.5, 0.5, -0.5, -0.5), 4, 4);
    p.setPen(QPen(Fx::alpha(c.dim, 28), 1));
    for (int k = 1; k < 4; ++k) {
        const double y = r.top() + r.height() * k / 4.0;
        p.drawLine(QPointF(r.left(), y), QPointF(r.right(), y));
    }
    p.setBrush(Qt::NoBrush);
}

void label(QPainter &p, const QRectF &r, Qt::Alignment a, const QString &t, const QColor &col) {
    p.setPen(col);
    p.drawText(r.adjusted(6, 4, -6, -4), static_cast<int>(a), t);
}

// A drum part's pad (upstream's drums_ui.rs `pad`): its name beside a
// little light, lit while held; pressing it plays the part's key through
// the track's kit until let go.
constexpr int kPadW = 96, kPadH = 26;
constexpr uint8_t kPadVelocity = 110;

class DrumPad : public QAbstractButton {
public:
    DrumPad(Project *project, quint64 track, uint8_t key, const QString &name, QWidget *parent)
        : QAbstractButton(parent), m_project(project), m_track(track), m_key(key) {
        setText(name);
        setFixedSize(kPadW, kPadH);
        setAttribute(Qt::WA_Hover);
        setFocusPolicy(Qt::TabFocus);
        setToolTip(QObject::tr("Press to hear the %1").arg(name.toLower()));
        connect(this, &QAbstractButton::pressed, this, [this] { play(true); });
        connect(this, &QAbstractButton::released, this, [this] { play(false); });
    }
    ~DrumPad() override { play(false); }
    uint8_t key() const { return m_key; }

protected:
    void hideEvent(QHideEvent *e) override {
        setDown(false);
        play(false);
        QAbstractButton::hideEvent(e);
    }
    void paintEvent(QPaintEvent *) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        const Fx::Colors c = Fx::Colors::of(palette());
        const bool held = isDown();
        const QRectF r = QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5);
        p.setBrush(Fx::alpha(c.accent, held ? 140 : underMouse() ? 60 : 26));
        p.setPen(QPen(held ? c.accent : Fx::alpha(c.accent, 150), 1));
        p.drawRoundedRect(r, 4, 4);
        // A little lit square, like a drum machine's pad light.
        p.setPen(Qt::NoPen);
        p.setBrush(held ? c.accent : Fx::alpha(c.dim, 120));
        p.drawRoundedRect(QRectF(r.left() + 7, r.center().y() - 3, 6, 6), 1, 1);
        setPx(p, 12);
        p.setPen(held ? c.text : Fx::mix(c.text, c.accent, 0.25));
        p.drawText(r.translated(6, 0), Qt::AlignCenter, text());
        if (hasFocus()) {
            p.setPen(QPen(Fx::alpha(c.accent, 200), 1, Qt::DotLine));
            p.setBrush(Qt::NoBrush);
            p.drawRoundedRect(r.adjusted(2, 2, -2, -2), 3, 3);
        }
    }

private:
    void play(bool on) {
        af2::Editor &ed = m_project->session()->editor();
        if (on && !m_sounding) {
            ed.mt_audition_on(m_track, m_key, kPadVelocity, 0.0f);
            m_sounding = true;
        } else if (!on && m_sounding) {
            ed.mt_audition_off(m_key);
            m_sounding = false;
        }
    }
    Project *m_project;
    quint64 m_track;
    uint8_t m_key;
    bool m_sounding = false;
};

// A column heading in the pieces' grid (small, spaced, dim).
QLabel *heading(const QString &t, QWidget *parent) {
    auto *l = new QLabel(t, parent);
    QFont f = l->font();
    f.setPixelSize(10);
    f.setLetterSpacing(QFont::AbsoluteSpacing, 1.0);
    l->setFont(f);
    l->setForegroundRole(QPalette::PlaceholderText);
    return l;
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
        // A drum kit, as upstream's drums window: the kit preset, then a
        // row per piece group with a pad to hear it, the kit it comes
        // from, its level and its tuning.
        QStringList kitNames, kitShorts, kitBlurbs;
        for (const rust::String &k : af2::drum_kits())
            kitNames << qs(k);
        for (const rust::String &k : af2::drum_kit_shorts())
            kitShorts << qs(k);
        for (const rust::String &k : af2::drum_kit_blurbs())
            kitBlurbs << qs(k);
        auto *kitRow = new QHBoxLayout;
        kitRow->setSpacing(8);
        auto *caps = new QLabel(tr("KIT"), inner);
        {
            QFont f = caps->font();
            f.setPixelSize(11);
            f.setBold(true);
            f.setLetterSpacing(QFont::AbsoluteSpacing, 1.5);
            caps->setFont(f);
            QPalette cp = caps->palette();
            cp.setColor(QPalette::WindowText, cp.color(QPalette::Highlight));
            caps->setPalette(cp);
        }
        kitRow->addWidget(caps);
        QStringList presetTips;
        for (const QString &b : kitBlurbs)
            presetTips << tr("%1. Every piece comes from it (levels and tuning stay)").arg(b);
        auto *preset = new Fx::Segmented(kitShorts, presetTips, inner);
        preset->setObjectName("DrumKitPreset");
        kitRow->addWidget(preset);
        auto *mixed = new QLabel(tr("mixed"), inner);
        mixed->setObjectName("DrumKitMixed");
        {
            QFont f = mixed->font();
            f.setItalic(true);
            mixed->setFont(f);
            QPalette mp = mixed->palette();
            mp.setColor(QPalette::WindowText, mp.color(QPalette::LinkVisited));
            mixed->setPalette(mp);
        }
        mixed->setToolTip(tr("Some pieces come from another kit. Pick the kit again to take them all from it."));
        kitRow->addWidget(mixed);
        auto *whole = new QPushButton(tr("Use whole kit"), inner);
        whole->setObjectName("DrumUseWholeKit");
        kitRow->addWidget(whole);
        kitRow->addStretch();
        iv->addLayout(kitRow);
        auto *blurb = new QLabel(inner);
        blurb->setObjectName("DrumKitBlurb");
        {
            QFont f = blurb->font();
            f.setPixelSize(11);
            f.setItalic(true);
            blurb->setFont(f);
            blurb->setForegroundRole(QPalette::PlaceholderText);
        }
        iv->addWidget(blurb);
        // The preset as the track has it, and whether pieces are mixed.
        auto showKit = [this, preset, mixed, whole, blurb, kitNames, kitBlurbs] {
            af2::Editor &e = m_project->session()->editor();
            const rust::Vec<int32_t> in = e.mt_instrument(m_track);
            const int k = in.size() == 2 ? in[1] : -1;
            if (k < 0)
                return; // not a kit any more
            preset->setCurrent(k);
            bool mix = false;
            for (uint32_t p = 0; p < 6; ++p)
                mix = mix || e.mt_drum_source(m_track, p) != k;
            mixed->setVisible(mix);
            whole->setVisible(mix);
            whole->setToolTip(tr("Every piece from the %1").arg(kitNames.value(k)));
            blurb->setText(kitBlurbs.value(k));
        };
        auto pickKit = [this](int k) {
            af2::Editor &e = m_project->session()->editor();
            if (e.mt_set_drum_kit(m_track, k))
                m_project->notifyEdited();
        };
        connect(preset, &Fx::Segmented::picked, this, pickKit);
        connect(whole, &QPushButton::clicked, this, [this, preset, pickKit] { pickKit(preset->current()); });
        showKit();
        m_reload.append(showKit);
        auto *box = new QGroupBox(inner);
        auto *g = new QGridLayout(box);
        g->setHorizontalSpacing(14);
        g->setVerticalSpacing(6);
        g->setContentsMargins(10, 10, 10, 10);
        const QStringList heads{tr("PIECE"), tr("FROM KIT"), tr("LEVEL"), tr("TUNE")};
        for (int i = 0; i < heads.size(); ++i)
            g->addWidget(heading(heads[i], box), 0, i);
        int part = 0;
        for (const rust::String &p : af2::drum_parts()) {
            const QString name = qs(p);
            auto *pad = new DrumPad(project, track, ed.mt_drum_pad_key(static_cast<uint32_t>(part)), name, box);
            pad->setObjectName(QStringLiteral("DrumPad%1").arg(part));
            QStringList fromTips;
            for (const QString &k : kitNames)
                fromTips << tr("%1 from the %2").arg(name, k);
            auto *from = new Fx::Segmented(kitShorts, fromTips, box);
            from->setObjectName(QStringLiteral("DrumFrom%1").arg(part));
            connect(from, &Fx::Segmented::picked, this, [this, part](int k) {
                if (m_project->session()->editor().mt_set_drum_source(m_track, static_cast<uint32_t>(part),
                                                                       static_cast<uint32_t>(k)))
                    m_project->notifyEdited();
            });
            auto *level = new QDoubleSpinBox(box);
            level->setRange(-24, 12);
            level->setSingleStep(0.1);
            level->setSuffix(tr(" dB"));
            level->setDecimals(1);
            level->setKeyboardTracking(false);
            level->setObjectName(QStringLiteral("DrumLevel%1").arg(part));
            level->setToolTip(tr("%1 level").arg(name));
            auto *tune = new QDoubleSpinBox(box);
            tune->setRange(-12, 12);
            tune->setSingleStep(0.1);
            tune->setSuffix(tr(" st"));
            tune->setDecimals(1);
            tune->setKeyboardTracking(false);
            tune->setObjectName(QStringLiteral("DrumTune%1").arg(part));
            tune->setToolTip(tr("%1 tuning in semitones").arg(name));
            auto *reset = new QPushButton(QStringLiteral("\u21BA"), box);
            reset->setObjectName(QStringLiteral("DrumReset%1").arg(part));
            reset->setToolTip(tr("Back to its own level and tuning"));
            reset->setFixedWidth(reset->fontMetrics().horizontalAdvance(QStringLiteral("\u21BA")) + 16);
            // Shows the part as the track has it (and on any change).
            auto show = [this, part, level, tune, reset, from] {
                const int src = m_project->session()->editor().mt_drum_source(m_track, static_cast<uint32_t>(part));
                if (src >= 0)
                    from->setCurrent(src);
                const rust::Vec<float> v = m_project->session()->editor().mt_drum_part(m_track, static_cast<uint32_t>(part));
                const QSignalBlocker b1(level), b2(tune);
                // Only what differs (leaves a box being typed in alone).
                if (level->value() != double(v[0]))
                    level->setValue(v[0]);
                if (tune->value() != double(v[1]))
                    tune->setValue(v[1]);
                reset->setEnabled(v[0] != 0.0f || v[1] != 0.0f);
            };
            show();
            m_reload.append(show);
            auto apply = [this, part, level, tune] {
                editDrum(part, static_cast<float>(level->value()), static_cast<float>(tune->value()), true);
            };
            connect(level, &QDoubleSpinBox::valueChanged, this, apply);
            connect(tune, &QDoubleSpinBox::valueChanged, this, apply);
            connect(reset, &QPushButton::clicked, this, [this, part] { editDrum(part, 0, 0, true); });
            g->addWidget(pad, part + 1, 0);
            g->addWidget(from, part + 1, 1);
            g->addWidget(level, part + 1, 2);
            g->addWidget(tune, part + 1, 3);
            g->addWidget(reset, part + 1, 4);
            ++part;
        }
        g->setColumnStretch(5, 1);
        iv->addWidget(box);
        auto *foot = new QHBoxLayout;
        auto *resetAll = new QPushButton(tr("Reset All Pieces"), inner);
        resetAll->setObjectName("DrumResetAll");
        resetAll->setToolTip(tr("Every piece from the kit, at its own level and tuning"));
        connect(resetAll, &QPushButton::clicked, this, [this] {
            if (m_project->session()->editor().mt_reset_drum_pieces(m_track))
                m_project->notifyEdited();
        });
        auto showResetAll = [this, resetAll] {
            af2::Editor &e = m_project->session()->editor();
            const rust::Vec<int32_t> in = e.mt_instrument(m_track);
            const int k = in.size() == 2 ? in[1] : -1;
            bool set = false;
            for (uint32_t p = 0; p < 6 && k >= 0; ++p) {
                const rust::Vec<float> v = e.mt_drum_part(m_track, p);
                set = set || e.mt_drum_source(m_track, p) != k || v[0] != 0.0f || v[1] != 0.0f;
            }
            resetAll->setEnabled(set);
        };
        showResetAll();
        m_reload.append(showResetAll);
        foot->addWidget(resetAll);
        auto *hint = new QLabel(tr("Press a pad to hear it. Each piece group can come from any kit."), inner);
        QFont hf = hint->font();
        hf.setPixelSize(11);
        hint->setFont(hf);
        hint->setForegroundRole(QPalette::PlaceholderText);
        foot->addWidget(hint, 1);
        iv->addLayout(foot);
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
                if (spin->value() != spin->valueFromText(spin->textFromValue(v)))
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
                if (spin->value() != t.toInt())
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
    // The drawings, where upstream has them: the Waveform after the
    // source's sections, the filter's curve beside its controls, the two
    // envelopes on one drawing after theirs.
    auto boxOf = [&sections](const char *sec) -> QWidget * {
        QGridLayout *g = sections.value(QString::fromLatin1(sec));
        return g ? g->parentWidget() : nullptr;
    };
    auto after = [iv](QWidget *w, QWidget *box) {
        const int at = w ? iv->indexOf(w) : -1;
        iv->insertWidget(at < 0 ? iv->count() : at + 1, box);
    };
    {
        auto *box = new QGroupBox(tr("Waveform"), inner);
        auto *l = new QVBoxLayout(box);
        m_wave = new Drawing(QSize(440, kDrawH), [this](QPainter &p, const QRectF &r) { paintWave(p, r); }, box);
        m_wave->setObjectName(QStringLiteral("SynthWaveform"));
        m_wave->setToolTip(tr("The synth's sound for a held A3 at sustain, and the sound before the filter"));
        l->addWidget(m_wave);
        after(boxOf("Tone"), box);
    }
    if (QGridLayout *g = sections.value(QStringLiteral("Filter"))) {
        m_filter = new Drawing(QSize(kCurveW, kDrawH), [this](QPainter &p, const QRectF &r) { paintFilter(p, r); },
                               g->parentWidget());
        m_filter->setObjectName(QStringLiteral("SynthFilterCurve"));
        m_filter->setFixedWidth(kCurveW);
        m_filter->setToolTip(tr("The filter's response, 20 Hz to 20 kHz"));
        g->addWidget(m_filter, 0, 3, g->rowCount(), 1, Qt::AlignTop);
    }
    {
        auto *box = new QGroupBox(tr("Envelopes"), inner);
        auto *l = new QVBoxLayout(box);
        m_env = new Drawing(QSize(440, 110), [this](QPainter &p, const QRectF &r) { paintEnv(p, r); }, box);
        m_env->setObjectName(QStringLiteral("SynthEnvelopes"));
        m_env->setToolTip(tr("The amp envelope, and the filter envelope (dashed) when it moves the filter or the sync sweep"));
        l->addWidget(m_env);
        after(boxOf("Filter Envelope"), box);
    }
    refreshDrawings();
    connect(project, &Project::changed, this, &InstrumentDialog::reloadControls);
    iv->addStretch();
    auto *scroll = new QScrollArea(this);
    scroll->setWidgetResizable(true);
    scroll->setWidget(inner);
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Close, this);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::accept);
    auto *v = new QVBoxLayout(this);
    v->addWidget(scroll, 1);
    v->addWidget(buttons);
    resize(640, 720);
}

void InstrumentDialog::edit(const QString &key, const QString &value, bool final) {
    af2::Editor &ed = m_project->session()->editor();
    if (!m_gesture) {
        ed.mt_begin_live();
        m_gesture = true;
    }
    ed.mt_synth_set(m_track, Utf8(key), Utf8(value));
    m_project->notifyLive();
    refreshDrawings();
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

// After an undo, a redo or an edit from elsewhere: every control shows
// the track's value again (signals blocked, so nothing is edited back),
// and the drawings follow. Not mid-gesture: the control being moved is
// the source of the value.
void InstrumentDialog::reloadControls() {
    if (!m_gesture) {
        af2::Editor &ed = m_project->session()->editor();
        for (auto it = m_show.cbegin(); it != m_show.cend(); ++it)
            it.value()(qs(ed.mt_synth_get(m_track, Utf8(it.key()))));
        for (const auto &f : m_reload)
            f();
    }
    refreshDrawings();
}

void InstrumentDialog::setControl(const QString &key, const QString &value) {
    edit(key, value, true);
    const rust::String now = m_project->session()->editor().mt_synth_get(m_track, Utf8(key));
    if (auto f = m_show.value(key))
        f(qs(now));
}

// ---- The drawings (upstream's synth_ui.rs)

void InstrumentDialog::refreshDrawings() {
    const rust::Vec<float> v = m_project->session()->editor().mt_synth_preview(m_track);
    m_preview = QVector<float>(v.begin(), v.end());
    for (QWidget *w : {m_wave, m_filter, m_env})
        if (w)
            w->update();
}

double InstrumentDialog::num(const char *key) const {
    return qs(m_project->session()->editor().mt_synth_get(m_track, key)).toDouble();
}

QString InstrumentDialog::text(const char *key) const {
    return qs(m_project->session()->editor().mt_synth_get(m_track, key));
}

// The waveform screen: the output, and the filter's effect as a ghost of
// the sound before it (`scope`).
void InstrumentDialog::paintWave(QPainter &p, const QRectF &rect) {
    const Fx::Colors c = Fx::Colors::of(palette());
    drawScreen(p, rect, c);
    const double mid = rect.center().y();
    p.setPen(QPen(Fx::alpha(c.dim, 60), 1));
    p.drawLine(QPointF(rect.left(), mid), QPointF(rect.right(), mid));
    const qsizetype n = m_preview.size() / 2;
    const float *out = m_preview.constData(), *open = out + n;
    float peak = 1e-4f;
    for (float v : m_preview)
        peak = std::max(peak, std::abs(v));
    const QRectF inner = rect.adjusted(6, 18, -6, -18);
    auto trace = [&](const float *v) {
        QPainterPath path;
        const qsizetype cnt = std::max<qsizetype>(n, 2);
        // At most about two points per pixel.
        const double step = std::max(1.0, cnt / (inner.width() * 2.0));
        for (double i = 0; static_cast<qsizetype>(i) < n; i += step) {
            const auto k = static_cast<qsizetype>(i);
            const QPointF pt(inner.left() + inner.width() * k / double(cnt - 1), mid - v[k] / peak * inner.height() * 0.5);
            if (k == 0)
                path.moveTo(pt);
            else
                path.lineTo(pt);
        }
        return path;
    };
    bool any = false;
    for (qsizetype i = 0; i < n; ++i)
        any = any || std::abs(out[i]) > 1e-5f;
    p.setBrush(Qt::NoBrush);
    if (n > 0) {
        p.setPen(QPen(Fx::alpha(c.dim, 110), 1));
        p.drawPath(trace(open));
    }
    setPx(p, 11);
    if (any) {
        const QPainterPath path = trace(out);
        if (c.dark) {
            // The theme's glow (upstream's default strength).
            p.setPen(QPen(Fx::alpha(c.accent, 40), 5, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
            p.drawPath(path);
        }
        p.setPen(QPen(c.accent, 1.8, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        p.drawPath(path);
    } else {
        p.setPen(c.dim);
        p.drawText(rect, Qt::AlignCenter, n == 0 ? QStringLiteral("…") : tr("silent at sustain"));
    }
    setPx(p, 10);
    label(p, rect, Qt::AlignLeft | Qt::AlignTop, tr("A3 held"), c.dim);
    label(p, rect, Qt::AlignRight | Qt::AlignTop, tr("out"), c.accent);
    label(p, rect, Qt::AlignRight | Qt::AlignBottom, tr("before filter"), Fx::alpha(c.dim, 200));
}

// |H| of the filter at `f` Hz (analog prototypes of the two filters) and
// the low cut's one pole (`response`, `low_cut`), in dB.
double InstrumentDialog::filterDb(double f) const {
    using C = std::complex<double>;
    const double w = f / std::max(1.0, num("cut"));
    const double res = std::clamp(num("res"), 0.0, 1.0);
    const QString type = text("ftype");
    const C s(0.0, w);
    double mag;
    if (text("fkind") != QLatin1String("Ladder")) {
        const double k = 2.0 - 1.9 * res;
        const C den(1.0 - w * w, k * w);
        const C nu = type == QLatin1String("BandPass") ? s : type == QLatin1String("HighPass") ? s * s : C(1.0);
        mag = std::abs(nu / den);
    } else {
        const double k = 3.96 * res;
        const C g = 1.0 / C(1.0, w); // one stage
        const C g2 = g * g, g4 = g2 * g2;
        const C den = 1.0 + k * g4;
        C nu;
        if (type == QLatin1String("BandPass"))
            nu = 4.0 * (g2 - 2.0 * g2 * g + g4);
        else if (type == QLatin1String("HighPass"))
            nu = (1.0 - g) * (1.0 - g) * (1.0 - g) * (1.0 - g);
        else
            nu = g4;
        mag = std::abs(nu / den) * (1.0 + 0.6 * k);
    }
    if (const double fc = num("lowcut"); fc > 0) {
        const double x = f / fc;
        mag *= x / std::sqrt(1.0 + x * x);
    }
    return 20.0 * std::log10(std::max(mag, 1e-6));
}

// The filter's curve: +24 to -48 dB over 20 Hz to 20 kHz, the 0 dB line
// and the cutoff marked, a soft wash under the curve (`filter_curve`).
void InstrumentDialog::paintFilter(QPainter &p, const QRectF &rect) {
    const Fx::Colors c = Fx::Colors::of(palette());
    drawScreen(p, rect, c);
    const double lo = std::log(20.0), hi = std::log(20000.0), top = 24.0, bot = -48.0;
    auto yOf = [&](double db) {
        const double t = std::clamp((db - top) / (bot - top), 0.0, 1.0);
        return rect.top() + 4.0 + t * (rect.height() - 8.0);
    };
    p.setPen(QPen(Fx::alpha(c.dim, 70), 1));
    p.drawLine(QPointF(rect.left(), yOf(0)), QPointF(rect.right(), yOf(0)));
    const double cut = num("cut");
    const double fx = rect.left() + rect.width() * (std::log(std::max(cut, 20.0)) - lo) / (hi - lo);
    p.setPen(QPen(Fx::alpha(c.accent, 60), 1));
    p.drawLine(QPointF(fx, rect.top()), QPointF(fx, rect.bottom()));
    constexpr int n = 96;
    QPainterPath line, wash;
    wash.moveTo(rect.left(), rect.bottom());
    for (int k = 0; k <= n; ++k) {
        const double u = k / double(n);
        const QPointF pt(rect.left() + rect.width() * u, yOf(filterDb(std::exp(lo + (hi - lo) * u))));
        if (k == 0)
            line.moveTo(pt);
        else
            line.lineTo(pt);
        wash.lineTo(pt);
    }
    wash.lineTo(rect.right(), rect.bottom());
    wash.closeSubpath();
    p.save();
    p.setClipRect(rect.adjusted(1, 1, -1, -1));
    p.fillPath(wash, Fx::alpha(c.accent, 26));
    p.setPen(QPen(c.accent, 1.6, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    p.drawPath(line);
    p.restore();
    setPx(p, 10);
    label(p, rect, Qt::AlignLeft | Qt::AlignTop, Fx::fmtUnit(cut, QStringLiteral("Hz")), c.dim);
}

// An envelope as upstream draws it: attack, decay to sustain, held, then
// the release; both envelopes on one time scale (the longer attack +
// decay + release, plus a quarter for the hold). Points in 0..1; the
// first point's x after the path is where the note lets go.
QList<QPointF> InstrumentDialog::envelopePath(bool filter) const {
    const double amp[4] = {num("aa"), num("ad"), num("as"), num("ar")};
    const double filt[4] = {num("fa"), num("fd"), num("fs"), num("fr")};
    const double hold = 0.25;
    auto span = [](const double *e) { return e[0] + e[1] + e[3]; };
    const double total = std::max(std::max(span(amp), span(filt)) * (1.0 + hold), 0.05);
    const double held = std::max(amp[0] + amp[1], filt[0] + filt[1]) + total * hold / (1.0 + hold);
    const double *e = filter ? filt : amp;
    const double a = std::max(e[0], 0.0005), d = std::max(e[1], 0.001), s = e[2], r = std::max(e[3], 0.001);
    auto lvl = [&](double t) { return t < a ? t / a : t < a + d ? 1.0 - (1.0 - s) * (t - a) / d : s; };
    auto to = [&](double t, double v) { return QPointF(std::min(t / total, 1.0), std::clamp(v, 0.0, 1.0)); };
    return {to(0, 0),
            to(std::min(a, held), lvl(std::min(a, held))),
            to(std::min(a + d, held), lvl(std::min(a + d, held))),
            to(held, lvl(held)),
            to(held + r, 0),
            to(held, 0)};
}

// Both envelopes: the amp's lit, the filter's dashed in the second accent
// when it moves something (`env_drawing`).
void InstrumentDialog::paintEnv(QPainter &p, const QRectF &rect) {
    const Fx::Colors c = Fx::Colors::of(palette());
    drawScreen(p, rect, c);
    auto map = [&](const QPointF &u) {
        return QPointF(rect.left() + 4.0 + (rect.width() - 8.0) * u.x(), rect.bottom() - 6.0 - (rect.height() - 14.0) * u.y());
    };
    auto path = [&](bool filter) {
        QList<QPointF> pts = envelopePath(filter);
        pts.removeLast(); // the let-go mark
        QPainterPath pp(map(pts[0]));
        for (qsizetype i = 1; i < pts.size(); ++i)
            pp.lineTo(map(pts[i]));
        return pp;
    };
    const double x = map(envelopePath(false).last()).x();
    p.setPen(QPen(Fx::alpha(c.dim, 50), 1));
    p.drawLine(QPointF(x, rect.top()), QPointF(x, rect.bottom()));
    if (num("fenv") != 0.0 || num("sweep") != 0.0) {
        QPen dash(c.accentAlt, 1.2);
        dash.setDashPattern({4.0 / 1.2, 3.0 / 1.2});
        p.setPen(dash);
        p.drawPath(path(true));
    }
    p.setPen(QPen(c.accent, 1.6, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    p.drawPath(path(false));
    setPx(p, 10);
    label(p, rect, Qt::AlignRight | Qt::AlignTop, tr("amp / filter"), c.dim);
}
