// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.
// Workspaces, favorite effects and keyboard shortcuts (after AudiForm 2's
// app/src/workspace.rs, favorites.rs and keymap.rs).
#include "MainWindow.h"

#include <QEvent>
#include <QFontDatabase>
#include <cmath>

#include "Brand.h"
#include "Theme.h"
#include <QElapsedTimer>

#include "Session.h"
#include "widgets/Chrome.h"
#include "chrome/Retro.h" // retro: the plain wordmark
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
#include <QComboBox>
#include <QPainter>
#include <QSignalBlocker>
#include <QTabWidget>
#include <QTimer>
#include "multitrack/MixerPanel.h"
#include "multitrack/PianoRoll.h"

namespace {
QString qs(const rust::String &s) { return QString::fromUtf8(s.data(), static_cast<qsizetype>(s.size())); }

// A ready-made arrangement: tab groups of docks per area (in order: down
// the sides, across the bottom), and which tabs the middle has.
struct Stack {
    Qt::DockWidgetArea area;
    QList<const char *> docks; // the first is the tab in front
};
struct Layout {
    const char *name, *about;
    QList<Stack> stacks;
    bool mixer = true, piano = true;
    bool mixerFront = false;
};

const QList<Layout> &workspaces() {
    using A = Qt::DockWidgetArea;
    static const QList<Layout> all = {
        {QT_TRANSLATE_NOOP("MainWindow", "Music"),
         QT_TRANSLATE_NOOP("MainWindow", "Files, the effects rack and History on the left; analysis and 3D Space on the "
                                         "right; the Mixer and Piano Roll beside the editor; levels below"),
         {{A::LeftDockWidgetArea, {"FilesDock", "MarkersDock"}},
          {A::LeftDockWidgetArea, {"RackDock", "FileInfoDock"}},
          {A::LeftDockWidgetArea, {"HistoryDock"}},
          {A::RightDockWidgetArea, {"PhaseDock", "LoudnessDock", "SpectrumDock", "StatisticsDock"}},
          {A::RightDockWidgetArea, {"SpaceDock", "StemsDock"}},
          {A::BottomDockWidgetArea, {"LevelsDock"}},
          {A::BottomDockWidgetArea, {"RangeDock"}}}},
        {QT_TRANSLATE_NOOP("MainWindow", "Mixing"), QT_TRANSLATE_NOOP("MainWindow", "The Mixer up front; files and markers on the left"),
         {{A::LeftDockWidgetArea, {"FilesDock", "MarkersDock"}},
          {A::LeftDockWidgetArea, {"RackDock"}},
          {A::BottomDockWidgetArea, {"LevelsDock"}}},
         true, true, true},
        {QT_TRANSLATE_NOOP("MainWindow", "Focused Edit"),
         QT_TRANSLATE_NOOP("MainWindow", "As much room as possible for the timeline: files on the left, levels below"),
         {{A::LeftDockWidgetArea, {"FilesDock"}}, {A::BottomDockWidgetArea, {"LevelsDock"}}},
         false, false},
        {QT_TRANSLATE_NOOP("MainWindow", "Mastering"),
         QT_TRANSLATE_NOOP("MainWindow", "Loudness, statistics, spectrum and Phase Wheel on the right; the effects rack on the left"),
         {{A::LeftDockWidgetArea, {"RackDock", "FilesDock"}},
          {A::RightDockWidgetArea, {"LoudnessDock", "StatisticsDock"}},
          {A::RightDockWidgetArea, {"SpectrumDock", "PhaseDock"}},
          {A::BottomDockWidgetArea, {"LevelsDock"}},
          {A::BottomDockWidgetArea, {"RangeDock"}}},
         false, false},
        {QT_TRANSLATE_NOOP("MainWindow", "Spoken Word"),
         QT_TRANSLATE_NOOP("MainWindow", "Files, markers and the effects rack on the left; Diagnostics and the live Loudness meter "
                                         "on the right"),
         {{A::LeftDockWidgetArea, {"FilesDock", "MarkersDock"}},
          {A::LeftDockWidgetArea, {"RackDock"}},
          {A::RightDockWidgetArea, {"DiagnosticsDock"}},
          {A::RightDockWidgetArea, {"LoudnessDock"}},
          {A::BottomDockWidgetArea, {"LevelsDock"}}},
         false, false},
    };
    return all;
}

// The AudiForm 2 wordmark in the corner of the tools bar, as upstream's
// (hud::wordmark): upstream's mark in the theme's accents, its slices
// jolting on a beat in the output (Fx::pulse, by the theme's reactive),
// AUDIFORM spaced out in monospace with light passing across it (by the
// theme's motion), and a raised 2 split into the two accents.
class Logo : public QWidget {
public:
    Logo(Session *session, QWidget *parent) : QWidget(parent) {
        setObjectName("Logo");
        setToolTip(QStringLiteral("AudiForm 2 \u00b7 AudiForm2QT " AF2QT_VERSION));
        m_font = QFontDatabase::systemFont(QFontDatabase::FixedFont);
        m_font.setPixelSize(14);
        m_two = m_font;
        m_two.setPixelSize(18);
        m_tick.setInterval(33);
        connect(&m_tick, &QTimer::timeout, this, [this] { step(); });
        connect(session, &Session::levels, this, [this](float l, float r) {
            m_peak = std::max(l, r);
            m_heard.restart();
            wake();
        });
        connect(Theme::instance(), &Theme::changed, this, [this] { wake(); });
        m_clock.start();
        m_heard.start();
        wake();
    }
    double cell() const { return QFontMetricsF(m_font).horizontalAdvance(QLatin1Char('M')) + 4.0; }
    QSize sizeHint() const override { return {static_cast<int>(std::ceil(cell() * 8 + 58)), 26}; }
    double pulse() const { return m_pulse; }

protected:
    void changeEvent(QEvent *e) override {
        if (e->type() == QEvent::PaletteChange)
            update();
        QWidget::changeEvent(e);
    }
    void paintEvent(QPaintEvent *) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        if (Retro::on()) {
            // Retro: plain black type, as a program of the time would set
            // its name (upstream's hud::wordmark under the win95 chrome).
            p.setFont(font());
            p.setPen(Qt::black);
            p.drawText(rect().adjusted(0, 0, -4, 0), Qt::AlignRight | Qt::AlignVCenter, QStringLiteral("AudiForm 2"));
            return;
        }
        const QPalette &pal = palette();
        const QColor accent = pal.color(QPalette::Highlight), alt = pal.color(QPalette::LinkVisited);
        p.save();
        p.setClipRect(rect());
        Brand::paintMark(p, QRectF(0, -1, 28, 28), accent, alt, m_pulse);
        p.restore();
        // AUDIFORM, one letter to a cell, with light passing across it.
        const Theme::Colors &th = Theme::instance()->colors();
        const QColor text = pal.color(QPalette::WindowText);
        auto lerp = [](const QColor &a, const QColor &b, double t) {
            return QColor(int(a.red() + (b.red() - a.red()) * t), int(a.green() + (b.green() - a.green()) * t),
                          int(a.blue() + (b.blue() - a.blue()) * t));
        };
        const QColor base = lerp(text, Qt::white, 0.2);
        const QFontMetricsF fm(m_font);
        const double cw = cell(), x0 = 34, mid = height() / 2.0;
        const double baseY = mid + (fm.ascent() - fm.descent()) / 2.0;
        const QString name = QStringLiteral("AUDIFORM");
        const double sweep = std::fmod(m_t * 0.35, 1.0) * 1.8 - 0.4;
        for (int i = 0; i < name.size(); ++i) {
            const double f = double(i) / name.size();
            const double shine = th.motion > 0 ? std::max(0.0, 1.0 - std::abs(f - sweep) * 6.0) : 0.0;
            const QPointF at(x0 + i * cw, baseY);
            if (th.glow > 0 && shine > 0) {
                QFont g = m_font;
                g.setPixelSize(15);
                p.setFont(g);
                p.setCompositionMode(QPainter::CompositionMode_Plus);
                const double k = std::clamp(0.4 * th.glow * shine, 0.0, 1.0);
                p.setPen(QColor(int(accent.red() * k), int(accent.green() * k), int(accent.blue() * k)));
                p.drawText(at, QString(name[i]));
                p.setCompositionMode(QPainter::CompositionMode_SourceOver);
            }
            p.setFont(m_font);
            p.setPen(lerp(base, Qt::white, shine));
            p.drawText(at, QString(name[i]));
        }
        // The 2: the second accent behind, the accent in front.
        p.setFont(m_two);
        const QFontMetricsF tm(m_two);
        const QPointF two(x0 + cw * name.size() + 2, mid - 4 + (tm.ascent() - tm.descent()) / 2.0);
        p.setCompositionMode(QPainter::CompositionMode_Plus); // upstream's light()
        auto lit = [](const QColor &c, double k) { return QColor(int(c.red() * k), int(c.green() * k), int(c.blue() * k)); };
        p.setPen(lit(alt, 0.9));
        p.drawText(two + QPointF(1.5, 1.0), QStringLiteral("2"));
        p.setPen(lit(accent, 0.9));
        p.drawText(two - QPointF(1.0, 0.5), QStringLiteral("2"));
    }

private:
    // Keeps the clock running while anything moves.
    void wake() {
        if (!m_tick.isActive()) {
            m_last = m_clock.elapsed();
            m_tick.start();
        }
    }
    // Upstream's Fx::update: the smoothed output level, a beat flash on a
    // transient, and the theme's own clock.
    void step() {
        const qint64 now = m_clock.elapsed();
        const double dt = std::clamp((now - m_last) / 1000.0, 0.0, 0.1);
        m_last = now;
        const Theme::Colors &th = Theme::instance()->colors();
        m_t += dt * std::max(0.0, th.motion);
        // Levels stop coming when playback stops: the level falls away.
        const float peak = m_heard.elapsed() > 250 ? 0.0f : m_peak;
        m_beat.step(dt, peak, th.reactive);
        m_pulse = m_beat.pulse;
        update();
        const bool moving = th.motion > 0 || m_pulse > 0 || m_beat.level > 1e-3 || m_heard.elapsed() < 500;
        if (!moving)
            m_tick.stop();
    }

    QFont m_font, m_two;
    QTimer m_tick;
    QElapsedTimer m_clock, m_heard;
    qint64 m_last = 0;
    float m_peak = 0;
    double m_t = 0, m_pulse = 0;
    Brand::Beat m_beat;
};

// An action's key in the saved shortcuts: its object name, else its menu
// path ("File/Save").
QString actionKey(QAction *a, const QString &path) {
    return a->objectName().isEmpty() ? path : a->objectName();
}
} // namespace

// --- Workspaces ---------------------------------------------------------------------

void MainWindow::buildWorkspaceMenu() {
    // On the right of the tools bar, as upstream's: the workspace, the name.
    auto *spacer = new QWidget(m_toolsBar);
    spacer->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
    m_toolsBar->addWidget(spacer);
    auto *label = new QLabel(tr("Workspace"), m_toolsBar);
    label->setObjectName("Hint");
    {
        QFont f = label->font();
        f.setCapitalization(QFont::AllUppercase);
        f.setLetterSpacing(QFont::AbsoluteSpacing, 1.5);
        f.setPointSizeF(f.pointSizeF() * 0.8);
        label->setFont(f);
    }
    label->setContentsMargins(0, 0, 4, 0);
    m_toolsBar->addWidget(label);
    m_workspaceBox = new QComboBox(m_toolsBar);
    m_workspaceBox->setObjectName("WorkspaceBox");
    m_workspaceBox->setMinimumWidth(150);
    m_workspaceBox->setFont(Chrome::tabFont(m_workspaceBox->font()));
    connect(m_workspaceBox, &QComboBox::activated, this,
            [this](int i) { applyWorkspace(m_workspaceBox->itemData(i).toString()); });
    m_toolsBar->addWidget(m_workspaceBox);
    auto *gap = new QWidget(m_toolsBar);
    gap->setFixedWidth(16);
    m_toolsBar->addWidget(gap);
    m_toolsBar->addWidget(new Logo(m_session, m_toolsBar));
    syncWorkspaceBox();

    QMenu *m = m_viewMenu->addMenu(tr("&Workspace"));
    m->setObjectName("WorkspaceMenu");
    connect(m, &QMenu::aboutToShow, this, [this, m] {
        m->clear();
        const QString current = QSettings().value("workspace/current", QStringLiteral("Music")).toString();
        for (const Layout &l : workspaces()) {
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
    syncWorkspaceBox();
}

bool MainWindow::applyWorkspace(const QString &name, bool reset) {
    Q_UNUSED(reset);
    QSettings s;
    for (const Layout &l : workspaces()) {
        if (name != QLatin1String(l.name))
            continue;
        const QList<QDockWidget *> docks = findChildren<QDockWidget *>();
        for (QDockWidget *d : docks) {
            d->hide();
            d->setFloating(false);
        }
        QList<QDockWidget *> leads;
        QDockWidget *bottomFirst = nullptr, *bottomLast = nullptr;
        QList<QDockWidget *> left, right;
        for (const Stack &st : l.stacks) {
            QDockWidget *lead = nullptr;
            for (const char *obj : st.docks) {
                auto *d = findChild<QDockWidget *>(QLatin1String(obj));
                if (!d)
                    continue;
                if (!lead) {
                    lead = d;
                    addDockWidget(st.area, d);
                } else {
                    tabifyDockWidget(lead, d);
                }
                d->show();
            }
            if (!lead)
                continue;
            leads << lead;
            if (st.area == Qt::LeftDockWidgetArea)
                left << lead;
            else if (st.area == Qt::RightDockWidgetArea)
                right << lead;
            else if (st.area == Qt::BottomDockWidgetArea) {
                if (!bottomFirst)
                    bottomFirst = lead;
                bottomLast = lead;
            }
        }
        for (QDockWidget *d : std::as_const(leads))
            d->raise();
        showCenterTab(m_mixer, l.mixer, l.mixerFront);
        showCenterTab(m_pianoRoll, l.piano);
        if (!l.mixerFront)
            m_center->setCurrentIndex(0);
        // Upstream's proportions: a wide left column, a narrower right one,
        // a short strip of levels.
        const int w = std::max(width(), 1000), h = std::max(height(), 600);
        if (!left.isEmpty())
            resizeDocks({left.first()}, {w * 21 / 100}, Qt::Horizontal);
        if (!right.isEmpty())
            resizeDocks({right.first()}, {w * 18 / 100}, Qt::Horizontal);
        if (bottomFirst)
            resizeDocks({bottomFirst}, {h * 15 / 100}, Qt::Vertical);
        if (bottomFirst && bottomLast != bottomFirst)
            resizeDocks({bottomFirst, bottomLast}, {w * 61 / 100, w * 18 / 100}, Qt::Horizontal);
        if (left.size() == 3)
            resizeDocks(left, {h * 36 / 100, h * 38 / 100, h * 16 / 100}, Qt::Vertical);
        if (right.size() >= 2)
            resizeDocks({right[0], right[1]}, {h * 36 / 100, h * 40 / 100}, Qt::Vertical);
        s.setValue("workspace/current", name);
        syncWorkspaceBox();
        return true;
    }
    const QByteArray state = s.value("workspace/state/" + name).toByteArray();
    if (state.isEmpty() || !restoreState(state))
        return false;
    s.setValue("workspace/current", name);
    syncWorkspaceBox();
    return true;
}

void MainWindow::syncWorkspaceBox() {
    if (!m_workspaceBox)
        return;
    const QSignalBlocker block(m_workspaceBox);
    m_workspaceBox->clear();
    for (const Layout &l : workspaces())
        m_workspaceBox->addItem(tr(l.name), QString::fromLatin1(l.name));
    for (const QString &n : QSettings().value("workspace/names").toStringList())
        m_workspaceBox->addItem(n, n);
    const QString current = QSettings().value("workspace/current", QStringLiteral("Music")).toString();
    m_workspaceBox->setCurrentIndex(std::max(0, m_workspaceBox->findData(current)));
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
