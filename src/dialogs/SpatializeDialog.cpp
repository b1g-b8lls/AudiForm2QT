// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.
// Worded and laid out as AudiForm 2's app/src/spatialize_ui.rs (2.5.2,
// whose words are translated), © The Audiform2 contributors,
// GPL-3.0-or-later.
#include "dialogs/SpatializeDialog.h"

#include "Session.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QDoubleSpinBox>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QSignalBlocker>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>

namespace {
QString qs(const rust::String &s) { return QString::fromUtf8(s.data(), static_cast<qsizetype>(s.size())); }
struct Utf8 {
    QByteArray b;
    explicit Utf8(const QString &s) : b(s.toUtf8()) {}
    operator rust::Str() const { return rust::Str(b.constData(), static_cast<size_t>(b.size())); }
};

// A labelled row: the control, then its name (as upstream's sliders).
QWidget *row(QWidget *parent, QVBoxLayout *box, const QString &name, QWidget *w, const QString &tip = {}) {
    auto *r = new QWidget(parent);
    auto *h = new QHBoxLayout(r);
    h->setContentsMargins(0, 0, 0, 0);
    w->setParent(r);
    h->addWidget(w);
    h->addWidget(new QLabel(name, r), 1);
    if (!tip.isEmpty())
        r->setToolTip(tip);
    box->addWidget(r);
    return r;
}
} // namespace

SpatializeDialog::SpatializeDialog(Session *session, QWidget *parent) : QDialog(parent), m_session(session) {
    setWindowTitle(tr("Spatialize to Surround"));
    auto spin = [this](double lo, double hi, double step, int dec, const QString &suffix = {}) {
        auto *s = new QDoubleSpinBox(this);
        s->setRange(lo, hi);
        s->setSingleStep(step);
        s->setDecimals(dec);
        s->setSuffix(suffix);
        s->setMinimumWidth(80);
        return s;
    };
    auto *v = new QVBoxLayout(this);

    // The layout and Exact.
    auto *top = new QHBoxLayout;
    m_layout = new QComboBox(this);
    m_layout->setObjectName("SpatializeLayout");
    for (const rust::String &l : af2::space_layouts()) {
        const QString label = qs(l);
        if (label == QLatin1String("2.0"))
            continue;
        const rust::Vec<uint32_t> parts = af2::space_layout_parts(Utf8(label));
        m_layout->addItem(QStringLiteral("%1  (%2 channels)").arg(label).arg(parts.empty() ? 0 : parts[0]), label);
    }
    m_layout->setToolTip(tr("The speakers the file is written for: it gets one channel for each"));
    m_exact = new QCheckBox(tr("Exact"), this);
    m_exact->setToolTip(tr("Folding the result back to stereo gives the original exactly: whatever the upmix "
                           "changes in the fold is made up in the front pair"));
    top->addWidget(new QLabel(tr("Layout"), this));
    top->addWidget(m_layout);
    top->addWidget(m_exact);
    top->addStretch(1);
    v->addLayout(top);

    // Spot (upstream's spot_controls).
    m_x = spin(-1, 1, 0.05, 2);
    m_y = spin(-1, 1, 0.05, 2);
    m_z = spin(-100, 100, 5, 0, QStringLiteral("%"));
    m_width = spin(0, 1, 0.05, 2);
    m_rotation = spin(-180, 180, 5, 0, QStringLiteral("°"));
    m_spatialize = spin(0, 1, 0.05, 2);
    m_size = spin(0, 1, 0.05, 2);
    m_spread = spin(0, 1, 0.05, 2);
    m_lfe = spin(-60, 0, 1, 1, QStringLiteral(" dB"));
    m_mode = new QComboBox(this);
    for (const rust::String &m : af2::spatialize_modes())
        m_mode->addItem(qs(m));
    auto *spotBox = new QGroupBox(tr("Spot"), this);
    auto *sv = new QVBoxLayout(spotBox);
    row(spotBox, sv, tr("Left / right"), m_x);
    row(spotBox, sv, tr("Back / front"), m_y);
    m_heightRow = row(spotBox, sv, tr("Height"), m_z, tr("Ear level 0, ceiling 100%, below ear level down to -100%"));
    row(spotBox, sv, tr("Width"), m_width, tr("How far each side sits from the spot"));
    row(spotBox, sv, tr("Rotation"), m_rotation,
        tr("Turns the pair, clockwise seen from above (90 puts the left side in front)"));
    row(spotBox, sv, tr("Spatialize"), m_spatialize, tr("How much of the pair opens out into the room"));
    row(spotBox, sv, tr("Method"), m_mode);
    row(spotBox, sv, tr("Size"), m_size, tr("0 is a point; 1 fills the room"));
    row(spotBox, sv, tr("Spread"), m_spread, tr("How much is spread through the room as a diffuse field"));
    m_link = new QCheckBox(tr("Link"), spotBox);
    m_link->setToolTip(tr("Width, Spread, Spatialize and Ambient height move together, each from where it is"));
    sv->addWidget(m_link);
    m_diffusion = spin(0, 1, 0.05, 2);
    m_diffusionRow = row(spotBox, sv, tr("Diffusion"), m_diffusion,
                         tr("Place Elements: 0 places each part of the sound precisely; higher is smoother and "
                            "softer-edged"));

    // Centre.
    m_centre = new QGroupBox(tr("Centre"), this);
    auto *cv = new QVBoxLayout(m_centre);
    m_dialogue = spin(0, 1, 0.05, 2);
    m_divergence = spin(0, 1, 0.05, 2);
    row(m_centre, cv, tr("Dialogue focus"), m_dialogue,
        tr("What the recording has dead centre (a voice, most often) goes to the centre speaker on its own"));
    row(m_centre, cv, tr("Divergence"), m_divergence,
        tr("0 keeps the centre speaker's sound in it; 1 moves it to the front pair as a phantom centre"));
    m_centerLows = new QCheckBox(tr("Centre lows to L and R"), m_centre);
    m_centerLows->setToolTip(tr("The centre speaker's lows, below the crossover, play from the front pair"));
    cv->addWidget(m_centerLows);

    // Low frequencies.
    auto *lowBox = new QGroupBox(tr("Low frequencies"), this);
    auto *lv = new QVBoxLayout(lowBox);
    m_lfeHz = spin(40, 200, 5, 0, QStringLiteral(" Hz"));
    row(lowBox, lv, tr("Crossover"), m_lfeHz, tr("The LFE's low pass, the Split point and the centre lows' split"));
    m_lfeRow = new QWidget(lowBox);
    auto *lr = new QVBoxLayout(m_lfeRow);
    lr->setContentsMargins(0, 0, 0, 0);
    m_split = new QCheckBox(tr("Split"), m_lfeRow);
    m_split->setToolTip(tr("Every speaker's lows below the crossover move into the LFE") + QStringLiteral("\n") +
                        tr("The LFE send copies the lows into the LFE; the speakers keep theirs"));
    auto *lfeMode = new QHBoxLayout;
    lfeMode->addWidget(new QLabel(QStringLiteral("LFE"), m_lfeRow));
    lfeMode->addWidget(m_split);
    lfeMode->addStretch(1);
    lr->addLayout(lfeMode);
    row(m_lfeRow, lr, tr("LFE send"), m_lfe, tr("Also feeds the low-frequency channel (low-passed at 120 Hz). Far left is off"));
    lv->addWidget(m_lfeRow);

    // Height.
    m_heightBox = new QGroupBox(tr("Height"), this);
    auto *hv = new QVBoxLayout(m_heightBox);
    auto *direct = spin(-100, 100, 5, 0, QStringLiteral("%"));
    row(m_heightBox, hv, tr("Direct height"), direct, tr("Raises the placed sound: ear level 0, ceiling 100%"));
    connect(direct, &QDoubleSpinBox::valueChanged, m_z, &QDoubleSpinBox::setValue);
    connect(m_z, &QDoubleSpinBox::valueChanged, direct, [direct](double x) {
        const QSignalBlocker b(direct);
        direct->setValue(x);
    });
    m_heights = spin(0, 1, 0.05, 2);
    row(m_heightBox, hv, tr("Ambient height"), m_heights,
        tr("How much of the room sound (Spread, Spatialize, Place Elements' ambience) goes up to the height speakers"));
    m_keepCenter = new QCheckBox(tr("Keep the centre out of the heights"), m_heightBox);
    m_keepCenter->setToolTip(tr("The centre speaker's room sound stays at ear level (the LFE never goes up)"));
    hv->addWidget(m_keepCenter);

    // Tone.
    auto *toneBox = new QGroupBox(tr("Tone"), this);
    auto *tv = new QVBoxLayout(toneBox);
    m_rearHf = spin(-12, 0, 0.5, 1, QStringLiteral(" dB"));
    row(toneBox, tv, tr("Rear highs"), m_rearHf,
        tr("A high shelf (above about 4 kHz) on the speakers behind: softer rears draw less attention"));
    m_topHf = spin(-12, 0, 0.5, 1, QStringLiteral(" dB"));
    m_topRow = row(toneBox, tv, tr("Height highs"), m_topHf, tr("A high shelf (above about 4 kHz) on the height speakers"));

    auto *cols = new QHBoxLayout;
    auto *left = new QVBoxLayout;
    left->addWidget(spotBox);
    left->addStretch(1);
    auto *right = new QVBoxLayout;
    right->addWidget(m_centre);
    right->addWidget(lowBox);
    right->addWidget(m_heightBox);
    right->addWidget(toneBox);
    right->addStretch(1);
    cols->addLayout(left);
    cols->addLayout(right);
    v->addLayout(cols);
    m_note = new QLabel(this);
    m_note->setForegroundRole(QPalette::PlaceholderText);
    v->addWidget(m_note);

    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Cancel, this);
    QPushButton *preview = buttons->addButton(tr("Preview"), QDialogButtonBox::ActionRole);
    preview->setToolTip(tr("Plays up to 30 seconds from the selection or the playhead") + QStringLiteral(" (") +
                        tr("The result folded back to stereo, as a stereo player would play it") + QStringLiteral(")"));
    QPushButton *resetButton = buttons->addButton(tr("Reset"), QDialogButtonBox::ResetRole);
    resetButton->setToolTip(tr("Front centre, Place Elements at 75%, every upmix choice off"));
    QPushButton *apply = buttons->addButton(tr("Apply"), QDialogButtonBox::AcceptRole);
    apply->setObjectName("SpatializeApply");
    apply->setDefault(true);
    connect(preview, &QPushButton::clicked, this, [this] {
        if (m_session->isPlaying())
            m_session->stop();
        else if (!m_session->editor().spatialize_preview(Utf8(m_layout->currentData().toString()), spot(), upmix()))
            Q_EMIT m_session->message(tr("Nothing to preview (a file of up to two channels, and an audio device)."));
    });
    connect(resetButton, &QPushButton::clicked, this, &SpatializeDialog::reset);
    connect(apply, &QPushButton::clicked, this, [this] {
        if (this->apply())
            accept();
    });
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    v->addWidget(buttons);

    // Link: Width, Spread, Spatialize and Ambient height together.
    for (QDoubleSpinBox *s : {m_width, m_spread, m_spatialize, m_heights}) {
        s->setProperty("was", s->value());
        connect(s, &QDoubleSpinBox::valueChanged, this, [this, s](double) {
            const double before = s->property("was").toDouble();
            s->setProperty("was", s->value());
            linked(s, before);
        });
    }
    connect(m_mode, &QComboBox::currentIndexChanged, this, &SpatializeDialog::layoutChanged);
    connect(m_layout, &QComboBox::currentIndexChanged, this, &SpatializeDialog::layoutChanged);
    reset();
    setLayout(QStringLiteral("5.1"));
}

void SpatializeDialog::reset() {
    const af2::SpotInfo s = af2::spatialize_start();
    const af2::UpmixParams u = af2::spatialize_upmix_start();
    m_linking = true;
    m_x->setValue(s.x);
    m_y->setValue(s.y);
    m_z->setValue(s.z * 100);
    m_width->setValue(s.width);
    m_rotation->setValue(s.rotation);
    m_size->setValue(s.size);
    m_spread->setValue(s.spread);
    m_spatialize->setValue(s.spatialize);
    m_lfe->setValue(s.lfe > 0 ? std::max(-60.0, 20 * std::log10(s.lfe)) : -60.0);
    m_mode->setCurrentIndex(s.mode);
    m_exact->setChecked(u.exact);
    m_divergence->setValue(u.divergence);
    m_dialogue->setValue(u.dialogue);
    m_split->setChecked(u.lfe_split);
    m_lfeHz->setValue(u.lfe_hz);
    m_heights->setValue(u.ambient_height);
    m_diffusion->setValue(u.diffusion);
    m_centerLows->setChecked(u.center_lows);
    m_keepCenter->setChecked(u.keep_center_low);
    m_rearHf->setValue(u.rear_hf_db);
    m_topHf->setValue(u.top_hf_db);
    for (QDoubleSpinBox *w : {m_width, m_spread, m_spatialize, m_heights})
        w->setProperty("was", w->value());
    m_linking = false;
    layoutChanged();
}

void SpatializeDialog::linked(QDoubleSpinBox *moved, double before) {
    // Upstream: the others move by as much, each from where it is.
    if (m_linking || !m_link->isChecked())
        return;
    const double d = moved->value() - before;
    if (std::abs(d) < 1e-9)
        return;
    m_linking = true;
    for (QDoubleSpinBox *w : {m_width, m_spread, m_spatialize, m_heights})
        if (w != moved) {
            w->setValue(std::clamp(w->value() + d, 0.0, 1.0));
            w->setProperty("was", w->value());
        }
    m_linking = false;
}

void SpatializeDialog::layoutChanged() {
    const QString label = m_layout->currentData().toString();
    const rust::Vec<uint32_t> parts = af2::space_layout_parts(Utf8(label));
    const bool heights = parts.size() > 1 && parts[1];
    m_heightRow->setVisible(!heights);
    m_heightBox->setVisible(heights);
    m_topRow->setVisible(heights);
    m_centre->setVisible(parts.size() > 2 && parts[2]);
    m_lfeRow->setVisible(parts.size() > 3 && parts[3]);
    // Place Elements' diffusion.
    const QString steer = qs(af2::spatialize_modes()[std::min<size_t>(af2::spatialize_start().mode, af2::spatialize_modes().size() - 1)]);
    m_diffusionRow->setVisible(m_mode->currentText() == steer);
    m_note->setText(QStringLiteral("The whole file becomes %1 channels (%2). Undo puts it back.")
                        .arg(parts.empty() ? 0 : parts[0])
                        .arg(label));
}

void SpatializeDialog::setLayout(const QString &label) {
    m_layout->setCurrentIndex(std::max(0, m_layout->findData(label)));
}

af2::SpotInfo SpatializeDialog::spot() const {
    af2::SpotInfo s{};
    s.placed = true;
    s.x = m_x->value();
    s.y = m_y->value();
    s.z = m_z->value() / 100;
    s.width = m_width->value();
    s.rotation = m_rotation->value();
    s.size = m_size->value();
    s.spread = m_spread->value();
    s.spatialize = m_spatialize->value();
    s.lfe = m_lfe->value() <= -59.95 ? 0.0 : std::pow(10.0, m_lfe->value() / 20);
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
    u.center_lows = m_centerLows->isChecked();
    u.keep_center_low = m_keepCenter->isChecked();
    u.rear_hf_db = static_cast<float>(m_rearHf->value());
    u.top_hf_db = static_cast<float>(m_topHf->value());
    return u;
}

bool SpatializeDialog::apply() {
    if (m_session->isPlaying())
        m_session->stop();
    if (!m_session->editor().spatialize_file(Utf8(m_layout->currentData().toString()), spot(), upmix())) {
        Q_EMIT m_session->message(tr("Spatialize works on a file of one or two channels."));
        return false;
    }
    m_session->refreshAll();
    return true;
}
