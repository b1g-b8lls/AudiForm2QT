// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.
// Adapted from AudiForm 2's app/src/ui.rs (the status row's dropout note),
// © The Audiform2 contributors, GPL-3.0-or-later.
#include "widgets/DropoutsLabel.h"

#include <QCoreApplication>
#include <QTimer>

#include "af2_bridge_cxx/lib.h"

namespace {
QString qs(const rust::String &s) { return QString::fromUtf8(s.data(), static_cast<qsizetype>(s.size())); }
} // namespace

DropoutsLabel::DropoutsLabel(QWidget *parent) : QLabel(parent), m_timer(new QTimer(this)) {
    setObjectName("Dropouts");
    QFont f = font();
    f.setBold(true);
    setFont(f);
    hide();
    m_timer->setInterval(250);
    connect(m_timer, &QTimer::timeout, this, &DropoutsLabel::poll);
    m_timer->start();
}

void DropoutsLabel::poll() {
    const rust::Vec<rust::String> note = af2::dropouts_poll();
    if (note.empty()) {
        if (!isHidden())
            hide();
        return;
    }
    // In the theme's second accent, as upstream draws it.
    QPalette pal = palette();
    pal.setColor(QPalette::WindowText, pal.color(QPalette::LinkVisited));
    setPalette(pal);
    setText(qs(note[0]));
    QStringList lines;
    for (size_t i = 1; i + 1 < note.size(); i += 2) {
        const QByteArray meaning = qs(note[i]).toUtf8();
        lines << QStringLiteral("%1 (%2)").arg(tr(meaning.constData()), qs(note[i + 1]));
    }
    setToolTip(tr("Sound dropped just now:") + QStringLiteral("\n\n") + lines.join(QStringLiteral("\n\n")));
    if (isHidden())
        show();
}
