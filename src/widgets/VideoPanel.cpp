// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.
// Adapted from AudiForm 2's app/src/video.rs (`panel`, `frame`), © The
// Audiform2 contributors, GPL-3.0-or-later.
#include "widgets/VideoPanel.h"

#include <QHBoxLayout>
#include <QLabel>
#include <QPainter>
#include <QPainterPath>
#include <QTimer>
#include <QToolButton>
#include <QVBoxLayout>

#include "Session.h"
#include "af2_bridge_cxx/lib.h"

namespace {
QString qs(const rust::String &s) { return QString::fromUtf8(s.data(), static_cast<qsizetype>(s.size())); }
} // namespace

VideoPanel::VideoPanel(Session *session, QWidget *parent)
    : QWidget(parent), m_session(session), m_video(af2::video_new()), m_timer(new QTimer(this)) {
    setObjectName("VideoPanel");
    setMinimumSize(160, 120);
    auto *v = new QVBoxLayout(this);
    v->setContentsMargins(4, 4, 4, 4);
    v->setSpacing(4);
    auto *top = new QHBoxLayout;
    top->setSpacing(2);
    auto *label = new QLabel(tr("Decode at"), this);
    label->setObjectName("Hint");
    top->addWidget(label);
    top->addSpacing(4);
    // upstream's tips, per scale
    const char *tips[] = {QT_TR_NOOP("Every pixel: the sharpest picture, the most work"),
                          QT_TR_NOOP("Half the width and height: a quarter of the work"),
                          QT_TR_NOOP("A quarter of the width and height: for a slow computer or a big video")};
    const rust::Vec<rust::String> labels = af2::video_scales();
    for (size_t i = 0; i < labels.size() && i < 3; ++i) {
        auto *b = new QToolButton(this);
        b->setObjectName("Flat");
        b->setText(qs(labels[i]));
        b->setCheckable(true);
        b->setAutoRaise(true);
        b->setToolTip(tr(tips[i]));
        b->setFocusPolicy(Qt::NoFocus);
        connect(b, &QToolButton::clicked, this, [this, i] {
            m_video->set_scale(static_cast<uint8_t>(i));
            syncScale();
            tick();
        });
        m_scales << b;
        top->addWidget(b);
    }
    m_info = new QLabel(this);
    m_info->setObjectName("Hint");
    QFont small = m_info->font();
    small.setPointSizeF(std::max(7.0, small.pointSizeF() * 0.85));
    m_info->setFont(small);
    top->addSpacing(6);
    top->addWidget(m_info);
    top->addStretch(1);
    v->addLayout(top);
    m_picture = new QWidget(this);
    m_picture->setAttribute(Qt::WA_TransparentForMouseEvents);
    v->addWidget(m_picture, 1);
    syncScale();

    // The decoder runs on its own thread; this asks for what it has.
    m_timer->setInterval(16);
    connect(m_timer, &QTimer::timeout, this, &VideoPanel::tick);
    connect(session, &Session::cursorChanged, this, [this] {
        if (isVisible())
            tick();
    });
    connect(session, &Session::currentChanged, this, [this] {
        if (isVisible())
            tick();
    });
}

VideoPanel::~VideoPanel() = default;

void VideoPanel::syncScale() {
    const int cur = m_video->scale();
    for (int i = 0; i < m_scales.size(); ++i)
        m_scales[i]->setChecked(i == cur);
}

void VideoPanel::showEvent(QShowEvent *e) {
    m_timer->start();
    tick();
    QWidget::showEvent(e);
}

void VideoPanel::hideEvent(QHideEvent *e) {
    m_timer->stop();
    QWidget::hideEvent(e);
}

void VideoPanel::tick() {
    // Where the playhead is: playing, the playback position; else the
    // editor's cursor (upstream's State::position).
    const bool playing = m_session->isPlaying();
    af2::Editor &ed = m_session->editor();
    const double t = playing ? m_session->position() : m_session->isMultitrack() ? ed.mt_cursor() : m_session->cursor();
    const af2::VideoNow now = m_video->follow(ed, t, playing);
    QString note;
    bool fresh = false;
    if (!now.active) {
        note = tr("Put a video file in a session, or open one in the Waveform editor");
        m_frame = QImage();
        m_version = 0;
    } else if (!now.error.empty()) {
        note = qs(now.error);
    } else if (!now.has_frame) {
        note = tr("Loading...");
    } else if (now.version != m_version || m_frame.isNull()) {
        QImage img(int(now.width), int(now.height), QImage::Format_RGBA8888);
        if (m_video->frame_into(rust::Slice<uint8_t>(img.bits(), size_t(img.sizeInBytes())))) {
            m_frame = img;
            m_version = now.version;
            fresh = true;
        }
    }
    const QSize full = now.info_known ? QSize(int(now.info_width), int(now.info_height)) : QSize();
    fresh = fresh || full != m_full;
    m_full = full;
    m_info->setText(now.info_known ? QStringLiteral("%1x%2 · %3 fps")
                                         .arg(now.info_width)
                                         .arg(now.info_height)
                                         .arg(now.fps, 0, 'f', 3)
                                   : QString());
    const bool before = now.active && now.time < 0;
    if (fresh || note != m_note || before != m_before)
        update();
    m_note = note;
    m_before = before;
}

void VideoPanel::paintEvent(QPaintEvent *) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const QRectF r = m_picture->geometry();
    QPainterPath back;
    back.addRoundedRect(r, 3, 3);
    p.fillPath(back, Qt::black);
    QColor dim = palette().color(QPalette::PlaceholderText);
    // --- legible: the box is black on every theme; a light theme's dim
    // text (dark) gives way to a light grey there.
    if (dim.lightness() < 110)
        dim = QColor(170, 170, 180);
    // --- end legible
    auto noteText = [&](const QString &text) {
        QFont f = font();
        f.setPixelSize(12);
        p.setFont(f);
        p.setPen(dim);
        p.drawText(r.adjusted(6, 0, -6, 0), Qt::AlignCenter | Qt::TextWordWrap, text);
    };
    if (!m_note.isEmpty()) {
        noteText(m_note);
        return;
    }
    if (m_frame.isNull())
        return;
    // Fitted, with the picture's shape (the full-size one when known).
    const QSizeF shape = m_full.isValid() ? QSizeF(m_full) : QSizeF(m_frame.size());
    const double k = std::min(r.width() / shape.width(), r.height() / shape.height());
    const QSizeF size(shape.width() * k, shape.height() * k);
    const QRectF pic(r.center() - QPointF(size.width() / 2, size.height() / 2), size);
    p.setRenderHint(QPainter::SmoothPixmapTransform);
    p.drawImage(pic, m_frame);
    if (m_before) {
        p.fillRect(pic, QColor(0, 0, 0, 200));
        noteText(tr("Before the video starts"));
    }
}
