// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.
#include "multitrack/TrackHeaders.h"

#include "Prefs.h"
#include "dialogs/InstrumentDialog.h"

#include <QActionGroup>
#include <QColorDialog>
#include <QDateTime>
#include <QDir>
#include <QMessageBox>
#include <QRegularExpression>
#include <QStandardPaths>
#include <QContextMenuEvent>
#include <QGridLayout>
#include <QGuiApplication>
#include <QLineEdit>
#include <QMenu>
#include <QMouseEvent>
#include <QPainter>
#include <QSignalBlocker>
#include <QSlider>
#include <QToolButton>
#include <cmath>

namespace {
constexpr double kDefaultH = 84.0;
constexpr int kGrip = 4; // bottom edge that resizes

QString dbText(float db) { return db <= -90 ? QStringLiteral("-inf dB") : QStringLiteral("%1 dB").arg(db, 0, 'f', 1); }
} // namespace

// --- One header ------------------------------------------------------------------------

TrackHeader::TrackHeader(Project *project, QWidget *parent) : QWidget(parent), m_project(project) {
    setAutoFillBackground(false);
    setMouseTracking(true);
    auto *g = new QGridLayout(this);
    g->setContentsMargins(10, 4, 4, kGrip + 2);
    g->setHorizontalSpacing(3);
    g->setVerticalSpacing(2);
    m_name = new QLineEdit(this);
    m_name->setFrame(false);
    m_name->setReadOnly(true);
    m_name->setToolTip(tr("Double-click to rename"));
    m_name->installEventFilter(this);
    m_mute = new QToolButton(this);
    m_mute->setText(QStringLiteral("M"));
    m_mute->setCheckable(true);
    m_mute->setToolTip(tr("Mute"));
    m_solo = new QToolButton(this);
    m_solo->setText(QStringLiteral("S"));
    m_solo->setCheckable(true);
    m_solo->setToolTip(tr("Solo (Ctrl+click: this one only)"));
    m_arm = new QToolButton(this);
    m_arm->setText(QStringLiteral("R"));
    m_arm->setCheckable(true);
    m_arm->setToolTip(tr("Arm for recording (Record then records onto every armed track)"));
    m_volume = new QSlider(Qt::Horizontal, this);
    m_volume->setRange(-900, 120); // tenths of a dB
    m_volume->setToolTip(tr("Volume (double-click a header's empty part for its menu)"));
    m_pan = new QSlider(Qt::Horizontal, this);
    m_pan->setRange(-100, 100);
    m_pan->setMaximumWidth(56);
    m_pan->setToolTip(tr("Pan"));
    g->addWidget(m_name, 0, 0, 1, 2);
    g->addWidget(m_mute, 0, 2);
    g->addWidget(m_solo, 0, 3);
    g->addWidget(m_arm, 0, 4);
    g->addWidget(m_volume, 1, 0);
    g->addWidget(m_pan, 1, 1, 1, 4);
    g->setRowStretch(2, 1);

    connect(m_mute, &QToolButton::clicked, this, [this](bool on) { m_project->setMute(m_track.id, on); });
    connect(m_arm, &QToolButton::clicked, this, [this](bool on) {
        if (m_project->session()->editor().mt_set_armed(m_track.id, on))
            m_project->notifyEdited();
    });
    connect(m_solo, &QToolButton::clicked, this, [this](bool on) {
        m_project->setSolo(m_track.id, on,
                              Prefs::exclusiveSolo() || (QGuiApplication::keyboardModifiers() & Qt::ControlModifier));
    });
    connect(m_volume, &QSlider::sliderPressed, m_project, &Project::beginLive);
    connect(m_volume, &QSlider::valueChanged, this, [this](int v) {
        if (!m_volume->isSliderDown())
            m_project->beginLive();
        m_project->setVolume(m_track.id, v / 10.0f);
        m_volume->setToolTip(tr("Volume: %1").arg(dbText(v / 10.0f)));
        if (!m_volume->isSliderDown())
            m_project->endGesture(tr("Volume")); // keys and wheel: a step each
    });
    connect(m_volume, &QSlider::sliderReleased, this, [this] { m_project->endGesture(tr("Volume")); });
    connect(m_pan, &QSlider::sliderPressed, m_project, &Project::beginLive);
    connect(m_pan, &QSlider::valueChanged, this, [this](int v) {
        if (!m_pan->isSliderDown())
            m_project->beginLive();
        m_project->setPan(m_track.id, v / 100.0f);
        if (!m_pan->isSliderDown())
            m_project->endGesture(tr("Pan"));
    });
    connect(m_pan, &QSlider::sliderReleased, this, [this] { m_project->endGesture(tr("Pan")); });
    connect(m_name, &QLineEdit::editingFinished, this, [this] {
        if (m_name->isReadOnly())
            return;
        m_name->setReadOnly(true);
        const QString n = m_name->text().trimmed();
        if (!n.isEmpty() && n != m_track.name)
            m_project->renameTrack(m_track.id, n);
        else
            m_name->setText(m_track.name);
    });
}

void TrackHeader::setTrack(const MtTrack &t, int row) {
    m_track = t;
    m_row = row;
    if (m_name->isReadOnly())
        m_name->setText(t.name);
    const QSignalBlocker b1(m_mute), b2(m_solo), b3(m_volume), b4(m_pan), b5(m_arm);
    m_arm->setVisible(!t.isBus());
    m_arm->setChecked(m_project->session()->editor().mt_armed(t.id));
    m_mute->setChecked(t.mute);
    m_solo->setChecked(t.solo);
    if (!m_volume->isSliderDown())
        m_volume->setValue(static_cast<int>(std::lround(t.volumeDb * 10)));
    if (!m_pan->isSliderDown())
        m_pan->setValue(static_cast<int>(std::lround(t.pan * 100)));
    m_volume->setToolTip(tr("Volume: %1").arg(dbText(t.volumeDb)));
    const bool roomy = t.height >= 52;
    m_volume->setVisible(roomy);
    m_pan->setVisible(roomy);
    QWidget::show();
    update();
}

bool TrackHeader::eventFilter(QObject *watched, QEvent *e) {
    if (watched == m_name && m_name->isReadOnly()) {
        if (e->type() == QEvent::MouseButtonDblClick) {
            m_name->setReadOnly(false);
            m_name->setFocus();
            m_name->selectAll();
            return true;
        }
        if (e->type() == QEvent::MouseButtonPress)
            m_project->selectTrack(static_cast<qint64>(m_track.id));
    }
    return QWidget::eventFilter(watched, e);
}

void TrackHeader::paintEvent(QPaintEvent *) {
    QPainter p(this);
    const QPalette &pal = palette();
    QColor bg = pal.color(QPalette::Window);
    if (m_track.selected)
        bg = bg.darker(110);
    p.fillRect(rect(), bg);
    p.fillRect(QRect(0, 0, 5, height()), m_track.color);
    p.setPen(pal.color(QPalette::Mid));
    p.drawLine(0, height() - 1, width(), height() - 1);
    const int mode = m_project->trackOptions(m_track.id).automation;
    if (m_track.isBus() || !m_track.heard || m_track.output >= 0 || m_track.sends > 0 || mode != 0) {
        QStringList tags;
        static const char *modes[] = {"", "Write", "Latch", "Touch"};
        if (mode > 0 && mode < 4)
            tags << QObject::tr(modes[mode]);
        if (m_track.isBus())
            tags << tr("Bus");
        if (m_track.output >= 0)
            tags << tr("→ bus");
        if (m_track.sends > 0)
            tags << tr("%n send(s)", nullptr, m_track.sends);
        p.setPen(pal.color(QPalette::PlaceholderText));
        QFont f = font();
        f.setPointSizeF(std::max(6.0, f.pointSizeF() - 1.5));
        p.setFont(f);
        p.drawText(rect().adjusted(10, 0, -4, -kGrip - 1), Qt::AlignBottom | Qt::AlignLeft, tags.join(QStringLiteral(" · ")));
    }
}

void TrackHeader::mousePressEvent(QMouseEvent *e) {
    m_project->selectTrack(static_cast<qint64>(m_track.id));
    if (e->button() == Qt::LeftButton && e->position().y() >= height() - kGrip - 1) {
        m_resizing = true;
        m_pressY = e->globalPosition().y();
        m_pressH = m_track.height;
        m_project->beginLive();
    }
}

void TrackHeader::mouseMoveEvent(QMouseEvent *e) {
    if (m_resizing) {
        m_project->setHeight(m_track.id, std::clamp(m_pressH + e->globalPosition().y() - m_pressY, 30.0, 600.0));
        return;
    }
    setCursor(e->position().y() >= height() - kGrip - 1 ? Qt::SizeVerCursor : Qt::ArrowCursor);
}

void TrackHeader::mouseReleaseEvent(QMouseEvent *) {
    if (m_resizing) {
        m_resizing = false;
        m_project->endGesture(tr("Track height"));
    }
}

void TrackHeader::mouseDoubleClickEvent(QMouseEvent *e) {
    if (e->position().y() >= height() - kGrip - 1) {
        m_project->beginLive();
        m_project->setHeight(m_track.id, kDefaultH);
        m_project->endGesture(tr("Track height"));
        return;
    }
    // On the name: rename it.
    m_name->setReadOnly(false);
    m_name->setFocus();
    m_name->selectAll();
}

void TrackHeader::fillMenu(QMenu &menu, Project *p, const MtTrack &t, int row, QWidget *parent) {
    const quint64 id = t.id;
    menu.addAction(QObject::tr("Rename…"), parent, [parent] {
        if (auto *h = qobject_cast<TrackHeader *>(parent)) {
            h->m_name->setReadOnly(false);
            h->m_name->setFocus();
            h->m_name->selectAll();
        }
    });
    menu.addAction(QObject::tr("Colour…"), parent, [p, id, t, parent] {
        const QColor c = QColorDialog::getColor(t.color, parent, QObject::tr("Track Colour"));
        if (c.isValid())
            p->setTrackColor(id, c);
    });
    // Output: the master or a bus (not itself, nor one it would loop through).
    QMenu *out = menu.addMenu(QObject::tr("Output"));
    QAction *master = out->addAction(QObject::tr("Master"), parent, [p, id] { p->setOutput(id, -1); });
    master->setCheckable(true);
    master->setChecked(t.output < 0);
    QMenu *sends = menu.addMenu(QObject::tr("Add Send"));
    for (const MtTrack &b : p->tracks()) {
        if (!b.isBus() || b.id == id)
            continue;
        QAction *a = out->addAction(b.name, parent, [p, id, bus = b.id] { p->setOutput(id, static_cast<qint64>(bus)); });
        a->setCheckable(true);
        a->setChecked(t.output == static_cast<qint64>(b.id));
        sends->addAction(b.name, parent, [p, id, bus = b.id] { p->addSend(id, bus); });
    }
    sends->setEnabled(!sends->isEmpty());
    if (sends->isEmpty())
        sends->setToolTip(QObject::tr("Add a bus first"));
    // Automation: the mode, the lanes over the clips.
    QMenu *aut = menu.addMenu(QObject::tr("Automation"));
    const af2::TrackOptions o = p->trackOptions(id);
    const QStringList modes = {QObject::tr("Read"), QObject::tr("Write"), QObject::tr("Latch"), QObject::tr("Touch")};
    const QStringList modeTips = {
        QObject::tr("Lanes play; moving the controls writes nothing"),
        QObject::tr("While playing, every control of the track is recorded from the start"),
        QObject::tr("While playing, a control records from its first move until play stops"),
        QObject::tr("While playing, a control records while you hold it")};
    for (int m = 0; m < modes.size(); ++m) {
        QAction *a = aut->addAction(modes[m], parent, [p, id, m] { p->setAutomationMode(id, m); });
        a->setCheckable(true);
        a->setChecked(o.automation == m);
        a->setToolTip(modeTips[m]);
    }
    aut->setToolTipsVisible(true);
    aut->addSeparator();
    QAction *show = aut->addAction(QObject::tr("Show Lanes"), parent, [p, id](bool on) { p->showLanes(id, on); });
    show->setCheckable(true);
    show->setChecked(o.show_lanes);
    const QList<MtLane> lanes = p->lanes(static_cast<qint64>(id));
    if (!lanes.isEmpty()) {
        QMenu *which = aut->addMenu(QObject::tr("Lane Shown"));
        const int shown = std::clamp(p->shownLane(static_cast<qint64>(id)), 0, int(lanes.size()) - 1);
        for (int i = 0; i < lanes.size(); ++i) {
            QAction *a = which->addAction(lanes[i].label, parent, [p, id, i] {
                p->setShownLane(static_cast<qint64>(id), i);
                p->showLanes(id, true);
            });
            a->setCheckable(true);
            a->setChecked(i == shown);
        }
        const MtLane &l = lanes[shown];
        QAction *on = aut->addAction(QObject::tr("%1 Lane On").arg(l.label), parent,
                                     [p, id, shown](bool v) { p->setLaneEnabled(static_cast<qint64>(id), shown, v); });
        on->setCheckable(true);
        on->setChecked(l.enabled);
        aut->addAction(QObject::tr("Clear %1 Lane").arg(l.label), parent,
                       [p, id, shown] { p->clearLane(static_cast<qint64>(id), shown); });
        aut->addAction(QObject::tr("Remove %1 Lane").arg(l.label), parent, [p, id, shown] {
            p->removeLane(static_cast<qint64>(id), shown);
            p->setShownLane(static_cast<qint64>(id), 0);
        });
    }
    QMenu *add = aut->addMenu(QObject::tr("Add Lane"));
    const QStringList targets = {QObject::tr("Volume"), QObject::tr("Pan")};
    for (int k = 0; k < targets.size(); ++k) {
        add->addAction(targets[k], parent, [p, id, k] {
            const int i = p->addLane(static_cast<qint64>(id), k);
            if (i >= 0)
                p->setShownLane(static_cast<qint64>(id), i);
        });
    }
    // A value of one of the track's effects.
    auto qstr = [](const rust::String &x) { return QString::fromUtf8(x.data(), static_cast<qsizetype>(x.size())); };
    const rust::Vec<af2::SlotInfo> fxSlots = p->session()->editor().rack_slots(0, id);
    if (!fxSlots.empty())
        add->addSeparator();
    for (size_t si = 0; si < fxSlots.size(); ++si) {
        QMenu *slotMenu = add->addMenu(QStringLiteral("%1. %2").arg(si + 1).arg(qstr(fxSlots[si].name)));
        const QByteArray eb = qstr(fxSlots[si].effect).toUtf8();
        const rust::Vec<af2::FxControl> ctl = af2::fx_controls(rust::Str(eb.constData(), static_cast<size_t>(eb.size())));
        for (size_t pi = 0; pi < ctl.size(); ++pi) {
            if (ctl[pi].hidden)
                continue;
            const int s = static_cast<int>(si), k = static_cast<int>(pi);
            slotMenu->addAction(qstr(ctl[pi].name), parent, [p, id, s, k] {
                const int i = p->addEffectLane(static_cast<qint64>(id), s, k);
                if (i >= 0)
                    p->setShownLane(static_cast<qint64>(id), i);
            });
        }
    }
    // Switches.
    QMenu *opts = menu.addMenu(QObject::tr("Track Options"));
    const QStringList flags = {QObject::tr("Mono"), QObject::tr("Polarity Flipped"), QObject::tr("Solo Safe")};
    const QStringList flagTips = {QObject::tr("Left and right folded to one centred signal before the fader"),
                                  QObject::tr("The track's sound upside down (times -1)"),
                                  QObject::tr("Stays heard while other tracks are soloed (a shared reverb bus)")};
    const bool flagOn[] = {o.mono, o.polarity, o.solo_safe};
    for (int f = 0; f < flags.size(); ++f) {
        QAction *a = opts->addAction(flags[f], parent, [p, id, f](bool v) { p->setTrackFlag(id, f, v); });
        a->setCheckable(true);
        a->setChecked(flagOn[f]);
        a->setToolTip(flagTips[f]);
    }
    opts->setToolTipsVisible(true);
    if (!t.isBus()) {
        opts->addSeparator();
        const QString note = o.stereo_clips > 0 ? QString() : QObject::tr(" (no stereo clips)");
        opts->addAction(QObject::tr("Swap Stereo Channels") + note, parent, [p, id] { p->setStereo(id, true); })
            ->setEnabled(o.stereo_clips > 0);
        opts->addAction(QObject::tr("Split Stereo to Center Mono") + note, parent, [p, id] { p->setStereo(id, false); })
            ->setEnabled(o.stereo_clips > 0);
    }
    if (t.isBus()) {
        const bool room = p->session()->editor().mt_spot(id).room;
        QAction *a = menu.addAction(QObject::tr("3D Bus"), parent, [p, id, room] {
            if (p->session()->editor().mt_set_room_bus(id, !room))
                p->notifyEdited();
        });
        a->setCheckable(true);
        a->setChecked(room);
        a->setToolTip(QObject::tr("Its inputs are placed on its own speaker bed, its effects run on every speaker"));
    }
    if (t.isMidi()) {
        // What plays its notes: a built-in synth or drum kit.
        QMenu *inst = menu.addMenu(QObject::tr("Instrument"));
        af2::Editor &ed = p->session()->editor();
        const rust::Vec<int32_t> cur = ed.mt_instrument(id);
        const rust::String plug = ed.mt_instrument_plugin(id);
        const QString curPlug = QString::fromUtf8(plug.data(), static_cast<qsizetype>(plug.size()));
        auto *grp = new QActionGroup(inst);
        int k = 0;
        for (const rust::String &name : af2::synth_models()) {
            QAction *a = inst->addAction(QString::fromUtf8(name.data(), static_cast<qsizetype>(name.size())), parent,
                                         [p, id, k] {
                                             if (p->session()->editor().mt_set_synth(id, static_cast<uint32_t>(k)))
                                                 p->notifyEdited();
                                         });
            a->setCheckable(true);
            a->setChecked(curPlug.isEmpty() && cur.size() == 2 && cur[1] < 0 && cur[0] == k);
            grp->addAction(a);
            ++k;
        }
        inst->addSeparator();
        k = 0;
        for (const rust::String &name : af2::drum_kits()) {
            QAction *a = inst->addAction(QObject::tr("Drums: %1").arg(QString::fromUtf8(name.data(), static_cast<qsizetype>(name.size()))),
                                         parent, [p, id, k] {
                                             if (p->session()->editor().mt_set_drum_kit(id, k))
                                                 p->notifyEdited();
                                         });
            a->setCheckable(true);
            a->setChecked(curPlug.isEmpty() && cur.size() == 2 && cur[1] == k);
            grp->addAction(a);
            ++k;
        }
        // What it listens to: every MIDI input, one, or none.
        QMenu *in = menu.addMenu(QObject::tr("MIDI Input"));
        const rust::String curIn = ed.mt_midi_input(id);
        const QString curInput = QString::fromUtf8(curIn.data(), static_cast<qsizetype>(curIn.size()));
        auto *inGroup = new QActionGroup(in);
        auto pickIn = [p, id](const QString &v) {
            const QByteArray b = v.toUtf8();
            if (p->session()->editor().mt_set_midi_input(id, rust::Str(b.constData(), static_cast<size_t>(b.size()))))
                p->notifyEdited();
        };
        QStringList choices = {QString(), QStringLiteral("none")};
        for (const rust::String &n : af2::midi_inputs())
            choices << QString::fromUtf8(n.data(), static_cast<qsizetype>(n.size()));
        if (!curInput.isEmpty() && !choices.contains(curInput))
            choices << curInput;
        for (const QString &c : choices) {
            const QString label = c.isEmpty() ? QObject::tr("All Inputs") : c == QLatin1String("none") ? QObject::tr("None") : c;
            QAction *a = in->addAction(label, parent, [pickIn, c] { pickIn(c); });
            a->setCheckable(true);
            a->setChecked(c == curInput);
            inGroup->addAction(a);
        }
        if (choices.size() == 2) {
            in->addSeparator();
            in->addAction(QObject::tr("No MIDI keyboard found"))->setEnabled(false);
        }
        inst->addSeparator();
        inst->addAction(QObject::tr("Edit Instrument…"), parent, [p, id, parent] {
            InstrumentDialog dlg(p, id, parent);
            dlg.exec();
        })->setEnabled(curPlug.isEmpty());
        // Instrument plug-ins (VST3 / VST 2), each in a host process.
        bool anyPlug = false;
        for (const af2::PluginEntry &e : af2::plugin_list()) {
            if (!e.instrument || !e.enabled)
                continue;
            if (!anyPlug)
                inst->addSection(QObject::tr("Plug-ins"));
            anyPlug = true;
            const QString pid = QString::fromUtf8(e.id.data(), static_cast<qsizetype>(e.id.size()));
            QAction *a = inst->addAction(QString::fromUtf8(e.name.data(), static_cast<qsizetype>(e.name.size())), parent,
                                         [p, id, pid] {
                                             const QByteArray b = pid.toUtf8();
                                             if (p->session()->editor().mt_set_instrument_plugin(
                                                     id, rust::Str(b.constData(), static_cast<size_t>(b.size()))))
                                                 p->notifyEdited();
                                         });
            a->setCheckable(true);
            a->setChecked(pid == curPlug);
            grp->addAction(a);
        }
        if (!curPlug.isEmpty()) {
            inst->addSeparator();
            inst->addAction(QObject::tr("Back to the Built-in Synth"), parent, [p, id] {
                if (p->session()->editor().mt_set_instrument_plugin(id, rust::Str()))
                    p->notifyEdited();
            });
        }
    }
    if (!t.isBus() && !t.isMidi()) {
        // Where it records from: the default (by the Record button) or its own.
        QMenu *input = menu.addMenu(QObject::tr("Input"));
        auto qs = [](const rust::String &x) { return QString::fromUtf8(x.data(), static_cast<qsizetype>(x.size())); };
        af2::Editor &ed = p->session()->editor();
        const QString cur = qs(ed.rec_track_line(id));
        auto *grp = new QActionGroup(input);
        auto pick = [p, id](const QString &line) {
            const QByteArray b = line.toUtf8();
            if (p->session()->editor().rec_set_track_line(id, rust::Str(b.constData(), static_cast<size_t>(b.size()))))
                p->notifyEdited();
        };
        QAction *def = input->addAction(QObject::tr("Default (Transport > Record Source)"), parent, [pick] { pick(QString()); });
        def->setCheckable(true);
        def->setChecked(cur.isEmpty());
        grp->addAction(def);
        input->addSeparator();
        for (const af2::RecSource &r : af2::rec_sources()) {
            const QString line = qs(r.line);
            QAction *a = input->addAction(qs(r.label), parent, [pick, line] { pick(line); });
            a->setCheckable(true);
            a->setChecked(line == cur);
            grp->addAction(a);
        }
    }
    menu.addSeparator();
    if (!t.isBus()) {
        menu.addAction(QObject::tr("Bounce Track to New Track"), parent, [p, id, t, parent] {
            const QString dir = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation) + "/bounces";
            QDir().mkpath(dir);
            QString name = t.name;
            name.replace(QRegularExpression(QStringLiteral("[^A-Za-z0-9 _-]")), QStringLiteral("_"));
            const QString path = QStringLiteral("%1/%2 Bounce %3.wav")
                                     .arg(dir, name)
                                     .arg(QDateTime::currentSecsSinceEpoch());
            QString error;
            if (!p->bounceTrack(id, path, &error))
                QMessageBox::warning(parent, QObject::tr("Could not bounce"), error);
        });
        menu.addAction(QObject::tr("Ripple Delete Time Selection"), parent,
                       [p, id] { p->rippleDeleteTime(static_cast<qint64>(id)); })
            ->setEnabled(p->hasSelection());
    }
    menu.addSeparator();
    const int n = static_cast<int>(p->tracks().size());
    menu.addAction(QObject::tr("Move Up"), parent, [p, id, row] { p->moveTrack(id, row - 1); })->setEnabled(row > 0);
    menu.addAction(QObject::tr("Move Down"), parent, [p, id, row] { p->moveTrack(id, row + 1); })->setEnabled(row < n - 1);
    menu.addAction(QObject::tr("Duplicate Track"), parent, [p, id] { p->duplicateTrack(id); });
    menu.addSeparator();
    menu.addAction(QObject::tr("Add Track"), parent, [p] { p->addTrack(false); });
    menu.addAction(QObject::tr("Add MIDI Track"), parent, [p] { p->addMidiTrack(); });
    menu.addAction(QObject::tr("Add Bus"), parent, [p] { p->addTrack(true); });
    menu.addSeparator();
    menu.addAction(QObject::tr("Delete Track"), parent, [p, id] { p->deleteTrack(id); });
    menu.addAction(QObject::tr("Delete Empty Tracks"), parent, [p] { p->deleteEmptyTracks(); });
}

void TrackHeader::contextMenuEvent(QContextMenuEvent *e) {
    QMenu menu(this);
    fillMenu(menu, m_project, m_track, m_row, this);
    menu.exec(e->globalPos());
}

// --- The column ------------------------------------------------------------------------

TrackHeaders::TrackHeaders(Project *project, QWidget *parent) : QWidget(parent), m_project(project) {
    setFixedWidth(kWidth);
    connect(project, &Project::changed, this, &TrackHeaders::reload);
    connect(project, &Project::loaded, this, &TrackHeaders::reload);
    reload();
}

TrackHeader *TrackHeaders::header(int row) const { return m_headers.value(row); }

void TrackHeaders::setScroll(int px) {
    m_scroll = px;
    place();
}

void TrackHeaders::reload() {
    const QList<MtTrack> ts = m_project->tracks();
    while (m_headers.size() < ts.size())
        m_headers << new TrackHeader(m_project, this);
    while (m_headers.size() > ts.size()) {
        // Not deleted at once: its own menu may be what removed the track.
        TrackHeader *h = m_headers.takeLast();
        h->hide();
        h->deleteLater();
    }
    for (int i = 0; i < ts.size(); ++i)
        m_headers[i]->setTrack(ts[i], i);
    place();
}

void TrackHeaders::place() {
    const QList<MtTrack> ts = m_project->tracks();
    double y = -m_scroll;
    for (int i = 0; i < m_headers.size() && i < ts.size(); ++i) {
        m_headers[i]->setGeometry(0, static_cast<int>(y), width(), static_cast<int>(ts[i].height));
        y += ts[i].height;
    }
    update();
}

void TrackHeaders::resizeEvent(QResizeEvent *) { place(); }

void TrackHeaders::paintEvent(QPaintEvent *) {
    QPainter p(this);
    p.fillRect(rect(), palette().color(QPalette::Window).darker(103));
    if (!m_project->hasSession())
        return;
    // Under the last track: what a right-click there offers.
    double y = -m_scroll;
    for (const MtTrack &t : m_project->tracks())
        y += t.height;
    if (!m_project->lanes(-1).isEmpty()) {
        // The master's automation row (64 px, as the lanes draw it).
        const QRectF r(0, y, width(), 64);
        p.fillRect(r, palette().color(QPalette::Window).darker(110));
        p.fillRect(QRectF(0, y, 5, 64), palette().color(QPalette::Highlight));
        p.setPen(palette().color(QPalette::WindowText));
        p.drawText(r.adjusted(10, 4, -4, -4), Qt::AlignLeft | Qt::AlignTop, tr("Master automation"));
        y += 64;
    }
    p.setPen(palette().color(QPalette::PlaceholderText));
    p.drawText(QRectF(8, y + 4, width() - 16, 30), Qt::AlignLeft | Qt::AlignTop, tr("Right-click: Add Track / Bus"));
}

void TrackHeaders::contextMenuEvent(QContextMenuEvent *e) {
    QMenu menu(this);
    menu.addAction(tr("Add Track"), this, [this] { m_project->addTrack(false); });
    menu.addAction(tr("Add MIDI Track"), this, [this] { m_project->addMidiTrack(); });
    menu.addAction(tr("Add Bus"), this, [this] { m_project->addTrack(true); });
    menu.exec(e->globalPos());
}
