// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.
// Adapted from AudiForm 2's app/src/sessions.rs (the Session Properties
// window), © The Audiform2 contributors, GPL-3.0-or-later.
#include "dialogs/SessionPropertiesDialog.h"

#include <QComboBox>
#include <QDateTime>
#include <QDialogButtonBox>
#include <QFileInfo>
#include <QFormLayout>
#include <QLabel>
#include <QLineEdit>
#include <QRadioButton>
#include <QVBoxLayout>

#include "Project.h"
#include "TimeFormat.h"

namespace {
QString qs(const rust::String &s) { return QString::fromUtf8(s.data(), static_cast<qsizetype>(s.size())); }
} // namespace

SessionPropertiesDialog::SessionPropertiesDialog(Project *project, QWidget *parent)
    : QDialog(parent), m_project(project) {
    setObjectName("SessionPropertiesDialog");
    setWindowTitle(tr("Session Properties"));
    const af2::SessionProps s = project->session()->editor().mt_props();
    auto *form = new QFormLayout;
    form->setHorizontalSpacing(16);
    m_name = new QLineEdit(qs(s.name), this);
    m_name->setObjectName("SessionName");
    form->addRow(tr("Name"), m_name);
    m_rate = new QComboBox(this);
    m_rate->setObjectName("SessionRate");
    for (int r : {22050, 32000, 44100, 48000, 64000, 88200, 96000, 176400, 192000})
        m_rate->addItem(tr("%1 Hz").arg(r), r);
    if (m_rate->findData(int(s.rate)) < 0)
        m_rate->addItem(tr("%1 Hz").arg(s.rate), int(s.rate));
    m_rate->setCurrentIndex(m_rate->findData(int(s.rate)));
    form->addRow(tr("Sample rate"), m_rate);
    form->addRow(tr("Bit depth"), new QLabel(tr("%1-bit").arg(s.bit_depth), this));
    form->addRow(tr("Tracks"), new QLabel(QString::number(s.tracks), this));
    form->addRow(tr("Clips"), new QLabel(QString::number(s.clips), this));
    form->addRow(tr("Files used"), new QLabel(QString::number(s.files), this));
    form->addRow(tr("Markers"), new QLabel(QString::number(s.markers), this));
    form->addRow(tr("Length"), new QLabel(formatTime(s.length), this));
    const QString path = project->path();
    auto *file = new QLabel(path.isEmpty() ? tr("Not saved yet") : path, this);
    file->setTextInteractionFlags(Qt::TextSelectableByMouse);
    form->addRow(tr("File"), file);
    QString saved = tr("Never");
    if (!path.isEmpty() && QFileInfo::exists(path))
        saved = QFileInfo(path).lastModified().toUTC().toString(QStringLiteral("yyyy-MM-dd HH-mm-ss")) + tr(" UTC");
    if (project->isDirty())
        saved = tr("%1 (changed since)").arg(saved);
    form->addRow(tr("Saved"), new QLabel(saved, this));
    auto *audio = new QVBoxLayout;
    m_folder = new QRadioButton(tr("Audio files in the session's folder (.audfrm)"), this);
    m_folder->setObjectName("StorageFolder");
    m_folder->setToolTip(tr("The session file sits beside an Audio folder holding its recordings and imported files. Audiform 1 opens it too."));
    m_pack = new QRadioButton(tr("Everything in one session file (.audpack)"), this);
    m_pack->setObjectName("StorageOneFile");
    m_pack->setToolTip(tr("The recordings and imported files go inside the session file, so one file holds the whole session. Audiform 1 can't open it."));
    (project->storage() == QLatin1String("audpack") ? m_pack : m_folder)->setChecked(true);
    m_moves = new QLabel(this);
    m_moves->setObjectName("StorageMoves");
    QFont small = m_moves->font();
    small.setPointSizeF(small.pointSizeF() * 0.85);
    m_moves->setFont(small);
    audio->addWidget(m_folder);
    audio->addWidget(m_pack);
    audio->addWidget(m_moves);
    form->addRow(tr("Audio"), audio);
    connect(m_folder, &QRadioButton::toggled, this, &SessionPropertiesDialog::updateMove);
    updateMove();

    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
    connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    connect(this, &QDialog::accepted, this, &SessionPropertiesDialog::apply);
    auto *col = new QVBoxLayout(this);
    col->addLayout(form);
    col->addWidget(buttons);
}

void SessionPropertiesDialog::updateMove() {
    const QString want = m_pack->isChecked() ? QStringLiteral("audpack") : QStringLiteral("audfrm");
    const QString path = m_project->path();
    const bool moves = want != m_project->storage() && !path.isEmpty();
    m_moves->setVisible(moves);
    if (moves)
        m_moves->setText(tr("The audio moves at the next save, to %1.")
                             .arg(QFileInfo(Project::switchedPath(path, want)).fileName()));
}

void SessionPropertiesDialog::apply() {
    const QByteArray n = m_name->text().toUtf8();
    if (m_project->session()->editor().mt_apply_props(rust::Str(n.constData(), static_cast<size_t>(n.size())),
                                                      static_cast<uint32_t>(m_rate->currentData().toInt())))
        m_project->notifyEdited();
    const QString want = m_pack->isChecked() ? QStringLiteral("audpack") : QStringLiteral("audfrm");
    if (want != m_project->storage())
        m_project->setStorage(want);
}
