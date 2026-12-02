// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.
// The dial columns follow AudiForm 2's app/src/fx_windows/mod.rs
// (columns, band_body), © The Audiform2 contributors, GPL-3.0-or-later.
#include "fx/FxFaces.h"

#include <QFontMetrics>
#include <QHBoxLayout>
#include <QHash>
#include <QVBoxLayout>

#include <algorithm>
#include <functional>

#include "fx/FxModel.h"
#include "fx/FxPanels.h"
#include "fx/FxWidgets.h"

namespace Fx {

namespace {

using Builder = std::function<QWidget *(FxModel *, QWidget *)>;

const QHash<QString, Builder> &panels() {
    static const QHash<QString, Builder> table = Panels::table();
    return table;
}

// A room-spread control matters only on a speaker bed.
bool spatialOnly(const FxCtl &c) {
    return c.key == QLatin1String("spread") || c.name.toLower().contains(QLatin1String("room spread"));
}

// A long pick shows as a list, a short one as a stepped switch.
bool shortPick(const FxCtl &c) {
    int chars = 0;
    for (const QString &s : c.choices)
        chars += static_cast<int>(s.size());
    return c.choices.size() <= 4 && chars < 32;
}

struct Band {
    QString name;
    int power = -1;
    QList<int> knobs;
    int cell = kCell;
    QList<int> picks, switches;
    int pickW = 0, switchW = 0;

    int perRow() const {
        const int n = static_cast<int>(knobs.size());
        if (n == 4)
            return 2;
        if (cell * 3 > 3 * kCell + 80)
            return std::clamp(n, 1, 2);
        return std::clamp(n, 1, 3);
    }
    int innerW() const { return std::max({perRow() * cell, pickW, switchW, kCell}); }
};

constexpr int kLineW = 720;

// A widget centred across its row.
QHBoxLayout *centred(QWidget *w) {
    auto *h = new QHBoxLayout;
    h->setContentsMargins(0, 0, 0, 0);
    h->addStretch(1);
    h->addWidget(w);
    h->addStretch(1);
    return h;
}

// A band's contents: picks centred, dials in rows of `perRow` (each in a
// cell `cell` wide), switches in rows that fit.
void bandBody(QVBoxLayout *v, FxModel *m, const Band &b, int w, int perRow, QWidget *parent) {
    const QList<FxCtl> &ctls = m->ctls();
    for (int k : b.picks) {
        const FxCtl &c = ctls[k];
        QWidget *pick = shortPick(c) ? static_cast<QWidget *>(Segmented::bound(m, c.key, {}, parent))
                                     : boundList(m, c.key, parent);
        pick->setToolTip(c.name);
        v->addLayout(centred(pick));
    }
    for (int i = 0; i < b.knobs.size(); i += perRow) {
        auto *h = new QHBoxLayout;
        h->setContentsMargins(0, 0, 0, 0);
        h->setSpacing(0);
        h->addStretch(1);
        for (int j = i; j < std::min<int>(i + perRow, static_cast<int>(b.knobs.size())); ++j) {
            auto *cell = new QWidget(parent);
            cell->setFixedWidth(b.cell);
            auto *ch = new QHBoxLayout(cell);
            ch->setContentsMargins(0, 0, 0, 0);
            ch->addWidget(Dial::bound(m, ctls[b.knobs[j]].key, kKnob, {}, {}, {}, cell), 0, Qt::AlignHCenter);
            h->addWidget(cell);
        }
        h->addStretch(1);
        v->addLayout(h);
    }
    if (!b.switches.isEmpty()) {
        const int fit = std::max(1, w / std::max(1, b.switchW));
        if (!b.knobs.isEmpty() || !b.picks.isEmpty())
            v->addSpacing(kGapS / 2);
        for (int i = 0; i < b.switches.size(); i += fit) {
            auto *h = new QHBoxLayout;
            h->setContentsMargins(0, 0, 0, 0);
            h->addStretch(1);
            for (int j = i; j < std::min<int>(i + fit, static_cast<int>(b.switches.size())); ++j)
                h->addWidget(Lamp::bound(m, ctls[b.switches[j]].key, {}, parent));
            h->addStretch(1);
            v->addLayout(h);
        }
    }
}

} // namespace

bool hasOwnFace(const QString &id) { return panels().contains(id); }

QWidget *buildFace(FxModel *model, QWidget *parent) {
    const auto it = panels().constFind(model->id());
    if (it != panels().constEnd())
        if (QWidget *w = (*it)(model, parent))
            return w;
    return columns(model, parent);
}

QWidget *columns(FxModel *m, QWidget *parent) {
    auto *face = new QWidget(parent);
    face->setObjectName("FxColumns");
    QFont small = face->font();
    small.setPixelSize(11);
    const QFontMetrics fm(small);
    QFont tiny = face->font();
    tiny.setPixelSize(11);
    const QFontMetrics fmName(tiny);

    Band loose;
    QList<Band> bands;
    const QList<FxCtl> &ctls = m->ctls();
    for (int k = 0; k < ctls.size(); ++k) {
        const FxCtl &c = ctls[k];
        if (c.hidden || (spatialOnly(c) && !m->spatial))
            continue;
        Band *band = &loose;
        if (!c.group.isEmpty()) {
            if (bands.isEmpty() || bands.last().name != c.group) {
                Band b;
                b.name = c.group;
                bands << b;
            }
            band = &bands.last();
        }
        if (c.toggle) {
            if (!c.group.isEmpty() && c.name == QLatin1String("On") && band->power < 0) {
                band->power = k;
            } else {
                band->switches << k;
                band->switchW = std::max(band->switchW, fm.horizontalAdvance(c.name) + 26 + kGapS);
            }
        } else if (!c.choices.isEmpty()) {
            int w = 130;
            if (shortPick(c)) {
                w = 0;
                for (const QString &n : c.choices)
                    w += fm.horizontalAdvance(n) + 18;
            }
            band->picks << k;
            band->pickW = std::max(band->pickW, w + kGapS);
        } else {
            band->cell = std::max(band->cell, fmName.horizontalAdvance(c.name) + kGapS + 4);
            band->knobs << k;
        }
    }
    // The groups in lines, each as wide as fits.
    QList<QList<int>> lines;
    int lineW = 0;
    for (int i = 0; i < bands.size(); ++i) {
        const int w = bands[i].innerW() + 2 * kPad;
        if (lines.isEmpty() || lineW + kGap + w > kLineW) {
            lines << QList<int>{i};
            lineW = w;
        } else {
            lines.last() << i;
            lineW += kGap + w;
        }
    }
    int widest = 0;
    for (const QList<int> &l : lines) {
        int w = kGap * (static_cast<int>(l.size()) - 1);
        for (int i : l)
            w += bands[i].innerW() + 2 * kPad;
        widest = std::max(widest, w);
    }
    int looseSwitches = 0;
    for (int k : loose.switches)
        looseSwitches += fm.horizontalAdvance(ctls[k].name) + 26 + kGapS;
    const int looseW = std::max({std::min<int>(static_cast<int>(loose.knobs.size()), 6) * loose.cell, loose.pickW,
                                 looseSwitches});
    const int w = std::max({widest, looseW, kMinW});
    face->setMinimumWidth(w);

    auto *v = new QVBoxLayout(face);
    v->setContentsMargins(0, 0, 0, 0);
    v->setSpacing(kGapS / 2);
    const bool anyLoose = !loose.knobs.isEmpty() || !loose.picks.isEmpty();
    loose.switchW = std::max(1, looseSwitches / std::max<int>(1, static_cast<int>(loose.switches.size())));
    bandBody(v, m, loose, w, 6, face);
    for (int n = 0; n < lines.size(); ++n) {
        if (n > 0 || anyLoose)
            v->addSpacing(kGapS);
        auto *row = new QHBoxLayout;
        row->setContentsMargins(0, 0, 0, 0);
        row->setSpacing(kGap);
        for (int i : lines[n]) {
            const Band &b = bands[i];
            auto *g = new Group(b.name, face);
            g->setObjectName(QStringLiteral("Group:") + b.name);
            g->setMinimumWidth(b.innerW() + 2 * kPad);
            auto *inner = new QWidget(g);
            auto *iv = new QVBoxLayout(inner);
            iv->setContentsMargins(0, 0, 0, 0);
            iv->setSpacing(kGapS / 2);
            if (b.power >= 0) {
                Lamp *on = Lamp::bound(m, ctls[b.power].key, QObject::tr("On"), g);
                g->body()->addLayout(centred(on));
                auto sync = [m, inner, k = b.power](int which, bool) {
                    if (which == k || which < 0)
                        inner->setEnabled(m->values()[k] >= 0.5f);
                };
                QObject::connect(m, &FxModel::edited, inner, sync);
                sync(-1, true);
            }
            bandBody(iv, m, b, b.innerW(), b.perRow(), inner);
            g->body()->addWidget(inner);
            g->body()->addStretch(1);
            row->addWidget(g, b.innerW() + 2 * kPad);
        }
        v->addLayout(row);
    }
    if (ctls.isEmpty())
        v->addWidget(note(QObject::tr("This effect has no settings."), face));
    return face;
}

} // namespace Fx
