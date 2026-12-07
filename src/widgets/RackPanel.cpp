// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.
// The panel's layout follows AudiForm 2's app/src/rack.rs (panel, slots,
// rack_controls, presets_row), © The Audiform2 contributors,
// GPL-3.0-or-later.
#include "widgets/RackPanel.h"

#include <QButtonGroup>
#include <QDir>
#include <QFile>
#include <QFrame>
#include <QHBoxLayout>
#include <QHelpEvent>
#include <QInputDialog>
#include <QLabel>
#include <QMenu>
#include <QMessageBox>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPushButton>
#include <QRegularExpression>
#include <QApplication>
#include <QScrollArea>
#include <QSignalBlocker>
#include <QSlider>
#include <QStandardPaths>
#include <QToolButton>
#include <QToolTip>
#include <QFileInfo>
#include <QMainWindow>
#include <QStatusBar>
#include <QTimer>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>

#include "Project.h"
#include "Session.h"
#include "Theme.h"
#include "dialogs/EffectDialog.h"
#include "dialogs/InstrumentDialog.h"
#include "dialogs/PluginControlsDialog.h"
#include "fx/EffectMenu.h"
#include "widgets/Chrome.h"
#include "widgets/Knob.h"

namespace {
QString qs(const rust::String &s) { return QString::fromUtf8(s.data(), static_cast<qsizetype>(s.size())); }
rust::Str rs(const QByteArray &b) { return rust::Str(b.constData(), static_cast<size_t>(b.size())); }

QString presetsDir() {
    return QStandardPaths::writableLocation(QStandardPaths::AppDataLocation) + "/rack-presets";
}

QStringList savedPresets() {
    QStringList out;
    for (const QString &f : QDir(presetsDir()).entryList({"*.json"}, QDir::Files, QDir::Name))
        out << QFileInfo(f).completeBaseName();
    return out;
}

QColor dimColor(const QPalette &p) { return p.color(QPalette::PlaceholderText); }
QColor faint(const QColor &c, int alpha) {
    QColor k = c;
    k.setAlpha(alpha);
    return k;
}

// Upstream's power switch: an open ring with the bar through its gap.
void drawPower(QPainter &p, const QRectF &r, const QColor &col) {
    const QPointF c = r.center();
    const double rad = std::min(r.width(), r.height()) * 0.32;
    p.save();
    p.setRenderHint(QPainter::Antialiasing);
    p.setPen(QPen(col, 1.6, Qt::SolidLine, Qt::RoundCap));
    p.setBrush(Qt::NoBrush);
    const QRectF ring(c.x() - rad, c.y() - rad, 2 * rad, 2 * rad);
    // From just right of the top, round the bottom, to just left of it.
    p.drawArc(ring, static_cast<int>((90 - 34) * 16), static_cast<int>(-(360 - 68) * 16));
    p.drawLine(QPointF(c.x(), c.y() - rad - 1.5), QPointF(c.x(), c.y() - rad * 0.15));
    p.restore();
}

constexpr int kNumW = 20, kPowW = 22, kArrowW = 22;
constexpr int kDragPx = 4;
constexpr double kFallDbPerSec = 24.0;
} // namespace

// ---------------------------------------------------------------- RackMeter

RackMeter::RackMeter(bool scale, QWidget *parent) : QWidget(parent), m_scale(scale) {
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    m_since.start();
}

void RackMeter::setLevel(float linear) {
    const double fresh = 20.0 * std::log10(std::max(linear, 1e-9f));
    const double fallen = m_db - m_since.restart() / 1000.0 * kFallDbPerSec;
    const float db = static_cast<float>(std::max(fresh, fallen));
    if (std::abs(db - m_db) > 0.05f && (db > -60 || m_db > -60)) {
        m_db = db;
        update();
    }
    m_db = db;
}

void RackMeter::paintEvent(QPaintEvent *) {
    QPainter p(this);
    const QPalette &pal = palette();
    const QRect bar(0, 0, width() - 1, 10);
    p.fillRect(bar, pal.color(QPalette::Base));
    p.setPen(pal.color(QPalette::Mid));
    p.drawRect(bar);
    const double f = std::clamp((m_db + 48.0) / 48.0, 0.0, 1.0);
    if (f > 0) {
        const Theme::Colors &tc = Theme::instance()->colors();
        const QColor col = m_db > -0.1f ? tc.meterHigh : m_db > -12.0f ? tc.meterMid : tc.meterLow;
        p.fillRect(QRectF(1, 1, (bar.width() - 1) * f, bar.height() - 1), col);
    }
    if (!m_scale)
        return;
    QFont small = font();
    small.setPointSizeF(std::max(6.0, small.pointSizeF() * 0.72));
    p.setFont(small);
    for (int d : {-48, -36, -24, -12, 0}) {
        const int x = static_cast<int>(bar.left() + bar.width() * (d + 48) / 48.0);
        p.setPen(faint(dimColor(pal), 160));
        p.drawLine(x, bar.bottom() + 1, x, bar.bottom() + 3);
        p.setPen(dimColor(pal));
        const QString label = d == -48 ? QStringLiteral("dB") : QString::number(d);
        const int w = p.fontMetrics().horizontalAdvance(label);
        const int lx = d == 0 ? x - w : d == -48 ? x : x - w / 2;
        p.drawText(QRect(lx, bar.bottom() + 3, w + 1, height() - bar.bottom() - 3), Qt::AlignLeft | Qt::AlignTop,
                   label);
    }
}

// ---------------------------------------------------------------- RackSlots

RackSlots::RackSlots(QWidget *parent) : QWidget(parent) {
    setMouseTracking(true);
    setObjectName("RackSlots");
    m_rows.resize(kRows);
}

void RackSlots::setRows(const QVector<Row> &rows) {
    m_rows = rows;
    m_rows.resize(kRows);
    update();
}

void RackSlots::setSelectedRow(int row) {
    m_selected = row;
    update();
}

int RackSlots::rowAt(const QPoint &p) const {
    const int r = p.y() / kRowH;
    return p.y() >= 0 && r < kRows ? r : -1;
}

RackSlots::Cell RackSlots::cellAt(const QPoint &p) const {
    if (rowAt(p) < 0 || p.x() < 0 || p.x() >= width())
        return None;
    if (p.x() < kNumW)
        return Number;
    if (p.x() < kNumW + kPowW)
        return Power;
    if (p.x() >= width() - kArrowW)
        return Arrow;
    return Name;
}

void RackSlots::paintEvent(QPaintEvent *) {
    QPainter p(this);
    const QPalette &pal = palette();
    // --- legible: a "background: transparent" style sheet over the panel
    // leaves its grounds transparent black; the rows tint from the
    // theme's own (black over a light theme reads as grey bands).
    QColor raised = pal.color(QPalette::Button);
    if (raised.alpha() == 0)
        raised = QApplication::palette().color(QPalette::Button);
    const QColor border = pal.color(QPalette::Mid);
    // --- end legible
    const QColor accent = pal.color(QPalette::Highlight), text = pal.color(QPalette::WindowText);
    const QColor dim = dimColor(pal);
    const int w = width() - 1;
    QFont small = font();
    small.setPointSizeF(small.pointSizeF() * 0.85);
    const int dropRow = m_dragging ? rowAt(m_dragPos) : -1;
    for (int r = 0; r < kRows; ++r) {
        const Row &row = m_rows[r];
        const QRect rect(0, r * kRowH, w, kRowH);
        p.fillRect(rect, r == m_selected ? faint(accent, 40) : faint(raised, r % 2 ? 110 : 55));
        p.setPen(faint(border, 90));
        p.drawLine(rect.bottomLeft(), rect.bottomRight());
        p.setPen(faint(border, 120));
        p.drawLine(kNumW, rect.top(), kNumW, rect.bottom());
        p.drawLine(kNumW + kPowW, rect.top(), kNumW + kPowW, rect.bottom());
        p.drawLine(w - kArrowW, rect.top(), w - kArrowW, rect.bottom());
        p.setFont(small);
        p.setPen(dim);
        p.drawText(QRect(0, rect.top(), kNumW, kRowH), Qt::AlignCenter, QString::number(r + 1));
        const bool hot = r == m_hoverRow;
        const QRectF pow(kNumW + 2, rect.top() + 2, kPowW - 4, kRowH - 4);
        if (row.slot >= 0)
            drawPower(p, pow, !row.bypass ? accent : hot && m_hoverCell == Power ? text : dim);
        else
            drawPower(p, pow.adjusted(1, 1, -1, -1), faint(dim, 140));
        if (row.slot >= 0) {
            p.setFont(font());
            p.setPen(row.bypass ? dim : text);
            const QRect nameR(kNumW + kPowW + 6, rect.top(), w - kArrowW - 4 - (kNumW + kPowW + 6), kRowH);
            p.drawText(nameR, Qt::AlignLeft | Qt::AlignVCenter,
                       p.fontMetrics().elidedText(row.name, Qt::ElideRight, nameR.width()));
        }
        // The arrow: drawn, so it keeps exactly the cell's size.
        const QPointF m(w - kArrowW / 2.0, rect.center().y() + 0.5);
        QPainterPath tri;
        tri.moveTo(m + QPointF(-2.5, -4.5));
        tri.lineTo(m + QPointF(3.5, 0));
        tri.lineTo(m + QPointF(-2.5, 4.5));
        tri.closeSubpath();
        p.save();
        p.setRenderHint(QPainter::Antialiasing);
        p.fillPath(tri, hot && m_hoverCell == Arrow ? accent : text);
        p.restore();
        if (r == dropRow && m_pressRow >= 0 && r != m_pressRow) {
            p.setPen(QPen(accent, 2));
            p.drawLine(rect.topLeft(), rect.topRight());
        }
    }
    p.setPen(border);
    p.setBrush(Qt::NoBrush);
    p.drawRect(0, 0, w, kRows * kRowH);
    // The name carried by a drag follows the pointer.
    if (m_dragging && m_pressRow >= 0) {
        const QString name = m_rows[m_pressRow].name;
        const QRect g(m_dragPos + QPoint(8, -10), QSize(std::min(width() - 20, 180), 20));
        p.setRenderHint(QPainter::Antialiasing);
        p.setPen(accent);
        p.setBrush(faint(pal.color(QPalette::Window), 230));
        p.drawRoundedRect(g, 3, 3);
        p.setPen(text);
        p.drawText(g.adjusted(6, 0, -4, 0), Qt::AlignLeft | Qt::AlignVCenter, name);
    }
}

void RackSlots::mousePressEvent(QMouseEvent *e) {
    const QPoint pos = e->position().toPoint();
    const int r = rowAt(pos);
    if (r < 0)
        return;
    const Row &row = m_rows[r];
    const Cell cell = cellAt(pos);
    if (e->button() == Qt::RightButton) {
        if (row.slot >= 0) {
            setSelectedRow(r);
            Q_EMIT contextRequested(row.slot, e->globalPosition().toPoint());
        }
        return;
    }
    if (e->button() != Qt::LeftButton)
        return;
    if (cell == Power) {
        if (row.slot >= 0)
            Q_EMIT powerClicked(row.slot);
        return;
    }
    if (cell == Arrow) {
        setSelectedRow(r);
        Q_EMIT menuRequested(r, mapToGlobal(QPoint(width(), r * kRowH)));
        return;
    }
    setSelectedRow(r);
    m_pressRow = row.slot >= 0 ? r : -1;
    m_pressPos = pos;
}

void RackSlots::mouseMoveEvent(QMouseEvent *e) {
    const QPoint pos = e->position().toPoint();
    if (m_pressRow >= 0 && (e->buttons() & Qt::LeftButton)) {
        if (!m_dragging && (pos - m_pressPos).manhattanLength() > kDragPx)
            m_dragging = true;
        if (m_dragging) {
            m_dragPos = pos;
            setCursor(Qt::ClosedHandCursor);
            update();
        }
        return;
    }
    const int r = rowAt(pos);
    const Cell c = cellAt(pos);
    if (r != m_hoverRow || c != m_hoverCell) {
        m_hoverRow = r;
        m_hoverCell = c;
        update();
    }
}

void RackSlots::mouseReleaseEvent(QMouseEvent *e) {
    if (m_dragging) {
        const int to = rowAt(e->position().toPoint());
        const int slot = m_rows.value(m_pressRow).slot;
        m_dragging = false;
        unsetCursor();
        if (to >= 0 && to != m_pressRow && slot >= 0) {
            setSelectedRow(to);
            Q_EMIT moveRequested(slot, to);
        }
        update();
    }
    m_pressRow = -1;
}

void RackSlots::mouseDoubleClickEvent(QMouseEvent *e) {
    const QPoint pos = e->position().toPoint();
    const int r = rowAt(pos);
    const Cell c = cellAt(pos);
    if (r >= 0 && m_rows[r].slot >= 0 && (c == Name || c == Number))
        Q_EMIT openRequested(m_rows[r].slot);
}

void RackSlots::leaveEvent(QEvent *) {
    m_hoverRow = -1;
    m_hoverCell = None;
    update();
}

bool RackSlots::event(QEvent *e) {
    if (e->type() == QEvent::ToolTip) {
        auto *h = static_cast<QHelpEvent *>(e);
        const int r = rowAt(h->pos());
        const bool filled = r >= 0 && m_rows[r].slot >= 0;
        QString tip;
        switch (cellAt(h->pos())) {
        case Power:
            tip = filled ? tr("On or bypassed") : QString();
            break;
        case Arrow:
            tip = filled ? tr("Effect menu") : tr("Add an effect here");
            break;
        case Name:
            tip = filled ? tr("Double-click to open its window (a plug-in's own). Right-click for power and more. "
                              "Drag to another row to move it.")
                         : tr("Add an effect here with the arrow");
            break;
        default:
            break;
        }
        if (tip.isEmpty())
            QToolTip::hideText();
        else
            QToolTip::showText(h->globalPos(), tip, this);
        return true;
    }
    return QWidget::event(e);
}

// ---------------------------------------------------------------- RackPanel

RackPanel::RackPanel(Session *session, Project *project, QWidget *parent)
    : QWidget(parent), m_session(session), m_project(project) {
    auto *v = new QVBoxLayout(this);
    v->setContentsMargins(6, 6, 6, 6);
    v->setSpacing(4);

    // Clip Effects / Track Effects / Master (the Multitrack).
    m_tabs = new QWidget(this);
    auto *th = new QHBoxLayout(m_tabs);
    th->setContentsMargins(0, 0, 0, 0);
    th->setSpacing(0);
    m_tabGroup = new QButtonGroup(this);
    th->addStretch(1);
    const struct {
        int kind;
        const char *text;
        const char *tip;
    } tabs[] = {{2, QT_TR_NOOP("Clip Effects"), QT_TR_NOOP("The selected clip's own effects, before its track's")},
                {0, QT_TR_NOOP("Track Effects"), QT_TR_NOOP("The selected track's effects")},
                {1, QT_TR_NOOP("Master"), QT_TR_NOOP("The master's effects, on the whole mix")}};
    for (const auto &t : tabs) {
        auto *b = new QToolButton(m_tabs);
        b->setObjectName("RackTab");
        b->setText(tr(t.text));
        b->setToolTip(tr(t.tip));
        b->setCheckable(true);
        m_tabGroup->addButton(b, t.kind);
        th->addWidget(b);
    }
    th->addStretch(1);
    v->addWidget(m_tabs);
    connect(m_tabGroup, &QButtonGroup::idClicked, this, [this](int k) { setTarget(k); });

    m_empty = new QLabel(this);
    m_empty->setObjectName("Hint");
    m_empty->setWordWrap(true);
    m_empty->setAlignment(Qt::AlignLeft | Qt::AlignTop);
    v->addWidget(m_empty);

    m_body = new QWidget(this);
    auto *b = new QVBoxLayout(m_body);
    b->setContentsMargins(0, 0, 0, 0);
    b->setSpacing(4);
    v->addWidget(m_body, 1);
    v->addStretch(0);

    // Presets: the list taking the room the buttons leave.
    auto *pr = new QHBoxLayout;
    pr->setSpacing(4);
    auto *pl = new QLabel(tr("Presets:"), m_body);
    pl->setObjectName("Hint");
    m_presets = new QToolButton(m_body);
    m_presets->setObjectName("Flat");
    m_presets->setPopupMode(QToolButton::InstantPopup);
    m_presets->setToolButtonStyle(Qt::ToolButtonTextOnly);
    m_presets->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    m_presets->setMenu(new QMenu(m_presets));
    m_presets->setToolTip(tr("Load a rack: yours, or one that comes with the app"));
    m_save = new QToolButton(m_body);
    m_save->setIcon(Chrome::icon(Chrome::Glyph::Save));
    m_save->setToolTip(tr("Save this rack as a preset"));
    m_save->setAutoRaise(true);
    m_delete = new QToolButton(m_body);
    m_delete->setIcon(Chrome::icon(Chrome::Glyph::Trash));
    m_delete->setToolTip(tr("Delete a saved preset"));
    m_delete->setAutoRaise(true);
    m_delete->setPopupMode(QToolButton::InstantPopup);
    m_delete->setMenu(new QMenu(m_delete));
    pr->addWidget(pl);
    pr->addWidget(m_presets, 1);
    pr->addWidget(m_save);
    pr->addWidget(m_delete);
    b->addLayout(pr);

    connect(m_presets->menu(), &QMenu::aboutToShow, this, [this] {
        QMenu *m = m_presets->menu();
        m->clear();
        m->addAction(tr("(Default)"), this, [this] {
            if (m_session->editor().rack_set_chain_json(static_cast<uint8_t>(m_kind), m_id, rs("[]"))) {
                m_session->editor().rack_set_rack(static_cast<uint8_t>(m_kind), m_id, af2::RackInfo{false, 0, 0, 1});
                m_presetName.clear();
                edited();
            }
        });
        const QStringList saved = savedPresets();
        if (!saved.isEmpty())
            m->addSection(tr("Yours"));
        for (const QString &n : saved) {
            m->addAction(n, this, [this, n] {
                QFile file(presetsDir() + '/' + n + ".json");
                if (!file.open(QIODevice::ReadOnly))
                    return;
                if (m_session->editor().rack_set_chain_json(static_cast<uint8_t>(m_kind), m_id, rs(file.readAll()))) {
                    m_presetName = n;
                    edited();
                }
            });
        }
        // The ones that come with the app, by group.
        QHash<QString, QMenu *> groups;
        int i = 0;
        for (const rust::String &full : af2::rack_preset_names()) {
            const QString f = qs(full), group = f.section('/', 0, 0), name = f.section('/', 1);
            QMenu *g = groups.value(group);
            if (!g)
                groups.insert(group, g = m->addMenu(group));
            g->addAction(name, this, [this, i, name] {
                if (m_session->editor().rack_load_preset(static_cast<uint8_t>(m_kind), m_id, static_cast<uint32_t>(i))) {
                    m_presetName = name;
                    edited();
                }
            });
            ++i;
        }
    });
    connect(m_delete->menu(), &QMenu::aboutToShow, this, [this] {
        QMenu *m = m_delete->menu();
        m->clear();
        const QStringList saved = savedPresets();
        if (saved.isEmpty())
            m->addAction(tr("No presets saved yet."))->setEnabled(false);
        for (const QString &n : saved)
            m->addAction(n, this, [n] { QFile::remove(presetsDir() + '/' + n + ".json"); });
    });
    connect(m_save, &QToolButton::clicked, this, &RackPanel::savePreset);

    m_title = new QLabel(m_body);
    QFont bold = m_title->font();
    bold.setBold(true);
    m_title->setFont(bold);
    m_title->setObjectName("RackTitle");
    b->addWidget(m_title);

    // A MIDI track's instrument heads its rack.
    m_instrument = new QPushButton(m_body);
    m_instrument->setObjectName("RackInstrument");
    m_instrument->setToolTip(tr("The instrument that plays its notes: its settings"));
    m_instrument->setStyleSheet(QStringLiteral("text-align: left;"));
    b->addWidget(m_instrument);
    connect(m_instrument, &QPushButton::clicked, this, [this] {
        InstrumentDialog dlg(m_project, m_id, this);
        dlg.exec();
        refresh();
    });

    m_slots = new RackSlots(m_body);
    auto *scroll = new QScrollArea(m_body);
    scroll->setWidget(m_slots);
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    scroll->setMinimumHeight(RackSlots::kRowH * 4);
    scroll->setMaximumHeight(m_slots->sizeHint().height() + 2);
    b->addWidget(scroll, 1);
    b->addStretch(0);

    buildEffectMenu();
    // Native plug-ins (upstream's native_plugins::tick): a crash is told
    // once, a changed delay lines the mix up again, and libraries rebuilt
    // on disk load again while nothing plays; Reload Native Plug-ins asks
    // for a load at once.
    auto *nativeTick = new QTimer(this);
    nativeTick->setInterval(400);
    connect(nativeTick, &QTimer::timeout, this, [this] {
        const bool asked = EffectMenu::takeReloadAsk();
        const rust::String msg = asked ? m_session->editor().native_reload(true)
                                       : m_session->editor().native_tick(m_session->isPlaying());
        if (msg.empty())
            return;
        if (auto *w = qobject_cast<QMainWindow *>(window()))
            w->statusBar()->showMessage(qs(msg), 8000);
        refresh();
    });
    nativeTick->start();
    connect(m_slots, &RackSlots::powerClicked, this, [this](int slot) {
        const rust::Vec<af2::SlotInfo> s = m_session->editor().rack_slots(static_cast<uint8_t>(m_kind), m_id);
        if (slot < static_cast<int>(s.size()) &&
            m_session->editor().rack_set_bypass(static_cast<uint8_t>(m_kind), m_id, static_cast<uint32_t>(slot),
                                                !s[slot].bypass))
            edited();
    });
    connect(m_slots, &RackSlots::openRequested, this, &RackPanel::openSlot);
    connect(m_slots, &RackSlots::menuRequested, this,
            [this](int row, const QPoint &pos) { showSlotMenu(row, pos, true); });
    connect(m_slots, &RackSlots::contextRequested, this, [this](int slot, const QPoint &pos) {
        const rust::Vec<int32_t> rows = m_session->editor().rack_rows(static_cast<uint8_t>(m_kind), m_id);
        for (int r = 0; r < static_cast<int>(rows.size()); ++r)
            if (rows[r] == slot)
                showSlotMenu(r, pos, false);
    });
    connect(m_slots, &RackSlots::moveRequested, this, [this](int slot, int row) {
        if (m_session->editor().rack_place(static_cast<uint8_t>(m_kind), m_id, static_cast<uint32_t>(slot),
                                           static_cast<uint32_t>(row)))
            edited();
    });

    // Along the bottom: input and output, mix, power; the file's Apply.
    auto *line = new QFrame(this);
    line->setFrameShape(QFrame::HLine);
    line->setObjectName("RackLine");
    b->addWidget(line);
    auto levelRow = [this, b](const QString &label, Knob **knob, QLabel **text, RackMeter **meter, bool scale) {
        auto *h = new QHBoxLayout;
        h->setSpacing(4);
        auto *l = new QLabel(label, m_body);
        l->setObjectName("Hint");
        l->setFixedWidth(46);
        *knob = new Knob(m_body);
        (*knob)->setRange(-240, 240);
        (*knob)->setSingleStep(10);
        (*knob)->setDefaultValue(0);
        (*knob)->setFixedSize(20, 20);
        (*knob)->setToolTip(tr("dB. Double-click for 0."));
        *text = new QLabel(m_body);
        (*text)->setFixedWidth(28);
        (*knob)->setValueLabel(*text, [](int v) { return QStringLiteral("%1%2").arg(v >= 0 ? "+" : "").arg(v / 10); });
        *meter = new RackMeter(scale, m_body);
        h->addWidget(l, 0, scale ? Qt::AlignTop : Qt::AlignVCenter);
        h->addWidget(*knob, 0, scale ? Qt::AlignTop : Qt::AlignVCenter);
        h->addWidget(*text, 0, scale ? Qt::AlignTop : Qt::AlignVCenter);
        h->addWidget(*meter, 1, scale ? Qt::AlignTop : Qt::AlignVCenter);
        b->addLayout(h);
    };
    levelRow(tr("Input:"), &m_in, &m_inText, &m_inMeter, false);
    levelRow(tr("Output:"), &m_out, &m_outText, &m_outMeter, true);
    m_in->setObjectName("RackInput");
    m_out->setObjectName("RackOutput");

    auto *mr = new QHBoxLayout;
    mr->setSpacing(4);
    auto *ml = new QLabel(tr("Mix:"), m_body);
    ml->setObjectName("Hint");
    ml->setFixedWidth(46);
    auto *dry = new QLabel(tr("Dry"), m_body);
    auto *wet = new QLabel(tr("Wet"), m_body);
    QFont small = dry->font();
    small.setPointSizeF(small.pointSizeF() * 0.85);
    for (QLabel *l : {dry, wet}) {
        l->setObjectName("Hint");
        l->setFont(small);
    }
    m_mix = new QSlider(Qt::Horizontal, m_body);
    m_mix->setObjectName("RackMix");
    m_mix->setRange(0, 100);
    m_mix->setToolTip(tr("Dry/wet: how much of the effects' sound"));
    m_mixText = new QLabel(m_body);
    m_mixText->setObjectName("Accent");
    m_mixText->setMinimumWidth(m_mixText->fontMetrics().horizontalAdvance(QStringLiteral("100 %")) + 2);
    mr->addWidget(ml);
    mr->addWidget(dry);
    mr->addWidget(m_mix, 1);
    mr->addWidget(wet);
    mr->addWidget(m_mixText);
    b->addLayout(mr);

    auto *pw = new QHBoxLayout;
    m_power = new QToolButton(m_body);
    m_power->setObjectName("RackPower");
    m_power->setIcon(Chrome::icon(Chrome::Glyph::Power));
    m_power->setCheckable(true);
    m_power->setToolTip(tr("The whole rack on or off"));
    pw->addWidget(m_power);
    pw->addStretch(1);
    b->addLayout(pw);

    m_applyRow = new QWidget(m_body);
    auto *ar = new QHBoxLayout(m_applyRow);
    ar->setContentsMargins(0, 0, 0, 0);
    m_apply = new QPushButton(tr("Apply"), m_applyRow);
    m_apply->setObjectName("RackApply");
    QFont ab = m_apply->font();
    ab.setBold(true);
    m_apply->setFont(ab);
    m_applyText = new QLabel(m_applyRow);
    m_applyText->setObjectName("Hint");
    m_applyText->setFont(small);
    ar->addWidget(m_apply);
    ar->addWidget(m_applyText, 1);
    b->addWidget(m_applyRow);

    // Dials: heard while they move, one undo step a gesture.
    for (Knob *k : {m_in, m_out}) {
        connect(k, &QAbstractSlider::sliderPressed, this, [this] {
            if (m_kind != 3)
                m_project->beginLive();
        });
        connect(k, &QAbstractSlider::valueChanged, this, [this, k] { setRack(k->isSliderDown()); });
        connect(k, &QAbstractSlider::sliderReleased, this, [this] {
            if (m_kind != 3)
                m_project->endGesture(QStringLiteral("Rack levels"));
        });
    }
    connect(m_mix, &QSlider::sliderPressed, this, [this] {
        if (m_kind != 3)
            m_project->beginLive();
    });
    connect(m_mix, &QSlider::valueChanged, this, [this](int v) {
        m_mixText->setText(QStringLiteral("%1 %").arg(v));
        setRack(m_mix->isSliderDown());
    });
    connect(m_mix, &QSlider::sliderReleased, this, [this] {
        if (m_kind != 3)
            m_project->endGesture(QStringLiteral("Rack levels"));
    });
    connect(m_power, &QToolButton::clicked, this, [this] { setRack(false); });
    connect(m_apply, &QPushButton::clicked, m_session, &Session::applyFileRack);

    connect(session, &Session::modeChanged, this, &RackPanel::follow);
    connect(session, &Session::currentChanged, this, &RackPanel::follow);
    connect(session, &Session::fileRackChanged, this, &RackPanel::refresh);
    connect(session, &Session::selectionChanged, this, &RackPanel::refresh);
    connect(project, &Project::changed, this, &RackPanel::follow);
    connect(project, &Project::selectionChanged, this, &RackPanel::follow);
    // Levels: a track's rack from the mix's meters; the master's and the
    // file's from the output.
    connect(session, &Session::rackLevels, this, [this](const QList<float> &peaks) {
        if (m_kind != 0 || !isVisible())
            return;
        const QList<MtTrack> tracks = m_project->tracks();
        for (int i = 0; i < tracks.size(); ++i)
            if (tracks[i].id == m_id)
                showLevels(peaks.value(2 * i), peaks.value(2 * i + 1));
    });
    connect(session, &Session::levels, this, [this](float l, float r) {
        if (!isVisible())
            return;
        if (m_kind == 1 || m_kind == 3) {
            const float peak = m_kind == 3 && !m_session->isPlaying() ? 0.0f : std::max(l, r);
            showLevels(peak, peak);
        } else if (m_kind == 2) {
            showLevels(0, 0);
        }
    });
    follow();
}

void RackPanel::buildEffectMenu() {
    // Upstream's one effect list (fx_menu::effect_list), live: the search,
    // the categories with what can't run live greyed out, then CLAP, VST3
    // and VST2, Native (Rust) and the Plug-In Manager. Picking adds on the
    // row the menu is for.
    m_fxMenu = new QMenu(this);
    EffectMenu::fill(m_fxMenu, true, [this](const QString &id) { addEffectAt(id, m_pickRow, m_pickReplace, true); });
}

void RackPanel::showSlotMenu(int row, const QPoint &pos, bool withPicker) {
    const rust::Vec<int32_t> rows = m_session->editor().rack_rows(static_cast<uint8_t>(m_kind), m_id);
    const int slot = row >= 0 && row < static_cast<int>(rows.size()) ? rows[row] : -1;
    m_pickRow = row;
    m_pickReplace = slot >= 0;
    if (slot < 0) {
        m_fxMenu->exec(pos);
        return;
    }
    QMenu menu(this);
    if (withPicker) {
        // Picking an effect puts it in this slot in place of what is there.
        EffectMenu::fill(&menu, true, [this](const QString &id) { addEffectAt(id, m_pickRow, m_pickReplace, true); });
        menu.addSeparator();
    }
    const rust::Vec<af2::SlotInfo> s = m_session->editor().rack_slots(static_cast<uint8_t>(m_kind), m_id);
    const bool off = slot < static_cast<int>(s.size()) && s[slot].bypass;
    const QString effect = slot < static_cast<int>(s.size()) ? qs(s[slot].effect) : QString();
    const bool native = effect.startsWith(QStringLiteral("native:"));
    const bool plugin = effect.startsWith(QStringLiteral("vst3:")) || native;
    menu.addAction(plugin ? tr("Open Window") : tr("Open"), this, [this, slot] { openSlot(slot); });
    menu.addAction(off ? tr("Turn On") : tr("Bypass"), this, [this, slot, off] {
        if (m_session->editor().rack_set_bypass(static_cast<uint8_t>(m_kind), m_id, static_cast<uint32_t>(slot), !off))
            edited();
    });
    // --- A plug-in slot's own items (upstream's plugins::slot_menu and
    // native_plugins::slot_menu): a crashed one reloads; a native one's presets.
    if (plugin) {
        const af2::PluginFace face =
            m_session->editor().rack_plugin_face(static_cast<uint8_t>(m_kind), m_id, static_cast<uint32_t>(slot));
        if (face.run == 2)
            menu.addAction(tr("Crashed: Click to Reload"), this, [this, slot] {
                m_session->editor().rack_plugin_reload(static_cast<uint8_t>(m_kind), m_id, static_cast<uint32_t>(slot));
            });
    }
    if (native) {
        const QByteArray e = effect.toUtf8();
        QMenu *presets = menu.addMenu(tr("Presets"));
        const rust::Vec<rust::String> list = af2::native_presets(rs(e));
        if (list.empty())
            presets->addAction(tr("No presets yet."))->setEnabled(false);
        for (const rust::String &p : list) {
            const QString path = qs(p);
            presets->addAction(QFileInfo(path).completeBaseName(), this, [this, slot, path] {
                const QByteArray b = path.toUtf8();
                try {
                    m_session->editor().rack_native_load_preset(static_cast<uint8_t>(m_kind), m_id,
                                                                static_cast<uint32_t>(slot), rs(b));
                    edited();
                } catch (const rust::Error &err) {
                    QMessageBox::information(this, tr("Presets"), QString::fromUtf8(err.what()));
                }
            });
        }
        menu.addAction(tr("Save Preset..."), this, [this, slot, effect] {
            PluginControlsDialog::saveNativePreset(m_session, m_kind, m_id, slot, effect, this);
        });
    }
    menu.addSeparator();
    menu.addAction(tr("Remove"), this, [this, slot] {
        if (m_session->editor().rack_remove(static_cast<uint8_t>(m_kind), m_id, static_cast<uint32_t>(slot)))
            edited();
    });
    menu.exec(pos);
}

void RackPanel::savePreset() {
    QString suggested = m_title->text().section(QStringLiteral(": "), 1) + tr(" rack");
    bool ok = false;
    const QString name =
        QInputDialog::getText(this, tr("Save Rack Preset"), tr("Name:"), QLineEdit::Normal, suggested.trimmed(), &ok)
            .remove(QRegularExpression(QStringLiteral(R"([/\\:*?"<>|])")))
            .trimmed();
    if (!ok || name.isEmpty())
        return;
    QDir().mkpath(presetsDir());
    QFile f(presetsDir() + '/' + name + ".json");
    if (f.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        f.write(qs(m_session->editor().rack_chain_json(static_cast<uint8_t>(m_kind), m_id)).toUtf8());
        m_presetName = name;
        refresh();
    }
}

void RackPanel::showLevels(float in, float out) {
    m_inMeter->setLevel(in);
    m_outMeter->setLevel(out);
}

void RackPanel::setTarget(int kind) {
    m_kind = std::clamp(kind, 0, 2);
    follow();
}

void RackPanel::follow() {
    // The Waveform editor: the file's rack; the Multitrack: the selected
    // track's, the master's, or the selected clip's.
    const int was = m_kind;
    const quint64 wasId = m_id;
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
    if (m_kind != was || m_id != wasId) {
        m_presetName.clear();
        m_slots->setSelectedRow(-1);
        showLevels(0, 0);
    }
    refresh();
}

void RackPanel::refresh() {
    const bool mt = m_kind != 3;
    m_tabs->setVisible(mt);
    if (QAbstractButton *b = m_tabGroup->button(m_kind))
        b->setChecked(true);
    m_applyRow->setVisible(!mt);

    QString kindName, name;
    bool usable = true, midi = false;
    if (m_kind == 3) {
        usable = m_session->isLoaded();
        kindName = tr("File");
        name = m_session->name();
    } else if (m_kind == 1) {
        kindName = tr("Mix");
        name = tr("Master");
    } else if (m_kind == 0) {
        usable = m_id != 0;
        for (const MtTrack &t : m_project->tracks())
            if (t.id == m_id) {
                kindName = t.isBus() ? tr("Bus") : tr("Track");
                name = t.name;
                midi = t.isMidi();
            }
    } else {
        usable = m_id != 0;
        kindName = tr("Clip");
        for (const MtClip &c : m_project->clips())
            if (c.id == m_id)
                name = c.name;
    }
    m_empty->setVisible(!usable);
    m_body->setVisible(usable);
    m_empty->setText(m_kind == 3   ? tr("Open a file to see its effects rack.")
                     : m_kind == 2 ? tr("Select an audio clip to see its own effects rack.")
                                   : tr("Select a track to see its effects rack."));
    m_title->setText(QStringLiteral("%1: %2").arg(kindName, name));
    m_presets->setText(m_presetName.isEmpty() ? tr("(Default)") : m_presetName);

    m_instrument->setVisible(midi);
    if (midi) {
        af2::Editor &ed = m_session->editor();
        QString inst = qs(ed.mt_instrument_plugin(m_id));
        const rust::Vec<int32_t> cur = ed.mt_instrument(m_id);
        if (inst.isEmpty() && cur.size() == 2) {
            const auto models = af2::synth_models();
            const auto kits = af2::drum_kits();
            if (cur[1] >= 0 && size_t(cur[1]) < kits.size())
                inst = tr("Drums: %1").arg(qs(kits[cur[1]]));
            else if (cur[0] >= 0 && size_t(cur[0]) < models.size())
                inst = qs(models[cur[0]]);
        }
        m_instrument->setText(QStringLiteral("♪   ") + (inst.isEmpty() ? tr("Instrument…") : inst));
    }

    m_loading = true;
    QVector<RackSlots::Row> rows(RackSlots::kRows);
    m_slotCount = 0;
    if (usable) {
        const rust::Vec<af2::SlotInfo> slots = m_session->editor().rack_slots(static_cast<uint8_t>(m_kind), m_id);
        const rust::Vec<int32_t> map = m_session->editor().rack_rows(static_cast<uint8_t>(m_kind), m_id);
        m_slotCount = static_cast<int>(slots.size());
        for (int r = 0; r < RackSlots::kRows && r < static_cast<int>(map.size()); ++r) {
            const int i = map[r];
            if (i >= 0 && i < m_slotCount)
                rows[r] = {i, qs(slots[i].name), slots[i].bypass};
        }
    }
    m_slots->setRows(rows);
    const af2::RackInfo r = m_session->editor().rack_info(static_cast<uint8_t>(m_kind), m_id);
    {
        const QSignalBlocker b1(m_power), b2(m_in), b3(m_out), b4(m_mix);
        m_power->setChecked(!r.bypass);
        if (!m_in->isSliderDown())
            m_in->setValue(static_cast<int>(std::lround(r.input_db * 10)));
        if (!m_out->isSliderDown())
            m_out->setValue(static_cast<int>(std::lround(r.output_db * 10)));
        if (!m_mix->isSliderDown())
            m_mix->setValue(static_cast<int>(std::lround(r.mix * 100)));
    }
    // The blocked signals: the labels by hand.
    m_inText->setText(QStringLiteral("%1%2").arg(m_in->value() >= 0 ? "+" : "").arg(m_in->value() / 10));
    m_outText->setText(QStringLiteral("%1%2").arg(m_out->value() >= 0 ? "+" : "").arg(m_out->value() / 10));
    m_mixText->setText(QStringLiteral("%1 %").arg(m_mix->value()));
    m_loading = false;

    if (!mt) {
        const QString target = !m_session->isLoaded()       ? tr("no file open")
                               : m_session->hasSelection() ? tr("the selection")
                                                           : tr("the whole file");
        m_apply->setEnabled(usable && m_slotCount > 0);
        m_apply->setToolTip(tr("Process %1 through the rack; the rack empties (Undo brings it back)").arg(target));
        m_applyText->setText(tr("Applies to %1").arg(target));
    }
}

void RackPanel::edited() {
    if (m_kind == 3)
        m_session->fileRackEdited();
    else
        m_project->notifyEdited();
    refresh();
}

void RackPanel::setRack(bool live) {
    if (m_loading)
        return;
    const af2::RackInfo r{!m_power->isChecked(), m_in->value() / 10.0f, m_out->value() / 10.0f,
                          m_mix->value() / 100.0f};
    const bool session = m_kind != 3;
    // A drag is inside its own live gesture; anything else is one step.
    if (session && !live)
        m_project->beginLive();
    m_session->editor().rack_set_rack(static_cast<uint8_t>(m_kind), m_id, r);
    if (session && !live)
        m_project->endGesture(QStringLiteral("Rack levels"));
    else if (session)
        m_project->notifyLive();
    else
        m_session->fileRackEdited();
}

int RackPanel::addEffect(const QString &id, bool open) {
    // At the end: the row after the last one taken.
    int row = 0;
    const rust::Vec<int32_t> rows = m_session->editor().rack_rows(static_cast<uint8_t>(m_kind), m_id);
    for (int r = 0; r < static_cast<int>(rows.size()); ++r)
        if (rows[r] >= 0)
            row = r + 1;
    if (row >= RackSlots::kRows) {
        // The last row is taken: the first free one.
        row = -1;
        for (int r = 0; r < static_cast<int>(rows.size()) && row < 0; ++r)
            if (rows[r] < 0)
                row = r;
    }
    return addEffectAt(id, std::max(row, 0), false, open);
}

int RackPanel::addEffectAt(const QString &id, int row, bool replace, bool open) {
    const QByteArray b = id.toUtf8();
    const int i = m_session->editor().rack_add_at(static_cast<uint8_t>(m_kind), m_id, rs(b),
                                                  static_cast<uint32_t>(std::max(row, 0)), replace);
    if (i < 0) {
        QMessageBox::information(this, tr("Effects Rack"),
                                 tr("The rack is full (16 effects), or there is no rack to add to."));
        return -1;
    }
    edited();
    m_slots->setSelectedRow(row);
    if (open)
        openSlot(i);
    return i;
}

void RackPanel::openSlot(int index) {
    if (index < 0)
        return;
    const rust::Vec<af2::SlotInfo> slots = m_session->editor().rack_slots(m_kind, m_id);
    const QString effect = index < static_cast<int>(slots.size()) ? qs(slots[index].effect) : QString();
    if (effect.startsWith(QStringLiteral("vst3:")) || effect.startsWith(QStringLiteral("native:"))) {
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
