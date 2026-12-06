// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.
#include "dialogs/InstrumentDialog.h"

#include "Project.h"
#include "Session.h"
#include "fx/FxWidgets.h"
#include "rust/cxx.h"
#include "af2_bridge_cxx/lib.h"

#include "Theme.h"

#include <QAbstractButton>
#include <QActionGroup>
#include <QDialogButtonBox>
#include <QDoubleSpinBox>
#include <QGridLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QJsonObject>
#include <QJsonValue>
#include <QKeyEvent>
#include <QLabel>
#include <QMenu>
#include <QPainter>
#include <QPainterPath>
#include <QPushButton>
#include <QScreen>
#include <QScrollArea>
#include <QScrollBar>
#include <QToolButton>
#include <QVBoxLayout>
#include <QWheelEvent>

#include <algorithm>
#include <cmath>
#include <complex>
#include <memory>

namespace {
QString qs(const rust::String &s) { return QString::fromUtf8(s.data(), static_cast<qsizetype>(s.size())); }
struct Utf8 {
    QByteArray b;
    explicit Utf8(const QString &s) : b(s.toUtf8()) {}
    operator rust::Str() const { return rust::Str(b.constData(), static_cast<size_t>(b.size())); }
};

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

// The filter curve's width (synth_ui.rs CURVE_W).
constexpr int kCurveW = 138;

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

// Upstream's synth window grid (synth_ui.rs): the dials' size and the
// column each gets, the gaps between and inside sections, the
// oscillators' wave picker column, the row names' column, a stepped
// switch's height, the gap before a drawing and a section's heading.
constexpr int kKnob = 46, kCell = 72, kGap = 6, kMargin = 8, kPick = 262, kLabelW = 46, kSegH = 22;
constexpr int kDrawGap = 10, kHeadH = 14;

// The readouts upstream's dials give.
QString secs(double v) {
    return v < 1.0 ? QStringLiteral("%1 ms").arg(v * 1000.0, 0, 'f', 0) : QStringLiteral("%1 s").arg(v, 0, 'f', 2);
}
QString pct(double v) { return QStringLiteral("%1%").arg(v * 100.0, 0, 'f', 0); }
QString plain(double v) { return QString::number(v, 'f', 2); }
QString hz(double v) { return Fx::fmtUnit(v, QStringLiteral("Hz")); }
QString cents(double v) { return QString::asprintf("%+.0f ct", v); }
QString oct(double v) { return QString::asprintf("%+.1f oct", v); }
// A whole number: signed ("+2"), a count ("#": "8") or with its unit.
Fx::Format whole(const QString &unit) {
    return [unit](double v) {
        const long n = std::lround(v);
        if (unit.isEmpty())
            return QString::asprintf("%+ld", n);
        if (unit == QLatin1String("#"))
            return QString::number(n);
        return QStringLiteral("%1 %2").arg(n).arg(unit);
    };
}

// A synth dial: upstream's knob (Fx::Dial: drag, wheel, double-click for
// the default, a value box to type in), and the keys: the arrows step
// (Shift: finer), Page Up and Down take bigger steps, Home and End go to
// the ends, Delete back to the default. A whole-number control steps by
// one.
class SynthDial : public Fx::Dial {
public:
    SynthDial(double lo, double hi, double def, bool log, bool whole, const QString &label, Fx::Format fmt,
              QWidget *parent)
        : Fx::Dial(lo, hi, def, log, kKnob, label, {}, std::move(fmt), parent), m_lo(lo), m_hi(hi), m_def(def),
          m_log(log), m_whole(whole) {}

protected:
    void keyPressEvent(QKeyEvent *e) override {
        const double v0 = value();
        const bool fine = e->modifiers() & Qt::ShiftModifier;
        auto step = [&](double n) {
            if (m_whole)
                return std::clamp(std::round(v0) + n, m_lo, m_hi);
            return Fx::fromPos(Fx::toPos(v0, m_lo, m_hi, m_log) + n * (fine ? 0.002 : 0.01), m_lo, m_hi, m_log);
        };
        double v = v0;
        switch (e->key()) {
        case Qt::Key_Up:
        case Qt::Key_Right: v = step(1); break;
        case Qt::Key_Down:
        case Qt::Key_Left: v = step(-1); break;
        case Qt::Key_PageUp: v = step(m_whole ? 3 : 10); break;
        case Qt::Key_PageDown: v = step(m_whole ? -3 : -10); break;
        case Qt::Key_Home: v = m_lo; break;
        case Qt::Key_End: v = m_hi; break;
        case Qt::Key_Delete:
        case Qt::Key_Backspace: v = m_def; break;
        default: return Fx::Dial::keyPressEvent(e);
        }
        e->accept();
        if (v != v0) {
            setValue(v);
            Q_EMIT edited(v, true);
        }
    }
    void wheelEvent(QWheelEvent *e) override {
        if (!m_whole)
            return Fx::Dial::wheelEvent(e);
        e->accept();
        const int dy = e->angleDelta().y();
        const double v = std::clamp(std::round(value()) + (dy > 0 ? 1 : -1), m_lo, m_hi);
        if (dy != 0 && v != value()) {
            setValue(v);
            Q_EMIT edited(v, true);
        }
    }

private:
    double m_lo, m_hi, m_def;
    bool m_log, m_whole;
};

// A numbered section's frame (synth_ui.rs `section`): raised a little
// from the window, its step number in the accent before its title; lay
// its contents out in body().
class Section : public QFrame {
public:
    Section(const QString &step, const QString &title, QWidget *parent)
        : QFrame(parent), m_step(step), m_title(title) {
        m_body = new QVBoxLayout(this);
        m_body->setContentsMargins(kMargin, kMargin + kHeadH + kGap, kMargin, kMargin);
        m_body->setSpacing(kGap);
    }
    QVBoxLayout *body() const { return m_body; }

protected:
    void paintEvent(QPaintEvent *) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        const Fx::Colors c = Fx::Colors::of(palette());
        // A bevelled theme's sections are square.
        const QJsonValue bevel = Theme::instance()->look().value(QStringLiteral("bevel"));
        const double round = bevel.isUndefined() || bevel.isNull() ? 5.0 : 0.0;
        p.setBrush(Fx::mix(c.raised, Theme::instance()->colors().system ? c.panel : c.background, 0.35));
        p.setPen(QPen(Fx::alpha(c.border, 220), 1));
        p.drawRoundedRect(QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5), round, round);
        QFont f = font();
        f.setPixelSize(11);
        f.setBold(true);
        p.setFont(f);
        double x = kMargin;
        if (!m_step.isEmpty()) {
            p.setPen(c.accent);
            p.drawText(QRectF(x, kMargin, width(), kHeadH), Qt::AlignLeft | Qt::AlignVCenter, m_step);
            x += QFontMetricsF(f).horizontalAdvance(m_step) + 6;
        }
        f.setLetterSpacing(QFont::AbsoluteSpacing, 2.0);
        p.setFont(f);
        p.setPen(c.dim);
        p.drawText(QRectF(x, kMargin, width() - x - kMargin, kHeadH), Qt::AlignLeft | Qt::AlignVCenter,
                   m_title.toUpper());
    }

private:
    QString m_step, m_title;
    QVBoxLayout *m_body;
};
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
    if (!drums && ed.mt_soundfont(track).on) {
        // As upstream: a SoundFont plays this track, nothing here shapes it.
        auto *note = new QLabel(
            tr("This track plays a SoundFont. Pick the built-in synth as its instrument to shape it here."), inner);
        note->setForegroundRole(QPalette::PlaceholderText);
        note->setWordWrap(true);
        iv->addWidget(note);
    } else {
        if (!drums)
            setWindowTitle(tr("Synth: %1").arg(name));
        buildSynth(inner, iv);
    }
    refreshDrawings();
    connect(project, &Project::changed, this, &InstrumentDialog::reloadControls);
    iv->addStretch();
    auto *scroll = new QScrollArea(this);
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setWidget(inner);
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Close, this);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::accept);
    auto *v = new QVBoxLayout(this);
    v->addWidget(scroll, 1);
    v->addWidget(buttons);
    // The whole window where the screen has room for it, else scrolled.
    const QSize want = inner->sizeHint() + QSize(2 * kMargin + scroll->verticalScrollBar()->sizeHint().width() + 24,
                                                 buttons->sizeHint().height() + 2 * kMargin + 24);
    const QRect avail = screen() ? screen()->availableGeometry() : QRect(0, 0, 1280, 900);
    resize(std::min(want.width(), avail.width() - 40), std::min(want.height(), avail.height() - 60));
}

// The synth as upstream's synth_ui.rs lays it out: the model row, then
// three bands of numbered sections, every band the same width and its
// sections as tall as the tallest, the dials on one grid.
void InstrumentDialog::buildSynth(QWidget *parent, QVBoxLayout *into) {
    auto *synth = new QWidget(parent);
    synth->setObjectName(QStringLiteral("Synth"));
    auto *sv = new QVBoxLayout(synth);
    sv->setContentsMargins(0, 0, 0, 0);
    sv->setSpacing(kGap);
    into->addWidget(synth);

    // The model: its picker (grouped as upstream lists them), "edited"
    // with Revert once a control has moved, and what it is.
    {
        QStringList names, blurbs, groups;
        for (const rust::String &m : af2::synth_models())
            names << qs(m);
        for (const rust::String &b : af2::synth_model_blurbs())
            blurbs << qs(b);
        for (const rust::String &g : af2::synth_model_groups())
            groups << qs(g);
        auto *row = new QHBoxLayout;
        row->setSpacing(8);
        auto *caps = new QLabel(tr("MODEL"), synth);
        QFont cf = caps->font();
        cf.setPixelSize(12);
        cf.setBold(true);
        cf.setLetterSpacing(QFont::AbsoluteSpacing, 2.0);
        caps->setFont(cf);
        QPalette cp = caps->palette();
        cp.setColor(QPalette::WindowText, cp.color(QPalette::Highlight));
        caps->setPalette(cp);
        row->addWidget(caps);
        auto *pick = new QToolButton(synth);
        pick->setObjectName(QStringLiteral("SynthModel"));
        pick->setPopupMode(QToolButton::InstantPopup);
        pick->setToolButtonStyle(Qt::ToolButtonTextOnly);
        pick->setMinimumWidth(170);
        QFont pf = pick->font();
        pf.setBold(true);
        pick->setFont(pf);
        auto *menu = new QMenu(pick);
        menu->setToolTipsVisible(true);
        auto *grp = new QActionGroup(menu);
        QList<QAction *> actions;
        QStringList order;
        for (const QString &g : groups)
            if (!order.contains(g))
                order << g;
        for (const QString &g : order) {
            menu->addSection(tr(g.toUtf8().constData()));
            for (int k = 0; k < names.size(); ++k) {
                if (groups.value(k) != g)
                    continue;
                QAction *a = menu->addAction(names[k]);
                a->setCheckable(true);
                a->setToolTip(blurbs.value(k));
                a->setData(k);
                grp->addAction(a);
                connect(a, &QAction::triggered, this, [this, k] {
                    if (m_project->session()->editor().mt_set_synth(m_track, static_cast<uint32_t>(k)))
                        m_project->notifyEdited();
                });
            }
        }
        pick->setMenu(menu);
        row->addWidget(pick);
        auto *edited = new QLabel(tr("edited"), synth);
        edited->setObjectName(QStringLiteral("SynthModelEdited"));
        QFont ef = edited->font();
        ef.setItalic(true);
        edited->setFont(ef);
        edited->setForegroundRole(QPalette::PlaceholderText);
        row->addWidget(edited);
        auto *revert = new QPushButton(tr("Revert"), synth);
        revert->setObjectName(QStringLiteral("SynthModelRevert"));
        connect(revert, &QPushButton::clicked, this, [this] {
            af2::Editor &e = m_project->session()->editor();
            const rust::Vec<int32_t> in = e.mt_instrument(m_track);
            if (!in.empty() && e.mt_set_synth(m_track, static_cast<uint32_t>(in[0])))
                m_project->notifyEdited();
        });
        row->addWidget(revert);
        auto *blurb = new QLabel(synth);
        blurb->setObjectName(QStringLiteral("SynthModelBlurb"));
        QFont bf = blurb->font();
        bf.setPixelSize(11);
        bf.setItalic(true);
        blurb->setFont(bf);
        blurb->setForegroundRole(QPalette::PlaceholderText);
        row->addWidget(blurb);
        row->addStretch();
        sv->addLayout(row);
        auto showModel = [this, pick, menu, edited, revert, blurb, names, blurbs] {
            af2::Editor &e = m_project->session()->editor();
            const rust::Vec<int32_t> in = e.mt_instrument(m_track);
            const int k = in.empty() ? 0 : in[0];
            pick->setText(names.value(k));
            for (QAction *a : menu->actions())
                if (a->isCheckable())
                    a->setChecked(a->data().toInt() == k);
            const bool changed = e.mt_synth_model_edited(m_track);
            edited->setVisible(changed);
            revert->setVisible(changed);
            revert->setToolTip(tr("Back to %1 as it comes").arg(names.value(k)));
            blurb->setText(blurbs.value(k));
        };
        showModel();
        m_reload.append(showModel);
    }

    // Each control's range, default and full name, from the bridge's table.
    QHash<QString, af2::SynthParam> params;
    for (const af2::SynthParam &p : af2::synth_params())
        params.insert(qs(p.key), p);
    // A dial's height (dial, name and value box): the rows' height.
    const int kh = SynthDial(0, 1, 0, false, false, QStringLiteral("x"), {}, nullptr).sizeHint().height();

    // A dial for control `key` (upstream's knob / knob_i): its range from
    // the table, the name and readout upstream gives it. Whole-number
    // controls take `wholeDef` as their default.
    auto dial = [&](QWidget *at, const char *key, const char *label, Fx::Format fmt, double wholeDef = 0) -> QWidget * {
        const QString k = QString::fromLatin1(key);
        const af2::SynthParam p = params.value(k);
        const bool whole = p.kind == 1;
        auto *d = new SynthDial(p.min, p.max, whole ? wholeDef : p.def, p.log, whole, tr(label), std::move(fmt), at);
        d->setObjectName(QStringLiteral("Synth_") + k);
        d->setToolTip(tr(qs(p.label).toUtf8().constData()));
        auto last = std::make_shared<int>(0);
        auto dragged = std::make_shared<bool>(false);
        auto show = [d, last](const QString &t) {
            d->setValue(t.toDouble());
            *last = static_cast<int>(std::lround(t.toDouble()));
        };
        show(text(key));
        m_show.insert(k, show);
        if (!whole) {
            connect(d, &Fx::Dial::edited, this, [this, k](double v, bool final) {
                if (k == QLatin1String("cbits") && v > 0 && v < 1)
                    v = 0; // below one bit means off
                edit(k, QString::number(v, 'g', 8), final);
            });
            return d;
        }
        const int lo = static_cast<int>(p.min), hi = static_cast<int>(p.max);
        connect(d, &Fx::Dial::edited, this, [this, k, d, last, dragged, lo, hi](double v, bool final) {
            // Whole steps: a drag sends each step it crosses; a turn of the
            // value box's wheel too small to reach the next still takes it.
            int n = static_cast<int>(std::lround(v));
            if (!final) {
                *dragged = true;
                if (n != *last) {
                    *last = n;
                    edit(k, QString::number(n), false);
                }
                return;
            }
            if (!*dragged && n == *last && std::abs(v - n) > 1e-9)
                n = std::clamp(*last + (v > *last ? 1 : -1), lo, hi);
            *dragged = false;
            *last = n;
            edit(k, QString::number(n), true);
            d->setValue(n);
        });
        return d;
    };
    // A stepped switch over choice control `key`'s `values`.
    auto steps = [&](QWidget *at, const char *key, const QStringList &values, const QStringList &shown,
                     const QStringList &tips = {}) -> QWidget * {
        const QString k = QString::fromLatin1(key);
        auto *s = new Fx::Segmented(shown, tips, at);
        s->setObjectName(QStringLiteral("Synth_") + k);
        auto show = [s, values](const QString &t) { s->setCurrent(std::max<qsizetype>(0, values.indexOf(t))); };
        show(text(key));
        m_show.insert(k, show);
        connect(s, &Fx::Segmented::picked, this, [this, k, values](int i) { edit(k, values.value(i), true); });
        return s;
    };
    // One cell `w` wide and a dial high, `w` centred in it (upstream's
    // cell, cell_mid).
    auto cell = [&](QHBoxLayout *row, QWidget *w, int width = kCell, Qt::Alignment v = Qt::AlignTop) {
        auto *box = new QWidget(w->parentWidget());
        box->setFixedSize(width, kh);
        auto *l = new QVBoxLayout(box);
        l->setContentsMargins(0, 0, 0, 0);
        w->setParent(box);
        l->addWidget(w, 0, Qt::AlignHCenter | v);
        row->addWidget(box);
    };
    auto newRow = [](QVBoxLayout *in) {
        auto *r = new QHBoxLayout;
        r->setSpacing(0);
        r->setContentsMargins(0, 0, 0, 0);
        in->addLayout(r);
        return r;
    };
    // A dim caption a stepped switch high (keeps the dials level with
    // those of sections with a switch above them).
    auto caption = [&](Section *sec, const QString &t) {
        auto *l = new QLabel(t, sec);
        QFont f = l->font();
        f.setPixelSize(11);
        f.setItalic(true);
        l->setFont(f);
        l->setForegroundRole(QPalette::PlaceholderText);
        l->setFixedHeight(kSegH);
        sec->body()->addWidget(l);
        return l;
    };
    // A row's name in the accent, `w` wide and a dial high.
    auto accentLabel = [](const QString &t, QWidget *at) {
        auto *l = new QLabel(t, at);
        QFont f = l->font();
        f.setPixelSize(11);
        f.setBold(true);
        l->setFont(f);
        QPalette lp = l->palette();
        lp.setColor(QPalette::WindowText, lp.color(QPalette::Highlight));
        l->setPalette(lp);
        return l;
    };
    auto newBand = [&](const char *key) {
        auto *b = new QWidget(synth);
        b->setObjectName(QStringLiteral("SynthBand_") + QLatin1String(key));
        auto *h = new QHBoxLayout(b);
        h->setContentsMargins(0, 0, 0, 0);
        h->setSpacing(kGap);
        sv->addWidget(b);
        m_bands.append(b);
        return h;
    };
    auto newSection = [&](QHBoxLayout *band, const QString &step, const char *title, int lead, int cols) {
        auto *sec = new Section(step, tr(title), band->parentWidget());
        sec->setObjectName(QStringLiteral("SynthSection_") + QString::fromLatin1(title).remove(' '));
        if (cols >= 0) {
            sec->setFixedWidth(2 * kMargin + lead + cols * kCell);
            band->addWidget(sec);
        } else {
            sec->setMinimumWidth(2 * kMargin + lead);
            band->addWidget(sec, 1);
        }
        return sec;
    };
    const QStringList waves{QStringLiteral("Sine"), QStringLiteral("Triangle"), QStringLiteral("Saw"),
                            QStringLiteral("Square"), QStringLiteral("Pulse")};
    const QStringList waveNames{tr("Sine"), tr("Tri"), tr("Saw"), tr("Square"), tr("Pulse")};
    const int drawH = 2 * kh + kGap;

    // The source and what it looks like…
    {
        QHBoxLayout *band = newBand("src");
        Section *osc = newSection(band, QStringLiteral("1"), "Oscillators", kPick, 4);
        auto wavePick = [&](QHBoxLayout *row, const QString &name, QWidget *picker) {
            auto *col = new QWidget(osc);
            col->setFixedSize(kPick, kh);
            auto *l = new QVBoxLayout(col);
            l->setContentsMargins(0, 0, 0, 0);
            l->setSpacing(4);
            l->addStretch();
            l->addWidget(accentLabel(name, col));
            picker->setParent(col);
            l->addWidget(picker, 0, Qt::AlignLeft);
            l->addStretch();
            row->addWidget(col);
        };
        QHBoxLayout *r1 = newRow(osc->body());
        wavePick(r1, tr("OSC 1"), steps(osc, "wave", waves, waveNames));
        cell(r1, dial(osc, "o1oct", "Octave", whole(QString()), 0));
        cell(r1, dial(osc, "o1semi", "Semi", whole(QString()), 0));
        cell(r1, dial(osc, "o1fine", "Fine", cents));
        cell(r1, dial(osc, "o1lvl", "Level", pct));
        r1->addStretch();
        QHBoxLayout *r2 = newRow(osc->body());
        wavePick(r2, tr("OSC 2"),
                 steps(osc, "o2wave", QStringList{QString()} + waves, QStringList{tr("Same")} + waveNames,
                       {tr("The same wave as oscillator 1")}));
        cell(r2, dial(osc, "o2oct", "Octave", whole(QString()), 0));
        cell(r2, dial(osc, "o2semi", "Semi", whole(QString()), 0));
        cell(r2, dial(osc, "o2fine", "Detune", cents));
        cell(r2, dial(osc, "o2lvl", "Level", pct));
        r2->addStretch();
        osc->body()->addStretch();

        // What colours the oscillators: pulse width, sub, noise, sync, FM.
        Section *tone = newSection(band, QStringLiteral("2"), "Tone", 0, 5);
        QHBoxLayout *t1 = newRow(tone->body());
        cell(t1, dial(tone, "pw", "Pulse W", pct));
        cell(t1, dial(tone, "sub", "Sub", pct));
        cell(t1, dial(tone, "noise", "Noise", pct));
        cell(t1, dial(tone, "air", "Air", pct));
        {
            auto *sync = new Fx::Lamp(tr("Sync"), tone);
            sync->setObjectName(QStringLiteral("Synth_sync"));
            sync->setToolTip(tr("Oscillator 2 restarts with every cycle of oscillator 1"));
            auto show = [sync](const QString &t) { sync->setOn(t == QLatin1String("true")); };
            show(text("sync"));
            m_show.insert(QStringLiteral("sync"), show);
            connect(sync, &Fx::Lamp::toggled, this,
                    [this](bool on) { edit(QStringLiteral("sync"), on ? "true" : "false", true); });
            cell(t1, sync, kCell, Qt::AlignVCenter);
        }
        t1->addStretch();
        QHBoxLayout *t2 = newRow(tone->body());
        cell(t2, dial(tone, "fm", "FM", plain));
        cell(t2, dial(tone, "fmr", "FM Ratio", [](double v) { return QStringLiteral("%1x").arg(v, 0, 'f', 2); }));
        cell(t2, dial(tone, "fm2", "FM 2", plain));
        cell(t2, dial(tone, "fmd", "FM Decay", secs));
        cell(t2, dial(tone, "sweep", "Sync Sweep", [](double v) { return QString::asprintf("%+.1f st", v); }));
        t2->addStretch();
        tone->body()->addStretch();

        Section *scope = newSection(band, QString(), "Waveform", 120, -1);
        m_wave = new Drawing(QSize(240, drawH), [this](QPainter &p, const QRectF &r) { paintWave(p, r); }, scope);
        m_wave->setObjectName(QStringLiteral("SynthWaveform"));
        m_wave->setMinimumWidth(100);
        m_wave->setToolTip(tr("The synth's sound for a held A3 at sustain, and the sound before the filter"));
        scope->body()->addWidget(m_wave);
        scope->body()->addStretch();
    }
    // …then what shapes it, and the envelopes that move it…
    {
        QHBoxLayout *band = newBand("shape");
        Section *filt = newSection(band, QStringLiteral("3"), "Filter", kDrawGap + kCurveW, 4);
        auto *types = new QHBoxLayout;
        types->setSpacing(8);
        types->addWidget(steps(filt, "ftype", {QStringLiteral("LowPass"), QStringLiteral("HighPass"), QStringLiteral("BandPass")},
                               {tr("Low-pass"), tr("High-pass"), tr("Band-pass")}));
        types->addWidget(steps(filt, "fkind", {QStringLiteral("Classic"), QStringLiteral("Ladder")},
                               {QStringLiteral("12 dB"), tr("24 dB Ladder")},
                               {tr("The original 2-pole state-variable filter"), tr("A 4-pole ladder with drive")}));
        types->addStretch();
        filt->body()->addLayout(types);
        auto *split = new QHBoxLayout;
        split->setSpacing(0);
        auto *dials = new QVBoxLayout;
        dials->setSpacing(kGap);
        QHBoxLayout *f1 = newRow(dials);
        cell(f1, dial(filt, "cut", "Cutoff", hz));
        cell(f1, dial(filt, "res", "Resonance", pct));
        cell(f1, dial(filt, "drive", "Drive", pct));
        cell(f1, dial(filt, "lowcut", "Low Cut", [](double v) { return v < 1.0 ? tr("Off") : hz(v); }));
        QHBoxLayout *f2 = newRow(dials);
        cell(f2, dial(filt, "fenv", "Env Amt", oct));
        cell(f2, dial(filt, "ktrk", "Key Track", pct));
        cell(f2, dial(filt, "fvel", "Velocity", oct));
        f2->addStretch();
        split->addLayout(dials);
        split->addSpacing(kDrawGap);
        m_filter = new Drawing(QSize(kCurveW, drawH), [this](QPainter &p, const QRectF &r) { paintFilter(p, r); }, filt);
        m_filter->setObjectName(QStringLiteral("SynthFilterCurve"));
        m_filter->setFixedWidth(kCurveW);
        m_filter->setToolTip(tr("The filter's response, 20 Hz to 20 kHz"));
        split->addWidget(m_filter, 0, Qt::AlignTop);
        filt->body()->addLayout(split);
        filt->body()->addStretch();

        // The output stage: level, how velocity sets loudness, accents.
        Section *amp = newSection(band, QStringLiteral("4"), "Amp", 0, 3);
        caption(amp, tr("output"));
        QHBoxLayout *a1 = newRow(amp->body());
        cell(a1, dial(amp, "gain", "Level", [](double v) { return QStringLiteral("%1 dB").arg(v, 0, 'f', 1); }));
        cell(a1, dial(amp, "vel", "Velocity", pct));
        cell(a1, dial(amp, "curve", "Curve", [](double v) { return v <= 0.0 ? tr("Line") : pct(v); }));
        a1->addStretch();
        QHBoxLayout *a2 = newRow(amp->body());
        cell(a2, dial(amp, "accent", "Accent", pct));
        {
            auto *l = new QLabel(tr("loud notes\n(vel 100+)"), amp);
            QFont f = l->font();
            f.setPixelSize(10);
            l->setFont(f);
            l->setAlignment(Qt::AlignCenter);
            l->setForegroundRole(QPalette::PlaceholderText);
            cell(a2, l, kCell, Qt::AlignVCenter);
        }
        a2->addStretch();
        amp->body()->addStretch();

        Section *env = newSection(band, QStringLiteral("5"), "Envelopes", kLabelW + 4 * kCell + kDrawGap + 60, -1);
        caption(env, tr("amp ——   filter - - -"));
        auto *esplit = new QHBoxLayout;
        esplit->setSpacing(0);
        auto *erows = new QVBoxLayout;
        erows->setSpacing(kGap);
        auto rowName = [&](QHBoxLayout *row, const QString &t) {
            QLabel *l = accentLabel(t, env);
            l->setFixedSize(kLabelW, kh);
            l->setAlignment(Qt::AlignCenter);
            row->addWidget(l);
        };
        QHBoxLayout *e1 = newRow(erows);
        rowName(e1, tr("AMP"));
        cell(e1, dial(env, "aa", "Attack", secs));
        cell(e1, dial(env, "ad", "Decay", secs));
        cell(e1, dial(env, "as", "Sustain", pct));
        cell(e1, dial(env, "ar", "Release", secs));
        QHBoxLayout *e2 = newRow(erows);
        rowName(e2, tr("FILTER"));
        cell(e2, dial(env, "fa", "Attack", secs));
        cell(e2, dial(env, "fd", "Decay", secs));
        cell(e2, dial(env, "fs", "Sustain", pct));
        cell(e2, dial(env, "fr", "Release", secs));
        esplit->addLayout(erows);
        esplit->addSpacing(kDrawGap);
        m_env = new Drawing(QSize(160, drawH), [this](QPainter &p, const QRectF &r) { paintEnv(p, r); }, env);
        m_env->setObjectName(QStringLiteral("SynthEnvelopes"));
        m_env->setMinimumWidth(60);
        m_env->setToolTip(tr("The amp envelope, and the filter envelope (dashed) when it moves the filter or the sync sweep"));
        esplit->addWidget(m_env, 1, Qt::AlignTop);
        env->body()->addLayout(esplit);
        env->body()->addStretch();
    }
    // …then the LFO, how notes take voices, and the effect after it all.
    {
        QHBoxLayout *band = newBand("play");
        Section *lfo = newSection(band, QStringLiteral("6"), "LFO", 0, 7);
        lfo->body()->addWidget(steps(lfo, "lshape",
                                     {QStringLiteral("Sine"), QStringLiteral("Triangle"), QStringLiteral("Square"),
                                      QStringLiteral("Saw"), QStringLiteral("SampleHold")},
                                     {tr("Sine"), tr("Tri"), tr("Square"), tr("Saw"), tr("S&H")},
                                     {QString(), QString(), QString(), QString(),
                                      tr("Sample and hold: a new random level each cycle")}),
                               0, Qt::AlignLeft);
        QHBoxLayout *l1 = newRow(lfo->body());
        const Fx::Format perSec = [](double v) { return QStringLiteral("%1 Hz").arg(v, 0, 'f', 2); };
        cell(l1, dial(lfo, "lrate", "Rate", perSec));
        cell(l1, dial(lfo, "ldepth", "Depth", pct));
        cell(l1, dial(lfo, "lwheel", "Mod Wheel", pct));
        cell(l1, dial(lfo, "lpitch", "Pitch", [](double v) { return QString::asprintf("%+.2f st", v); }));
        cell(l1, dial(lfo, "lfilt", "Filter", oct));
        cell(l1, dial(lfo, "lpwm", "PWM", pct));
        cell(l1, dial(lfo, "lamp", "Amp", pct));
        l1->addStretch();
        lfo->body()->addStretch();

        Section *voice = newSection(band, QStringLiteral("7"), "Voice", 0, 6);
        voice->body()->addWidget(
            steps(voice, "mode", {QStringLiteral("Poly"), QStringLiteral("Mono"), QStringLiteral("Legato")},
                  {tr("Poly"), tr("Mono"), tr("Legato")},
                  {tr("Every note its own voice"), tr("One voice; each note starts the envelopes again"),
                   tr("One voice; notes played over a held one glide to it without starting again (slide)")}),
            0, Qt::AlignLeft);
        QHBoxLayout *v1 = newRow(voice->body());
        const af2::SynthParam voices = params.value(QStringLiteral("voices"));
        cell(v1, dial(voice, "voices", "Voices", whole(QStringLiteral("#")), voices.max));
        cell(v1, dial(voice, "glide", "Glide", secs));
        cell(v1, dial(voice, "unison", "Unison", whole(QStringLiteral("#")), 1));
        cell(v1, dial(voice, "spread", "Spread", cents));
        cell(v1, dial(voice, "width", "Width", pct));
        cell(v1, dial(voice, "bend", "Bend", [](double v) { return QString::asprintf("\u00B1%.0f st", v); }));
        v1->addStretch();
        voice->body()->addStretch();

        Section *fx = newSection(band, QStringLiteral("8"), "Effects", 3 * kCell, -1);
        const Fx::Format offPct = [](double v) { return v <= 0.0 ? tr("Off") : pct(v); };
        caption(fx, tr("chorus"));
        QHBoxLayout *x1 = newRow(fx->body());
        cell(x1, dial(fx, "chorus", "Mix", pct));
        cell(x1, dial(fx, "crate", "Rate", perSec));
        cell(x1, dial(fx, "cdepth", "Depth", pct));
        x1->addStretch();
        caption(fx, tr("echo"));
        QHBoxLayout *x2 = newRow(fx->body());
        cell(x2, dial(fx, "echo", "Mix", offPct));
        cell(x2, dial(fx, "etime", "Time", secs));
        cell(x2, dial(fx, "efb", "Feedback", pct));
        x2->addStretch();
        caption(fx, tr("analog · crush"));
        QHBoxLayout *x3 = newRow(fx->body());
        cell(x3, dial(fx, "analog", "Analog", offPct));
        cell(x3, dial(fx, "cbits", "Bits", [](double v) { return v < 1.0 ? tr("Off") : QStringLiteral("%1 bit").arg(v, 0, 'f', 0); }));
        cell(x3, dial(fx, "cdown", "Downsample",
                      [](double v) { return v <= 1.01 ? tr("Off") : QStringLiteral("\u00F7%1").arg(v, 0, 'f', 1); }));
        x3->addStretch();
        fx->body()->addStretch();
    }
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
