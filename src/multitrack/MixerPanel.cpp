// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.
// Adapted from AudiForm 2's app/src/multitrack.rs (the mixer, the fader
// curve), © The Audiform2 contributors, GPL-3.0-or-later.
#include "multitrack/MixerPanel.h"

#include "Theme.h"
#include "Prefs.h"
#include "widgets/Knob.h"

#include <QCheckBox>
#include <QComboBox>
#include <QContextMenuEvent>
#include <QFrame>
#include <QApplication> // --- hdr
#include <QGuiApplication>
#include <QLineEdit>    // --- hdr
#include <QMouseEvent>  // --- hdr
#include <QHBoxLayout>
#include <QLabel>
#include <QMenu>
#include <QPainter>
#include <QScrollArea>
#include <QSignalBlocker>
#include <QSlider>
#include <QTimer> // --- hdr
#include <QToolButton>
#include <QVBoxLayout>
#include <cmath>
#include <utility> // --- hdr

namespace {
constexpr int kStripW = 104;
constexpr int kFaderSteps = 1000;

QString dbText(double db) {
    return db <= -89.9 ? QStringLiteral("-inf") : QStringLiteral("%1").arg(db, 0, 'f', 1);
}

double toDb(float lin) { return lin <= 1e-6f ? -90.0 : 20.0 * std::log10(lin); }
} // namespace

double MixerPanel::faderPos(double db) {
    static const double map[][2] = {{-90.0, 0.0},  {-60.0, 0.04}, {-48.0, 0.12}, {-24.0, 0.34},
                                    {-12.0, 0.52}, {-6.0, 0.64},  {0.0, 0.78},   {12.0, 1.0}};
    db = std::clamp(db, -90.0, 12.0);
    for (size_t i = 0; i + 1 < std::size(map); ++i) {
        const double d0 = map[i][0], p0 = map[i][1], d1 = map[i + 1][0], p1 = map[i + 1][1];
        if (db <= d1)
            return p0 + (p1 - p0) * (db - d0) / (d1 - d0);
    }
    return 1.0;
}

double MixerPanel::faderDb(double pos) {
    double lo = -90.0, hi = 12.0;
    for (int i = 0; i < 40; ++i) {
        const double mid = 0.5 * (lo + hi);
        (faderPos(mid) < pos ? lo : hi) = mid;
    }
    return 0.5 * (lo + hi);
}

// A vertical peak meter with hold.
class StripMeter : public QWidget {
public:
    explicit StripMeter(QWidget *parent) : QWidget(parent) { setFixedWidth(8); }
    void setPeak(float lin) {
        // Falls back at about 20 dB a second (ticks are ~16 ms).
        const double db = toDb(lin);
        m_db = std::max(db, m_db - 0.35);
        update();
    }

protected:
    void paintEvent(QPaintEvent *) override {
        QPainter p(this);
        p.fillRect(rect(), palette().color(QPalette::Base).darker(115));
        const double pos = MixerPanel::faderPos(m_db);
        const int h = static_cast<int>(pos * height());
        const Theme::Colors &tc = Theme::instance()->colors();
        const QColor c = m_db > -0.1 ? tc.meterHigh : m_db > -6 ? tc.meterMid : tc.meterLow;
        p.fillRect(QRect(0, height() - h, width(), h), c);
    }

private:
    double m_db = -90;
};

class MixerStrip : public QFrame {
public:
    MixerStrip(Project *project, bool master, QWidget *parent)
        : QFrame(parent), m_project(project), m_isMaster(master) {
        setFrameShape(QFrame::StyledPanel);
        setFixedWidth(kStripW);
        auto *v = new QVBoxLayout(this);
        v->setContentsMargins(4, 4, 4, 4);
        v->setSpacing(3);
        m_cap = new QFrame(this);
        m_cap->setFixedHeight(4);
        m_cap->setAutoFillBackground(true);
        v->addWidget(m_cap);
        m_name = new QLabel(this);
        m_name->setAlignment(Qt::AlignCenter);
        QFont f = m_name->font();
        f.setBold(true);
        m_name->setFont(f);
        v->addWidget(m_name);
        auto *keys = new QHBoxLayout;
        m_mute = new QToolButton(this);
        m_mute->setText(QStringLiteral("M"));
        m_mute->setCheckable(true);
        m_mute->setToolTip(tr("Mute"));
        m_solo = new QToolButton(this);
        m_solo->setText(QStringLiteral("S"));
        m_solo->setCheckable(true);
        m_solo->setToolTip(tr("Solo (Ctrl+click: this one only)"));
        keys->addStretch(1);
        keys->addWidget(m_mute);
        keys->addWidget(m_solo);
        keys->addStretch(1);
        if (master) {
            // The master's own switches instead of Mute and Solo.
            m_mute->setText(tr("Mono"));
            m_mute->setToolTip(tr("The whole mix summed to mono"));
            m_solo->setText(QStringLiteral("\u00D8"));
            m_solo->setToolTip(tr("The whole mix's polarity flipped"));
        }
        v->addLayout(keys);
        m_pan = new QSlider(Qt::Horizontal, this);
        m_pan->setRange(-100, 100);
        panTip();
        v->addWidget(m_pan);
        auto *fr = new QHBoxLayout;
        m_fader = new QSlider(Qt::Vertical, this);
        m_fader->setRange(0, kFaderSteps);
        m_fader->setMinimumHeight(140);
        m_fader->setToolTip(tr("Volume (double-click the level for 0 dB)"));
        m_meter = new StripMeter(this);
        fr->addStretch(1);
        fr->addWidget(m_fader);
        fr->addWidget(m_meter);
        fr->addStretch(1);
        v->addLayout(fr, 1);
        m_level = new QLabel(this);
        m_level->setAlignment(Qt::AlignCenter);
        // --- hdr: click to type a level (double-click: 0 dB, as before)
        m_level->setObjectName(QStringLiteral("MixerLevel"));
        m_level->setCursor(Qt::IBeamCursor);
        m_level->setToolTip(tr("Volume (dB)") + QStringLiteral(". ") + tr("Click to type a value."));
        m_typeTimer = new QTimer(this);
        m_typeTimer->setSingleShot(true);
        connect(m_typeTimer, &QTimer::timeout, this, [this] { editLevel(); });
        // --- end hdr
        v->addWidget(m_level);
        m_output = new QComboBox(this);
        m_output->setToolTip(tr("Where this plays: the master or a bus"));
        if (!master)
            v->addWidget(m_output);
        else
            m_output->hide();
        m_sendsBox = new QVBoxLayout;
        m_sendsBox->setSpacing(1);
        if (!master) {
            v->addLayout(m_sendsBox);
            m_addSend = new QToolButton(this);
            m_addSend->setText(tr("+ Send"));
            m_addSend->setPopupMode(QToolButton::InstantPopup);
            m_addSend->setMenu(new QMenu(m_addSend));
            v->addWidget(m_addSend, 0, Qt::AlignHCenter);
        }

        connect(m_mute, &QToolButton::clicked, this, [this](bool on) {
            if (m_isMaster)
                m_project->setMasterFlag(false, on);
            else
                m_project->setMute(m_track.id, on);
        });
        connect(m_solo, &QToolButton::clicked, this, [this](bool on) {
            if (m_isMaster)
                m_project->setMasterFlag(true, on);
            else
                m_project->setSolo(m_track.id, on,
                              Prefs::exclusiveSolo() || (QGuiApplication::keyboardModifiers() & Qt::ControlModifier));
        });
        connect(m_fader, &QSlider::sliderPressed, m_project, &Project::beginLive);
        connect(m_fader, &QSlider::valueChanged, this, [this](int v) {
            const bool step = !m_fader->isSliderDown();
            if (step)
                m_project->beginLive();
            const float db = static_cast<float>(MixerPanel::faderDb(double(v) / kFaderSteps));
            if (m_isMaster)
                m_project->setMasterDb(db);
            else
                m_project->setVolume(m_track.id, db);
            m_level->setText(dbText(db) + tr(" dB"));
            if (step)
                m_project->endGesture(QStringLiteral("Mixer"));
        });
        connect(m_fader, &QSlider::sliderReleased, this, [this] { m_project->endGesture(QStringLiteral("Mixer")); });
        connect(m_pan, &QSlider::sliderPressed, m_project, &Project::beginLive);
        connect(m_pan, &QSlider::valueChanged, this, [this](int v) {
            panTip();
            const bool step = !m_pan->isSliderDown();
            if (step)
                m_project->beginLive();
            if (m_isMaster)
                m_project->setMasterPan(v / 100.0f);
            else
                m_project->setPan(m_track.id, v / 100.0f);
            if (step)
                m_project->endGesture(QStringLiteral("Mixer"));
        });
        connect(m_pan, &QSlider::sliderReleased, this, [this] { m_project->endGesture(QStringLiteral("Mixer")); });
        connect(m_output, &QComboBox::activated, this, [this](int i) {
            m_project->setOutput(m_track.id, m_output->itemData(i).toLongLong());
        });
        m_level->installEventFilter(this);
        m_name->installEventFilter(this);
    }

    void setTrack(const MtTrack &t, const QList<MtTrack> &all) {
        m_track = t;
        QPalette pal = m_cap->palette();
        pal.setColor(QPalette::Window, t.color);
        m_cap->setPalette(pal);
        m_name->setText(fontMetrics().elidedText(t.name, Qt::ElideRight, kStripW - 10));
        m_name->setToolTip(t.name);
        const QSignalBlocker b1(m_mute), b2(m_solo), b3(m_fader), b4(m_pan), b5(m_output);
        m_mute->setChecked(t.mute);
        m_solo->setChecked(t.solo);
        if (!m_fader->isSliderDown())
            m_fader->setValue(static_cast<int>(std::lround(MixerPanel::faderPos(t.volumeDb) * kFaderSteps)));
        if (!m_pan->isSliderDown())
            m_pan->setValue(static_cast<int>(std::lround(t.pan * 100)));
        panTip();
        m_level->setText(dbText(t.volumeDb) + tr(" dB"));
        m_output->clear();
        m_output->addItem(tr("Master"), qint64(-1));
        for (const MtTrack &b : all)
            if (b.isBus() && b.id != t.id)
                m_output->addItem(b.name, static_cast<qint64>(b.id));
        m_output->setCurrentIndex(std::max(0, m_output->findData(t.output)));
        // Sends: rebuilt when they changed, never under a held slider.
        const QList<MtSend> sends = m_project->sends(t.id);
        QString sig;
        for (const MtSend &x : sends)
            sig += QStringLiteral("%1/%2/%3/%4;").arg(x.bus).arg(x.levelDb).arg(x.preFader).arg(x.enabled);
        for (const MtTrack &b : all)
            sig += b.name; // bus names show in the tooltips
        bool held = false;
        for (QSlider *sl : findChildren<QSlider *>())
            held |= sl->isSliderDown() && sl != m_fader && sl != m_pan;
        if (sig != m_sendSig && !held) {
            m_sendSig = sig;
            while (QLayoutItem *it = m_sendsBox->takeAt(0)) {
                if (it->widget()) {
                    it->widget()->hide();
                    it->widget()->deleteLater();
                }
                delete it;
            }
            for (int i = 0; i < sends.size(); ++i)
                m_sendsBox->addWidget(sendRow(sends[i], i, all));
        }
        QMenu *menu = m_addSend->menu();
        menu->clear();
        for (const MtTrack &b : all)
            if (b.isBus() && b.id != t.id)
                menu->addAction(b.name, this, [this, bus = b.id] { m_project->addSend(m_track.id, bus); });
        m_addSend->setEnabled(!menu->isEmpty());
        m_addSend->setToolTip(menu->isEmpty() ? tr("Add a bus first") : tr("Send this track to a bus too"));
    }

    void setMaster(float db) {
        m_track = {};
        m_name->setText(tr("Master"));
        const af2::MasterOpts o = m_project->masterOptions();
        const QSignalBlocker bm(m_mute), bs(m_solo), bp(m_pan);
        m_mute->setChecked(o.mono);
        m_solo->setChecked(o.invert);
        if (!m_pan->isSliderDown())
            m_pan->setValue(static_cast<int>(std::lround(o.pan * 100)));
        panTip();
        QPalette pal = m_cap->palette();
        pal.setColor(QPalette::Window, palette().color(QPalette::Highlight));
        m_cap->setPalette(pal);
        const QSignalBlocker b(m_fader);
        if (!m_fader->isSliderDown())
            m_fader->setValue(static_cast<int>(std::lround(MixerPanel::faderPos(db) * kFaderSteps)));
        m_level->setText(dbText(db) + tr(" dB"));
    }

    // --- hdr: the level typed in, as the track headers' readouts
    void editLevel() {
        const float db = m_isMaster ? m_project->masterDb() : m_track.volumeDb;
        const QString cur = db <= -89.9f ? QStringLiteral("-inf") : QString::number(db, 'f', 1);
        Project *p = m_project;
        const bool master = m_isMaster;
        const quint64 id = m_track.id;
        editInline(m_level, cur, [p, master, id](const QString &t) {
            double v = 0;
            if (!parseDb(t, &v))
                return;
            // The fader's range, -90 dB and below being off.
            const float set = v <= -90 ? -120.0f : static_cast<float>(std::min(v, 12.0));
            p->beginLive();
            if (master)
                p->setMasterDb(set);
            else
                p->setVolume(id, set);
            p->endGesture(QStringLiteral("Mixer"));
        });
    }
    // --- end hdr
    void setPeak(float lin) { m_meter->setPeak(lin); }
    QSlider *fader() const { return m_fader; }
    QComboBox *output() const { return m_output; }

protected:
    void contextMenuEvent(QContextMenuEvent *e) override {
        if (!m_isMaster)
            return;
        // The master's volume automation, in a row under the tracks.
        QMenu menu(this);
        const QList<MtLane> lanes = m_project->lanes(-1);
        if (lanes.isEmpty())
            menu.addAction(tr("Show Master Volume Lane"), this, [this] { m_project->addLane(-1, 0); });
        else {
            menu.addAction(tr("Clear Master Volume Lane"), this, [this] { m_project->clearLane(-1, 0); });
            menu.addAction(tr("Remove Master Volume Lane"), this, [this] { m_project->removeLane(-1, 0); });
        }
        menu.exec(e->globalPos());
    }

    // The value in the tooltip, as upstream's pan knob shows it ("C", "L50").
    void panTip() {
        m_pan->setToolTip(tr("Pan") + ' ' + panText(m_pan->value()) + ' ' +
                          tr("(double-click a strip's name for centre)"));
    }

    bool eventFilter(QObject *o, QEvent *e) override {
        // --- hdr: a single click types a level, once it is not a double-click
        if (o == m_level && e->type() == QEvent::MouseButtonRelease &&
            static_cast<QMouseEvent *>(e)->button() == Qt::LeftButton) {
            if (!std::exchange(m_afterDouble, false))
                m_typeTimer->start(QApplication::doubleClickInterval());
            return true;
        }
        // --- end hdr
        if (e->type() == QEvent::MouseButtonDblClick) {
            if (o == m_level) {
                m_typeTimer->stop(); // --- hdr
                m_afterDouble = true; // --- hdr: and not the release after it
                m_fader->setValue(static_cast<int>(std::lround(MixerPanel::faderPos(0.0) * kFaderSteps)));
                return true;
            }
            if (o == m_name && !m_isMaster) {
                m_pan->setValue(0);
                return true;
            }
        }
        return QFrame::eventFilter(o, e);
    }

private:
    QWidget *sendRow(const MtSend &s, int index, const QList<MtTrack> &all) {
        auto *w = new QWidget(this);
        auto *g = new QHBoxLayout(w);
        g->setContentsMargins(0, 0, 0, 0);
        g->setSpacing(1);
        QString bus = tr("?");
        for (const MtTrack &b : all)
            if (b.id == s.bus)
                bus = b.name;
        auto *on = new QCheckBox(w);
        on->setChecked(s.enabled);
        on->setToolTip(tr("Send to %1 on or off").arg(bus));
        auto *level = new QSlider(Qt::Horizontal, w);
        level->setRange(-960, 120);
        level->setValue(static_cast<int>(std::lround(s.levelDb * 10)));
        level->setToolTip(tr("%1: %2 dB").arg(bus, dbText(s.levelDb)));
        auto *pre = new QToolButton(w);
        pre->setText(QStringLiteral("pre"));
        pre->setCheckable(true);
        pre->setChecked(s.preFader);
        pre->setToolTip(tr("Taken before the track's fader"));
        auto *x = new QToolButton(w);
        x->setText(QStringLiteral("✕"));
        x->setAutoRaise(true);
        x->setToolTip(tr("Remove the send to %1").arg(bus));
        g->addWidget(on);
        g->addWidget(level, 1);
        g->addWidget(pre);
        g->addWidget(x);
        const quint64 track = m_track.id;
        auto push = [this, track, index, on, level, pre, bus = s.bus] {
            m_project->setSend(track, index,
                               MtSend{bus, level->value() / 10.0f, 0.0f, pre->isChecked(), on->isChecked()});
        };
        connect(level, &QSlider::sliderPressed, m_project, &Project::beginLive);
        connect(level, &QSlider::valueChanged, this, [this, level, push] {
            const bool step = !level->isSliderDown();
            if (step)
                m_project->beginLive();
            push();
            if (step)
                m_project->endGesture(QStringLiteral("Mixer"));
        });
        connect(level, &QSlider::sliderReleased, this, [this] { m_project->endGesture(QStringLiteral("Mixer")); });
        for (QAbstractButton *b : std::initializer_list<QAbstractButton *>{on, pre})
            connect(b, &QAbstractButton::clicked, this, [this, push] {
                m_project->beginLive();
                push();
                m_project->endGesture(QStringLiteral("Mixer"));
            });
        connect(x, &QToolButton::clicked, this, [this, track, index] { m_project->removeSend(track, index); });
        return w;
    }

    Project *m_project;
    bool m_isMaster;
    MtTrack m_track;
    QFrame *m_cap;
    QLabel *m_name, *m_level;
    QToolButton *m_mute, *m_solo, *m_addSend = nullptr;
    QSlider *m_pan, *m_fader;
    StripMeter *m_meter;
    QComboBox *m_output;
    QVBoxLayout *m_sendsBox;
    QString m_sendSig;
    QTimer *m_typeTimer = nullptr; // --- hdr
    bool m_afterDouble = false;    // --- hdr
};

MixerPanel::MixerPanel(Project *project, QWidget *parent) : QWidget(parent), m_project(project) {
    setObjectName(QStringLiteral("MixerPanel")); // --- p2-look: the HUD's style sheet finds it
    auto *outer = new QVBoxLayout(this);
    outer->setContentsMargins(0, 0, 0, 0);
    auto *scroll = new QScrollArea(this);
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    auto *inner = new QWidget(scroll);
    m_row = new QHBoxLayout(inner);
    m_row->setContentsMargins(4, 4, 4, 4);
    m_row->setSpacing(4);
    m_row->addStretch(1);
    m_master = new MixerStrip(project, true, inner);
    m_row->addWidget(m_master);
    scroll->setWidget(inner);
    outer->addWidget(scroll);

    connect(project, &Project::changed, this, &MixerPanel::reload);
    connect(project, &Project::loaded, this, &MixerPanel::reload);
    connect(project->session(), &Session::trackLevels, this, [this](const QList<float> &peaks) {
        for (int i = 0; i < peaks.size() && i < m_strips.size(); ++i)
            m_strips[i]->setPeak(peaks[i]);
    });
    connect(project->session(), &Session::levels, this,
            [this](float l, float r) { m_master->setPeak(std::max(l, r)); });
    reload();
}

QWidget *MixerPanel::strip(int row) const { return m_strips.value(row); }
QWidget *MixerPanel::master() const { return m_master; }

void MixerPanel::reload() {
    const QList<MtTrack> ts = m_project->tracks();
    while (m_strips.size() < ts.size()) {
        auto *s = new MixerStrip(m_project, false, m_master->parentWidget());
        m_row->insertWidget(static_cast<int>(m_strips.size()), s);
        m_strips << s;
    }
    while (m_strips.size() > ts.size()) {
        MixerStrip *s = m_strips.takeLast();
        s->hide();
        s->deleteLater();
    }
    for (int i = 0; i < ts.size(); ++i)
        m_strips[i]->setTrack(ts[i], ts);
    m_master->setMaster(m_project->masterDb());
}
