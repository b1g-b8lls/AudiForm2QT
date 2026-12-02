// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.
// Ported from AudiForm 2's app/src/fx_windows (modulation.rs),
// © The Audiform2 contributors, GPL-3.0-or-later. Upstream ports it from
// Audiform (Audiform/src/panels/voice-chain/ModPanel.svelte), written by
// its author (AudiFormer) for Audiform and relicensed by them.
//
// The Modulation window, as a piece of hardware, after the lead's
// Audiform Modulation window (ModPanel.svelte), driving `af.modulation`.
//
// Across the top, the kind tabs (Chorus, Flanger, Phaser, Double Track),
// each kind with its own faceplate colours blended into the theme. In
// the middle, the big Rate and Depth dials either side of a lit display
// that draws the movement over two turns: each chorus voice's swing, the
// flanger's and phaser's sweep (the right side running behind by the
// width). Under them, framed groups of small dials: the kind's own
// settings, the Movement (feedback, width, room spread) and the Output.
//
// Double Track has its own layout: the Input switches (left, both,
// right) and a Mono check across the top; a Source and a Copy strip
// (pan, drive, level, Mute and polarity) either side of a display of
// where the copy sits against the source (-20 to +20 ms, its sway
// shaded), the big Offset dial and the LFO group.
//
// Picking a kind starts it from settings that suit it (kStart), set as
// one change with the kind so it is one undoable step.
#include "fx/panels/Panels.h"

#include <QCoreApplication>
#include <QHBoxLayout>
#include <QPainter>
#include <QPainterPath>
#include <QStackedWidget>
#include <QVBoxLayout>

#include <algorithm>
#include <array>
#include <cmath>
#include <numbers>

#include "fx/FxModel.h"
#include "fx/FxParts.h"
#include "fx/FxWidgets.h"

namespace Fx::Panels {

// The faceplate pieces space.rs lends (defined in Space.cpp).
namespace space {
QColor fade(const QColor &c, double f);
QPalette tinted(const QPalette &base, QRgb face, QRgb face2, QRgb ink, QRgb glow);
void applyTint(QWidget *root, const QPalette &p);
Canvas *screen(FxModel *m, QSize size, std::function<QString()> big, std::function<QString()> small,
               std::function<void(QPainter &, const QRectF &, const QColor &, const Colors &)> draw, QWidget *parent);
QWidget *key(FxModel *m, const QString &label, std::function<bool()> lit, std::function<void()> click,
             const QString &tip, bool enabled, QWidget *parent);
QFrame *plate(QWidget *parent);
QWidget *spatialNote(const QString &text, QWidget *parent);
QStackedWidget *pages(FxModel *m, const QString &key, int count, std::function<int(double)> pageOf,
                      std::function<QWidget *(int, QWidget *)> build, QWidget *parent);
void setMany(FxModel *m, const QList<QPair<QString, double>> &vals);
Dial *steppedDial(FxModel *m, const QString &key, int size, const QString &label, const QList<double> &marks,
                  Format fmt, QWidget *parent);
} // namespace space

namespace {

using namespace space;

// The kinds (af2_fx modulation KINDS); Double Track's place among them.
const std::array<const char *, 4> kKinds = {QT_TRANSLATE_NOOP("Fx", "Chorus"), QT_TRANSLATE_NOOP("Fx", "Flanger"),
                                            QT_TRANSLATE_NOOP("Fx", "Phaser"),
                                            QT_TRANSLATE_NOOP("Fx", "Double Track")};
constexpr int kAdt = 3;
// How far Double Track's copy can sit from the source, ms.
constexpr double kAdtMs = 20.0;

// The tabs' tips.
const std::array<const char *, 4> kTips = {
    QT_TRANSLATE_NOOP("Fx", "A few copies drifting in time and pitch: thicker, wider, shimmering"),
    QT_TRANSLATE_NOOP("Fx", "A short swept delay fed back on itself: the jet sweep"),
    QT_TRANSLATE_NOOP("Fx", "Moving notches from a chain of all-pass filters: the swirling sweep"),
    QT_TRANSLATE_NOOP("Fx", "A second take on a second tape machine: the source and its copy each panned, driven "
                            "and leveled, the copy up to 20 ms early or late and swaying"),
};

using Values = QList<QPair<QString, double>>;
// The shared settings each kind starts from when its tab is picked.
const std::array<Values, 4> &starts() {
    static const std::array<Values, 4> s = {{
        {{"rate", 0.6}, {"depth", 50.0}, {"feedback", 0.0}, {"wet", 50.0}},
        {{"rate", 0.25}, {"depth", 70.0}, {"feedback", 50.0}, {"wet", 50.0}},
        {{"rate", 0.4}, {"depth", 60.0}, {"feedback", 30.0}, {"wet", 100.0}},
        {{"adt_offset", 12.0}, {"lfo_range", 1.0}, {"lfo_rate", 0.4}},
    }};
    return s;
}

using Knobs = QList<QPair<QString, QString>>;
// The dials shown under each kind beyond the shared ones, with their
// short names. (Double Track lays its own out.)
Knobs own(int kind) {
    switch (kind) {
    case 0:
        return {{"voices", QObject::tr("Voices")}, {"chorus_delay", QObject::tr("Delay")}};
    case 1:
        return {{"flange_delay", QObject::tr("Delay")}};
    case 2:
        return {{"stages", QObject::tr("Stages")}, {"center", QObject::tr("Center")}};
    default:
        return {{"adt_offset", QObject::tr("Offset")}, {"lfo_range", QObject::tr("Range")}};
    }
}

// Controls that take whole steps, put on one when let go.
bool stepped(const QString &key) {
    return key == QLatin1String("voices") || key == QLatin1String("stages") || key == QLatin1String("lfo_shape");
}

// Each kind's faceplate (Audiform's colours): face, lower face, ink, glow.
struct Look {
    QRgb face, face2, ink, glow;
};
const std::array<Look, 4> kLooks = {{
    {0x1b2a2c, 0x0f191a, 0xd3eeee, 0x4fe0d2},
    {0x2a2033, 0x17111d, 0xe8dcf3, 0xc38bff},
    {0x33261a, 0x1c140d, 0xf3e3cf, 0xff9d4a},
    {0x202b1d, 0x121910, 0xdcefd6, 0x9be06a},
}};

// The face's width: the widest row is Chorus's or Phaser's seven small
// dials in three groups; the display between the big dials takes the rest.
constexpr int kW = std::max(7 * kCell + 2 * kGap + 6 * kPad, 2 * kSide + 256 + 2 * kGap);
constexpr int kDisplay = kW - 2 * kSide - 2 * kGap;
// Double Track's strips, and the column between them.
constexpr int kStripW = kCell + 2 * kPad + 8;
constexpr int kCentreW = kW - 2 * kStripW - 2 * kGap;

// A pan: C, or the side and how far.
QString panText(double v) {
    const double n = std::round(v);
    if (n < 0)
        return QStringLiteral("L%1").arg(-n);
    if (n > 0)
        return QStringLiteral("R%1").arg(n);
    return QStringLiteral("C");
}

// Double Track's offset, signed.
QString offsetText(double v) {
    return QStringLiteral("%1%2 ms").arg(v > 0 ? QStringLiteral("+") : QString()).arg(v, 0, 'f', 2);
}

// Where the copy sits, in words.
QString offsetWords(double v) {
    if (v < 0)
        return QObject::tr("copy early");
    if (v > 0)
        return QObject::tr("copy late");
    return QObject::tr("together");
}

// A control's value as its dial shows it.
QString show(const QString &key, double v, const QString &unit, const QStringList &choices) {
    if (!choices.isEmpty())
        return choices[std::clamp(static_cast<int>(std::lround(v)), 0, static_cast<int>(choices.size()) - 1)];
    if (key == QLatin1String("rate") || key == QLatin1String("lfo_rate"))
        return QStringLiteral("%1 Hz").arg(v, 0, 'f', v < 10 ? 2 : 1);
    if (key == QLatin1String("chorus_delay"))
        return QStringLiteral("%1 ms").arg(v, 0, 'f', 1);
    if (key == QLatin1String("flange_delay") || key == QLatin1String("lfo_range"))
        return QStringLiteral("%1 ms").arg(v, 0, 'f', 2);
    if (key == QLatin1String("adt_offset"))
        return offsetText(v);
    if (key == QLatin1String("voices"))
        return QString::number(v, 'f', 0);
    if (key == QLatin1String("src_pan") || key == QLatin1String("adt_pan"))
        return panText(v);
    return fmtUnit(v, unit);
}

QString showOf(FxModel *m, const QString &key) {
    const FxCtl *c = m->ctl(key);
    return c ? show(key, m->get(key), c->unit, c->choices) : QString();
}

// A dial for `key`, its value shown as show() has it.
Dial *dial(FxModel *m, const QString &key, int size, const QString &label, const QList<double> &marks,
           QWidget *parent) {
    const FxCtl *c = m->ctl(key);
    if (!c)
        return nullptr;
    const QString unit = c->unit;
    const QStringList choices = c->choices;
    Format fmt = [key, unit, choices](double v) { return show(key, v, unit, choices); };
    if (stepped(key))
        return steppedDial(m, key, size, label, marks, fmt, parent);
    return Dial::bound(m, key, size, label, marks, fmt, parent);
}

// The movement over two turns, one line per voice, each point 0..1 of
// the way across and -1..1 up (before the depth).
QList<QList<QPointF>> movement(int kind, int voices, double width) {
    constexpr int kSteps = 96;
    const int n = kind == 0 ? std::max(voices, 1) : kind == kAdt ? 1 : 2;
    QList<QList<QPointF>> out;
    for (int v = 0; v < n; ++v) {
        // Chorus voices spread round the turn; the right side runs
        // behind by the width.
        const double off = kind == 0 ? double(v) / n : v * width * 0.25;
        QList<QPointF> line;
        for (int i = 0; i <= kSteps; ++i) {
            const double x = double(i) / kSteps, t = x * 2.0;
            const double y = kind == kAdt ? std::sin(t * 5.1) * 0.5 + std::sin(t * 2.3 + 1.0) * 0.35 +
                                                std::sin(t * 9.7 + 2.0) * 0.15
                                          : std::sin((t + off) * 2 * std::numbers::pi);
            line << QPointF(x, y);
        }
        out << line;
    }
    return out;
}

// A lit line with a soft glow under it.
void glowLine(QPainter &p, const QPolygonF &pts, const QColor &light, double width) {
    p.setBrush(Qt::NoBrush);
    p.setPen(QPen(fade(light, 0.18), width + 3, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    p.drawPolyline(pts);
    p.setPen(QPen(light, width, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    p.drawPolyline(pts);
}

// A framed group of dials in equal cells.
Group *dialGroup(FxModel *m, const QString &title, const Knobs &knobs, QWidget *parent) {
    auto *g = new Group(title, parent);
    QList<QWidget *> ws;
    for (const auto &[k, name] : knobs) {
        Dial *d = dial(m, k, kKnob, name, {}, g);
        if (d && k == QLatin1String("spread"))
            d->setToolTip(QObject::tr("On a surround bed or a 3D Space master: how much of each speaker's neighbours "
                                      "its moving copy takes in, so the movement spreads round the room. Stereo "
                                      "ignores it."));
        ws << d;
    }
    g->body()->addWidget(cells(ws, g, kCell));
    return g;
}

// Chorus, Flanger and Phaser: the big dials round the display, then the
// kind's own dials, the movement and the levels.
void sweeps(QVBoxLayout *v, FxModel *m, int kind, QWidget *page) {
    Canvas *scr = screen(
        m, QSize(kDisplay, 128), [m] { return showOf(m, "rate"); },
        [m, kind] {
            switch (kind) {
            case 0:
                return QObject::tr("%1 voices · %2").arg(std::round(m->get("voices"))).arg(showOf(m, "chorus_delay"));
            case 1:
                return QObject::tr("%1 · feedback %2%")
                    .arg(showOf(m, "flange_delay"))
                    .arg(m->get("feedback"), 0, 'f', 0);
            default:
                return QObject::tr("%1 stages · %2").arg(showOf(m, "stages"), showOf(m, "center"));
            }
        },
        [m, kind](QPainter &p, const QRectF &r, const QColor &light, const Colors &) {
            const double depth = m->get("depth") / 100.0;
            const auto lines = movement(kind, std::max(1, static_cast<int>(std::lround(m->get("voices")))),
                                        m->get("width") / 100.0);
            const double mid = r.center().y(), half = r.height() / 2 - 3;
            p.setPen(QPen(fade(light, 0.3), 1));
            p.drawLine(QPointF(r.left(), mid), QPointF(r.right(), mid));
            for (int n = 0; n < lines.size(); ++n) {
                QPolygonF pts;
                for (const QPointF &q : lines[n])
                    pts << QPointF(r.left() + r.width() * q.x(), mid - q.y() * depth * half);
                glowLine(p, pts, fade(light, std::max(1.0 - n * 0.12, 0.2)), 1.6);
            }
        },
        page);
    v->addWidget(hero(dial(m, "rate", kHero, QObject::tr("Rate"), {0.1, 1, 10}, page), scr,
                      dial(m, "depth", kHero, QObject::tr("Depth"), {0, 50, 100}, page), page));
    v->addSpacing(kGap);
    const Knobs mine = own(kind);
    v->addWidget(groupRow(
        {dialGroup(m, QCoreApplication::translate("Fx", kKinds[static_cast<size_t>(kind)]), mine, page),
         dialGroup(m, QObject::tr("Movement"),
                   {{"feedback", QObject::tr("Feedback")},
                    {"width", QObject::tr("Width")},
                    {"spread", QObject::tr("Spread")}},
                   page),
         dialGroup(m, QObject::tr("Output"), {{"dry", QObject::tr("Dry")}, {"wet", QObject::tr("Wet")}}, page)},
        {static_cast<int>(mine.size()), 3, 2}, page));
    if (m->spatial) {
        v->addSpacing(kGapS);
        v->addWidget(spatialNote(
            QObject::tr("On the speaker bed: every speaker has its own moving copy, each a step further round the "
                        "turn, so the movement travels round the room; Spread feeds each copy its neighbours' sound."),
            page));
    }
}

// A key that turns toggle `key` on and off.
QWidget *toggleKey(FxModel *m, const QString &key, const QString &label, const QString &tip, QWidget *parent) {
    return space::key(
        m, label, [m, key] { return m->on(key); }, [m, key] { m->set(key, m->on(key) ? 0.0 : 1.0); }, tip, true,
        parent);
}

// Double Track's centre: the copy's place, the Offset dial, the LFO.
QWidget *centre(FxModel *m, QWidget *parent) {
    auto *col = new QWidget(parent);
    col->setFixedWidth(kCentreW);
    auto *v = new QVBoxLayout(col);
    v->setContentsMargins(0, 0, 0, 0);
    v->setSpacing(0);
    v->addWidget(screen(
        m, QSize(kCentreW, 124), [m] { return offsetText(m->get("adt_offset")); },
        [m] { return offsetWords(m->get("adt_offset")); },
        [m](QPainter &p, const QRectF &r, const QColor &light, const Colors &c) {
            const double off = m->get("adt_offset"), range = m->get("lfo_range");
            const QColor ink = fade(c.text, 0.7);
            auto x = [&](double ms) { return r.center().x() + (ms / kAdtMs) * (r.width() / 2 - 8); };
            const double axis = r.bottom() - 17;
            p.setPen(QPen(fade(light, 0.3), 1));
            p.drawLine(QPointF(r.left(), axis), QPointF(r.right(), axis));
            QFont f = p.font();
            f.setPixelSize(9);
            p.setFont(f);
            const QFontMetricsF fm(f);
            for (int i = -4; i <= 4; ++i) {
                const double t = i * 5.0, tx = x(t);
                p.setPen(QPen(fade(light, 0.45), 1));
                p.drawLine(QPointF(tx, axis - 4), QPointF(tx, axis + 4));
                const QString s = QString::number(t, 'f', 0);
                p.setPen(fade(light, 0.6));
                p.drawText(QRectF(tx - 20, r.bottom() - 2 - fm.height(), 40, fm.height()), Qt::AlignCenter, s);
            }
            const double top = r.top() + 2, bottom = axis - 5;
            const double a = x(off - range), b = x(off + range);
            p.fillRect(QRectF(QPointF(a, top + 2), QPointF(std::max(b, a + 1), bottom)), fade(light, 0.18));
            auto mark = [&](double at, const QColor &col) {
                p.fillRect(QRectF(QPointF(at - 1.5, top), QPointF(at + 1.5, bottom)), col);
            };
            mark(x(0), ink);
            mark(x(off), light);
        },
        col));
    v->addSpacing(kGapS);
    v->addWidget(centredRow({dial(m, "adt_offset", 96, QObject::tr("Offset"), {-kAdtMs, 0, kAdtMs}, col)}, col));
    v->addSpacing(kGapS);
    v->addWidget(dialGroup(m, QObject::tr("LFO"),
                           {{"lfo_range", QObject::tr("Range")},
                            {"lfo_rate", QObject::tr("Rate")},
                            {"lfo_shape", QObject::tr("Shape")}},
                           col));
    v->addStretch(1);
    return col;
}

// A Source or Copy strip: pan, drive, level, then Mute and polarity.
QWidget *strip(FxModel *m, const QString &title, const QString &k, QWidget *parent) {
    auto *g = new Group(title, parent);
    g->setFixedWidth(kStripW);
    QVBoxLayout *b = g->body();
    b->addStretch(1);
    const std::array<std::pair<const char *, QString>, 3> parts = {
        {{"pan", QObject::tr("Pan")}, {"drive", QObject::tr("Drive")}, {"level", QObject::tr("Level")}}};
    for (const auto &[part, label] : parts) {
        const QString key = k + QLatin1Char('_') + QLatin1String(part);
        const QList<double> marks = QLatin1String(part) == QLatin1String("pan") ? QList<double>{-100, 0, 100}
                                                                                 : QList<double>{};
        b->addWidget(centredRow({dial(m, key, kKnob, label, marks, g)}, g));
        b->addSpacing(kGapS / 2);
    }
    const QString lower = title.toLower();
    b->addWidget(centredRow({toggleKey(m, k + "_mute", QObject::tr("Mute"), QObject::tr("Mute the %1").arg(lower), g),
                             toggleKey(m, k + "_invert", QStringLiteral("Ø"),
                                       QObject::tr("Flip the %1's polarity").arg(lower), g)},
                            g, 0));
    b->addStretch(1);
    return g;
}

// Double Track: the input and mono switches, then the Source and Copy
// strips either side of the copy's place, the Offset dial and the LFO.
void doubleTrack(QVBoxLayout *v, FxModel *m, QWidget *page) {
    auto *top = new QWidget(page);
    auto *h = new QHBoxLayout(top);
    h->setContentsMargins(0, 0, 0, 0);
    h->setSpacing(0);
    const QStringList inputs{QObject::tr("Left"), QObject::tr("L + R"), QObject::tr("Right")};
    for (int i = 0; i < inputs.size(); ++i)
        h->addWidget(key(
            m, inputs[i], [m, i] { return std::lround(m->get("adt_input")) == i; },
            [m, i] { m->set("adt_input", i); },
            QObject::tr("What the source is: the left side, both, or the right side"), true, top));
    h->addStretch(1);
    h->addWidget(toggleKey(m, "adt_mono", QObject::tr("Mono"),
                           QObject::tr("Hear the source and copy folded to mono, to check how they sit together"), top));
    v->addWidget(top);
    v->addSpacing(kGap);
    // The strips stretch to the centre column's height.
    auto *cols = new QWidget(page);
    auto *ch = new QHBoxLayout(cols);
    ch->setContentsMargins(0, 0, 0, 0);
    ch->setSpacing(kGap);
    ch->addWidget(strip(m, QObject::tr("Source"), "src", cols));
    ch->addWidget(centre(m, cols));
    ch->addWidget(strip(m, QObject::tr("Copy"), "adt", cols));
    v->addWidget(cols);
}

QWidget *modPage(FxModel *m, int kind, QWidget *parent) {
    const Look &l = kLooks[static_cast<size_t>(kind)];
    const QPalette pal = tinted(parent->palette(), l.face, l.face2, l.ink, l.glow);
    QFrame *page = plate(parent);
    page->setPalette(pal);
    page->setMinimumWidth(kW + 2 * (kGap + 2));
    auto *v = static_cast<QVBoxLayout *>(page->layout());
    auto *tabs = new QWidget(page);
    auto *th = new QHBoxLayout(tabs);
    th->setContentsMargins(0, 0, 0, 0);
    th->setSpacing(0);
    for (int i = 0; i < static_cast<int>(kKinds.size()); ++i) {
        const QString tip = QCoreApplication::translate("Fx", kTips[static_cast<size_t>(i)]);
        const QString name = QCoreApplication::translate("Fx", kKinds[static_cast<size_t>(i)]);
        std::function<void()> pick;
        if (i != kind)
            pick = [m, i] {
                // The kind and its start, as one change: one undo step.
                Values vals{{QStringLiteral("kind"), double(i)}};
                vals += starts()[static_cast<size_t>(i)];
                setMany(m, vals);
            };
        th->addWidget(key(m, name, [i, kind] { return i == kind; }, pick, tip, true, tabs));
    }
    th->addStretch(1);
    v->addWidget(tabs);
    v->addSpacing(kGap);
    if (kind == kAdt)
        doubleTrack(v, m, page);
    else
        sweeps(v, m, kind, page);
    v->addStretch(1);
    applyTint(page, pal);
    return page;
}

} // namespace

QWidget *modulation(FxModel *m, QWidget *parent) {
    for (const char *k : {"kind", "rate", "depth", "adt_input", "adt_mono", "src_pan", "adt_pan", "lfo_shape"})
        if (!m->has(k))
            return nullptr;
    return pages(
        m, "kind", static_cast<int>(kKinds.size()), [](double v) { return static_cast<int>(std::lround(v)); },
        [m](int kind, QWidget *st) { return modPage(m, kind, st); }, parent);
}

} // namespace Fx::Panels
