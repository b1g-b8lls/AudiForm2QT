// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.
#include "widgets/StemsPanel.h"

#include "Session.h"
#include "rust/cxx.h"
#include "af2_bridge_cxx/lib.h"

#include <QCheckBox>
#include <QComboBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QMessageBox>
#include <QProgressBar>
#include <QPushButton>
#include <QSettings>
#include <QStandardPaths>
#include <QTabWidget>
#include <QTimer>
#include <QTreeWidget>
#include <QVBoxLayout>

namespace {
QString qs(const rust::String &s) { return QString::fromUtf8(s.data(), static_cast<qsizetype>(s.size())); }
struct Utf8 {
    QByteArray b;
    explicit Utf8(const QString &s) : b(s.toUtf8()) {}
    operator rust::Str() const { return rust::Str(b.constData(), static_cast<size_t>(b.size())); }
};
// Upstream's wording wherever something is downloaded.
const char *kConsent = QT_TRANSLATE_NOOP("StemsPanel",
    "It only pulls the necessary model for demixing; audio separation is handled locally on user hardware "
    "and speeds / results depend on that hardware.");
const char *kTabs[] = {QT_TRANSLATE_NOOP("StemsPanel", "Vocals"), QT_TRANSLATE_NOOP("StemsPanel", "Instruments"),
                       QT_TRANSLATE_NOOP("StemsPanel", "Denoise")};
} // namespace

StemsPanel::StemsPanel(Session *session, QWidget *parent) : QWidget(parent), m_session(session) {
    const QByteArray fallback =
        (QStandardPaths::writableLocation(QStandardPaths::AppDataLocation) + "/Separated").toUtf8();
    session->editor().sep_set_fallback_dir(rust::Str(fallback.constData(), static_cast<size_t>(fallback.size())));

    m_source = new QLabel(this);
    m_source->setWordWrap(true);
    m_tabs = new QTabWidget(this);
    for (const char *t : kTabs) {
        auto *tree = new QTreeWidget(this);
        tree->setObjectName(QStringLiteral("StemModels%1").arg(QLatin1String(t)));
        tree->setHeaderLabels({tr("Model"), tr("Score"), tr("Size"), tr("")});
        tree->header()->setSectionResizeMode(0, QHeaderView::Stretch);
        tree->setRootIsDecorated(false);
        connect(tree, &QTreeWidget::itemSelectionChanged, this, &StemsPanel::updateButtons);
        connect(tree, &QTreeWidget::itemDoubleClicked, this, [this](QTreeWidgetItem *it) {
            if (it && !it->data(0, Qt::UserRole).toString().isEmpty())
                separate();
        });
        m_trees << tree;
        m_tabs->addTab(tree, tr(t));
    }
    connect(m_tabs, &QTabWidget::currentChanged, this, &StemsPanel::updateButtons);

    m_gpu = new QCheckBox(tr("Use the graphics card"), this);
    m_gpu->setChecked(QSettings().value("stems/gpu", true).toBool());
    m_gpu->setToolTip(tr("Faster where it works; falls back to the processor when it can't be used"));
    connect(m_gpu, &QCheckBox::toggled, this, [](bool on) { QSettings().setValue("stems/gpu", on); });
    m_overlap = new QComboBox(this);
    m_overlap->addItem(tr("Model's own overlap"), 0);
    for (int o : {1, 2, 4, 8})
        m_overlap->addItem(tr("Overlap %1").arg(o), o);
    m_overlap->setToolTip(tr("More overlap: smoother results, slower"));

    m_separate = new QPushButton(tr("Separate"), this);
    m_separate->setObjectName("StemsSeparate");
    m_download = new QPushButton(tr("Download"), this);
    m_remove = new QPushButton(tr("Remove"), this);
    connect(m_separate, &QPushButton::clicked, this, &StemsPanel::separate);
    connect(m_download, &QPushButton::clicked, this, [this] {
        const QString id = selectedModel();
        if (!id.isEmpty() && askToDownload(currentTree()->currentItem()->text(0))) {
            m_session->editor().sep_download_model(Utf8(id));
            poll();
        }
    });
    connect(m_remove, &QPushButton::clicked, this, [this] {
        const QString id = selectedModel();
        if (id.isEmpty())
            return;
        try {
            m_session->editor().sep_remove_model(Utf8(id));
        } catch (const rust::Error &e) {
            QMessageBox::warning(this, tr("Remove Model"), QString::fromUtf8(e.what()));
        }
        refresh();
    });

    m_engine = new QLabel(this);
    m_engine->setObjectName("StemsEngine");
    m_engineButton = new QPushButton(this);
    connect(m_engineButton, &QPushButton::clicked, this, [this] {
        af2::Editor &ed = m_session->editor();
        if (ed.sep_status().engine_installed) {
            if (QMessageBox::question(this, tr("Remove the Separation Engine"),
                                      tr("Remove the separation engine? Models stay downloaded.")) != QMessageBox::Yes)
                return;
            try {
                ed.sep_remove_engine();
            } catch (const rust::Error &e) {
                QMessageBox::warning(this, tr("Remove the Separation Engine"), QString::fromUtf8(e.what()));
            }
            refresh();
        } else if (askToDownload(tr("the separation engine"))) {
            ed.sep_install_engine();
            poll();
        }
    });

    m_progress = new QProgressBar(this);
    m_progress->setRange(0, 1000);
    m_status = new QLabel(this);
    m_status->setWordWrap(true);
    m_cancel = new QPushButton(tr("Cancel"), this);
    connect(m_cancel, &QPushButton::clicked, this, [this] { m_session->editor().sep_cancel(); });

    auto *v = new QVBoxLayout(this);
    v->setContentsMargins(4, 4, 4, 4);
    v->addWidget(m_source);
    v->addWidget(m_tabs, 1);
    auto *opts = new QHBoxLayout;
    opts->addWidget(m_gpu);
    opts->addWidget(m_overlap);
    opts->addStretch();
    v->addLayout(opts);
    auto *buttons = new QHBoxLayout;
    buttons->addWidget(m_separate);
    buttons->addWidget(m_download);
    buttons->addWidget(m_remove);
    buttons->addStretch();
    v->addLayout(buttons);
    auto *eng = new QHBoxLayout;
    eng->addWidget(m_engine, 1);
    eng->addWidget(m_engineButton);
    v->addLayout(eng);
    auto *prog = new QHBoxLayout;
    prog->addWidget(m_progress, 1);
    prog->addWidget(m_cancel);
    v->addLayout(prog);
    v->addWidget(m_status);

    m_timer = new QTimer(this);
    m_timer->setInterval(250);
    connect(m_timer, &QTimer::timeout, this, &StemsPanel::poll);
    m_timer->start();
    // What Separate works on follows the file, the selection and the mode.
    for (auto sig : {&Session::currentChanged, &Session::documentsChanged})
        connect(session, sig, this, &StemsPanel::updateButtons);
    connect(session, &Session::modeChanged, this, &StemsPanel::updateButtons);
    refresh();
}

QTreeWidget *StemsPanel::currentTree() const { return m_trees.value(m_tabs->currentIndex()); }

QString StemsPanel::selectedModel() const {
    const QTreeWidget *t = currentTree();
    const QTreeWidgetItem *it = t ? t->currentItem() : nullptr;
    return it ? it->data(0, Qt::UserRole).toString() : QString();
}

void StemsPanel::refresh() {
    const QString keep = selectedModel();
    for (QTreeWidget *t : std::as_const(m_trees))
        t->clear();
    QHash<QString, QTreeWidgetItem *> heads;
    for (const af2::SepModel &m : m_session->editor().sep_models()) {
        const QString tab = qs(m.tab);
        int k = 0;
        while (k < 3 && QLatin1String(kTabs[k]) != tab)
            ++k;
        QTreeWidget *tree = m_trees.value(std::min(k, 2));
        const QString key = QString::number(k) + qs(m.group);
        QTreeWidgetItem *head = heads.value(key);
        if (!head) {
            head = new QTreeWidgetItem(tree, {qs(m.group)});
            head->setFirstColumnSpanned(true);
            head->setFlags(Qt::ItemIsEnabled);
            QFont f = head->font(0);
            f.setBold(true);
            head->setFont(0, f);
            heads.insert(key, head);
        }
        auto *it = new QTreeWidgetItem(tree, {qs(m.name), qs(m.score), qs(m.size), m.downloaded ? tr("Downloaded") : QString()});
        it->setData(0, Qt::UserRole, qs(m.id));
        it->setToolTip(0, tr("Gives: %1\nBy %2 (%3)\n%4").arg(qs(m.stems), qs(m.author), qs(m.licence), qs(m.page)));
        if (qs(m.id) == keep)
            tree->setCurrentItem(it);
    }
    for (QTreeWidget *t : std::as_const(m_trees))
        for (int c = 1; c < 4; ++c)
            t->resizeColumnToContents(c);
    updateButtons();
}

void StemsPanel::updateButtons() {
    const af2::SepStatus st = m_session->editor().sep_status();
    const QString source = qs(st.source);
    m_source->setText(source.isEmpty() ? tr("Open a file, or select a clip in the Multitrack, to separate it.")
                                       : tr("Separates: %1").arg(source));
    const QString id = selectedModel();
    const QTreeWidgetItem *it = currentTree() ? currentTree()->currentItem() : nullptr;
    const bool downloaded = it && !it->text(3).isEmpty();
    m_separate->setEnabled(!id.isEmpty() && !source.isEmpty() && st.available);
    m_download->setEnabled(!id.isEmpty() && !downloaded && !st.busy);
    m_remove->setEnabled(!id.isEmpty() && downloaded && !st.busy);
    if (!st.available) {
        m_engine->setText(tr("Audio Separation is not available for this computer yet."));
        m_engineButton->hide();
    } else {
        m_engine->setText(st.engine_installed ? tr("Separation engine: installed")
                                              : tr("Separation engine: not downloaded"));
        m_engineButton->setText(st.engine_installed ? tr("Remove Engine") : tr("Download Engine"));
        m_engineButton->setEnabled(!st.busy);
        m_engineButton->show();
    }
}

bool StemsPanel::askToDownload(const QString &what) {
    return QMessageBox::question(this, tr("Download"), tr("Download %1?\n\n%2").arg(what, tr(kConsent))) ==
           QMessageBox::Yes;
}

void StemsPanel::separate() {
    const QString id = selectedModel();
    if (id.isEmpty())
        return;
    af2::Editor &ed = m_session->editor();
    const bool gpu = m_gpu->isChecked();
    const uint32_t overlap = static_cast<uint32_t>(m_overlap->currentData().toInt());
    try {
        ed.sep_separate(Utf8(id), gpu, overlap, false);
    } catch (const rust::Error &e) {
        const QString why = QString::fromUtf8(e.what());
        if (why != QLatin1String("download")) {
            QMessageBox::warning(this, tr("Separate"), why);
            return;
        }
        // The engine or the model must come first: asked.
        QStringList need;
        if (!ed.sep_status().engine_installed)
            need << tr("the separation engine");
        const QTreeWidgetItem *it = currentTree()->currentItem();
        if (it && it->text(3).isEmpty())
            need << it->text(0);
        if (!askToDownload(need.join(tr(" and "))))
            return;
        try {
            ed.sep_separate(Utf8(id), gpu, overlap, true);
        } catch (const rust::Error &e2) {
            QMessageBox::warning(this, tr("Separate"), QString::fromUtf8(e2.what()));
            return;
        }
    }
    poll();
}

void StemsPanel::poll() {
    const af2::SepStatus st = m_session->editor().sep_status();
    m_progress->setVisible(st.busy);
    m_cancel->setVisible(st.busy);
    if (st.busy) {
        m_progress->setRange(0, st.indeterminate ? 0 : 1000);
        m_progress->setValue(static_cast<int>(st.fraction * 1000));
        QString text = qs(st.title);
        if (!qs(st.status).isEmpty())
            text += QStringLiteral(": ") + qs(st.status);
        if (st.queued)
            text += tr(" (then %n more step(s))", nullptr, static_cast<int>(st.queued));
        m_status->setText(text);
        m_wasBusy = true;
    } else if (m_wasBusy) {
        m_wasBusy = false;
        m_status->clear();
        refresh(); // downloads and removals change the list
    }
    if (!st.busy)
        updateButtons();
}
