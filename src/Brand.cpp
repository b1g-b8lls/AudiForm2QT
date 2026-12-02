// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.
#include "Brand.h"

#include <QFile>
#include <QPainter>
#include <QSvgRenderer>

namespace Brand {

namespace {
QByteArray source() {
    static const QByteArray svg = [] {
        QFile f(QStringLiteral(":/af2/logo/audiform2-mark.svg"));
        return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray();
    }();
    return svg;
}
QByteArray hex(const QColor &c) { return c.name(QColor::HexRgb).toUpper().toLatin1(); }
} // namespace

QByteArray markSvg(const QPalette &pal) {
    // The file's cyan and magenta are the default theme's accent and
    // second accent; upstream draws them in the theme's (the white stays).
    QByteArray svg = source();
    svg.replace("#00EAFF", hex(pal.color(QPalette::Highlight)));
    svg.replace("#FF2EA6", hex(pal.color(QPalette::LinkVisited)));
    return svg;
}

QPixmap mark(int px, const QPalette &pal, qreal dpr) {
    QPixmap pm(QSize(px, px) * dpr);
    pm.setDevicePixelRatio(dpr);
    pm.fill(Qt::transparent);
    QSvgRenderer r(markSvg(pal));
    if (r.isValid()) {
        QPainter p(&pm);
        p.setRenderHint(QPainter::Antialiasing);
        r.render(&p, QRectF(0, 0, px, px));
    }
    return pm;
}

QIcon appIcon() {
    QIcon icon;
    for (int s : {16, 20, 24, 32, 40, 48, 64, 128, 256})
        icon.addFile(QStringLiteral(":/af2/icon/audiform2-%1.png").arg(s), QSize(s, s));
    return icon;
}

} // namespace Brand
