// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.
// Adapted from AudiForm 2's app/src/inspector.rs (and the spot controls
// of app/src/space.rs), © The Audiform2 contributors, GPL-3.0-or-later.
#include "multitrack/Inspector.h"

#include "Project.h"
#include "Session.h"
#include "dialogs/InstrumentDialog.h"
#include "multitrack/TrackHeaders.h"
#include "widgets/Knob.h"
#include "rust/cxx.h"
#include "af2_bridge_cxx/lib.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QFileDialog>
#include <QFileInfo>
#include <QFrame>
#include <QGridLayout> // --- p2-sess // --- end p2-sess
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QMessageBox>
#include <QPushButton>
#include <QScrollArea>
#include <QSignalBlocker>
#include <QSlider>
#include <QToolButton>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>
#include <optional>

namespace {
QString qs(const rust::String &s) { return QString::fromUtf8(s.data(), static_cast<qsizetype>(s.size())); }
struct Utf8 {
    QByteArray b;
    explicit Utf8(const QString &s) : b(s.toUtf8()) {}
    operator rust::Str() const { return rust::Str(b.constData(), static_cast<size_t>(b.size())); }
};
constexpr int kSteps = 1000;

QString num(double v, int dec, const QString &suffix = {}) { return QString::number(v, 'f', dec) + suffix; }

QLabel *dim(const QString &text, QWidget *parent) {
    auto *l = new QLabel(text, parent);
    l->setWordWrap(true);
    QFont f = l->font();
    f.setPointSizeF(std::max(7.0, f.pointSizeF() - 1));
    l->setFont(f);
    l->setForegroundRole(QPalette::PlaceholderText);
    return l;
}

QFrame *line(QWidget *parent) {
    auto *f = new QFrame(parent);
    f->setFrameShape(QFrame::HLine);
    f->setFrameShadow(QFrame::Sunken);
    return f;
}

// Takes everything out of `l`; the widgets go once their signals are done.
void clear(QLayout *l) {
    while (QLayoutItem *it = l->takeAt(0)) {
        if (QWidget *w = it->widget()) {
            w->hide();
            w->setParent(nullptr); // out of the panel now (findChild); gone once its signal is done
            w->deleteLater();
        } else if (QLayout *sub = it->layout()) {
            clear(sub);
        }
        delete it;
    }
}

std::optional<MtTrack> trackOf(Project *p, quint64 id) {
    for (const MtTrack &t : p->tracks())
        if (t.id == id)
            return t;
    return std::nullopt;
}
} // namespace

// --- Row ---------------------------------------------------------------------------------

double Inspector::Row::at(int p) const {
    const double f = double(p) / kSteps;
    if (log && lo > 0)
        return lo * std::pow(hi / lo, f);
    return lo + (hi - lo) * f;
}

int Inspector::Row::pos(double v) const {
    v = std::clamp(v, lo, hi);
    const double f = log && lo > 0 ? std::log(v / lo) / std::log(hi / lo) : (v - lo) / (hi - lo);
    return static_cast<int>(std::lround(f * kSteps));
}

void Inspector::Row::set(double v) {
    if (!slider->isSliderDown()) {
        const QSignalBlocker block(slider);
        slider->setValue(pos(v));
    }
    value->setText(text(slider->isSliderDown() ? at(slider->value()) : v));
}

// --- Inspector ---------------------------------------------------------------------------

Inspector::Inspector(Project *project, QWidget *parent) : QWidget(parent), m_project(project) {
    setObjectName("Inspector");
    auto *outer = new QVBoxLayout(this);
    outer->setContentsMargins(0, 0, 0, 0);
    auto *scroll = new QScrollArea(this);
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    m_body = new QWidget(scroll);
    m_box = new QVBoxLayout(m_body);
    m_box->setContentsMargins(6, 6, 6, 6);
    m_box->setSpacing(4);
    scroll->setWidget(m_body);
    outer->addWidget(scroll);
    connect(project, &Project::changed, this, &Inspector::refresh);
    connect(project, &Project::loaded, this, &Inspector::refresh);
    connect(project, &Project::historyChanged, this, &Inspector::refresh);
    // --- p2-sess: File Info follows the file in front and the view
    Session *session = project->session();
    connect(session, &Session::currentChanged, this, &Inspector::refresh);
    connect(session, &Session::loaded, this, &Inspector::refresh);
    connect(session, &Session::modeChanged, this, &Inspector::refresh);
    // --- end p2-sess
    rebuild();
}

QString Inspector::signature() const {
    // What decides the panel's shape: values only update in place.
    QStringList s;
    s << QString::number(m_track);
    // --- p2-sess
    if (const Session *ses = m_project->session(); !ses->isMultitrack() && ses->isLoaded())
        s << QStringLiteral("file:%1:%2").arg(ses->currentId()).arg(ses->path());
    // --- end p2-sess
    af2::Editor &ed = m_project->session()->editor();
    s << qs(ed.mt_space().layout);
    if (m_track) {
        const auto t = trackOf(m_project, m_track);
        if (!t)
            return QStringLiteral("gone");
        s << QString::number(t->kind) << t->name;
        for (uint64_t b : ed.mt_route_buses(m_track))
            s << QString::number(b) + ':' + trackOf(m_project, b).value_or(MtTrack{}).name;
        for (const MtSend &x : m_project->sends(m_track))
            s << QStringLiteral("s%1").arg(x.bus);
        const af2::SpotInfo sp = ed.mt_spot(m_track);
        s << QStringLiteral("%1%2%3").arg(sp.placed).arg(sp.stereo).arg(sp.room);
        if (t->isMidi()) {
            const rust::Vec<int32_t> cur = ed.mt_instrument(m_track);
            for (int32_t v : cur)
                s << QString::number(v);
            s << qs(ed.mt_instrument_plugin(m_track));
            const af2::SoundFontInfo sf = ed.mt_soundfont(m_track);
            s << qs(sf.path) << QString::number(sf.bank) << QString::number(sf.program) << qs(sf.error);
        }
        s << QString::number(ed.rack_slots(0, m_track).size());
    } else {
        s << QString::number(ed.rack_slots(1, 0).size());
    }
    return s.join('\x1f');
}

void Inspector::refresh() {
    if (m_gesture)
        return;
    quint64 sel = 0;
    for (const MtTrack &t : m_project->tracks())
        if (t.selected) {
            sel = t.id;
            break;
        }
    m_track = sel;
    // Typing a name: leave the panel be until it is done.
    if (QWidget *f = focusWidget(); f && qobject_cast<QLineEdit *>(f) && isAncestorOf(f))
        return;
    if (signature() != m_sig) {
        rebuild();
        return;
    }
    for (const auto &u : std::as_const(m_updaters))
        u();
}

void Inspector::rebuild() {
    m_updaters.clear();
    m_rows.clear();
    clear(m_box);
    m_sig = signature();
    buildFileInfo(); // --- p2-sess // --- end p2-sess
    if (m_project->hasSession() && m_track && trackOf(m_project, m_track))
        buildTrack();
    else
        buildMaster();
    m_box->addStretch(1);
    for (const auto &u : std::as_const(m_updaters))
        u();
}

Inspector::Row *Inspector::slider(QVBoxLayout *box, const QString &name, double lo, double hi, bool log,
                                  std::function<QString(double)> text, std::function<double()> get,
                                  std::function<void(double)> set, const QString &label, const QString &tip) {
    auto r = std::make_shared<Row>();
    r->lo = lo;
    r->hi = hi;
    r->log = log;
    r->text = std::move(text);
    r->w = new QWidget(m_body);
    auto *h = new QHBoxLayout(r->w);
    h->setContentsMargins(0, 0, 0, 0);
    r->slider = new QSlider(Qt::Horizontal, r->w);
    r->slider->setRange(0, kSteps);
    r->slider->setObjectName(QStringLiteral("Inspector:") + name);
    r->value = new QLabel(r->w);
    r->value->setMinimumWidth(QFontMetrics(r->value->font()).horizontalAdvance(QStringLiteral("-00.0 dB")) + 4);
    auto *n = new QLabel(name, r->w);
    h->addWidget(r->slider, 1);
    h->addWidget(r->value);
    h->addWidget(n);
    if (!tip.isEmpty())
        r->w->setToolTip(tip);
    box->addWidget(r->w);
    m_rows << r;
    QSlider *s = r->slider;
    connect(s, &QSlider::sliderPressed, this, [this] {
        m_gesture = true;
        m_project->beginLive();
    });
    connect(s, &QSlider::valueChanged, this, [this, r, s, set, label](int p) {
        const bool step = !s->isSliderDown();
        if (step)
            m_project->beginLive();
        const double v = r->at(p);
        r->value->setText(r->text(v));
        set(v);
        if (step)
            m_project->endGesture(label);
    });
    connect(s, &QSlider::sliderReleased, this, [this, label] {
        m_gesture = false;
        m_project->endGesture(label);
        refresh();
    });
    m_updaters << [r, get] { r->set(get()); };
    return r.get();
}

QVBoxLayout *Inspector::section(QVBoxLayout *box, const QString &key, const QString &title, bool open) {
    auto *head = new QToolButton(m_body);
    head->setObjectName(QStringLiteral("InspectorSection:") + key);
    head->setText(title);
    head->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    head->setAutoRaise(true);
    head->setCheckable(true);
    const bool shown = m_open.contains(key) || (open && !m_closed.contains(key));
    head->setChecked(shown);
    head->setArrowType(shown ? Qt::DownArrow : Qt::RightArrow);
    auto *body = new QWidget(m_body);
    auto *v = new QVBoxLayout(body);
    v->setContentsMargins(12, 0, 0, 0);
    v->setSpacing(3);
    body->setVisible(shown);
    connect(head, &QToolButton::toggled, this, [this, head, body, key](bool on) {
        head->setArrowType(on ? Qt::DownArrow : Qt::RightArrow);
        body->setVisible(on);
        if (on) {
            m_open.insert(key);
            m_closed.remove(key);
        } else {
            m_open.remove(key);
            m_closed.insert(key);
        }
    });
    box->addWidget(head);
    box->addWidget(body);
    return v;
}

void Inspector::rackLink(int kind) {
    const int n = static_cast<int>(m_project->session()->editor().rack_slots(static_cast<uint8_t>(kind), m_track).size());
    auto *row = new QHBoxLayout;
    auto *l = new QLabel(n == 1 ? tr("Effects rack: 1 effect") : tr("Effects rack: %1 effects").arg(n), m_body);
    l->setObjectName("InspectorRackCount");
    l->setForegroundRole(QPalette::PlaceholderText);
    auto *open = new QPushButton(tr("Open Rack"), m_body);
    open->setObjectName("InspectorOpenRack");
    connect(open, &QPushButton::clicked, this, [this, kind] { Q_EMIT rackRequested(kind); });
    row->addWidget(l, 1);
    row->addWidget(open);
    m_box->addLayout(row);
}

// --- p2-sess: FILE INFO --------------------------------------------------------------------

void Inspector::buildFileInfo() {
    // Upstream's file_info: read-only tags of the open file and what was
    // found in it (markers, chapters), shown in the Waveform view.
    Session *ses = m_project->session();
    if (ses->isMultitrack() || !ses->isLoaded())
        return;
    const QString key = QStringLiteral("%1:%2").arg(ses->currentId()).arg(ses->path());
    if (key != m_infoKey) {
        // Read when the file comes in front, as upstream reads it on opening.
        m_infoKey = key;
        const QByteArray b = ses->path().toUtf8();
        const af2::FileInfoRows info =
            af2::file_info(rust::Str(b.constData(), static_cast<size_t>(b.size())), static_cast<uint32_t>(ses->rate()));
        m_infoRows.clear();
        for (const rust::String &r : info.rows)
            m_infoRows << qs(r);
        m_infoCues = static_cast<int>(info.cues);
        m_infoRanges = static_cast<int>(info.ranges);
        m_infoChapters = static_cast<int>(info.chapters);
    }
    const int found = m_infoCues + m_infoRanges + m_infoChapters;
    if (m_infoRows.size() < 2 && found == 0)
        return;
    QVBoxLayout *v = section(m_box, QStringLiteral("fileinfo"), tr("FILE INFO"), true);
    if (auto *head = m_body->findChild<QToolButton *>(QStringLiteral("InspectorSection:fileinfo"))) {
        // Its heading as the panel's others (MASTER): strong, in the accent.
        QFont f = head->font();
        f.setBold(true);
        head->setFont(f);
        head->setForegroundRole(QPalette::Highlight);
        // A heading, not a button (egui's CollapsingHeader): no box behind it.
        head->setStyleSheet(QStringLiteral("QToolButton { color: palette(highlight); background: transparent; "
                                           "border: none; padding: 1px 0px; }"));
    }
    auto *grid = new QGridLayout;
    grid->setContentsMargins(0, 0, 0, 0);
    grid->setHorizontalSpacing(8);
    grid->setVerticalSpacing(2);
    grid->setColumnStretch(1, 1);
    for (int i = 0; i + 1 < m_infoRows.size(); i += 2) {
        auto *k = dim(m_infoRows[i], m_body);
        k->setWordWrap(false);
        k->setObjectName("InspectorFileInfoLabel");
        auto *val = new QLabel(m_infoRows[i + 1], m_body);
        val->setObjectName("InspectorFileInfoValue");
        val->setWordWrap(true);
        val->setTextInteractionFlags(Qt::TextSelectableByMouse);
        grid->addWidget(k, i / 2, 0, Qt::AlignLeft | Qt::AlignTop);
        grid->addWidget(val, i / 2, 1, Qt::AlignTop);
    }
    v->addLayout(grid);
    if (found > 0) {
        // "1 cue", "3 chapters": upstream's words, as it writes them.
        QStringList parts;
        const struct {
            int n;
            const char *one, *many;
        } kinds[] = {{m_infoCues, "cue", "cues"}, {m_infoRanges, "range", "ranges"}, {m_infoChapters, "chapter", "chapters"}};
        for (const auto &k : kinds)
            if (k.n == 1)
                parts << QStringLiteral("1 %1").arg(QLatin1String(k.one));
            else if (k.n > 1)
                parts << QStringLiteral("%1 %2").arg(k.n).arg(QLatin1String(k.many));
        auto *l = dim(tr("From the file: %1").arg(parts.join(QStringLiteral(", "))), m_body);
        l->setObjectName("InspectorFileInfoFound");
        v->addWidget(l);
    }
    m_box->addWidget(line(m_body));
}
// --- end p2-sess

void Inspector::buildMaster() {
    auto *title = new QLabel(tr("MASTER"), m_body);
    QFont f = title->font();
    f.setBold(true);
    title->setFont(f);
    title->setForegroundRole(QPalette::Highlight);
    m_box->addWidget(title);
    if (!m_project->hasSession()) {
        m_box->addWidget(dim(tr("Select a track to see its settings."), m_body));
        return;
    }
    Project *p = m_project;
    slider(m_box, tr("Master"), -60, 12, false, [](double v) { return num(v, 1, QStringLiteral(" dB")); },
           [p] { return double(p->masterDb()); }, [p](double v) { p->setMasterDb(static_cast<float>(v)); },
           QStringLiteral("Master level"));
    m_box->addWidget(line(m_body));
    rackLink(1);
    m_box->addWidget(dim(tr("Select a track to see its settings."), m_body));
}

void Inspector::buildTrack() {
    Project *p = m_project;
    const quint64 id = m_track;
    const MtTrack t = *trackOf(p, id);
    af2::Editor &ed = p->session()->editor();
    // The kind and the name.
    auto *head = new QHBoxLayout;
    auto *badge = new QLabel(t.kind == 0 ? tr("AUDIO") : t.kind == 1 ? tr("BUS") : QStringLiteral("MIDI"), m_body);
    QFont bf = badge->font();
    bf.setBold(true);
    bf.setPointSizeF(std::max(7.0, bf.pointSizeF() - 1));
    badge->setFont(bf);
    QPalette bp = badge->palette();
    bp.setColor(QPalette::WindowText, t.color);
    badge->setPalette(bp);
    auto *name = new QLineEdit(t.name, m_body);
    name->setObjectName("InspectorName");
    connect(name, &QLineEdit::editingFinished, this, [this, p, id, name] {
        const QString n = name->text().trimmed();
        const auto now = trackOf(p, id);
        if (!n.isEmpty() && now && n != now->name)
            p->renameTrack(id, n);
        QMetaObject::invokeMethod(this, &Inspector::refresh, Qt::QueuedConnection);
    });
    head->addWidget(badge);
    head->addWidget(name, 1);
    m_box->addLayout(head);
    auto *showMaster = new QPushButton(tr("Show Master"), m_body);
    showMaster->setObjectName("InspectorShowMaster");
    connect(showMaster, &QPushButton::clicked, this, [p] { p->selectTrack(-1); });
    auto *sm = new QHBoxLayout;
    sm->addWidget(showMaster);
    sm->addStretch(1);
    m_box->addLayout(sm);

    // Fader and pan.
    auto vol = [p, id] { return double(trackOf(p, id).value_or(MtTrack{}).volumeDb); };
    slider(m_box, tr("Volume"), -60, 12, false, [](double v) { return num(v, 1, QStringLiteral(" dB")); }, vol,
           [p, id](double v) { p->setVolume(id, static_cast<float>(v)); }, QStringLiteral("Track level"));
    const bool space = !ed.mt_space().layout.empty();
    if (!space)
        slider(m_box, tr("Pan"), -100, 100, false, [](double v) { return panText(static_cast<int>(std::lround(v))); },
               [p, id] { return double(trackOf(p, id).value_or(MtTrack{}).pan) * 100; },
               [p, id](double v) { p->setPan(id, static_cast<float>(std::round(v) / 100)); }, QStringLiteral("Track level"));

    // Mono, polarity, solo safe.
    auto *flags = new QHBoxLayout;
    const af2::TrackOptions o = p->trackOptions(id);
    auto flag = [&](const QString &text, int which, bool on, const QString &tip, const char *obj) {
        auto *c = new QCheckBox(text, m_body);
        c->setObjectName(QLatin1String(obj));
        c->setChecked(on);
        if (!tip.isEmpty())
            c->setToolTip(tip);
        connect(c, &QCheckBox::clicked, this, [p, id, which](bool v) { p->setTrackFlag(id, which, v); });
        m_updaters << [c, p, id, which] {
            const af2::TrackOptions now = p->trackOptions(id);
            const QSignalBlocker b(c);
            c->setChecked(which == 0 ? now.mono : which == 1 ? now.polarity : now.solo_safe);
        };
        flags->addWidget(c);
    };
    flag(tr("Mono"), 0, o.mono, tr("Fold left and right together after the effects"), "InspectorMono");
    if (!t.isBus())
        flag(tr("Invert polarity"), 1, o.polarity, {}, "InspectorPolarity");
    flag(tr("Solo safe"), 2, o.solo_safe, tr("Stays heard while other tracks are soloed"), "InspectorSoloSafe");
    flags->addStretch(1);
    m_box->addLayout(flags);

    // Automation mode and output.
    auto *form = new QHBoxLayout;
    auto *autoBox = new QComboBox(m_body);
    autoBox->setObjectName("InspectorAutomation");
    autoBox->addItems({tr("Read"), tr("Write"), tr("Latch"), tr("Touch")});
    connect(autoBox, &QComboBox::activated, this, [p, id](int m) { p->setAutomationMode(id, m); });
    m_updaters << [autoBox, p, id] {
        const QSignalBlocker b(autoBox);
        autoBox->setCurrentIndex(p->trackOptions(id).automation);
    };
    form->addWidget(autoBox);
    form->addWidget(new QLabel(tr("Automation"), m_body));
    form->addStretch(1);
    m_box->addLayout(form);
    auto *outRow = new QHBoxLayout;
    auto *out = new QComboBox(m_body);
    out->setObjectName("InspectorOutput");
    out->addItem(tr("Master"), qint64(-1));
    for (uint64_t b : ed.mt_route_buses(id))
        out->addItem(trackOf(p, b).value_or(MtTrack{}).name, qint64(b));
    connect(out, &QComboBox::activated, this, [p, id, out](int i) { p->setOutput(id, out->itemData(i).toLongLong()); });
    m_updaters << [out, p, id] {
        const QSignalBlocker b(out);
        out->setCurrentIndex(std::max(0, out->findData(trackOf(p, id).value_or(MtTrack{}).output)));
    };
    outRow->addWidget(out);
    outRow->addWidget(new QLabel(tr("Output"), m_body));
    outRow->addStretch(1);
    m_box->addLayout(outRow);

    buildSends(m_box);
    if (space)
        buildSpace(m_box);
    if (t.isMidi())
        buildInstrument(m_box);
    m_box->addWidget(line(m_body));
    rackLink(0);
}

void Inspector::buildSends(QVBoxLayout *box) {
    Project *p = m_project;
    const quint64 id = m_track;
    const QList<MtSend> sends = p->sends(id);
    const rust::Vec<uint64_t> buses = p->session()->editor().mt_route_buses(id);
    QVBoxLayout *v = section(box, QStringLiteral("sends"), tr("Sends (%1)").arg(sends.size()));
    for (int i = 0; i < sends.size(); ++i) {
        const MtSend s = sends[i];
        auto *row = new QHBoxLayout;
        auto *name = new QLabel(m_body);
        bool there = false;
        for (uint64_t b : buses)
            there |= b == s.bus;
        name->setText(there ? trackOf(p, s.bus).value_or(MtTrack{}).name : tr("(missing bus)"));
        auto *level = new QDoubleSpinBox(m_body);
        level->setObjectName(QStringLiteral("InspectorSendLevel%1").arg(i));
        level->setRange(-90, 12);
        level->setSingleStep(0.2);
        level->setDecimals(1);
        level->setSuffix(QStringLiteral(" dB"));
        level->setValue(s.levelDb);
        auto *pan = new QSlider(Qt::Horizontal, m_body);
        pan->setObjectName(QStringLiteral("InspectorSendPan%1").arg(i));
        pan->setRange(-100, 100);
        pan->setValue(static_cast<int>(std::lround(s.pan * 100)));
        pan->setMaximumWidth(70);
        auto *panLabel = new QLabel(panText(pan->value()), m_body);
        panLabel->setMinimumWidth(QFontMetrics(panLabel->font()).horizontalAdvance(QStringLiteral("L100")) + 2);
        pan->setToolTip(tr("Pan"));
        auto *pre = new QCheckBox(tr("Pre"), m_body);
        pre->setChecked(s.preFader);
        auto *on = new QCheckBox(tr("On"), m_body);
        on->setChecked(s.enabled);
        auto *x = new QToolButton(m_body);
        x->setText(QStringLiteral("✕"));
        x->setAutoRaise(true);
        row->addWidget(name, 1);
        row->addWidget(level);
        row->addWidget(pan);
        row->addWidget(panLabel);
        row->addWidget(pre);
        row->addWidget(on);
        row->addWidget(x);
        v->addLayout(row);
        auto push = [p, id, i, level, pan, pre, on, bus = s.bus] {
            p->setSend(id, i, MtSend{bus, static_cast<float>(level->value()), pan->value() / 100.0f, pre->isChecked(),
                                     on->isChecked()});
        };
        auto step = [this, push] {
            m_project->beginLive();
            push();
            m_project->endGesture(QStringLiteral("Routing"));
        };
        connect(level, &QDoubleSpinBox::valueChanged, this, step);
        connect(pre, &QCheckBox::clicked, this, step);
        connect(on, &QCheckBox::clicked, this, step);
        connect(pan, &QSlider::sliderPressed, this, [this] {
            m_gesture = true;
            m_project->beginLive();
        });
        connect(pan, &QSlider::valueChanged, this, [this, pan, panLabel, push](int val) {
            panLabel->setText(panText(val));
            const bool one = !pan->isSliderDown();
            if (one)
                m_project->beginLive();
            push();
            if (one)
                m_project->endGesture(QStringLiteral("Routing"));
        });
        connect(pan, &QSlider::sliderReleased, this, [this] {
            m_gesture = false;
            m_project->endGesture(QStringLiteral("Routing"));
            refresh();
        });
        connect(x, &QToolButton::clicked, this, [p, id, i] { p->removeSend(id, i); });
        m_updaters << [p, id, i, level, pan, panLabel, pre, on] {
            const QList<MtSend> now = p->sends(id);
            if (i >= now.size())
                return;
            const QSignalBlocker b1(level), b2(pan), b3(pre), b4(on);
            if (!level->hasFocus())
                level->setValue(now[i].levelDb);
            if (!pan->isSliderDown())
                pan->setValue(static_cast<int>(std::lround(now[i].pan * 100)));
            panLabel->setText(panText(pan->value()));
            pre->setChecked(now[i].preFader);
            on->setChecked(now[i].enabled);
        };
    }
    if (buses.empty()) {
        v->addWidget(dim(tr("Add a bus track to send to it."), m_body));
        return;
    }
    auto *add = new QToolButton(m_body);
    add->setObjectName("InspectorAddSend");
    add->setText(tr("➕ Add Send"));
    add->setPopupMode(QToolButton::InstantPopup);
    auto *menu = new QMenu(add);
    for (uint64_t b : buses)
        menu->addAction(trackOf(p, b).value_or(MtTrack{}).name, this, [p, id, b] { p->addSend(id, b); });
    add->setMenu(menu);
    auto *row = new QHBoxLayout;
    row->addWidget(add);
    row->addStretch(1);
    v->addLayout(row);
}

void Inspector::buildSpace(QVBoxLayout *box) {
    // upstream space.rs spot_controls: one undo step per gesture.
    Project *p = m_project;
    const quint64 id = m_track;
    af2::Editor &ed = p->session()->editor();
    QVBoxLayout *v = section(box, QStringLiteral("space"), tr("3D position (%1)").arg(qs(ed.mt_space().layout)));
    const af2::SpotInfo sp = ed.mt_spot(id);
    const auto t = trackOf(p, id);
    if (t && t->isBus()) {
        auto *room = new QCheckBox(tr("3D Bus"), m_body);
        room->setObjectName("Inspector3DBus");
        room->setChecked(sp.room);
        room->setToolTip(tr("What feeds this bus is placed in the room; its effects run on every speaker, and its "
                            "speaker bed goes on to the master's. A plain stereo bus outside 3D Space."));
        connect(room, &QCheckBox::clicked, this, [p, id](bool on) {
            if (p->session()->editor().mt_set_room_bus(id, on))
                p->notifyEdited();
        });
        v->addWidget(room);
        if (sp.room) {
            v->addWidget(dim(tr("A 3D Bus is not placed itself: its inputs are."), m_body));
            return;
        }
    }
    auto get = [p, id] { return p->session()->editor().mt_spot(id); };
    auto put = [p, id](const std::function<void(af2::SpotInfo &)> &f) {
        af2::Editor &e = p->session()->editor();
        af2::SpotInfo s = e.mt_spot(id);
        f(s);
        e.mt_set_spot(id, s);
        p->notifyLive();
    };
    const QString label = QStringLiteral("3D position");
    auto pct = [](double v) { return num(v, 0, QStringLiteral("%")); };
    auto two = [](double v) { return num(v, 2); };
    slider(v, tr("Height"), -100, 100, false, pct, [get] { return get().z * 100; },
           [put](double x) { put([x](af2::SpotInfo &s) { s.z = x / 100; }); }, label,
           tr("Ear level 0, ceiling 100%, below ear level down to -100%"));
    slider(v, tr("Size"), 0, 1, false, two, [get] { return get().size; },
           [put](double x) { put([x](af2::SpotInfo &s) { s.size = x; }); }, label, tr("0 is a point; 1 fills the room"));
    slider(v, tr("Spread"), 0, 1, false, two, [get] { return get().spread; },
           [put](double x) { put([x](af2::SpotInfo &s) { s.spread = x; }); }, label,
           tr("How much is spread through the room as a diffuse field"));
    if (sp.stereo) {
        slider(v, tr("Width"), 0, 1, false, two, [get] { return get().width; },
               [put](double x) { put([x](af2::SpotInfo &s) { s.width = x; }); }, label,
               tr("How far each side sits from the spot"));
        slider(v, tr("Rotation"), -180, 180, false, [](double x) { return num(x, 0, QStringLiteral("°")); },
               [get] { return get().rotation; }, [put](double x) { put([x](af2::SpotInfo &s) { s.rotation = x; }); },
               label, tr("Turns the pair, clockwise seen from above (90 puts the left side in front)"));
        slider(v, tr("Spatialize"), 0, 1, false, two, [get] { return get().spatialize; },
               [put](double x) { put([x](af2::SpotInfo &s) { s.spatialize = x; }); }, label,
               tr("How much of the pair opens out into the room"));
        auto *mode = new QComboBox(m_body);
        mode->setObjectName("InspectorMethod");
        for (const rust::String &m : af2::spatialize_modes())
            mode->addItem(qs(m));
        connect(mode, &QComboBox::activated, this, [p, id](int m) {
            af2::Editor &e = p->session()->editor();
            af2::SpotInfo s = e.mt_spot(id);
            s.mode = static_cast<uint8_t>(m);
            e.mt_begin_live();
            e.mt_set_spot(id, s);
            if (e.mt_end_drag("Spatialize method"))
                p->notifyEdited();
        });
        m_updaters << [mode, get] {
            const QSignalBlocker b(mode);
            mode->setCurrentIndex(get().mode);
        };
        auto *mr = new QHBoxLayout;
        mr->addWidget(mode);
        mr->addWidget(new QLabel(tr("Method"), m_body));
        mr->addStretch(1);
        v->addLayout(mr);
    }
    // The LFE send in dB; the far left is off.
    slider(v, tr("LFE send"), -60, 0, false, [](double x) { return num(x, 1, QStringLiteral(" dB")); },
           [get] {
               const double l = get().lfe;
               return l > 0 ? std::max(-60.0, 20 * std::log10(l)) : -60.0;
           },
           [put](double db) { put([db](af2::SpotInfo &s) { s.lfe = db <= -59.95 ? 0.0 : std::pow(10.0, db / 20); }); },
           label, tr("Also feeds the low-frequency channel (low-passed at 120 Hz). Far left is off"));
    slider(v, tr("Left / right"), -1, 1, false, two, [get] { return get().x; },
           [put](double x) { put([x](af2::SpotInfo &s) { s.x = x; }); }, label);
    slider(v, tr("Back / front"), -1, 1, false, two, [get] { return get().y; },
           [put](double x) { put([x](af2::SpotInfo &s) { s.y = x; }); }, label);
    auto *front = new QPushButton(tr("Back to Front Center"), m_body);
    front->setToolTip(tr("Front centre at ear level"));
    connect(front, &QPushButton::clicked, this, [p, id] {
        af2::Editor &e = p->session()->editor();
        af2::SpotInfo s = e.mt_spot(id);
        s.x = 0;
        s.y = 1;
        s.z = 0;
        e.mt_begin_live();
        e.mt_set_spot(id, s);
        if (e.mt_end_drag("3D position"))
            p->notifyEdited();
    });
    auto *fr = new QHBoxLayout;
    fr->addWidget(front);
    fr->addStretch(1);
    v->addLayout(fr);
}

void Inspector::buildInstrument(QVBoxLayout *box) {
    Project *p = m_project;
    const quint64 id = m_track;
    af2::Editor &ed = p->session()->editor();
    const QString plug = qs(ed.mt_instrument_plugin(id));
    const af2::SoundFontInfo sf = ed.mt_soundfont(id);
    const rust::Vec<int32_t> cur = ed.mt_instrument(id);
    const int kit = !plug.isEmpty() || sf.on || cur.size() != 2 ? -1 : cur[1];
    // The same control as the track header's: the name opens the
    // instrument's settings, the arrow its menu.
    QString shown;
    QString tip;
    if (!plug.isEmpty()) {
        shown = qs(af2::fx_name(Utf8(plug)));
        tip = tr("%1: click to open its window").arg(shown);
    } else if (sf.on) {
        shown = sf.preset_name.empty() ? QFileInfo(qs(sf.path)).completeBaseName() : qs(sf.preset_name);
        tip = tr("SoundFont: click for its presets");
    } else if (kit >= 0) {
        const auto kits = af2::drum_kits();
        shown = size_t(kit) < kits.size() ? tr("Drums: %1").arg(qs(kits[kit])) : tr("Drums");
        tip = tr("The kit, and each piece's kit, level and tuning");
    } else {
        const auto models = af2::synth_models();
        shown = cur.size() == 2 && cur[0] >= 0 && size_t(cur[0]) < models.size() ? qs(models[cur[0]]) : tr("Built-in Synth");
        tip = tr("Built-in Synth: click for its settings");
    }
    auto *row = new QHBoxLayout;
    row->addWidget(new QLabel(tr("Instrument"), m_body));
    auto *name = new QPushButton(shown, m_body);
    name->setObjectName("InspectorInstrument");
    name->setToolTip(tip);
    name->setStyleSheet(QStringLiteral("text-align: left;"));
    auto *arrow = new QToolButton(m_body);
    arrow->setObjectName("InspectorInstrumentMenu");
    arrow->setText(QStringLiteral("▾"));
    arrow->setToolTip(tr("Pick the instrument"));
    row->addWidget(name, 1);
    row->addWidget(arrow);
    box->addLayout(row);
    connect(arrow, &QToolButton::clicked, this, [this, p, id, arrow] {
        // The track menu's Instrument submenu (TrackHeader::fillMenu).
        const auto t = trackOf(p, id);
        if (!t)
            return;
        QMenu full;
        int row = 0;
        for (const MtTrack &x : p->tracks()) {
            if (x.id == id)
                break;
            ++row;
        }
        TrackHeader::fillMenu(full, p, *t, row, this);
        for (QAction *a : full.actions())
            if (a->menu() && a->text() == QObject::tr("Instrument")) {
                a->menu()->exec(arrow->mapToGlobal(QPoint(0, arrow->height())));
                break;
            }
    });
    const bool showSf = sf.on && plug.isEmpty();
    connect(name, &QPushButton::clicked, this, [this, p, id, plug, showSf, name] {
        if (showSf) {
            // A SoundFont's presets drop down under its name.
            QMenu menu;
            QMenu *bank = nullptr;
            int lastBank = -1;
            const af2::SoundFontInfo now = p->session()->editor().mt_soundfont(id);
            for (const af2::SoundFontPreset &pr : p->session()->editor().mt_soundfont_presets(id)) {
                if (pr.bank != lastBank) {
                    lastBank = pr.bank;
                    bank = menu.addMenu(pr.bank == 128 ? tr("Bank 128 (drums)") : tr("Bank %1").arg(pr.bank));
                }
                const QString text = QStringLiteral("%1 %2").arg(pr.program, 3, 10, QLatin1Char('0')).arg(qs(pr.name));
                QAction *a = bank->addAction(text, this, [p, id, b = pr.bank, pg = pr.program, n = qs(pr.name)] {
                    if (p->session()->editor().mt_set_soundfont_preset(id, b, pg, Utf8(n)))
                        p->notifyEdited();
                });
                a->setCheckable(true);
                a->setChecked(pr.bank == now.bank && pr.program == now.program);
            }
            menu.addSeparator();
            menu.addAction(tr("Another SoundFont..."), this, [this, p, id] {
                const QString f = QFileDialog::getOpenFileName(this, tr("SoundFont"), {}, QStringLiteral("SoundFont (*.sf2)"));
                if (f.isEmpty())
                    return;
                const QString err = qs(p->session()->editor().mt_set_soundfont(id, Utf8(f)));
                if (!err.isEmpty())
                    QMessageBox::warning(this, tr("SoundFont"), err);
                else
                    p->notifyEdited();
            });
            menu.exec(name->mapToGlobal(QPoint(0, name->height())));
            return;
        }
        if (!plug.isEmpty()) {
            TrackHeader::openInstrumentWindow(p, id, trackOf(p, id).value_or(MtTrack{}).name);
            return;
        }
        InstrumentDialog dlg(p, id, this);
        dlg.exec();
    });
    // AF2 Drums: the kit's pieces, mix and match, in its window.
    if (kit >= 0) {
        auto *drums = new QPushButton(tr("Open AF2 Drums"), m_body);
        drums->setObjectName("InspectorOpenDrums");
        drums->setToolTip(tr("The kit, and each piece's kit, level and tuning"));
        connect(drums, &QPushButton::clicked, this, [this, p, id] {
            InstrumentDialog dlg(p, id, this);
            dlg.exec();
        });
        auto *dr = new QHBoxLayout;
        dr->addWidget(drums);
        dr->addStretch(1);
        box->addLayout(dr);
    }
    if (showSf) {
        // Its file, preset and level.
        auto *fr = new QHBoxLayout;
        auto *file = new QLabel(QStringLiteral("<b>%1</b>").arg(QFileInfo(qs(sf.path)).fileName().toHtmlEscaped()), m_body);
        file->setToolTip(qs(sf.path));
        auto *change = new QPushButton(tr("Change File…"), m_body);
        connect(change, &QPushButton::clicked, this, [this, p, id] {
            const QString f = QFileDialog::getOpenFileName(this, tr("SoundFont"), {}, QStringLiteral("SoundFont (*.sf2)"));
            if (f.isEmpty())
                return;
            const QString err = qs(p->session()->editor().mt_set_soundfont(id, Utf8(f)));
            if (!err.isEmpty())
                QMessageBox::warning(this, tr("SoundFont"), err);
            else
                p->notifyEdited();
        });
        fr->addWidget(file, 1);
        fr->addWidget(change);
        box->addLayout(fr);
        if (!sf.error.empty())
            box->addWidget(dim(tr("Silent: %1").arg(qs(sf.error)), m_body));
        else
            box->addWidget(new QLabel(QStringLiteral("%1:%2 %3")
                                          .arg(sf.bank, 3, 10, QLatin1Char('0'))
                                          .arg(sf.program, 3, 10, QLatin1Char('0'))
                                          .arg(qs(sf.preset_name)),
                                      m_body));
        slider(box, tr("Level"), -40, 12, false, [](double v) { return num(v, 1, QStringLiteral(" dB")); },
               [p, id] { return double(p->session()->editor().mt_soundfont(id).gain_db); },
               [p, id](double v) {
                   p->session()->editor().mt_set_soundfont_gain(id, static_cast<float>(v));
                   p->notifyLive();
               },
               QStringLiteral("Instrument level"));
    }
    if (plug.isEmpty() && !sf.on && kit < 0)
        buildSynth(box);
}

void Inspector::buildSynth(QVBoxLayout *box) {
    Project *p = m_project;
    const quint64 id = m_track;
    QVBoxLayout *v = section(box, QStringLiteral("synth"), tr("Instrument (built-in synth)"));
    auto get = [p, id](const char *key) {
        return [p, id, key] { return qs(p->session()->editor().mt_synth_get(id, key)).toDouble(); };
    };
    auto set = [p, id](const char *key) {
        return [p, id, key](double x) {
            p->session()->editor().mt_synth_set(id, key, Utf8(QString::number(x, 'g', 6)));
            p->notifyLive();
        };
    };
    // The wave: four of the synth's.
    auto *waves = new QHBoxLayout;
    const QStringList names = {QStringLiteral("Sine"), QStringLiteral("Triangle"), QStringLiteral("Saw"), QStringLiteral("Square")};
    const QStringList shown = {tr("Sine"), tr("Triangle"), tr("Saw"), tr("Square")};
    QList<QToolButton *> keys;
    for (int i = 0; i < names.size(); ++i) {
        auto *b = new QToolButton(m_body);
        b->setObjectName(QStringLiteral("InspectorWave") + names[i]);
        b->setText(shown[i]);
        b->setCheckable(true);
        keys << b;
        waves->addWidget(b);
        connect(b, &QToolButton::clicked, this, [p, id, w = names[i]] {
            af2::Editor &e = p->session()->editor();
            e.mt_begin_live();
            e.mt_synth_set(id, "wave", Utf8(w));
            if (e.mt_end_drag("Instrument"))
                p->notifyEdited();
        });
    }
    waves->addStretch(1);
    v->addLayout(waves);
    m_updaters << [p, id, keys, names] {
        const QString w = qs(p->session()->editor().mt_synth_get(id, "wave"));
        for (int i = 0; i < keys.size(); ++i) {
            const QSignalBlocker b(keys[i]);
            keys[i]->setChecked(names[i] == w);
        }
    };
    const QString label = QStringLiteral("Instrument");
    auto secs = [](double x) { return num(x, x < 0.1 ? 3 : 2, QStringLiteral(" s")); };
    auto two = [](double x) { return num(x, 2); };
    slider(v, tr("Detune"), 0, 50, false, [](double x) { return num(x, 1, QStringLiteral(" ct")); }, get("o2fine"),
           set("o2fine"), label);
    slider(v, tr("Attack"), 0.001, 2, true, secs, get("aa"), set("aa"), label);
    slider(v, tr("Decay"), 0.01, 4, true, secs, get("ad"), set("ad"), label);
    slider(v, tr("Sustain"), 0, 1, false, two, get("as"), set("as"), label);
    slider(v, tr("Release"), 0.01, 6, true, secs, get("ar"), set("ar"), label);
    slider(v, tr("Cutoff"), 40, 18000, true, [](double x) { return num(x, 0, QStringLiteral(" Hz")); }, get("cut"),
           set("cut"), label);
    slider(v, tr("Resonance"), 0, 1, false, two, get("res"), set("res"), label);
    slider(v, tr("Level"), -40, 6, false, [](double x) { return num(x, 1, QStringLiteral(" dB")); }, get("gain"),
           set("gain"), label);
}
