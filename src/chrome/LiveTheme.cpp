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

double elevation() {
    const QDateTime now = QDateTime::currentDateTime();
    const double secs = now.toMSecsSinceEpoch() / 1000.0;
    const double offset = now.offsetFromUtc() / 60.0;
    const QByteArray zone = QTimeZone::systemTimeZoneId();
#ifdef Q_OS_WIN
    const QByteArray win = QTimeZone::ianaIdToWindowsId(zone);
#else
    const QByteArray win;
#endif
    return af2::theme_sun_elevation(secs, offset, Utf8(QString::fromUtf8(zone)), Utf8(QString::fromUtf8(win)));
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
