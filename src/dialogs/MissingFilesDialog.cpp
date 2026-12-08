// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.
#include "dialogs/MissingFilesDialog.h"

#include <QDialogButtonBox>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QFrame>
#include <QGridLayout>
#include <QLabel>
#include <QMessageBox>
#include <QPushButton>
#include <QScrollArea>
#include <QSet>
#include <QVBoxLayout>

#include "Project.h"
#include "TimeFormat.h"

namespace {
QString qs(const rust::String &s) { return QString::fromUtf8(s.data(), static_cast<qsizetype>(s.size())); }

const char *kAudioFilter = "Audio files (*.wav *.wave *.flac *.mp3 *.ogg *.oga *.opus *.mogg *.m4a *.mp4 *.aac "
                           "*.aif *.aiff *.caf *.mkv *.webm *.dts);;All files (*)";
} // namespace

bool MissingFilesDialog::offer(Project *project, QWidget *parent) {
    if (!project->hasSession() || project->session()->editor().mt_missing_media().empty())
        return false;
    // One at a time: a window still open for this session is brought up.
    if (parent)
        if (auto *open = parent->findChild<MissingFilesDialog *>(QString(), Qt::FindDirectChildrenOnly)) {
            open->refresh();
            open->raise();
            open->activateWindow();
            return true;
        }
    auto *dlg = new MissingFilesDialog(project, parent);
    dlg->setAttribute(Qt::WA_DeleteOnClose);
    dlg->open();
    return true;
}

MissingFilesDialog::MissingFilesDialog(Project *project, QWidget *parent) : QDialog(parent), m_project(project) {
    setObjectName("MissingFilesDialog");
    setWindowTitle(tr("Missing Files"));
    auto *top = new QVBoxLayout(this);
    m_intro = new QLabel(this);
    m_intro->setWordWrap(true);
    top->addWidget(m_intro);

    auto *list = new QWidget;
    auto *grid = new QGridLayout(list);
    grid->setColumnStretch(0, 1);
    grid->setHorizontalSpacing(10);
    int r = 0;
    for (const af2::MissingMedia &m : project->session()->editor().mt_missing_media()) {
        const quint64 id = m.media;
        const QString path = qs(m.path);
        auto *name = new QLabel(QStringLiteral("<b>%1</b>").arg(qs(m.name).toHtmlEscaped()), list);
        auto *where = new QLabel(path.isEmpty() ? tr("never saved to a file")
                                                : QDir::toNativeSeparators(path),
                                 list);
        where->setTextInteractionFlags(Qt::TextSelectableByMouse);
        where->setToolTip(where->text());
        QFont small = where->font();
        small.setPointSizeF(small.pointSizeF() * 0.9);
        where->setFont(small);
        where->setEnabled(false); // the dimmed text of a detail
        Row row;
        row.state = new QLabel(tr("%n clip(s), %1", nullptr, int(m.clips)).arg(formatTime(m.duration)), list);
        row.state->setMinimumWidth(row.state->fontMetrics().horizontalAdvance(tr("Found in %1").arg(QString(18, 'M'))));
        row.where = where;
        row.replace = new QPushButton(tr("Replace…"), list);
        row.replace->setObjectName(QStringLiteral("MissingReplace:%1").arg(id));
        row.replace->setToolTip(tr("Choose the file to play in its place"));
        row.blank = new QPushButton(tr("Leave Blank"), list);
        row.blank->setObjectName(QStringLiteral("MissingBlank:%1").arg(id));
        row.blank->setToolTip(tr("Its clips keep their places and play silence as long as the file was"));
        grid->addWidget(name, r, 0);
        grid->addWidget(row.state, r, 1);
        grid->addWidget(row.replace, r, 2, 2, 1);
        grid->addWidget(row.blank, r, 3, 2, 1);
        grid->addWidget(where, r + 1, 0, 1, 2);
        r += 2;
        auto *line = new QFrame(list);
        line->setFrameShape(QFrame::HLine);
        line->setFrameShadow(QFrame::Sunken);
        grid->addWidget(line, r++, 0, 1, 4);
        const QString start = path.isEmpty() ? QDir::homePath() : QFileInfo(path).absolutePath();
        connect(row.replace, &QPushButton::clicked, this, [this, id, start] {
            const QString f = QFileDialog::getOpenFileName(
                this, tr("Replace Missing File"), QFileInfo(start).isDir() ? start : QDir::homePath(), tr(kAudioFilter));
            if (!f.isEmpty())
                replace(id, f);
        });
        connect(row.blank, &QPushButton::clicked, this, [this, id] { blank(id); });
        m_row.insert(id, row);
    }
    grid->setRowStretch(r, 1);
    auto *scroll = new QScrollArea(this);
    scroll->setWidget(list);
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setMinimumWidth(qMin(list->sizeHint().width() + 24, 760));
    scroll->setMinimumHeight(qMin(list->sizeHint().height() + 8, 360));
    top->addWidget(scroll, 1);

    auto *buttons = new QDialogButtonBox(this);
    m_blankAll = buttons->addButton(tr("Leave All Blank"), QDialogButtonBox::ActionRole);
    m_blankAll->setObjectName("MissingBlankAll");
    connect(m_blankAll, &QPushButton::clicked, this, &MissingFilesDialog::blankAll);
    QPushButton *close = buttons->addButton(QDialogButtonBox::Close);
    close->setObjectName("MissingClose");
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    top->addWidget(buttons);
    refresh();
}

bool MissingFilesDialog::replace(quint64 media, const QString &path) {
    const QByteArray b = path.toUtf8();
    try {
        const quint32 more = m_project->session()->editor().mt_replace_media(media, rust::Str(b.constData(), size_t(b.size())));
        const QFontMetrics fm = fontMetrics();
        auto shortName = [&](const QString &n) { return fm.elidedText(n, Qt::ElideMiddle, fm.horizontalAdvance(QString(18, 'M'))); };
        m_done.insert(media, tr("Replaced with %1").arg(shortName(QFileInfo(path).fileName())));
        m_using.insert(media, QDir::toNativeSeparators(path));
        // The others it found beside it say so.
        if (more > 0) {
            QSet<quint64> still;
            for (const af2::MissingMedia &m : m_project->session()->editor().mt_missing_media())
                still.insert(m.media);
            const QString dir = QFileInfo(path).absolutePath();
            for (auto it = m_row.cbegin(); it != m_row.cend(); ++it)
                if (!m_done.contains(it.key()) && !still.contains(it.key())) {
                    m_done.insert(it.key(), tr("Found in %1").arg(shortName(QFileInfo(path).dir().dirName())));
                    m_using.insert(it.key(), QDir::toNativeSeparators(QDir(dir).filePath(QFileInfo(it->where->toolTip()).fileName())));
                }
        }
    } catch (const rust::Error &e) {
        QMessageBox::warning(this, tr("Replace Missing File"),
                             tr("%1 could not be used.\n\n%2").arg(QFileInfo(path).fileName(), QString::fromUtf8(e.what())));
        return false;
    }
    m_project->notifyEdited();
    m_project->session()->refreshAll();
    refresh();
    return true;
}

bool MissingFilesDialog::blank(quint64 media) {
    try {
        m_project->session()->editor().mt_blank_media(media);
    } catch (const rust::Error &e) {
        QMessageBox::warning(this, tr("Leave Blank"), QString::fromUtf8(e.what()));
        return false;
    }
    m_done.insert(media, tr("Left blank"));
    m_using.insert(media, tr("silence, written into the session's folder when it saves"));
    m_project->notifyEdited();
    m_project->session()->refreshAll();
    refresh();
    return true;
}

void MissingFilesDialog::blankAll() {
    for (const af2::MissingMedia &m : m_project->session()->editor().mt_missing_media())
        if (m_row.contains(m.media) && !blank(m.media))
            break;
}

void MissingFilesDialog::refresh() {
    QSet<quint64> still;
    for (const af2::MissingMedia &m : m_project->session()->editor().mt_missing_media())
        still.insert(m.media);
    for (auto it = m_row.begin(); it != m_row.end(); ++it) {
        const bool missing = still.contains(it.key());
        if (!missing) {
            // Found some other way (or by its neighbour) when nothing here says how.
            it->state->setText(m_done.value(it.key(), tr("Found")));
            if (m_using.contains(it.key())) {
                it->where->setText(m_using.value(it.key()));
                it->where->setToolTip(it->where->text());
            }
            it->state->setObjectName(QStringLiteral("MissingState:%1").arg(it.key()));
        }
        it->replace->setEnabled(missing);
        it->blank->setEnabled(missing);
    }
    int left = 0;
    for (auto it = m_row.cbegin(); it != m_row.cend(); ++it)
        left += still.contains(it.key());
    m_blankAll->setEnabled(left > 0);
    m_intro->setText(left > 0 ? tr("%n file(s) this session uses could not be found. Their clips play silence until you "
                                   "replace them with another file or leave them blank.",
                                   nullptr, left)
                              : tr("Every file of the session is dealt with. Save the session to keep it so."));
}
