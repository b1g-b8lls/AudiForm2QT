// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.
// Ported from AudiForm 2's app/src/fx_windows (space.rs),
// © The Audiform2 contributors, GPL-3.0-or-later.
//
// The space units: the Reverb and Convolution Reverb faceplates (after
// the lead's Audiform windows). Each has its two big dials either side of
// a lit display that draws what it does (the tail dying away, the impulse
// response), and small dials in groups below.
//
// The Reverb and Convolution Reverb share one row of kind tabs (Studio,
// Room, Hall, Plate, Spring, Tape, Impulse Response) and each kind its
// own faceplate colours, blended into the theme. Impulse Response turns a
// Reverb slot into the Convolution Reverb and a made kind turns it back,
// carrying the settings both have (toImpulse, fromImpulse).
//
// On a 3D Space session or a surround file these effects run across the
// speaker bed: the reverbs fill the room; the displays say so.
//
// The pieces the other faceplates share (the lit display, the kind keys,
// the plate, the kind tints, a page per kind) live here in
// Fx::Panels::space, as upstream's space.rs lends them to delay.rs and
// modulation.rs.
#include "fx/panels/Panels.h"

#include <QCoreApplication>
#include <QFontDatabase>
#include <QHBoxLayout>
#include <QLabel>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QStackedWidget>
#include <QVBoxLayout>

#include <algorithm>
#include <array>
#include <cmath>
#include <memory>

#include "fx/FxModel.h"
#include "fx/FxParts.h"
#include "fx/FxWidgets.h"
#include "rust/cxx.h" // before the bridge header
#include "af2_bridge_cxx/lib.h"

namespace Fx::Panels {

// ------------------------------------------------------------ shared parts

namespace space {

// A colour with its opacity scaled by `f` (egui's gamma_multiply).
QColor fade(const QColor &c, double f) {
    QColor o = c;
    o.setAlphaF(std::clamp(c.alphaF() * f, 0.0, 1.0));
    return o;
}

QString secs(double ms) {
    if (ms >= 1000.0)
        return QStringLiteral("%1 s").arg(ms / 1000.0, 0, 'f', 2);
    return QStringLiteral("%1 ms").arg(ms, 0, 'f', 0);
}

void bar(QPainter &p, double x, double base, double h, double w, const QColor &col) {
    if (h > 0.3)
        p.fillRect(QRectF(x - w / 2, base - h, w, h), col);
}

// A palette that gives `c` back from Colors::of (the roles it reads).
QPalette paletteOf(const QPalette &base, const Colors &c) {
    QPalette p = base;
    for (QPalette::ColorGroup g : {QPalette::Active, QPalette::Inactive, QPalette::Disabled}) {
        const bool off = g == QPalette::Disabled;
        p.setColor(g, QPalette::Window, c.panel);
        p.setColor(g, QPalette::WindowText, off ? c.dim : c.text);
        p.setColor(g, QPalette::Text, off ? c.dim : c.text);
        p.setColor(g, QPalette::ButtonText, off ? c.dim : c.text);
        p.setColor(g, QPalette::PlaceholderText, c.dim);
        p.setColor(g, QPalette::Button, c.raised);
        p.setColor(g, QPalette::Dark, c.background);
        p.setColor(g, QPalette::Base, c.well);
        p.setColor(g, QPalette::Highlight, off ? mix(c.accent, c.panel, 0.5) : c.accent);
        p.setColor(g, QPalette::LinkVisited, c.accentAlt);
        p.setColor(g, QPalette::Midlight, c.border);
        p.setColor(g, QPalette::ToolTipBase, c.raised);
        p.setColor(g, QPalette::ToolTipText, c.text);
    }
    return p;
}

// The theme with a kind's faceplate blended in. On a dark theme the
// face, ink and light are mostly the kind's; on a light theme the face
// takes a tint of the glow and the light is the glow darkened enough to
// read on it. Borders and fonts stay the theme's own.
QPalette tinted(const QPalette &base, QRgb face, QRgb face2, QRgb ink, QRgb glow) {
    Colors t = Colors::of(base);
    const QColor f(face), f2(face2), in(ink), gl(glow), black(0, 0, 0);
    if (t.dark) {
        t.raised = mix(t.raised, f, 0.8);
        t.background = mix(t.background, f2, 0.8);
        t.panel = mix(t.panel, f2, 0.6);
        t.well = mix(t.well, mix(f2, black, 0.55), 0.7);
        t.accent = mix(t.accent, gl, 0.85);
        t.accentAlt = mix(t.accentAlt, gl, 0.5);
        t.text = mix(t.text, in, 0.6);
        t.dim = mix(t.dim, mix(in, f, 0.45), 0.5);
        t.border = mix(t.border, f2, 0.3);
    } else {
        t.raised = mix(t.raised, gl, 0.12);
        t.background = mix(t.background, gl, 0.10);
        t.panel = mix(t.panel, gl, 0.08);
        t.well = mix(t.well, gl, 0.10);
        t.accent = mix(mix(gl, black, 0.45), t.accent, 0.2);
        t.accentAlt = mix(t.accentAlt, t.accent, 0.5);
    }
    return paletteOf(base, t);
}

using Draw = std::function<void(QPainter &, const QRectF &, const QColor &, const Colors &)>;

// The lit display between the big dials: a big readout, a small line
// under it, and a picture drawn by `draw` (in the display's light).
Canvas *screen(FxModel *m, QSize size, std::function<QString()> big, std::function<QString()> small, Draw draw,
               QWidget *parent) {
    return new Canvas(
        m, size,
        [big = std::move(big), small = std::move(small), draw = std::move(draw)](QPainter &p, const QRectF &rect,
                                                                                 const Colors &c) {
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
            p.drawText(QRectF(rect.left() + 10, rect.top() + 5, rect.width() - 20, 26), Qt::AlignLeft | Qt::AlignTop,
                       big());
            QFont f = p.font();
            f = QFont();
            f.setPixelSize(11);
            p.setFont(f);
            p.setPen(fade(light, 0.75));
            const QRectF line(rect.left() + 10, rect.top() + 31, rect.width() - 20, 16);
            p.drawText(line, Qt::AlignLeft | Qt::AlignTop,
                       QFontMetrics(f).elidedText(small(), Qt::ElideRight, static_cast<int>(line.width())));
            const QRectF pic(QPointF(rect.left() + 8, rect.top() + 50), QPointF(rect.right() - 8, rect.bottom() - 8));
            p.setPen(QPen(fade(light, 0.3), 1));
            p.drawLine(pic.bottomLeft(), pic.bottomRight());
            p.save();
            draw(p, pic, light, c);
            p.restore();
            p.setBrush(Qt::NoBrush);
            p.setPen(QPen(alpha(c.border, 230), 1));
            p.drawRoundedRect(rect.adjusted(0.5, 0.5, -0.5, -0.5), 5, 5);
        },
        parent);
}

namespace {

// A faceplate key's label: capitals, spaced out.
QFont keyFont(const QFont &base) {
    QFont f = base;
    f.setPixelSize(11);
    f.setLetterSpacing(QFont::AbsoluteSpacing, 0.9);
    return f;
}

// A faceplate key: a dark switch, lit in the kind's glow when on.
class Key : public QWidget {
public:
    Key(FxModel *m, QString label, std::function<bool()> lit, std::function<void()> click, bool enabled,
        QWidget *parent)
        : QWidget(parent), m_label(std::move(label)), m_lit(std::move(lit)), m_click(std::move(click)),
          m_enabled(enabled) {
        // Room round the key for the lit one's halo.
        const int w = QFontMetrics(keyFont(font())).horizontalAdvance(m_label.toUpper()) + 20;
        setFixedSize(w + 4, 28);
        connect(m, &FxModel::edited, this, [this] { update(); });
        connect(m, &FxModel::dataChanged, this, [this] { refresh(); });
        refresh();
    }
    // A label and an enabled state that change (with the slot's data);
    // the key as wide as `widest` needs.
    void follow(std::function<QString()> label, std::function<bool()> enabled, const QString &widest) {
        m_labelFn = std::move(label);
        m_enabledFn = std::move(enabled);
        setFixedSize(QFontMetrics(keyFont(font())).horizontalAdvance(widest.toUpper()) + 24, 28);
        refresh();
    }

protected:
    void paintEvent(QPaintEvent *) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        const Colors c = Colors::of(palette());
        const QRectF r = QRectF(rect()).adjusted(2, 2, -2, -2);
        const bool lit = m_lit && m_lit();
        const bool hot = m_enabled && underMouse();
        const double rad = 4;
        const QColor white(255, 255, 255), black(0, 0, 0);
        QColor top, bottom, ink;
        if (lit) {
            top = mix(c.accent, white, 0.12);
            bottom = c.accent;
            ink = c.dark ? QColor(17, 17, 17) : white;
        } else if (c.dark) {
            top = mix(c.raised, white, hot ? 0.16 : 0.10);
            bottom = mix(c.background, black, 0.25);
            ink = hot ? c.accent : alpha(c.text, 185);
        } else {
            top = mix(c.raised, white, hot ? 0.55 : 0.4);
            bottom = mix(c.raised, black, 0.12);
            ink = hot ? c.accent : c.text;
        }
        auto off = [this](const QColor &col) { return m_enabled ? col : fade(col, 0.4); };
        if (lit) {
            p.setPen(QPen(alpha(c.accent, 80), 2));
            p.setBrush(Qt::NoBrush);
            p.drawRoundedRect(r.adjusted(-1.5, -1.5, 1.5, 1.5), rad + 1.5, rad + 1.5);
        }
        vgrad(p, r, rad, off(top), off(bottom));
        p.setPen(QPen(QColor(255, 255, 255, lit ? 90 : 28), 1));
        p.drawLine(QPointF(r.left() + rad, r.top() + 1), QPointF(r.right() - rad, r.top() + 1));
        p.setBrush(Qt::NoBrush);
        p.setPen(QPen(c.dark ? QColor(0, 0, 0, 240) : alpha(c.border, 230), 1));
        p.drawRoundedRect(r.adjusted(0.5, 0.5, -0.5, -0.5), rad, rad);
        p.setFont(keyFont(font()));
        p.setPen(off(ink));
        p.drawText(r, Qt::AlignCenter, m_label.toUpper());
    }
    void mousePressEvent(QMouseEvent *e) override {
        if (e->button() == Qt::LeftButton && m_enabled && m_click)
            m_click();
    }
    void enterEvent(QEnterEvent *) override { update(); }
    void leaveEvent(QEvent *) override { update(); }

private:
    void refresh() {
        if (m_labelFn)
            m_label = m_labelFn();
        if (m_enabledFn)
            m_enabled = m_enabledFn();
        setCursor(m_enabled && m_click ? Qt::PointingHandCursor : Qt::ArrowCursor);
        update();
    }
    QString m_label;
    std::function<bool()> m_lit;
    std::function<void()> m_click;
    bool m_enabled;
    std::function<QString()> m_labelFn;
    std::function<bool()> m_enabledFn;
};

// The kind's faceplate: its face blended from top to bottom, lit from
// the top in its glow.
class Plate : public QFrame {
public:
    explicit Plate(QWidget *parent) : QFrame(parent) {
        auto *v = new QVBoxLayout(this);
        v->setContentsMargins(kGap + 2, kGap + 2, kGap + 2, kGap + 2);
        v->setSpacing(0);
    }

protected:
    void paintEvent(QPaintEvent *) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        const Colors c = Colors::of(palette());
        const QRectF r = QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5);
        const double rad = 8;
        vgrad(p, r, rad, c.raised, c.background);
        // The glow from the top, gone by about halfway down.
        const QRectF glow(QPointF(r.left() + rad, r.top() + 1), QPointF(r.right() - rad, r.top() + r.height() * 0.55));
        QLinearGradient g(0, glow.top(), 0, glow.bottom());
        g.setColorAt(0, alpha(c.accent, c.dark ? 26 : 18));
        g.setColorAt(1, alpha(c.accent, 0));
        p.fillRect(glow, g);
        p.setPen(QPen(QColor(255, 255, 255, 18), 1));
        p.drawLine(QPointF(r.left() + rad, r.top() + 1), QPointF(r.right() - rad, r.top() + 1));
        p.setBrush(Qt::NoBrush);
        p.setPen(QPen(c.dark ? QColor(0, 0, 0, 230) : alpha(c.border, 230), 1));
        p.drawRoundedRect(r, rad, rad);
    }
};

} // namespace

QWidget *key(FxModel *m, const QString &label, std::function<bool()> lit, std::function<void()> click,
             const QString &tip, bool enabled, QWidget *parent) {
    auto *k = new Key(m, label, std::move(lit), std::move(click), enabled, parent);
    k->setObjectName(QStringLiteral("Key:") + label);
    k->setToolTip(tip);
    return k;
}

// A key whose label and enabled state follow the slot's data.
QWidget *dataKey(FxModel *m, std::function<QString()> label, const QString &widest, std::function<bool()> lit,
                 std::function<void()> click, std::function<bool()> enabled, const QString &tip, QWidget *parent) {
    auto *k = new Key(m, widest, std::move(lit), std::move(click), true, parent);
    k->follow(std::move(label), std::move(enabled), widest);
    k->setToolTip(tip);
    return k;
}

int keyW(const QFont &base, const QString &label) {
    return QFontMetrics(keyFont(base)).horizontalAdvance(label.toUpper()) + 24;
}

QFrame *plate(QWidget *parent) { return new Plate(parent); }

// A line of text in the face's second light, wrapped and centred (what
// the face does on a speaker bed).
QWidget *spatialNote(const QString &text, QWidget *parent) {
    auto *l = new QLabel(text, parent);
    l->setWordWrap(true);
    l->setAlignment(Qt::AlignCenter);
    QFont f = l->font();
    f.setPixelSize(11);
    l->setFont(f);
    l->setProperty("fxNote", true);
    QPalette pal = l->palette();
    pal.setColor(QPalette::WindowText, Colors::of(parent->palette()).accentAlt);
    l->setPalette(pal);
    return l;
}

// Gives `root` and everything in it palette `p` (the app's style sheet
// keeps a palette from passing down on its own). Call once it is built.
void applyTint(QWidget *root, const QPalette &p) {
    QPalette note = p;
    note.setColor(QPalette::WindowText, Colors::of(p).accentAlt);
    root->setPalette(p);
    for (QWidget *w : root->findChildren<QWidget *>())
        w->setPalette(w->property("fxNote").toBool() ? note : p);
}

// A page per kind (`key`'s value through `pageOf`), the one shown
// following the value. The stack is as big as its biggest page.
QStackedWidget *pages(FxModel *m, const QString &key, int count, std::function<int(double)> pageOf,
                      std::function<QWidget *(int, QWidget *)> build, QWidget *parent) {
    auto *st = new QStackedWidget(parent);
    for (int i = 0; i < count; ++i)
        st->addWidget(build(i, st));
    const int k = m->k(key);
    auto show = [m, k, st, pageOf] {
        if (k >= 0)
            st->setCurrentIndex(std::clamp(pageOf(m->values()[k]), 0, st->count() - 1));
    };
    show();
    QObject::connect(m, &FxModel::edited, st, [k, show](int which, bool) {
        if (which == k || which < 0)
            show();
    });
    return st;
}

// Several values as one change (one undo step): all but the last live,
// the last final.
void setMany(FxModel *m, const QList<QPair<QString, double>> &vals) {
    for (int i = 0; i < vals.size(); ++i)
        m->setAt(m->k(vals[i].first), vals[i].second, i + 1 == vals.size());
}

// A dial for a control that takes whole steps: put on one when let go.
Dial *steppedDial(FxModel *m, const QString &key, int size, const QString &label, const QList<double> &marks,
                  Format fmt, QWidget *parent) {
    const int k = m->k(key);
    if (k < 0)
        return nullptr;
    const FxCtl c = m->ctls()[k];
    if (!fmt) {
        const QStringList choices = c.choices;
        const QString unit = c.unit;
        fmt = [choices, unit](double v) {
            if (!choices.isEmpty())
                return choices[std::clamp(static_cast<int>(std::lround(v)), 0, static_cast<int>(choices.size()) - 1)];
            return fmtUnit(std::round(v), unit);
        };
    }
    auto *d = new Dial(c.min, c.max, c.def, c.log, size, label.isEmpty() ? c.name : label, marks, fmt, parent);
    d->setObjectName(QStringLiteral("Dial:") + c.key);
    d->setValue(m->values()[k]);
    QObject::connect(d, &Dial::edited, m,
                     [m, k](double v, bool final) { m->setAt(k, final ? std::round(v) : v, final); });
    QObject::connect(m, &FxModel::edited, d, [m, k, d](int which, bool) {
        if (which == k || which < 0)
            d->setValue(m->values()[k]);
    });
    return d;
}

// `widgets` in rows of at most `perRow`, every cell as wide, a short
// last row centred under the others (layout.rs grid).
QWidget *grid(const QList<QWidget *> &widgets, int perRow, QWidget *parent) {
    auto *box = new QWidget(parent);
    auto *v = new QVBoxLayout(box);
    v->setContentsMargins(0, 0, 0, 0);
    v->setSpacing(0);
    const int n = static_cast<int>(widgets.size());
    const int per = std::clamp(perRow, 1, std::max(1, n));
    for (int at = 0; at < n; at += per) {
        const int here = std::min(per, n - at);
        auto *row = new QHBoxLayout;
        row->setSpacing(0);
        if (here < per)
            row->addStretch(per - here);
        for (int i = 0; i < here; ++i) {
            auto *cell = new QWidget(box);
            cell->setMinimumWidth(kCell);
            auto *ch = new QHBoxLayout(cell);
            ch->setContentsMargins(0, 0, 0, 0);
            if (QWidget *w = widgets[at + i]) {
                w->setParent(cell);
                ch->addWidget(w, 0, Qt::AlignCenter);
            }
            row->addWidget(cell, 2);
        }
        if (here < per)
            row->addStretch(per - here);
        v->addLayout(row);
    }
    return box;
}

} // namespace space

// ------------------------------------------------------------ Reverb

namespace {

using namespace space;

// A face with a hero dial either side of a display `display` wide.
constexpr int heroW(int display) { return 2 * kSide + display + 2 * kGap; }

// The Reverb window's tabs: the made spaces, then the recorded one.
const std::array<const char *, 7> kTabs = {"Room", "Hall", "Plate", "Spring", "Tape", "Impulse Response", "Studio"};
// The Studio tab (its kind is the Reverb's STUDIO).
constexpr int kStudioTab = 6;
// The Impulse Response tab.
constexpr int kImpulse = 5;
// The Reverb's Studio kind (af2_fx verb::STUDIO).
constexpr int kStudio = 5;
// The order the tabs are shown in: Studio first, the recorded space last.
const std::array<int, 7> kTabOrder = {kStudioTab, 0, 1, 2, 3, 4, kImpulse};
const std::array<const char *, 7> kTabTips = {
    QT_TRANSLATE_NOOP("Fx", "A small room: strong early reflections and a short, natural tail"),
    QT_TRANSLATE_NOOP("Fx", "A large hall: slow, soft and wide, with a long build"),
    QT_TRANSLATE_NOOP("Fx", "A plate: no reflections, a dense, bright wash"),
    QT_TRANSLATE_NOOP("Fx", "A spring: short and boingy, dark at both ends"),
    QT_TRANSLATE_NOOP("Fx", "A ring of tape echoes that blur into a tail, with wow and saturation"),
    QT_TRANSLATE_NOOP("Fx", "A recorded space: load any audio file of a room's, hall's or plate's echo"),
    QT_TRANSLATE_NOOP("Fx", "A studio: a dense, even room that grows and softens with its size, with early "
                            "reflections only when asked"),
};

// The tab a Reverb kind is shown on.
int tabOf(int kind) { return kind == kStudio ? kStudioTab : std::min(kind, 4); }
// The Reverb kind a made-space tab stands for.
int kindOf(int tab) { return tab == kStudioTab ? kStudio : tab; }

// A kind's faceplate: its face (top and bottom), its ink and its glow.
struct Look {
    QRgb face, face2, ink, glow;
};
// Room, Hall, Plate, Spring, Tape, Impulse Response, then Studio.
const std::array<Look, 7> kLooks = {{
    {0x32261c, 0x1c140e, 0xf2e2d0, 0xe0a46a},
    {0x1c2236, 0x10141f, 0xdbe4fb, 0x7fa8ff},
    {0x2a2d33, 0x16181c, 0xeef0f4, 0xd8dde6},
    {0x1d2b1c, 0x10190f, 0xdcefd8, 0x8fd18a},
    {0x332a14, 0x1d170a, 0xf4e8c8, 0xf0c050},
    {0x241d33, 0x120f1b, 0xece4ff, 0xb48cff},
    // Studio: graphite with a cool teal light.
    {0x1e262a, 0x101518, 0xe0f0f2, 0x5cd0c8},
}};

QPalette lookOf(const QPalette &base, int tab) {
    const Look &l = kLooks[static_cast<size_t>(tab)];
    return tinted(base, l.face, l.face2, l.ink, l.glow);
}

// The controls whose starting values differ between the Studio kind and
// the five made kinds: (key, Studio's, the made kinds') (af2_fx verb).
struct KindDefault {
    const char *key;
    double studio, made;
};
const std::array<KindDefault, 6> kKindDefaults = {{
    {"decay", 1500, 1800},
    {"early", 20, 40},
    {"diffusion", 50, 70},
    {"high_cut", 20000, 9000},
    {"low_cut", 20, 80},
    {"wet", 35, 30},
}};

// What to set when the Reverb goes from kind `from` to kind `to`: the
// kind, and each control still at `from`'s start moved to `to`'s.
QList<QPair<QString, double>> switchKind(FxModel *m, int from, int to) {
    QList<QPair<QString, double>> out{{QStringLiteral("kind"), double(to)}};
    for (const KindDefault &d : kKindDefaults) {
        const double a = from == kStudio ? d.studio : d.made, b = to == kStudio ? d.studio : d.made;
        if (a != b && std::abs(m->get(d.key) - a) < 0.5)
            out.append({QString::fromLatin1(d.key), b});
    }
    return out;
}

QString tabName(int t) { return QCoreApplication::translate("Fx", kTabs[static_cast<size_t>(t)]); }

int tabsW(const QFont &f) {
    int w = 0;
    for (int t = 0; t < 7; ++t)
        w += keyW(f, tabName(t));
    return w;
}

// The kind tabs across the top, `lit` the one shown; `pick` gets a tab
// clicked (never the lit one).
QWidget *kindTabs(FxModel *m, int lit, std::function<void(int)> pick, QWidget *parent) {
    auto *row = new QWidget(parent);
    auto *h = new QHBoxLayout(row);
    h->setContentsMargins(0, 0, 0, 0);
    h->setSpacing(0);
    for (int t : kTabOrder) {
        const QString tip = QCoreApplication::translate("Fx", kTabTips[static_cast<size_t>(t)]);
        std::function<void()> click;
        if (t != lit)
            click = [pick, t] { pick(t); };
        h->addWidget(key(m, tabName(t), [t, lit] { return t == lit; }, click, tip, true, row));
    }
    h->addStretch(1);
    return row;
}

// A Reverb level (%) as the Convolution Reverb's (dB).
double toDb(double pct) { return pct <= 0 ? -48.0 : std::clamp(20.0 * std::log10(pct / 100.0), -48.0, 6.0); }

// And back.
double toPct(double db) { return db <= -48.0 ? 0.0 : std::clamp(100.0 * std::pow(10.0, db / 20.0), 0.0, 100.0); }

// The settings that carry over when a Reverb slot becomes the
// Convolution Reverb (the levels from % to dB).
QList<QPair<QString, double>> toImpulse(FxModel *m) {
    QList<QPair<QString, double>> out{{"dry", toDb(m->get("dry"))}, {"wet", toDb(m->get("wet"))}};
    for (const char *k : {"predelay", "low_cut", "high_cut", "width"})
        out.append({QString::fromLatin1(k), m->get(k)});
    return out;
}

// And back: a Convolution Reverb slot becoming a Reverb of kind `kind`.
QList<QPair<QString, double>> fromImpulse(FxModel *m, int kind) {
    QList<QPair<QString, double>> out{
        {"kind", double(kind)}, {"dry", toPct(m->get("dry"))}, {"wet", toPct(m->get("wet"))}};
    for (const char *k : {"predelay", "low_cut", "high_cut"})
        out.append({QString::fromLatin1(k), m->get(k)});
    out.append({"width", std::min(m->get("width"), 100.0)});
    return out;
}

const QString kReverbId = QStringLiteral("af.reverb");
const QString kImpulseId = QStringLiteral("af.convolution_reverb");

// A framed group of small dials: its heading and its (key, name) dials,
// `perRow` to a row.
using Knobs = QList<QPair<QString, QString>>;
Group *dialGroup(FxModel *m, const QString &title, const Knobs &knobs, int perRow, QWidget *parent,
                 const std::function<void(Dial *)> &touch = {}) {
    auto *g = new Group(title, parent);
    QList<QWidget *> ws;
    for (const auto &[k, name] : knobs) {
        Dial *d = Dial::bound(m, k, kKnob, name, {}, {}, g);
        if (d && touch)
            touch(d);
        ws << d;
    }
    g->body()->addWidget(grid(ws, perRow, g));
    return g;
}

// The Reverb's face width: the big dials either side of the display.
constexpr int kVerbW = heroW(256);

QWidget *verbPage(FxModel *m, int kind, int w, QWidget *parent) {
    const int tab = tabOf(kind);
    QFrame *page = plate(parent);
    page->setPalette(lookOf(parent->palette(), tab));
    page->setMinimumWidth(w + 2 * (kGap + 2));
    auto *v = static_cast<QVBoxLayout *>(page->layout());
    v->addWidget(kindTabs(
        m, tab,
        [m, kind](int t) {
            // Impulse Response turns the slot into the Convolution Reverb.
            if (t == kImpulse)
                m->requestEffect(kImpulseId, toImpulse(m));
            else
                setMany(m, switchKind(m, kind, kindOf(t)));
        },
        page));
    v->addSpacing(kGap);
    const QString bedNote =
        QObject::tr("On the speaker bed: the tail spreads round the whole room (the LFE stays dry).");
    if (kind == kStudio) {
        // Studio: its ten long sliders, in the kind's light.
        if (QWidget *s = Panels::studio(m, page))
            v->addWidget(s);
        if (m->spatial) {
            v->addSpacing(kGapS);
            v->addWidget(spatialNote(bedNote, page));
        }
        v->addStretch(1);
        applyTint(page, page->palette());
        return page;
    }
    // Plates and springs have no walls to bounce off.
    const bool noEarly = kind == 2 || kind == 3;
    const int disp = w - 2 * kSide - 2 * kGap;
    const QString kindName = tabName(tab).toLower();
    Canvas *scr = screen(
        m, QSize(disp, 128), [m] { return secs(m->get("decay")); },
        [m, kindName] { return QObject::tr("%1 · pre-delay %2").arg(kindName, secs(m->get("predelay"))); },
        [m, noEarly](QPainter &p, const QRectF &r, const QColor &light, const Colors &c) {
            const double pre = m->get("predelay"), decay = std::max(1.0, m->get("decay"));
            const double early = noEarly ? 0.0 : m->get("early") / 100.0;
            const double size = m->get("size") / 100.0;
            const double rough = 1.0 - m->get("diffusion") / 100.0;
            const QColor ink = fade(c.text, 0.6);
            const double span = std::max(pre + decay * 1.15, 300.0);
            auto x = [&](double ms) { return r.left() + r.width() * (ms / span); };
            bar(p, r.left() + 1.5, r.bottom(), r.height(), 3, ink);
            const int n = 70;
            for (int i = 0; i < n; ++i) {
                const double t = double(i) / n * decay;
                const double level = std::max(1.0 - t / decay, 0.0);
                const double s = std::sin(i * 12.9898) * 43758.5453;
                const double noise = std::abs(s - std::trunc(s));
                const double h = level * (1.0 - rough * 0.5 * noise) * 0.85;
                bar(p, x(pre + t), r.bottom(), r.height() * h, 2, fade(light, 0.55));
            }
            if (early > 0) {
                const double len = 15 + size * 70;
                for (int i = 0; i < 9; ++i) {
                    const double at = pre + len * std::fmod(i * 0.618, 1.0);
                    const double h = early * (0.55 + 0.45 * std::fmod(i * 0.37, 1.0));
                    bar(p, x(at), r.bottom(), r.height() * h, 2.5, light);
                }
            }
        },
        page);
    v->addWidget(hero(Dial::bound(m, "size", kHero, QObject::tr("Size"), {0, 50, 100}), scr,
                      Dial::bound(m, "decay", kHero, QObject::tr("Decay"), {100, 1000, 20000}), page));
    v->addSpacing(kGap);
    // The groups two to a row, every dial in a cell of one width.
    auto early = [noEarly](Dial *d) {
        if (noEarly && d->objectName() == QLatin1String("Dial:early")) {
            d->setEnabled(false);
            d->setToolTip(QObject::tr("Plates and springs have no walls to bounce off"));
        }
    };
    v->addWidget(groupRow(
        {dialGroup(m, QObject::tr("Space"),
                   {{"predelay", QObject::tr("Pre-delay")}, {"early", QObject::tr("Early")}, {"width", QObject::tr("Width")}},
                   3, page, early),
         dialGroup(m, QObject::tr("Character"),
                   {{"damping", QObject::tr("Damping")},
                    {"diffusion", QObject::tr("Diffusion")},
                    {"modulation", QObject::tr("Motion")}},
                   3, page)},
        {1, 1}, page));
    v->addSpacing(kGapS);
    v->addWidget(groupRow(
        {dialGroup(m, QObject::tr("Filters"), {{"low_cut", QObject::tr("Lo cut")}, {"high_cut", QObject::tr("Hi cut")}}, 3,
                   page),
         dialGroup(m, QObject::tr("Output"), {{"dry", QObject::tr("Dry")}, {"wet", QObject::tr("Wet")}}, 3, page)},
        {1, 1}, page));
    if (m->spatial) {
        v->addSpacing(kGapS);
        v->addWidget(spatialNote(bedNote, page));
    }
    v->addStretch(1);
    applyTint(page, page->palette());
    return page;
}

// The Convolution Reverb's face width: its three groups of dials.
constexpr int kConvW = 7 * kCell + 2 * kGap + 6 * kPad;

// The slot's response file as the display draws it, read once per file
// and rate (reading decodes it).
struct IrCache {
    QString data;
    int rate = -1;
    bool ok = false;
    QString error, name;
    double secs = 0;
    int channels = 0, fileRate = 0;
    // Level over time on a dB scale (0..1 from -60 dB to the peak).
    QList<float> shape;

    void update(FxModel *m) {
        if (m->data() == data && m->rate == rate)
            return;
        data = m->data();
        rate = m->rate;
        const QByteArray d = data.toUtf8();
        const af2::IrShape s =
            af2::fx_ir_shape(rust::Str(d.constData(), static_cast<size_t>(d.size())), static_cast<uint32_t>(rate));
        auto qs = [](const rust::String &t) { return QString::fromUtf8(t.data(), static_cast<qsizetype>(t.size())); };
        ok = s.ok;
        error = qs(s.error);
        name = qs(s.name);
        secs = s.secs;
        channels = static_cast<int>(s.channels);
        fileRate = static_cast<int>(s.file_rate);
        shape.clear();
        for (float v : s.shape)
            shape << v;
    }
};

QString channelsText(int n) {
    switch (n) {
    case 1:
        return QObject::tr("mono");
    case 2:
        return QObject::tr("stereo");
    case 4:
        return QObject::tr("true stereo (4 channels)");
    default:
        return QObject::tr("%1 channels, used as stereo").arg(n);
    }
}

} // namespace

QWidget *verb(FxModel *m, QWidget *parent) {
    if (!m->has("kind") || !m->has("decay"))
        return nullptr;
    const int w = std::max(kVerbW, tabsW(parent->font()));
    return pages(
        m, "kind", kStudio + 1, [](double v) { return static_cast<int>(std::lround(v)); },
        [m, w](int kind, QWidget *st) { return verbPage(m, kind, w, st); }, parent);
}

QWidget *convolution(FxModel *m, QWidget *parent) {
    if (!m->has("length") || !m->has("wet"))
        return nullptr;
    const QFont font = parent->font();
    const QString load = QObject::tr("Load"), another = QObject::tr("Load another"), clear = QObject::tr("Clear");
    // The face is as wide with a file as without one.
    const int widest = keyW(font, another) + keyW(font, clear);
    const int tabs = tabsW(font);
    // The tabs and the Load and Clear switches on one line when they fit
    // a face a little wider than the dials need, else the switches go
    // on a line of their own at the right.
    const bool oneLine = tabs + kGap + widest <= kConvW + 80;
    const int w = oneLine ? std::max(kConvW, tabs + kGap + widest) : std::max(kConvW, tabs);
    QFrame *page = plate(parent);
    page->setProperty("ownsData", true);
    page->setPalette(lookOf(parent->palette(), kImpulse));
    page->setMinimumWidth(w + 2 * (kGap + 2));
    auto *v = static_cast<QVBoxLayout *>(page->layout());
    auto has = [m] { return !m->data().isEmpty(); };
    // A made kind turns the slot back into the Reverb.
    QWidget *tabRow = kindTabs(m, kImpulse, [m](int t) { m->requestEffect(kReverbId, fromImpulse(m, kindOf(t))); }, page);
    auto *switches = new QWidget(page);
    auto *sh = new QHBoxLayout(switches);
    sh->setContentsMargins(0, 0, 0, 0);
    sh->setSpacing(0);
    sh->addStretch(1);
    QWidget *loadKey = dataKey(
        m, [has, load, another] { return has() ? another : load; }, another, [has] { return !has(); },
        [m] { m->requestLoad(2); }, [] { return true; }, QObject::tr("Pick an audio file of a space's echo"), switches);
    loadKey->setObjectName("Key:Load");
    sh->addWidget(loadKey);
    QWidget *clearKey = dataKey(
        m, [clear] { return clear; }, clear, [] { return false; }, [m] { m->requestClear(2); }, has,
        QObject::tr("Remove the impulse response"), switches);
    clearKey->setObjectName("Key:Clear");
    sh->addWidget(clearKey);
    if (oneLine) {
        auto *line = new QHBoxLayout;
        line->setSpacing(0);
        line->addWidget(tabRow, 1);
        line->addWidget(switches);
        v->addLayout(line);
    } else {
        v->addWidget(tabRow);
        v->addSpacing(4);
        v->addWidget(switches);
    }
    v->addSpacing(kGap);
    auto ir = std::make_shared<IrCache>();
    Canvas *scr = screen(
        m, QSize(w, 150),
        [m, ir] {
            ir->update(m);
            return ir->ok ? QStringLiteral("%1 s").arg(ir->secs * m->get("length") / 100.0, 0, 'f', 2)
                          : QStringLiteral("--");
        },
        [m, ir] {
            ir->update(m);
            if (!m->loadError().isEmpty())
                return m->loadError();
            if (ir->ok)
                return QStringLiteral("%1 · %2 · %3 kHz")
                    .arg(ir->name, channelsText(ir->channels))
                    .arg(ir->fileRate / 1000.0, 0, 'f', 1);
            if (!ir->error.isEmpty())
                return QObject::tr("Could not be read: %1. Only the dry sound plays until it is loaded again.")
                    .arg(ir->error);
            return QObject::tr("no impulse response loaded");
        },
        [m, ir](QPainter &p, const QRectF &r, const QColor &light, const Colors &c) {
            ir->update(m);
            for (double g : {0.25, 0.5, 0.75}) {
                const double y = r.top() + r.height() * g;
                p.setPen(QPen(fade(light, 0.18), 1));
                p.drawLine(QPointF(r.left(), y), QPointF(r.right(), y));
            }
            const QColor ink = c.text;
            if (!ir->ok || ir->shape.isEmpty()) {
                QFont f = p.font();
                f.setPixelSize(11);
                p.setFont(f);
                p.setPen(fade(ink, 0.6));
                p.drawText(r, Qt::AlignCenter | Qt::TextWordWrap,
                           QObject::tr("Load any audio file of a space's echo: a room, hall, plate, spring, or "
                                       "something stranger."));
                return;
            }
            const double keep = m->get("length") / 100.0;
            const double pre = m->get("predelay") / 1000.0;
            const double total = std::max(1e-6, ir->secs + pre);
            const double x0 = r.left() + r.width() * (pre / total);
            const double span = r.width() * (ir->secs / total);
            const double keepX = x0 + span * keep;
            const int n = std::max<int>(2, static_cast<int>(ir->shape.size()));
            QPainterPath area;
            area.moveTo(x0, r.bottom());
            for (int k = 0; k < ir->shape.size(); ++k)
                area.lineTo(x0 + span * k / (n - 1), r.bottom() - (r.height() - 4) * ir->shape[k]);
            area.lineTo(x0 + span * (ir->shape.size() - 1) / (n - 1), r.bottom());
            area.closeSubpath();
            // Lit up to what Length keeps, faint after.
            auto fill = [&](double from, double to, double top, double foot) {
                QLinearGradient g(0, r.top(), 0, r.bottom());
                g.setColorAt(0, fade(light, top));
                g.setColorAt(1, fade(light, foot));
                p.save();
                p.setClipRect(QRectF(QPointF(from, r.top()), QPointF(to, r.bottom())));
                p.fillPath(area, g);
                p.restore();
            };
            fill(r.left(), keepX, 0.85, 0.12);
            fill(keepX, r.right() + 1, 0.12, 0.04);
            auto dashed = [&](double x, const QColor &col) {
                QPen pen(col, 1);
                pen.setDashPattern({3, 3});
                p.setPen(pen);
                p.drawLine(QPointF(x, r.top()), QPointF(x, r.bottom()));
            };
            if (keep < 0.999)
                dashed(keepX, fade(ink, 0.7));
            if (pre > 0)
                dashed(x0, fade(light, 0.6));
        },
        page);
    QObject::connect(m, &FxModel::dataChanged, scr, [scr] { scr->update(); });
    v->addWidget(scr);
    v->addSpacing(kGap);
    // Each group as wide as its dials need, every dial in a cell of one
    // width.
    auto group = [&](const QString &title, const Knobs &knobs) {
        return dialGroup(m, title, knobs, static_cast<int>(knobs.size()), page);
    };
    v->addWidget(groupRow({group(QObject::tr("Response"), {{"predelay", QObject::tr("Pre-delay")},
                                                           {"length", QObject::tr("Length")},
                                                           {"width", QObject::tr("Width")}}),
                           group(QObject::tr("Filters"),
                                 {{"low_cut", QObject::tr("Lo cut")}, {"high_cut", QObject::tr("Hi cut")}}),
                           group(QObject::tr("Output"), {{"dry", QObject::tr("Dry")}, {"wet", QObject::tr("Wet")}})},
                          {3, 2, 2}, page));
    if (m->spatial) {
        v->addSpacing(kGapS);
        v->addWidget(spatialNote(
            QObject::tr("On the speaker bed: the response is spread round the whole room (the LFE stays dry)."), page));
    }
    v->addStretch(1);
    applyTint(page, page->palette());
    return page;
}

} // namespace Fx::Panels
