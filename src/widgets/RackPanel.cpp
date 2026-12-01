// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.
#include "widgets/RackPanel.h"

#include "dialogs/PluginControlsDialog.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDir>
#include <QDoubleSpinBox>
#include <QFile>
#include <QFileDialog>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QInputDialog>
#include <QLabel>
#include <QListWidget>
#include <QMenu>
#include <QMessageBox>
#include <QPushButton>
#include <QSignalBlocker>
#include <QSlider>
#include <QStandardPaths>
#include <QToolButton>
#include <QVBoxLayout>

#include "Project.h"
#include "Session.h"
#include "dialogs/EffectDialog.h"

namespace {
QString qs(const rust::String &s) { return QString::fromUtf8(s.data(), static_cast<qsizetype>(s.size())); }
rust::Str rs(const QByteArray &b) { return rust::Str(b.constData(), static_cast<size_t>(b.size())); }

QString presetsDir() {
    return QStandardPaths::writableLocation(QStandardPaths::AppDataLocation) + "/rack-presets";
}
} // namespace

RackPanel::RackPanel(Session *session, Project *project, QWidget *parent)
    : QWidget(parent), m_session(session), m_project(project) {
    auto *v = new QVBoxLayout(this);
    v->setContentsMargins(4, 4, 4, 4);
    auto *top = new QHBoxLayout;
    m_target = new QComboBox(this);
    m_target->addItems({tr("Track"), tr("Master"), tr("Clip")});
    m_target->setToolTip(tr("Whose rack: the selected track, the master, or the selected clip"));
    m_title = new QLabel(this);
    top->addWidget(m_target);
    top->addWidget(m_title, 1);
    v->addLayout(top);

    m_list = new QListWidget(this);
    m_list->setObjectName("RackSlots");
    v->addWidget(m_list, 1);

    auto *row = new QHBoxLayout;
    m_add = new QToolButton(this);
    m_add->setText(tr("Add Effect"));
    m_add->setPopupMode(QToolButton::InstantPopup);
    auto *addMenu = new QMenu(m_add);
    for (const af2::FxCategory &cat : af2::fx_catalog()) {
        QMenu *sub = addMenu->addMenu(qs(cat.name));
        for (const af2::FxEntry &e : cat.entries) {
            const QString id = qs(e.id);
            sub->addAction(qs(e.name), this, [this, id] { addEffect(id, true); });
        }
    }
    // Plug-ins (listed when shown: a scan may have found more).
    QMenu *plugs = addMenu->addMenu(tr("Plug-ins"));
    plugs->setObjectName("RackPlugins");
    connect(plugs, &QMenu::aboutToShow, this, [this, plugs] {
        plugs->clear();
        QHash<QString, QMenu *> cats;
        for (const af2::PluginEntry &p : af2::plugin_list()) {
            if (p.instrument || !p.enabled)
                continue;
            const QString cat = qs(p.category);
            QMenu *c = cats.value(cat);
            if (!c)
                cats.insert(cat, c = plugs->addMenu(cat));
            const QString id = qs(p.id);
            c->addAction(qs(p.name) + QStringLiteral(" (") + qs(p.maker) + QStringLiteral(")"), this,
                         [this, id] { addEffect(id, true); });
        }
        if (plugs->isEmpty())
            plugs->addAction(tr("None found: Effects > Audio Plug-in Manager scans for them"))->setEnabled(false);
    });
    m_add->setMenu(addMenu);
    m_presets = new QToolButton(this);
    m_presets->setText(tr("Presets"));
    m_presets->setPopupMode(QToolButton::InstantPopup);
    m_presets->setMenu(new QMenu(m_presets));
    connect(m_presets->menu(), &QMenu::aboutToShow, this, [this] {
        QMenu *m = m_presets->menu();
        m->clear();
        // Saved here first, then the built-in ones by group.
        const QStringList saved = QDir(presetsDir()).entryList({"*.json"}, QDir::Files, QDir::Name);
        for (const QString &f : saved) {
            m->addAction(QFileInfo(f).completeBaseName(), this, [this, f] {
                QFile file(presetsDir() + '/' + f);
                if (!file.open(QIODevice::ReadOnly))
                    return;
                const QByteArray json = file.readAll();
                if (m_session->editor().rack_set_chain_json(static_cast<uint8_t>(m_kind), m_id, rs(json)))
                    edited();
            });
        }
        if (!saved.isEmpty())
            m->addSeparator();
        QHash<QString, QMenu *> groups;
        int i = 0;
        for (const rust::String &n : af2::rack_preset_names()) {
            const QString full = qs(n);
            const QString group = full.section('/', 0, 0), name = full.section('/', 1);
            QMenu *g = groups.value(group);
            if (!g)
                groups.insert(group, g = m->addMenu(group));
            g->addAction(name, this, [this, i] {
                if (m_session->editor().rack_load_preset(static_cast<uint8_t>(m_kind), m_id, static_cast<uint32_t>(i)))
                    edited();
            });
            ++i;
        }
        m->addSeparator();
        m->addAction(tr("Save Rack as Preset…"), this, [this] {
            bool ok = false;
            const QString name = QInputDialog::getText(this, tr("Save Rack Preset"), tr("Name:"), QLineEdit::Normal,
                                                       QString(), &ok)
                                     .trimmed();
            if (!ok || name.isEmpty())
                return;
            QDir().mkpath(presetsDir());
            QFile f(presetsDir() + '/' + QString(name).replace('/', '_') + ".json");
            if (f.open(QIODevice::WriteOnly | QIODevice::Truncate))
                f.write(qs(m_session->editor().rack_chain_json(static_cast<uint8_t>(m_kind), m_id)).toUtf8());
        });
    });
    row->addWidget(m_add);
    row->addWidget(m_presets);
    row->addStretch(1);
    m_up = new QPushButton(QStringLiteral("↑"), this);
    m_down = new QPushButton(QStringLiteral("↓"), this);
    m_remove = new QPushButton(QStringLiteral("✕"), this);
    m_up->setToolTip(tr("Earlier in the chain"));
    m_down->setToolTip(tr("Later in the chain"));
    m_remove->setToolTip(tr("Remove the effect"));
    for (QPushButton *b : {m_up, m_down, m_remove}) {
        b->setFixedWidth(30);
        row->addWidget(b);
    }
    v->addLayout(row);

    auto *form = new QFormLayout;
    m_power = new QCheckBox(tr("Rack on"), this);
    m_in = new QDoubleSpinBox(this);
    m_out = new QDoubleSpinBox(this);
    for (QDoubleSpinBox *s : {m_in, m_out}) {
        s->setRange(-24, 24);
        s->setDecimals(1);
        s->setSuffix(tr(" dB"));
        s->setKeyboardTracking(false);
    }
    m_mix = new QSlider(Qt::Horizontal, this);
    m_mix->setRange(0, 100);
    m_mix->setToolTip(tr("Dry/wet: how much of the effects' sound"));
    form->addRow(m_power);
    form->addRow(tr("Input"), m_in);
    form->addRow(tr("Output"), m_out);
    form->addRow(tr("Mix"), m_mix);
    v->addLayout(form);
    m_apply = new QPushButton(tr("Apply to File"), this);
    m_apply->setToolTip(tr("Put the rack's effects into the selection (the whole file without one); "
                           "the rack empties"));
    v->addWidget(m_apply);

    connect(m_target, &QComboBox::activated, this, [this](int i) { setTarget(i); });
    connect(m_list, &QListWidget::itemDoubleClicked, this, [this](QListWidgetItem *it) { openSlot(m_list->row(it)); });
    connect(m_list, &QListWidget::itemChanged, this, [this](QListWidgetItem *it) {
        if (m_loading)
            return;
        m_session->editor().rack_set_bypass(static_cast<uint8_t>(m_kind), m_id, static_cast<uint32_t>(m_list->row(it)),
                                            it->checkState() != Qt::Checked);
        edited();
    });
    auto move = [this](int d) {
        const int i = m_list->currentRow();
        if (i < 0 || i + d < 0 || i + d >= m_list->count())
            return;
        if (m_session->editor().rack_move(static_cast<uint8_t>(m_kind), m_id, static_cast<uint32_t>(i),
                                          static_cast<uint32_t>(i + d))) {
            edited();
            m_list->setCurrentRow(i + d);
        }
    };
    connect(m_up, &QPushButton::clicked, this, [move] { move(-1); });
    connect(m_down, &QPushButton::clicked, this, [move] { move(1); });
    connect(m_remove, &QPushButton::clicked, this, [this] {
        const int i = m_list->currentRow();
        if (i >= 0 && m_session->editor().rack_remove(static_cast<uint8_t>(m_kind), m_id, static_cast<uint32_t>(i)))
            edited();
    });
    connect(m_power, &QCheckBox::toggled, this, [this] { setRack(); });
    connect(m_in, &QDoubleSpinBox::valueChanged, this, [this] { setRack(); });
    connect(m_out, &QDoubleSpinBox::valueChanged, this, [this] { setRack(); });
    connect(m_mix, &QSlider::valueChanged, this, [this] {
        if (!m_mix->isSliderDown())
            setRack();
    });
    connect(m_mix, &QSlider::sliderReleased, this, [this] { setRack(); });
    connect(m_apply, &QPushButton::clicked, m_session, &Session::applyFileRack);

    connect(session, &Session::modeChanged, this, &RackPanel::follow);
    connect(session, &Session::currentChanged, this, &RackPanel::follow);
    connect(session, &Session::fileRackChanged, this, &RackPanel::refresh);
    connect(project, &Project::changed, this, &RackPanel::follow);
    connect(project, &Project::selectionChanged, this, &RackPanel::follow);
    follow();
}

void RackPanel::setTarget(int kind) {
    m_kind = std::clamp(kind, 0, 2);
    follow();
}

void RackPanel::follow() {
    // The Waveform editor: the file's rack; the Multitrack: the selected
    // track's, the master's, or the selected clip's.
    if (!m_session->isMultitrack()) {
        m_kind = 3;
        m_id = 0;
    } else {
        if (m_kind == 3)
            m_kind = 0;
        m_id = 0;
        if (m_kind == 0)
            for (const MtTrack &t : m_project->tracks())
                if (t.selected)
                    m_id = t.id;
        if (m_kind == 2) {
            const QList<quint64> sel = m_project->selectedClips();
            m_id = sel.isEmpty() ? 0 : sel.first();
        }
    }
    refresh();
}

void RackPanel::refresh() {
    const bool mt = m_kind != 3;
    m_target->setVisible(mt);
    m_apply->setVisible(!mt);
    {
        const QSignalBlocker b(m_target);
        if (mt)
            m_target->setCurrentIndex(m_kind);
    }
    QString title;
    bool usable = true;
    if (m_kind == 3) {
        usable = m_session->isLoaded();
        title = usable ? tr("%1 (heard live until applied)").arg(m_session->name()) : tr("No file open");
    } else if (m_kind == 0) {
        usable = m_id != 0;
        for (const MtTrack &t : m_project->tracks())
            if (t.id == m_id)
                title = t.name;
        if (!usable)
            title = tr("Click a track's header to pick it");
    } else if (m_kind == 2) {
        usable = m_id != 0;
        for (const MtClip &c : m_project->clips())
            if (c.id == m_id)
                title = c.name;
        if (!usable)
            title = tr("Select a clip");
    }
    m_title->setText(title);
    m_loading = true;
    const int cur = m_list->currentRow();
    m_list->clear();
    if (usable) {
        int i = 1;
        for (const af2::SlotInfo &s : m_session->editor().rack_slots(static_cast<uint8_t>(m_kind), m_id)) {
            auto *it = new QListWidgetItem(QStringLiteral("%1. %2").arg(i++).arg(qs(s.name)), m_list);
            it->setFlags(it->flags() | Qt::ItemIsUserCheckable);
            it->setCheckState(s.bypass ? Qt::Unchecked : Qt::Checked);
            it->setToolTip(tr("Tick: on. Double-click: its settings."));
        }
    }
    m_list->setCurrentRow(std::min(cur, m_list->count() - 1));
    const af2::RackInfo r = m_session->editor().rack_info(static_cast<uint8_t>(m_kind), m_id);
    {
        const QSignalBlocker b1(m_power), b2(m_in), b3(m_out), b4(m_mix);
        m_power->setChecked(!r.bypass);
        m_in->setValue(r.input_db);
        m_out->setValue(r.output_db);
        if (!m_mix->isSliderDown())
            m_mix->setValue(static_cast<int>(std::lround(r.mix * 100)));
    }
    m_loading = false;
    for (QWidget *w : std::initializer_list<QWidget *>{m_list, m_add, m_presets, m_up, m_down, m_remove, m_power, m_in,
                                                      m_out, m_mix})
        w->setEnabled(usable);
    m_apply->setEnabled(usable && m_list->count() > 0);
}

void RackPanel::edited() {
    if (m_kind == 3)
        m_session->fileRackEdited();
    else
        m_project->notifyEdited();
    refresh();
}

void RackPanel::setRack() {
    if (m_loading)
        return;
    const af2::RackInfo r{!m_power->isChecked(), static_cast<float>(m_in->value()), static_cast<float>(m_out->value()),
                          m_mix->value() / 100.0f};
    const bool session = m_kind != 3;
    if (session)
        m_project->beginLive();
    m_session->editor().rack_set_rack(static_cast<uint8_t>(m_kind), m_id, r);
    if (session)
        m_project->endGesture(tr("Rack settings"));
    else
        m_session->fileRackEdited();
}

int RackPanel::addEffect(const QString &id, bool open) {
    const QByteArray b = id.toUtf8();
    const int i = m_session->editor().rack_add(static_cast<uint8_t>(m_kind), m_id, rs(b));
    if (i < 0) {
        QMessageBox::information(this, tr("Effects Rack"),
                                 tr("The rack is full (16 effects), or there is no rack to add to."));
        return -1;
    }
    edited();
    m_list->setCurrentRow(i);
    if (open)
        openSlot(i);
    return i;
}

void RackPanel::openSlot(int index) {
    if (index < 0)
        return;
    const rust::Vec<af2::SlotInfo> slots = m_session->editor().rack_slots(m_kind, m_id);
    if (index < static_cast<int>(slots.size()) && qs(slots[index].effect).startsWith(QStringLiteral("vst3:"))) {
        // A plug-in: its own window, from its host process.
        const QByteArray title = qs(slots[index].name).toUtf8();
        if (!m_session->editor().rack_open_plugin_window(m_kind, m_id, static_cast<uint32_t>(index),
                                                         rust::Str(title.constData(), static_cast<size_t>(title.size())))) {
            // No window of its own (or it can't open here): its controls.
            auto *dlg = new PluginControlsDialog(m_session, m_project, m_kind, m_id, index, qs(slots[index].name), this);
            dlg->setAttribute(Qt::WA_DeleteOnClose);
            dlg->show();
        }
        return;
    }
    auto *dlg = new EffectDialog(m_session, m_project, m_kind, m_id, index, this);
    dlg->setAttribute(Qt::WA_DeleteOnClose);
    dlg->show();
}
