// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.
#include "dialogs/SpatializeDialog.h"

#include "Session.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QDoubleSpinBox>
#include <QFormLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QVBoxLayout>

namespace {
QString qs(const rust::String &s) { return QString::fromUtf8(s.data(), static_cast<qsizetype>(s.size())); }
struct Utf8 {
    QByteArray b;
    explicit Utf8(const QString &s) : b(s.toUtf8()) {}
    operator rust::Str() const { return rust::Str(b.constData(), static_cast<size_t>(b.size())); }
};
} // namespace

SpatializeDialog::SpatializeDialog(Session *session, QWidget *parent) : QDialog(parent), m_session(session) {
    setWindowTitle(tr("Spatialize to Surround"));
    auto spin = [this](double v, double lo, double hi, double step, const QString &suffix = {}) {
        auto *s = new QDoubleSpinBox(this);
        s->setRange(lo, hi);
        s->setSingleStep(step);
        s->setDecimals(2);
        s->setValue(v);
        s->setSuffix(suffix);
        return s;
    };
    m_layout = new QComboBox(this);
    for (const rust::String &l : af2::space_layouts())
        if (qs(l) != QLatin1String("2.0"))
            m_layout->addItem(qs(l));
    m_layout->setCurrentText(QStringLiteral("5.1"));
    m_x = spin(0, -1, 1, 0.05);
    m_y = spin(1, -1, 1, 0.05);
    m_z = spin(0, -1, 1, 0.05);
    m_width = spin(1, 0, 1, 0.05);
    m_spread = spin(0, 0, 1, 0.05);
    m_spatialize = spin(0.5, 0, 1, 0.05);
    m_lfe = spin(0, 0, 1, 0.05);
    m_mode = new QComboBox(this);
    for (const rust::String &m : af2::spatialize_modes())
        m_mode->addItem(qs(m));
    auto *spotBox = new QGroupBox(tr("Where it sits"), this);
    auto *sf = new QFormLayout(spotBox);
    sf->addRow(tr("Layout:"), m_layout);
    auto *xy = new QHBoxLayout;
    xy->addWidget(new QLabel(tr("left–right"), this));
    xy->addWidget(m_x);
    xy->addWidget(new QLabel(tr("back–front"), this));
    xy->addWidget(m_y);
    sf->addRow(tr("Spot:"), xy);
    sf->addRow(tr("Height:"), m_z);
    sf->addRow(tr("Width:"), m_width);
    sf->addRow(tr("Spread:"), m_spread);
    sf->addRow(tr("Spatialize:"), m_spatialize);
    sf->addRow(tr("Mode:"), m_mode);
    sf->addRow(tr("LFE send:"), m_lfe);

    m_exact = new QCheckBox(tr("Exact: the stereo fold is the original"), this);
    m_divergence = spin(0, 0, 1, 0.05);
    m_dialogue = spin(0, 0, 1, 0.05);
    m_split = new QCheckBox(tr("Split the lows into the LFE (otherwise copy)"), this);
    m_lfeHz = spin(120, 40, 250, 5, tr(" Hz"));
    m_heights = spin(0, 0, 1, 0.05);
    m_diffusion = spin(0, 0, 1, 0.05);
    auto *upBox = new QGroupBox(tr("Upmixing"), this);
    auto *uf = new QFormLayout(upBox);
    uf->addRow(m_exact);
    uf->addRow(tr("Centre divergence:"), m_divergence);
    uf->addRow(tr("Dialogue focus:"), m_dialogue);
    uf->addRow(m_split);
    uf->addRow(tr("LFE crossover:"), m_lfeHz);
    uf->addRow(tr("Room sound to the heights:"), m_heights);
    uf->addRow(tr("Diffusion:"), m_diffusion);

    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Cancel, this);
    QPushButton *preview = buttons->addButton(tr("▶ Preview"), QDialogButtonBox::ActionRole);
    QPushButton *apply = buttons->addButton(tr("Apply"), QDialogButtonBox::AcceptRole);
    apply->setObjectName("SpatializeApply");
    connect(preview, &QPushButton::clicked, this, [this] {
        if (m_session->isPlaying())
            m_session->stop();
        else if (!m_session->editor().spatialize_preview(Utf8(m_layout->currentText()), spot(), upmix()))
            Q_EMIT m_session->message(tr("Nothing to preview (a file of up to two channels, and an audio device)."));
    });
    connect(apply, &QPushButton::clicked, this, [this] {
        if (this->apply())
            accept();
    });
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    auto *v = new QVBoxLayout(this);
    auto *h = new QHBoxLayout;
    h->addWidget(spotBox);
    h->addWidget(upBox);
    v->addLayout(h);
    v->addWidget(new QLabel(tr("The file gains a channel per speaker; Undo takes them away."), this));
    v->addWidget(buttons);
}

void SpatializeDialog::setLayout(const QString &label) { m_layout->setCurrentText(label); }

af2::SpotInfo SpatializeDialog::spot() const {
    af2::SpotInfo s{};
    s.x = m_x->value();
    s.y = m_y->value();
    s.z = m_z->value();
    s.width = m_width->value();
    s.spread = m_spread->value();
    s.spatialize = m_spatialize->value();
    s.lfe = m_lfe->value();
    s.mode = static_cast<uint8_t>(m_mode->currentIndex());
    return s;
}

af2::UpmixParams SpatializeDialog::upmix() const {
    af2::UpmixParams u{};
    u.exact = m_exact->isChecked();
    u.divergence = static_cast<float>(m_divergence->value());
    u.dialogue = static_cast<float>(m_dialogue->value());
    u.lfe_split = m_split->isChecked();
    u.lfe_hz = static_cast<float>(m_lfeHz->value());
    u.ambient_height = static_cast<float>(m_heights->value());
    u.diffusion = static_cast<float>(m_diffusion->value());
    return u;
}

bool SpatializeDialog::apply() {
    if (m_session->isPlaying())
        m_session->stop();
    if (!m_session->editor().spatialize_file(Utf8(m_layout->currentText()), spot(), upmix())) {
        Q_EMIT m_session->message(tr("Spatialize works on a file of one or two channels."));
        return false;
    }
    m_session->refreshAll();
    return true;
}
