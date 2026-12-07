// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.
// The panels' drawing and wording follow AudiForm 2's app/src/panels.rs,
// app/src/phasewheel.rs and app/src/loudness_meter.rs,
// © The Audiform2 contributors, GPL-3.0-or-later.
#include "widgets/AnalysisPanels.h"

#include "widgets/Chrome.h" // --- legible: readable
#include "Project.h"
#include "Session.h"
#include "Theme.h"
#include "TimeFormat.h"
#include "widgets/LevelMeter.h"
#include "rust/cxx.h"
#include "af2_bridge_cxx/lib.h"

#include <QColorDialog>     // --- p2-look
#include <QContextMenuEvent> // --- p2-look
#include <QDialog>          // --- p2-look
#include <QDir>             // --- p2-look
#include <QFile>            // --- p2-look
#include <QJsonArray>       // --- p2-look
#include <QJsonDocument>    // --- p2-look
#include <QJsonObject>      // --- p2-look
#include <QMenu>            // --- p2-look
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QImage>
#include <QPainter>
#include <QPainterPath>
#include <QPushButton>
#include <QTimer>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>

namespace {
QString dbText(double v, const char *unit) {
    return std::isfinite(v) ? QStringLiteral("%1 %2").arg(v, 0, 'f', 1).arg(QLatin1String(unit)) : QStringLiteral("—");
}
} // namespace

// --- LivePanel --------------------------------------------------------------------------

namespace {
// Stopped, the panels look again four times a second.
constexpr int kStoppedMs = 250;
} // namespace

LivePanel::LivePanel(Session *session, int fps, QWidget *parent)
    : QWidget(parent), m_session(session), m_fps(std::max(1, fps)) {
    m_timer = new QTimer(this);
    retime();
    connect(session, &Session::playingChanged, this, &LivePanel::retime);
    connect(session, &Session::recordingChanged, this, &LivePanel::retime);
    connect(m_timer, &QTimer::timeout, this, [this] {
        refresh();
        update();
    });
    // Stopped: the picture follows the cursor and the audio.
    connect(session, &Session::cursorChanged, this, [this] {
        if (isVisible())
            refresh(), update();
    });
}

void LivePanel::retime() {
    const bool moving = m_session->isPlaying() || m_session->isRecording();
    m_timer->setInterval(moving ? 1000 / m_fps : kStoppedMs);
}

void LivePanel::showEvent(QShowEvent *e) {
    m_timer->start();
    refresh();
    QWidget::showEvent(e);
}

void LivePanel::hideEvent(QHideEvent *e) {
    m_timer->stop();
    QWidget::hideEvent(e);
}

// --- Spectrum ---------------------------------------------------------------------------

SpectrumPanel::SpectrumPanel(Session *session, QWidget *parent) : LivePanel(session, 30, parent) {
    setObjectName("SpectrumPanel");
    setMinimumSize(160, 90);
}

void SpectrumPanel::refresh() {
    const rust::Vec<float> v = m_session->editor().spectrum_now(4096);
    if (v.empty())
        return;
    m_rate = static_cast<int>(v[v.size() - 1]);
    m_bins.assign(v.begin(), v.end() - 1);
}

void SpectrumPanel::paintEvent(QPaintEvent *) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const QPalette &pal = palette();
    const QRectF r = rect();
    p.fillRect(r, pal.color(QPalette::Base));
    const double ny = std::max(1, m_rate) / 2.0;
    auto xOf = [&](double f) { return r.left() + std::log(std::max(f, 20.0) / 20.0) / std::log(ny / 20.0) * r.width(); };
    auto yOf = [&](double db) { return r.top() + std::clamp(-db / 100.0, 0.0, 1.0) * r.height(); };
    for (double f : {100.0, 1000.0, 10000.0}) {
        const double x = xOf(f);
        p.setPen(QPen(Theme::instance()->colors().grid, 0));
        p.drawLine(QPointF(x, r.top()), QPointF(x, r.bottom()));
        p.setPen(Chrome::readable(pal.color(QPalette::PlaceholderText), pal.color(QPalette::Base), 0.35)); // --- legible
        p.drawText(QPointF(x + 2, r.bottom() - 3), f >= 1000 ? QStringLiteral("%1k").arg(f / 1000) : QString::number(f));
    }
    if (m_bins.size() < 2)
        return;
    QPainterPath line;
    const size_t n = m_bins.size();
    for (size_t i = 1; i < n; ++i) {
        const QPointF pt(xOf(i * ny / n), yOf(m_bins[i]));
        if (i == 1)
            line.moveTo(pt);
        else
            line.lineTo(pt);
    }
    QPainterPath fill = line;
    fill.lineTo(r.right(), r.bottom());
    fill.lineTo(r.left(), r.bottom());
    QColor a = pal.color(QPalette::Highlight);
    a.setAlpha(50);
    p.fillPath(fill, a);
    p.setPen(QPen(pal.color(QPalette::Highlight), 1.5));
    p.drawPath(line);
}

// --- Phase Wheel ------------------------------------------------------------------------

// --- p2-look: the Phase Wheel's colours (upstream's phasewheel.rs)
namespace PhaseColors {
namespace {
const QColor kLow(0xff, 0x2a, 0x2a), kHigh(0xe0, 0x2a, 0xff);

QString path() { return Theme::dataDir() + QStringLiteral("/phase_wheel.json"); }

struct User {
    QColor low, high;
    bool read = false;
};
User &user() {
    static User u;
    if (!u.read) {
        u.read = true;
        QFile f(path());
        if (f.open(QIODevice::ReadOnly)) {
            const QJsonObject o = QJsonDocument::fromJson(f.readAll()).object();
            auto colour = [](const QJsonValue &v) {
                const QJsonArray a = v.toArray();
                return a.size() == 3 ? QColor(a[0].toInt(), a[1].toInt(), a[2].toInt()) : QColor();
            };
            u.low = colour(o.value("low"));
            u.high = colour(o.value("high"));
        }
    }
    return u;
}

// Upstream's rgb_to_hsl / hsl_to_rgb: hue in degrees, s and l 0..1.
void toHsl(const QColor &c, double &h, double &s, double &l) {
    const double r = c.red() / 255.0, g = c.green() / 255.0, b = c.blue() / 255.0;
    const double mx = std::max({r, g, b}), mn = std::min({r, g, b});
    l = (mx + mn) / 2;
    if (mx == mn) {
        h = s = 0;
        return;
    }
    const double d = mx - mn;
    s = l > 0.5 ? d / (2 - mx - mn) : d / (mx + mn);
    h = mx == r ? (g - b) / d + (g < b ? 6 : 0) : mx == g ? (b - r) / d + 2 : (r - g) / d + 4;
    h *= 60;
}

QColor fromHsl(double h, double s, double l) {
    const double hue = std::fmod(std::fmod(h, 360.0) + 360.0, 360.0) / 360.0;
    if (s == 0)
        return QColor::fromRgbF(float(l), float(l), float(l));
    const double q = l < 0.5 ? l * (1 + s) : l + s - l * s, p = 2 * l - q;
    auto f = [p, q](double t) {
        const double u = t - std::floor(t);
        return u < 1.0 / 6 ? p + (q - p) * 6 * u : u < 0.5 ? q : u < 2.0 / 3 ? p + (q - p) * (2.0 / 3 - u) * 6 : p;
    };
    auto byte = [](double v) { return std::clamp(int(std::lround(v * 255)), 0, 255); };
    return QColor(byte(f(hue + 1.0 / 3)), byte(f(hue)), byte(f(hue - 1.0 / 3)));
}
} // namespace

QColor userLow() { return user().low; }
QColor userHigh() { return user().high; }

void setUser(const QColor &low, const QColor &high) {
    User &u = user();
    u.low = low;
    u.high = high;
    // Kept beside upstream's other Phase Wheel choices in the same file.
    QJsonObject o;
    QFile f(path());
    if (f.open(QIODevice::ReadOnly)) {
        o = QJsonDocument::fromJson(f.readAll()).object();
        f.close();
    }
    auto value = [](const QColor &c) {
        return c.isValid() ? QJsonValue(QJsonArray{c.red(), c.green(), c.blue()}) : QJsonValue(QJsonValue::Null);
    };
    o.insert("low", value(low));
    o.insert("high", value(high));
    QDir().mkpath(Theme::dataDir());
    if (f.open(QIODevice::WriteOnly | QIODevice::Truncate))
        f.write(QJsonDocument(o).toJson());
}

QColor low() {
    if (user().low.isValid())
        return user().low;
    const QColor t = Theme::instance()->lookColor("phase_low");
    return t.isValid() ? t : kLow;
}

QColor high() {
    if (user().high.isValid())
        return user().high;
    const QColor t = Theme::instance()->lookColor("phase_high");
    return t.isValid() ? t : kHigh;
}

QColor ramp(const QColor &lo, const QColor &hi, double t) {
    double h0, s0, l0, h1, s1, l1;
    toHsl(lo, h0, s0, l0);
    toHsl(hi, h1, s1, l1);
    if (h1 < h0)
        h1 += 360;
    const double u = std::clamp(t, 0.0, 1.0);
    return fromHsl(h0 + (h1 - h0) * u, s0 + (s1 - s0) * u, l0 + (l1 - l0) * u);
}
} // namespace PhaseColors

namespace {
// The colour buttons show the colours in use.
void showSwatches(QDialog *dlg) {
    for (const bool isLow : {true, false})
        if (auto *b = dlg->findChild<QPushButton *>(isLow ? QStringLiteral("PhaseLowColor") : QStringLiteral("PhaseHighColor")))
            b->setStyleSheet(QStringLiteral("background: %1;").arg((isLow ? PhaseColors::low() : PhaseColors::high()).name()));
}
} // namespace

void PhaseWheelPanel::contextMenuEvent(QContextMenuEvent *e) {
    QMenu menu(this);
    menu.addAction(tr("Colors..."), this, [this] {
        // Upstream's "Phase Wheel colors" window: the two ends, or the theme's.
        auto *dlg = findChild<QDialog *>(QStringLiteral("PhaseWheelColors"));
        if (!dlg) {
            dlg = new QDialog(this);
            dlg->setObjectName(QStringLiteral("PhaseWheelColors"));
            dlg->setWindowTitle(tr("Phase Wheel colors"));
            auto *grid = new QGridLayout(dlg);
            auto swatch = [this, dlg, grid](int row, const QString &label, bool isLow) {
                grid->addWidget(new QLabel(label, dlg), row, 0);
                auto *b = new QPushButton(dlg);
                b->setObjectName(isLow ? QStringLiteral("PhaseLowColor") : QStringLiteral("PhaseHighColor"));
                b->setFixedSize(40, 20);
                connect(b, &QPushButton::clicked, this, [this, dlg, b, isLow] {
                    const QColor c = QColorDialog::getColor(isLow ? PhaseColors::low() : PhaseColors::high(), b);
                    if (!c.isValid())
                        return;
                    PhaseColors::setUser(isLow ? c : PhaseColors::userLow(), isLow ? PhaseColors::userHigh() : c);
                    showSwatches(dlg);
                    update();
                });
                grid->addWidget(b, row, 1);
            };
            swatch(0, tr("Low notes (20 Hz)"), true);
            swatch(1, tr("High notes (20 kHz)"), false);
            auto *reset = new QPushButton(tr("Reset to the theme's colors"), dlg);
            reset->setObjectName(QStringLiteral("PhaseColorsReset"));
            connect(reset, &QPushButton::clicked, this, [this, dlg] {
                PhaseColors::setUser({}, {});
                showSwatches(dlg);
                update();
            });
            grid->addWidget(reset, 2, 0, 1, 2);
        }
        showSwatches(dlg);
        dlg->show();
        dlg->raise();
    });
    menu.exec(e->globalPos());
}
// --- end p2-look

PhaseWheelPanel::PhaseWheelPanel(Session *session, QWidget *parent) : LivePanel(session, 30, parent) {
    setObjectName("PhaseWheelPanel");
    setMinimumSize(160, 200);
    const QStringList sigs = {tr("Left"), tr("Right"), tr("Mid (L+R)"), tr("Side (L-R)")};
    m_a = new QComboBox(this);
    m_a->addItems(sigs);
    m_b = new QComboBox(this);
    m_b->addItems(sigs);
    m_b->setCurrentIndex(1);
    auto *row = new QHBoxLayout;
    row->addWidget(new QLabel(tr("Signal"), this));
    row->addWidget(m_a);
    row->addWidget(new QLabel(tr("Compare to"), this));
    row->addWidget(m_b);
    row->setSpacing(6);
    auto *v = new QVBoxLayout(this);
    v->setContentsMargins(4, 4, 4, 4);
    v->addStretch();
    v->addLayout(row);
}

void PhaseWheelPanel::refresh() {
    const af2::PhaseInfo info = m_session->editor().phase_now(4096, static_cast<uint8_t>(m_a->currentIndex()),
                                                             static_cast<uint8_t>(m_b->currentIndex()));
    m_correlation = info.correlation;
    m_bins.assign(info.bins.begin(), info.bins.end());
}

namespace {
constexpr double kBarH = 18, kBarGap = 8;
}

QRectF PhaseWheelPanel::wheelRect() const {
    // Under the wheel: a gap, the correlation bar, a gap, then the Signal /
    // Compare to row (its real height, plus the layout's bottom margin).
    const double rowH = std::max(m_a->sizeHint().height(), m_b->sizeHint().height());
    const double bottomRoom = kBarGap + kBarH + kBarGap + 4 + rowH + 4;
    const double side = std::max(40.0, std::min<double>(width(), height() - bottomRoom));
    return QRectF((width() - side) / 2, 0, side, side);
}

QRectF PhaseWheelPanel::correlationBar() const {
    return QRectF(8, wheelRect().bottom() + kBarGap, width() - 16, kBarH);
}

void PhaseWheelPanel::paintEvent(QPaintEvent *) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const QRectF wheel = wheelRect();
    const double side = wheel.width();
    // Retro: a `pixel` theme draws the wheel coarse, like a low-res screen,
    // three screen pixels to a drawn one (upstream's phasewheel.rs).
    const bool pixel = Theme::instance()->lookFlag("pixel");
    constexpr double kPixel = 3.0;
    // The wheel in its own square's coordinates (0..side).
    const QPointF c(side / 2, side / 2);
    const double R = side / 2 - 12;
    auto drawGrid = [&](QPainter &q) {
        q.fillRect(QRectF(0, 0, side, side), QColor(10, 10, 12));
        q.setPen(QPen(QColor(255, 255, 255, pixel ? 41 : 30), pixel ? kPixel : 1));
        q.setBrush(Qt::NoBrush);
        for (double f : {0.25, 0.5, 0.75})
            q.drawEllipse(c, R * f, R * f);
        q.drawLine(QPointF(c.x() - R, c.y()), QPointF(c.x() + R, c.y()));
        q.drawLine(QPointF(c.x(), c.y() - R), QPointF(c.x(), c.y() + R));
        q.setPen(QPen(palette().color(QPalette::Highlight), pixel ? kPixel : 1.5));
        q.drawEllipse(c, R, R);
    };
    // --- p2-look: the dots' 64 colours
    QColor pal[64];
    {
        const QColor lo = PhaseColors::low(), hi = PhaseColors::high();
        for (int i = 0; i < 64; ++i)
            pal[i] = PhaseColors::ramp(lo, hi, i / 63.0);
    }
    // --- end p2-look
    auto drawWheel = [&](QPainter &q) {
        if (pixel) {
            drawGrid(q);
        } else {
            // The grid stays as it is from frame to frame: drawn once.
            const qreal dpr = devicePixelRatioF();
            const QString key = QStringLiteral("%1/%2/%3").arg(side).arg(dpr).arg(palette().color(QPalette::Highlight).rgba());
            if (key != m_gridKey) {
                m_grid = QPixmap((QSizeF(side, side) * dpr).toSize());
                m_grid.setDevicePixelRatio(dpr);
                m_grid.fill(Qt::transparent);
                QPainter g(&m_grid);
                g.setRenderHint(QPainter::Antialiasing);
                drawGrid(g);
                m_gridKey = key;
            }
            q.drawPixmap(QPointF(0, 0), m_grid);
        }
        q.setPen(Qt::NoPen);
        for (size_t i = 0; i + 3 < m_bins.size(); i += 4) {
            const float phase = m_bins[i], level = m_bins[i + 1], pitch = m_bins[i + 2], coh = m_bins[i + 3];
            const double r = (0.04 + 0.96 * pitch) * R;
            const QPointF pt(c.x() + r * std::sin(phase), c.y() - r * std::cos(phase));
            // --- p2-look: low to high up the colour wheel (red to magenta
            // unless the user or the theme chose others), 64 steps as upstream.
            QColor col = pal[std::clamp(int(std::lround(pitch * 63)), 0, 63)];
            col.setAlphaF(std::min(0.85, (0.15 + 1.1 * level) * (0.5 + 0.5 * coh)));
            if (pixel) {
                // A square on the coarse grid.
                const double d = std::max(1.0, std::round((1.2 + 2.4 * level) / kPixel)) * kPixel;
                const double gx = std::round(pt.x() / kPixel) * kPixel, gy = std::round(pt.y() / kPixel) * kPixel;
                q.fillRect(QRectF(gx - d / 2, gy - d / 2, d, d), col);
                continue;
            }
            q.setBrush(col);
            const double d = 1.2 + 2.4 * level;
            q.drawEllipse(pt, d, d);
        }
    };
    if (pixel) {
        const int n = std::max(8, int(std::lround(side / kPixel)));
        QImage img(n, n, QImage::Format_ARGB32_Premultiplied);
        img.fill(Qt::transparent);
        {
            QPainter q(&img);
            q.setRenderHint(QPainter::Antialiasing);
            q.scale(n / side, n / side);
            drawWheel(q);
        }
        p.save();
        p.setRenderHint(QPainter::SmoothPixmapTransform, false);
        p.drawImage(wheel, img);
        p.restore();
    } else {
        p.save();
        p.translate(wheel.topLeft());
        drawWheel(p);
        p.restore();
    }
    // Correlation: -1 .. +1.
    const QRectF bar = correlationBar();
    p.fillRect(bar, QColor(40, 40, 46));
    const double mid = bar.center().x();
    const double x = mid + std::clamp<double>(m_correlation, -1, 1) * bar.width() / 2;
    p.fillRect(QRectF(std::min(mid, x), bar.top() + 3, std::abs(x - mid), bar.height() - 6),
               m_correlation < 0 ? QColor(220, 70, 60) : palette().color(QPalette::Highlight));
    p.setPen(QColor(220, 220, 220));
    p.drawText(bar, Qt::AlignCenter, tr("Correlation %1").arg(m_correlation, 0, 'f', 2));
}

// --- Loudness ---------------------------------------------------------------------------

namespace {
struct Target {
    const char *name;
    double lufs, tp;
};
const Target kTargets[] = {
    {QT_TRANSLATE_NOOP("LoudnessPanel", "Streaming (-14 LUFS)"), -14, -1},
    {QT_TRANSLATE_NOOP("LoudnessPanel", "Podcast (-16 LUFS)"), -16, -1},
    {QT_TRANSLATE_NOOP("LoudnessPanel", "Broadcast, EBU R128 (-23 LUFS)"), -23, -1},
    {QT_TRANSLATE_NOOP("LoudnessPanel", "ATSC A/85 (-24 LKFS)"), -24, -2},
};
} // namespace

LoudnessPanel::LoudnessPanel(Session *session, QWidget *parent) : LivePanel(session, 10, parent) {
    setObjectName("LoudnessPanel");
    m_target = new QComboBox(this);
    for (const Target &t : kTargets)
        m_target->addItem(tr(t.name));
    m_values = new QLabel(this);
    m_values->setObjectName("LoudnessValues");
    m_values->setTextFormat(Qt::RichText);
    auto *reset = new QPushButton(tr("Reset"), this);
    connect(reset, &QPushButton::clicked, this, [this] {
        m_session->editor().loudness_reset();
        m_history.clear();
        refresh();
        update();
    });
    auto *row = new QHBoxLayout;
    row->addWidget(new QLabel(tr("Target"), this));
    row->addWidget(m_target, 1);
    row->addWidget(reset);
    auto *v = new QVBoxLayout(this);
    v->setContentsMargins(6, 6, 6, 6);
    v->addLayout(row);
    v->addWidget(m_values);
    v->addStretch();
}

void LoudnessPanel::refresh() {
    const af2::LoudnessInfo l = m_session->editor().loudness_now();
    const Target &t = kTargets[std::max(0, m_target->currentIndex())];
    auto mark = [](bool ok) { return ok ? QStringLiteral("✔") : QStringLiteral("•"); };
    const bool loudOk = std::isfinite(l.integrated) && std::abs(l.integrated - t.lufs) <= 1.0;
    const bool peakOk = l.true_peak <= t.tp;
    m_values->setText(tr("<table cellspacing=3>"
                         "<tr><td>Momentary</td><td align=right><b>%1</b></td></tr>"
                         "<tr><td>Short-term</td><td align=right><b>%2</b></td></tr>"
                         "<tr><td>Integrated</td><td align=right><b>%3</b> %7</td></tr>"
                         "<tr><td>Loudness range</td><td align=right><b>%4</b></td></tr>"
                         "<tr><td>True peak</td><td align=right><b>%5</b> %8</td></tr>"
                         "<tr><td>Measured</td><td align=right>%6</td></tr></table>")
                          .arg(dbText(l.momentary, "LUFS"), dbText(l.short_term, "LUFS"), dbText(l.integrated, "LUFS"),
                               QStringLiteral("%1 LU").arg(l.range, 0, 'f', 1), dbText(l.true_peak, "dBTP"),
                               formatTime(l.seconds), mark(loudOk), mark(peakOk)));
    if (m_session->isPlaying()) {
        m_history.push_back(l.short_term);
        if (m_history.size() > 600) // a minute at 10 a second
            m_history.erase(m_history.begin());
    }
}

void LoudnessPanel::paintEvent(QPaintEvent *e) {
    QWidget::paintEvent(e);
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const QRectF r(6, m_values->geometry().bottom() + 6, width() - 12, height() - m_values->geometry().bottom() - 12);
    if (r.height() < 30)
        return;
    p.fillRect(r, palette().color(QPalette::Base));
    // -40 .. 0 LUFS, the target as a line.
    auto yOf = [&](double v) { return r.top() + std::clamp(-v / 40.0, 0.0, 1.0) * r.height(); };
    const Target &t = kTargets[std::max(0, m_target->currentIndex())];
    p.setPen(QPen(Theme::instance()->colors().marker, 1, Qt::DashLine));
    p.drawLine(QPointF(r.left(), yOf(t.lufs)), QPointF(r.right(), yOf(t.lufs)));
    QPainterPath path;
    bool started = false;
    for (size_t i = 0; i < m_history.size(); ++i) {
        if (!std::isfinite(m_history[i]))
            continue;
        const QPointF pt(r.right() - (m_history.size() - 1 - i) * r.width() / 600.0, yOf(m_history[i]));
        if (!started)
            path.moveTo(pt), started = true;
        else
            path.lineTo(pt);
    }
    p.setPen(QPen(palette().color(QPalette::Highlight), 1.5));
    p.drawPath(path);
}

// --- Level Statistics -------------------------------------------------------------------

StatisticsPanel::StatisticsPanel(Session *session, QWidget *parent) : QWidget(parent), m_session(session) {
    setObjectName("StatisticsPanel");
    m_scan = new QPushButton(this);
    m_scan->setObjectName("StatsScan");
    m_result = new QLabel(this);
    m_result->setTextFormat(Qt::RichText);
    m_result->setTextInteractionFlags(Qt::TextSelectableByMouse);
    auto *v = new QVBoxLayout(this);
    v->addWidget(m_scan);
    v->addWidget(m_result);
    v->addStretch();
    connect(m_scan, &QPushButton::clicked, this, &StatisticsPanel::scan);
    for (auto sig : {&Session::currentChanged, &Session::documentsChanged})
        connect(session, sig, this, &StatisticsPanel::updateButton);
    connect(session, &Session::selectionChanged, this, &StatisticsPanel::updateButton);
    connect(session, &Session::modeChanged, this, &StatisticsPanel::updateButton);
    updateButton();
}

void StatisticsPanel::updateButton() {
    const bool mt = m_session->isMultitrack();
    m_scan->setEnabled(mt || m_session->isLoaded());
    m_scan->setText(mt ? tr("Scan Mix") : m_session->hasSelection() ? tr("Scan Selection") : tr("Scan File"));
}

void StatisticsPanel::scan() {
    const af2::LevelStats s = m_session->editor().level_stats();
    if (!s.valid) {
        m_result->setText(tr("Nothing to measure."));
        return;
    }
    QString checks;
    if (std::isfinite(s.integrated)) {
        for (const auto &[name, target, tp] : {std::tuple{tr("Podcast (stereo)"), -16.0, -1.0},
                                              std::tuple{tr("Streaming"), -14.0, -1.0},
                                              std::tuple{tr("Broadcast (EBU R128)"), -23.0, -1.0}}) {
            const bool ok = std::abs(s.integrated - target) <= 1.0 && s.true_peak <= tp;
            checks += QStringLiteral("<br>%1 %2: %3 LUFS").arg(ok ? QStringLiteral("✔") : QStringLiteral("•"), name).arg(target);
        }
    }
    m_result->setText(tr("<i>Last scan: %1</i><table cellspacing=3>"
                         "<tr><td>Integrated loudness</td><td><b>%2</b></td></tr>"
                         "<tr><td>True peak</td><td><b>%3</b></td></tr>"
                         "<tr><td>Sample peak</td><td><b>%4</b></td></tr>"
                         "<tr><td>RMS</td><td><b>%5</b></td></tr>"
                         "<tr><td>DC offset</td><td><b>%6 %</b></td></tr>"
                         "<tr><td>Duration</td><td><b>%7</b></td></tr></table>%8")
                          .arg(QString::fromUtf8(s.what.data(), static_cast<qsizetype>(s.what.size())),
                               dbText(s.integrated, "LUFS"), dbText(s.true_peak, "dBTP"), dbText(s.sample_peak, "dBFS"),
                               dbText(s.rms, "dBFS"), QString::number(s.dc_offset * 100, 'f', 4), formatTime(s.duration),
                               checks));
}

QString StatisticsPanel::resultText() const { return m_result->text(); }

// --- Range ------------------------------------------------------------------------------

RangePanel::RangePanel(Session *session, Project *project, QWidget *parent)
    : QWidget(parent), m_session(session), m_project(project) {
    setObjectName("RangePanel");
    auto spin = [this](const char *name) {
        auto *s = new QDoubleSpinBox(this);
        s->setObjectName(QLatin1String(name));
        s->setRange(0, 1e7);
        s->setDecimals(3);
        s->setSuffix(tr(" s"));
        s->setKeyboardTracking(false);
        connect(s, &QDoubleSpinBox::valueChanged, this, &RangePanel::apply);
        return s;
    };
    m_selA = spin("RangeSelStart");
    m_selB = spin("RangeSelEnd");
    m_viewA = spin("RangeViewStart");
    m_viewB = spin("RangeViewEnd");
    m_selLen = new QLabel(this);
    m_viewLen = new QLabel(this);
    auto *g = new QGridLayout(this);
    g->addWidget(new QLabel(tr("Start"), this), 0, 1);
    g->addWidget(new QLabel(tr("End"), this), 0, 2);
    g->addWidget(new QLabel(tr("Duration"), this), 0, 3);
    g->addWidget(new QLabel(tr("Selection"), this), 1, 0);
    g->addWidget(m_selA, 1, 1);
    g->addWidget(m_selB, 1, 2);
    g->addWidget(m_selLen, 1, 3);
    g->addWidget(new QLabel(tr("View"), this), 2, 0);
    g->addWidget(m_viewA, 2, 1);
    g->addWidget(m_viewB, 2, 2);
    g->addWidget(m_viewLen, 2, 3);
    g->setRowStretch(3, 1);
    auto refresh = [this] { load(); };
    connect(session, &Session::selectionChanged, this, refresh);
    connect(session, &Session::currentChanged, this, refresh);
    connect(session, &Session::modeChanged, this, refresh);
    connect(project, &Project::selectionChanged, this, refresh);
    QTimer::singleShot(0, this, refresh);
}

void RangePanel::load() {
    m_loading = true;
    const bool mt = m_session->isMultitrack();
    const bool has = mt ? m_project->hasSelection() : m_session->hasSelection();
    const double a = has ? (mt ? m_project->selectionStart() : m_session->selectionStart()) : 0;
    const double b = has ? (mt ? m_project->selectionEnd() : m_session->selectionEnd()) : 0;
    m_selA->setValue(a);
    m_selB->setValue(b);
    m_selLen->setText(formatTime(b - a));
    if (viewRange) {
        const auto [s, e] = viewRange();
        m_viewA->setValue(s);
        m_viewB->setValue(e);
        m_viewLen->setText(formatTime(e - s));
    }
    m_loading = false;
}

void RangePanel::apply() {
    if (m_loading)
        return;
    const double a = std::min(m_selA->value(), m_selB->value()), b = std::max(m_selA->value(), m_selB->value());
    if (m_session->isMultitrack())
        m_project->setSelection(a, b);
    else if (m_session->isLoaded())
        m_session->setSelection(a, b);
    if (setView && m_viewB->value() > m_viewA->value())
        setView(m_viewA->value(), m_viewB->value());
    load();
}

// --- Levels -----------------------------------------------------------------------------

LevelsPanel::LevelsPanel(Session *session, QWidget *parent) : QWidget(parent) {
    setObjectName("LevelsPanel");
    m_meter = new LevelMeter(this);
    m_meter->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
    m_meter->setMinimumHeight(40);
    m_meter->setScaled(true);
    m_meter->setToolTip(tr("Output peak level, -60 to 0 dBFS; the light at the end shows a clip"));
    auto *v = new QVBoxLayout(this);
    v->setContentsMargins(6, 6, 6, 6);
    v->addWidget(m_meter, 1);
    connect(session, &Session::levels, m_meter, &LevelMeter::setLevels);
}
