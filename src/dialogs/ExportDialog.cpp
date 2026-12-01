// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.
// Adapted from AudiForm 2's app/src/export.rs (the dialog's layout and
// what it offers), © The Audiform2 contributors, GPL-3.0-or-later.
#include "dialogs/ExportDialog.h"

#include <QButtonGroup>
#include <QCheckBox>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QDir>
#include <QDoubleSpinBox>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPushButton>
#include <QRadioButton>
#include <QSettings>
#include <QSlider>
#include <QVBoxLayout>

namespace {
QString qs(const rust::String &s) { return QString::fromUtf8(s.data(), static_cast<qsizetype>(s.size())); }
rust::Str rs(const QByteArray &b) { return rust::Str(b.constData(), static_cast<size_t>(b.size())); }

const char *kFormats[] = {"WAV", "FLAC", "MP3"};
const char *kExt[] = {"wav", "flac", "mp3"};
constexpr int kRecent = 8;

QString rateLabel(uint32_t r) {
    if (r == 0)
        return QObject::tr("Keep");
    return r % 1000 == 0 ? QObject::tr("%1 kHz").arg(r / 1000) : QObject::tr("%1 kHz").arg(r / 1000.0, 0, 'f', 1);
}

QString bitsLabel(int b) { return b == 32 ? QObject::tr("32-bit float") : QObject::tr("%1-bit").arg(b); }
} // namespace

ExportDialog::ExportDialog(Session *session, Purpose purpose, const QString &name, const QString &folder,
                           QWidget *parent)
    : QDialog(parent), m_session(session), m_purpose(purpose) {
    static const char *titles[] = {"Save Audio As", "Save Selection As", "Export Multitrack Mixdown",
                                   "Export Track Stems"};
    setWindowTitle(tr(titles[purpose]));
    auto *v = new QVBoxLayout(this);
    auto *form = new QFormLayout;
    v->addLayout(form);

    if (purpose != Stems) {
        m_name = new QLineEdit(name, this);
        m_name->setObjectName("ExportName");
        form->addRow(tr("File name"), m_name);
        connect(m_name, &QLineEdit::textEdited, this, [this](const QString &t) {
            // Typing ".flac" or ".wav" picks the format.
            const QString ext = QFileInfo(t).suffix().toLower();
            for (int c = 0; c < 3; ++c)
                if (ext == kExt[c] && m_container->currentIndex() != c)
                    m_container->setCurrentIndex(c);
            update();
        });
    }
    auto *loc = new QHBoxLayout;
    m_folder = new QComboBox(this);
    m_folder->setObjectName("ExportFolder");
    m_folder->setEditable(true);
    m_folder->setMinimumWidth(320);
    auto *browse = new QPushButton(tr("Browse…"), this);
    loc->addWidget(m_folder, 1);
    loc->addWidget(browse);
    form->addRow(tr("Location"), loc);
    connect(browse, &QPushButton::clicked, this, [this] {
        const QString d = QFileDialog::getExistingDirectory(this, tr("Location"), m_folder->currentText());
        if (!d.isEmpty()) {
            m_folder->setCurrentText(d);
            update();
        }
    });
    connect(m_folder, &QComboBox::currentTextChanged, this, &ExportDialog::update);

    m_container = new QComboBox(this);
    m_container->setObjectName("ExportFormat");
    for (const char *f : kFormats)
        m_container->addItem(QString::fromLatin1(f));
    m_container->setItemData(2, tr("Lossy, made with the LAME encoder. Keep a WAV or FLAC master."), Qt::ToolTipRole);
    form->addRow(tr("Format"), m_container);

    if (purpose == Mixdown) {
        auto *box = new QWidget(this);
        auto *rv = new QVBoxLayout(box);
        rv->setContentsMargins(0, 0, 0, 0);
        m_range = new QButtonGroup(this);
        const QStringList names = {tr("Whole session"), tr("Time selection"), tr("Selected clips")};
        const bool has[] = {true, session->editor().mt_has_selection(), !session->editor().mt_selected_clips().empty()};
        for (int i = 0; i < 3; ++i) {
            auto *b = new QRadioButton(names[i], box);
            b->setEnabled(has[i]);
            if (!has[i])
                b->setToolTip(i == 1 ? tr("Make a time selection first") : tr("Select a clip first"));
            m_range->addButton(b, i);
            rv->addWidget(b);
        }
        m_range->button(0)->setChecked(true);
        connect(m_range, &QButtonGroup::idClicked, this, &ExportDialog::update);
        form->addRow(tr("Mix"), box);
    }

    m_rate = new QComboBox(this);
    m_rate->setObjectName("ExportRate");
    form->addRow(tr("Sample rate"), m_rate);
    m_channels = new QComboBox(this);
    m_channels->addItems({tr("Keep"), tr("Mono (mixed)"), tr("Stereo")});
    form->addRow(tr("Channels"), m_channels);
    m_bits = new QComboBox(this);
    m_bits->setObjectName("ExportBits");
    m_bitsLabel = new QLabel(tr("Bit depth"), this);
    form->addRow(m_bitsLabel, m_bits);
    m_dither = new QCheckBox(tr("Triangular (TPDF)"), this);
    m_ditherLabel = new QLabel(tr("Dither"), this);
    form->addRow(m_ditherLabel, m_dither);
    m_mp3Mode = new QComboBox(this);
    m_mp3Mode->addItems({tr("Constant bitrate (CBR)"), tr("Variable bitrate (VBR)")});
    m_modeLabel = new QLabel(tr("Mode"), this);
    form->addRow(m_modeLabel, m_mp3Mode);
    m_kbps = new QComboBox(this);
    for (uint16_t k : af2::export_mp3_kbps())
        m_kbps->addItem(tr("%1 kbps").arg(k), k);
    m_kbpsLabel = new QLabel(tr("Bitrate"), this);
    form->addRow(m_kbpsLabel, m_kbps);
    m_quality = new QSlider(Qt::Horizontal, this);
    m_quality->setRange(0, 9);
    m_quality->setToolTip(tr("V0 is the best and largest, V9 the smallest; V2 is near transparent for most music"));
    m_qualityLabel = new QLabel(tr("Quality"), this);
    form->addRow(m_qualityLabel, m_quality);
    m_flac = new QSlider(Qt::Horizontal, this);
    m_flac->setRange(0, 8);
    m_flac->setToolTip(tr("0 is fastest, 8 smallest; every level is lossless"));
    m_flacLabel = new QLabel(tr("Compression"), this);
    form->addRow(m_flacLabel, m_flac);

    auto *loudBox = new QWidget(this);
    auto *lv = new QVBoxLayout(loudBox);
    lv->setContentsMargins(0, 0, 0, 0);
    m_loudness = new QComboBox(loudBox);
    m_loudness->setObjectName("ExportLoudness");
    m_loudness->addItem(tr("Off"));
    for (const rust::String &p : af2::export_loudness_presets())
        m_loudness->addItem(qs(p));
    m_loudness->addItem(tr("Custom"));
    lv->addWidget(m_loudness);
    m_custom = new QWidget(loudBox);
    auto *ch = new QHBoxLayout(m_custom);
    ch->setContentsMargins(0, 0, 0, 0);
    m_lufs = new QDoubleSpinBox(m_custom);
    m_lufs->setRange(-40, -5);
    m_lufs->setDecimals(1);
    m_lufs->setSuffix(tr(" LUFS"));
    m_peak = new QDoubleSpinBox(m_custom);
    m_peak->setRange(-9, 0);
    m_peak->setDecimals(1);
    m_peak->setSuffix(tr(" dBTP"));
    ch->addWidget(m_lufs);
    ch->addWidget(m_peak);
    lv->addWidget(m_custom);
    auto *loudNote = new QLabel(tr("Gain only: the level moves to the target unless the true peak would pass the "
                                   "ceiling."),
                                loudBox);
    loudNote->setWordWrap(true);
    QFont small = loudNote->font();
    small.setPointSizeF(std::max(6.0, small.pointSizeF() - 1));
    loudNote->setFont(small);
    lv->addWidget(loudNote);
    form->addRow(tr("Loudness"), loudBox);
    connect(m_loudness, &QComboBox::currentIndexChanged, this, [this, loudNote](int i) {
        m_custom->setVisible(i == m_loudness->count() - 1);
        loudNote->setVisible(i != 0);
        update();
    });

    m_summary = new QLabel(this);
    m_summary->setObjectName("ExportSummary");
    m_summary->setWordWrap(true);
    auto *line = new QFrame(this);
    line->setFrameShape(QFrame::HLine);
    v->addWidget(line);
    v->addWidget(m_summary);

    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Cancel, this);
    m_go = buttons->addButton(purpose <= SaveSelection ? tr("Save") : tr("Export"), QDialogButtonBox::AcceptRole);
    m_go->setObjectName("ExportGo");
    m_go->setDefault(true);
    connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    v->addWidget(buttons);

    for (QComboBox *c : {m_rate, m_channels, m_bits, m_mp3Mode, m_kbps})
        connect(c, &QComboBox::currentIndexChanged, this, &ExportDialog::update);
    for (QSlider *s : {m_quality, m_flac})
        connect(s, &QSlider::valueChanged, this, &ExportDialog::update);
    connect(m_dither, &QCheckBox::toggled, this, &ExportDialog::update);
    for (QDoubleSpinBox *s : {m_lufs, m_peak})
        connect(s, &QDoubleSpinBox::valueChanged, this, &ExportDialog::update);
    connect(m_container, &QComboBox::currentIndexChanged, this, [this](int c) {
        if (m_loading)
            return;
        // Each format keeps its own settings.
        storeFormat();
        m_shownContainer = c;
        loadFormat();
        if (m_name) {
            const QFileInfo fi(m_name->text());
            const QString ext = fi.suffix().toLower();
            const bool audio = ext == "wav" || ext == "flac" || ext == "mp3";
            m_name->setText((audio ? fi.completeBaseName() : m_name->text()) + '.' + kExt[c]);
        }
        update();
    });

    load();
    loudNote->setVisible(m_loudness->currentIndex() != 0);
    // The location: the last folder used, else the file's or session's own.
    if (m_folder->count() == 0 || !QDir(m_folder->itemText(0)).exists())
        m_folder->insertItem(0, folder.isEmpty() ? QDir::homePath() : folder);
    if (!folder.isEmpty() && m_folder->findText(folder) < 0)
        m_folder->addItem(folder);
    m_folder->setCurrentIndex(0);
    if (m_name) {
        const QFileInfo fi(name);
        m_name->setText((fi.suffix().isEmpty() ? name : fi.completeBaseName()) + '.' +
                        kExt[m_container->currentIndex()]);
    }
    update();
}

QString ExportDialog::key() const { return m_purpose <= SaveSelection ? "saveAs" : "export"; }

void ExportDialog::load() {
    m_loading = true;
    QSettings st;
    st.beginGroup(key());
    // Save As starts from the export settings until it has its own.
    if (st.childKeys().isEmpty() && m_purpose <= SaveSelection) {
        st.endGroup();
        st.beginGroup("export");
    }
    const int defContainer = m_purpose <= SaveSelection ? 0 : 1;
    m_container->setCurrentIndex(std::clamp(st.value("container", defContainer).toInt(), 0, 2));
    m_loudness->setCurrentIndex(std::clamp(st.value("loudness", 0).toInt(), 0, m_loudness->count() - 1));
    m_lufs->setValue(st.value("lufs", -16.0).toDouble());
    m_peak->setValue(st.value("peak", -1.0).toDouble());
    for (const QString &f : st.value("recent").toStringList())
        if (QDir(f).exists())
            m_folder->addItem(f);
    if (m_range) {
        const int r = st.value("range", 0).toInt();
        if (m_range->button(r) && m_range->button(r)->isEnabled())
            m_range->button(r)->setChecked(true);
    }
    st.endGroup();
    m_custom->setVisible(m_loudness->currentIndex() == m_loudness->count() - 1);
    m_shownContainer = m_container->currentIndex();
    m_loading = false;
    loadFormat();
}

void ExportDialog::loadFormat() {
    m_loading = true;
    const int c = m_container->currentIndex();
    const bool mp3 = c == 2;
    QSettings st;
    st.beginGroup(key() + '/' + kExt[c]);
    m_rate->clear();
    for (uint32_t r : af2::export_rates(mp3))
        m_rate->addItem(rateLabel(r), r);
    m_rate->setCurrentIndex(std::max(0, m_rate->findData(st.value("rate", 0).toUInt())));
    m_channels->setCurrentIndex(std::clamp(st.value("channels", 0).toInt(), 0, 2));
    m_bits->clear();
    for (uint8_t b : af2::export_bit_depths(static_cast<uint8_t>(c)))
        m_bits->addItem(bitsLabel(b), b);
    const int defBits = c == 0 ? 24 : 16;
    m_bits->setCurrentIndex(std::max(0, m_bits->findData(st.value("bits", defBits).toInt())));
    m_dither->setChecked(st.value("dither", !mp3).toBool());
    m_flac->setValue(st.value("flacLevel", 8).toInt());
    m_mp3Mode->setCurrentIndex(st.value("mp3Vbr", false).toBool() ? 1 : 0);
    m_kbps->setCurrentIndex(std::max(0, m_kbps->findData(st.value("mp3Kbps", 320).toInt())));
    m_quality->setValue(st.value("mp3Quality", 2).toInt());
    st.endGroup();
    m_loading = false;
}

void ExportDialog::storeFormat() {
    if (m_shownContainer < 0)
        return;
    QSettings st;
    st.beginGroup(key() + '/' + kExt[m_shownContainer]);
    st.setValue("rate", m_rate->currentData().toUInt());
    st.setValue("channels", m_channels->currentIndex());
    st.setValue("bits", m_bits->currentData().toInt());
    st.setValue("dither", m_dither->isChecked());
    st.setValue("flacLevel", m_flac->value());
    st.setValue("mp3Vbr", m_mp3Mode->currentIndex() == 1);
    st.setValue("mp3Kbps", m_kbps->currentData().toInt());
    st.setValue("mp3Quality", m_quality->value());
    st.endGroup();
}

void ExportDialog::save() const {
    const_cast<ExportDialog *>(this)->storeFormat();
    QSettings st;
    st.beginGroup(key());
    st.setValue("container", m_container->currentIndex());
    st.setValue("loudness", m_loudness->currentIndex());
    st.setValue("lufs", m_lufs->value());
    st.setValue("peak", m_peak->value());
    if (m_range)
        st.setValue("range", m_range->checkedId());
    // The folder used goes first in the recent list.
    QStringList recent = st.value("recent").toStringList();
    recent.removeAll(folder());
    recent.prepend(folder());
    while (recent.size() > kRecent)
        recent.removeLast();
    st.setValue("recent", recent);
    st.endGroup();
}

af2::ExportOptions ExportDialog::options() const {
    af2::ExportOptions o{};
    o.container = static_cast<uint8_t>(m_container->currentIndex());
    o.rate = m_rate->currentData().toUInt();
    o.channels = static_cast<uint8_t>(m_channels->currentIndex());
    o.bits = static_cast<uint8_t>(m_bits->currentData().toInt());
    o.dither = m_dither->isChecked();
    o.flac_level = static_cast<uint8_t>(m_flac->value());
    o.mp3_vbr = m_mp3Mode->currentIndex() == 1;
    o.mp3_kbps = static_cast<uint16_t>(m_kbps->currentData().toInt());
    o.mp3_quality = static_cast<uint8_t>(m_quality->value());
    o.loudness = static_cast<uint8_t>(m_loudness->currentIndex());
    o.lufs = m_lufs->value();
    o.true_peak = m_peak->value();
    return o;
}

QString ExportDialog::folder() const { return m_folder->currentText().trimmed(); }
QString ExportDialog::fileName() const { return m_name ? m_name->text().trimmed() : QString(); }
int ExportDialog::range() const { return m_range ? std::max(0, m_range->checkedId()) : 0; }

af2::ExportPlan ExportDialog::plan() const {
    const QByteArray f = folder().toUtf8(), n = fileName().toUtf8();
    return m_session->editor().export_plan(static_cast<uint8_t>(m_purpose), static_cast<uint8_t>(range()), rs(f), rs(n),
                                           options());
}

void ExportDialog::update() {
    if (m_loading)
        return;
    const int c = m_container->currentIndex();
    const bool mp3 = c == 2, flac = c == 1;
    for (QWidget *w : std::initializer_list<QWidget *>{m_bits, m_bitsLabel, m_dither, m_ditherLabel})
        w->setVisible(!mp3);
    const bool vbr = m_mp3Mode->currentIndex() == 1;
    m_mp3Mode->setVisible(mp3);
    m_modeLabel->setVisible(mp3);
    m_kbps->setVisible(mp3 && !vbr);
    m_kbpsLabel->setVisible(mp3 && !vbr);
    m_quality->setVisible(mp3 && vbr);
    m_qualityLabel->setVisible(mp3 && vbr);
    m_qualityLabel->setText(tr("Quality (V%1)").arg(m_quality->value()));
    m_flac->setVisible(flac);
    m_flacLabel->setVisible(flac);
    m_flacLabel->setText(tr("Compression (%1)").arg(m_flac->value()));
    m_dither->setEnabled(m_bits->currentData().toInt() != 32);
    m_dither->setToolTip(m_dither->isEnabled() ? QString() : tr("Float files need no dither"));
    const af2::ExportPlan p = plan();
    QString text = qs(p.summary);
    if (m_purpose == Stems && !p.paths.empty())
        text = tr("Names like %1\n").arg(QFileInfo(qs(p.paths[0])).fileName()) + text;
    m_summary->setText(text);
    m_go->setEnabled(!p.nothing && !folder().isEmpty() && (m_purpose == Stems || !fileName().isEmpty()));
}

void ExportDialog::accept() {
    if (!QDir(folder()).exists()) {
        QMessageBox::warning(this, windowTitle(), tr("There is no folder %1.").arg(folder()));
        return;
    }
    const af2::ExportPlan p = plan();
    if (!p.existing.empty()) {
        QStringList names;
        for (const rust::String &e : p.existing)
            names << QFileInfo(qs(e)).fileName();
        const QString list = names.size() > 4 ? names.mid(0, 4).join("\n") + tr("\n…and %n more", nullptr, int(names.size()) - 4)
                                              : names.join("\n");
        if (QMessageBox::question(this, windowTitle(), tr("Replace the existing files?\n\n%1").arg(list),
                                  QMessageBox::Yes | QMessageBox::Cancel, QMessageBox::Cancel) != QMessageBox::Yes)
            return;
    }
    save();
    try {
        const QByteArray f = folder().toUtf8(), n = fileName().toUtf8();
        m_session->editor().export_start(static_cast<uint8_t>(m_purpose), static_cast<uint8_t>(range()), rs(f), rs(n),
                                         options());
    } catch (const rust::Error &e) {
        QMessageBox::warning(this, windowTitle(), QString::fromUtf8(e.what()));
        return;
    }
    m_session->exportStarted();
    QDialog::accept();
}
