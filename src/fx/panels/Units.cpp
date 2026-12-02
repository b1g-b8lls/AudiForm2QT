// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.
// Ported from AudiForm 2's app/src/fx_windows (units.rs),
// © The Audiform2 contributors, GPL-3.0-or-later.
//
// The insides of four effect windows, rebuilt after the project lead's
// Audiform windows:
//
// * Amp Model: a dark faceplate under a woven grille band, then four
//   sections: Amp (the Gate switch over its threshold, Input, Boost,
//   Tight, Bass, Middle, Treble, Output), Cab (the Cabinet switch, the
//   built-in cabinet, Use IR and Level Match), Mic (two mics, each a kind,
//   Position, Distance and Pan, with Blend between them) and Room (Room,
//   Size and Double); a note. The capture and the cabinet IR each have a
//   file row with Load and Clear.
// * Tube Preamp and Opto Leveler: a charcoal faceplate with brass trim,
//   big numbered dials either side of a cream needle meter with lever
//   switches under it, and small dials for the rest.
// * Limiter: Peak or True peak at the top, long numbered sliders for the
//   maximum level, input boost, look-ahead and release, and Link channels.
//
// Each faceplate's own colours are blended into the theme (mostly its
// own on a dark theme, a tint on a light one), so the dials and value
// boxes read on it. The needle follows the level worked out from the
// rack's meters, as the effect's own meter is not plumbed to the app.
#include "fx/panels/Panels.h"

#include <QCheckBox>
#include <QComboBox>
#include <QGraphicsOpacityEffect>
#include <QHBoxLayout>
#include <QHelpEvent>
#include <QLabel>
#include <QLinearGradient>
#include <QMouseEvent>
#include <QPainter>
#include <QPushButton>
#include <QRadialGradient>
#include <QRadioButton>
#include <QToolTip>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>
#include <memory>
#include <optional>

#include "fx/FxModel.h"
#include "fx/FxParts.h"
#include "fx/FxWidgets.h"

#include "af2_bridge_cxx/lib.h"

namespace Fx::Panels {

namespace {

QFont px(const QFont &base, double size, double spacing = 0, bool bold = false) {
    QFont f = base;
    f.setPixelSize(std::max(7, static_cast<int>(std::lround(size))));
    if (spacing != 0)
        f.setLetterSpacing(QFont::AbsoluteSpacing, spacing);
    f.setBold(bold);
    return f;
}

// Text with its anchor at `at` (Qt alignment flags pick which point).
void text(QPainter &p, const QPointF &at, Qt::Alignment align, const QString &s) {
    const QFontMetricsF fm(p.font());
    const double w = fm.horizontalAdvance(s) + 2, h = fm.height();
    double x = at.x(), y = at.y();
    if (align & Qt::AlignHCenter)
        x -= w / 2;
    else if (align & Qt::AlignRight)
        x -= w;
    if (align & Qt::AlignVCenter)
        y -= h / 2;
    else if (align & Qt::AlignBottom)
        y -= h;
    p.drawText(QRectF(x, y, w, h), Qt::AlignCenter, s);
}

// A widget drawn by a function (told where the pointer is), repainted
// when the model changes; clicks and tips by position.
class Pad : public QWidget {
public:
    using Paint = std::function<void(QPainter &, const QRectF &, const Colors &, const std::optional<QPointF> &)>;
    Pad(FxModel *m, QSize size, Paint paint, QWidget *parent) : QWidget(parent), m_paint(std::move(paint)) {
        setFixedSize(size);
        setMouseTracking(true);
        connect(m, &FxModel::edited, this, [this] { update(); });
    }
    std::function<void(const QPointF &)> click;
    std::function<QString(const QPointF &)> tip;

protected:
    void paintEvent(QPaintEvent *) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        m_paint(p, QRectF(rect()), Colors::of(palette()), m_hover);
    }
    void mouseMoveEvent(QMouseEvent *e) override {
        m_hover = e->position();
        update();
    }
    void leaveEvent(QEvent *) override {
        m_hover.reset();
        update();
    }
    void mousePressEvent(QMouseEvent *e) override {
        if (e->button() == Qt::LeftButton && click)
            click(e->position());
    }
    void mouseDoubleClickEvent(QMouseEvent *e) override { mousePressEvent(e); }
    bool event(QEvent *e) override {
        if (e->type() == QEvent::ToolTip && tip) {
            auto *h = static_cast<QHelpEvent *>(e);
            const QString t = tip(h->pos());
            if (t.isEmpty())
                QToolTip::hideText();
            else
                QToolTip::showText(h->globalPos(), t, this);
            return true;
        }
        return QWidget::event(e);
    }

private:
    Paint m_paint;
    std::optional<QPointF> m_hover;
};

// A row of cells `width` wide, split by `weights`, each widget centred
// in its cell (layout.rs row).
QWidget *row(const QList<QWidget *> &widgets, const QList<double> &weights, int width, QWidget *parent) {
    auto *r = new QWidget(parent);
    auto *h = new QHBoxLayout(r);
    h->setContentsMargins(0, 0, 0, 0);
    h->setSpacing(0);
    double total = 0;
    for (double w : weights)
        total += w;
    for (int i = 0; i < widgets.size(); ++i) {
        auto *cell = new QWidget(r);
        cell->setMinimumWidth(static_cast<int>(width * weights.value(i, 1) / std::max(total, 1e-3)));
        auto *ch = new QHBoxLayout(cell);
        ch->setContentsMargins(0, 0, 0, 0);
        if (QWidget *w = widgets[i]) {
            w->setParent(cell);
            ch->addWidget(w, 0, Qt::AlignCenter);
        }
        h->addWidget(cell, static_cast<int>(weights.value(i, 1) * 100));
    }
    return r;
}

QWidget *centred(QWidget *w, int width, QWidget *parent) { return row({w}, {1}, width, parent); }

// Fades and disables `w` while `when` is false.
// Returns the check, to run again when something else it reads changes.
std::function<void()> enabledWhen(FxModel *m, QWidget *w, std::function<bool()> when) {
    auto *fade = new QGraphicsOpacityEffect(w);
    w->setGraphicsEffect(fade);
    auto show = [w, fade, when] {
        const bool on = when();
        w->setEnabled(on);
        fade->setOpacity(on ? 1.0 : 0.45);
        fade->setEnabled(!on);
    };
    show();
    QObject::connect(m, &FxModel::edited, w, show);
    return show;
}

// ---------------------------------------------------------------- Looks

// A faceplate's colours: face (top, bottom), ink, light and trim.
struct Look {
    QColor face, face2, ink, glow, trim;
};

// The Amp Model's: dark green-black with a hot orange light.
const Look kAmpLook{QColor(0x2b, 0x2d, 0x2c), QColor(0x1d, 0x1f, 0x1e), QColor(0xe4, 0xe6, 0xe1),
                    QColor(0xe2, 0x68, 0x3c), QColor(0x3c, 0x40, 0x3e)};

// The tube units': charcoal with amber ink and brass trim.
const Look kTubeLook{QColor(0x2c, 0x2d, 0x30), QColor(0x1f, 0x20, 0x22), QColor(0xea, 0xdf, 0xc4),
                     QColor(0xd9, 0xa4, 0x41), QColor(0x8a, 0x6a, 0x2d)};

// The theme with a faceplate's colours blended in, as a palette for the
// plate and everything on it.
QPalette tinted(const QPalette &base, const Look &look) {
    const Colors th = Colors::of(base);
    Colors t = th;
    if (th.dark) {
        t.raised = mix(th.raised, look.face, 0.85);
        t.background = mix(th.background, look.face2, 0.85);
        t.panel = mix(th.panel, look.face2, 0.7);
        t.accent = mix(th.accent, look.glow, 0.9);
        t.text = mix(th.text, look.ink, 0.75);
        t.dim = mix(th.dim, mix(look.ink, look.face, 0.45), 0.6);
        t.border = mix(th.border, look.face2, 0.4);
    } else {
        t.raised = mix(th.raised, look.glow, 0.10);
        t.background = mix(th.background, look.glow, 0.08);
        t.panel = mix(th.panel, look.glow, 0.06);
        t.accent = mix(mix(look.glow, Qt::black, 0.4), th.accent, 0.2);
        t.accentAlt = mix(th.accentAlt, t.accent, 0.5);
    }
    QPalette p = base;
    for (auto role : {QPalette::WindowText, QPalette::Text, QPalette::ButtonText})
        p.setColor(role, t.text);
    p.setColor(QPalette::PlaceholderText, t.dim);
    p.setColor(QPalette::Highlight, t.accent);
    p.setColor(QPalette::Window, t.panel);
    p.setColor(QPalette::Button, t.raised);
    p.setColor(QPalette::Dark, t.background);
    p.setColor(QPalette::Midlight, t.border);
    p.setColor(QPalette::LinkVisited, t.accentAlt);
    return p;
}

// A faceplate `w` wide inside its margin (`top` more room at the top),
// its face blended from top to bottom with an inset line of the look's
// trim colour; `grille` draws the Amp Model's woven band across the top.
class Plate : public QWidget {
public:
    Plate(const Look &look, int w, int top, bool grille, QWidget *parent)
        : QWidget(parent), m_look(look), m_grille(grille ? top : 0) {
        setPalette(tinted(parent ? parent->palette() : palette(), look));
        setAutoFillBackground(false);
        setFixedWidth(w + 2 * kGap);
        m_body = new QVBoxLayout(this);
        m_body->setContentsMargins(kGap, kGapS + top, kGap, kGap);
        m_body->setSpacing(6);
    }
    QVBoxLayout *body() const { return m_body; }

protected:
    void paintEvent(QPaintEvent *) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        const Colors c = Colors::of(palette());
        const QRectF r = QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5);
        constexpr double rad = 6;
        vgrad(p, r, rad, c.raised, c.background);
        p.setBrush(Qt::NoBrush);
        p.setPen(QPen(c.dark ? m_look.trim : alpha(m_look.trim, 120), 2));
        p.drawRoundedRect(QRectF(rect()).adjusted(1.5, 1.5, -1.5, -1.5), rad, rad);
        p.setPen(QPen(QColor(0, 0, 0, 200), 1));
        p.drawRoundedRect(r, rad, rad);
        if (m_grille)
            grille(p);
    }

private:
    // The woven band across the top of the Amp Model's plate.
    void grille(QPainter &p) {
        const QRectF band(1, 1, width() - 2, m_grille);
        p.save();
        p.setClipRect(band);
        p.fillRect(band, QColor(0x3a, 0x35, 0x29));
        const int n = static_cast<int>((band.width() + band.height()) / 5) + 1;
        for (int k = 0; k < n; ++k) {
            const double x = band.left() + k * 5.0;
            p.setPen(QPen(QColor(255, 255, 255, 14), 2));
            p.drawLine(QPointF(x, band.bottom()), QPointF(x + band.height(), band.top()));
            p.setPen(QPen(QColor(0, 0, 0, 80), 2));
            p.drawLine(QPointF(x, band.top()), QPointF(x + band.height(), band.bottom()));
        }
        p.restore();
        p.setPen(QPen(QColor(0x6b, 0x5f, 0x45), 2));
        p.drawLine(QPointF(band.left(), band.bottom() + 1), QPointF(band.right(), band.bottom() + 1));
    }

    Look m_look;
    int m_grille;
    QVBoxLayout *m_body;
};

// A small muted note under the controls.
QWidget *plateNote(const QString &s, int w, QWidget *parent) {
    auto *l = new QLabel(s, parent);
    l->setWordWrap(true);
    l->setAlignment(Qt::AlignCenter);
    l->setFixedWidth(w);
    l->setFont(px(l->font(), 10.5));
    QPalette pal = l->palette();
    pal.setColor(QPalette::WindowText, Colors::of(parent->palette()).dim);
    l->setPalette(pal);
    return l;
}

// A lit push switch for toggle `key`: an LED and a name in capitals.
QWidget *ledToggle(FxModel *m, const QString &key, const QString &label, QWidget *parent) {
    const FxCtl *ctl = m->ctl(key);
    if (!ctl)
        return nullptr;
    const QString name = ctl->name, caps = label.toUpper();
    const QFont f = px(parent->font(), 10);
    const int tw = static_cast<int>(std::ceil(QFontMetricsF(f).horizontalAdvance(caps)));
    auto *pad = new Pad(
        m, QSize(tw + 30, 22),
        [m, key, caps](QPainter &p, const QRectF &r, const Colors &c, const std::optional<QPointF> &hover) {
            const bool on = m->on(key);
            const QRectF b = r.adjusted(0.5, 0.5, -0.5, -0.5);
            vgrad(p, b, 3, mix(c.raised, c.text, hover ? 0.16 : 0.10), mix(c.raised, c.background, 0.5));
            p.setBrush(Qt::NoBrush);
            p.setPen(QPen(QColor(0, 0, 0, 200), 1));
            p.drawRoundedRect(b, 3, 3);
            const QPointF led(r.left() + 12, r.center().y());
            if (on) {
                p.setPen(Qt::NoPen);
                p.setBrush(alpha(c.accent, 50));
                p.drawEllipse(led, 6, 6);
                p.setBrush(c.accent);
                p.drawEllipse(led, 3.5, 3.5);
            } else {
                p.setBrush(mix(c.accent, c.background, 0.78));
                p.setPen(QPen(QColor(0, 0, 0, 160), 1));
                p.drawEllipse(led, 3.5, 3.5);
            }
            p.setFont(px(p.font(), 10));
            p.setPen(c.text);
            text(p, QPointF(r.left() + 21, r.center().y()), Qt::AlignLeft | Qt::AlignVCenter, caps);
        },
        parent);
    pad->setObjectName(QStringLiteral("Switch:") + key);
    pad->click = [m, key](const QPointF &) { m->set(key, m->on(key) ? 0 : 1); };
    pad->tip = [m, key, name](const QPointF &) {
        return QStringLiteral("%1: %2").arg(name, m->on(key) ? QObject::tr("on") : QObject::tr("off"));
    };
    return pad;
}

// ---------------------------------------------------------------- Amp Model

constexpr int kAmpW = 540;
constexpr int kGrilleH = 14;

// A section heading on the Amp Model's plate: the name in small capitals
// and a rule across the rest of the width.
QWidget *ampSection(FxModel *m, const QString &title, QWidget *parent) {
    return new Pad(
        m, QSize(kAmpW, 16),
        [title](QPainter &p, const QRectF &, const Colors &c, const std::optional<QPointF> &) {
            const QRectF r(0, 2, kAmpW, 14);
            p.setFont(px(p.font(), 10.5));
            const QString t = title.toUpper();
            const double tw = QFontMetricsF(p.font()).horizontalAdvance(t);
            p.setPen(c.accent);
            text(p, QPointF(r.left(), r.center().y()), Qt::AlignLeft | Qt::AlignVCenter, t);
            p.setPen(QPen(alpha(c.text, 40), 1));
            p.drawLine(QPointF(r.left() + tw + 8, r.center().y()), QPointF(r.right(), r.center().y()));
        },
        parent);
}

QString qs(const rust::String &s) { return QString::fromUtf8(s.data(), static_cast<qsizetype>(s.size())); }

// The amp slot's summary (upstream's af2_fx amp::summary), read again
// only when its data changes: the data holds the whole capture (often
// hundreds of KB of JSON), too much to parse on every change.
struct AmpSum {
    bool model = false, modelHasCab = false, ir = false;
    QString name, kind, gear, detail, irName, problem;
    double rate = 0; // the capture's (0: not given)
    unsigned irMs = 0, irRate = 0;
};

AmpSum ampSummary(const QString &data) {
    const QByteArray d = data.toUtf8();
    const af2::AmpSummary s = af2::fx_amp_summary(rust::Str(d.constData(), static_cast<size_t>(d.size())));
    AmpSum a;
    a.model = s.has_model;
    a.name = qs(s.model_name);
    a.kind = qs(s.model_kind);
    a.rate = s.model_rate;
    a.gear = qs(s.model_gear);
    a.detail = qs(s.model_detail);
    a.modelHasCab = s.model_has_cab;
    a.ir = s.has_ir;
    a.irName = qs(s.ir_name);
    a.irMs = s.ir_ms;
    a.irRate = s.ir_rate;
    a.problem = qs(s.problem);
    return a;
}

QString khz(double rate) {
    const double k = rate / 1000;
    return std::abs(k - std::round(k)) < 1e-6 ? QString::number(k, 'f', 0) : QString::number(k, 'g', 12);
}

// One file in use: what it is, its name (or what happens without it) and
// a line about it, with Load and Clear.
class FileRow : public QWidget {
public:
    FileRow(FxModel *m, int which, const QString &what, const QString &empty, QWidget *parent)
        : QWidget(parent), m_empty(empty) {
        setFixedWidth(kAmpW);
        const Colors c = Colors::of(parent->palette());
        auto *h = new QHBoxLayout(this);
        h->setContentsMargins(8, 6, 8, 6);
        h->setSpacing(8);
        auto *head = new QLabel(what.toUpper(), this);
        head->setFixedWidth(64);
        head->setFont(px(head->font(), 10));
        tint(head, c.accent);
        h->addWidget(head);
        constexpr int btnW = 118;
        m_nameW = std::max(60, kAmpW - 16 - 64 - btnW - 16);
        auto *col = new QWidget(this);
        col->setFixedSize(m_nameW, 30);
        auto *v = new QVBoxLayout(col);
        v->setContentsMargins(0, 0, 0, 0);
        v->setSpacing(1);
        m_name = new QLabel(col);
        m_meta = new QLabel(col);
        m_meta->setFont(px(m_meta->font(), 10));
        tint(m_meta, alpha(c.text, 140));
        v->addStretch(1);
        v->addWidget(m_name);
        v->addWidget(m_meta);
        v->addStretch(1);
        h->addWidget(col);
        h->addStretch(1);
        auto *load = new QPushButton(QObject::tr("Load..."), this);
        load->setObjectName(QStringLiteral("Load:%1").arg(which));
        m_clear = new QPushButton(QObject::tr("Clear"), this);
        m_clear->setObjectName(QStringLiteral("Clear:%1").arg(which));
        h->addWidget(load);
        h->addWidget(m_clear);
        connect(load, &QPushButton::clicked, m, [m, which] { m->requestLoad(which); });
        connect(m_clear, &QPushButton::clicked, m, [m, which] { m->requestClear(which); });
        m_text = c.text;
    }
    // Shows a file (`name` empty: none loaded).
    void show(const QString &name, const QString &meta, const QString &tip) {
        const bool has = !name.isEmpty();
        const QString t = has ? name : m_empty;
        m_name->setFont(px(font(), has ? 12 : 11));
        tint(m_name, has ? m_text : alpha(m_text, 128));
        m_name->setText(QFontMetrics(m_name->font()).elidedText(t, Qt::ElideRight, m_nameW));
        m_name->setToolTip(has ? tip : m_empty);
        m_meta->setText(meta);
        m_meta->setVisible(has);
        m_clear->setVisible(has);
    }

protected:
    void paintEvent(QPaintEvent *) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        const Colors c = Colors::of(palette());
        p.setBrush(mix(c.background, Qt::black, 0.45));
        p.setPen(QPen(QColor(0, 0, 0, 220), 1));
        p.drawRoundedRect(QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5), 4, 4);
    }

private:
    static void tint(QLabel *l, const QColor &col) {
        QPalette pal = l->palette();
        pal.setColor(QPalette::WindowText, col);
        l->setPalette(pal);
    }
    QString m_empty;
    int m_nameW = 60;
    QLabel *m_name, *m_meta;
    QPushButton *m_clear;
    QColor m_text;
};

// A warning line on the Amp Model's plate (hidden while empty).
QLabel *warning(QWidget *parent) {
    auto *l = new QLabel(parent);
    l->setObjectName("AmpWarning");
    l->setWordWrap(true);
    l->setFixedWidth(kAmpW);
    l->setFont(px(l->font(), 10.5));
    QPalette pal = l->palette();
    pal.setColor(QPalette::WindowText, QColor(0xf0, 0xb4, 0x6a));
    l->setPalette(pal);
    l->hide();
    return l;
}

QString panText(double v) {
    if (std::abs(v) < 1)
        return QStringLiteral("C");
    return v < 0 ? QStringLiteral("L%1").arg(-v, 0, 'f', 0) : QStringLiteral("R%1").arg(v, 0, 'f', 0);
}

// One mic's column: its name, the kind and its Position, Distance and Pan.
QWidget *micColumn(FxModel *m, int w, const QString &which, QWidget *parent) {
    auto *col = new QWidget(parent);
    col->setFixedWidth(w);
    auto *v = new QVBoxLayout(col);
    v->setContentsMargins(0, 0, 0, 0);
    v->setSpacing(6);
    auto *name = new QLabel(QObject::tr("MIC %1").arg(which.toUpper()), col);
    name->setFont(px(name->font(), 10));
    QPalette pal = name->palette();
    pal.setColor(QPalette::WindowText, alpha(Colors::of(parent->palette()).text, 170));
    name->setPalette(pal);
    v->addWidget(name, 0, Qt::AlignHCenter);
    v->addWidget(centred(Segmented::bound(m, "mic_" + which,
                                          {QObject::tr("Dynamic: a forward presence peak, tight lows"),
                                           QObject::tr("Ribbon: dark and round, more proximity bass"),
                                           QObject::tr("Condenser: open and airy, most detail")},
                                          col),
                         w, col));
    auto position = [](double x) {
        if (x < 1)
            return QObject::tr("Centre");
        if (x > 99)
            return QObject::tr("Edge");
        return QStringLiteral("%1%").arg(x, 0, 'f', 0);
    };
    v->addWidget(row({Dial::bound(m, "pos_" + which, 40, QObject::tr("Position"), {}, position, col),
                      Dial::bound(m, "dist_" + which, 40, QObject::tr("Distance"), {}, {}, col),
                      Dial::bound(m, "pan_" + which, 40, QObject::tr("Pan"), {0.0}, panText, col)},
                     {1, 1, 1}, w, col));
    return col;
}

// ---------------------------------------------------------------- Tube units

constexpr int kTubeW = 600;
constexpr int kBig = 108;
constexpr int kSmall = 58;
// Audiform's numbered dial scale.
const QList<double> kNums{0, 10, 20, 30, 40, 50, 60, 70, 80, 90, 100};

// The title strip: the name in amber capitals and what it is.
QWidget *tubeTitle(FxModel *m, const QString &name, const QString &sub, QWidget *parent) {
    return new Pad(
        m, QSize(kTubeW, 22 + 2 + kGapS - 6),
        [name, sub](QPainter &p, const QRectF &, const Colors &c, const std::optional<QPointF> &) {
            p.setFont(px(p.font(), 15, 1.8, true));
            const QString t = name.toUpper();
            const double tw = QFontMetricsF(p.font()).horizontalAdvance(t);
            p.setPen(c.accent);
            text(p, QPointF(0, 10), Qt::AlignLeft | Qt::AlignVCenter, t);
            QFont s = px(p.font(), 10, 0.8);
            s.setBold(false);
            s.setItalic(true);
            p.setFont(s);
            p.setPen(alpha(c.text, 150));
            text(p, QPointF(tw + 10, 11), Qt::AlignLeft | Qt::AlignVCenter, sub);
            p.setPen(QPen(alpha(c.accent, 90), 1));
            p.drawLine(QPointF(0, 23.5), QPointF(kTubeW, 23.5));
        },
        parent);
}

// The rule above the small dials.
QWidget *tubeRule(FxModel *m, QWidget *parent) {
    return new Pad(
        m, QSize(kTubeW, 4),
        [](QPainter &p, const QRectF &, const Colors &c, const std::optional<QPointF> &) {
            p.setPen(QPen(alpha(c.accent, 52), 1));
            p.drawLine(QPointF(0, 1.5), QPointF(kTubeW, 1.5));
        },
        parent);
}

// A lever switch: `key`'s choice 1 named above (`b`), 0 below (`a`); the
// lit name is the one the bat points to.
QWidget *lever(FxModel *m, const QString &key, const QString &a, const QString &b, QWidget *parent) {
    const FxCtl *ctl = m->ctl(key);
    if (!ctl)
        return nullptr;
    const QString name = ctl->name;
    const QFont f = px(parent->font(), 9, 0.9);
    const QFontMetricsF fm(f);
    const int w = static_cast<int>(std::ceil(std::max({fm.horizontalAdvance(a.toUpper()),
                                                       fm.horizontalAdvance(b.toUpper()), 22.0}))) + 4;
    const double lh = fm.height();
    auto isOn = [m, key] { return std::lround(m->get(key)) == 1; };
    auto *pad = new Pad(
        m, QSize(w, static_cast<int>(std::ceil(2 * lh + 4 + 30))),
        [isOn, a, b, lh](QPainter &p, const QRectF &r, const Colors &c, const std::optional<QPointF> &) {
            const bool on = isOn();
            p.setFont(px(p.font(), 9, 0.9));
            p.setPen(on ? c.accent : alpha(c.text, 115));
            text(p, QPointF(r.center().x(), lh / 2), Qt::AlignCenter, b.toUpper());
            const QRectF bat(r.center().x() - 11, lh + 2, 22, 30);
            p.setBrush(mix(c.raised, c.text, 0.18));
            p.setPen(QPen(Qt::black, 1));
            p.drawRoundedRect(bat.adjusted(0.5, 0.5, -0.5, -0.5), 11, 11);
            p.setPen(Qt::NoPen);
            p.setBrush(mix(c.background, Qt::black, 0.4));
            p.drawEllipse(bat.center(), 6, 6);
            const QPointF tip = on ? QPointF(bat.center().x(), bat.top() + 3) : QPointF(bat.center().x(), bat.bottom() - 3);
            p.setPen(QPen(QColor(0x8d, 0x8f, 0x94), 6, Qt::SolidLine, Qt::RoundCap));
            p.drawLine(bat.center(), tip);
            p.setPen(QPen(QColor(0xe8, 0xe9, 0xec), 2.5, Qt::SolidLine, Qt::RoundCap));
            p.drawLine(bat.center(), tip);
            p.setPen(!on ? c.accent : alpha(c.text, 115));
            text(p, QPointF(r.center().x(), bat.bottom() + 2 + lh / 2), Qt::AlignCenter, a.toUpper());
        },
        parent);
    pad->setObjectName(QStringLiteral("Lever:") + key);
    pad->click = [m, key, isOn](const QPointF &) { m->set(key, isOn() ? 0 : 1); };
    pad->tip = [isOn, name, a, b](const QPointF &) {
        return QObject::tr("%1: %2. Click to switch.").arg(name, isOn() ? b : a);
    };
    return pad;
}

// Where a reading falls on the needle scale (0..1), spread by amplitude.
double vuPos(double db) { return needlePos(db, -20, 3); }

// Audiform's needle meter: a cream face lit from below, the scale from
// -20 to +3 with the red above 0, its name, and a smooth needle, in a
// dark bezel. `reading` is dB against the 0 mark.
QWidget *vu(FxModel *m, std::function<double()> reading, std::function<QString()> caption, int width,
            QWidget *parent) {
    const double h = width * 0.5;
    auto ease = std::make_shared<Easer>();
    auto *cv = new Canvas(
        m, QSize(width + 12, static_cast<int>(h) + 12),
        [ease, reading, caption, width, h](QPainter &p, const QRectF &outer, const Colors &) {
            const double shown = ease->step(reading(), 0.12);
            p.setPen(Qt::NoPen);
            p.setBrush(QColor(0x14, 0x13, 0x12));
            p.drawRoundedRect(outer, 6, 6);
            const QRectF rect = outer.adjusted(6, 6, -6, -6);
            p.save();
            p.setClipRect(rect);
            // The face: warm cream, brighter low in the middle.
            {
                p.save();
                p.translate(rect.center().x(), rect.top() + h * 0.85);
                p.scale(width, h * 1.3);
                QRadialGradient g(QPointF(0, 0), 1);
                g.setColorAt(0, QColor(0xf6, 0xe7, 0xc1));
                g.setColorAt(1, QColor(0xd9, 0xbf, 0x86));
                p.setBrush(g);
                p.drawRect(QRectF(-2, -2, 4, 4));
                p.restore();
            }
            const QColor ink(0x2a, 0x24, 0x20), red(0xb3, 0x26, 0x1e);
            const QPointF pivot(rect.center().x(), rect.top() + h * 1.55);
            const double radius = h * 1.02;
            auto ang = [](double u) { return (-48.0 + u * 96.0 - 90.0) * M_PI / 180; };
            auto at = [&](double u, double r) { return pivot + QPointF(std::cos(ang(u)), std::sin(ang(u))) * r; };
            auto arc = [&](double from, double to) {
                QPainterPath path;
                for (int k = 0; k <= 40; ++k) {
                    const QPointF q = at(from + (to - from) * k / 40.0, radius);
                    k ? path.lineTo(q) : path.moveTo(q);
                }
                return path;
            };
            const double zero = vuPos(0);
            p.setBrush(Qt::NoBrush);
            p.setPen(QPen(ink, 1.4));
            p.drawPath(arc(0, 1));
            p.setPen(QPen(red, 4));
            p.drawPath(arc(zero, 1));
            p.setFont(px(p.font(), 9));
            for (double mk : {-20.0, -10.0, -7.0, -5.0, -3.0, -2.0, -1.0, 0.0, 1.0, 2.0, 3.0}) {
                const double u = vuPos(mk);
                const QColor col = mk > 0 ? red : ink;
                p.setPen(QPen(col, 1.2));
                p.drawLine(at(u, radius), at(u, radius + 6));
                text(p, at(u, radius + 14), Qt::AlignCenter, mk > 0 ? QStringLiteral("+%1").arg(mk) : QString::number(mk));
            }
            p.setFont(px(p.font(), 8));
            p.setPen(QColor(0x5a, 0x4c, 0x3c));
            text(p, QPointF(rect.center().x(), rect.bottom() - 24), Qt::AlignCenter, caption());
            p.setPen(QPen(QColor(0x1a, 0x15, 0x12), 1.6));
            p.drawLine(pivot, at(vuPos(shown), radius + 4));
            p.fillRect(QRectF(rect.left(), rect.bottom() - 14, rect.width(), 14), QColor(0x1c, 0x1a, 0x18));
            p.restore();
        },
        parent);
    cv->setObjectName("Needle");
    cv->moving = [ease, reading] { return !ease->settled(reading()); };
    return cv;
}

// The rack's output in dB while playing.
double outputDb(const FxModel *m) {
    if (!m->playing || !m->hasLevels())
        return -90.0;
    return FxModel::db(m->levelOut());
}

std::optional<double> inputDb(const FxModel *m) {
    if (!m->playing || !m->hasLevels())
        return std::nullopt;
    return FxModel::db(m->levelIn());
}

// Small dials in a centred row, 22 apart.
QWidget *smallRow(FxModel *m, const QStringList &keys, QWidget *parent) {
    const double cell = std::max(kSmall, 66) + 22;
    const double side = std::max(0.0, (kTubeW - cell * keys.size()) / 2);
    QList<QWidget *> ws{nullptr};
    QList<double> weights{side};
    for (const QString &k : keys) {
        ws << Dial::bound(m, k, kSmall, {}, {}, {}, parent);
        weights << cell;
    }
    ws << nullptr;
    weights << side;
    return row(ws, weights, kTubeW, parent);
}

// The Opto Leveler's static reduction for the needle (Peak Reduction
// lowers the threshold to 60 dB down; Compress about 3:1 with a wide
// knee, Limit about 20:1 with a narrow one).
double optoGr(const FxModel *m, double input) {
    const double thr = -m->get("peak") * 0.6;
    if (std::lround(m->get("mode")) == 1)
        return compGr(input, thr, 20, 3);
    return compGr(input, thr, 3, 12);
}

QString oneDecimal(double v) { return QString::number(v, 'f', 1); }

// ---------------------------------------------------------------- Limiter

constexpr int kLimW = 520;
constexpr int kNameW = 112;
constexpr int kBoxW = 74;

// One setting as a long slider over a numbered scale, with its value in
// a box to type into (Audiform's slider row). Log settings spread their
// scale to match; double-click the slider for the default.
class SliderRow : public QWidget {
public:
    SliderRow(FxModel *m, int k, QList<double> marks, int w, QWidget *parent)
        : QWidget(parent), m_model(m), m_k(k), m_ctl(m->ctls()[k]), m_marks(std::move(marks)) {
        setFixedSize(w, 40);
        setMouseTracking(true);
        setObjectName(QStringLiteral("Slider:") + m_ctl.key);
        const QString unit = m_ctl.unit;
        m_box = new ValueBox(m_ctl.min, m_ctl.max, m_ctl.log, [unit](double x) { return fmtUnit(x, unit); }, this);
        m_box->setObjectName(QStringLiteral("Box:") + m_ctl.key);
        m_box->setBoxWidth(kBoxW);
        m_box->move(w - kBoxW, 20 - 5);
        m_box->setValue(m->values()[k]);
        connect(m_box, &ValueBox::edited, m, [m, k](double x, bool final) { m->setAt(k, x, final); });
        connect(m, &FxModel::edited, this, [this](int which, bool) {
            if (which == m_k || which < 0) {
                m_box->setValue(m_model->values()[m_k]);
                update();
            }
        });
    }

protected:
    QRectF track() const { return QRectF(kNameW + 8, height() / 2.0 + 2, width() - kBoxW - 14 - kNameW - 8, 4); }
    QRectF hit() const {
        const QRectF t = track();
        return QRectF(t.left() - 8, 8, t.width() + 16, height() - 8);
    }
    double pos(double v) const { return toPos(v, m_ctl.min, m_ctl.max, m_ctl.log); }
    double value() const { return m_model->values()[m_k]; }

    void paintEvent(QPaintEvent *) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        const Colors c = Colors::of(palette());
        p.setFont(px(font(), 12));
        p.setPen(c.text);
        text(p, QPointF(0, height() / 2.0 + 4), Qt::AlignLeft | Qt::AlignVCenter, m_ctl.name);
        const QRectF t = track();
        auto x = [&](double u) { return t.left() + std::clamp(u, 0.0, 1.0) * t.width(); };
        p.setFont(px(font(), 9));
        for (double mk : m_marks) {
            const double mx = x(pos(mk));
            p.setPen(c.dim);
            text(p, QPointF(mx, t.top() - 4), Qt::AlignHCenter | Qt::AlignBottom,
                 std::abs(mk) >= 1000 ? QString::number(mk / 1000) + 'k' : QString::number(mk));
            p.setPen(QPen(alpha(c.dim, 170), 1));
            p.drawLine(QPointF(mx, t.bottom() + 3), QPointF(mx, t.bottom() + 7));
        }
        const double at = pos(value());
        p.setPen(Qt::NoPen);
        p.setBrush(alpha(c.dim, 60));
        p.drawRoundedRect(t, 2, 2);
        p.setBrush(c.accent);
        p.drawRoundedRect(QRectF(t.left(), t.top(), x(at) - t.left(), t.height()), 2, 2);
        const bool hot = m_drag || (m_hover && hit().contains(*m_hover));
        const double r = hot ? 7.5 : 6.5;
        p.setBrush(c.raised);
        p.setPen(QPen(hot ? c.accent : c.text, 2));
        p.drawEllipse(QPointF(x(at), t.center().y()), r, r);
    }
    void mousePressEvent(QMouseEvent *e) override {
        if (e->button() != Qt::LeftButton || !hit().contains(e->position()))
            return;
        m_drag = true;
        m_lastX = e->position().x();
        moveTo(e, false);
    }
    void mouseMoveEvent(QMouseEvent *e) override {
        m_hover = e->position();
        if (m_drag)
            moveTo(e, true);
        update();
    }
    void mouseReleaseEvent(QMouseEvent *) override {
        if (m_drag) {
            m_drag = false;
            m_model->release(m_k);
        }
    }
    void mouseDoubleClickEvent(QMouseEvent *e) override {
        if (!hit().contains(e->position()))
            return;
        m_drag = false;
        m_model->setAt(m_k, m_ctl.def, true);
    }
    void leaveEvent(QEvent *) override {
        m_hover.reset();
        update();
    }
    bool event(QEvent *e) override {
        if (e->type() == QEvent::ToolTip) {
            auto *h = static_cast<QHelpEvent *>(e);
            if (hit().contains(h->pos()))
                QToolTip::showText(h->globalPos(), QObject::tr("%1. Double-click to reset.").arg(m_ctl.name), this);
            else
                QToolTip::hideText();
            return true;
        }
        return QWidget::event(e);
    }

private:
    void moveTo(QMouseEvent *e, bool dragging) {
        const QRectF t = track();
        double u = (e->position().x() - t.left()) / std::max(1.0, t.width());
        // Fine control with Ctrl or Shift held: a tenth of the movement.
        if (dragging && (e->modifiers() & (Qt::ControlModifier | Qt::ShiftModifier)))
            u = pos(value()) + (e->position().x() - m_lastX) / std::max(1.0, t.width()) * 0.1;
        m_lastX = e->position().x();
        m_model->setAt(m_k, fromPos(std::clamp(u, 0.0, 1.0), m_ctl.min, m_ctl.max, m_ctl.log), false);
    }

    FxModel *m_model;
    int m_k;
    FxCtl m_ctl;
    QList<double> m_marks;
    ValueBox *m_box;
    bool m_drag = false;
    double m_lastX = 0;
    std::optional<QPointF> m_hover;
};

} // namespace

QWidget *amp(FxModel *m, QWidget *parent) {
    for (const char *k : {"gate", "gate_db", "input", "bass", "middle", "treble", "output", "level", "cab"})
        if (!m->has(k))
            return nullptr;
    auto *plate = new Plate(kAmpLook, kAmpW, kGrilleH, true, parent);
    plate->setProperty("ownsData", true);
    QVBoxLayout *v = plate->body();
    auto sum = std::make_shared<AmpSum>(ampSummary(m->data()));
    // The IR stands in for the built-in cabinet and mics.
    auto irUsed = [m, sum] { return m->on("cab") && m->on("use_ir") && sum->ir; };

    // The capture.
    auto *capture = new FileRow(m, 0, QObject::tr("Capture"),
                                QObject::tr("None loaded: the rig plays without an amp in it."), plate);
    v->addWidget(capture);
    QLabel *failed = warning(plate), *problem = warning(plate), *rate = warning(plate), *twoCabs = warning(plate);
    for (QLabel *l : {failed, problem, rate, twoCabs})
        v->addWidget(l);

    // Amp: the gate and boost before the capture, its tone after.
    v->addWidget(ampSection(m, QObject::tr("Amp"), plate));
    auto *gate = new QWidget(plate);
    auto *gv = new QVBoxLayout(gate);
    gv->setContentsMargins(0, 0, 0, 0);
    gv->setSpacing(2);
    gv->addWidget(ledToggle(m, "gate", QObject::tr("Gate"), gate), 0, Qt::AlignHCenter);
    gv->addWidget(Dial::bound(m, "gate_db", 44, QObject::tr("Threshold"), {}, {}, gate), 0, Qt::AlignHCenter);
    v->addWidget(row({gate, Dial::bound(m, "input", 58, {}, {}, {}, plate), Dial::bound(m, "boost", 50, {}, {}, {}, plate),
                      Dial::bound(m, "tight", 50, {}, {}, {}, plate), Dial::bound(m, "bass", 50, {}, {}, {}, plate),
                      Dial::bound(m, "middle", 50, {}, {}, {}, plate), Dial::bound(m, "treble", 50, {}, {}, {}, plate),
                      Dial::bound(m, "output", 58, {}, {}, {}, plate)},
                     {1.15, 1.1, 1, 1, 1, 1, 1, 1.1}, kAmpW, plate));

    // Cab: a built-in cabinet, or the loaded response.
    v->addWidget(ampSection(m, QObject::tr("Cab"), plate));
    auto *cab = new QWidget(plate);
    auto *ch = new QHBoxLayout(cab);
    ch->setContentsMargins(0, 0, 0, 0);
    ch->setSpacing(10);
    ch->addStretch(1);
    ch->addWidget(ledToggle(m, "cab", QObject::tr("Cabinet"), cab));
    std::function<void()> listShow;
    if (QWidget *list = boundList(m, "cab_type", cab)) {
        list->setFixedWidth(170);
        list->setToolTip(QObject::tr("The built-in cabinet the mics are on"));
        listShow = enabledWhen(m, list, [m, irUsed] { return m->on("cab") && !irUsed(); });
        ch->addWidget(list);
    }
    QWidget *useIr = ledToggle(m, "use_ir", QObject::tr("Use IR"), cab);
    if (useIr)
        ch->addWidget(useIr);
    ch->addWidget(ledToggle(m, "level", QObject::tr("Level Match"), cab));
    ch->addStretch(1);
    v->addWidget(cab);
    auto *ir = new FileRow(m, 1, QObject::tr("Cab IR"),
                           QObject::tr("Optional: load your own cabinet impulse response (.wav)."), plate);
    v->addWidget(ir);

    // Mic: two mics on the built-in cabinet, blended.
    v->addWidget(ampSection(m, QObject::tr("Mic"), plate));
    const double side = 3, mid = 1.1;
    const int colW = static_cast<int>(kAmpW * side / (2 * side + mid));
    auto blend = [](double x) {
        if (x < 1)
            return QStringLiteral("A");
        if (x > 99)
            return QStringLiteral("B");
        return QStringLiteral("%1/%2").arg(100 - x, 0, 'f', 0).arg(x, 0, 'f', 0);
    };
    QWidget *mics = row({micColumn(m, colW, "a", plate), Dial::bound(m, "mic_blend", 54, QObject::tr("Blend"), {}, blend, plate),
                         micColumn(m, colW, "b", plate)},
                        {side, mid, side}, kAmpW, plate);
    const std::function<void()> micsShow = enabledWhen(m, mics, [m, irUsed] { return m->on("cab") && !irUsed(); });
    v->addWidget(mics);

    // Room: ambience and the doubler.
    v->addWidget(ampSection(m, QObject::tr("Room"), plate));
    v->addWidget(row({Dial::bound(m, "room", 54, QObject::tr("Room"), {}, {}, plate),
                      Dial::bound(m, "room_size", 54, QObject::tr("Size"), {}, {}, plate),
                      Dial::bound(m, "double", 54, QObject::tr("Double"), {}, {}, plate)},
                     {1, 1, 1}, kAmpW, plate));
    auto *note = static_cast<QLabel *>(plateNote(QString(), kAmpW, plate));
    v->addWidget(note);

    // What depends on the files (and on the switches that use them).
    auto refresh = [=] {
        if (sum->model) {
            QString meta = sum->kind;
            if (sum->rate > 0)
                meta += QStringLiteral(" · %1 kHz").arg(khz(sum->rate));
            if (!sum->gear.isEmpty())
                meta += QStringLiteral(" · ") + sum->gear;
            capture->show(sum->name, meta, sum->detail);
        } else {
            capture->show({}, {}, {});
        }
        if (sum->ir)
            ir->show(sum->irName, QStringLiteral("%1 ms · %2 kHz").arg(sum->irMs).arg(khz(sum->irRate)), {});
        else
            ir->show({}, {}, {});
        auto say = [](QLabel *l, const QString &t) {
            l->setText(t);
            l->setVisible(!t.isEmpty());
        };
        say(failed, m->loadError());
        say(problem, sum->problem);
        say(rate, sum->model && sum->rate > 0 && std::abs(sum->rate - m->rate) > 1
                      ? QObject::tr("This capture was made at %1 kHz and plays here at %2 kHz, so its tone shifts a "
                                    "little. A session at %1 kHz plays it exactly.")
                            .arg(khz(sum->rate), khz(m->rate))
                      : QString());
        say(twoCabs, sum->model && sum->modelHasCab && m->on("cab")
                         ? QObject::tr("This capture already has a cabinet in it: turn Cabinet off below, or it plays "
                                       "through two.")
                         : QString());
        if (useIr)
            useIr->setVisible(sum->ir);
        note->setText(irUsed() ? QObject::tr("Your loaded IR stands in for the built-in cabinet and mics (Use IR off to "
                                             "hear them). Boost and Tight push and tighten the amp; Room and Double "
                                             "make it stereo.")
                               : QObject::tr("Boost and Tight push the amp harder and tighten its lows, like a pedal in "
                                             "front. Position runs from the cone's centre (bright) to its edge (dark); "
                                             "Blend mixes the two mics. Room and Double make it stereo."));
    };
    refresh();
    QObject::connect(m, &FxModel::edited, plate, refresh);
    QObject::connect(m, &FxModel::dataChanged, plate, [=] {
        const QString d = m->data();
        if (d != plate->property("lastData").toString()) {
            plate->setProperty("lastData", d);
            *sum = ampSummary(d);
        }
        refresh();
        // The cabinet and mics follow the IR too.
        if (listShow)
            listShow();
        micsShow();
    });
    plate->setProperty("lastData", m->data());
    return plate;
}

QWidget *preamp(FxModel *m, QWidget *parent) {
    for (const char *k : {"input", "drive", "transformer", "output", "low", "high", "mix"})
        if (!m->has(k))
            return nullptr;
    auto *plate = new Plate(kTubeLook, kTubeW, 0, false, parent);
    QVBoxLayout *v = plate->body();
    v->addWidget(tubeTitle(m, QObject::tr("Tube Preamp"), QObject::tr("vintage tube preamplifier"), plate));
    auto *centre = new QWidget(plate);
    auto *cv = new QVBoxLayout(centre);
    cv->setContentsMargins(0, 0, 0, 0);
    cv->setSpacing(kGapS);
    cv->addWidget(vu(m, [m] { return outputDb(m) + 18; }, [] { return QStringLiteral("OUTPUT"); }, 200, centre), 0,
                  Qt::AlignHCenter);
    cv->addWidget(lever(m, "transformer", QObject::tr("Clean"), QObject::tr("Transformer"), centre), 0,
                  Qt::AlignHCenter);
    v->addWidget(row({Dial::bound(m, "input", kBig, {}, {-12, 0, 12, 24}, {}, plate),
                      Dial::bound(m, "drive", kBig, {}, kNums, [](double x) { return QStringLiteral("%1 %").arg(x, 0, 'f', 0); },
                                  plate),
                      centre, Dial::bound(m, "output", kBig, {}, {-24, -12, 0, 12}, {}, plate)},
                     {1, 1, 1.9, 1}, kTubeW, plate));
    v->addWidget(tubeRule(m, plate));
    v->addWidget(smallRow(m, {"low", "high", "mix"}, plate));
    v->addWidget(plateNote(QObject::tr("Drive adds warmth; past halfway it starts to sound overdriven. The needle shows the "
                                       "output against a 0 mark at -18 dBFS."),
                           kTubeW, plate));
    return plate;
}

QWidget *opto(FxModel *m, QWidget *parent) {
    for (const char *k : {"gain", "peak", "mode", "meter", "emphasis", "tube", "mix"})
        if (!m->has(k))
            return nullptr;
    auto *plate = new Plate(kTubeLook, kTubeW, 0, false, parent);
    QVBoxLayout *v = plate->body();
    v->addWidget(tubeTitle(m, QObject::tr("Opto Leveler"), QObject::tr("optical leveling amplifier"), plate));
    // The reduction eases toward the curve's (10 ms up, 300 ms down).
    auto gr = std::make_shared<Easer>();
    auto outMode = [m] { return std::lround(m->get("meter")) == 1; };
    auto reading = [m, gr, outMode] {
        const std::optional<double> in = inputDb(m);
        const double g = gr->step(in ? optoGr(m, *in) : 0.0, 0.010, 0.300);
        return outMode() ? outputDb(m) + 18 : -g;
    };
    auto *centre = new QWidget(plate);
    auto *cv = new QVBoxLayout(centre);
    cv->setContentsMargins(0, 0, 0, 0);
    cv->setSpacing(kGapS);
    cv->addWidget(vu(m, reading, [outMode] { return outMode() ? QStringLiteral("OUTPUT") : QStringLiteral("GAIN REDUCTION"); },
                     230, centre),
                  0, Qt::AlignHCenter);
    cv->addWidget(row({lever(m, "mode", QObject::tr("Compress"), QObject::tr("Limit"), centre),
                       lever(m, "meter", QObject::tr("Reduction"), QObject::tr("Output"), centre)},
                      {1, 1}, 200, centre),
                  0, Qt::AlignHCenter);
    v->addWidget(row({Dial::bound(m, "gain", kBig, {}, kNums, oneDecimal, plate), centre,
                      Dial::bound(m, "peak", kBig, {}, kNums, oneDecimal, plate)},
                     {1, 1.9, 1}, kTubeW, plate));
    v->addWidget(tubeRule(m, plate));
    v->addWidget(smallRow(m, {"emphasis", "tube", "mix"}, plate));
    v->addWidget(plateNote(QObject::tr("Turn up Peak Reduction until the needle shows a few dB of leveling, then set Gain for "
                                       "the level you want. Emphasis makes it listen harder to \"s\" sounds."),
                           kTubeW, plate));
    return plate;
}

QWidget *limiter(FxModel *m, QWidget *parent) {
    for (const char *k : {"detect", "ceiling", "input_boost", "lookahead", "release", "linked"})
        if (!m->has(k))
            return nullptr;
    auto *face = new QWidget(parent);
    face->setFixedWidth(kLimW);
    auto *v = new QVBoxLayout(face);
    v->setContentsMargins(0, kGapS, 0, kGapS);
    v->setSpacing(0);

    // Peak or True peak.
    auto *detect = new QWidget(face);
    auto *dh = new QHBoxLayout(detect);
    dh->setContentsMargins(0, 0, 0, 0);
    dh->setSpacing(22);
    dh->addStretch(1);
    const QString names[2] = {QObject::tr("Peak"), QObject::tr("True peak")};
    const QString tips[2] = {
        QObject::tr("Holds every sample under the maximum level"),
        QObject::tr("Also holds the level a player draws between samples, so the file never goes over once it is "
                    "played or converted")};
    const int kd = m->k("detect");
    for (int i = 0; i < 2; ++i) {
        auto *r = new QRadioButton(names[i], detect);
        r->setObjectName(QStringLiteral("Detect:%1").arg(i));
        r->setAutoExclusive(false);
        r->setToolTip(tips[i]);
        auto show = [m, r, i] { r->setChecked(std::lround(m->get("detect")) == i); };
        show();
        QObject::connect(r, &QRadioButton::clicked, m, [m, i, show] {
            m->set("detect", i);
            show();
        });
        QObject::connect(m, &FxModel::edited, r, [show, kd](int which, bool) {
            if (which == kd || which < 0)
                show();
        });
        dh->addWidget(r);
    }
    dh->addStretch(1);
    v->addWidget(detect);
    v->addSpacing(6);

    const std::pair<const char *, QList<double>> rows[4] = {
        {"ceiling", {-60, -48, -36, -24, -12, -6, 0}},
        {"input_boost", {-24, -12, 0, 12, 24}},
        {"lookahead", {0, 5, 10, 15, 20}},
        {"release", {10, 30, 100, 300, 1000}},
    };
    for (const auto &[key, marks] : rows) {
        v->addWidget(new SliderRow(m, m->k(key), marks, kLimW, face));
        v->addSpacing(4);
    }
    v->addSpacing(4);

    auto *link = new QCheckBox(QObject::tr("Link channels"), face);
    link->setObjectName("Toggle:linked");
    link->setToolTip(QObject::tr("Turn both sides down together, so the stereo picture never shifts"));
    const int kl = m->k("linked");
    auto show = [m, link] {
        const QSignalBlocker b(link);
        link->setChecked(m->on("linked"));
    };
    show();
    QObject::connect(link, &QCheckBox::toggled, m, [m](bool on) { m->set("linked", on ? 1 : 0); });
    QObject::connect(m, &FxModel::edited, link, [show, kl](int which, bool) {
        if (which == kl || which < 0)
            show();
    });
    v->addWidget(link, 0, Qt::AlignHCenter);
    return face;
}

} // namespace Fx::Panels
