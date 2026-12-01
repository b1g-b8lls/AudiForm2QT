// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.
// Wording after AudiForm 2's app/src/diagnostics.rs,
// © The Audiform2 contributors, GPL-3.0-or-later.
#include "widgets/DiagnosticsPanel.h"

#include "Session.h"
#include "TimeFormat.h"

#include <QComboBox>
#include <QDoubleSpinBox>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QPushButton>
#include <QStackedWidget>
#include <QTreeWidget>
#include <QVBoxLayout>

namespace {
const char *kKinds[] = {QT_TRANSLATE_NOOP("DiagnosticsPanel", "Pauses and Dead Air"),
                        QT_TRANSLATE_NOOP("DiagnosticsPanel", "Clicks and Mouth Noise"),
                        QT_TRANSLATE_NOOP("DiagnosticsPanel", "Clipped Peaks"),
                        QT_TRANSLATE_NOOP("DiagnosticsPanel", "Mark Sound")};
const char *kVerbs[] = {QT_TRANSLATE_NOOP("DiagnosticsPanel", "Fix"), QT_TRANSLATE_NOOP("DiagnosticsPanel", "Repair"),
                        QT_TRANSLATE_NOOP("DiagnosticsPanel", "Repair"), QT_TRANSLATE_NOOP("DiagnosticsPanel", "Mark")};
} // namespace

DiagnosticsPanel::DiagnosticsPanel(Session *session, QWidget *parent) : QWidget(parent), m_session(session) {
    setObjectName("DiagnosticsPanel");
    const af2::DiagSettings d = af2::diag_defaults();
    auto spin = [this](double v, double lo, double hi, const QString &suffix, int dec = 0) {
        auto *s = new QDoubleSpinBox(this);
        s->setRange(lo, hi);
        s->setDecimals(dec);
        s->setValue(v);
        s->setSuffix(suffix);
        return s;
    };
    m_kind = new QComboBox(this);
    m_kind->setObjectName("DiagKind");
    for (const char *k : kKinds)
        m_kind->addItem(tr(k));

    // Pauses (and Mark Sound): levels and lengths; the fix.
    auto *pause = new QWidget(this);
    auto *pf = new QFormLayout(pause);
    m_preset = new QComboBox(pause);
    m_preset->addItem(tr("Custom"));
    for (const rust::String &p : af2::diag_pause_presets())
        m_preset->addItem(QString::fromUtf8(p.data(), static_cast<qsizetype>(p.size())).section('\t', 0, 0),
                          QString::fromUtf8(p.data(), static_cast<qsizetype>(p.size())));
    m_quietDb = spin(d.quiet_db, -96, -3, tr(" dB"), 1);
    m_quietMs = spin(d.quiet_ms, 10, 20000, tr(" ms"));
    m_soundDb = spin(d.sound_db, -96, -3, tr(" dB"), 1);
    m_soundMs = spin(d.sound_ms, 10, 20000, tr(" ms"));
    m_keepMs = spin(d.keep_ms, 0, 5000, tr(" ms"));
    m_downDb = spin(d.turn_down_db, -60, 0, tr(" dB"), 1);
    m_pauseFix = new QComboBox(pause);
    m_pauseFix->addItems({tr("Delete (keep a short gap)"), tr("Turn down"), tr("Mark")});
    auto *suggest = new QPushButton(tr("Suggest Levels"), pause);
    pf->addRow(tr("Preset:"), m_preset);
    pf->addRow(tr("Quiet below:"), m_quietDb);
    pf->addRow(tr("For at least:"), m_quietMs);
    pf->addRow(tr("Sound above:"), m_soundDb);
    pf->addRow(tr("For at least:"), m_soundMs);
    pf->addRow(tr("Fix pauses:"), m_pauseFix);
    pf->addRow(tr("Keep a gap of:"), m_keepMs);
    pf->addRow(tr("Turn down by:"), m_downDb);
    pf->addRow(suggest);
    connect(m_preset, &QComboBox::currentIndexChanged, this, [this](int i) {
        const QStringList f = m_preset->itemData(i).toString().split('\t');
        if (f.size() < 7)
            return;
        m_quietDb->setValue(f[1].toDouble());
        m_quietMs->setValue(f[2].toDouble());
        m_soundDb->setValue(f[3].toDouble());
        m_soundMs->setValue(f[4].toDouble());
        m_keepMs->setValue(f[5].toDouble());
        m_pauseFix->setCurrentIndex(f[6].toInt());
    });
    connect(suggest, &QPushButton::clicked, this, [this] {
        const rust::Vec<float> v = m_session->editor().diag_suggest();
        if (v.size() == 2) {
            m_quietDb->setValue(v[0]);
            m_soundDb->setValue(v[1]);
            m_status->setText(tr("Levels suggested from the audio."));
        } else {
            m_status->setText(tr("No clear quiet and sound levels in this audio."));
        }
    });

    auto *clicks = new QWidget(this);
    auto *cf = new QFormLayout(clicks);
    m_sens = spin(d.sensitivity, 1, 100, QString());
    m_clickMs = spin(d.click_ms, 0.1, 20, tr(" ms"), 1);
    cf->addRow(tr("Sensitivity:"), m_sens);
    cf->addRow(tr("Longest click:"), m_clickMs);
    auto *clip = new QWidget(this);
    auto *kf = new QFormLayout(clip);
    m_clipDb = spin(d.clip_db, -12, 0, tr(" dB"), 1);
    m_clipMs = spin(d.clip_ms, 0.1, 50, tr(" ms"), 1);
    kf->addRow(tr("At or above:"), m_clipDb);
    kf->addRow(tr("Longest run:"), m_clipMs);
    m_pages = new QStackedWidget(this);
    m_pages->addWidget(pause);
    m_pages->addWidget(clicks);
    m_pages->addWidget(clip);

    auto *scanBtn = new QPushButton(tr("Scan"), this);
    scanBtn->setObjectName("DiagScan");
    m_list = new QTreeWidget(this);
    m_list->setObjectName("DiagList");
    m_list->setHeaderLabels({tr("Found"), tr("Start"), tr("Length")});
    m_list->setRootIsDecorated(false);
    m_list->header()->setSectionResizeMode(0, QHeaderView::Stretch);
    connect(m_list, &QTreeWidget::itemDoubleClicked, this, [this](QTreeWidgetItem *it) {
        const double a = it->data(1, Qt::UserRole).toDouble(), l = it->data(2, Qt::UserRole).toDouble();
        m_session->setSelection(a, a + std::max(l, 0.001));
        Q_EMIT m_session->revealRequested(a);
    });
    m_status = new QLabel(this);
    m_status->setWordWrap(true);
    m_fixPicked = new QPushButton(this);
    m_fixAll = new QPushButton(this);
    m_fixAll->setObjectName("DiagFixAll");
    connect(scanBtn, &QPushButton::clicked, this, &DiagnosticsPanel::scan);
    connect(m_fixPicked, &QPushButton::clicked, this, [this] { fix(false); });
    connect(m_fixAll, &QPushButton::clicked, this, [this] { fix(true); });

    auto *v = new QVBoxLayout(this);
    auto *top = new QHBoxLayout;
    top->addWidget(m_kind, 1);
    top->addWidget(scanBtn);
    v->addLayout(top);
    v->addWidget(m_pages);
    v->addWidget(m_list, 1);
    auto *fixes = new QHBoxLayout;
    fixes->addWidget(m_fixPicked);
    fixes->addWidget(m_fixAll);
    v->addLayout(fixes);
    v->addWidget(m_status);
    connect(m_kind, &QComboBox::currentIndexChanged, this, &DiagnosticsPanel::showKind);
    connect(session, &Session::audioChanged, this, &DiagnosticsPanel::markStale);
    connect(session, &Session::currentChanged, this, &DiagnosticsPanel::markStale);
    showKind();
}

void DiagnosticsPanel::showKind() {
    const int k = m_kind->currentIndex();
    m_pages->setCurrentIndex(k == 3 ? 0 : k);
    const QString verb = tr(kVerbs[k]);
    m_fixPicked->setText(tr("%1 Picked").arg(verb));
    m_fixAll->setText(tr("%1 All").arg(verb));
    if (k != m_scannedKind) {
        m_list->clear();
        m_status->clear();
    }
}

void DiagnosticsPanel::markStale() {
    if (m_scannedKind >= 0 && m_session->isLoaded() && m_session->version() != m_scannedVersion)
        m_status->setText(tr("The audio changed since the scan: scan again."));
}

af2::DiagSettings DiagnosticsPanel::settings() const {
    af2::DiagSettings s = af2::diag_defaults();
    s.quiet_db = static_cast<float>(m_quietDb->value());
    s.quiet_ms = static_cast<float>(m_quietMs->value());
    s.sound_db = static_cast<float>(m_soundDb->value());
    s.sound_ms = static_cast<float>(m_soundMs->value());
    s.keep_ms = static_cast<float>(m_keepMs->value());
    s.turn_down_db = static_cast<float>(m_downDb->value());
    s.pause_fix = static_cast<uint8_t>(m_pauseFix->currentIndex());
    s.sensitivity = static_cast<float>(m_sens->value());
    s.click_ms = static_cast<float>(m_clickMs->value());
    s.clip_db = static_cast<float>(m_clipDb->value());
    s.clip_ms = static_cast<float>(m_clipMs->value());
    return s;
}

void DiagnosticsPanel::scan() {
    m_list->clear();
    if (!m_session->isLoaded()) {
        m_status->setText(tr("Open a file in the Waveform editor to scan it."));
        return;
    }
    const int k = m_kind->currentIndex();
    const rust::Vec<double> found = m_session->editor().diag_scan(static_cast<uint8_t>(k), settings());
    const QStringList nouns = {tr("Pause"), tr("Click"), tr("Clip"), tr("Sound")};
    for (size_t i = 0; i + 1 < found.size(); i += 2) {
        auto *it = new QTreeWidgetItem(m_list, {QStringLiteral("%1 %2").arg(nouns[k]).arg(i / 2 + 1, 2, 10, QLatin1Char('0')),
                                                formatTime(found[i]), formatTime(found[i + 1])});
        it->setCheckState(0, Qt::Unchecked);
        it->setData(1, Qt::UserRole, found[i]);
        it->setData(2, Qt::UserRole, found[i + 1]);
    }
    m_scannedKind = k;
    m_scannedVersion = m_session->version();
    m_status->setText(m_list->topLevelItemCount() ? tr("Found %n.", nullptr, m_list->topLevelItemCount())
                                                  : tr("Nothing found with these settings."));
}

void DiagnosticsPanel::fix(bool all) {
    std::vector<double> items;
    QList<QTreeWidgetItem *> done;
    for (int i = 0; i < m_list->topLevelItemCount(); ++i) {
        QTreeWidgetItem *it = m_list->topLevelItem(i);
        if (it->data(0, Qt::UserRole).toBool())
            continue; // fixed already
        if (!all && it->checkState(0) != Qt::Checked)
            continue;
        items.push_back(it->data(1, Qt::UserRole).toDouble());
        items.push_back(it->data(2, Qt::UserRole).toDouble());
        done << it;
    }
    if (items.empty())
        return;
    const rust::Vec<double> removed = m_session->editor().diag_fix(
        static_cast<uint8_t>(m_scannedKind < 0 ? m_kind->currentIndex() : m_scannedKind), settings(),
        rust::Slice<const double>(items.data(), items.size()));
    // The list follows the audio taken out.
    auto shift = [&removed](double t) {
        double out = t;
        for (size_t i = 0; i + 1 < removed.size(); i += 2) {
            const double at = removed[i], len = removed[i + 1];
            if (t >= at + len)
                out -= len;
            else if (t > at)
                out -= t - at;
        }
        return out;
    };
    for (int i = 0; i < m_list->topLevelItemCount(); ++i) {
        QTreeWidgetItem *it = m_list->topLevelItem(i);
        const double a = it->data(1, Qt::UserRole).toDouble(), l = it->data(2, Qt::UserRole).toDouble();
        const double na = shift(a), nl = std::max(0.0, shift(a + l) - na);
        it->setData(1, Qt::UserRole, na);
        it->setData(2, Qt::UserRole, nl);
        it->setText(1, formatTime(na));
        it->setText(2, formatTime(nl));
    }
    for (QTreeWidgetItem *it : std::as_const(done)) {
        it->setData(0, Qt::UserRole, true);
        it->setCheckState(0, Qt::Unchecked);
        it->setText(0, it->text(0) + tr(" (done)"));
        it->setDisabled(true);
    }
    m_session->refreshAll();
    m_scannedVersion = m_session->version();
    m_status->setText(tr("%n done.", nullptr, static_cast<int>(done.size())));
}
