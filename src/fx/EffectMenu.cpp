// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.
// Adapted from AudiForm 2's app/src/fx_menu.rs (effect_list, search),
// app/src/plugins.rs (picker_items) and app/src/native_plugins.rs
// (picker_items, the folder buttons), © The Audiform2 contributors,
// GPL-3.0-or-later.
#include "fx/EffectMenu.h"

#include "dialogs/PluginManagerDialog.h"
#include "rust/cxx.h"
#include "af2_bridge_cxx/lib.h"

#include <QAction>
#include <QCoreApplication>
#include <QDesktopServices>
#include <QDir>
#include <QHBoxLayout>
#include <QLineEdit>
#include <QMap>
#include <QMenu>
#include <QPointer>
#include <QTimer>
#include <QUrl>
#include <QWidgetAction>

#include <atomic>

namespace {
QString qs(const rust::String &s) { return QString::fromUtf8(s.data(), static_cast<qsizetype>(s.size())); }
QString tr(const char *s) { return QCoreApplication::translate("EffectMenu", s); }
QString trq(const QString &s) { return tr(s.toUtf8().constData()); }
const char *kNotLive = QT_TRANSLATE_NOOP(
    "EffectMenu", "Works on the selection only; it can't run in a rack. Use it from the Effects menu.");
std::atomic<bool> g_reload{false};

using Pick = std::function<void(const QString &)>;

// The menu's own state: the search box and what it hides while searching.
struct Search {
    QPointer<QLineEdit> edit;
    QList<QAction *> normal;  // the categories and the rest
    QList<QAction *> results; // the hits shown in their place
};
} // namespace

void EffectMenu::askReload() { g_reload = true; }

bool EffectMenu::takeReloadAsk() { return g_reload.exchange(false); }

void EffectMenu::openNativeFolder() {
    const QString f = qs(af2::native_folder());
    QDir().mkpath(f);
    QDesktopServices::openUrl(QUrl::fromLocalFile(f));
}

void EffectMenu::fillPlugins(QMenu *menu, Pick pick) {
    // Group ▸ maker ▸ plug-in, sorted (as upstream's picker_items).
    QMap<QString, QMap<QString, QList<QPair<QString, QString>>>> tree;
    for (const af2::PluginEntry &p : af2::plugin_list()) {
        if (p.instrument || !p.enabled || p.hidden || qs(p.format) == QLatin1String("Native"))
            continue;
        tree[qs(p.group)][qs(p.maker)] << QPair<QString, QString>{qs(p.id), qs(p.name)};
    }
    if (tree.isEmpty())
        menu->addAction(tr("No plug-ins found yet."))->setEnabled(false);
    for (auto g = tree.cbegin(); g != tree.cend(); ++g) {
        QMenu *gm = menu->addMenu(trq(g.key()));
        for (auto m = g->cbegin(); m != g->cend(); ++m) {
            QMenu *mm = gm->addMenu(m.key());
            auto list = m.value();
            std::sort(list.begin(), list.end(),
                      [](const auto &a, const auto &b) { return a.second.toLower() < b.second.toLower(); });
            for (const auto &[id, name] : list)
                mm->addAction(name, menu, [pick, id] { pick(id); });
        }
    }
    menu->addSeparator();
    QWidget *parent = menu->parentWidget();
    menu->addAction(tr("Audio Plug-In Manager..."), menu, [parent] {
        PluginManagerDialog dlg(parent);
        dlg.exec();
    });
}

void EffectMenu::fillNative(QMenu *menu, Pick pick) {
    QMap<QString, QList<QPair<QString, QString>>> tree;
    for (const af2::PluginEntry &p : af2::plugin_list()) {
        if (p.instrument || !p.enabled || qs(p.format) != QLatin1String("Native"))
            continue;
        tree[qs(p.group)] << QPair<QString, QString>{qs(p.id), qs(p.name)};
    }
    if (tree.isEmpty())
        menu->addAction(tr("No native plug-ins yet."))->setEnabled(false);
    for (auto g = tree.cbegin(); g != tree.cend(); ++g) {
        QMenu *gm = menu->addMenu(trq(g.key()));
        auto list = g.value();
        std::sort(list.begin(), list.end(),
                  [](const auto &a, const auto &b) { return a.second.toLower() < b.second.toLower(); });
        for (const auto &[id, name] : list)
            gm->addAction(name, menu, [pick, id] { pick(id); });
    }
    menu->addSeparator();
    QAction *open = menu->addAction(tr("Open Plug-ins Folder"), menu, [] { openNativeFolder(); });
    open->setToolTip(qs(af2::native_folder()));
    QAction *reload = menu->addAction(tr("Reload Native Plug-ins"), menu, [] { askReload(); });
    reload->setToolTip(tr("Load plug-ins added or rebuilt since; running ones keep their settings"));
}

void EffectMenu::fill(QMenu *menu, bool live, Pick pick) {
    menu->setToolTipsVisible(true);
    auto *state = new Search;
    QObject::connect(menu, &QObject::destroyed, [state] { delete state; });

    // The search box.
    auto *box = new QWidget(menu);
    auto *h = new QHBoxLayout(box);
    h->setContentsMargins(6, 3, 6, 3);
    auto *edit = new QLineEdit(box);
    edit->setObjectName(live ? "RackFxSearch" : "FxSearch");
    edit->setPlaceholderText(tr("Search effects and plug-ins"));
    edit->setClearButtonEnabled(true);
    edit->setMinimumWidth(230);
    h->addWidget(edit);
    auto *wa = new QWidgetAction(menu);
    wa->setDefaultWidget(box);
    menu->addAction(wa);
    state->edit = edit;
    // Typing goes to the box when the menu opens.
    QObject::connect(menu, &QMenu::aboutToShow, edit, [edit] {
        edit->clear();
        QTimer::singleShot(0, edit, [edit] { edit->setFocus(); });
    });

    const int before = static_cast<int>(menu->actions().size());
    menu->addSeparator();
    // The categories.
    // --- menus: upstream's categories() also files AI Stems under Special,
    // Spatialize under Stereo Imagery and the Diagnostics scans under their
    // own category (after Delay and Echo); they work on the selection only.
    QList<QPair<QString, QList<QPair<QString, QString>>>> cats;
    for (const af2::FxCategory &c : af2::fx_menu()) {
        QList<QPair<QString, QString>> items;
        for (const af2::FxEntry &e : c.entries)
            items << QPair<QString, QString>{qs(e.id), qs(e.name)};
        const QString name = qs(c.name);
        if (name == QLatin1String("Special"))
            items << QPair<QString, QString>{QStringLiteral("af2:stems"), QStringLiteral("AI Stem Separation...")};
        if (name == QLatin1String("Stereo Imagery"))
            items << QPair<QString, QString>{QStringLiteral("af2:spatialize"), QStringLiteral("Spatialize to Surround...")};
        cats << QPair<QString, QList<QPair<QString, QString>>>{name, items};
        if (name == QLatin1String("Delay and Echo"))
            cats << QPair<QString, QList<QPair<QString, QString>>>{
                QStringLiteral("Diagnostics"),
                {{QStringLiteral("diag:0"), QStringLiteral("Pauses and Dead Air...")},
                 {QStringLiteral("diag:1"), QStringLiteral("Clicks and Mouth Noise...")},
                 {QStringLiteral("diag:2"), QStringLiteral("Clipped Peaks...")},
                 {QStringLiteral("diag:3"), QStringLiteral("Mark Sound...")}}};
    }
    // --- end menus
    for (const auto &[name, catItems] : cats) {
        QMenu *sub = menu->addMenu(trq(name));
        sub->setToolTipsVisible(true);
        QList<QPair<QString, QString>> items = catItems;
        if (live && name == QLatin1String("Special"))
            for (const af2::FxEntry &e : af2::fx_top_level())
                if (af2::fx_is_live(e.id))
                    items << QPair<QString, QString>{qs(e.id), qs(e.name)};
        for (const auto &[id, label] : items) {
            const bool own = id.startsWith(QLatin1String("af2:")) || id.startsWith(QLatin1String("diag:"));
            const bool ok = !live || (!own && af2::fx_is_live(rust::Str(id.toUtf8().constData())));
            // --- menus: the name alone, as upstream's (no "..." added)
            QAction *a = sub->addAction(trq(label), menu,
                                        [pick, id = id] { pick(id); });
            a->setObjectName((live ? QStringLiteral("RackEffect:") : QStringLiteral("Effect:")) + id);
            a->setEnabled(ok);
            if (!ok)
                a->setToolTip(tr(kNotLive));
        }
    }
    menu->addSeparator();
    QMenu *plugs = menu->addMenu(tr("CLAP, VST3 and VST2"));
    plugs->setObjectName(live ? "RackPlugins" : "FxPlugins");
    QObject::connect(plugs, &QMenu::aboutToShow, plugs, [plugs, pick] {
        plugs->clear();
        fillPlugins(plugs, pick);
    });
    QMenu *native = menu->addMenu(tr(nativeMenuName()));
    native->setObjectName(live ? "RackNative" : "FxNative");
    QObject::connect(native, &QMenu::aboutToShow, native, [native, pick] {
        native->clear();
        fillNative(native, pick);
    });
    QWidget *parent = menu->parentWidget();
    QAction *manager = menu->addAction(tr("Audio Plug-In Manager..."), menu, [parent] {
        PluginManagerDialog dlg(parent);
        dlg.exec();
    });
    if (!live)
        manager->setObjectName("PluginManager");
    const QList<QAction *> all = menu->actions();
    state->normal = all.mid(before);

    // Searching: the hits in place of the categories.
    QObject::connect(edit, &QLineEdit::textChanged, menu, [menu, state, live, pick](const QString &q) {
        for (QAction *a : std::as_const(state->results)) {
            menu->removeAction(a);
            delete a;
        }
        state->results.clear();
        const bool searching = !q.trimmed().isEmpty();
        for (QAction *a : std::as_const(state->normal))
            a->setVisible(!searching);
        if (!searching)
            return;
        QAction *at = state->normal.value(0);
        const QByteArray b = q.toUtf8();
        const rust::Vec<af2::FxSearchHit> hits =
            af2::fx_search(rust::Str(b.constData(), static_cast<size_t>(b.size())), live);
        if (hits.empty()) {
            auto *none = new QAction(tr("Nothing matches."), menu);
            none->setEnabled(false);
            menu->insertAction(at, none);
            state->results << none;
        }
        int n = 0;
        for (const af2::FxSearchHit &hit : hits) {
            if (++n > 60)
                break;
            const QString id = qs(hit.id);
            auto *a = new QAction(qs(hit.label), menu);
            a->setObjectName(QStringLiteral("FxHit:") + id);
            a->setEnabled(hit.ok);
            if (!hit.ok)
                a->setToolTip(tr(kNotLive));
            QObject::connect(a, &QAction::triggered, menu, [pick, id] { pick(id); });
            menu->insertAction(at, a);
            state->results << a;
        }
    });
    // Enter picks the first hit.
    QObject::connect(edit, &QLineEdit::returnPressed, menu, [menu, state] {
        for (QAction *a : std::as_const(state->results))
            if (a->isEnabled()) {
                menu->close();
                a->trigger();
                return;
            }
    });
}
