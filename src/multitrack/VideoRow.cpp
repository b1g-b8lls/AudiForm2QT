// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.
// Adapted from AudiForm 2's app/src/video.rs (`row`) and track_views.rs
// (the header strip's Video track button and its film glyph), © The
// Audiform2 contributors, GPL-3.0-or-later.
#include "multitrack/VideoRow.h"

#include <QBoxLayout>
#include <QGridLayout>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QSignalBlocker>
#include <QTimer>
#include <QToolButton>
#include <QToolTip>

#include "Project.h"
#include "Session.h"
#include "Theme.h"
#include "af2_bridge_cxx/lib.h"
#include "views/TimeView.h"

#include <algorithm>
#include <cmath>

namespace {
QString qs(const rust::String &s) { return QString::fromUtf8(s.data(), static_cast<qsizetype>(s.size())); }

QColor look(const char *key, const QColor &fallback) {
    const QColor c = Theme::instance()->lookColor(key);
    return c.isValid() ? c : fallback;
}

af2::MtVideo videoOf(Project *p) { return p->hasSession() ? p->session()->editor().mt_video() : af2::MtVideo{}; }

// Upstream's film strip glyph, in the text colour (the accent when on).
QIcon filmIcon(const QPalette &pal) {
    QIcon icon;
    for (auto [state, col] : {std::pair{QIcon::Off, pal.color(QPalette::WindowText)},
                              std::pair{QIcon::On, pal.color(QPalette::Highlight)}}) {
        for (int scale : {1, 2}) {
            QPixmap px(16 * scale, 16 * scale);
            px.setDevicePixelRatio(scale);
            px.fill(Qt::transparent);
            QPainter p(&px);
            p.setRenderHint(QPainter::Antialiasing);
            p.setPen(QPen(col, 1.4));
            const QRectF f(1.5, 3, 13, 10);
            p.drawRoundedRect(f, 1.5, 1.5);
            for (int k = 0; k < 3; ++k) {
                const double x = f.left() + 3 + k * 3.5;
                p.drawLine(QPointF(x, f.top()), QPointF(x, f.top() + 2));
                p.drawLine(QPointF(x, f.bottom() - 2), QPointF(x, f.bottom()));
            }
            p.end();
            icon.addPixmap(px, QIcon::Normal, state);
        }
    }
    return icon;
}
} // namespace

// --- The header --------------------------------------------------------------------------

VideoHead::VideoHead(Project *project, QWidget *parent) : QWidget(parent), m_project(project) {
    setObjectName("VideoHead");
    setFixedHeight(VideoRow::kHeight);
    setMouseTracking(true);
}

QRect VideoHead::crossRect() const { return QRect(width() - 15 - 9, height() / 2 - 9, 18, 18); }

void VideoHead::paintEvent(QPaintEvent *) {
    QPainter p(this);
    const QPalette &pal = palette();
    const QRect r = rect();
    p.fillRect(r, pal.color(QPalette::Window));
    p.fillRect(QRect(0, 0, 4, height()), look("accent_alt", pal.color(QPalette::Link)));
    p.setPen(pal.color(QPalette::Mid));
    p.drawLine(r.bottomLeft(), r.bottomRight());
    const af2::MtVideo v = videoOf(m_project);
    QFont f = font();
    f.setPixelSize(10);
    p.setFont(f);
    p.setPen(pal.color(QPalette::PlaceholderText));
    p.drawText(QRect(12, 0, 40, height()), Qt::AlignVCenter | Qt::AlignLeft, QStringLiteral("VIDEO"));
    f.setPixelSize(12);
    p.setFont(f);
    p.setPen(pal.color(QPalette::WindowText));
    const QString path = qs(v.path);
    const QString name = path.section(QLatin1Char('/'), -1).section(QLatin1Char('\\'), -1);
    const QRect nameRect(52, 0, std::max(0, width() - 26 - 52), height());
    p.save();
    p.setClipRect(nameRect);
    p.drawText(nameRect, Qt::AlignVCenter | Qt::AlignLeft | Qt::TextSingleLine, name);
    p.restore();
    f.setPixelSize(14);
    p.setFont(f);
    p.setPen(m_crossHot ? pal.color(QPalette::WindowText) : pal.color(QPalette::PlaceholderText));
    p.drawText(crossRect(), Qt::AlignCenter, QStringLiteral("×"));
}

void VideoHead::mouseMoveEvent(QMouseEvent *e) {
    const bool hot = crossRect().contains(e->position().toPoint());
    if (hot != m_crossHot) {
        m_crossHot = hot;
        setToolTip(hot ? tr("Take the video out of the session (its sound stays)") : QString());
        update();
    }
}

void VideoHead::mousePressEvent(QMouseEvent *e) {
    if (e->button() == Qt::LeftButton && crossRect().contains(e->position().toPoint())) {
        if (m_project->session()->editor().mt_remove_video())
            m_project->notifyEdited();
    }
}

void VideoHead::leaveEvent(QEvent *e) {
    m_crossHot = false;
    update();
    QWidget::leaveEvent(e);
}

// --- The lane -----------------------------------------------------------------------------

VideoLane::VideoLane(Project *project, TimeView *view, QWidget *parent)
    : QWidget(parent), m_project(project), m_view(view), m_video(af2::video_new()) {
    setObjectName("VideoLane");
    setFixedHeight(VideoRow::kHeight);
    setCursor(Qt::OpenHandCursor);
    connect(view, &TimeView::changed, this, qOverload<>(&QWidget::update));
    // The thumbnails come in on their own thread.
    auto *timer = new QTimer(this);
    timer->setInterval(150);
    connect(timer, &QTimer::timeout, this, [this] {
        if (isVisible() && !m_done)
            poll();
    });
    timer->start();
}

VideoLane::~VideoLane() = default;

double VideoLane::timeToX(double t) const {
    return m_view->length() > 0 ? (t - m_view->start()) / m_view->length() * width() : 0.0;
}

void VideoLane::poll() {
    const af2::MtVideo v = videoOf(m_project);
    const QString path = v.present ? qs(v.path) : QString();
    if (path != m_path) {
        m_path = path;
        m_pics.clear();
        m_times.clear();
        m_count = 0;
        m_done = false;
        m_error.clear();
    }
    if (path.isEmpty())
        return;
    const af2::VideoThumbs t = m_video->thumbs(path.toStdString());
    m_step = t.step;
    m_done = t.done;
    m_error = qs(t.error);
    for (int i = m_count; i < int(t.count); ++i) {
        const af2::VideoThumb th = m_video->thumb(uint32_t(i));
        QImage img(int(th.width), int(th.height), QImage::Format_RGBA8888);
        if (!img.isNull() && m_video->thumb_into(uint32_t(i), rust::Slice<uint8_t>(img.bits(), size_t(img.sizeInBytes()))))
            m_pics.insert(i, img);
        m_times << th.time;
    }
    if (int(t.count) != m_count) {
        m_count = int(t.count);
        update();
    }
}

void VideoLane::paintEvent(QPaintEvent *) {
    QPainter p(this);
    const QPalette &pal = palette();
    const QRect lane = rect();
    p.fillRect(lane, look("wave_background", pal.color(QPalette::Base)));
    p.setPen(pal.color(QPalette::Mid));
    p.drawLine(lane.bottomLeft(), lane.bottomRight());
    const af2::MtVideo v = videoOf(m_project);
    if (!v.present)
        return;
    if (qs(v.path) != m_path)
        poll();
    p.setRenderHint(QPainter::SmoothPixmapTransform);
    const double picH = lane.height() - 4.0;
    double drawnTo = -1e300;
    for (int i = 0; i < m_times.size(); ++i) {
        const auto it = m_pics.constFind(i);
        if (it == m_pics.constEnd())
            continue;
        const double x0 = timeToX(v.start + m_times[i]);
        const double w = picH * it->width() / std::max(1, it->height());
        if (x0 + w < lane.left() || x0 > lane.right())
            continue;
        // No overlaps when zoomed out: the next picture that fits.
        if (x0 < drawnTo)
            continue;
        p.drawImage(QRectF(x0, lane.top() + 2.0, w, picH), *it);
        drawnTo = x0 + w + 1.0;
    }
    if (!m_error.isEmpty()) {
        QFont f = font();
        f.setPixelSize(11);
        p.setFont(f);
        p.setPen(pal.color(QPalette::PlaceholderText));
        p.drawText(lane.adjusted(8, 0, 0, 0), Qt::AlignVCenter | Qt::AlignLeft, m_error);
    }
    const double end = m_times.isEmpty() ? 0.0 : m_times.last() + m_step;
    // Its span.
    const double x0 = timeToX(v.start), x1 = timeToX(v.start + std::max(end, 0.1));
    QColor edge = look("accent_alt", pal.color(QPalette::Link));
    edge.setAlpha(200);
    p.setRenderHint(QPainter::Antialiasing);
    p.setPen(QPen(edge, 1));
    p.setBrush(Qt::NoBrush);
    p.drawRoundedRect(QRectF(x0, lane.top() + 1.0, x1 - x0, lane.height() - 2.0), 2, 2);
}

// Drag to move it along the timeline: one undo step, never before 0.
void VideoLane::mousePressEvent(QMouseEvent *e) {
    if (e->button() != Qt::LeftButton || !videoOf(m_project).present)
        return;
    m_dragging = true;
    m_dragX = e->position().x();
    m_project->beginLive();
    setCursor(Qt::ClosedHandCursor);
}

void VideoLane::mouseMoveEvent(QMouseEvent *e) {
    if (!m_dragging || width() <= 0)
        return;
    const double x = e->position().x();
    const double dt = (x - m_dragX) / width() * m_view->length();
    m_dragX = x;
    const af2::MtVideo v = videoOf(m_project);
    m_project->session()->editor().mt_set_video_start(std::max(0.0, v.start + dt));
    update();
}

void VideoLane::mouseReleaseEvent(QMouseEvent *e) {
    if (e->button() != Qt::LeftButton || !m_dragging)
        return;
    m_dragging = false;
    setCursor(Qt::OpenHandCursor);
    m_project->endGesture(QStringLiteral("Move Video"));
}

// --- Installing it -----------------------------------------------------------------------

void VideoRow::install(QGridLayout *grid, QWidget *corner, QWidget *ruler, Project *project, TimeView *view) {
    QWidget *owner = grid->parentWidget();
    // The corner strip and the ruler each get the row's part under them.
    auto under = [grid, owner](QWidget *top, QWidget *part) {
        auto *box = new QWidget(owner);
        auto *v = new QVBoxLayout(box);
        v->setContentsMargins(0, 0, 0, 0);
        v->setSpacing(0);
        delete grid->replaceWidget(top, box); // the old item is ours
        top->setParent(box);
        v->addWidget(top, 1);
        v->addWidget(part);
        top->show();
    };
    auto *head = new VideoHead(project, owner);
    auto *lane = new VideoLane(project, view, owner);
    under(corner, head);
    under(ruler, lane);

    // The strip's Video track button, beside the metronome, while the
    // session has a video.
    QToolButton *button = nullptr;
    if (auto *metro = corner->findChild<QToolButton *>(QStringLiteral("StripMetronome"))) {
        if (auto *strip = qobject_cast<QBoxLayout *>(corner->layout())) {
            button = new QToolButton(corner);
            button->setObjectName("StripVideo");
            button->setIcon(filmIcon(corner->palette()));
            button->setIconSize(QSize(15, 15));
            button->setFixedSize(metro->size());
            button->setCheckable(true);
            button->setFocusPolicy(Qt::NoFocus);
            button->setToolTip(QObject::tr("Video track (shows its row above the tracks; the Video panel plays it either way)"));
            strip->insertWidget(strip->indexOf(metro) + 1, button);
            QObject::connect(button, &QToolButton::clicked, button, [project](bool on) {
                if (project->session()->editor().mt_show_video(on))
                    project->notifyEdited();
            });
        }
    }
    auto sync = [project, head, lane, button] {
        const af2::MtVideo v = videoOf(project);
        head->setVisible(v.present && v.shown);
        lane->setVisible(v.present && v.shown);
        head->update();
        lane->update();
        if (button) {
            const QSignalBlocker b(button);
            button->setVisible(v.present);
            button->setChecked(v.shown);
        }
    };
    QObject::connect(project, &Project::changed, head, sync);
    QObject::connect(project, &Project::loaded, head, sync);
    sync();
}
