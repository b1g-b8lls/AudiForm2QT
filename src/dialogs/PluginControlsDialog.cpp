// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.
#include "dialogs/PluginControlsDialog.h"

#include "Project.h"
#include "Session.h"
#include "rust/cxx.h"
#include "af2_bridge_cxx/lib.h"

#include <QCheckBox>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QLabel>
#include <QLineEdit>
#include <QScrollArea>
#include <QSlider>
#include <QVBoxLayout>

#include <cmath>

PluginControlsDialog::PluginControlsDialog(Session *session, Project *project, int kind, quint64 target, int slot,
                                           const QString &title, QWidget *parent)
    : QDialog(parent), m_session(session), m_project(project), m_kind(kind), m_slot(slot), m_target(target) {
    setWindowTitle(tr("%1 (controls)").arg(title));
    auto *filter = new QLineEdit(this);
    filter->setPlaceholderText(tr("Search controls…"));
    auto *inner = new QWidget(this);
    auto *form = new QFormLayout(inner);
    const rust::Vec<af2::PluginParam> params =
        session->editor().rack_plugin_params(static_cast<uint8_t>(kind), target, static_cast<uint32_t>(slot));
    QList<QPair<QString, QWidget *>> rows;
    auto set = [this](uint32_t id, double v) {
        if (m_session->editor().rack_plugin_set_param(static_cast<uint8_t>(m_kind), m_target, static_cast<uint32_t>(m_slot), id, v) &&
            m_project && m_kind != 3)
            m_project->notifyEdited();
    };
    for (const af2::PluginParam &p : params) {
        const QString name = QString::fromUtf8(p.title.data(), static_cast<qsizetype>(p.title.size()));
        const QString units = QString::fromUtf8(p.units.data(), static_cast<qsizetype>(p.units.size()));
        const uint32_t id = p.id;
        QWidget *w;
        if (p.steps == 1) {
            auto *c = new QCheckBox(inner);
            c->setChecked(p.value >= 0.5);
            connect(c, &QCheckBox::toggled, this, [set, id](bool on) { set(id, on ? 1.0 : 0.0); });
            w = c;
        } else {
            auto *s = new QSlider(Qt::Horizontal, inner);
            const int steps = p.steps > 1 ? p.steps : 1000;
            s->setRange(0, steps);
            s->setValue(static_cast<int>(std::lround(p.value * steps)));
            connect(s, &QSlider::sliderReleased, this, [set, id, s, steps] { set(id, s->value() / double(steps)); });
            connect(s, &QSlider::valueChanged, this, [set, id, s, steps](int v) {
                if (!s->isSliderDown())
                    set(id, v / double(steps));
            });
            w = s;
        }
        const QString label = units.isEmpty() ? name : QStringLiteral("%1 (%2)").arg(name, units);
        form->addRow(label, w);
        rows << QPair<QString, QWidget *>{label, w};
        ++m_count;
    }
    if (params.empty())
        form->addRow(new QLabel(tr("This plug-in reports no controls, or is not installed."), inner));
    connect(filter, &QLineEdit::textChanged, this, [form, rows](const QString &t) {
        for (const auto &[label, w] : rows)
            form->setRowVisible(w, label.contains(t, Qt::CaseInsensitive));
    });
    auto *scroll = new QScrollArea(this);
    scroll->setWidgetResizable(true);
    scroll->setWidget(inner);
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Close, this);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::accept);
    auto *v = new QVBoxLayout(this);
    v->addWidget(filter);
    v->addWidget(scroll, 1);
    v->addWidget(buttons);
    resize(460, 520);
}
