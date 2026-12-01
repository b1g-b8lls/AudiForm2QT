// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.
// Wording after AudiForm 2's app/src/podcast_tools.rs,
// © The Audiform2 contributors, GPL-3.0-or-later.
#include "dialogs/SpokenWordDialog.h"

#include "Project.h"
#include "Session.h"
#include "rust/cxx.h"
#include "af2_bridge_cxx/lib.h"

#include <QCheckBox>
#include <QDialogButtonBox>
#include <QDoubleSpinBox>
#include <QFormLayout>
#include <QLabel>
#include <QListWidget>
#include <QPushButton>
#include <QVBoxLayout>

#include <cmath>

SpokenWordDialog::SpokenWordDialog(Project *project, Tool tool, QWidget *parent)
    : QDialog(parent), m_project(project), m_tool(tool) {
    af2::Editor &ed = project->session()->editor();
    QList<qint64> voices, music;
    bool second = false;
    for (int64_t id : ed.mt_guess_voices()) {
        if (id < 0)
            second = true;
        else
            (second ? music : voices) << id;
    }
    auto spin = [this](double v, double lo, double hi, const QString &suffix, int dec) {
        auto *s = new QDoubleSpinBox(this);
        s->setRange(lo, hi);
        s->setDecimals(dec);
        s->setValue(v);
        s->setSuffix(suffix);
        return s;
    };
    auto *v = new QVBoxLayout(this);
    auto *form = new QFormLayout;
    const bool sel = project->hasSelection();
    QString go;
    switch (tool) {
    case AutoDuck: {
        setWindowTitle(tr("Auto Duck"));
        const af2::DuckParams d = af2::duck_defaults();
        v->addWidget(new QLabel(tr("Voices (listened to):"), this));
        m_first = trackList(voices);
        v->addWidget(m_first);
        v->addWidget(new QLabel(tr("Ducked under them (music, ambience):"), this));
        m_second = trackList(music);
        v->addWidget(m_second);
        m_a = spin(d.threshold_db, -80, -6, tr(" dB"), 1);
        m_b = spin(d.reduce_db, -60, -1, tr(" dB"), 1);
        m_c = spin(d.fade_down, 0, 5, tr(" s"), 2);
        m_d = spin(d.fade_up, 0, 5, tr(" s"), 2);
        m_e = spin(d.bridge, 0, 10, tr(" s"), 2);
        form->addRow(tr("Talking above:"), m_a);
        form->addRow(tr("Duck by:"), m_b);
        form->addRow(tr("Fade down:"), m_c);
        form->addRow(tr("Fade back up:"), m_d);
        form->addRow(tr("Bridge gaps shorter than:"), m_e);
        go = tr("Duck");
        break;
    }
    case SpeakerBalance:
        setWindowTitle(tr("Speaker Balance"));
        v->addWidget(new QLabel(tr("Voices to even out (their clips as recorded):"), this));
        m_first = trackList(voices);
        v->addWidget(m_first);
        m_flag = new QCheckBox(tr("To a level I pick (otherwise: the quietest voice)"), this);
        m_a = spin(-20, -50, -6, tr(" LUFS"), 1);
        m_a->setEnabled(false);
        connect(m_flag, &QCheckBox::toggled, m_a, &QWidget::setEnabled);
        form->addRow(m_flag);
        form->addRow(tr("Level:"), m_a);
        go = tr("Balance");
        break;
    case StripSilence: {
        setWindowTitle(tr("Strip Silence"));
        const af2::StripParams s = af2::strip_defaults();
        v->addWidget(new QLabel(tr("Tracks:"), this));
        QList<qint64> all = voices + music;
        m_first = trackList(all);
        v->addWidget(m_first);
        m_a = spin(s.quiet_db, -96, -3, tr(" dB"), 1);
        m_b = spin(s.min_quiet, 0.05, 30, tr(" s"), 2);
        m_c = spin(s.sound_db, -96, -3, tr(" dB"), 1);
        m_d = spin(s.min_sound, 0.01, 10, tr(" s"), 2);
        m_e = spin(s.keep, 0, 2, tr(" s"), 2);
        m_flag = new QCheckBox(tr("Take the quiet parts out"), this);
        m_flag->setChecked(s.remove);
        form->addRow(tr("Quiet below:"), m_a);
        form->addRow(tr("For at least:"), m_b);
        form->addRow(tr("Sound above:"), m_c);
        form->addRow(tr("For at least:"), m_d);
        form->addRow(tr("Keep around each cut:"), m_e);
        form->addRow(m_flag);
        go = tr("Strip");
        break;
    }
    }
    v->addLayout(form);
    v->addWidget(new QLabel(sel ? tr("Works on the time selection.") : tr("Works on the whole session."), this));
    m_result = new QLabel(this);
    m_result->setWordWrap(true);
    v->addWidget(m_result);
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Cancel, this);
    QPushButton *run = buttons->addButton(go, QDialogButtonBox::AcceptRole);
    run->setObjectName("SpokenRun");
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    connect(run, &QPushButton::clicked, this, [this] {
        if (this->run() > 0)
            accept();
    });
    v->addWidget(buttons);
}

QListWidget *SpokenWordDialog::trackList(const QList<qint64> &tickedIds, bool) {
    auto *list = new QListWidget(this);
    list->setMaximumHeight(140);
    for (const MtTrack &t : m_project->tracks()) {
        if (t.kind != 0)
            continue; // audio tracks
        auto *it = new QListWidgetItem(t.name, list);
        it->setData(Qt::UserRole, static_cast<qulonglong>(t.id));
        it->setCheckState(tickedIds.contains(static_cast<qint64>(t.id)) ? Qt::Checked : Qt::Unchecked);
    }
    return list;
}

std::vector<uint64_t> SpokenWordDialog::ticked(QListWidget *list) const {
    std::vector<uint64_t> out;
    for (int i = 0; list && i < list->count(); ++i)
        if (list->item(i)->checkState() == Qt::Checked)
            out.push_back(list->item(i)->data(Qt::UserRole).toULongLong());
    return out;
}

int SpokenWordDialog::run() {
    af2::Editor &ed = m_project->session()->editor();
    const std::vector<uint64_t> a = ticked(m_first);
    int n = 0;
    switch (m_tool) {
    case AutoDuck: {
        const std::vector<uint64_t> b = ticked(m_second);
        af2::DuckParams d{static_cast<float>(m_a->value()), static_cast<float>(m_b->value()), m_c->value(), m_d->value(),
                          m_e->value()};
        n = static_cast<int>(ed.mt_auto_duck(rust::Slice<const uint64_t>(a.data(), a.size()),
                                             rust::Slice<const uint64_t>(b.data(), b.size()), d));
        m_result->setText(n ? tr("Ducked under %n stretch(es) of talking.", nullptr, n)
                            : tr("No talking found above the level set: nothing ducked."));
        break;
    }
    case SpeakerBalance:
        n = static_cast<int>(ed.mt_speaker_balance(rust::Slice<const uint64_t>(a.data(), a.size()),
                                                   m_flag->isChecked() ? m_a->value() : std::nan("")));
        m_result->setText(n ? tr("Changed clip gain on %n track(s).", nullptr, n)
                            : tr("The voices are already within half a LU of each other."));
        break;
    case StripSilence: {
        af2::StripParams s{static_cast<float>(m_a->value()), m_b->value(), static_cast<float>(m_c->value()), m_d->value(),
                           m_e->value(), m_flag->isChecked()};
        n = static_cast<int>(ed.mt_strip_silence(rust::Slice<const uint64_t>(a.data(), a.size()), s));
        m_result->setText(n ? tr("Stripped %n silence(s).", nullptr, n) : tr("No silences found with these settings."));
        break;
    }
    }
    if (n > 0)
        m_project->notifyEdited();
    return n;
}
