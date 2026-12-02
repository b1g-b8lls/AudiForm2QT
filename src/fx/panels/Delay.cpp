// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.
// Ported from AudiForm 2's app/src/fx_windows (delay.rs),
// © The Audiform2 contributors, GPL-3.0-or-later.
//
// The Delay and Echo faceplate, after the lead's Audiform Delay window
// (DelayPanel.svelte), driving `af.echo`. Across the top, the kind tabs
// (Digital, Tape, Analog, Simple) and the Tempo and Ping-pong switches
// (for Simple, whether times show in ms or samples). In the middle, the
// big Time dial (the note value when following the tempo) and Feedback
// dial either side of a lit display: the time (or the note, the tempo
// and the ms) over the repeats fading away, alternating up and down when
// they ping-pong, and a "Use session BPM" button when the slot's tempo
// is not the session's. Below, framed groups of small dials:
// Modulation (Depth, Wow on Tape; Rate), Filters, Machine (the Analog
// dial, Tape and Analog only), Room (the spread used on a speaker bed)
// and Output.
//
// Simple shows the two sides' times (ms, or samples at the session
// rate) and a Left and a Right group instead, each with its Time and
// Mix dials and an Invert switch.
//
// Each kind has its own faceplate, as in Audiform: Tape a warm brown
// with an amber light, Analog a dark red with a red one (the colours of
// Audiform's faceplate.css); Digital and Simple keep the theme's.
#include "fx/panels/Panels.h"

#include <QCoreApplication>
#include <QFontDatabase>
#include <QHBoxLayout>
#include <QPainter>
#include <QPushButton>
#include <QStackedWidget>
#include <QVBoxLayout>

#include <algorithm>
#include <array>
#include <cmath>

#include "fx/FxModel.h"
#include "fx/FxParts.h"
#include "fx/FxWidgets.h"

namespace Fx::Panels {

// The faceplate pieces space.rs lends (defined in Space.cpp).
namespace space {
QColor fade(const QColor &c, double f);
QString secs(double ms);
QPalette paletteOf(const QPalette &base, const Colors &c);
void applyTint(QWidget *root, const QPalette &p);
Canvas *screen(FxModel *m, QSize size, std::function<QString()> big, std::function<QString()> small,
               std::function<void(QPainter &, const QRectF &, const QColor &, const Colors &)> draw, QWidget *parent);
QWidget *spatialNote(const QString &text, QWidget *parent);
QStackedWidget *pages(FxModel *m, const QString &key, int count, std::function<int(double)> pageOf,
                      std::function<QWidget *(int, QWidget *)> build, QWidget *parent);
void setMany(FxModel *m, const QList<QPair<QString, double>> &vals);
Dial *steppedDial(FxModel *m, const QString &key, int size, const QString &label, const QList<double> &marks,
                  Format fmt, QWidget *parent);
} // namespace space

namespace {

using namespace space;

// The kinds (af2_fx echo).
constexpr int kTape = 1, kBbd = 2, kSimple = 3;

const std::array<const char *, 4> kKindTips = {
    QT_TRANSLATE_NOOP("Fx", "Clean repeats, each a copy of the last"),
    QT_TRANSLATE_NOOP("Fx", "A tape loop: wow, flutter and saturation, each pass a little darker"),
    QT_TRANSLATE_NOOP("Fx", "A bucket-brigade delay: darker repeats that clip softly"),
    QT_TRANSLATE_NOOP("Fx", "Each side moved by its own time, early or late, with its own mix and polarity: for "
                            "lining up or widening"),
};

const std::array<const char *, 4> kSubs = {
    QT_TRANSLATE_NOOP("Fx", "clean repeats"),
    QT_TRANSLATE_NOOP("Fx", "wow, flutter and saturation"),
    QT_TRANSLATE_NOOP("Fx", "dark repeats that clip softly"),
    QT_TRANSLATE_NOOP("Fx", "each side early or late"),
};

// Each note's length in beats (quarter notes): T is two thirds, D one
// and a half times the plain note (af2_fx echo BEATS).
const std::array<double, 16> kBeats = {1.0 / 16, 1.0 / 12, 1.0 / 8, 1.0 / 6, 1.0 / 4, 3.0 / 8, 1.0 / 3, 1.0 / 2,
                                       3.0 / 4,  2.0 / 3,  1.0,     1.5,     2.0,     3.0,     4.0,     8.0};

// The display between the big dials.
constexpr int kDisplay = 256;
constexpr int kW = 2 * kSide + kDisplay + 2 * kGap;
// Simple's dials.
constexpr int kSimpleKnob = 72;

// The theme as this kind's faceplate has it: Tape and Analog in their
// own colours (face, lower face, lettering, light), the others as they
// are.
QPalette tint(const QPalette &base, int kind) {
    QRgb face, face2, ink, glow;
    if (kind == kTape) {
        face = 0x3a2c1e, face2 = 0x221911, ink = 0xf1e2c6, glow = 0xf0b35a;
    } else if (kind == kBbd) {
        face = 0x331d1f, face2 = 0x1c1011, ink = 0xf0d6d2, glow = 0xff6b5e;
    } else {
        return base;
    }
    const QColor f(face), f2(face2), in(ink), gl(glow), black(0, 0, 0), white(255, 255, 255);
    Colors t = Colors::of(base);
    t.dark = true;
    t.raised = f;
    t.background = f2;
    t.panel = mix(f, f2, 0.5);
    t.well = mix(f2, black, 0.6);
    t.border = mix(f2, black, 0.55);
    t.text = in;
    t.dim = mix(in, f, 0.4);
    t.accent = gl;
    t.accentAlt = mix(gl, white, 0.3);
    return paletteOf(base, t);
}

// A tempo as a short number ("120", "97.5").
QString bpmText(double t) {
    if (std::abs(t - std::round(t)) < 0.05)
        return QString::number(t, 'f', 0);
    return QString::number(t, 'f', 1);
}

// A choice's name by value.
QString choiceText(FxModel *m, const QString &key, double v) {
    const FxCtl *c = m->ctl(key);
    if (!c || c->choices.isEmpty())
        return {};
    return c->choices[std::clamp(static_cast<int>(std::lround(v)), 0, static_cast<int>(c->choices.size()) - 1)];
}

// The delay in ms: the time, or the note value at the slot's tempo.
double delayMs(FxModel *m) {
    const double bpm = std::clamp(m->get("tempo"), 30.0, 300.0);
    const int note = std::clamp(static_cast<int>(std::lround(m->get("note"))), 0, int(kBeats.size()) - 1);
    const double ms = m->on("sync") ? kBeats[static_cast<size_t>(note)] * 60000.0 / bpm : m->get("time");
    return std::clamp(ms, 1.0, 4000.0);
}

// A lamp bound to toggle `key`, `set` doing what turning it on or off
// does.
Lamp *lamp(FxModel *m, const QString &key, const QString &label, const QString &tip, std::function<void(bool)> set,
           QWidget *parent) {
    auto *l = new Lamp(label, parent);
    l->setObjectName(QStringLiteral("Lamp:") + key);
    l->setToolTip(tip);
    l->setOn(m->on(key));
    QObject::connect(l, &Lamp::toggled, m, std::move(set));
    QObject::connect(m, &FxModel::edited, l, [m, l, key](int, bool) { l->setOn(m->on(key)); });
    return l;
}

// A framed group of small dials in equal cells.
Group *dials(const QString &title, const QList<QWidget *> &ws, QWidget *parent) {
    auto *g = new Group(title, parent);
    g->body()->addWidget(cells(ws, g, kCell));
    return g;
}

// The kind tabs on the left, the switches on the right.
QWidget *top(FxModel *m, int kind, QWidget *parent) {
    auto *row = new QWidget(parent);
    auto *h = new QHBoxLayout(row);
    h->setContentsMargins(0, 0, 0, 0);
    h->setSpacing(kGapS);
    QStringList tips;
    for (const char *t : kKindTips)
        tips << QCoreApplication::translate("Fx", t);
    h->addWidget(Segmented::bound(m, "kind", tips, row));
    h->addStretch(1);
    if (kind == kSimple) {
        h->addWidget(Segmented::bound(m, "units", {QObject::tr("Show times in milliseconds"),
                                                   QObject::tr("Show times in samples")},
                                      row));
        return row;
    }
    h->addWidget(lamp(
        m, "sync", QObject::tr("Tempo"), QObject::tr("The time follows the tempo as a note value"),
        [m](bool on) {
            if (on && m->tempo > 0)
                setMany(m, {{"sync", 1.0}, {"tempo", std::clamp(m->tempo, 30.0, 300.0)}});
            else
                m->set("sync", on ? 1.0 : 0.0);
        },
        row));
    h->addWidget(lamp(
        m, "pingpong", QObject::tr("Ping-pong"),
        QObject::tr("Each repeat crosses to the other side. On surround, each repeat moves on to the next speaker "
                    "round the room."),
        [m](bool on) { m->set("pingpong", on ? 1.0 : 0.0); }, row));
    return row;
}

// Digital, Tape and Analog: the big dials round the display, then the
// groups of small dials.
void echoes(QVBoxLayout *v, FxModel *m, int kind, QWidget *page) {
    // The Time dial: the note value when following the tempo.
    auto *time = new QStackedWidget(page);
    time->addWidget(Dial::bound(m, "time", kHero, QObject::tr("Time"), {1, 100, 1000, 4000}));
    time->addWidget(steppedDial(m, "note", kHero, QObject::tr("Time"), {},
                                [m](double x) { return choiceText(m, "note", x); }, time));
    auto syncTime = [m, time] { time->setCurrentIndex(m->on("sync") ? 1 : 0); };
    syncTime();
    QObject::connect(m, &FxModel::edited, time, syncTime);

    auto *mid = new QWidget(page);
    auto *mv = new QVBoxLayout(mid);
    mv->setContentsMargins(0, 0, 0, 0);
    mv->setSpacing(kGapS / 2);
    const QString kindName = QStringList{QObject::tr("digital"), QObject::tr("tape"), QObject::tr("analog")}.value(
        std::min(kind, 2));
    mv->addWidget(screen(
        m, QSize(kDisplay, 128),
        [m] {
            return m->on("sync") ? choiceText(m, "note", m->get("note")) : secs(delayMs(m));
        },
        [m, kindName] {
            if (!m->on("sync"))
                return kindName;
            return QObject::tr("%1 BPM · %2").arg(bpmText(std::clamp(m->get("tempo"), 30.0, 300.0)), secs(delayMs(m)));
        },
        [m](QPainter &p, const QRectF &r, const QColor &light, const Colors &c) {
            const double ms = delayMs(m), fb = m->get("feedback") / 100.0;
            const bool pingpong = m->on("pingpong");
            const double mid = r.center().y(), half = r.height() / 2 - 2;
            p.setPen(QPen(fade(light, 0.25), 1));
            p.drawLine(QPointF(r.left(), mid), QPointF(r.right(), mid));
            // The sound itself, then each repeat: when it comes, how
            // loud, which side.
            p.fillRect(QRectF(QPointF(r.left(), mid - half), QPointF(r.left() + 3, mid + half)), alpha(c.text, 150));
            const double span = std::clamp(ms * 8.0, 1500.0, 6000.0);
            double level = 1.0;
            for (int k = 1; k * ms <= span && k <= 48; ++k) {
                const double x = r.left() + r.width() * (k * ms / span);
                const double len = std::max(std::min(level, 1.0) * half, 1.0);
                const bool up = !pingpong || k % 2 == 1;
                p.fillRect(up ? QRectF(QPointF(x - 1.5, mid - len), QPointF(x + 1.5, mid))
                              : QRectF(QPointF(x - 1.5, mid), QPointF(x + 1.5, mid + len)),
                           light);
                level *= fb;
                if (level < 0.01)
                    break;
            }
        },
        mid));
    // Back to the session's tempo, when following one that differs.
    if (m->tempo > 0) {
        auto *use = new QPushButton(QObject::tr("Use session %1 BPM").arg(bpmText(m->tempo)), mid);
        use->setObjectName("UseSessionTempo");
        use->setToolTip(QObject::tr("Use the session tempo"));
        QSizePolicy sp = use->sizePolicy();
        sp.setRetainSizeWhenHidden(true);
        use->setSizePolicy(sp);
        QObject::connect(use, &QPushButton::clicked, m, [m] { m->set("tempo", std::clamp(m->tempo, 30.0, 300.0)); });
        auto shown = [m, use] { use->setVisible(m->on("sync") && std::abs(m->tempo - m->get("tempo")) > 0.05); };
        shown();
        QObject::connect(m, &FxModel::edited, use, shown);
        mv->addWidget(use, 0, Qt::AlignHCenter);
    }
    v->addWidget(hero(time, mid, Dial::bound(m, "feedback", kHero, QObject::tr("Feedback"), {0, 60, 120}), page));
    v->addSpacing(kGap);

    auto knob = [m, page](const QString &key, const QString &name) {
        return Dial::bound(m, key, kKnob, name, {}, {}, page);
    };
    QList<QWidget *> first{
        dials(QObject::tr("Modulation"),
              {knob("depth", kind == kTape ? QObject::tr("Wow") : QObject::tr("Depth")), knob("rate", QObject::tr("Rate"))},
              page),
        dials(QObject::tr("Filters"), {knob("low_cut", QObject::tr("Lo cut")), knob("tone", QObject::tr("Hi cut"))},
              page)};
    QList<int> firstW{2, 2};
    if (kind == kTape || kind == kBbd) {
        first << dials(QObject::tr("Machine"),
                       {steppedDial(m, "analog", kKnob, QObject::tr("Analog"), {},
                                    [m](double x) { return choiceText(m, "analog", x); }, page)},
                       page);
        firstW << 1;
    }
    v->addWidget(groupRow(first, firstW, page));
    v->addSpacing(kGapS);
    v->addWidget(groupRow({dials(QObject::tr("Room"), {knob("spread", QObject::tr("Spread"))}, page),
                           dials(QObject::tr("Output"),
                                 {knob("drive", QObject::tr("Drive")), knob("dry", QObject::tr("Dry")),
                                  knob("wet", QObject::tr("Echo"))},
                                 page)},
                          {1, 3}, page));
}

// A side's time: ms (signed) or samples at the session rate.
QString sideTime(FxModel *m, double ms) {
    if (m->get("units") >= 0.5)
        return QObject::tr("%1 smp").arg(ms / 1000.0 * std::max(1, m->rate), 0, 'f', 0);
    return QStringLiteral("%1%2 ms").arg(ms > 0 ? QStringLiteral("+") : QString()).arg(ms, 0, 'f', 2);
}

// Simple: the two sides' times, then a group for each side.
void simple(QVBoxLayout *v, FxModel *m, QWidget *page) {
    // The lit display: the left time on the left, the right on the right.
    v->addWidget(new Canvas(
        m, QSize(kW, 46),
        [m](QPainter &p, const QRectF &rect, const Colors &c) {
            const QColor light = c.accent;
            p.setPen(Qt::NoPen);
            p.setBrush(mix(c.well, c.background, 0.4));
            p.drawRoundedRect(rect, 5, 5);
            p.setBrush(fade(light, 0.05));
            p.drawRoundedRect(rect, 5, 5);
            QFont mono = QFontDatabase::systemFont(QFontDatabase::FixedFont);
            mono.setPixelSize(20);
            p.setFont(mono);
            p.setPen(light);
            const QRectF in = rect.adjusted(14, 0, -14, 0);
            p.drawText(in, Qt::AlignLeft | Qt::AlignVCenter, QStringLiteral("L ") + sideTime(m, m->get("l_time")));
            p.drawText(in, Qt::AlignRight | Qt::AlignVCenter, QStringLiteral("R ") + sideTime(m, m->get("r_time")));
            p.setBrush(Qt::NoBrush);
            p.setPen(QPen(alpha(c.border, 230), 1));
            p.drawRoundedRect(rect.adjusted(0.5, 0.5, -0.5, -0.5), 5, 5);
        },
        page));
    v->addSpacing(kGap);
    struct Side {
        const char *time, *mix, *invert;
        QString title;
    };
    const std::array<Side, 2> sides = {{{"l_time", "l_mix", "l_invert", QObject::tr("Left")},
                                        {"r_time", "r_mix", "r_invert", QObject::tr("Right")}}};
    QList<QWidget *> groups;
    for (const Side &s : sides) {
        auto *g = new Group(s.title, page);
        Dial *time = Dial::bound(m, s.time, kSimpleKnob, QObject::tr("Time"), {-500, 0, 500},
                                 [m](double ms) { return sideTime(m, ms); }, g);
        // The time reads in the units picked.
        QObject::connect(m, &FxModel::edited, time, [time] {
            time->update();
            for (QWidget *w : time->findChildren<QWidget *>())
                w->update();
        });
        g->body()->addWidget(cells({time, Dial::bound(m, s.mix, kSimpleKnob, QObject::tr("Mix"), {0, 50, 100})}, g));
        g->body()->addSpacing(kGapS / 2);
        const QString inv = QString::fromLatin1(s.invert);
        g->body()->addWidget(centredRow({lamp(
                                            m, inv, QObject::tr("Invert"), QObject::tr("Flip this side's polarity"),
                                            [m, inv](bool on) { m->set(inv, on ? 1.0 : 0.0); }, g)},
                                        g));
        groups << g;
    }
    v->addWidget(groupRow(groups, {1, 1}, page));
}

QWidget *delayPage(FxModel *m, int kind, QWidget *parent) {
    auto *page = new Faceplate(QObject::tr("Delay and Echo"),
                               QCoreApplication::translate("Fx", kSubs[static_cast<size_t>(kind)]), parent);
    const QPalette pal = tint(parent->palette(), kind);
    page->setPalette(pal);
    page->setMinimumWidth(kW + 2 * kGap);
    QVBoxLayout *v = page->body();
    v->setSpacing(0);
    v->addWidget(top(m, kind, page));
    v->addSpacing(kGapS);
    if (kind == kSimple)
        simple(v, m, page);
    else
        echoes(v, m, kind, page);
    if (m->spatial) {
        v->addSpacing(kGapS);
        v->addWidget(spatialNote(
            kind == kSimple
                ? QObject::tr("On the speaker bed: the left-hand speakers move by the left time, the right-hand ones "
                              "by the right; the rest (and the LFE) are held back to match.")
                : QObject::tr("On the speaker bed: every speaker repeats on its own line, Ping-pong passes each repeat "
                              "on round the room, Spread lets it leak into the speakers either side; the LFE stays "
                              "dry."),
            page));
    }
    v->addStretch(1);
    applyTint(page, pal);
    return page;
}

} // namespace

QWidget *delay(FxModel *m, QWidget *parent) {
    for (const char *k : {"kind", "time", "sync", "note", "tempo", "feedback", "l_time", "units"})
        if (!m->has(k))
            return nullptr;
    return pages(
        m, "kind", kSimple + 1, [](double v) { return static_cast<int>(std::lround(v)); },
        [m](int kind, QWidget *st) { return delayPage(m, kind, st); }, parent);
}

} // namespace Fx::Panels
