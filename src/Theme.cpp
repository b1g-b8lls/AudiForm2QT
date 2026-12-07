// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.
#include "Theme.h"
#include "Brand.h"
#include "Prefs.h"
#include <QJsonDocument>
#include <QJsonArray>
#include "widgets/Chrome.h"
#include "chrome/LiveTheme.h"
#include "chrome/Fonts.h"
#include "chrome/Retro.h"

#include "rust/cxx.h"
#include "af2_bridge_cxx/lib.h"

#include <QApplication>
#include <algorithm>
#include <QSettings>
#include <QStandardPaths>
#include <QStyle>
#include <QStyleFactory>

namespace {
QString qs(const rust::String &s) { return QString::fromUtf8(s.data(), static_cast<qsizetype>(s.size())); }
QColor rgb(uint32_t c) { return QColor::fromRgb((c >> 16) & 0xff, (c >> 8) & 0xff, c & 0xff); }
QColor mix(const QColor &a, const QColor &b, double t) {
    return QColor::fromRgbF(a.redF() + (b.redF() - a.redF()) * t, a.greenF() + (b.greenF() - a.greenF()) * t,
                            a.blueF() + (b.blueF() - a.blueF()) * t);
}
struct Utf8 {
    QByteArray b;
    explicit Utf8(const QString &s) : b(s.toUtf8()) {}
    operator rust::Str() const { return rust::Str(b.constData(), static_cast<size_t>(b.size())); }
};
} // namespace

Theme *Theme::instance() {
    static Theme *t = new Theme;
    return t;
}

Theme::Theme() : QObject(qApp) {
    m_systemPalette = QApplication::palette();
    m_systemStyle = QApplication::style() ? QApplication::style()->name() : QString();
    m_styleName = m_systemStyle;
    m_name = QStringLiteral("System");
    LiveTheme::install(this); // Skin: live themes follow the clock
}

QString Theme::dataDir() { return QStandardPaths::writableLocation(QStandardPaths::AppDataLocation); }

QList<Theme::Entry> Theme::list() const {
    QList<Entry> out;
    for (const af2::ThemeEntry &e : af2::theme_list(Utf8(dataDir())))
        out << Entry{qs(e.name), qs(e.author), qs(e.group)};
    return out;
}

QList<double> Theme::hues(bool *own) const {
    const rust::Vec<float> h = af2::theme_hues(Utf8(dataDir()), Utf8(m_name));
    if (own)
        *own = h.size() >= 4 && h[3] > 0.5f;
    if (h.size() < 3)
        return {};
    return {h[0], h[1], h[2]};
}

void Theme::setHues(const QList<double> &hues) {
    std::vector<float> v;
    for (double x : hues)
        v.push_back(static_cast<float>(x));
    af2::theme_set_hues(Utf8(dataDir()), Utf8(m_name), rust::Slice<const float>(v.data(), v.size()));
    apply(m_name);
}

bool Theme::apply(const QString &requested) {
    // Skin: a live theme (or Mall Pastel '95 held at a phase) is applied
    // blended for the sky now (src/chrome/LiveTheme).
    const QString name = LiveTheme::prepare(requested);
    const af2::ThemeColors t = af2::theme_apply(Utf8(dataDir()), Utf8(name));
    if (!t.found)
        return false;
    m_name = name;
    QSettings().setValue("theme/name", name);
    Colors c;
    c.system = t.system;
    if (!t.system) {
        c.reactive = t.reactive;
    }
    m_motion = t.system ? 0 : t.motion;
    m_glow = t.system ? 0 : t.glow;
    for (uint32_t k : t.track_colors)
        c.trackColors << rgb(k);
    if (t.system) {
        if (!m_systemStyle.isEmpty() && m_styleName != m_systemStyle) {
            QApplication::setStyle(QStyleFactory::create(m_systemStyle));
            m_styleName = m_systemStyle;
        }
        QApplication::setPalette(m_systemPalette);
        const QPalette &p = m_systemPalette;
        c.wave = c.waveCentre = c.selection = p.color(QPalette::Highlight);
        c.playhead = p.color(QPalette::Accent);
        c.marker = p.color(QPalette::Link);
        c.grid = p.color(QPalette::Mid);
        c.meterLow = p.color(QPalette::Highlight);
        c.meterMid = QColor(230, 170, 30);
        c.meterHigh = QColor(220, 50, 47);
        c.quiet = QColor(3, 5, 12);
    } else {
        // (The style sheet wraps the style, so the name is ours to keep.)
        // (Retro: from the win95 style, the switch is made below.)
        if (m_styleName.compare("fusion", Qt::CaseInsensitive) != 0 && m_styleName != QLatin1String("win95")) {
            QApplication::setStyle(QStyleFactory::create("Fusion"));
            m_styleName = QStringLiteral("fusion");
        }
        const QColor panel = rgb(t.panel), raised = rgb(t.panel_raised), text = rgb(t.text), dim = rgb(t.text_dim);
        const QColor view = rgb(t.wave_background), grid = rgb(t.grid), accent = rgb(t.accent);
        QPalette p;
        for (QPalette::ColorGroup g : {QPalette::Active, QPalette::Inactive, QPalette::Disabled}) {
            const bool off = g == QPalette::Disabled;
            p.setColor(g, QPalette::Window, panel);
            p.setColor(g, QPalette::WindowText, off ? dim : text);
            p.setColor(g, QPalette::Base, view);
            p.setColor(g, QPalette::AlternateBase, mix(view, grid, 0.5));
            p.setColor(g, QPalette::Text, off ? dim : text);
            p.setColor(g, QPalette::PlaceholderText, dim);
            p.setColor(g, QPalette::Button, raised);
            p.setColor(g, QPalette::ButtonText, off ? dim : text);
            p.setColor(g, QPalette::BrightText, rgb(t.accent_alt));
            p.setColor(g, QPalette::Highlight, off ? mix(accent, panel, 0.5) : accent);
            p.setColor(g, QPalette::HighlightedText, t.dark ? QColor(10, 10, 14) : QColor(255, 255, 255));
            p.setColor(g, QPalette::Accent, rgb(t.playhead));
            p.setColor(g, QPalette::Link, rgb(t.marker));
            p.setColor(g, QPalette::LinkVisited, rgb(t.accent_alt));
            p.setColor(g, QPalette::ToolTipBase, raised);
            p.setColor(g, QPalette::ToolTipText, text);
            p.setColor(g, QPalette::Light, mix(raised, text, 0.25));
            p.setColor(g, QPalette::Midlight, rgb(t.border));
            p.setColor(g, QPalette::Mid, grid.lightnessF() == view.lightnessF() ? rgb(t.border) : mix(grid, text, 0.15));
            p.setColor(g, QPalette::Dark, rgb(t.background));
            p.setColor(g, QPalette::Shadow, rgb(t.background).darker(150));
        }
        QApplication::setPalette(p);
        c.wave = rgb(t.wave_peak);
        c.waveCentre = rgb(t.wave_centre);
        c.playhead = rgb(t.playhead);
        c.marker = rgb(t.marker);
        c.grid = grid;
        c.selection = rgb(t.selection);
        c.selection.setAlpha(t.selection_alpha);
        c.meterLow = rgb(t.meter_low);
        c.meterMid = rgb(t.meter_mid);
        c.meterHigh = rgb(t.meter_high);
        c.quiet = t.spectrum.empty() ? QColor(3, 5, 12) : rgb(t.spectrum[0]);
    }
    m_colors = c;
    applyEffects();
    m_look = {};
    if (!t.system) {
        const rust::String j = af2::theme_json(Utf8(dataDir()), Utf8(name));
        m_look = QJsonDocument::fromJson(QByteArray(j.data(), static_cast<qsizetype>(j.size()))).object();
    }
    // Retro: the win95 chrome's own style over Fusion and its field
    // palettes, and the theme's font (src/chrome/Retro, src/chrome/Fonts).
    if (!t.system) {
        const bool retro = Retro::on();
        const QString want = retro ? QStringLiteral("win95") : QStringLiteral("fusion");
        if (m_styleName != want) {
            QApplication::setStyle(retro ? Retro::createStyle() : QStyleFactory::create("Fusion"));
            m_styleName = want;
        }
    }
    Retro::applyPalettes();
    Fonts::apply(lookString("font"));
    qApp->setStyleSheet(Chrome::styleSheet(c.system));
    // The window's icon in the theme's colours, as upstream's app_icon.
    {
        Brand::Look look;
        look.system = t.system;
        look.icon = qs(t.icon);
        look.iconData = QByteArray(reinterpret_cast<const char *>(t.icon_data.data()),
                                   static_cast<qsizetype>(t.icon_data.size()));
        look.background = rgb(t.background);
        look.panel = rgb(t.panel);
        look.text = rgb(t.text);
        look.accent = rgb(t.accent);
        look.accentAlt = rgb(t.accent_alt);
        QApplication::setWindowIcon(Brand::appIcon(look));
    }
    Q_EMIT changed();
    return true;
}

void Theme::applyEffects() {
    // Upstream (ui.rs): Lite stills the backdrop and caps the glow; motion
    // off stills it.
    m_colors.motion = Prefs::themeAnimates() ? m_motion : 0.0;
    m_colors.glow = Prefs::liteEffects() ? std::min(m_glow, 0.6) : m_glow;
}

void Theme::refreshEffects() {
    applyEffects();
    Q_EMIT changed();
}

QColor Theme::lookColor(const char *key) const {
    const QJsonArray a = m_look.value(QLatin1String(key)).toArray();
    return a.size() >= 3 ? QColor(a[0].toInt(), a[1].toInt(), a[2].toInt()) : QColor();
}

double Theme::lookNumber(const char *key, double fallback) const {
    return m_look.value(QLatin1String(key)).toDouble(fallback);
}

QString Theme::lookString(const char *key) const { return m_look.value(QLatin1String(key)).toString(); }

bool Theme::lookFlag(const char *key) const { return m_look.value(QLatin1String(key)).toBool(); }

void Theme::applySaved() {
    const QString saved = QSettings().value("theme/name", QStringLiteral("Analog")).toString();
    if (!apply(saved))
        apply(QStringLiteral("System"));
}

QString Theme::saveCurrentAs(const QString &name, QString *error) {
    try {
        return qs(af2::theme_save_as(Utf8(dataDir()), Utf8(m_name), Utf8(name)));
    } catch (const rust::Error &e) {
        if (error)
            *error = QString::fromUtf8(e.what());
        return {};
    }
}

QString Theme::import(const QString &path, QString *error) {
    try {
        const QString name = qs(af2::theme_import(Utf8(dataDir()), Utf8(path)));
        apply(name);
        return name;
    } catch (const rust::Error &e) {
        if (error)
            *error = QString::fromUtf8(e.what());
        return {};
    }
}
