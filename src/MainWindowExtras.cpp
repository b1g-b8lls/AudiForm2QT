// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.
// Workspaces, favorite effects and keyboard shortcuts (after AudiForm 2's
// app/src/workspace.rs, favorites.rs and keymap.rs).
#include "MainWindow.h"

#include "Session.h"
#include "rust/cxx.h"
#include "af2_bridge_cxx/lib.h"

#include <QAction>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDockWidget>
#include <QHeaderView>
#include <QInputDialog>
#include <QKeySequenceEdit>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QMenuBar>
#include <QMessageBox>
#include <QPushButton>
#include <QSettings>
#include <QTableWidget>
#include <QToolBar>
#include <QVBoxLayout>

namespace {
QString qs(const rust::String &s) { return QString::fromUtf8(s.data(), static_cast<qsizetype>(s.size())); }

// A ready-made arrangement: which docks show, where, and which share a tab.
struct Layout {
    const char *name, *about;
    QList<QPair<const char *, Qt::DockWidgetArea>> shown; // the first of each area leads its tabs
};

const Layout kWorkspaces[] = {
    {QT_TRANSLATE_NOOP("MainWindow", "Music"),
     QT_TRANSLATE_NOOP("MainWindow", "Files, the effects rack and History on the left; analysis on the right; the Mixer and "
                                     "Piano Roll below"),
     {{"FilesDock", Qt::LeftDockWidgetArea}, {"RackDock", Qt::LeftDockWidgetArea}, {"HistoryDock", Qt::LeftDockWidgetArea},
      {"PhaseDock", Qt::RightDockWidgetArea}, {"SpectrumDock", Qt::RightDockWidgetArea}, {"StemsDock", Qt::RightDockWidgetArea},
      {"MixerDock", Qt::BottomDockWidgetArea}, {"PianoRollDock", Qt::BottomDockWidgetArea}, {"LevelsDock", Qt::BottomDockWidgetArea}}},
    {QT_TRANSLATE_NOOP("MainWindow", "Mixing"),
     QT_TRANSLATE_NOOP("MainWindow", "The Mixer up front; files and markers on the left"),
     {{"FilesDock", Qt::LeftDockWidgetArea}, {"MarkersDock", Qt::LeftDockWidgetArea}, {"MixerDock", Qt::BottomDockWidgetArea},
      {"RackDock", Qt::RightDockWidgetArea}}},
    {QT_TRANSLATE_NOOP("MainWindow", "Focused Edit"),
     QT_TRANSLATE_NOOP("MainWindow", "As much room as possible for the timeline: files on the left, levels below"),
     {{"FilesDock", Qt::LeftDockWidgetArea}, {"LevelsDock", Qt::BottomDockWidgetArea}}},
    {QT_TRANSLATE_NOOP("MainWindow", "Mastering"),
     QT_TRANSLATE_NOOP("MainWindow", "Loudness, statistics, spectrum and Phase Wheel on the right; the effects rack on the left"),
     {{"RackDock", Qt::LeftDockWidgetArea}, {"FilesDock", Qt::LeftDockWidgetArea}, {"LoudnessDock", Qt::RightDockWidgetArea},
      {"StatisticsDock", Qt::RightDockWidgetArea}, {"SpectrumDock", Qt::RightDockWidgetArea}, {"PhaseDock", Qt::RightDockWidgetArea}}},
    {QT_TRANSLATE_NOOP("MainWindow", "Spoken Word"),
     QT_TRANSLATE_NOOP("MainWindow", "Files, markers and the effects rack on the left; Diagnostics and the live Loudness meter "
                                     "on the right"),
     {{"FilesDock", Qt::LeftDockWidgetArea}, {"MarkersDock", Qt::LeftDockWidgetArea}, {"RackDock", Qt::LeftDockWidgetArea},
      {"DiagnosticsDock", Qt::RightDockWidgetArea}, {"LoudnessDock", Qt::RightDockWidgetArea}}},
};

// An action's key in the saved shortcuts: its object name, else its menu
// path ("File/Save").
QString actionKey(QAction *a, const QString &path) {
    return a->objectName().isEmpty() ? path : a->objectName();
}
} // namespace

// --- Workspaces ---------------------------------------------------------------------

void MainWindow::buildWorkspaceMenu() {
    QMenu *m = m_viewMenu->addMenu(tr("&Workspace"));
    m->setObjectName("WorkspaceMenu");
    connect(m, &QMenu::aboutToShow, this, [this, m] {
        m->clear();
        const QString current = QSettings().value("workspace/current", QStringLiteral("Music")).toString();
        for (const Layout &l : kWorkspaces) {
            QAction *a = m->addAction(tr(l.name), this, [this, name = QString::fromLatin1(l.name)] { applyWorkspace(name); });
            a->setToolTip(tr(l.about));
            a->setCheckable(true);
            a->setChecked(current == QLatin1String(l.name));
        }
        const QStringList own = QSettings().value("workspace/names").toStringList();
        if (!own.isEmpty())
            m->addSection(tr("Your Workspaces"));
        for (const QString &n : own) {
            QAction *a = m->addAction(n, this, [this, n] { applyWorkspace(n); });
            a->setCheckable(true);
            a->setChecked(current == n);
        }
        m->addSeparator();
        m->addAction(tr("Save Workspace As…"), this, [this] {
            bool ok = false;
            const QString n = QInputDialog::getText(this, tr("Save Workspace"), tr("Name:"), QLineEdit::Normal, QString(), &ok).trimmed();
            if (ok && !n.isEmpty())
                saveWorkspace(n);
        });
        QMenu *del = m->addMenu(tr("Delete Workspace"));
        del->setEnabled(!own.isEmpty());
        for (const QString &n : own)
            del->addAction(n, this, [n] {
                QSettings s;
                QStringList names = s.value("workspace/names").toStringList();
                names.removeAll(n);
                s.setValue("workspace/names", names);
                s.remove("workspace/state/" + n);
            });
        m->addAction(tr("Reset Workspace"), this, [this] {
            applyWorkspace(QSettings().value("workspace/current", QStringLiteral("Music")).toString(), true);
        });
    });
}

void MainWindow::saveWorkspace(const QString &name) {
    QSettings s;
    QStringList names = s.value("workspace/names").toStringList();
    if (!names.contains(name))
        names << name;
    s.setValue("workspace/names", names);
    s.setValue("workspace/state/" + name, saveState());
    s.setValue("workspace/current", name);
}

bool MainWindow::applyWorkspace(const QString &name, bool reset) {
    QSettings s;
    for (const Layout &l : kWorkspaces) {
        if (name != QLatin1String(l.name))
            continue;
        Q_UNUSED(reset);
        for (QDockWidget *d : findChildren<QDockWidget *>())
            d->hide();
        QHash<int, QDockWidget *> lead;
        for (const auto &[obj, area] : l.shown) {
            auto *d = findChild<QDockWidget *>(QLatin1String(obj));
            if (!d)
                continue;
            d->setFloating(false);
            addDockWidget(area, d);
            if (QDockWidget *first = lead.value(area); first && area != Qt::LeftDockWidgetArea)
                tabifyDockWidget(first, d);
            else if (!first)
                lead.insert(area, d);
            d->show();
        }
        for (QDockWidget *d : std::as_const(lead))
            d->raise();
        s.setValue("workspace/current", name);
        return true;
    }
    const QByteArray state = s.value("workspace/state/" + name).toByteArray();
    if (state.isEmpty() || !restoreState(state))
        return false;
    s.setValue("workspace/current", name);
    return true;
}

// --- Favorite effects -----------------------------------------------------------------

QStringList MainWindow::favorites() const { return QSettings().value("favorites/effects").toStringList(); }

void MainWindow::setFavorite(const QString &effect, bool on) {
    QStringList f = favorites();
    f.removeAll(effect);
    if (on)
        f << effect;
    QSettings().setValue("favorites/effects", f);
    rebuildFavorites();
}

void MainWindow::buildFavorites(QMenu *effectsMenu) {
    m_favoritesMenu = effectsMenu->addMenu(tr("F&avorites"));
    m_favoritesMenu->setObjectName("FavoritesMenu");
    m_favoritesBar = addToolBar(tr("Favorites"));
    m_favoritesBar->setObjectName("FavoritesBar");
    m_favoritesBar->setToolTip(tr("Favorite effects: add one with ☆ in its window"));
    m_favoritesBar->hide();
    m_viewMenu->addAction(m_favoritesBar->toggleViewAction());
    rebuildFavorites();
}

void MainWindow::rebuildFavorites() {
    if (!m_favoritesMenu)
        return;
    m_favoritesMenu->clear();
    m_favoritesBar->clear();
    const QStringList f = favorites();
    for (const QString &id : f) {
        const QByteArray b = id.toUtf8();
        const QString name = qs(af2::fx_name(rust::Str(b.constData(), static_cast<size_t>(b.size()))));
        auto run = [this, id] { runEffect(id); };
        m_favoritesMenu->addAction(name + QStringLiteral("…"), this, run);
        m_favoritesBar->addAction(name, this, run)->setObjectName("Favorite:" + id);
    }
    if (f.isEmpty())
        m_favoritesMenu->addAction(tr("None yet: ☆ in an effect's window adds it"))->setEnabled(false);
}

// --- Keyboard shortcuts ---------------------------------------------------------------

QList<QPair<QString, QAction *>> MainWindow::commandActions() const {
    // Every command in the menus, by its menu path.
    QList<QPair<QString, QAction *>> out;
    std::function<void(QMenu *, const QString &)> walk = [&](QMenu *menu, const QString &path) {
        for (QAction *a : menu->actions()) {
            if (a->isSeparator())
                continue;
            const QString text = a->text().remove('&').remove(QStringLiteral("…"));
            if (a->menu()) {
                // Lists rebuilt when shown (themes, sources) are not commands.
                if (!a->menu()->actions().isEmpty())
                    walk(a->menu(), path + text + '/');
            } else if (!text.isEmpty()) {
                out << QPair<QString, QAction *>{path + text, a};
            }
        }
    };
    for (QAction *top : menuBar()->actions())
        if (top->menu())
            walk(top->menu(), top->text().remove('&') + '/');
    return out;
}

void MainWindow::applyShortcuts() {
    const QSettings s;
    for (const auto &[path, a] : commandActions()) {
        const QString key = QStringLiteral("shortcuts/") + actionKey(a, path);
        if (!a->property("af2DefaultKeys").isValid())
            a->setProperty("af2DefaultKeys", a->shortcut().toString(QKeySequence::PortableText));
        if (s.contains(key))
            a->setShortcut(QKeySequence(s.value(key).toString(), QKeySequence::PortableText));
    }
}

void MainWindow::openShortcuts() {
    QDialog dlg(this);
    dlg.setWindowTitle(tr("Keyboard Shortcuts"));
    dlg.setObjectName("ShortcutsDialog");
    auto *filter = new QLineEdit(&dlg);
    filter->setPlaceholderText(tr("Search commands…"));
    auto *table = new QTableWidget(0, 2, &dlg);
    table->setObjectName("ShortcutsTable");
    table->setHorizontalHeaderLabels({tr("Command"), tr("Keys")});
    table->horizontalHeader()->setSectionResizeMode(0, QHeaderView::Stretch);
    table->verticalHeader()->hide();
    const auto actions = commandActions();
    QList<QKeySequenceEdit *> edits;
    for (const auto &[path, a] : actions) {
        const int r = table->rowCount();
        table->insertRow(r);
        auto *name = new QTableWidgetItem(QString(path).replace('/', QStringLiteral(" › ")));
        name->setFlags(Qt::ItemIsEnabled);
        table->setItem(r, 0, name);
        auto *edit = new QKeySequenceEdit(a->shortcut(), table);
        edit->setMaximumSequenceLength(1);
        edit->setClearButtonEnabled(true);
        table->setCellWidget(r, 1, edit);
        edits << edit;
    }
    connect(filter, &QLineEdit::textChanged, &dlg, [table](const QString &t) {
        for (int r = 0; r < table->rowCount(); ++r)
            table->setRowHidden(r, !table->item(r, 0)->text().contains(t, Qt::CaseInsensitive));
    });
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dlg);
    QPushButton *reset = buttons->addButton(tr("Reset All"), QDialogButtonBox::ResetRole);
    connect(reset, &QPushButton::clicked, &dlg, [&] {
        for (int i = 0; i < actions.size(); ++i)
            edits[i]->setKeySequence(QKeySequence(actions[i].second->property("af2DefaultKeys").toString(), QKeySequence::PortableText));
    });
    connect(buttons, &QDialogButtonBox::accepted, &dlg, [&] {
        // One command per key.
        QHash<QString, QString> taken;
        for (int i = 0; i < actions.size(); ++i) {
            const QString k = edits[i]->keySequence().toString(QKeySequence::PortableText);
            if (k.isEmpty())
                continue;
            if (taken.contains(k)) {
                QMessageBox::warning(&dlg, tr("Keyboard Shortcuts"),
                                     tr("%1 is given to both \"%2\" and \"%3\".").arg(edits[i]->keySequence().toString(QKeySequence::NativeText),
                                                                                    taken.value(k), actions[i].first));
                return;
            }
            taken.insert(k, actions[i].first);
        }
        dlg.accept();
    });
    connect(buttons, &QDialogButtonBox::rejected, &dlg, &QDialog::reject);
    auto *v = new QVBoxLayout(&dlg);
    v->addWidget(filter);
    v->addWidget(table, 1);
    v->addWidget(buttons);
    dlg.resize(620, 560);
    m_shortcutsDialog = &dlg;
    const bool ok = dlg.exec() == QDialog::Accepted;
    m_shortcutsDialog = nullptr;
    if (!ok)
        return;
    QSettings s;
    for (int i = 0; i < actions.size(); ++i) {
        QAction *a = actions[i].second;
        const QKeySequence keys = edits[i]->keySequence();
        a->setShortcut(keys);
        const QString key = QStringLiteral("shortcuts/") + actionKey(a, actions[i].first);
        if (keys.toString(QKeySequence::PortableText) == a->property("af2DefaultKeys").toString())
            s.remove(key);
        else
            s.setValue(key, keys.toString(QKeySequence::PortableText));
    }
}
