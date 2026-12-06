// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.
// Adapted from AudiForm 2's app/src/rack.rs (the effect window around a
// plug-in) and app/src/native_plugins.rs (save_preset), © The Audiform2
// contributors, GPL-3.0-or-later.
#include "dialogs/PluginControlsDialog.h"

#include "Project.h"
#include "Session.h"
#include "fx/PluginFace.h"
#include "fx/PluginEditorView.h" // --- chrome: native plug-ins' own panels
#include <QScreen>
#include "rust/cxx.h"
#include "af2_bridge_cxx/lib.h"

#include <QDialogButtonBox>
#include <QDir>
#include <QFileDialog>
#include <QMessageBox>
#include <QScrollArea>
#include <QVBoxLayout>

namespace {
QString qs(const rust::String &s) { return QString::fromUtf8(s.data(), static_cast<qsizetype>(s.size())); }
rust::Str rs(const QByteArray &b) { return rust::Str(b.constData(), static_cast<size_t>(b.size())); }
} // namespace

PluginControlsDialog::PluginControlsDialog(Session *session, Project *project, int kind, quint64 target, int slot,
                                           const QString &title, QWidget *parent)
    : QDialog(parent) {
    setWindowTitle(title);
    m_face = new PluginFace(session, project, kind, target, slot, this);
    auto *scroll = new QScrollArea(this);
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setWidget(m_face);
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Close, this);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::accept);
    auto *v = new QVBoxLayout(this);
    v->addWidget(scroll, 1);
    v->addWidget(buttons);
    const int cols = std::clamp(m_face->property("cols").toInt(), 4, 6);
    resize(std::max(380, cols * 104 + 60), std::min(640, 220 + (m_face->controlCount() + cols - 1) / std::max(cols, 1) * 92));
    // --- chrome: a plug-in's own panel at its preferred zoom, within the
    // screen (upstream plugin_editor.rs window_size).
    if (auto *view = m_face->findChild<PluginEditorView *>()) {
        QSize want = view->sizeHint();
        if (const QScreen *sc = screen()) {
            const QSize room = sc->availableSize() * 0.9 - QSize(40, 170);
            const double k = std::min({1.0, room.width() / double(std::max(1, want.width())),
                                       room.height() / double(std::max(1, want.height()))});
            want = QSize(int(want.width() * std::max(0.1, k)), int(want.height() * std::max(0.1, k)));
        }
        resize(want + QSize(40, 170));
    }
    // --- end chrome
}

int PluginControlsDialog::controlCount() const { return m_face->controlCount(); }

void PluginControlsDialog::saveNativePreset(Session *session, int kind, quint64 target, int slot, const QString &effect,
                                            QWidget *parent) {
    const QByteArray e = effect.toUtf8();
    const QString dir = qs(af2::native_preset_folder(rs(e)));
    QDir().mkpath(dir);
    const rust::Vec<af2::SlotInfo> s = session->editor().rack_slots(static_cast<uint8_t>(kind), target);
    const QString name = slot < static_cast<int>(s.size()) ? qs(s[slot].name) : QString();
    QString path = QFileDialog::getSaveFileName(parent, tr("Save Preset..."), dir + '/' + name + ".af2preset",
                                                QStringLiteral("AudiForm 2 native preset (*.af2preset)"));
    if (path.isEmpty())
        return;
    if (!path.endsWith(QLatin1String(".af2preset")))
        path += QLatin1String(".af2preset");
    const QByteArray b = path.toUtf8();
    try {
        session->editor().rack_native_save_preset(static_cast<uint8_t>(kind), target, static_cast<uint32_t>(slot), rs(b));
    } catch (const rust::Error &err) {
        QMessageBox::warning(parent, tr("Save Preset..."), QString::fromUtf8(err.what()));
    }
}
