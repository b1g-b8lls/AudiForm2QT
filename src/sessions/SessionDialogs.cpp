// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.
// Adapted from AudiForm 2's app/src/sessions.rs (restore_window),
// app/src/archive.rs (show: Export Session Audio) and
// app/src/new_dialogs.rs (new_session_window).
#include "SessionDialogs.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDesktopServices>
#include <QDialogButtonBox>
#include <QDir>
#include <QDoubleSpinBox>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QRadioButton>
#include <QScrollArea>
#include <QTreeWidget>
#include <QUrl>
#include <QVBoxLayout>
#include <algorithm>

namespace {
// A small dimmed note under a row, as upstream's text_dim lines.
QLabel *note(const QString &text, QWidget *parent) {
    auto *l = new QLabel(text, parent);
    l->setWordWrap(true);
    QFont f = l->font();
    f.setPointSizeF(f.pointSizeF() * 0.9);
    l->setFont(f);
    l->setEnabled(false); // the theme's dim text
    return l;
}

// An indented row (upstream's add_space(20.0) before it).
QWidget *indented(QWidget *w, QWidget *parent) {
    auto *row = new QWidget(parent);
    auto *h = new QHBoxLayout(row);
    h->setContentsMargins(20, 0, 0, 0);
    h->addWidget(w);
    return row;
}
} // namespace

// --- Restore From Backup (sessions.rs restore_window) ---------------------------

RestoreBackupDialog::RestoreBackupDialog(const QString &sessionFile, const QList<Entry> &backups, QWidget *parent)
    : QDialog(parent) {
    setObjectName("RestoreBackupDialog");
    setWindowTitle(tr("Restore From Backup"));
    auto *v = new QVBoxLayout(this);
    const QString name = QFileInfo(sessionFile).fileName();
    auto *intro = new QLabel(tr("Backups of “%1”, newest first. The one you pick opens as a new session that hasn't "
                                "been saved; “%1” itself is not changed.")
                                 .arg(name),
                             this);
    intro->setWordWrap(true);
    v->addWidget(intro);
    if (backups.isEmpty()) {
        v->addWidget(note(tr("No backups of this session yet. One is made each time the session is saved over, while "
                             "Settings > Autosave > Backups is on."),
                          this));
    } else {
        auto *list = new QTreeWidget(this);
        list->setObjectName("RestoreBackupList");
        list->setRootIsDecorated(false);
        list->setAlternatingRowColors(true); // striped, as upstream's grid
        list->setSelectionMode(QAbstractItemView::NoSelection);
        list->setHeaderLabels({tr("Saved over (UTC)"), tr("Size"), QString()});
        for (const Entry &b : backups) {
            auto *it = new QTreeWidgetItem(list, {b.stamp, b.size, QString()});
            it->setToolTip(0, QDir::toNativeSeparators(b.path));
            if (b.pack)
                it->setToolTip(1, tr("The session part only: its audio comes from the session file, or from the media "
                                     "kept beside the backups"));
            auto *open = new QPushButton(tr("Open"), list);
            open->setObjectName("RestoreBackupOpen");
            connect(open, &QPushButton::clicked, this, [this, p = b.path] {
                m_chosen = p;
                accept();
            });
            list->setItemWidget(it, 2, open);
        }
        list->header()->setStretchLastSection(false);
        list->header()->setSectionResizeMode(QHeaderView::ResizeToContents);
        list->setMinimumWidth(420);
        // As tall as its rows, up to upstream's 320.
        const int rowH = list->sizeHintForRow(0) > 0 ? list->sizeHintForRow(0) : 28;
        list->setFixedHeight(std::min(320, list->header()->sizeHint().height() + rowH * int(backups.size()) + 6));
        v->addWidget(list);
    }
    auto *row = new QHBoxLayout;
    auto *show = new QPushButton(tr("Show Backups Folder"), this);
    connect(show, &QPushButton::clicked, this, [sessionFile] {
        const QFileInfo f(sessionFile);
        const QString dir = f.absolutePath() + QStringLiteral("/Backups");
        QDesktopServices::openUrl(QUrl::fromLocalFile(QFileInfo(dir).isDir() ? dir : f.absolutePath()));
    });
    auto *close = new QPushButton(tr("Close"), this);
    connect(close, &QPushButton::clicked, this, &QDialog::reject);
    row->addWidget(show);
    row->addWidget(close);
    row->addStretch(1);
    v->addLayout(row);
}

// --- Export Session Audio (archive.rs show) --------------------------------------

ExportSessionAudioDialog::ExportSessionAudioDialog(const af2::ArchiveChoices &c, const af2::ArchiveCounts &n,
                                                   const QString &folder, bool busy, QWidget *parent)
    : QDialog(parent), m_folder(folder), m_busy(busy), m_hasBuses(n.has_buses) {
    setObjectName("ExportSessionAudioDialog");
    setWindowTitle(tr("Export Session Audio"));
    setMinimumWidth(440);
    auto *v = new QVBoxLayout(this);
    auto *intro = new QLabel(tr("Writes the session's audio out as files, each kind in its own folder."), this);
    intro->setWordWrap(true);
    v->addWidget(intro);
    v->addSpacing(6);
    // The folders' names are upstream's RECORDINGS_DIR, DRY_DIR and WET_DIR.
    m_media = new QCheckBox(tr("The recordings and imported files, as they are (%1)").arg(n.files), this);
    m_media->setToolTip(tr("Each file the session holds, copied as it is, into \"%1\". Audio with no file yet is "
                           "written as FLAC (or 32-bit float WAV when it goes over full scale).")
                            .arg(QStringLiteral("Recordings")));
    m_dry = new QCheckBox(tr("Each track without effects (%1)").arg(n.tracks), this);
    m_dry->setToolTip(tr("Each track alone, its clips with their fades, gain, fader and pan, but none of its effects, "
                         "into \"%1\". Every stem starts at the session start and runs its length, so they line up.")
                          .arg(QStringLiteral("Stems without effects")));
    m_wet = new QCheckBox(tr("Each track with effects (%1)").arg(n.tracks), this);
    m_wet->setToolTip(tr("Each track alone through its own effects and clip effects, with its fader and pan, into "
                         "\"%1\". Buses and the master's effects are left out. These run a few seconds past the end "
                         "so effects ring out.")
                          .arg(QStringLiteral("Stems with effects")));
    m_flac = new QRadioButton(tr("FLAC, 24-bit"), this);
    m_float = new QRadioButton(tr("WAV, 32-bit float"), this);
    auto *fmt = new QWidget(this);
    auto *fh = new QHBoxLayout(fmt);
    fh->setContentsMargins(20, 0, 0, 0);
    fh->addWidget(m_flac);
    fh->addWidget(m_float);
    fh->addStretch(1);
    m_archive = new QCheckBox(tr("A small one-file copy of the session to send (.audarc)"), this);
    m_archive->setObjectName("ExportArchive");
    m_archive->setToolTip(tr("The session and the parts of its audio that clips play, in one small file that opens "
                             "anywhere. Opening it unpacks it into a folder beside it."));
    for (QWidget *w : {static_cast<QWidget *>(m_media), static_cast<QWidget *>(m_dry), static_cast<QWidget *>(m_wet), fmt,
                       static_cast<QWidget *>(m_archive)})
        v->addWidget(w);

    // The archive's options, shown while it is ticked.
    m_archiveOpts = new QWidget(this);
    auto *ao = new QVBoxLayout(m_archiveOpts);
    ao->setContentsMargins(20, 0, 0, 0);
    m_trim = new QCheckBox(tr("Leave out audio no clip plays"), m_archiveOpts);
    m_trim->setToolTip(tr("Only the parts of each file that clips play are kept, plus the handles below. Files nothing "
                          "plays are left out."));
    m_handles = new QDoubleSpinBox(m_archiveOpts);
    m_handles->setRange(0, 30);
    m_handles->setSingleStep(0.1);
    m_handles->setDecimals(1);
    m_handles->setSuffix(QStringLiteral(" s"));
    auto *keepRow = new QWidget(m_archiveOpts);
    auto *kh = new QHBoxLayout(keepRow);
    kh->setContentsMargins(20, 0, 0, 0);
    kh->addWidget(new QLabel(tr("Keep"), keepRow));
    kh->addWidget(m_handles);
    kh->addWidget(new QLabel(tr("either side, for later edits and fades"), keepRow));
    kh->addStretch(1);
    m_hidden = new QCheckBox(tr("Leave out parts of clips hidden under other clips"), m_archiveOpts);
    m_hidden->setToolTip(tr("Where a clip lies on top of another, the one under it plays nothing: that part is cut "
                            "away (keeping the handles above), and clips covered whole are left out."));
    m_exact = new QCheckBox(tr("Keep 32-bit float audio exact (bigger)"), m_archiveOpts);
    m_exact->setToolTip(tr("Audio stays bit for bit as FLAC when it came from 16- or 24-bit files. Float audio is "
                           "stored as 24-bit FLAC unless this is on; audio that goes over full scale always stays "
                           "float."));
    m_files = new QCheckBox(tr("Include SoundFonts and impulse responses"), m_archiveOpts);
    m_commit = new QCheckBox(tr("Render track effects into the audio (%1 tracks)").arg(n.renders), m_archiveOpts);
    m_commit->setToolTip(tr("Each track's effects, clip effects and MIDI instrument are rendered into its audio and "
                            "taken off, so the session sounds the same where they aren't installed. Faders, pans, "
                            "sends and buses stay live."));
    m_keep = new QCheckBox(tr("Keep the original tracks too, muted"), m_archiveOpts);
    m_bounce = new QCheckBox(tr("Bounce each bus to a muted track after it"), m_archiveOpts);
    m_bounce->setToolTip(tr("What plays into each bus, through its effects, as a muted track with the bus's fader, "
                            "pan and routing. Unmute it and mute the bus where the bus's effects aren't installed."));
    ao->addWidget(m_trim);
    ao->addWidget(keepRow);
    ao->addWidget(indented(m_hidden, m_archiveOpts));
    ao->addWidget(m_exact);
    ao->addWidget(m_files);
    ao->addWidget(m_commit);
    ao->addWidget(indented(m_keep, m_archiveOpts));
    ao->addWidget(indented(m_bounce, m_archiveOpts));
    v->addWidget(m_archiveOpts);

    auto *line = new QFrame(this);
    line->setFrameShape(QFrame::HLine);
    v->addWidget(line);
    auto *to = new QHBoxLayout;
    to->addWidget(new QLabel(tr("To:"), this));
    m_folderLabel = new QLabel(QDir::toNativeSeparators(m_folder), this);
    m_folderLabel->setObjectName("ExportSessionAudioFolder");
    to->addWidget(m_folderLabel, 1);
    auto *choose = new QPushButton(tr("Choose..."), this);
    connect(choose, &QPushButton::clicked, this, [this] {
        const QString f = QFileDialog::getExistingDirectory(this, tr("Choose..."), m_folder);
        if (!f.isEmpty()) {
            m_folder = f;
            m_folderLabel->setText(QDir::toNativeSeparators(f));
        }
    });
    to->addWidget(choose);
    v->addLayout(to);
    v->addWidget(note(tr("Files of the same name there are replaced."), this));
    v->addSpacing(8);
    auto *buttons = new QHBoxLayout;
    m_export = new QPushButton(tr("Export"), this);
    m_export->setObjectName("ExportSessionAudioGo");
    m_export->setDefault(true);
    QFont bf = m_export->font();
    bf.setBold(true);
    m_export->setFont(bf);
    auto *cancel = new QPushButton(tr("Cancel"), this);
    connect(m_export, &QPushButton::clicked, this, &QDialog::accept);
    connect(cancel, &QPushButton::clicked, this, &QDialog::reject);
    buttons->addWidget(m_export);
    buttons->addWidget(cancel);
    buttons->addStretch(1);
    v->addLayout(buttons);

    m_media->setChecked(c.media);
    m_dry->setChecked(c.dry);
    m_wet->setChecked(c.wet);
    (c.float_wav ? m_float : m_flac)->setChecked(true);
    m_archive->setChecked(c.archive);
    m_trim->setChecked(c.trim);
    m_handles->setValue(c.handles);
    m_hidden->setChecked(c.drop_hidden);
    m_exact->setChecked(c.exact_float);
    m_files->setChecked(c.include_files);
    m_commit->setChecked(c.commit);
    m_keep->setChecked(c.keep_originals);
    m_bounce->setChecked(c.bounce_buses);
    for (QCheckBox *b : {m_media, m_dry, m_wet, m_archive, m_trim, m_commit})
        connect(b, &QCheckBox::toggled, this, &ExportSessionAudioDialog::sync);
    sync();
}

void ExportSessionAudioDialog::sync() {
    const bool stems = m_dry->isChecked() || m_wet->isChecked();
    m_flac->setEnabled(stems);
    m_float->setEnabled(stems);
    m_archiveOpts->setVisible(m_archive->isChecked());
    m_handles->setEnabled(m_trim->isChecked());
    m_hidden->setEnabled(m_trim->isChecked());
    m_keep->setEnabled(m_commit->isChecked());
    m_bounce->setEnabled(m_commit->isChecked() && m_hasBuses);
    const bool any = m_media->isChecked() || stems || m_archive->isChecked();
    m_export->setEnabled(any && !m_busy);
    m_export->setToolTip(m_busy ? tr("An export is still running") : any ? QString() : tr("Choose something to export"));
    adjustSize();
}

af2::ArchiveChoices ExportSessionAudioDialog::choices() const {
    af2::ArchiveChoices c;
    c.media = m_media->isChecked();
    c.dry = m_dry->isChecked();
    c.wet = m_wet->isChecked();
    c.float_wav = m_float->isChecked();
    c.archive = m_archive->isChecked();
    c.trim = m_trim->isChecked();
    c.handles = m_handles->value();
    c.drop_hidden = m_hidden->isChecked();
    c.exact_float = m_exact->isChecked();
    c.include_files = m_files->isChecked();
    c.commit = m_commit->isChecked();
    c.keep_originals = m_keep->isChecked();
    c.bounce_buses = m_bounce->isChecked();
    return c;
}

// --- New Multitrack Session (new_dialogs.rs new_session_window) -------------------

NewSessionDialog::NewSessionDialog(const Choices &start, const QList<int> &rates, const QStringList &mixes,
                                   const QStringList &templates, QWidget *parent)
    : QDialog(parent) {
    setObjectName("NewSessionDialog");
    setWindowTitle(tr("New Multitrack Session"));
    auto *v = new QVBoxLayout(this);
    auto *form = new QFormLayout;
    form->setLabelAlignment(Qt::AlignRight | Qt::AlignVCenter);
    form->setHorizontalSpacing(10);
    form->setVerticalSpacing(8);
    m_name = new QLineEdit(start.name, this);
    m_name->setObjectName("NewSessionName");
    m_name->setMinimumWidth(300);
    form->addRow(tr("Session Name:"), m_name);
    auto *folderRow = new QHBoxLayout;
    m_folder = new QLineEdit(QDir::toNativeSeparators(start.folder), this);
    m_folder->setObjectName("NewSessionFolder");
    m_folder->setMinimumWidth(220);
    auto *browse = new QPushButton(tr("Browse..."), this);
    connect(browse, &QPushButton::clicked, this, [this] {
        const QString f = QFileDialog::getExistingDirectory(this, tr("Folder Location:"), QDir::fromNativeSeparators(m_folder->text()));
        if (!f.isEmpty())
            m_folder->setText(QDir::toNativeSeparators(f));
    });
    folderRow->addWidget(m_folder, 1);
    folderRow->addWidget(browse);
    form->addRow(tr("Folder Location:"), folderRow);
    m_template = new QComboBox(this);
    m_template->setObjectName("NewSessionTemplate");
    m_template->addItem(tr("None"), QString());
    for (const QString &t : templates)
        m_template->addItem(QFileInfo(t).completeBaseName(), t);
    m_template->setCurrentIndex(std::max(0, m_template->findData(start.templ)));
    form->addRow(tr("Template:"), m_template);
    auto unitRow = [this](QComboBox *box, const QString &unit) {
        auto *h = new QHBoxLayout;
        box->setMinimumWidth(160);
        h->addWidget(box);
        h->addWidget(new QLabel(unit, this));
        h->addStretch(1);
        return h;
    };
    m_rate = new QComboBox(this);
    m_rate->setObjectName("NewSessionRate");
    for (int r : rates)
        m_rate->addItem(QString::number(r), r);
    m_rate->setCurrentIndex(std::max(0, m_rate->findData(start.rate)));
    form->addRow(tr("Sample Rate:"), unitRow(m_rate, QStringLiteral("Hz")));
    m_bits = new QComboBox(this);
    m_bits->setObjectName("NewSessionBits");
    for (int b : {32, 24, 16})
        m_bits->addItem(b == 32 ? tr("32 (float)") : QString::number(b), b);
    m_bits->setCurrentIndex(std::max(0, m_bits->findData(start.bits)));
    form->addRow(tr("Bit Depth:"), unitRow(m_bits, tr("bits")));
    m_mix = new QComboBox(this);
    m_mix->setObjectName("NewSessionMix");
    m_mix->setMinimumWidth(160);
    for (const QString &m : mixes)
        m_mix->addItem(m == QLatin1String("2.0") ? tr("Stereo") : QStringLiteral("%1 (3D Space)").arg(m), m);
    m_mix->setCurrentIndex(std::max(0, m_mix->findData(start.mix)));
    auto *mixRow = new QHBoxLayout;
    mixRow->addWidget(m_mix);
    mixRow->addStretch(1);
    form->addRow(tr("Mix:"), mixRow);
    v->addLayout(form);
    m_templateNote = note(tr("The template's tracks and settings are used; its sample rate is replaced by the one above."), this);
    m_target = note(QString(), this);
    m_target->setObjectName("NewSessionTarget");
    v->addWidget(m_templateNote);
    v->addWidget(m_target);
    auto *box = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
    connect(box, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(box, &QDialogButtonBox::rejected, this, &QDialog::reject);
    v->addSpacing(8);
    v->addWidget(box);
    connect(m_name, &QLineEdit::textChanged, this, &NewSessionDialog::updateNotes);
    connect(m_folder, &QLineEdit::textChanged, this, &NewSessionDialog::updateNotes);
    connect(m_template, &QComboBox::currentIndexChanged, this, &NewSessionDialog::updateNotes);
    updateNotes();
    m_name->setFocus();
    m_name->selectAll();
}

void NewSessionDialog::updateNotes() {
    m_templateNote->setVisible(!m_template->currentData().toString().isEmpty());
    const QString target = QDir(QDir::fromNativeSeparators(m_folder->text())).filePath(m_name->text().trimmed());
    m_target->setText(QStringLiteral("Saved in %1").arg(QDir::toNativeSeparators(target)));
    adjustSize();
}

NewSessionDialog::Choices NewSessionDialog::choices() const {
    Choices c;
    c.name = m_name->text().trimmed();
    c.folder = QDir::fromNativeSeparators(m_folder->text());
    c.templ = m_template->currentData().toString();
    c.rate = m_rate->currentData().toInt();
    c.bits = m_bits->currentData().toInt();
    c.mix = m_mix->currentData().toString();
    return c;
}
