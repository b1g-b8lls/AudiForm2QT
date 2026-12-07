// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.
// Adapted from AudiForm 2's app/src/plugin_face.rs (the device panel:
// header, search, sections, the grid of controls), app/src/plugins.rs
// (slot_controls) and app/src/native_plugins.rs (slot_controls,
// presets_row), © The Audiform2 contributors, GPL-3.0-or-later.
#include "fx/PluginFace.h"
#include "fx/PluginEditorView.h" // --- chrome: native plug-ins' own panels

#include "Project.h"
#include "Session.h"
#include "dialogs/PluginControlsDialog.h"
#include "dialogs/PluginManagerDialog.h"
#include "fx/EffectMenu.h"
#include "rust/cxx.h"
#include "af2_bridge_cxx/lib.h"
#include "widgets/Knob.h"

#include <QButtonGroup>
#include <QCheckBox>
#include <QComboBox>
#include <QFileDialog>
#include <QFileInfo>
#include <QFrame>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPushButton>
#include <QTimer>
#include <QToolButton>
#include <QVBoxLayout>

#include <cmath>

namespace {
QString qs(const rust::String &s) { return QString::fromUtf8(s.data(), static_cast<qsizetype>(s.size())); }
rust::Str rs(const QByteArray &b) { return rust::Str(b.constData(), static_cast<size_t>(b.size())); }
constexpr int kCellW = 104, kCellH = 86, kKnob = 44;
constexpr int kSearchFrom = 24; // af2_appcore::plugin_face::SEARCH_FROM
int columns(int n) { return n <= 4 ? std::max(n, 1) : n <= 12 ? 4 : n <= 40 ? 5 : 6; }
QLabel *small(const QString &text, QWidget *parent, bool dim = true) {
    auto *l = new QLabel(text, parent);
    QFont f = l->font();
    f.setPointSizeF(f.pointSizeF() * 0.85);
    l->setFont(f);
    if (dim)
        l->setForegroundRole(QPalette::PlaceholderText);
    return l;
}
} // namespace

PluginFace::PluginFace(Session *session, Project *project, int kind, quint64 target, int slot, QWidget *parent)
    : QWidget(parent), m_session(session), m_project(project), m_kind(kind), m_slot(slot), m_target(target) {
    setObjectName("PluginFace");
    auto *v = new QVBoxLayout(this);
    v->setContentsMargins(0, 0, 0, 0);
    rebuild();
    // A plug-in that crashes or starts changes the header.
    m_poll = new QTimer(this);
    m_poll->setInterval(700);
    connect(m_poll, &QTimer::timeout, this, [this] {
        const af2::PluginFace f =
            m_session->editor().rack_plugin_face(static_cast<uint8_t>(m_kind), m_target, static_cast<uint32_t>(m_slot));
        if (f.run != m_run)
            rebuild();
    });
    m_poll->start();
}

QString PluginFace::valueText(uint32_t id, double v, const QString &units) const {
    const rust::String t = m_session->editor().rack_plugin_value_text(static_cast<uint8_t>(m_kind), m_target,
                                                                      static_cast<uint32_t>(m_slot), id, v);
    if (!t.empty())
        return qs(t);
    return QStringLiteral("%1 %").arg(std::lround(v * 100)) + (units.isEmpty() ? QString() : QStringLiteral(" (%1)").arg(units));
}

void PluginFace::set(uint32_t id, double v) {
    if (m_session->editor().rack_plugin_set_param(static_cast<uint8_t>(m_kind), m_target, static_cast<uint32_t>(m_slot),
                                                  id, v)) {
        if (m_project && m_kind != 3)
            m_project->notifyEdited();
        else if (m_kind == 3)
            m_session->fileRackEdited();
    }
}

void PluginFace::rebuild() {
    delete m_body;
    m_sections.clear();
    m_find = nullptr;
    m_countLabel = nullptr;
    m_count = 0;
    m_body = new QWidget(this);
    static_cast<QVBoxLayout *>(layout())->addWidget(m_body);
    auto *v = new QVBoxLayout(m_body);
    v->setContentsMargins(0, 0, 0, 0);
    const af2::PluginFace f =
        m_session->editor().rack_plugin_face(static_cast<uint8_t>(m_kind), m_target, static_cast<uint32_t>(m_slot));
    m_run = f.run;

    // ---- The header: name, format, whether it runs; details on "i".
    auto *head = new QHBoxLayout;
    auto *name = new QLabel(qs(f.name).toUpper(), m_body);
    QFont nf = name->font();
    nf.setBold(true);
    nf.setLetterSpacing(QFont::AbsoluteSpacing, 2);
    name->setFont(nf);
    name->setForegroundRole(QPalette::Highlight);
    head->addWidget(name);
    if (!qs(f.format).isEmpty()) {
        auto *badge = small(f.native ? QStringLiteral("NATIVE") : qs(f.format), m_body);
        badge->setObjectName("PluginFormatBadge");
        badge->setFrameShape(QFrame::Box);
        badge->setMargin(1);
        head->addWidget(badge);
    }
    if (f.run < 3) {
        auto *run = new QLabel(f.run == 0 ? tr("Running") : f.run == 1 ? tr("Starting...") : tr("Stopped"), m_body);
        run->setObjectName("PluginRun");
        if (f.run == 0)
            run->setForegroundRole(QPalette::Highlight);
        else if (f.run == 2) {
            QPalette p = run->palette();
            p.setColor(QPalette::WindowText, QColor(230, 90, 80));
            run->setPalette(p);
        }
        head->addWidget(run);
    }
    head->addStretch();
    auto *info = new QToolButton(m_body);
    info->setText(QStringLiteral("i"));
    info->setCheckable(true);
    info->setChecked(m_details);
    info->setAutoRaise(true);
    info->setToolTip(m_details ? tr("Hide plug-in details")
                               : tr("Show plug-in details (maker, version, delay, Generic Controls)"));
    connect(info, &QToolButton::toggled, this, [this](bool on) {
        m_details = on;
        QTimer::singleShot(0, this, &PluginFace::rebuild);
    });
    head->addWidget(info);
    v->addLayout(head);
    if (m_details && f.run < 3) {
        QString sub = qs(f.maker) + QStringLiteral("  ·  ") + (qs(f.kind) == QLatin1String("Other") ? tr("Other") : qs(f.kind));
        if (!qs(f.version).trimmed().isEmpty())
            sub += QStringLiteral("  ·  ") + qs(f.version).trimmed();
        v->addWidget(small(sub, m_body));
        if (f.latency >= 0)
            v->addWidget(small(QStringLiteral("Delay: %1 samples").arg(f.latency), m_body));
    }

    // ---- Not here, or crashed.
    if (f.run == 3) {
        auto *why = new QLabel(qs(f.failure), m_body);
        why->setWordWrap(true);
        why->setForegroundRole(QPalette::PlaceholderText);
        v->addWidget(why);
        auto *b = new QPushButton(f.native ? tr("Open Plug-ins Folder") : tr("Audio Plug-In Manager..."), m_body);
        connect(b, &QPushButton::clicked, this, [this, native = f.native] {
            if (native) {
                EffectMenu::openNativeFolder();
            } else {
                PluginManagerDialog dlg(this);
                dlg.exec();
            }
        });
        auto *row = new QHBoxLayout;
        row->addWidget(b);
        row->addStretch();
        v->addLayout(row);
        if (f.params.empty()) {
            v->addStretch();
            return;
        }
    }
    if (f.run == 2) {
        if (!qs(f.failure).isEmpty()) {
            auto *why = small(qs(f.failure), m_body);
            why->setWordWrap(true);
            v->addWidget(why);
        }
        auto *reload = new QPushButton(tr("Crashed: Click to Reload"), m_body);
        reload->setObjectName("PluginReload");
        QFont bf = reload->font();
        bf.setBold(true);
        reload->setFont(bf);
        reload->setToolTip(tr("Starts the plug-in again with its saved settings"));
        connect(reload, &QPushButton::clicked, this, [this] {
            m_session->editor().rack_plugin_reload(static_cast<uint8_t>(m_kind), m_target, static_cast<uint32_t>(m_slot));
            QTimer::singleShot(300, this, &PluginFace::rebuild);
        });
        auto *row = new QHBoxLayout;
        row->addWidget(reload);
        row->addStretch();
        v->addLayout(row);
    }

    // ---- A native plug-in's presets (upstream's presets_row; not in an
    // instrument's window, kind 4: p2-plug).
    if (f.native && f.run < 3 && m_kind != 4) {
        const af2::SlotInfo info = [&] {
            const rust::Vec<af2::SlotInfo> s = m_session->editor().rack_slots(static_cast<uint8_t>(m_kind), m_target);
            return m_slot < static_cast<int>(s.size()) ? s[m_slot] : af2::SlotInfo{};
        }();
        const QString effect = qs(info.effect);
        const QByteArray e = effect.toUtf8();
        auto *row = new QHBoxLayout;
        auto *presets = new QComboBox(m_body);
        presets->setObjectName("NativePresets");
        presets->setMinimumWidth(150);
        const rust::Vec<rust::String> list = af2::native_presets(rs(e));
        presets->addItem(list.empty() ? tr("No presets yet") : tr("Presets"));
        for (const rust::String &p : list)
            presets->addItem(QFileInfo(qs(p)).completeBaseName(), qs(p));
        auto load = [this](const QString &path) {
            if (path.isEmpty())
                return;
            const QByteArray b = path.toUtf8();
            try {
                m_session->editor().rack_native_load_preset(static_cast<uint8_t>(m_kind), m_target,
                                                            static_cast<uint32_t>(m_slot), rs(b));
                if (m_project && m_kind != 3)
                    m_project->notifyEdited();
                QTimer::singleShot(0, this, &PluginFace::rebuild);
            } catch (const rust::Error &err) {
                QMessageBox::information(this, tr("Presets"), QString::fromUtf8(err.what()));
            }
        };
        connect(presets, &QComboBox::activated, this, [presets, load](int i) {
            if (i > 0)
                load(presets->itemData(i).toString());
        });
        auto *loadB = new QPushButton(tr("Load..."), m_body);
        connect(loadB, &QPushButton::clicked, this, [this, e, load] {
            load(QFileDialog::getOpenFileName(this, tr("Load..."), qs(af2::native_preset_folder(rs(e))),
                                              QStringLiteral("AudiForm 2 native preset (*.af2preset)")));
        });
        auto *saveB = new QPushButton(tr("Save..."), m_body);
        saveB->setToolTip(tr("Save the plug-in's settings as a preset"));
        connect(saveB, &QPushButton::clicked, this, [this, effect] {
            PluginControlsDialog::saveNativePreset(m_session, m_kind, m_target, m_slot, effect, this);
            QTimer::singleShot(0, this, &PluginFace::rebuild);
        });
        row->addWidget(presets);
        row->addWidget(loadB);
        row->addWidget(saveB);
        row->addStretch();
        v->addLayout(row);
    }

    // --- chrome: a native plug-in's own panel in place of the controls
    // (upstream plugin_editor.rs; Generic Controls shows these instead).
    if (f.native && f.run < 3) {
        const auto k = static_cast<uint8_t>(m_kind);
        const auto sl = static_cast<uint32_t>(m_slot);
        af2::Editor &ed = m_session->editor();
        // (An instrument's window always has it: upstream native_plugins::windows; p2-plug.)
        if ((m_details || m_kind == 4) && ed.pe_available(k, m_target, sl)) {
            auto *generic = new QPushButton(tr("Generic Controls"), m_body);
            generic->setObjectName("GenericControls");
            generic->setCheckable(true);
            generic->setChecked(ed.pe_generic(k, m_target, sl));
            generic->setToolTip(tr("Show AudiForm 2's device panel instead of the plug-in's own (and back)"));
            connect(generic, &QPushButton::toggled, this, [this, k, sl](bool on) {
                m_session->editor().pe_set_generic(k, m_target, sl, on);
                QTimer::singleShot(0, this, &PluginFace::rebuild);
            });
            auto *row = new QHBoxLayout;
            row->addWidget(generic);
            row->addStretch();
            v->addLayout(row);
        }
        if (const QString why = qs(ed.pe_failure(k, m_target, sl)); !why.isEmpty()) {
            auto *note = small(tr("The plug-in's own panel stopped, so its generic controls show instead. The sound "
                                  "is not affected.") +
                                   QLatin1Char(' ') + why,
                               m_body);
            note->setObjectName("PluginPanelStopped");
            note->setWordWrap(true);
            v->addWidget(note);
        }
        if (ed.pe_showing(k, m_target, sl)) {
            auto *view = new PluginEditorView(m_session, m_project, m_kind, m_target, m_slot, m_body);
            connect(view, &PluginEditorView::stopped, this, [this] { QTimer::singleShot(0, this, &PluginFace::rebuild); });
            v->addWidget(view, 1);
            m_count = 0;
            return;
        }
    }
    // --- end chrome
    buildControls(v);
}

void PluginFace::buildControls(QVBoxLayout *into) {
    const af2::PluginFace f =
        m_session->editor().rack_plugin_face(static_cast<uint8_t>(m_kind), m_target, static_cast<uint32_t>(m_slot));
    m_count = static_cast<int>(f.params.size());
    if (f.params.empty()) {
        if (f.run < 3)
            into->addWidget(small(tr("No controls to show."), m_body));
        into->addStretch();
        return;
    }
    auto *frame = new QFrame(m_body);
    frame->setObjectName("PluginFaceFrame");
    frame->setFrameShape(QFrame::StyledPanel);
    frame->setAutoFillBackground(true);
    frame->setBackgroundRole(QPalette::AlternateBase);
    auto *fv = new QVBoxLayout(frame);
    fv->setContentsMargins(10, 10, 10, 10);
    const bool headed = f.groups.size() > 1;
    const int n = m_count;
    if (n > kSearchFrom || headed) {
        auto *row = new QHBoxLayout;
        if (n > kSearchFrom) {
            row->addWidget(small(tr("Find"), frame));
            m_find = new QLineEdit(frame);
            m_find->setObjectName("PluginFaceFind");
            m_find->setClearButtonEnabled(true);
            m_find->setMaximumWidth(160);
            connect(m_find, &QLineEdit::textChanged, this, &PluginFace::applyFilter);
            row->addWidget(m_find);
        }
        m_countLabel = small(tr("%1 controls").arg(n), frame);
        row->addWidget(m_countLabel);
        if (headed) {
            auto *openAll = new QPushButton(tr("Open All"), frame);
            auto *closeAll = new QPushButton(tr("Close All"), frame);
            connect(openAll, &QPushButton::clicked, this, [this] {
                for (Section &s : m_sections)
                    s.open = true;
                applyFilter();
            });
            connect(closeAll, &QPushButton::clicked, this, [this] {
                for (Section &s : m_sections)
                    s.open = false;
                applyFilter();
            });
            row->addWidget(openAll);
            row->addWidget(closeAll);
        }
        row->addStretch();
        fv->addLayout(row);
    }
    const int cols = columns(n);
    const uint8_t kind = static_cast<uint8_t>(m_kind);
    const int many = static_cast<int>(f.groups.size());
    for (int gi = 0; gi < many; ++gi) {
        const af2::FaceGroup &g = f.groups[gi];
        Section sec;
        sec.lower = qs(g.name).toLower();
        // Upstream's default: the first section, or all of them when few.
        sec.open = gi == 0 || many <= 6 || n <= 120;
        if (headed) {
            auto *h = new QToolButton(frame);
            h->setObjectName("PluginFaceSection");
            h->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
            h->setAutoRaise(true);
            h->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
            h->setText(QStringLiteral("%1  (%2)").arg(qs(g.name).toUpper()).arg(g.members.size()));
            connect(h, &QToolButton::clicked, this, [this, gi] {
                m_sections[gi].open = !m_sections[gi].open;
                applyFilter();
            });
            fv->addWidget(h);
            sec.head = h;
        }
        sec.grid = new QWidget(frame);
        new QGridLayout(sec.grid);
        sec.grid->layout()->setContentsMargins(0, 0, 0, 0);
        fv->addWidget(sec.grid);
        for (uint32_t m : g.members) {
            const af2::PluginParam &p = f.params[m];
            const uint32_t id = p.id;
            const QString title = qs(p.title), units = qs(p.units);
            auto *cell = new QWidget(sec.grid);
            cell->setFixedSize(kCellW, kCellH);
            cell->setToolTip(units.isEmpty() ? title : QStringLiteral("%1 (%2)").arg(title, units));
            auto *cv = new QVBoxLayout(cell);
            cv->setContentsMargins(2, 2, 2, 2);
            cv->setSpacing(1);
            auto *label = small(qs(p.short_name), cell, false);
            label->setAlignment(Qt::AlignCenter);
            auto *value = small(qs(p.text).isEmpty() ? valueText(id, p.value, units) : qs(p.text), cell);
            value->setAlignment(Qt::AlignCenter);
            const int steps = p.steps;
            if (steps == 1) {
                // A switch.
                auto *c = new QCheckBox(qs(p.short_name), cell);
                c->setChecked(p.value >= 0.5);
                connect(c, &QCheckBox::toggled, this, [this, id, value, units](bool on) {
                    set(id, on ? 1.0 : 0.0);
                    value->setText(valueText(id, on ? 1.0 : 0.0, units));
                });
                cv->addStretch();
                cv->addWidget(c, 0, Qt::AlignCenter);
                cv->addWidget(value);
                cv->addStretch();
            } else if (steps == 2 || steps == 3) {
                // A row of buttons, one per position.
                // Two columns wide, so each position's name fits.
                cell->setFixedWidth(kCellW * 2);
                cell->setProperty("span", 2);
                delete value; // the lit button says it
                cv->addStretch();
                cv->addWidget(label);
                auto *row = new QHBoxLayout;
                row->setSpacing(1);
                auto *group = new QButtonGroup(cell);
                const int now = static_cast<int>(std::lround(p.value * steps));
                for (int k = 0; k <= steps; ++k) {
                    const double at = double(k) / steps;
                    const rust::String t = m_session->editor().rack_plugin_value_text(kind, m_target,
                                                                                      static_cast<uint32_t>(m_slot), id, at);
                    auto *b = new QPushButton(t.empty() ? QString::number(k) : qs(t), cell);
                    b->setCheckable(true);
                    b->setChecked(k == now);
                    b->setMaximumWidth(kCellW * 2 / (steps + 1));
                    b->setToolTip(b->text());
                    group->addButton(b, k);
                    row->addWidget(b);
                }
                connect(group, &QButtonGroup::idClicked, this, [this, id, steps](int k) { set(id, double(k) / steps); });
                cv->addLayout(row);
                cv->addStretch();
            } else {
                // A knob, smooth or stopping on each step.
                auto *k = new Knob(cell);
                k->setObjectName("PluginKnob");
                k->setFixedSize(kKnob, kKnob);
                const int range = steps > 3 ? steps : 1000;
                k->setRange(0, range);
                k->setSingleStep(steps > 3 ? 1 : 10);
                k->setDefaultValue(static_cast<int>(std::lround(p.default_value * range)));
                k->setValue(static_cast<int>(std::lround(p.value * range)));
                connect(k, &QAbstractSlider::valueChanged, this, [this, k, id, range, value, units](int x) {
                    value->setText(valueText(id, double(x) / range, units));
                    if (!k->isSliderDown())
                        set(id, double(x) / range);
                });
                connect(k, &QAbstractSlider::sliderMoved, this, [value, id, range, units, this](int x) {
                    value->setText(valueText(id, double(x) / range, units));
                });
                connect(k, &QAbstractSlider::sliderReleased, this, [this, k, id, range] { set(id, double(k->value()) / range); });
                cv->addWidget(label);
                cv->addWidget(k, 0, Qt::AlignCenter);
                cv->addWidget(value);
            }
            sec.cells << QPair<QString, QWidget *>{title.toLower(), cell};
        }
        m_sections << sec;
    }
    m_body->setProperty("cols", cols);
    setProperty("cols", cols);
    into->addWidget(frame);
    into->addStretch();
    applyFilter();
}

void PluginFace::applyFilter() {
    const QString needle = m_find ? m_find->text().trimmed().toLower() : QString();
    const bool searching = !needle.isEmpty();
    const int cols = m_body->property("cols").toInt();
    int matches = 0;
    for (Section &s : m_sections) {
        auto *grid = static_cast<QGridLayout *>(s.grid->layout());
        while (grid->count())
            grid->takeAt(0);
        const bool inName = searching && s.lower.contains(needle);
        int k = 0, at = 0;
        for (const auto &[lower, cell] : std::as_const(s.cells)) {
            const bool hit = !searching || inName || lower.contains(needle);
            cell->setVisible(hit);
            if (!hit)
                continue;
            const int span = std::min(std::max(cell->property("span").toInt(), 1), cols);
            if (at % cols + span > cols)
                at += cols - at % cols; // to the next row
            grid->addWidget(cell, at / cols, at % cols, 1, span, Qt::AlignLeft | Qt::AlignTop);
            at += span;
            ++k;
        }
        matches += k;
        const bool open = searching || s.open;
        s.grid->setVisible(open && k > 0);
        if (s.head) {
            s.head->setVisible(k > 0);
            static_cast<QToolButton *>(s.head)->setArrowType(open ? Qt::DownArrow : Qt::RightArrow);
        }
    }
    if (m_countLabel)
        m_countLabel->setText(searching ? tr("%1 of %2 controls").arg(matches).arg(m_count)
                                        : tr("%1 controls").arg(m_count));
}
