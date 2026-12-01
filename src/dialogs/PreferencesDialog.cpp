// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.
#include "dialogs/PreferencesDialog.h"

#include "Session.h"
#include "rust/cxx.h"
#include "af2_bridge_cxx/lib.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QListWidget>
#include <QPushButton>
#include <QSettings>
#include <QSpinBox>
#include <QStackedWidget>
#include <QStandardPaths>
#include <QVBoxLayout>

namespace {
QString qs(const rust::String &s) { return QString::fromUtf8(s.data(), static_cast<qsizetype>(s.size())); }
rust::String rs(const QString &s) { return rust::String(s.toStdString()); }
struct Utf8 {
    QByteArray b;
    explicit Utf8(const QString &s) : b(s.toUtf8()) {}
    operator rust::Str() const { return rust::Str(b.constData(), static_cast<size_t>(b.size())); }
};

// Defaults as upstream's.
constexpr bool kAutosave = true;
constexpr int kMinutes = 2;
constexpr bool kBackups = true;
constexpr int kKeep = 10;
const int kBuffers[] = {64, 128, 256, 512, 1024, 2048, 4096};

af2::DeviceSetup savedSetup() {
    const QSettings s;
    af2::DeviceSetup d;
    d.output = rs(s.value("prefs/output").toString());
    d.input = rs(s.value("prefs/input").toString());
    d.buffer = s.value("prefs/buffer", 0).toUInt();
    d.rate = s.value("prefs/rate", 0).toUInt();
    d.left = static_cast<uint16_t>(s.value("prefs/left", 0).toUInt());
    d.right = static_cast<uint16_t>(s.value("prefs/right", 1).toUInt());
    return d;
}

void configureAutosave(Session *session) {
    const QSettings s;
    session->editor().autosave_configure(Utf8(PreferencesDialog::autosaveDir()),
                                         s.value("prefs/autosave", kAutosave).toBool(),
                                         s.value("prefs/autosaveMinutes", kMinutes).toUInt(),
                                         s.value("prefs/backups", kBackups).toBool(),
                                         s.value("prefs/backupsKeep", kKeep).toUInt());
}
} // namespace

QString PreferencesDialog::autosaveDir() {
    return QStandardPaths::writableLocation(QStandardPaths::AppDataLocation) + QStringLiteral("/autosave");
}

void PreferencesDialog::applySaved(Session *session) {
    configureAutosave(session);
    const af2::DeviceSetup d = savedSetup();
    // The defaults are what the engine opened with already.
    if (!d.output.empty() || !d.input.empty() || d.buffer || d.rate || d.left != 0 || d.right != 1)
        session->setDevices(d);
}

PreferencesDialog::PreferencesDialog(Session *session, QWidget *parent) : QDialog(parent), m_session(session) {
    setWindowTitle(tr("Preferences"));
    resize(640, 420);
    m_pages = new QListWidget(this);
    m_pages->setObjectName("PreferencesPages");
    m_pages->setMaximumWidth(170);
    m_stack = new QStackedWidget(this);
    auto add = [this](const QString &name, QWidget *page) {
        m_pages->addItem(name);
        m_stack->addWidget(page);
    };
    add(tr("General"), generalPage());
    add(tr("Audio Devices"), audioPage());
    connect(m_pages, &QListWidget::currentRowChanged, m_stack, &QStackedWidget::setCurrentIndex);
    m_pages->setCurrentRow(0);

    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel | QDialogButtonBox::Apply, this);
    connect(buttons, &QDialogButtonBox::accepted, this, [this] {
        if (apply())
            accept();
    });
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    connect(buttons->button(QDialogButtonBox::Apply), &QPushButton::clicked, this, [this] { apply(); });

    auto *h = new QHBoxLayout;
    h->addWidget(m_pages);
    h->addWidget(m_stack, 1);
    auto *v = new QVBoxLayout(this);
    v->addLayout(h, 1);
    v->addWidget(buttons);
    load();
}

void PreferencesDialog::showPage(const QString &name) {
    const auto found = m_pages->findItems(name, Qt::MatchExactly);
    if (!found.isEmpty())
        m_pages->setCurrentItem(found.first());
}

QWidget *PreferencesDialog::generalPage() {
    auto *page = new QWidget(this);
    auto *v = new QVBoxLayout(page);
    auto *auto_ = new QGroupBox(tr("Autosave"), page);
    auto *af = new QFormLayout(auto_);
    m_autosave = new QCheckBox(tr("Keep recovery copies of sessions with unsaved changes"), auto_);
    m_autosave->setObjectName("PrefAutosave");
    m_minutes = new QSpinBox(auto_);
    m_minutes->setObjectName("PrefAutosaveMinutes");
    m_minutes->setRange(1, 60);
    m_minutes->setSuffix(tr(" min"));
    af->addRow(m_autosave);
    af->addRow(tr("Every:"), m_minutes);
    auto *note = new QLabel(tr("If the app doesn't quit cleanly, the copies are offered at the next start."), auto_);
    note->setWordWrap(true);
    af->addRow(note);
    connect(m_autosave, &QCheckBox::toggled, m_minutes, &QWidget::setEnabled);

    auto *back = new QGroupBox(tr("Backups"), page);
    auto *bf = new QFormLayout(back);
    m_backups = new QCheckBox(tr("Keep backups of session files when saving over them"), back);
    m_backups->setObjectName("PrefBackups");
    m_keep = new QSpinBox(back);
    m_keep->setRange(1, 50);
    m_keep->setObjectName("PrefBackupsKeep");
    bf->addRow(m_backups);
    bf->addRow(tr("Keep the newest:"), m_keep);
    auto *bnote = new QLabel(tr("In a Backups folder beside the session."), back);
    bf->addRow(bnote);
    connect(m_backups, &QCheckBox::toggled, m_keep, &QWidget::setEnabled);

    v->addWidget(auto_);
    v->addWidget(back);
    v->addStretch();
    return page;
}

QWidget *PreferencesDialog::audioPage() {
    auto *page = new QWidget(this);
    auto *f = new QFormLayout(page);
    m_driver = new QLabel(page);
    m_output = new QComboBox(page);
    m_output->setObjectName("PrefOutput");
    m_input = new QComboBox(page);
    m_input->setObjectName("PrefInput");
    m_rate = new QComboBox(page);
    m_rate->setObjectName("PrefRate");
    m_buffer = new QComboBox(page);
    m_buffer->setObjectName("PrefBuffer");
    m_left = new QComboBox(page);
    m_left->setObjectName("PrefLeft");
    m_right = new QComboBox(page);
    m_right->setObjectName("PrefRight");
    auto *pair = new QHBoxLayout;
    pair->addWidget(new QLabel(tr("L"), page));
    pair->addWidget(m_left);
    pair->addWidget(new QLabel(tr("R"), page));
    pair->addWidget(m_right);
    pair->addStretch();
    m_deviceStatus = new QLabel(page);
    m_deviceStatus->setObjectName("PrefDeviceStatus");
    m_deviceStatus->setWordWrap(true);
    auto *refresh = new QPushButton(tr("Refresh List"), page);
    connect(refresh, &QPushButton::clicked, this, &PreferencesDialog::fillDevices);
    f->addRow(tr("Driver:"), m_driver);
    f->addRow(tr("Output:"), m_output);
    f->addRow(tr("Input (recording):"), m_input);
    f->addRow(tr("Sample rate:"), m_rate);
    f->addRow(tr("Buffer size:"), m_buffer);
    f->addRow(tr("Stereo mix on outputs:"), pair);
    f->addRow(refresh);
    f->addRow(m_deviceStatus);
    connect(m_output, &QComboBox::currentIndexChanged, this, &PreferencesDialog::fillOutputDetails);
    return page;
}

void PreferencesDialog::fillDevices() {
    const QString keepOut = m_output->currentData().toString(), keepIn = m_input->currentData().toString();
    const af2::DeviceListing l = af2::audio_devices(Utf8(QString()));
    m_driver->setText(qs(l.driver));
    {
        const QSignalBlocker b(m_output);
        m_output->clear();
        const QString def = qs(l.default_out);
        m_output->addItem(def.isEmpty() ? tr("System default") : tr("System default (%1)").arg(def), QString());
        for (size_t i = 0; i < l.outputs.size(); ++i)
            m_output->addItem(tr("%1 (%n out)", nullptr, l.output_channels[i]).arg(qs(l.outputs[i])), qs(l.outputs[i]));
        int k = m_output->findData(keepOut);
        if (k < 0 && !keepOut.isEmpty()) {
            // Chosen before and not here now: kept, for when it comes back.
            m_output->addItem(tr("%1 (not connected)").arg(keepOut), keepOut);
            k = m_output->count() - 1;
        }
        m_output->setCurrentIndex(std::max(0, k));
    }
    m_input->clear();
    const QString defIn = qs(l.default_in);
    m_input->addItem(defIn.isEmpty() ? tr("System default") : tr("System default (%1)").arg(defIn), QString());
    for (const rust::String &n : l.inputs)
        m_input->addItem(qs(n), qs(n));
    int k = m_input->findData(keepIn);
    if (k < 0 && !keepIn.isEmpty()) {
        m_input->addItem(tr("%1 (not connected)").arg(keepIn), keepIn);
        k = m_input->count() - 1;
    }
    m_input->setCurrentIndex(std::max(0, k));
    if (!qs(l.error).isEmpty())
        m_deviceStatus->setText(qs(l.error));
    fillOutputDetails();
}

void PreferencesDialog::fillOutputDetails() {
    // Rates, buffer sizes and channels of the output picked.
    const QString out = m_output->currentData().toString();
    const af2::DeviceListing l = af2::audio_devices(Utf8(out));
    const uint32_t keepRate = m_rate->count() ? m_rate->currentData().toUInt() : savedSetup().rate;
    const uint32_t keepBuf = m_buffer->count() ? m_buffer->currentData().toUInt() : savedSetup().buffer;
    m_rate->clear();
    m_rate->addItem(l.rate ? tr("Device's own (%1 Hz)").arg(l.rate) : tr("Device's own"), 0u);
    for (uint32_t r : l.rates)
        m_rate->addItem(tr("%1 Hz").arg(r), r);
    m_rate->setCurrentIndex(std::max(0, m_rate->findData(keepRate)));
    m_buffer->clear();
    m_buffer->addItem(tr("Driver's choice"), 0u);
    for (int b : kBuffers) {
        if (l.buffer_max && (static_cast<uint32_t>(b) < l.buffer_min || static_cast<uint32_t>(b) > l.buffer_max))
            continue;
        const double ms = 1000.0 * b / std::max<uint32_t>(1, l.rate ? l.rate : 48000);
        m_buffer->addItem(tr("%1 frames (%2 ms)").arg(b).arg(ms, 0, 'f', 1), static_cast<uint32_t>(b));
    }
    m_buffer->setCurrentIndex(std::max(0, m_buffer->findData(keepBuf)));
    int chans = 2;
    for (size_t i = 0; i < l.outputs.size(); ++i)
        if (out.isEmpty() ? qs(l.outputs[i]) == qs(l.default_out) : qs(l.outputs[i]) == out)
            chans = std::max<int>(2, l.output_channels[i]);
    const int keepL = m_left->count() ? m_left->currentIndex() : savedSetup().left;
    const int keepR = m_right->count() ? m_right->currentIndex() : savedSetup().right;
    m_left->clear();
    m_right->clear();
    for (int c = 0; c < chans; ++c) {
        m_left->addItem(QString::number(c + 1));
        m_right->addItem(QString::number(c + 1));
    }
    m_left->setCurrentIndex(std::clamp(keepL, 0, chans - 1));
    m_right->setCurrentIndex(std::clamp(keepR, 0, chans - 1));
}

void PreferencesDialog::load() {
    const QSettings s;
    m_autosave->setChecked(s.value("prefs/autosave", kAutosave).toBool());
    m_minutes->setValue(s.value("prefs/autosaveMinutes", kMinutes).toInt());
    m_minutes->setEnabled(m_autosave->isChecked());
    m_backups->setChecked(s.value("prefs/backups", kBackups).toBool());
    m_keep->setValue(s.value("prefs/backupsKeep", kKeep).toInt());
    m_keep->setEnabled(m_backups->isChecked());
    // The device choice as saved: listed first so it's selected.
    const af2::DeviceSetup d = savedSetup();
    m_output->addItem(QString(), qs(d.output));
    m_input->addItem(QString(), qs(d.input));
    fillDevices();
    m_deviceStatus->setText(m_session->deviceDescription());
}

bool PreferencesDialog::apply() {
    QSettings s;
    s.setValue("prefs/autosave", m_autosave->isChecked());
    s.setValue("prefs/autosaveMinutes", m_minutes->value());
    s.setValue("prefs/backups", m_backups->isChecked());
    s.setValue("prefs/backupsKeep", m_keep->value());
    configureAutosave(m_session);

    af2::DeviceSetup d;
    d.output = rs(m_output->currentData().toString());
    d.input = rs(m_input->currentData().toString());
    d.rate = m_rate->currentData().toUInt();
    d.buffer = m_buffer->currentData().toUInt();
    d.left = static_cast<uint16_t>(std::max(0, m_left->currentIndex()));
    d.right = static_cast<uint16_t>(std::max(0, m_right->currentIndex()));
    const af2::DeviceSetup was = m_session->editor().device_setup();
    const bool changed = qs(d.output) != qs(was.output) || qs(d.input) != qs(was.input) || d.rate != was.rate ||
                         d.buffer != was.buffer || d.left != was.left || d.right != was.right;
    s.setValue("prefs/output", qs(d.output));
    s.setValue("prefs/input", qs(d.input));
    s.setValue("prefs/rate", d.rate);
    s.setValue("prefs/buffer", d.buffer);
    s.setValue("prefs/left", d.left);
    s.setValue("prefs/right", d.right);
    if (!changed)
        return true;
    const bool ok = m_session->setDevices(d);
    QString status = m_session->deviceDescription();
    const QString note = qs(m_session->editor().device_note());
    if (!note.isEmpty())
        status += QStringLiteral("\n") + note;
    m_deviceStatus->setText(status);
    if (!ok)
        m_pages->setCurrentRow(1); // show why
    return ok;
}
