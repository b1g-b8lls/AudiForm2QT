// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.
// After AudiForm 2's app/src/jingles.rs; © The Audiform2 contributors,
// GPL-3.0-or-later.
#include "chrome/Jingles.h"

#include "Theme.h"
#include "rust/cxx.h"
#include "af2_bridge_cxx/lib.h"

#include <QFile>
#include <QSettings>

namespace Jingles {

namespace {
bool g_screenshot = false;

rust::Str str(const QByteArray &b) { return rust::Str(b.constData(), static_cast<size_t>(b.size())); }
rust::Slice<const uint8_t> bytesOf(const QByteArray &b) {
    return rust::Slice<const uint8_t>(reinterpret_cast<const uint8_t *>(b.constData()), static_cast<size_t>(b.size()));
}
} // namespace

Sound sound(const QString &name, const QString &theme) {
    if (name.isEmpty())
        return {};
    // A built-in one: a plain name.
    if (!name.contains(QLatin1Char('.')) && !name.contains(QLatin1Char('/'))) {
        QFile f(QStringLiteral(":/af2/jingles/%1.flac").arg(name));
        if (f.open(QIODevice::ReadOnly))
            return {f.readAll(), QStringLiteral("flac")};
        return {};
    }
    // A theme file's own, by its file name.
    const QString lower = name.toLower();
    QString ext;
    for (const char *e : {"wav", "flac", "ogg", "mp3"})
        if (lower.endsWith(QLatin1Char('.') + QLatin1String(e)))
            ext = QLatin1String(e);
    if (ext.isEmpty())
        return {};
    const QByteArray data = Theme::dataDir().toUtf8(), th = theme.toUtf8(), n = name.toUtf8();
    const rust::Vec<uint8_t> b = af2::theme_file_bytes(str(data), str(th), str(n));
    return {QByteArray(reinterpret_cast<const char *>(b.data()), static_cast<qsizetype>(b.size())), ext};
}

quint64 frames(const QString &name, const QString &theme) {
    const Sound s = sound(name, theme);
    if (s.bytes.isEmpty())
        return 0;
    const QByteArray ext = s.ext.toUtf8();
    return af2::jingle_frames(bytesOf(s.bytes), str(ext));
}

bool splashesOn() { return QSettings().value(QStringLiteral("prefs/splashes"), true).toBool(); }
bool jingleOn() { return QSettings().value(QStringLiteral("prefs/jingle"), true).toBool(); }
double jingleDb() { return QSettings().value(QStringLiteral("prefs/jingleDb"), kDefaultDb).toDouble(); }

bool shouldPlay(bool splashes, bool jingle, const QString &themeJingle, bool screenshot) {
    return splashes && jingle && !themeJingle.isEmpty() && !screenshot;
}

bool screenshotRun() { return g_screenshot || qEnvironmentVariableIsSet("AF2_SCREENSHOT"); }
void setScreenshotRun(bool on) { g_screenshot = on; }

QString currentName() {
    const Theme *th = Theme::instance();
    // The System theme draws no chrome, but keeps upstream's jingle.
    return th->look().isEmpty() ? QStringLiteral("system") : th->lookString("jingle");
}

bool playStartup(af2::Editor &editor) {
    const QString name = currentName();
    if (!shouldPlay(splashesOn(), jingleOn(), name, screenshotRun()))
        return false;
    return play(editor, name, Theme::instance()->current(), jingleDb());
}

bool play(af2::Editor &editor, const QString &name, const QString &theme, double db) {
    const Sound s = sound(name, theme);
    if (s.bytes.isEmpty())
        return false;
    const QByteArray ext = s.ext.toUtf8();
    return editor.play_jingle(bytesOf(s.bytes), str(ext), float(db));
}

void fade(af2::Editor &editor, double secs) { editor.fade_jingle(float(secs)); }

} // namespace Jingles
