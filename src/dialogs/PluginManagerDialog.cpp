// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.
#include "dialogs/PluginManagerDialog.h"

#include "rust/cxx.h"
#include "af2_bridge_cxx/lib.h"

#include <QDialogButtonBox>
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

    m_table = new QTableWidget(0, 5, this);
    m_table->setObjectName("PluginTable");
    m_table->setHorizontalHeaderLabels({tr("On"), tr("Name"), tr("Maker"), tr("Category"), tr("Kind")});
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
    tabs->addTab(m_table, tr("Plug-ins"));

    auto *folderPage = new QWidget(this);
    auto *fv = new QVBoxLayout(folderPage);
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
    auto *bar = new QHBoxLayout;
    bar->addWidget(m_status, 1);
    bar->addWidget(m_scan);
    bar->addWidget(m_rescan);
    bar->addWidget(m_stop);
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Close, this);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);

    auto *v = new QVBoxLayout(this);
    if (!af2::plugins_supported()) {
        auto *note = new QLabel(tr("<b>Plug-ins cannot be loaded on this system yet.</b> AudiForm 2's plug-in host "
                                   "(which this app uses) loads VST3 and VST 2 plug-ins on Windows only so far; "
                                   "here a scan lists each bundle under Could Not Be Read."),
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
    }
    m_table->setSortingEnabled(true);
    m_loading = false;
    m_failed->clear();
    for (const rust::String &f : af2::plugin_failed())
        m_failed->addItem(qs(f));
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
