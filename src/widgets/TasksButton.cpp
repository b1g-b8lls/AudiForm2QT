// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.
#include "widgets/TasksButton.h"

#include <QGridLayout>
#include <QLabel>
#include <QPainter>
#include <QProgressBar>
#include <QPushButton>
#include <QScreen>
#include <QSet>
#include <QTimer>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>

#include "af2_bridge_cxx/lib.h"

namespace {
QString qs(const rust::String &s) { return QString::fromUtf8(s.data(), static_cast<qsizetype>(s.size())); }

// Seconds as m:ss.
QString minutes(double secs) {
    const qint64 s = std::llround(std::max(0.0, secs));
    return QStringLiteral("%1:%2").arg(s / 60).arg(s % 60, 2, 10, QLatin1Char('0'));
}

// Shown in the palette's quieter text colour (as hints are).
void quiet(QLabel *l) {
    QPalette pal = l->palette();
    pal.setColor(QPalette::WindowText, pal.color(QPalette::PlaceholderText));
    l->setPalette(pal);
}
} // namespace

TasksButton::TasksButton(QWidget *parent) : QToolButton(parent), m_timer(new QTimer(this)) {
    setObjectName("TasksButton");
    setAutoRaise(true);
    setToolButtonStyle(Qt::ToolButtonTextOnly);
    setFocusPolicy(Qt::NoFocus);
    setToolTip(tr("Tasks running in the background. Click to see them, or to cancel one."));
    hide();
    connect(this, &QToolButton::clicked, this, &TasksButton::showPopup);
    m_timer->setInterval(1000);
    connect(m_timer, &QTimer::timeout, this, &TasksButton::poll);
    m_timer->start();
}

void TasksButton::poll() {
    const rust::Vec<af2::JobInfo> jobs = af2::jobs_list();
    const bool open = m_popup && m_popup->isVisible();
    // Four times a second while something runs or the list is open.
    const int every = !jobs.empty() || open ? 250 : 1000;
    if (m_timer->interval() != every)
        m_timer->setInterval(every);
    if (jobs.empty()) {
        if (open)
            m_popup->hide();
        if (!isHidden())
            hide();
        m_fraction = -1;
        return;
    }
    // Together: the mean of those that know how far along they are.
    double sum = 0;
    int known = 0;
    for (const af2::JobInfo &j : jobs)
        if (j.fraction >= 0) {
            sum += std::min(1.0, double(j.fraction));
            ++known;
        }
    const double f = known ? sum / known : -1;
    const int n = static_cast<int>(jobs.size());
    QString text = n == 1 ? tr("1 task") : tr("%1 tasks").arg(n);
    if (f >= 0)
        text += QStringLiteral(" · %1%").arg(std::lround(f * 100));
    if (text != this->text())
        setText(text);
    if (std::abs(f - m_fraction) >= 0.005 || (f < 0) != (m_fraction < 0)) {
        m_fraction = f;
        update();
    }
    if (isHidden())
        show();
    if (open)
        fillPopup();
}

void TasksButton::paintEvent(QPaintEvent *e) {
    QToolButton::paintEvent(e);
    if (m_fraction < 0)
        return;
    // A thin bar along the bottom, in the theme's highlight.
    QPainter p(this);
    const QRectF r(2, height() - 3, (width() - 4) * std::clamp(m_fraction, 0.0, 1.0), 2);
    p.fillRect(r, palette().color(QPalette::Highlight));
}

void TasksButton::showPopup() {
    if (!m_popup) {
        m_popup = new QFrame(this, Qt::Popup);
        m_popup->setObjectName("TasksPopup");
        m_popup->setFrameShape(QFrame::StyledPanel);
        // A click on the button while the list is open only closes it.
        m_popup->setAttribute(Qt::WA_NoMouseReplay);
        auto *v = new QVBoxLayout(m_popup);
        v->setContentsMargins(10, 8, 10, 8);
        v->setSpacing(8);
        auto *head = new QLabel(tr("Tasks"), m_popup);
        QFont hf = head->font();
        hf.setBold(true);
        head->setFont(hf);
        v->addWidget(head);
        m_rows = new QVBoxLayout;
        m_rows->setSpacing(10);
        v->addLayout(m_rows);
        m_popup->setMinimumWidth(380);
    }
    fillPopup();
    if (m_rowOf.isEmpty())
        return;
    m_popup->adjustSize();
    // Above the button (the status bar is at the window's foot), kept on
    // the screen.
    QPoint at = mapToGlobal(QPoint(width() - m_popup->width(), -m_popup->height() - 2));
    if (const QScreen *sc = screen()) {
        const QRect g = sc->availableGeometry();
        at.setX(std::clamp(at.x(), g.left(), std::max(g.left(), g.right() - m_popup->width())));
        at.setY(std::clamp(at.y(), g.top(), std::max(g.top(), g.bottom() - m_popup->height())));
    }
    m_popup->move(at);
    m_popup->show();
    m_timer->setInterval(250);
}

TasksButton::Row TasksButton::addRow(quint64 id) {
    Row r;
    r.box = new QWidget(m_popup);
    r.box->setObjectName("TaskRow");
    r.box->setProperty("jobId", QVariant::fromValue(id));
    auto *g = new QGridLayout(r.box);
    g->setContentsMargins(0, 0, 0, 0);
    g->setHorizontalSpacing(8);
    g->setVerticalSpacing(3);
    r.label = new QLabel(r.box);
    r.label->setObjectName("TaskLabel");
    r.label->setTextFormat(Qt::PlainText);
    r.bar = new QProgressBar(r.box);
    r.bar->setObjectName("TaskProgress");
    r.bar->setTextVisible(false);
    r.bar->setMaximumHeight(10);
    r.status = new QLabel(r.box);
    r.status->setObjectName("TaskStatus");
    r.status->setTextFormat(Qt::PlainText);
    quiet(r.status);
    r.eta = new QLabel(r.box);
    r.eta->setObjectName("TaskEta");
    quiet(r.eta);
    r.cancel = new QPushButton(tr("Cancel"), r.box);
    r.cancel->setObjectName("TaskCancel");
    r.cancel->setFocusPolicy(Qt::NoFocus);
    connect(r.cancel, &QPushButton::clicked, this, [this, id, b = r.cancel] {
        af2::job_cancel(id);
        b->setEnabled(false);
        poll();
    });
    g->addWidget(r.label, 0, 0, 1, 2);
    g->addWidget(r.cancel, 0, 2, 2, 1, Qt::AlignVCenter);
    g->addWidget(r.bar, 1, 0, 1, 2);
    g->addWidget(r.status, 2, 0);
    g->addWidget(r.eta, 2, 1, Qt::AlignRight);
    g->setColumnStretch(0, 1);
    m_rows->addWidget(r.box);
    return r;
}

void TasksButton::fillPopup() {
    if (!m_popup)
        return;
    const rust::Vec<af2::JobInfo> jobs = af2::jobs_list();
    QSet<quint64> now;
    bool changed = false;
    for (const af2::JobInfo &j : jobs) {
        now.insert(j.id);
        auto it = m_rowOf.find(j.id);
        if (it == m_rowOf.end()) {
            it = m_rowOf.insert(j.id, addRow(j.id));
            changed = true;
        }
        Row &r = *it;
        const QString label = qs(j.label);
        if (r.label->text() != label)
            r.label->setText(label);
        if (j.fraction < 0) {
            r.bar->setRange(0, 0); // busy
        } else {
            r.bar->setRange(0, 1000);
            r.bar->setValue(static_cast<int>(std::lround(std::clamp(double(j.fraction), 0.0, 1.0) * 1000)));
        }
        const QString status = j.cancelled && !j.must_finish ? tr("Cancelling…") : qs(j.status);
        if (r.status->text() != status)
            r.status->setText(status);
        const QString eta = j.eta >= 0 && !j.cancelled ? tr("%1 left").arg(minutes(j.eta)) : QString();
        if (r.eta->text() != eta)
            r.eta->setText(eta);
        if (j.must_finish) {
            // Stopping it would lose work (a recording being written).
            r.cancel->setEnabled(false);
            r.cancel->setToolTip(tr("This task must finish: stopping it would lose work."));
        } else if (j.cancelled) {
            r.cancel->setEnabled(false);
        }
    }
    for (auto it = m_rowOf.begin(); it != m_rowOf.end();) {
        if (!now.contains(it.key())) {
            it->box->deleteLater();
            m_rows->removeWidget(it->box);
            it = m_rowOf.erase(it);
            changed = true;
        } else {
            ++it;
        }
    }
    if (changed && m_popup->isVisible()) {
        if (m_rowOf.isEmpty()) {
            m_popup->hide();
            return;
        }
        const QPoint bottomRight = m_popup->geometry().bottomRight();
        m_popup->adjustSize();
        m_popup->move(bottomRight - QPoint(m_popup->width() - 1, m_popup->height() - 1));
    }
}
