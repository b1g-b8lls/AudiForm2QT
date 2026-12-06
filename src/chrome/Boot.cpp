// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.
// After AudiForm 2's app/src/hud.rs (boot) and ui.rs (when it shows and
// its jingle plays); © The Audiform2 contributors, GPL-3.0-or-later.
#include "chrome/Boot.h"

#include "Brand.h"
#include "Theme.h"
#include "chrome/ChromeFx.h"
#include "chrome/Jingles.h"
#include "chrome/Splash.h"
#include "rust/cxx.h"
#include "af2_bridge_cxx/lib.h"

#include <QApplication>
#include <QFontDatabase>
#include <QFontMetricsF>
#include <QGuiApplication>
#include <QJsonArray>
#include <QKeyEvent>
#include <QPainter>
#include <QPalette>
#include <algorithm>
#include <cmath>

namespace Boot {

namespace {

QColor colorOf(const QJsonObject &look, const char *key, const QColor &fallback) {
    const QJsonArray a = look.value(QLatin1String(key)).toArray();
    return a.size() >= 3 ? QColor(a[0].toInt(), a[1].toInt(), a[2].toInt()) : fallback;
}

QColor withAlpha(QColor c, double a) {
    c.setAlphaF(float(std::clamp(a, 0.0, 1.0)));
    return c;
}

// Upstream's light(): the colour scaled by `k`, to add (CompositionMode_Plus).
QColor light(const QColor &c, double k) {
    k = std::clamp(k, 0.0, 1.0);
    return QColor(int(c.red() * k), int(c.green() * k), int(c.blue() * k));
}

QColor lerp(const QColor &a, const QColor &b, double t) {
    auto m = [t](int x, int y) { return int(x + (y - x) * t); };
    return QColor(m(a.red(), b.red()), m(a.green(), b.green()), m(a.blue(), b.blue()));
}

// Upstream's spaced(): monospace text, `spacing` between letters, centred
// on `pos`.
void spaced(QPainter &p, QPointF pos, const QString &text, double size, double spacing, const QColor &col) {
    QFont f = QFontDatabase::systemFont(QFontDatabase::FixedFont);
    f.setPixelSize(std::max(1, int(std::lround(size))));
    f.setLetterSpacing(QFont::AbsoluteSpacing, spacing);
    p.setFont(f);
    const QFontMetricsF fm(f);
    const double w = fm.horizontalAdvance(text);
    p.setPen(col);
    p.drawText(QRectF(pos.x() - w / 2 - 2, pos.y() - fm.height(), w + 4, fm.height() * 2), Qt::AlignCenter, text);
}

} // namespace

double length(const QJsonObject &look) {
    return Splash::themed(look.value(QLatin1String("splash")).toString()) ? Splash::kLen : kStandardLen;
}

void paint(QPainter &p, const QRectF &screen, const QJsonObject &look, double t, double fade, double pulse) {
    if (Splash::themed(look.value(QLatin1String("splash")).toString()))
        Splash::paint(p, screen, look, t, fade);
    else
        paintStandard(p, screen, look, t, fade, pulse);
}

void paintStandard(QPainter &p, const QRectF &screen, const QJsonObject &look, double t, double fade, double pulse) {
    const QColor accent = colorOf(look, "accent", QColor(0, 229, 255));
    const QColor alt = colorOf(look, "accent_alt", QColor(255, 61, 154));
    const QColor gridGlow = colorOf(look, "grid_glow", accent);
    const QColor textDim = colorOf(look, "text_dim", QColor(112, 132, 178));
    p.save();
    p.setRenderHint(QPainter::Antialiasing);
    p.fillRect(screen, QColor(0, 0, 0, int(250.0 * std::clamp(fade, 0.0, 1.0))));
    const QPointF c = screen.center();
    p.setCompositionMode(QPainter::CompositionMode_Plus);
    p.setBrush(Qt::NoBrush);
    // Rings ripple out.
    for (int k = 0; k < 3; ++k) {
        const double rt = std::max(t - k * 0.18, 0.0);
        const double r = rt * 520.0;
        const double a = std::max(1.0 - rt / 1.4, 0.0) * fade;
        if (a > 0) {
            p.setPen(QPen(light(accent, 0.6 * a), 1.5));
            p.drawEllipse(c, r, r);
        }
    }
    // A grid draws itself in.
    const double gt = std::min(t / 0.9, 1.0);
    p.setPen(QPen(light(gridGlow, 0.12 * fade), 1.0));
    for (int i = -10; i <= 10; ++i) {
        const double x = c.x() + i * 60.0;
        const double len = screen.height() * 0.5 * gt;
        p.drawLine(QPointF(x, c.y() - len), QPointF(x, c.y() + len));
    }
    p.setCompositionMode(QPainter::CompositionMode_SourceOver);
    // The mark builds itself up.
    Brand::paintMark(p, QRectF(c - QPointF(90, 150 + 90), QSizeF(180, 180)), accent, alt, pulse,
                     std::min(t / 1.0, 1.0) * fade);
    // The wordmark decodes letter by letter.
    const QString word = QStringLiteral("AUDIFORM 2");
    const char glyphs[] = "#%&@$<>/\\|+*=01";
    const int nGlyphs = int(sizeof(glyphs)) - 1;
    QString shown;
    for (int i = 0; i < word.size(); ++i) {
        const double at = 0.25 + i * 0.07;
        if (t >= at + 0.25)
            shown += word[i];
        else if (t >= at)
            shown += QLatin1Char(glyphs[(int(t * 40.0) + i * 7) % nGlyphs]);
        else
            shown += QLatin1Char(' ');
    }
    p.setCompositionMode(QPainter::CompositionMode_Plus);
    for (double d : {-2.0, 2.0})
        spaced(p, c + QPointF(d, 0), shown, 44.0, 14.0, light(accent, 0.3 * fade));
    p.setCompositionMode(QPainter::CompositionMode_SourceOver);
    spaced(p, c, shown, 44.0, 14.0, withAlpha(lerp(accent, Qt::white, 0.3), fade));
    // A light bar sweeps open under it, and the tagline types itself out.
    const double bt = std::clamp((t - 0.6) / 0.6, 0.0, 1.0);
    const double half = 260.0 * bt;
    if (half > 0) {
        p.setCompositionMode(QPainter::CompositionMode_Plus);
        QPen thin(light(alt, 0.9 * fade), 2.0), wide(light(alt, 0.2 * fade), 8.0);
        thin.setCapStyle(Qt::FlatCap);
        wide.setCapStyle(Qt::FlatCap);
        p.setPen(thin);
        p.drawLine(c + QPointF(-half, 38), c + QPointF(half, 38));
        p.setPen(wide);
        p.drawLine(c + QPointF(-half, 38), c + QPointF(half, 38));
        p.setCompositionMode(QPainter::CompositionMode_SourceOver);
    }
    const QString tag = QStringLiteral("SIGNAL PATH ONLINE  //  ALL CHANNELS NOMINAL");
    const int n = int(std::clamp((t - 0.9) / 0.7, 0.0, 1.0) * tag.size());
    const QString cursor = int(t * 8.0) % 2 == 0 ? QStringLiteral("_") : QStringLiteral(" ");
    spaced(p, c + QPointF(0, 60), tag.left(n) + cursor, 10.0, 3.0, withAlpha(textDim, fade));
    p.restore();
}

QJsonObject systemLook(const QPalette &pal) {
    auto arr = [](const QColor &c) { return QJsonArray{c.red(), c.green(), c.blue()}; };
    const QColor accent = pal.color(QPalette::Highlight);
    return QJsonObject{{QStringLiteral("name"), QStringLiteral("System")},
                       {QStringLiteral("intro"), true},
                       {QStringLiteral("jingle"), QStringLiteral("system")},
                       {QStringLiteral("accent"), arr(accent)},
                       {QStringLiteral("accent_alt"), arr(pal.color(QPalette::LinkVisited))},
                       {QStringLiteral("grid_glow"), arr(accent)},
                       {QStringLiteral("text_dim"), arr(pal.color(QPalette::PlaceholderText))}};
}

QJsonObject currentLook() {
    const QJsonObject &look = Theme::instance()->look();
    return look.isEmpty() ? systemLook(QApplication::palette()) : look;
}

bool wanted(const QJsonObject &look) {
    if (QGuiApplication::platformName() == QLatin1String("offscreen") || qEnvironmentVariableIsSet("AF2_NO_BOOT") ||
        Jingles::screenshotRun())
        return false;
    return Jingles::splashesOn() && look.value(QLatin1String("intro")).toBool(true);
}

QWidget *start(QWidget *window, af2::Editor *editor) {
    const QJsonObject look = currentLook();
    if (!window || !wanted(look)) {
        // No boot to show: the jingle still plays at start-up (if it is to).
        if (editor && QGuiApplication::platformName() != QLatin1String("offscreen") && !qEnvironmentVariableIsSet("AF2_NO_BOOT"))
            Jingles::playStartup(*editor);
        return nullptr;
    }
    return new Overlay(window, look, editor);
}

// --- The overlay ---------------------------------------------------------------

Overlay::Overlay(QWidget *window, const QJsonObject &look, af2::Editor *editor)
    : QWidget(window), m_look(look), m_editor(editor) {
    setObjectName(QStringLiteral("BootOverlay"));
    setGeometry(window->rect());
    setFocusPolicy(Qt::NoFocus);
    window->installEventFilter(this);
    qApp->installEventFilter(this);
    ChromeFx::instance()->hold(this, true, true); // a splash: at full pace
    connect(ChromeFx::instance(), &ChromeFx::tick, this, &Overlay::step);
    raise();
    show();
}

Overlay::~Overlay() { ChromeFx::instance()->hold(this, false); }

double Overlay::elapsed() const { return m_since.isValid() ? m_since.nsecsElapsed() / 1e9 : 0.0; }

void Overlay::skip() {
    if (m_skippedAt)
        return;
    m_skippedAt = elapsed();
    if (m_jingled && m_editor)
        Jingles::fade(*m_editor);
}

void Overlay::step() {
    if (!m_since.isValid()) { // not drawn yet
        update();
        return;
    }
    const double t = elapsed();
    const bool gone = m_skippedAt && t - *m_skippedAt >= Jingles::kSkipFade;
    if (t > length(m_look) || gone) {
        hide();
        deleteLater();
        return;
    }
    raise();
    update();
}

void Overlay::paintEvent(QPaintEvent *) {
    // Timed from the first frame drawn, not from start-up: a slow start
    // would otherwise use the whole splash up before the window shows.
    if (!m_since.isValid()) {
        m_since.start();
        if (m_editor && !m_skippedAt)
            m_jingled = Jingles::playStartup(*m_editor);
    }
    const double t = elapsed(), len = length(m_look);
    double fade = t > len - 0.45 ? (len - t) / 0.45 : 1.0;
    if (m_skippedAt)
        fade = std::min(fade, 1.0 - (t - *m_skippedAt) / Jingles::kSkipFade);
    if (fade <= 0.0)
        return;
    QPainter p(this);
    paint(p, rect(), m_look, t, std::clamp(fade, 0.0, 1.0), ChromeFx::instance()->pulse());
}

void Overlay::mousePressEvent(QMouseEvent *) { skip(); }

bool Overlay::eventFilter(QObject *o, QEvent *e) {
    if (o == parent() && e->type() == QEvent::Resize)
        setGeometry(parentWidget()->rect());
    else if (e->type() == QEvent::KeyPress || e->type() == QEvent::MouseButtonPress)
        skip(); // any key or click, anywhere
    return false;
}

} // namespace Boot
