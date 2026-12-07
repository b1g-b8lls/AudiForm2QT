// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.
#include "chrome/LiveTheme.h"

#include "Theme.h"

#include "rust/cxx.h"
#include "af2_bridge_cxx/lib.h"

#include <QApplication>
#include <QDateTime>
#include <QSettings>
#include <QTimeZone>
#include <QTimer>
#include <algorithm>
#include <cmath>

namespace {
struct Utf8 {
    QByteArray b;
    explicit Utf8(const QString &s) : b(s.toUtf8()) {}
    operator rust::Str() const { return rust::Str(b.constData(), static_cast<size_t>(b.size())); }
};

const QString kDay = QString::fromUtf8("Mall Pastel '95 (モール・パステル '95)");
const QString kNight = QString::fromUtf8("Mall Pastel '95 Night (モール・パステル '95 ナイト)");

// The sun's height the shown look is for (NaN: shown as it is).
double g_key = std::nan("");
} // namespace

namespace LiveTheme {

namespace {
struct Clock {
    double secs, offset;
    QByteArray zone, win;
};
Clock clockNow() {
    const QDateTime now = QDateTime::currentDateTime();
    Clock c{now.toMSecsSinceEpoch() / 1000.0, now.offsetFromUtc() / 60.0, QTimeZone::systemTimeZoneId(), {}};
#ifdef Q_OS_WIN
    c.win = QTimeZone::ianaIdToWindowsId(c.zone);
#endif
    return c;
}
// The saved place, handed to the core once.
void sendPlace(const std::optional<QPointF> &p) { af2::theme_set_place(p.has_value(), p ? p->x() : 0, p ? p->y() : 0); }
} // namespace

double elevation() {
    static const bool sent = (sendPlace(place()), true);
    Q_UNUSED(sent);
    const Clock c = clockNow();
    return af2::theme_sun_elevation(c.secs, c.offset, Utf8(QString::fromUtf8(c.zone)), Utf8(QString::fromUtf8(c.win)));
}

std::optional<QPointF> place() {
    const QVariantList v = QSettings().value("prefs/livePlace").toList();
    if (v.size() != 2)
        return std::nullopt;
    bool okLat = false, okLon = false;
    const double lat = v[0].toDouble(&okLat), lon = v[1].toDouble(&okLon);
    if (!okLat || !okLon || !std::isfinite(lat) || !std::isfinite(lon))
        return std::nullopt;
    return QPointF(std::clamp(lat, -90.0, 90.0), std::clamp(lon, -180.0, 180.0));
}

void setPlace(std::optional<QPointF> latLon) {
    if (latLon)
        latLon = QPointF(std::clamp(latLon->x(), -90.0, 90.0), std::clamp(latLon->y(), -180.0, 180.0));
    if (latLon == place())
        return;
    QSettings s;
    if (latLon)
        s.setValue("prefs/livePlace", QVariantList{latLon->x(), latLon->y()});
    else
        s.remove("prefs/livePlace");
    sendPlace(latLon);
    // A live theme shows the sky of the new place at once.
    Theme *th = Theme::instance();
    const double key =
        af2::theme_live_key(Utf8(Theme::dataDir()), Utf8(th->current()), elevation(), Utf8(phase()));
    const bool same = (std::isnan(key) && std::isnan(g_key)) || key == g_key;
    if (!same)
        th->apply(th->current());
}

QPointF zonePlace(QString *label) {
    const Clock c = clockNow();
    const af2::SunPlace p = af2::theme_sun_place(c.offset, Utf8(QString::fromUtf8(c.zone)), Utf8(QString::fromUtf8(c.win)));
    if (label)
        *label = QString::fromUtf8(p.label.data(), static_cast<qsizetype>(p.label.size()));
    return QPointF(p.lat, p.lon);
}

QString todayThere(QPointF latLon) {
    const Clock c = clockNow();
    const rust::String t = af2::theme_sun_today(latLon.x(), latLon.y(), c.secs, c.offset);
    return QString::fromUtf8(t.data(), static_cast<qsizetype>(t.size()));
}

QString phase() { return QSettings().value("theme/mallPhase", QStringLiteral("day")).toString(); }

void setPhase(const QString &key) {
    if (key == phase())
        return;
    QSettings().setValue("theme/mallPhase", key);
    Theme *th = Theme::instance();
    if (takesPhase(th->current()))
        th->apply(th->current());
}

QList<QPair<QString, QString>> phases() {
    // As upstream's mall_life PHASES (the heights are the core's).
    return {{"day", QObject::tr("Day")},         {"golden", QObject::tr("Golden Hour")},
            {"low", QObject::tr("Low Sun")},     {"sunset", QObject::tr("Sunset")},
            {"dusk", QObject::tr("Dusk")},       {"mauve", QObject::tr("Mauve")},
            {"blue", QObject::tr("Blue Hour")},  {"twilight", QObject::tr("Twilight")},
            {"night", QObject::tr("Night")}};
}

QString phaseName(const QString &key) {
    for (const auto &p : phases())
        if (p.first == key)
            return p.second;
    return phases().first().second;
}

QString phaseTheme() { return kDay; }

bool takesPhase(const QString &name) { return name == kDay; }

QString prepare(const QString &name) {
    QString n = name;
    if (n == kNight) {
        QSettings().setValue("theme/mallPhase", QStringLiteral("night"));
        n = kDay;
    }
    const double h = elevation();
    const QString ph = phase();
    af2::theme_set_sky(h, Utf8(ph));
    g_key = af2::theme_live_key(Utf8(Theme::dataDir()), Utf8(n), h, Utf8(ph));
    return n;
}

void install(Theme *theme) {
    auto *timer = new QTimer(theme);
    timer->setInterval(30 * 1000);
    QObject::connect(timer, &QTimer::timeout, theme, [theme] {
        // Not while a button is held (a drag, a slider): the next check.
        if (QApplication::mouseButtons() != Qt::NoButton)
            return;
        const double key =
            af2::theme_live_key(Utf8(Theme::dataDir()), Utf8(theme->current()), elevation(), Utf8(phase()));
        const bool same = (std::isnan(key) && std::isnan(g_key)) || key == g_key;
        if (!same)
            theme->apply(theme->current());
    });
    timer->start();
}

} // namespace LiveTheme
