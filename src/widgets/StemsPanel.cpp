// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.
// Adapted from AudiForm 2's app/src/separation.rs (the panel, its wording,
// the input cutoff and Detail settings), © The Audiform2 contributors,
// GPL-3.0-or-later.
#include "widgets/StemsPanel.h"

#include "widgets/Chrome.h" // --- legible: readable
#include "Session.h"
#include "Theme.h" // --- legible
#include "rust/cxx.h"
#include "af2_bridge_cxx/lib.h"

#include <QApplication>
#include <QButtonGroup>
#include <QCheckBox>
#include <QComboBox>
#include <QCoreApplication>
#include <QDoubleSpinBox>
#include <QFrame>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QMessageBox>
#include <QProgressBar>
#include <QPushButton>
#include <QRadioButton>
#include <QScrollArea>
#include <QSettings>
#include <QStandardPaths>
#include <QTabWidget>
#include <QTimer>
#include <QToolButton>
#include <QTreeWidget>
#include <QVBoxLayout>

#include <cmath>

namespace {
QString qs(const rust::String &s) { return QString::fromUtf8(s.data(), static_cast<qsizetype>(s.size())); }
struct Utf8 {
    QByteArray b;
    explicit Utf8(const QString &s) : b(s.toUtf8()) {}
    operator rust::Str() const { return rust::Str(b.constData(), static_cast<size_t>(b.size())); }
};
// Upstream's wording wherever something is downloaded.
QString consent() {
    const rust::Str c = af2::sep_consent();
    return QCoreApplication::translate("StemsPanel", std::string(c.data(), c.size()).c_str());
}
QLabel *dimLabel(const QString &text, QWidget *parent) {
    auto *l = new QLabel(text, parent);
    l->setWordWrap(true);
    l->setForegroundRole(QPalette::PlaceholderText);
    QFont f = l->font();
    f.setPointSizeF(f.pointSizeF() * 0.9);
    l->setFont(f);
    return l;
}
// Time left, roughly ("" when not known).
QString timeLeft(double secs) {
    if (secs < 0 || !std::isfinite(secs))
        return {};
    const int s = static_cast<int>(secs + 0.5);
    if (s < 60)
        return QCoreApplication::translate("StemsPanel", "%n s left", nullptr, std::max(1, s));
    if (s < 3600)
        return QCoreApplication::translate("StemsPanel", "%n min left", nullptr, (s + 30) / 60);
    return QCoreApplication::translate("StemsPanel", "%1 h %2 min left").arg(s / 3600).arg((s % 3600) / 60);
}
// For the tab names (upstream's catalogue categories) to be found by the
// translations' check.
[[maybe_unused]] const char *kTabWords[] = {QT_TRANSLATE_NOOP("StemsPanel", "Vocals"),
                                            QT_TRANSLATE_NOOP("StemsPanel", "Instruments"),
                                            QT_TRANSLATE_NOOP("StemsPanel", "Denoise"),
                                            QT_TRANSLATE_NOOP("StemsPanel", "Enhance")};
} // namespace

StemsPanel::StemsPanel(Session *session, QWidget *parent) : QWidget(parent), m_session(session) {
    // --- legible: the list's headings and states are coloured from the
    // palette when it is filled, so fill it again in a new theme's colours.
    connect(Theme::instance(), &Theme::changed, this, [this] {
        footerInk();
        refresh();
    });
    // --- end legible
    const QByteArray fallback =
        (QStandardPaths::writableLocation(QStandardPaths::AppDataLocation) + "/Separated").toUtf8();
    session->editor().sep_set_fallback_dir(rust::Str(fallback.constData(), static_cast<size_t>(fallback.size())));
    QSettings prefs;

    auto *inner = new QWidget(this);
    auto *iv = new QVBoxLayout(inner);
    iv->setContentsMargins(6, 4, 6, 4);

    // ---- The engine's card.
    auto *engineHead = new QLabel(tr("Separation engine"), inner);
    QFont bold = engineHead->font();
    bold.setBold(true);
    engineHead->setFont(bold);
    engineHead->setForegroundRole(QPalette::PlaceholderText);
    iv->addWidget(engineHead);
    auto *card = new QFrame(inner);
    card->setObjectName("StemsEngine");
    card->setFrameShape(QFrame::StyledPanel);
    auto *cv = new QVBoxLayout(card);
    cv->setContentsMargins(6, 4, 6, 4);
    auto *cardTitle = new QLabel(tr("Engine (runs the models on this computer)"), card);
    cardTitle->setFont(bold);
    cv->addWidget(cardTitle);
    auto *row = new QHBoxLayout;
    m_engineSize = dimLabel(QString(), card);
    m_engineState = new QLabel(card);
    m_engineState->setObjectName("StemsEngineState");
    m_engineShared = dimLabel(tr("shared with Audiform"), card);
    m_engineNote = new QLabel(card);
    m_engineUpdate = new QPushButton(tr("Update"), card);
    m_engineCheck = new QPushButton(card);
    m_engineRemove = new QPushButton(tr("Remove"), card);
    m_engineDownload = new QPushButton(tr("Download"), card);
    for (QWidget *w : {static_cast<QWidget *>(m_engineSize), static_cast<QWidget *>(m_engineState),
                       static_cast<QWidget *>(m_engineShared), static_cast<QWidget *>(m_engineNote)})
        row->addWidget(w);
    for (QPushButton *b : {m_engineUpdate, m_engineCheck, m_engineRemove, m_engineDownload})
        row->addWidget(b);
    row->addStretch();
    cv->addLayout(row);
    iv->addWidget(card);
    connect(m_engineDownload, &QPushButton::clicked, this, [this] {
        if (ask(tr("Download?"),
                tr("AudiForm 2 downloads %1 into its own files, where it is kept for next time.\n\n%2")
                    .arg(tr("the separation engine (about 10 MB)"), consent()),
                tr("Download"), tr("Cancel"))) {
            m_session->editor().sep_install_engine();
            poll();
        }
    });
    connect(m_engineUpdate, &QPushButton::clicked, m_engineDownload, &QPushButton::click);
    connect(m_engineCheck, &QPushButton::clicked, this, [this] {
        m_session->editor().sep_check_engine();
        poll();
    });
    connect(m_engineRemove, &QPushButton::clicked, this, [this] {
        const af2::SepStatus st = m_session->editor().sep_status();
        QString text = tr("This deletes the downloaded separation engine. Your models stay. It is downloaded again "
                          "when you next separate.");
        if (st.engine_shared)
            text += QLatin1Char(' ') + tr("It is in Audiform's folder, so Audiform loses it too.");
        if (!ask(tr("Remove the separation engine?"), text, tr("Remove"), tr("Cancel")))
            return;
        try {
            m_session->editor().sep_remove_engine();
        } catch (const rust::Error &e) {
            QMessageBox::warning(this, tr("Remove"), QString::fromUtf8(e.what()));
        }
        refresh();
    });

    // ---- The models, by tab.
    m_tabs = new QTabWidget(inner);
    for (const rust::String &t : af2::sep_tabs()) {
        const QString tab = qs(t);
        auto *tree = new QTreeWidget(inner);
        tree->setObjectName(QStringLiteral("StemModels") + tab);
        tree->setHeaderLabels({tr("Model"), tr("Score"), tr("Size"), QString()});
        tree->header()->setSectionResizeMode(0, QHeaderView::Stretch);
        tree->setRootIsDecorated(false);
        tree->setMinimumHeight(160);
        connect(tree, &QTreeWidget::itemSelectionChanged, this, [this] {
            if (!selectedModel().isEmpty())
                QSettings().setValue("stems/model", selectedModel());
            updateButtons();
            updateSettings();
        });
        connect(tree, &QTreeWidget::itemDoubleClicked, this, [this](QTreeWidgetItem *it) {
            if (it && !it->data(0, Qt::UserRole).toString().isEmpty())
                separate();
        });
        m_trees << tree;
        m_tabNames << tab;
        m_tabs->addTab(tree, tr(qs(t).toUtf8().constData()));
    }
    m_tabs->setCurrentIndex(std::max(0, static_cast<int>(m_tabNames.indexOf(prefs.value("stems/tab").toString()))));
    connect(m_tabs, &QTabWidget::currentChanged, this, [this](int i) {
        QSettings().setValue("stems/tab", m_tabNames.value(i));
        updateButtons();
        updateSettings();
    });
    iv->addWidget(m_tabs, 1);

    // The picked model's buttons.
    auto *mb = new QHBoxLayout;
    m_download = new QPushButton(tr("Download"), inner);
    m_check = new QPushButton(tr("Check"), inner);
    m_check->setToolTip(tr("Check the file against its published checksum; offers Update when it no longer matches"));
    m_update = new QPushButton(tr("Update"), inner);
    m_remove = new QPushButton(tr("Remove"), inner);
    for (QPushButton *b : {m_download, m_check, m_update, m_remove})
        mb->addWidget(b);
    mb->addStretch();
    iv->addLayout(mb);
    auto download = [this] {
        const QString id = selectedModel();
        const ModelInfo *m = current();
        if (!m || !ask(tr("Download?"),
                       tr("AudiForm 2 downloads %1 into its own files, where it is kept for next time.\n\n%2")
                           .arg(QStringLiteral("%1 (%2)").arg(m->name, m->size), consent()),
                       tr("Download"), tr("Cancel")))
            return;
        m_session->editor().sep_download_model(Utf8(id));
        poll();
    };
    connect(m_download, &QPushButton::clicked, this, download);
    connect(m_update, &QPushButton::clicked, this, download);
    connect(m_check, &QPushButton::clicked, this, [this] {
        if (m_session->editor().sep_check_model(Utf8(selectedModel())))
            poll();
    });
    connect(m_remove, &QPushButton::clicked, this, [this] {
        const ModelInfo *m = current();
        if (!m)
            return;
        QString text =
            tr("This deletes the downloaded model (%1). You can download it again any time.").arg(m->size);
        if (m->shared)
            text += QLatin1Char(' ') + tr("It is in Audiform's folder, so Audiform loses it too.");
        if (!ask(tr("Remove %1?").arg(m->name), text, tr("Remove"), tr("Cancel")))
            return;
        try {
            m_session->editor().sep_remove_model(Utf8(selectedModel()));
        } catch (const rust::Error &e) {
            QMessageBox::warning(this, tr("Remove"), QString::fromUtf8(e.what()));
        }
        refresh();
    });
    m_unavailable = dimLabel(tr("Audio Separation is not available for this computer yet."), inner);
    iv->addWidget(m_unavailable);

    // ---- Settings, under a heading that opens them.
    m_settingsHead = new QToolButton(inner);
    m_settingsHead->setObjectName("StemsSettingsHead");
    m_settingsHead->setText(tr("Settings"));
    m_settingsHead->setCheckable(true);
    m_settingsHead->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    m_settingsHead->setArrowType(Qt::RightArrow);
    m_settingsHead->setAutoRaise(true);
    iv->addWidget(m_settingsHead);
    m_settings = new QWidget(inner);
    m_settings->setObjectName("StemsSettings");
    auto *sv = new QVBoxLayout(m_settings);
    sv->setContentsMargins(14, 0, 0, 0);
    sv->addWidget(dimLabel(tr("Run separation on"), m_settings));
    m_gpu = new QRadioButton(tr("The graphics card (GPU) when one can be used"), m_settings);
    m_gpu->setObjectName("StemsGpu");
    m_cpu = new QRadioButton(tr("The processor (CPU) only"), m_settings);
    auto *where = new QButtonGroup(this);
    where->addButton(m_gpu);
    where->addButton(m_cpu);
    (prefs.value("stems/gpu", true).toBool() ? m_gpu : m_cpu)->setChecked(true);
    connect(m_gpu, &QRadioButton::toggled, this, [this](bool on) {
        QSettings().setValue("stems/gpu", on);
        updateButtons();
    });
    sv->addWidget(m_gpu);
    sv->addWidget(m_cpu);
    auto *ov = new QHBoxLayout;
    m_overlap = new QComboBox(m_settings);
    m_overlap->setObjectName("StemsOverlap");
    m_overlap->addItem(tr("1: fastest"), 1);
    m_overlap->addItem(tr("2: standard"), 2);
    m_overlap->addItem(tr("4: smoother, twice as long"), 4);
    m_overlap->addItem(tr("8: smoothest, four times as long"), 8);
    m_overlap->setCurrentIndex(std::max(0, m_overlap->findData(prefs.value("stems/overlap", 2).toInt())));
    connect(m_overlap, &QComboBox::currentIndexChanged, this,
            [this] { QSettings().setValue("stems/overlap", m_overlap->currentData()); });
    ov->addWidget(m_overlap);
    ov->addWidget(new QLabel(tr("Overlap"), m_settings));
    ov->addStretch();
    sv->addLayout(ov);
    sv->addWidget(dimLabel(tr("Each moment is separated this many times in overlapping pieces and blended, which "
                              "hides the seams between pieces. 2 is what the models were measured with."),
                           m_settings));
    sv->addWidget(dimLabel(tr("A graphics card is usually many times faster. If it cannot be used, AudiForm 2 "
                              "offers the processor instead."),
                           m_settings));
    // The input cutoff, while a super-resolution model is picked.
    m_cutoffBox = new QWidget(m_settings);
    m_cutoffBox->setObjectName("StemsCutoff");
    auto *cb = new QVBoxLayout(m_cutoffBox);
    cb->setContentsMargins(0, 6, 0, 0);
    cb->addWidget(new QLabel(tr("Input cutoff"), m_cutoffBox));
    auto *cr = new QHBoxLayout;
    m_cutoffAuto = new QCheckBox(tr("Auto"), m_cutoffBox);
    m_cutoffAuto->setToolTip(tr("Measure where each file's sound stops"));
    m_cutoffKhz = new QDoubleSpinBox(m_cutoffBox);
    m_cutoffKhz->setDecimals(1);
    m_cutoffKhz->setSingleStep(0.5);
    m_cutoffKhz->setSuffix(QStringLiteral(" kHz"));
    const double cutoff = prefs.value("stems/cutoff", 0.0).toDouble();
    m_cutoffAuto->setChecked(cutoff <= 0);
    cr->addWidget(m_cutoffAuto);
    cr->addWidget(m_cutoffKhz);
    cr->addStretch();
    cb->addLayout(cr);
    m_cutoffMeasured = dimLabel(QString(), m_cutoffBox);
    m_cutoffMeasured->setObjectName("StemsCutoffMeasured");
    cb->addWidget(m_cutoffMeasured);
    cb->addWidget(dimLabel(tr("Where the recording's sound stops: an MP3's low-pass, a phone call's top. The model "
                              "rebuilds what is above it. Set it by hand when Auto guesses wrong, such as on a "
                              "dull-sounding file."),
                           m_cutoffBox));
    auto saveCutoff = [this] {
        QSettings().setValue("stems/cutoff", m_cutoffAuto->isChecked() ? 0.0 : m_cutoffKhz->value() * 1000.0);
        updateSettings();
    };
    connect(m_cutoffAuto, &QCheckBox::toggled, this, saveCutoff);
    connect(m_cutoffKhz, &QDoubleSpinBox::editingFinished, this, saveCutoff);
    sv->addWidget(m_cutoffBox);
    // How many diffusion steps, while a model offering a choice is picked.
    m_stepsBox = new QWidget(m_settings);
    m_stepsBox->setObjectName("StemsDetail");
    auto *db = new QVBoxLayout(m_stepsBox);
    db->setContentsMargins(0, 6, 0, 0);
    auto *dr = new QHBoxLayout;
    m_steps = new QComboBox(m_stepsBox);
    dr->addWidget(m_steps);
    dr->addWidget(new QLabel(tr("Detail"), m_stepsBox));
    dr->addStretch();
    db->addLayout(dr);
    db->addWidget(dimLabel(tr("How many times the model refines the sound. Fast takes half the time; Fine twice as "
                              "long, a little cleaner."),
                           m_stepsBox));
    connect(m_steps, &QComboBox::activated, this, [this] {
        const int usual = m_steps->property("usual").toInt();
        const int n = m_steps->currentData().toInt();
        QSettings().setValue("stems/steps", n == usual ? 0 : n);
    });
    sv->addWidget(m_stepsBox);
    m_settings->setVisible(false);
    connect(m_settingsHead, &QToolButton::toggled, this, [this](bool open) {
        m_settings->setVisible(open);
        m_settingsHead->setArrowType(open ? Qt::DownArrow : Qt::RightArrow);
    });
    iv->addWidget(m_settings);
    iv->addWidget(dimLabel(consent(), inner));

    auto *scroll = new QScrollArea(this);
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setWidget(inner);

    // ---- The footer: the job, or Separate.
    m_footer = new QFrame(this);
    m_footer->setFrameShape(QFrame::StyledPanel);
    m_footer->setAutoFillBackground(true);
    m_footer->setBackgroundRole(QPalette::AlternateBase);
    auto *fv = new QVBoxLayout(m_footer);
    fv->setContentsMargins(8, 8, 8, 8);
    m_title = new QLabel(m_footer);
    m_title->setWordWrap(true);
    fv->addWidget(m_title);
    auto *prog = new QHBoxLayout;
    m_cancel = new QPushButton(tr("Cancel"), m_footer);
    m_cancel->setObjectName("StemsCancel");
    connect(m_cancel, &QPushButton::clicked, this, [this] { m_session->editor().sep_cancel(); });
    m_progress = new QProgressBar(m_footer);
    m_progress->setRange(0, 1000);
    prog->addWidget(m_cancel);
    prog->addWidget(m_progress, 1);
    fv->addLayout(prog);
    m_status = dimLabel(QString(), m_footer);
    m_status->setObjectName("StemsStatus");
    fv->addWidget(m_status);
    m_source = new QLabel(m_footer);
    m_source->setWordWrap(true);
    fv->addWidget(m_source);
    auto *run = new QHBoxLayout;
    m_separate = new QPushButton(tr("Separate"), m_footer);
    m_separate->setObjectName("StemsSeparate");
    QFont sb = m_separate->font();
    sb.setBold(true);
    m_separate->setFont(sb);
    connect(m_separate, &QPushButton::clicked, this, &StemsPanel::separate);
    m_runNote = dimLabel(QString(), m_footer);
    footerInk(); // --- legible
    m_runNote->setObjectName("StemsRunNote");
    run->addWidget(m_separate, 0, Qt::AlignTop);
    run->addWidget(m_runNote, 1);
    fv->addLayout(run);

    auto *v = new QVBoxLayout(this);
    v->setContentsMargins(0, 0, 0, 0);
    v->setSpacing(0);
    v->addWidget(scroll, 1);
    v->addWidget(m_footer);

    m_timer = new QTimer(this);
    m_timer->setInterval(250);
    connect(m_timer, &QTimer::timeout, this, &StemsPanel::poll);
    m_timer->start();
    // What Separate works on follows the file, the selection and the mode.
    for (auto sig : {&Session::currentChanged, &Session::documentsChanged})
        connect(session, sig, this, [this] {
            updateButtons();
            updateSettings();
        });
    connect(session, &Session::modeChanged, this, &StemsPanel::updateButtons);
    connect(session, &Session::selectionChanged, this, &StemsPanel::updateButtons);
    refresh();
    poll();
}

QTreeWidget *StemsPanel::currentTree() const { return m_trees.value(m_tabs->currentIndex()); }

QString StemsPanel::selectedModel() const {
    const QTreeWidget *t = currentTree();
    const QTreeWidgetItem *it = t ? t->currentItem() : nullptr;
    return it ? it->data(0, Qt::UserRole).toString() : QString();
}

const StemsPanel::ModelInfo *StemsPanel::current() const {
    const auto it = m_models.constFind(selectedModel());
    return it == m_models.constEnd() ? nullptr : &*it;
}

void StemsPanel::refresh() {
    QString keep = selectedModel();
    if (keep.isEmpty())
        keep = QSettings().value("stems/model").toString();
    for (QTreeWidget *t : std::as_const(m_trees)) {
        const QSignalBlocker block(t);
        t->clear();
    }
    m_models.clear();
    QHash<QString, QTreeWidgetItem *> heads;
    QHash<QTreeWidget *, QTreeWidgetItem *> firsts;
    for (const af2::SepModel &m : m_session->editor().sep_models()) {
        QTreeWidget *tree = m_trees.value(std::max(0, static_cast<int>(m_tabNames.indexOf(qs(m.tab)))));
        const QString key = qs(m.tab) + QLatin1Char('|') + qs(m.group);
        const QSignalBlocker block(tree);
        QTreeWidgetItem *head = heads.value(key);
        if (!head) {
            head = new QTreeWidgetItem(tree, {tr(qs(m.group).toUtf8().constData())});
            head->setFirstColumnSpanned(true);
            head->setFlags(Qt::ItemIsEnabled);
            QFont f = head->font(0);
            f.setBold(true);
            head->setFont(0, f);
            head->setForeground(0, palette().brush(QPalette::PlaceholderText));
            heads.insert(key, head);
        }
        QString state;
        if (m.downloaded) {
            state = tr("Downloaded");
            if (m.shared)
                state += QStringLiteral(" · ") + tr("shared with Audiform");
            if (m.stale)
                state += QStringLiteral(" · ") + tr("Update available");
        }
        const QString id = qs(m.id);
        auto *it = new QTreeWidgetItem(tree, {qs(m.name), tr(qs(m.score).toUtf8().constData()), qs(m.size), state});
        it->setData(0, Qt::UserRole, id);
        for (int c = 0; c < 4; ++c)
            it->setToolTip(c, qs(m.hover));
        if (m.downloaded)
            it->setForeground(3, palette().brush(QPalette::Highlight));
        ModelInfo info;
        info.name = qs(m.name);
        info.native = m.native;
        info.downloaded = m.downloaded;
        info.stale = m.stale;
        info.shared = m.shared;
        info.cutoffMin = m.cutoff_min;
        info.cutoffMax = m.cutoff_max;
        for (uint32_t n : m.steps)
            info.steps << n;
        info.size = qs(m.size);
        m_models.insert(id, info);
        if (!firsts.contains(tree))
            firsts.insert(tree, it);
        if (id == keep)
            tree->setCurrentItem(it);
    }
    // Every tab shows a model picked (its best, at first), as upstream's.
    for (QTreeWidget *t : std::as_const(m_trees)) {
        const QSignalBlocker block(t);
        if (!t->currentItem() || t->currentItem()->data(0, Qt::UserRole).toString().isEmpty())
            if (QTreeWidgetItem *first = firsts.value(t))
                t->setCurrentItem(first);
        for (int c = 1; c < 4; ++c)
            t->resizeColumnToContents(c);
    }
    updateButtons();
    updateSettings();
}

void StemsPanel::updateButtons() {
    const af2::SepStatus st = m_session->editor().sep_status();
    const ModelInfo *m = current();
    const bool native = m && m->native;
    const bool busy = st.busy;
    // The engine's card.
    const bool engine = st.engine_installed;
    m_engineSize->setVisible(true);
    m_engineSize->setText(engine ? qs(st.engine_size) : tr("About 10 MB"));
    m_engineState->setVisible(engine);
    m_engineShared->setVisible(engine && st.engine_shared);
    m_engineDownload->setVisible(!engine);
    m_engineDownload->setEnabled(!busy && st.available);
    if (engine) {
        const bool ok = st.engine_ok;
        m_engineState->setText(tr("Downloaded, version %1").arg(qs(st.engine_version)));
        QPalette p = m_engineState->palette();
        p.setColor(QPalette::WindowText, ok ? palette().color(QPalette::Highlight) : QColor(230, 150, 60));
        m_engineState->setPalette(p);
        const bool update = !ok || st.engine_update == 2;
        m_engineNote->setVisible(update);
        m_engineNote->setText(ok ? tr("Update available") : tr("Too old for this version"));
        m_engineUpdate->setVisible(update);
        m_engineUpdate->setEnabled(!busy);
        m_engineCheck->setVisible(!update);
        m_engineCheck->setText(st.engine_update == 1 ? tr("Up to date. Check again") : tr("Check for Update"));
        m_engineCheck->setEnabled(!busy);
        m_engineRemove->setVisible(st.engine_removable);
        m_engineRemove->setEnabled(!busy);
    } else {
        for (QWidget *w : {static_cast<QWidget *>(m_engineNote), static_cast<QWidget *>(m_engineUpdate),
                           static_cast<QWidget *>(m_engineCheck), static_cast<QWidget *>(m_engineRemove)})
            w->setVisible(false);
    }
    m_unavailable->setVisible(!st.available);
    // The picked model.
    const bool have = m && m->downloaded;
    m_download->setVisible(m && !have);
    m_download->setEnabled(!busy && (native || st.available));
    m_check->setVisible(have && !m->stale);
    m_check->setEnabled(!busy);
    m_update->setVisible(have && m->stale);
    m_update->setEnabled(!busy);
    m_remove->setVisible(have);
    m_remove->setEnabled(!busy);
    // The footer.
    const QString source = qs(st.source);
    m_source->setText(source.isEmpty()
                          ? tr("Open a file in the Waveform editor, or select a clip or a file, to separate it.")
                      : native ? tr("Enhances %1.").arg(source)
                               : tr("Separates %1.").arg(source));
    m_separate->setText(native ? tr("Enhance") : tr("Separate"));
    m_separate->setEnabled(m && !source.isEmpty() && (native || st.available) && !busy);
    const bool gpu = m_gpu->isChecked();
    m_runNote->setText(
        native && gpu ? tr("Inside AudiForm 2, on the graphics card when it can be used (else the processor). A song "
                           "takes from under a minute to a few minutes, by your computer.")
        : native      ? tr("Inside AudiForm 2, on the processor. Speed depends on your computer; a song can take a "
                           "few minutes.")
        : gpu ? tr("On the graphics card when it can be used. Runs on this computer; speed and results depend on "
                   "your hardware.")
              : tr("On the processor. Runs on this computer; speed and results depend on your hardware."));
}

void StemsPanel::updateSettings() {
    const ModelInfo *m = current();
    // The input cutoff (super-resolution models).
    const bool cutoff = m && m->cutoffMax > m->cutoffMin;
    m_cutoffBox->setVisible(cutoff);
    if (cutoff) {
        const QSignalBlocker block(m_cutoffKhz);
        m_cutoffKhz->setRange(m->cutoffMin / 1000.0, m->cutoffMax / 1000.0);
        const double hz = QSettings().value("stems/cutoff", 0.0).toDouble();
        m_cutoffKhz->setValue((hz > 0 ? hz : std::min<double>(m->cutoffMax, 16000.0)) / 1000.0);
        const bool autoOn = m_cutoffAuto->isChecked();
        m_cutoffKhz->setVisible(!autoOn);
        m_cutoffMeasured->setVisible(autoOn);
        if (autoOn) {
            const float measured = m_session->editor().sep_measured_cutoff();
            const double top = m_session->isLoaded() ? m_session->rate() / 2000.0 : 0.0;
            m_cutoffMeasured->setVisible(measured >= 0);
            m_cutoffMeasured->setText(
                measured > 0 ? tr("This file's sound stops at %1 kHz.").arg(QString::number(measured / 1000.0, 'f', 1))
                             : tr("This file's sound reaches the top its sample rate allows (%1 kHz).")
                                   .arg(QString::number(top, 'f', 1)));
        }
    }
    // Detail (diffusion steps).
    const bool steps = m && m->steps.size() >= 2;
    m_stepsBox->setVisible(steps);
    if (steps) {
        const QSignalBlocker block(m_steps);
        m_steps->clear();
        const uint32_t usual = m->steps.value(m->steps.size() / 2);
        m_steps->setProperty("usual", usual);
        const uint32_t saved = QSettings().value("stems/steps", 0).toUInt();
        const uint32_t now = m->steps.contains(saved) ? saved : usual;
        for (uint32_t n : m->steps) {
            const QString kind = n < usual ? tr("Fast") : n > usual ? tr("Fine") : tr("Standard");
            m_steps->addItem(tr("%1 (%2 steps)").arg(kind).arg(n), n);
            if (n == now)
                m_steps->setCurrentIndex(m_steps->count() - 1);
        }
    }
}

bool StemsPanel::ask(const QString &title, const QString &text, const QString &yes, const QString &no) {
    QMessageBox box(QMessageBox::Question, title, text, QMessageBox::NoButton, this);
    QPushButton *y = box.addButton(yes, QMessageBox::AcceptRole);
    box.addButton(no.isEmpty() ? tr("Cancel") : no, QMessageBox::RejectRole);
    box.setDefaultButton(y);
    box.exec();
    return box.clickedButton() == y;
}

void StemsPanel::separate() {
    const QString id = selectedModel();
    if (id.isEmpty())
        return;
    af2::Editor &ed = m_session->editor();
    const bool gpu = m_gpu->isChecked();
    const uint32_t overlap = static_cast<uint32_t>(m_overlap->currentData().toInt());
    const float cutoff = static_cast<float>(QSettings().value("stems/cutoff", 0.0).toDouble());
    const uint32_t steps = QSettings().value("stems/steps", 0).toUInt();
    try {
        ed.sep_separate(Utf8(id), gpu, overlap, false, cutoff, steps);
    } catch (const rust::Error &e) {
        const QString why = QString::fromUtf8(e.what());
        if (why != QLatin1String("download")) {
            QMessageBox::warning(this, tr("Separate"), why);
            return;
        }
        // The engine or the model must come first: asked.
        if (!ask(tr("Download first?"), qs(ed.sep_download_question(Utf8(id))), tr("Download"), tr("Cancel")))
            return;
        try {
            ed.sep_separate(Utf8(id), gpu, overlap, true, cutoff, steps);
        } catch (const rust::Error &e2) {
            QMessageBox::warning(this, tr("Separate"), QString::fromUtf8(e2.what()));
            return;
        }
    }
    poll();
}

void StemsPanel::poll() {
    const af2::SepStatus st = m_session->editor().sep_status();
    for (QWidget *w : {static_cast<QWidget *>(m_title), static_cast<QWidget *>(m_cancel),
                       static_cast<QWidget *>(m_progress), static_cast<QWidget *>(m_status)})
        w->setVisible(st.busy);
    for (QWidget *w : {static_cast<QWidget *>(m_source), static_cast<QWidget *>(m_separate),
                       static_cast<QWidget *>(m_runNote)})
        w->setVisible(!st.busy);
    if (st.busy) {
        m_title->setText(qs(st.title));
        m_progress->setRange(0, st.indeterminate ? 0 : 1000);
        m_progress->setValue(static_cast<int>(st.fraction * 1000));
        QString text = qs(st.status);
        // The task's own line (with its speed: downloads), and time left;
        // once cancelled, "Cancelling" until it has stopped.
        const uint64_t id = m_session->editor().sep_job_id();
        for (const af2::JobInfo &j : af2::jobs_list()) {
            if (j.id != id || j.cancelled)
                continue;
            if (!qs(j.status).isEmpty())
                text = qs(j.status);
            const QString left = timeLeft(j.eta);
            if (!left.isEmpty())
                text += QStringLiteral(" · ") + left;
        }
        if (st.queued)
            text += tr(" (then %n more step(s))", nullptr, static_cast<int>(st.queued));
        if (!qs(st.notes).isEmpty())
            text += QLatin1Char('\n') + qs(st.notes);
        m_status->setText(text);
        m_wasBusy = true;
    } else if (m_wasBusy) {
        m_wasBusy = false;
        refresh(); // downloads, checks and removals change the list
    }
    if (st.ask_cpu && !m_asking) {
        // The graphics card could not be used: asked, as upstream does.
        m_asking = true;
        const bool yes =
            ask(tr("Use the processor?"),
                tr("The graphics card could not be used on this computer. Separate on the processor instead? It is "
                   "slower. (Settings in this panel can turn the graphics card off.)"),
                tr("Use the Processor"), tr("Cancel"));
        m_session->editor().sep_use_cpu(yes);
        m_asking = false;
    }
    if (!st.busy)
        updateButtons();
}

// --- legible: the footer's words in colours that read on its ground (on
// Grey Desktop '95 the ground is near black and the text black).
void StemsPanel::footerInk() {
    if (!m_footer)
        return;
    const QPalette app = QApplication::palette();
    const QColor ground = app.color(QPalette::AlternateBase);
    const QColor text = Chrome::readable(app.color(QPalette::WindowText), ground);
    const QColor dim = Chrome::readable(app.color(QPalette::PlaceholderText), ground, 0.35);
    QPalette p = m_footer->palette();
    p.setColor(QPalette::WindowText, text);
    p.setColor(QPalette::PlaceholderText, dim);
    m_footer->setPalette(p);
    // A theme's style sheet may colour labels outright; the footer's own
    // rules come before it.
    for (QLabel *l : m_footer->findChildren<QLabel *>()) {
        const bool faint = l->foregroundRole() == QPalette::PlaceholderText || l->objectName() == QLatin1String("Hint");
        l->setStyleSheet(QStringLiteral("color: %1;").arg((faint ? dim : text).name()));
    }
}
// --- end legible
