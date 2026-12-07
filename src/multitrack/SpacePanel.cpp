// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.
#include "multitrack/SpacePanel.h"

#include "widgets/Chrome.h" // --- legible: readable
#include "Project.h"
#include "Session.h"
#include "rust/cxx.h"
#include "af2_bridge_cxx/lib.h"

#include <QComboBox>
#include <QDoubleSpinBox>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QMouseEvent>
#include <QPainter>
#include <QVBoxLayout>
#include <QWheelEvent>

#include <cmath>

namespace {
QString qs(const rust::String &s) { return QString::fromUtf8(s.data(), static_cast<qsizetype>(s.size())); }
struct Utf8 {
    QByteArray b;
    explicit Utf8(const QString &s) : b(s.toUtf8()) {}
    operator rust::Str() const { return rust::Str(b.constData(), static_cast<size_t>(b.size())); }
};
} // namespace

SpacePanel::SpacePanel(Project *project, QWidget *parent) : QWidget(parent), m_project(project) {
    setObjectName("SpacePanel");
    m_layout = new QComboBox(this);
    m_layout->setObjectName("SpaceLayout");
    m_layout->addItem(tr("Off (stereo session)"), QString());
    for (const rust::String &l : af2::space_layouts())
        m_layout->addItem(qs(l), qs(l));
    m_monitor = new QComboBox(this);
    m_monitor->setObjectName("SpaceMonitor");
    m_monitor->addItems({tr("Headphones"), tr("Stereo speakers"), tr("Speakers, each on its own output")});
    m_monitor->setToolTip(tr("How the speaker bed is heard"));
    auto apply = [this] {
        if (m_loading)
            return;
        if (m_project->session()->editor().mt_set_space(Utf8(m_layout->currentData().toString()),
                                                        static_cast<uint8_t>(m_monitor->currentIndex())))
            m_project->notifyEdited();
    };
    connect(m_layout, &QComboBox::currentIndexChanged, this, apply);
    connect(m_monitor, &QComboBox::currentIndexChanged, this, apply);
    m_room = new RoomView(project, this);
    m_name = new QLabel(this);
    auto spin = [this](double lo, double hi, double step, const QString &suffix) {
        auto *s = new QDoubleSpinBox(this);
        s->setRange(lo, hi);
        s->setSingleStep(step);
        s->setDecimals(2);
        s->setSuffix(suffix);
        s->setKeyboardTracking(false);
        connect(s, &QDoubleSpinBox::valueChanged, this, [this] { edit(true); });
        return s;
    };
    m_z = spin(-1, 1, 0.05, QString());
    m_z->setObjectName("SpaceHeight");
    m_size = spin(0, 1, 0.05, QString());
    m_width = spin(0, 1, 0.05, QString());
    m_rot = spin(-180, 180, 5, tr("°"));
    m_lfe = spin(0, 1, 0.05, QString());
    m_spread = spin(0, 1, 0.05, QString());
    m_spatialize = spin(0, 1, 0.05, QString());
    m_mode = new QComboBox(this);
    for (const rust::String &m : af2::spatialize_modes())
        m_mode->addItem(qs(m));
    connect(m_mode, &QComboBox::currentIndexChanged, this, [this] { edit(true); });
    auto *top = new QHBoxLayout;
    top->addWidget(new QLabel(tr("Layout"), this));
    top->addWidget(m_layout);
    top->addWidget(new QLabel(tr("Listen on"), this));
    top->addWidget(m_monitor, 1);
    auto *form = new QFormLayout;
    form->addRow(m_name);
    form->addRow(tr("Height:"), m_z);
    form->addRow(tr("Size:"), m_size);
    form->addRow(tr("Width:"), m_width);
    form->addRow(tr("Turn:"), m_rot);
    form->addRow(tr("LFE send:"), m_lfe);
    form->addRow(tr("Spread:"), m_spread);
    form->addRow(tr("Spatialize:"), m_spatialize);
    form->addRow(tr("Mode:"), m_mode);
    auto *mid = new QHBoxLayout;
    mid->addWidget(m_room, 1);
    mid->addLayout(form);
    auto *v = new QVBoxLayout(this);
    v->setContentsMargins(4, 4, 4, 4);
    v->addLayout(top);
    v->addLayout(mid, 1);
    connect(project, &Project::changed, this, &SpacePanel::reload);
    connect(project, &Project::loaded, this, &SpacePanel::reload);
    // Automated spots move with the playhead.
    connect(project->session(), &Session::positionChanged, m_room, qOverload<>(&QWidget::update));
    reload();
}

void SpacePanel::reload() {
    m_loading = true;
    const af2::SpaceInfo s = m_project->session()->editor().mt_space();
    m_layout->setCurrentIndex(std::max(0, m_layout->findData(qs(s.layout))));
    m_monitor->setCurrentIndex(s.monitor);
    m_monitor->setEnabled(!s.layout.empty());
    m_loading = false;
    if (!m_picked) {
        for (const MtTrack &t : m_project->tracks())
            if (m_project->session()->editor().mt_spot(t.id).placed) {
                m_picked = t.id;
                break;
            }
    }
    loadSpot();
    m_room->update();
}

void SpacePanel::pick(quint64 track) {
    m_picked = track;
    loadSpot();
    m_room->update();
}

void SpacePanel::loadSpot() {
    m_loading = true;
    const af2::SpotInfo s = m_project->session()->editor().mt_spot(m_picked);
    QString name;
    for (const MtTrack &t : m_project->tracks())
        if (t.id == m_picked)
            name = t.name;
    m_name->setText(name.isEmpty() ? tr("Pick a track in the room") : tr("<b>%1</b>").arg(name.toHtmlEscaped()));
    for (auto [w, v] : std::initializer_list<std::pair<QDoubleSpinBox *, double>>{
             {m_z, s.z}, {m_size, s.size}, {m_width, s.width}, {m_rot, s.rotation}, {m_lfe, s.lfe}, {m_spread, s.spread},
             {m_spatialize, s.spatialize}}) {
        w->setValue(v);
        w->setEnabled(s.placed);
    }
    m_width->setEnabled(s.placed && s.stereo);
    m_rot->setEnabled(s.placed && s.stereo);
    m_spatialize->setEnabled(s.placed && s.stereo);
    m_mode->setCurrentIndex(s.mode);
    m_mode->setEnabled(s.placed && s.stereo);
    m_loading = false;
}

void SpacePanel::edit(bool final) {
    if (m_loading || !m_picked)
        return;
    af2::Editor &ed = m_project->session()->editor();
    af2::SpotInfo s = ed.mt_spot(m_picked);
    s.z = m_z->value();
    s.size = m_size->value();
    s.width = m_width->value();
    s.rotation = m_rot->value();
    s.lfe = m_lfe->value();
    s.spread = m_spread->value();
    s.spatialize = m_spatialize->value();
    s.mode = static_cast<uint8_t>(m_mode->currentIndex());
    if (!m_gesture) {
        ed.mt_begin_live();
        m_gesture = true;
    }
    ed.mt_set_spot(m_picked, s);
    m_room->update();
    if (final) {
        m_gesture = false;
        if (ed.mt_end_drag("3D position"))
            m_project->notifyEdited();
    }
}

// --- RoomView -------------------------------------------------------------------------

RoomView::RoomView(Project *project, SpacePanel *panel) : QWidget(panel), m_project(project), m_panel(panel) {
    setObjectName("RoomView");
    setMouseTracking(true);
}

QPointF RoomView::toScreen(double x, double y) const {
    const double side = std::min(width(), height()) - 24.0;
    const QPointF c(width() / 2.0, height() / 2.0);
    return {c.x() + x * side / 2, c.y() - y * side / 2};
}

QPointF RoomView::toRoom(QPointF p) const {
    const double side = std::max(1.0, std::min(width(), height()) - 24.0);
    const QPointF c(width() / 2.0, height() / 2.0);
    return {std::clamp((p.x() - c.x()) / (side / 2), -1.0, 1.0), std::clamp(-(p.y() - c.y()) / (side / 2), -1.0, 1.0)};
}

void RoomView::paintEvent(QPaintEvent *) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const QPalette &pal = palette();
    p.fillRect(rect(), pal.color(QPalette::Base));
    af2::Editor &ed = m_project->session()->editor();
    const af2::SpaceInfo info = ed.mt_space();
    const QRectF room(toScreen(-1, 1), toScreen(1, -1));
    p.setPen(QPen(pal.color(QPalette::Mid), 1));
    p.drawRect(room);
    p.drawLine(QPointF(room.center().x(), room.top()), QPointF(room.center().x(), room.bottom()));
    p.drawLine(QPointF(room.left(), room.center().y()), QPointF(room.right(), room.center().y()));
    // --- legible: dim words that read on the room's ground (a theme
    // whose view ground is as dark as its text, as Grey Desktop '95's).
    const QColor dimInk = Chrome::readable(pal.color(QPalette::PlaceholderText), pal.color(QPalette::Base), 0.35);
    const QColor textInk = Chrome::readable(pal.color(QPalette::Text), pal.color(QPalette::Base));
    // --- end legible
    p.setPen(dimInk);
    p.drawText(QRectF(room.left(), room.bottom() + 1, room.width(), 12), Qt::AlignCenter, tr("Back"));
    if (info.layout.empty()) {
        p.drawText(room, Qt::AlignCenter | Qt::TextWordWrap, tr("A stereo session: pick a layout to place its tracks in a room."));
        return;
    }
    // Speakers: squares, raised ones hollow.
    for (const af2::SpeakerPos &s : af2::space_speakers(rust::Str(info.layout.data(), info.layout.size()))) {
        if (!s.placed)
            continue;
        const QPointF c = toScreen(s.x, s.y);
        p.setPen(QPen(textInk, 1)); // --- legible
        p.setBrush(s.z > 0.1f ? Qt::transparent : pal.color(QPalette::Mid));
        p.drawRect(QRectF(c.x() - 6, c.y() - 6, 12, 12));
        p.setPen(dimInk); // --- legible
        p.drawText(QPointF(c.x() + 8, c.y() + 4), qs(s.name));
    }
    // Tracks: the picked one last (on top), kept to the room.
    p.setClipRect(room.adjusted(-10, -10, 10, 10));
    const QList<MtTrack> tracks = m_project->tracks();
    for (int pass = 0; pass < 2; ++pass)
        for (const MtTrack &t : tracks) {
            if ((t.id == m_panel->picked()) != (pass == 1))
                continue;
            const af2::SpotInfo s = ed.mt_spot(t.id);
            if (!s.placed)
                continue;
            const QPointF c = toScreen(s.x, s.y);
            const double r = 6 + 4 * s.z; // higher: bigger
            QColor col = t.color;
            if (t.id != m_panel->picked())
                col.setAlpha(170);
            p.setPen(QPen(t.id == m_panel->picked() ? pal.color(QPalette::Text) : col.darker(140), 1.5));
            p.setBrush(col);
            if (s.stereo) {
                const double a = s.rotation * M_PI / 180.0;
                const double half = s.width * 0.5;
                const QPointF dl(-std::cos(a) * half, std::sin(a) * half);
                const QPointF L = toScreen(s.x + dl.x(), s.y + dl.y()), R = toScreen(s.x - dl.x(), s.y - dl.y());
                p.drawLine(L, R);
                p.drawEllipse(L, 5, 5);
                p.drawEllipse(R, 5, 5);
                QPolygonF diamond({c + QPointF(0, -r), c + QPointF(r, 0), c + QPointF(0, r), c + QPointF(-r, 0)});
                p.drawPolygon(diamond);
            } else {
                p.drawEllipse(c, r, r);
            }
            p.setPen(pal.color(QPalette::Text));
            p.drawText(QPointF(c.x() + r + 3, c.y() - r), t.name);
        }
}

quint64 RoomView::trackAt(QPointF p) const {
    af2::Editor &ed = m_project->session()->editor();
    quint64 best = 0;
    double bestD = 14;
    for (const MtTrack &t : m_project->tracks()) {
        const af2::SpotInfo s = ed.mt_spot(t.id);
        if (!s.placed)
            continue;
        const double d = QLineF(toScreen(s.x, s.y), p).length();
        if (d < bestD || (d <= bestD && t.id == m_panel->picked()))
            bestD = d, best = t.id;
    }
    return best;
}

void RoomView::mousePressEvent(QMouseEvent *e) {
    if (m_project->session()->editor().mt_space().layout.empty())
        return;
    const quint64 t = trackAt(e->position());
    if (!t)
        return;
    m_panel->pick(t);
    m_drag = t;
    m_project->session()->editor().mt_begin_live();
}

void RoomView::mouseMoveEvent(QMouseEvent *e) {
    if (!m_drag) {
        setCursor(trackAt(e->position()) ? Qt::OpenHandCursor : Qt::ArrowCursor);
        return;
    }
    af2::Editor &ed = m_project->session()->editor();
    af2::SpotInfo s = ed.mt_spot(m_drag);
    const QPointF r = toRoom(e->position());
    s.x = r.x();
    s.y = r.y();
    ed.mt_set_spot(m_drag, s);
    update();
}

void RoomView::mouseReleaseEvent(QMouseEvent *) {
    if (!m_drag)
        return;
    m_drag = 0;
    if (m_project->session()->editor().mt_end_drag("Move in 3D"))
        m_project->notifyEdited();
}

void RoomView::wheelEvent(QWheelEvent *e) {
    const quint64 t = trackAt(e->position());
    if (!t) {
        e->ignore();
        return;
    }
    af2::Editor &ed = m_project->session()->editor();
    af2::SpotInfo s = ed.mt_spot(t);
    const double steps = e->angleDelta().y() / 120.0;
    if (e->modifiers() & Qt::ShiftModifier)
        s.rotation = std::clamp(s.rotation + 5 * steps, -180.0, 180.0);
    else
        s.z = std::clamp(s.z + 0.05 * steps, -1.0, 1.0);
    ed.mt_begin_live();
    ed.mt_set_spot(t, s);
    if (ed.mt_end_drag(e->modifiers() & Qt::ShiftModifier ? "Turn in 3D" : "Height"))
        m_project->notifyEdited();
    m_panel->pick(t);
    e->accept();
}
