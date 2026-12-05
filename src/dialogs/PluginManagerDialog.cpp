// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.
#include "dialogs/PluginManagerDialog.h"

#include "rust/cxx.h"
#include "af2_bridge_cxx/lib.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QLineEdit>
#include "fx/EffectMenu.h"
#include <QFileDialog>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QListWidget>
#include <QPushButton>
#include <QTabWidget>
#include <QTableWidget>
#include <QTimer>
#include <QVBoxLayout>

namespace {
QString qs(const rust::String &s) { return QString::fromUtf8(s.data(), static_cast<qsizetype>(s.size())); }
} // namespace

PluginManagerDialog::PluginManagerDialog(QWidget *parent) : QDialog(parent) {
    setWindowTitle(tr("Audio Plug-in Manager"));
    resize(760, 480);
    auto *tabs = new QTabWidget(this);

    // Find, format and kind (upstream's list header).
    auto *listPage = new QWidget(this);
    auto *lv = new QVBoxLayout(listPage);
    auto *filters = new QHBoxLayout;
    m_find = new QLineEdit(listPage);
    m_find->setObjectName("PluginFind");
    m_find->setPlaceholderText(tr("\U0001F50D Find a plug-in, maker or category"));
    m_find->setClearButtonEnabled(true);
    m_format = new QComboBox(listPage);
    m_format->setObjectName("PluginFormat");
    m_format->addItem(tr("Any format"), QString());
    for (const char *f : {"VST3", "VST2", QT_TR_NOOP("Native"), "CLAP"})
        m_format->addItem(tr(f), QString::fromLatin1(f));
    m_kind = new QComboBox(listPage);
    m_kind->addItems({tr("All"), tr("Effects"), tr("Instruments")});
    m_twins = new QCheckBox(tr("Show Duplicates in Other Formats"), listPage);
    m_twins->setToolTip(tr("A plug-in installed in more than one format is offered once: as CLAP, else VST3, else "
                           "VST2. Tick to list every format."));
    m_twins->setChecked(af2::plugin_show_twins());
    connect(m_twins, &QCheckBox::toggled, this, [this](bool on) {
        af2::plugin_set_show_twins(on);
        reload();
    });
    connect(m_find, &QLineEdit::textChanged, this, &PluginManagerDialog::applyFilter);
    connect(m_format, &QComboBox::currentIndexChanged, this, &PluginManagerDialog::applyFilter);
    connect(m_kind, &QComboBox::currentIndexChanged, this, &PluginManagerDialog::applyFilter);
    filters->addWidget(m_find, 1);
    filters->addWidget(m_format);
    filters->addWidget(m_kind);
    lv->addLayout(filters);
    lv->addWidget(m_twins);

    m_table = new QTableWidget(0, 6, this);
    m_table->setObjectName("PluginTable");
    m_table->setHorizontalHeaderLabels({tr("On"), tr("Name"), tr("Maker"), tr("Category"), tr("Kind"), tr("Format")});
    m_table->horizontalHeader()->setSectionResizeMode(1, QHeaderView::Stretch);
    m_table->verticalHeader()->hide();
    m_table->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_table->setSortingEnabled(true);
    connect(m_table, &QTableWidget::itemChanged, this, [this](QTableWidgetItem *it) {
        if (m_loading || it->column() != 0)
            return;
        const QByteArray id = it->data(Qt::UserRole).toString().toUtf8();
        af2::plugin_set_enabled(rust::Str(id.constData(), static_cast<size_t>(id.size())), it->checkState() == Qt::Checked);
    });
    lv->addWidget(m_table, 1);
    tabs->addTab(listPage, tr("Plug-ins"));

    auto *folderPage = new QWidget(this);
    auto *fv = new QVBoxLayout(folderPage);
    // Native (Rust) plug-ins: their own folder (upstream's native_folder).
    auto *nativeHead = new QLabel(QStringLiteral("<b>%1</b>").arg(tr("Native (Rust) plug-ins")), folderPage);
    fv->addWidget(nativeHead);
    auto *nativeRow = new QHBoxLayout;
    auto *nativePath = new QLabel(QString::fromUtf8(af2::native_folder().c_str()), folderPage);
    nativePath->setTextInteractionFlags(Qt::TextSelectableByMouse);
    m_nativeCount = new QLabel(folderPage);
    m_nativeCount->setForegroundRole(QPalette::PlaceholderText);
    nativeRow->addWidget(nativePath, 1);
    nativeRow->addWidget(m_nativeCount);
    fv->addLayout(nativeRow);
    auto *nativeButtons = new QHBoxLayout;
    auto *openNative = new QPushButton(tr("Open Plug-ins Folder"), folderPage);
    connect(openNative, &QPushButton::clicked, this, [] { EffectMenu::openNativeFolder(); });
    auto *reloadNative = new QPushButton(tr("Reload Native Plug-ins"), folderPage);
    reloadNative->setToolTip(tr("Load plug-ins added or rebuilt since; running ones keep their settings"));
    connect(reloadNative, &QPushButton::clicked, this, [this] {
        EffectMenu::askReload();
        QTimer::singleShot(600, this, &PluginManagerDialog::reload);
    });
    nativeButtons->addWidget(openNative);
    nativeButtons->addWidget(reloadNative);
    nativeButtons->addStretch();
    fv->addLayout(nativeButtons);
    auto *nativeNote = new QLabel(
        tr("Libraries built with the af2-plugin SDK (.dll on Windows, .so on Linux, .dylib on macOS), in this folder "
           "or a folder inside it. AudiForm 2 loads a copy, so the file can be rebuilt while it runs; a changed file "
           "is reloaded by itself while nothing plays. See docs/native-plugins.md."),
        folderPage);
    nativeNote->setWordWrap(true);
    nativeNote->setForegroundRole(QPalette::PlaceholderText);
    fv->addWidget(nativeNote);
    fv->addSpacing(10);
    fv->addWidget(new QLabel(tr("Scanned besides the system's own folders:"), folderPage));
    m_folders = new QListWidget(folderPage);
    m_folders->setObjectName("PluginFolders");
    fv->addWidget(m_folders, 1);
    auto *fb = new QHBoxLayout;
    auto *add = new QPushButton(tr("Add Folder…"), folderPage);
    auto *remove = new QPushButton(tr("Remove"), folderPage);
    fb->addWidget(add);
    fb->addWidget(remove);
    fb->addStretch();
    fv->addLayout(fb);
    auto *standard = new QLabel(folderPage);
    standard->setWordWrap(true);
    standard->setTextInteractionFlags(Qt::TextSelectableByMouse);
    QStringList all;
    for (const rust::String &f : af2::plugin_folders())
        all << qs(f);
    standard->setText(tr("Every folder scanned: %1").arg(all.join(QStringLiteral(", "))));
    fv->addWidget(standard);
    connect(add, &QPushButton::clicked, this, [this] {
        const QString d = QFileDialog::getExistingDirectory(this, tr("Plug-in Folder"));
        if (!d.isEmpty()) {
            m_folders->addItem(d);
            saveFolders();
        }
    });
    connect(remove, &QPushButton::clicked, this, [this] {
        delete m_folders->currentItem();
        saveFolders();
    });
    tabs->addTab(folderPage, tr("Folders"));

    m_failed = new QListWidget(this);
    tabs->addTab(m_failed, tr("Could Not Be Read"));

    m_status = new QLabel(this);
    m_scan = new QPushButton(tr("Scan for New Plug-ins"), this);
    m_scan->setObjectName("PluginScan");
    m_rescan = new QPushButton(tr("Rescan All"), this);
    m_stop = new QPushButton(tr("Stop"), this);
    connect(m_scan, &QPushButton::clicked, this, [this] { scan(false); });
    connect(m_rescan, &QPushButton::clicked, this, [this] { scan(true); });
    connect(m_stop, &QPushButton::clicked, this, [] { af2::plugin_scan_stop(); });
    auto *reloadNative2 = new QPushButton(tr("Reload Native Plug-ins"), this);
    reloadNative2->setToolTip(tr("Load native (Rust) plug-ins added or rebuilt since; running ones keep their settings"));
    connect(reloadNative2, &QPushButton::clicked, this, [this] {
        EffectMenu::askReload();
        QTimer::singleShot(600, this, &PluginManagerDialog::reload);
    });
    auto *bar = new QHBoxLayout;
    bar->addWidget(m_status, 1);
    bar->addWidget(m_scan);
    bar->addWidget(m_rescan);
    bar->addWidget(m_stop);
    bar->addWidget(reloadNative2);
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Close, this);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);

    auto *v = new QVBoxLayout(this);
    if (!af2::plugins_supported()) {
        auto *note = new QLabel(tr("<b>VST3, VST 2 and CLAP plug-ins cannot be loaded on this system yet.</b> AudiForm "
                                   "2's plug-in host (which this app uses) loads them on Windows only so far; here "
                                   "a scan lists each bundle under Could Not Be Read. Native (Rust) plug-ins load "
                                   "here: see the Folders page."),
                                this);
        note->setObjectName("PluginUnsupported");
        note->setWordWrap(true);
        v->addWidget(note);
    }
    v->addWidget(tabs, 1);
    v->addLayout(bar);
    v->addWidget(buttons);

    m_timer = new QTimer(this);
    m_timer->setInterval(200);
    connect(m_timer, &QTimer::timeout, this, &PluginManagerDialog::poll);
    for (const rust::String &f : af2::plugin_user_folders())
        m_folders->addItem(qs(f));
    reload();
    poll();
}

void PluginManagerDialog::reload() {
    m_loading = true;
    m_table->setSortingEnabled(false);
    m_table->setRowCount(0);
    for (const af2::PluginEntry &p : af2::plugin_list()) {
        const int r = m_table->rowCount();
        m_table->insertRow(r);
        auto *on = new QTableWidgetItem;
        on->setFlags(Qt::ItemIsEnabled | Qt::ItemIsUserCheckable | Qt::ItemIsSelectable);
        on->setCheckState(p.enabled ? Qt::Checked : Qt::Unchecked);
        on->setData(Qt::UserRole, qs(p.id));
        m_table->setItem(r, 0, on);
        auto *name = new QTableWidgetItem(qs(p.name));
        name->setToolTip(qs(p.bundle));
        m_table->setItem(r, 1, name);
        m_table->setItem(r, 2, new QTableWidgetItem(qs(p.maker)));
        m_table->setItem(r, 3, new QTableWidgetItem(qs(p.category)));
        m_table->setItem(r, 4, new QTableWidgetItem(p.instrument ? tr("Instrument") : tr("Effect")));
        const QString format = qs(p.format);
        auto *fmt = new QTableWidgetItem(format == QLatin1String("Native") ? tr("Native") : format);
        fmt->setData(Qt::UserRole, format);
        if (p.hidden)
            fmt->setForeground(palette().brush(QPalette::PlaceholderText)); // offered in another format
        m_table->setItem(r, 5, fmt);
        m_table->item(r, 4)->setData(Qt::UserRole, p.instrument);
    }
    m_table->setSortingEnabled(true);
    m_loading = false;
    m_failed->clear();
    for (const rust::String &f : af2::plugin_failed())
        m_failed->addItem(qs(f));
    // Native plug-ins that did not load (upstream lists them first).
    for (const rust::String &f : af2::native_errors())
        m_failed->addItem(tr("Native plug-ins not loaded") + QStringLiteral(": ") + qs(f));
    m_nativeCount->setText(tr("%1 loaded").arg(af2::native_count()));
    applyFilter();
}

void PluginManagerDialog::applyFilter() {
    const QString needle = m_find->text().trimmed().toLower();
    const QString format = m_format->currentData().toString();
    const int kind = m_kind->currentIndex();
    for (int r = 0; r < m_table->rowCount(); ++r) {
        const QString hay = (m_table->item(r, 1)->text() + ' ' + m_table->item(r, 2)->text() + ' ' +
                             m_table->item(r, 3)->text()).toLower();
        const bool instrument = m_table->item(r, 4)->data(Qt::UserRole).toBool();
        const bool show = (needle.isEmpty() || hay.contains(needle)) &&
                          (format.isEmpty() || m_table->item(r, 5)->data(Qt::UserRole).toString() == format) &&
                          (kind == 0 || (kind == 2) == instrument);
        m_table->setRowHidden(r, !show);
    }
}

void PluginManagerDialog::scan(bool all) {
    if (af2::plugin_scan_start(all))
        m_timer->start();
    poll();
}

void PluginManagerDialog::poll() {
    const af2::ScanState s = af2::plugin_scan_state();
    m_scan->setEnabled(!s.running);
    m_rescan->setEnabled(!s.running);
    m_stop->setEnabled(s.running);
    if (s.running) {
        m_status->setText(tr("Scanning %1 of %2: %3").arg(s.done + 1).arg(s.total).arg(qs(s.current)));
        return;
    }
    if (m_timer->isActive()) {
        m_timer->stop();
        reload();
    }
    m_status->setText(tr("%n plug-in(s) found.", nullptr, m_table->rowCount()));
}

void PluginManagerDialog::saveFolders() {
    rust::Vec<rust::String> v;
    for (int i = 0; i < m_folders->count(); ++i)
        v.push_back(rust::String(m_folders->item(i)->text().toStdString()));
    af2::plugin_set_user_folders(std::move(v));
}
