// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.
// Adapted from AudiForm 2's app/src/plugin_editor.rs, © The Audiform2
// contributors, GPL-3.0-or-later.
#include "fx/PluginEditorView.h"

#include "Project.h"
#include "Session.h"

#include <QFontDatabase>
#include <QFontMetricsF>
#include <QHelpEvent>
#include <QLinearGradient>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QToolTip>
#include <QWheelEvent>
#include <algorithm>
#include <cmath>

namespace {
// af2_plugin's EditorInput flags (abi.rs).
constexpr quint32 kHover = 1, kDown = 1 << 1, kPressed = 1 << 2, kReleased = 1 << 3, kDouble = 1 << 4,
                  kSecondary = 1 << 5, kShift = 1 << 6, kCtrl = 1 << 7, kAlt = 1 << 8, kCommand = 1 << 9,
                  kBypassed = 1 << 10, kHasPress = 1 << 11;

QString qs(const rust::String &s) { return QString::fromUtf8(s.data(), static_cast<qsizetype>(s.size())); }

QColor argb(quint32 c) { return QColor::fromRgba(c); }

bool ok(double v) { return std::isfinite(v); }

QFont panelFont(bool mono, double px) {
    QFont f = mono ? QFontDatabase::systemFont(QFontDatabase::FixedFont) : QFont();
    f.setPixelSize(std::max(1, int(std::lround(px))));
    if (px < 1.0)
        f.setPixelSize(1);
    return f;
}

// A rectangle with its own rounding per corner (nw, ne, sw, se).
QPainterPath rounded(const QRectF &r, double nw, double ne, double sw, double se) {
    const double lim = std::min(r.width(), r.height()) / 2;
    nw = std::clamp(nw, 0.0, lim);
    ne = std::clamp(ne, 0.0, lim);
    sw = std::clamp(sw, 0.0, lim);
    se = std::clamp(se, 0.0, lim);
    QPainterPath path;
    path.moveTo(r.left() + nw, r.top());
    path.lineTo(r.right() - ne, r.top());
    if (ne > 0)
        path.arcTo(QRectF(r.right() - 2 * ne, r.top(), 2 * ne, 2 * ne), 90, -90);
    path.lineTo(r.right(), r.bottom() - se);
    if (se > 0)
        path.arcTo(QRectF(r.right() - 2 * se, r.bottom() - 2 * se, 2 * se, 2 * se), 0, -90);
    path.lineTo(r.left() + sw, r.bottom());
    if (sw > 0)
        path.arcTo(QRectF(r.left(), r.bottom() - 2 * sw, 2 * sw, 2 * sw), 270, -90);
    path.lineTo(r.left(), r.top() + nw);
    if (nw > 0)
        path.arcTo(QRectF(r.left(), r.top(), 2 * nw, 2 * nw), 180, -90);
    path.closeSubpath();
    return path;
}

Qt::CursorShape cursorOf(int c) {
    switch (c) {
    case 1: return Qt::PointingHandCursor;
    case 2: return Qt::OpenHandCursor;
    case 3: return Qt::ClosedHandCursor;
    case 4: return Qt::SizeVerCursor;
    case 5: return Qt::SizeHorCursor;
    case 6: return Qt::IBeamCursor;
    case 7: return Qt::CrossCursor;
    default: return Qt::ArrowCursor;
    }
}
} // namespace

PluginEditorView::PluginEditorView(Session *session, Project *project, int kind, quint64 target, int slot,
                                   QWidget *parent)
    : QWidget(parent), m_session(session), m_project(project), m_kind(kind), m_slot(slot), m_target(target) {
    setObjectName("PluginEditorView");
    setMouseTracking(true);
    setAttribute(Qt::WA_OpaquePaintEvent, false);
    setMinimumSize(80, 40);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
    const rust::Vec<float> size =
        session->editor().pe_size(static_cast<uint8_t>(kind), target, static_cast<uint32_t>(slot));
    if (size.size() == 3) {
        m_w = std::max(1.0f, size[0]);
        m_h = std::max(1.0f, size[1]);
        m_pref = std::max(0.05f, size[2]);
    }
    m_clock.start();
    m_repaint.setSingleShot(true);
    connect(&m_repaint, &QTimer::timeout, this, qOverload<>(&QWidget::update));
    // The fonts' widths for the panel's own text measuring: ' '..'~' at
    // 100 px, proportional then monospaced.
    for (bool mono : {false, true}) {
        const QFontMetricsF fm(panelFont(mono, 100));
        for (char c = ' '; c <= '~'; ++c)
            m_widths.push_back(static_cast<float>(fm.horizontalAdvance(QChar(c))));
    }
}

PluginEditorView::~PluginEditorView() {
    // Its window closed: the editor and its pictures go.
    if (m_session)
        m_session->editor().pe_forget(static_cast<uint8_t>(m_kind), m_target, static_cast<uint32_t>(m_slot));
}

QSize PluginEditorView::sizeHint() const {
    return QSize(int(std::lround(m_w * m_pref)), int(std::lround(m_h * m_pref)));
}

double PluginEditorView::scale() const { return std::max(0.01, std::min(width() / m_w, height() / m_h)); }

QPointF PluginEditorView::origin() const {
    const double s = scale();
    return QPointF((width() - m_w * s) / 2, (height() - m_h * s) / 2);
}

QPointF PluginEditorView::toDesign(const QPointF &p) const { return (p - origin()) / scale(); }

af2::PeInput PluginEditorView::input() {
    const double s = scale();
    const QRectF area(origin(), QSizeF(m_w * s, m_h * s));
    m_over = area.contains(m_pointer) && rect().contains(m_pointer.toPoint());
    quint32 flags = 0;
    auto set = [&flags](quint32 b, bool on) {
        if (on)
            flags |= b;
    };
    bool bypassed = false;
    {
        const rust::Vec<af2::SlotInfo> slots = m_session->editor().rack_slots(static_cast<uint8_t>(m_kind), m_target);
        if (m_slot >= 0 && m_slot < static_cast<int>(slots.size()))
            bypassed = slots[m_slot].bypass;
    }
    set(kHover, m_over);
    set(kDown, m_tracking && m_down);
    set(kPressed, m_tracking && m_pressed);
    set(kReleased, m_tracking && m_released);
    set(kDouble, m_tracking && m_double);
    set(kSecondary, m_over && m_secondary);
    set(kShift, m_mods & Qt::ShiftModifier);
    set(kCtrl, m_mods & Qt::ControlModifier);
    set(kAlt, m_mods & Qt::AltModifier);
    set(kCommand, m_mods & Qt::ControlModifier); // egui's command: Ctrl here
    set(kBypassed, bypassed);
    set(kHasPress, m_hasPress);
    const QPointF at = toDesign(m_pointer);
    const QPointF press = m_hasPress ? m_pressAt : QPointF();
    const QPointF drag = m_tracking && m_down ? m_drag / s : QPointF();
    QPointF wheel = m_over ? m_wheel : QPointF();
    if ((m_mods & Qt::ShiftModifier) && wheel.y() == 0)
        wheel.setY(wheel.x()); // knobs want a shifted wheel as it was
    af2::PeInput in{flags,
                    static_cast<float>(at.x()),
                    static_cast<float>(at.y()),
                    static_cast<float>(press.x()),
                    static_cast<float>(press.y()),
                    static_cast<float>(drag.x()),
                    static_cast<float>(drag.y()),
                    static_cast<float>(wheel.x()),
                    static_cast<float>(wheel.y()),
                    static_cast<float>(s),
                    m_clock.nsecsElapsed() / 1e9,
                    m_widths};
    return in;
}

void PluginEditorView::paintEvent(QPaintEvent *) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    p.setRenderHint(QPainter::TextAntialiasing);
    if (m_failed)
        return;
    const af2::PeInput in = input();
    // One-shot input is used up by this frame.
    if (m_tracking && m_released)
        m_tracking = false;
    m_pressed = m_released = m_double = m_secondary = false;
    m_drag = m_wheel = QPointF();
    const af2::PeFrame f =
        m_session->editor().pe_draw(static_cast<uint8_t>(m_kind), m_target, static_cast<uint32_t>(m_slot), in);
    if (!f.ok) {
        m_failed = true;
        const QString why = qs(f.failure);
        QMetaObject::invokeMethod(this, [this, why] { Q_EMIT stopped(why); }, Qt::QueuedConnection);
        return;
    }
    ++m_frames;
    m_lastOps = static_cast<int>(f.ops.size());
    p.save();
    p.setClipRect(rect());
    paintOps(p, f.ops, origin(), scale(), m_images);
    p.restore();
    if (f.edited) {
        // After the paint: the views that follow may rebuild this window.
        QMetaObject::invokeMethod(
            this,
            [this] {
                if (m_project && m_kind != 3)
                    m_project->notifyEdited();
                else if (m_kind == 3)
                    m_session->fileRackEdited();
            },
            Qt::QueuedConnection);
    }
    if (f.cursor >= 0 && (m_over || m_tracking))
        setCursor(cursorOf(f.cursor));
    else if (!m_tracking)
        unsetCursor();
    m_tip = m_over && !m_down ? qs(f.tooltip) : QString();
    if (f.repaint >= 0)
        m_repaint.start(std::max(0, int(std::lround(f.repaint * 1000))));
}

void PluginEditorView::paintOps(QPainter &p, const rust::Vec<af2::PeOp> &ops, QPointF o, double s,
                                QHash<quint32, QImage> &images) {
    auto P = [&](float x, float y) { return o + QPointF(x, y) * s; };
    auto D = [&](float v) { return ok(v) ? std::clamp(double(v) * s, 0.0, 4096.0) : 0.0; };
    auto R = [&](const rust::Vec<float> &f, size_t at) { return QRectF(P(f[at], f[at + 1]), P(f[at + 2], f[at + 3])); };
    auto pen = [&](float w, quint32 c) {
        QPen pn(argb(c), D(w));
        pn.setCapStyle(Qt::RoundCap);
        pn.setJoinStyle(Qt::RoundJoin);
        return pn;
    };
    int clips = 0;
    for (const af2::PeOp &op : ops) {
        const rust::Vec<float> &f = op.f;
        switch (op.kind) {
        case 0: // rect fill
            if (f.size() >= 8 && !op.colors.empty()) {
                p.setPen(Qt::NoPen);
                p.setBrush(argb(op.colors[0]));
                p.drawPath(rounded(R(f, 0), D(f[4]), D(f[5]), D(f[6]), D(f[7])));
            }
            break;
        case 1: // rect stroke
            if (f.size() >= 9 && !op.colors.empty()) {
                p.setPen(pen(f[8], op.colors[0]));
                p.setBrush(Qt::NoBrush);
                p.drawPath(rounded(R(f, 0), D(f[4]), D(f[5]), D(f[6]), D(f[7])));
            }
            break;
        case 2: { // gradient
            if (f.size() < 4 || op.colors.empty())
                break;
            const QRectF r = R(f, 0);
            QLinearGradient g = op.id ? QLinearGradient(r.topLeft(), r.topRight()) : QLinearGradient(r.topLeft(), r.bottomLeft());
            for (size_t k = 0; k < op.colors.size() && 4 + k < f.size(); ++k)
                if (ok(f[4 + k]))
                    g.setColorAt(std::clamp(double(f[4 + k]), 0.0, 1.0), argb(op.colors[k]));
            p.setPen(Qt::NoPen);
            p.fillRect(r, g);
            break;
        }
        case 3: { // mesh: each triangle in its vertices' mean colour
            const size_t n = f.size() / 2;
            p.setPen(Qt::NoPen);
            for (size_t t = 0; t + 2 < op.indices.size(); t += 3) {
                QPolygonF tri;
                int r = 0, g = 0, b = 0, a = 0;
                bool good = true;
                for (int k = 0; k < 3; ++k) {
                    const quint32 i = op.indices[t + k];
                    if (i >= n || i >= op.colors.size()) {
                        good = false;
                        break;
                    }
                    tri << P(f[i * 2], f[i * 2 + 1]);
                    const QColor c = argb(op.colors[i]);
                    r += c.red();
                    g += c.green();
                    b += c.blue();
                    a += c.alpha();
                }
                if (!good)
                    continue;
                p.setBrush(QColor(r / 3, g / 3, b / 3, a / 3));
                p.drawPolygon(tri);
            }
            break;
        }
        case 4: { // line
            if (f.size() < 5 || op.colors.empty())
                break;
            QPolygonF pts;
            for (size_t k = 1; k + 1 < f.size(); k += 2)
                pts << P(f[k], f[k + 1]);
            p.setPen(pen(f[0], op.colors[0]));
            p.setBrush(Qt::NoBrush);
            if (op.id)
                p.drawPolygon(pts);
            else
                p.drawPolyline(pts);
            break;
        }
        case 5: // circle fill
            if (f.size() >= 3 && !op.colors.empty()) {
                p.setPen(Qt::NoPen);
                p.setBrush(argb(op.colors[0]));
                p.drawEllipse(P(f[0], f[1]), D(f[2]), D(f[2]));
            }
            break;
        case 6: // circle stroke
            if (f.size() >= 4 && !op.colors.empty()) {
                p.setPen(pen(f[3], op.colors[0]));
                p.setBrush(Qt::NoBrush);
                p.drawEllipse(P(f[0], f[1]), D(f[2]), D(f[2]));
            }
            break;
        case 7: { // arc (angles in radians, y down, as egui)
            if (f.size() < 6 || op.colors.empty() || !ok(f[3]) || !ok(f[4]))
                break;
            const QPointF c = P(f[0], f[1]);
            const double r = D(f[2]);
            const double sweep = std::clamp(double(f[4] - f[3]), -2 * M_PI, 2 * M_PI);
            const int n = std::clamp(int(std::ceil(std::abs(sweep) * r / 3.0)), 4, 256);
            QPolygonF pts;
            for (int k = 0; k <= n; ++k) {
                const double a = f[3] + sweep * k / n;
                pts << c + QPointF(std::cos(a), std::sin(a)) * r;
            }
            p.setPen(pen(f[5], op.colors[0]));
            p.setBrush(Qt::NoBrush);
            p.drawPolyline(pts);
            break;
        }
        case 8: { // convex polygon
            if (f.size() < 7 || op.colors.size() < 2)
                break;
            QPolygonF pts;
            for (size_t k = 1; k + 1 < f.size(); k += 2)
                pts << P(f[k], f[k + 1]);
            p.setBrush(argb(op.colors[0]));
            p.setPen(f[0] > 0 ? pen(f[0], op.colors[1]) : QPen(Qt::NoPen));
            p.drawPolygon(pts);
            break;
        }
        case 9: { // text
            if (f.size() < 3 || op.colors.empty() || op.text.empty())
                break;
            const double px = D(f[2]);
            if (px < 1.0 || px > 512.0)
                break;
            const QString text = qs(op.text);
            const QFont font = panelFont((op.id >> 16) & 1, px);
            const QFontMetricsF fm(font);
            const double w = fm.horizontalAdvance(text), h = fm.height();
            const int ha = op.id & 0xFF, va = (op.id >> 8) & 0xFF;
            const QPointF at = P(f[0], f[1]);
            const double x = at.x() - w * std::min(ha, 2) / 2.0;
            const double y = at.y() - h * std::min(va, 2) / 2.0;
            p.setFont(font);
            p.setPen(argb(op.colors[0]));
            p.drawText(QPointF(x, y + fm.ascent()), text);
            break;
        }
        case 10: { // picture upload
            if (f.size() < 2)
                break;
            const int w = int(f[0]), h = int(f[1]);
            if (w <= 0 || h <= 0 || op.bytes.size() < size_t(w) * h * 4)
                break;
            images.insert(op.id, QImage(op.bytes.data(), w, h, w * 4, QImage::Format_RGBA8888).copy());
            break;
        }
        case 11: { // picture
            const auto it = images.constFind(op.id);
            if (it == images.constEnd() || f.size() < 8)
                break;
            const QImage &img = *it;
            const QRectF src(f[4] * img.width(), f[5] * img.height(), (f[6] - f[4]) * img.width(),
                             (f[7] - f[5]) * img.height());
            const QColor tint = op.colors.empty() ? QColor(Qt::white) : argb(op.colors[0]);
            p.save();
            p.setOpacity(tint.alphaF());
            p.drawImage(R(f, 0), img, src);
            p.restore();
            break;
        }
        case 12: // clip push
            if (f.size() >= 4) {
                p.save();
                p.setClipRect(R(f, 0), Qt::IntersectClip);
                ++clips;
            }
            break;
        case 13: // clip pop
            if (clips > 0) {
                p.restore();
                --clips;
            }
            break;
        default:
            break;
        }
    }
    while (clips-- > 0)
        p.restore();
}

// --- Input -------------------------------------------------------------------

void PluginEditorView::mousePressEvent(QMouseEvent *e) {
    m_pointer = e->position();
    m_mods = e->modifiers();
    if (e->button() == Qt::LeftButton) {
        const QRectF area(origin(), QSizeF(m_w * scale(), m_h * scale()));
        if (area.contains(m_pointer)) {
            m_tracking = true;
            m_pressed = true;
            m_down = true;
            m_hasPress = true;
            m_pressAt = toDesign(m_pointer);
        }
    } else if (e->button() == Qt::RightButton) {
        m_secondary = true;
    }
    update();
}

void PluginEditorView::mouseMoveEvent(QMouseEvent *e) {
    if (m_down)
        m_drag += e->position() - m_pointer;
    m_pointer = e->position();
    m_mods = e->modifiers();
    update();
}

void PluginEditorView::mouseReleaseEvent(QMouseEvent *e) {
    m_pointer = e->position();
    m_mods = e->modifiers();
    if (e->button() == Qt::LeftButton && m_down) {
        m_down = false;
        m_released = true;
    }
    update();
}

void PluginEditorView::mouseDoubleClickEvent(QMouseEvent *e) {
    mousePressEvent(e);
    if (e->button() == Qt::LeftButton)
        m_double = true;
}

void PluginEditorView::wheelEvent(QWheelEvent *e) {
    m_pointer = e->position();
    m_mods = e->modifiers();
    m_wheel += QPointF(e->angleDelta()) / 120.0;
    e->accept();
    update();
}

void PluginEditorView::leaveEvent(QEvent *) {
    if (!m_down)
        m_pointer = QPointF(-1e6, -1e6);
    update();
}

bool PluginEditorView::event(QEvent *e) {
    if (e->type() == QEvent::ToolTip) {
        if (m_tip.isEmpty())
            QToolTip::hideText();
        else
            QToolTip::showText(static_cast<QHelpEvent *>(e)->globalPos(), m_tip, this);
        return true;
    }
    return QWidget::event(e);
}
