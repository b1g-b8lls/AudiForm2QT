// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.
#include "dialogs/ClipPropertiesDialog.h"

#include <QCheckBox>
#include <QColorDialog>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QDoubleSpinBox>
#include <QFormLayout>
#include <QGridLayout>
#include <QGroupBox>
#include <QLabel>
#include <utility>
#include <QLineEdit>
#include <QPushButton>
#include <QVBoxLayout>

namespace {
QDoubleSpinBox *spin(QWidget *parent, double lo, double hi, int dec, const QString &suffix, double v) {
    auto *s = new QDoubleSpinBox(parent);
    s->setRange(lo, hi);
    s->setDecimals(dec);
    s->setSuffix(suffix);
    s->setValue(v);
    return s;
}

QString str(const rust::String &s) { return QString::fromUtf8(s.data(), static_cast<qsizetype>(s.size())); }

QString channelLabel(int k, int n) {
    if (n == 1)
        return QObject::tr("Mono");
    if (n == 2)
        return k == 0 ? QObject::tr("Left") : QObject::tr("Right");
    return QObject::tr("Channel %1").arg(k + 1);
}
} // namespace

ClipPropertiesDialog::ClipPropertiesDialog(Project *project, quint64 clip, QWidget *parent)
    : QDialog(parent), m_project(project), m_clip(clip), m_props(project->clipProps(clip)) {
    setWindowTitle(tr("Clip Properties"));
    auto *v = new QVBoxLayout(this);

    auto *general = new QGroupBox(tr("Clip"), this);
    auto *gf = new QFormLayout(general);
    m_name = new QLineEdit(str(m_props.name), general);
    gf->addRow(tr("Name"), m_name);
    auto *colorRow = new QHBoxLayout;
    m_ownColor = new QCheckBox(tr("Own colour"), general);
    m_ownColor->setChecked(m_props.has_color);
    m_colorValue = m_props.has_color ? QColor::fromRgb(m_props.color) : QColor(120, 140, 222);
    m_color = new QPushButton(general);
    m_color->setFixedWidth(48);
    auto paintColor = [this] { m_color->setStyleSheet(QStringLiteral("background:%1").arg(m_colorValue.name())); };
    paintColor();
    m_color->setEnabled(m_props.has_color);
    connect(m_ownColor, &QCheckBox::toggled, m_color, &QWidget::setEnabled);
    connect(m_color, &QPushButton::clicked, this, [this, paintColor] {
        const QColor c = QColorDialog::getColor(m_colorValue, this, tr("Clip Colour"));
        if (c.isValid()) {
            m_colorValue = c;
            paintColor();
        }
    });
    colorRow->addWidget(m_ownColor);
    colorRow->addWidget(m_color);
    colorRow->addStretch(1);
    // Worded as upstream 2.5.2's clip_props.rs, whose words are translated.
    m_ownColor->setToolTip(tr("The track's colour. Click to give the clip its own"));
    gf->addRow(tr("Clip Color"), colorRow);
    m_gain = spin(general, -96, 24, 1, tr(" dB"), m_props.gain_db);
    gf->addRow(tr("Clip Gain"), m_gain);
    auto *flags = new QHBoxLayout;
    m_muted = new QCheckBox(tr("Mute"), general);
    m_muted->setObjectName("ClipMute");
    m_muted->setChecked(m_props.muted);
    m_locked = new QCheckBox(tr("Lock in Time"), general);
    m_locked->setObjectName("ClipLock");
    m_locked->setChecked(m_props.locked);
    m_reversed = new QCheckBox(tr("Reverse"), general);
    m_reversed->setObjectName("ClipReverse");
    m_reversed->setChecked(m_props.reversed);
    m_inverted = new QCheckBox(tr("Invert Polarity"), general);
    m_inverted->setObjectName("ClipInvert");
    m_inverted->setChecked(m_props.inverted);
    for (QCheckBox *c : {m_muted, m_locked, m_reversed, m_inverted})
        flags->addWidget(c);
    gf->addRow(flags);
    v->addWidget(general);

    auto *fades = new QGroupBox(tr("Fades"), this);
    auto *fg = new QGridLayout(fades);
    m_fadeIn = spin(fades, 0, m_props.length, 3, tr(" s"), m_props.fade_in);
    m_fadeOut = spin(fades, 0, m_props.length, 3, tr(" s"), m_props.fade_out);
    m_inSkew = spin(fades, -100, 100, 0, QString(), m_props.fade_in_skew);
    m_outSkew = spin(fades, -100, 100, 0, QString(), m_props.fade_out_skew);
    m_inSkew->setToolTip(tr("Curve: positive gets loud sooner, negative later; 0 straight"));
    m_outSkew->setToolTip(m_inSkew->toolTip());
    m_inBell = new QCheckBox(tr("S-curve"), fades);
    m_inBell->setChecked(m_props.fade_in_bell);
    m_outBell = new QCheckBox(tr("S-curve"), fades);
    m_outBell->setChecked(m_props.fade_out_bell);
    fg->addWidget(new QLabel(tr("Fade in"), fades), 0, 0);
    fg->addWidget(m_fadeIn, 0, 1);
    fg->addWidget(new QLabel(tr("Curve"), fades), 0, 2);
    fg->addWidget(m_inSkew, 0, 3);
    fg->addWidget(m_inBell, 0, 4);
    fg->addWidget(new QLabel(tr("Fade out"), fades), 1, 0);
    fg->addWidget(m_fadeOut, 1, 1);
    fg->addWidget(new QLabel(tr("Curve"), fades), 1, 2);
    fg->addWidget(m_outSkew, 1, 3);
    fg->addWidget(m_outBell, 1, 4);
    v->addWidget(fades);

    auto *stretch = new QGroupBox(tr("Stretch"), this);
    auto *sf = new QFormLayout(stretch);
    m_stretchMode = new QComboBox(stretch);
    m_stretchMode->addItems({tr("Off"), tr("Live"), tr("Rendered")});
    for (auto [i, tip] : {std::pair{0, QT_TR_NOOP("Plays at its own speed and pitch")},
                          std::pair{1, QT_TR_NOOP("Worked out while playing")},
                          std::pair{2, QT_TR_NOOP("Worked out once and kept")}})
        m_stretchMode->setItemData(i, tr(tip), Qt::ToolTipRole);
    m_stretchMode->setCurrentIndex(m_props.stretch_mode);
    m_stretchKind = new QComboBox(stretch);
    m_stretchKind->addItems({tr("Monophonic"), tr("Polyphonic"), tr("Varispeed")});
    for (auto [i, tip] : {std::pair{0, QT_TR_NOOP("One voice or instrument at a time")},
                          std::pair{1, QT_TR_NOOP("Chords and full mixes")},
                          std::pair{2, QT_TR_NOOP("Tape-style: speed and pitch together")}})
        m_stretchKind->setItemData(i, tr(tip), Qt::ToolTipRole);
    m_stretchKind->setCurrentIndex(m_props.stretch_kind);
    m_ratio = spin(stretch, 25, 400, 1, tr(" %"), m_props.ratio * 100);
    m_ratio->setToolTip(tr("The clip's length on the timeline against its file's (200% plays at half speed)"));
    m_pitch = spin(stretch, -24, 24, 2, tr(" semitones"), m_props.pitch);
    m_formants = new QCheckBox(tr("Preserve Formants"), stretch);
    m_formants->setChecked(m_props.preserve_formants);
    sf->addRow(tr("Mode"), m_stretchMode);
    sf->addRow(tr("Type"), m_stretchKind);
    sf->addRow(tr("Stretch"), m_ratio);
    sf->addRow(tr("Pitch"), m_pitch);
    sf->addRow(m_formants);
    connect(m_stretchMode, &QComboBox::currentIndexChanged, this, &ClipPropertiesDialog::stretchChanged);
    connect(m_stretchKind, &QComboBox::currentIndexChanged, this, &ClipPropertiesDialog::stretchChanged);
    stretchChanged();
    v->addWidget(stretch);

    // Source Channels: a row per channel of the file.
    auto *src = new QGroupBox(tr("Source Channel Routing"), this);
    auto *sg = new QGridLayout(src);
    m_ownMap = new QCheckBox(tr("Mix the file's channels by hand"), src);
    m_ownMap->setChecked(m_props.has_map);
    sg->addWidget(m_ownMap, 0, 0, 1, 3);
    sg->addWidget(new QLabel(tr("Channel"), src), 1, 0);
    sg->addWidget(new QLabel(tr("To left"), src), 1, 1);
    sg->addWidget(new QLabel(tr("To right"), src), 1, 2);
    const int n = static_cast<int>(m_props.file_channels);
    for (int k = 0; k < n && k < 16; ++k) {
        sg->addWidget(new QLabel(channelLabel(k, n), src), k + 2, 0);
        for (int side = 0; side < 2; ++side) {
            const size_t i = static_cast<size_t>(2 * k + side);
            auto *s = spin(src, -1, 1, 2, QString(), i < m_props.channel_map.size() ? m_props.channel_map[i] : 0.0);
            s->setSingleStep(0.1);
            s->setToolTip(tr("1 all of it, 0 none; below 0 flips its polarity"));
            s->setEnabled(m_props.has_map);
            connect(m_ownMap, &QCheckBox::toggled, s, &QWidget::setEnabled);
            sg->addWidget(s, k + 2, side + 1);
            m_map << s;
        }
    }
    if (n == 0)
        src->setEnabled(false);
    v->addWidget(src);

    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
    connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    v->addWidget(buttons);
}

void ClipPropertiesDialog::stretchChanged() {
    const bool on = m_stretchMode->currentIndex() != 0;
    const bool varispeed = m_stretchKind->currentIndex() == 2;
    m_stretchKind->setEnabled(on);
    m_ratio->setEnabled(on);
    m_pitch->setEnabled(on && !varispeed); // varispeed's pitch follows the speed
    m_formants->setEnabled(on && !varispeed);
}

void ClipPropertiesDialog::accept() {
    af2::ClipProps p = m_props;
    const QByteArray name = m_name->text().trimmed().toUtf8();
    if (!name.isEmpty())
        p.name = rust::String(name.constData(), static_cast<size_t>(name.size()));
    p.has_color = m_ownColor->isChecked();
    p.color = m_colorValue.rgb() & 0xffffff;
    p.gain_db = static_cast<float>(m_gain->value());
    p.muted = m_muted->isChecked();
    p.locked = m_locked->isChecked();
    p.reversed = m_reversed->isChecked();
    p.inverted = m_inverted->isChecked();
    p.fade_in = m_fadeIn->value();
    p.fade_out = m_fadeOut->value();
    p.fade_in_skew = static_cast<float>(m_inSkew->value());
    p.fade_out_skew = static_cast<float>(m_outSkew->value());
    p.fade_in_bell = m_inBell->isChecked();
    p.fade_out_bell = m_outBell->isChecked();
    p.stretch_mode = static_cast<uint8_t>(m_stretchMode->currentIndex());
    p.stretch_kind = static_cast<uint8_t>(m_stretchKind->currentIndex());
    p.ratio = m_ratio->value() / 100.0;
    p.pitch = static_cast<float>(m_pitch->value());
    p.preserve_formants = m_formants->isChecked();
    p.has_map = m_ownMap->isChecked();
    p.channel_map.clear();
    for (QDoubleSpinBox *s : std::as_const(m_map))
        p.channel_map.push_back(static_cast<float>(s->value()));
    m_project->setClipProps(m_clip, p);
    QDialog::accept();
}
