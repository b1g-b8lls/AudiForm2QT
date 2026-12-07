// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.
// Adapted from AudiForm 2's app/src/skin.rs, © The Audiform2 contributors,
// GPL-3.0-or-later.
#include "Prefs.h"
#include "chrome/Skin.h"

#include "Theme.h"
#include "chrome/ChromeFx.h"
#include "rust/cxx.h"           // --- p2-look
#include "af2_bridge_cxx/lib.h" // --- p2-look: theme_file_bytes
#include "chrome/Marker.h"      // --- p2-look
#include "chrome/MallLife.h"

#include <QApplication>
#include <QEvent>
#include <QHash>
#include <QImage>
#include <QJsonArray>
#include <QMainWindow>
#include <QMenuBar>
#include <QPainter>
#include <QPainterPath>
#include <QPixmap>
#include <QPointer>
#include <QStackedWidget>
#include <QStatusBar>
#include <QTabBar>
#include <QTabWidget>
#include <QToolBar>
#include <algorithm>
#include <cmath>
#include <map>

namespace {

// Width of a column at the window's edge, and the Greek key band's
// height (points), when the theme gives none.
constexpr double kColumn = 26.0;
constexpr double kMeander = 14.0;
// Pixels per point in the neon sign pictures; the sign is shown a little
// larger than it was drawn; how far its glow reaches past the tubes.
constexpr double kNeonScale = 4.0, kNeonZoom = 1.4, kNeonSpill = 13.0;

QColor rgbOf(const QJsonValue &v) {
    const QJsonArray a = v.toArray();
    return a.size() >= 3 ? QColor(a[0].toInt(), a[1].toInt(), a[2].toInt()) : QColor();
}

// The theme's fields the skin draws from (Theme::look()).
struct Look {
    bool on = false;    // a drawn theme
    bool retro = false; // Grey Desktop '95's chrome draws its own bevels
    QString columns, barPicture, titlePicture, titleText, statusText, laneArt, live;
    double columnWidth = kColumn, bandHeight = kMeander, liveMix = 0, neonLife = 0, confetti = 0, fountain = 0;
    bool dark = true;
    bool barsFull = false, realistic = false, invert = false;
    QColor panel, panelRaised, border, text, textDim, accent;
    QColor meanderBg, titleColor, neon, statusColor, tabActive, buttonOn, clockFace, clockDigits;
    QColor bevelHi, bevelLo, bevelShadow, checkA, checkB; // invalid: none
    bool hasBevel() const { return bevelHi.isValid() && !retro; }
    bool hasChecker() const { return checkA.isValid(); }
    double checkerHeight() const { return realistic && !columns.isEmpty() ? 20.0 : 12.0; }
};

Look g_look;

Look readLook() {
    Look l;
    const QJsonObject o = Theme::instance()->look();
    if (o.isEmpty())
        return l;
    l.on = true;
    l.retro = o.value("chrome").toString() == QLatin1String("win95");
    l.columns = o.value("columns").toString();
    l.barPicture = o.value("bar_picture").toString();
    l.titlePicture = o.value("title_picture").toString();
    l.titleText = o.value("title_text").toString();
    l.statusText = o.value("status_text").toString();
    l.laneArt = o.value("lane_art").toString();
    l.live = o.value("live").toString();
    l.liveMix = o.value("live_mix").toDouble(0);
    l.neonLife = o.value("neon_life").toDouble(0);
    l.confetti = o.value("confetti").toDouble(0);
    l.fountain = o.value("fountain").toDouble(0);
    if (!Prefs::themeAnimates()) // upstream: motion off or Lite stills them
        l.neonLife = l.confetti = l.fountain = 0;
    l.dark = o.value("dark").toBool(true);
    if (o.value("column_width").toDouble(0) > 0)
        l.columnWidth = o.value("column_width").toDouble();
    if (o.value("band_height").toDouble(0) > 0)
        l.bandHeight = o.value("band_height").toDouble();
    l.barsFull = o.value("bars_full_width").toBool();
    l.realistic = o.value("realistic").toBool();
    l.invert = o.value("invert_selection").toBool();
    l.panel = rgbOf(o.value("panel"));
    l.panelRaised = rgbOf(o.value("panel_raised"));
    l.border = rgbOf(o.value("border"));
    l.text = rgbOf(o.value("text"));
    l.textDim = rgbOf(o.value("text_dim"));
    l.accent = rgbOf(o.value("accent"));
    l.meanderBg = rgbOf(o.value("meander_bg"));
    l.titleColor = rgbOf(o.value("title_color"));
    l.neon = rgbOf(o.value("neon"));
    l.statusColor = rgbOf(o.value("status_color"));
    l.tabActive = rgbOf(o.value("tab_active"));
    l.buttonOn = rgbOf(o.value("button_on"));
    const QJsonArray clock = o.value("clock").toArray();
    if (clock.size() == 2) {
        l.clockFace = rgbOf(clock[0]);
        l.clockDigits = rgbOf(clock[1]);
    }
    const QJsonArray bevel = o.value("bevel").toArray();
    if (bevel.size() == 3) {
        l.bevelHi = rgbOf(bevel[0]);
        l.bevelLo = rgbOf(bevel[1]);
        l.bevelShadow = rgbOf(bevel[2]);
    }
    const QJsonArray checker = o.value("checker").toArray();
    if (checker.size() == 2) {
        l.checkA = rgbOf(checker[0]);
        l.checkB = rgbOf(checker[1]);
    }
    return l;
}

const Look &look() { return g_look; }

QColor mix(const QColor &a, const QColor &b, double t) {
    return QColor::fromRgbF(a.redF() + (b.redF() - a.redF()) * t, a.greenF() + (b.greenF() - a.greenF()) * t,
                            a.blueF() + (b.blueF() - a.blueF()) * t);
}

// ------------------------------------------------------------ pictures

// The theme's picture `name` (":/af2/themes/<name>.png|.jpg"), decoded
// once; null when there is none.
const QImage &image(const QString &name) {
    static QHash<QString, QImage> cache;
    // --- p2-look: by theme too (theme files may share picture names)
    const QString key = Theme::instance()->current() + QLatin1Char('|') + name;
    auto it = cache.find(key);
    if (it == cache.end()) {
        QImage img;
        if (!name.isEmpty())
            for (const char *ext : {".png", ".jpg"}) {
                img = QImage(QStringLiteral(":/af2/themes/") + name + QLatin1String(ext));
                if (!img.isNull())
                    break;
            }
        // --- p2-look: a theme file's own pictures (its columns, lane art,
        // bars): carried in its assets or beside it, by file name or the
        // made-up name + .png, as upstream's pictures.rs
        if (img.isNull() && !name.isEmpty()) {
            const QByteArray data = Theme::dataDir().toUtf8(), th = Theme::instance()->current().toUtf8();
            for (const QString &n : {name, name.contains(QLatin1Char('.')) ? QString() : name + QStringLiteral(".png")}) {
                if (n.isEmpty() || !img.isNull())
                    continue;
                const QByteArray nb = n.toUtf8();
                const rust::Vec<uint8_t> b = af2::theme_file_bytes(rust::Str(data.constData(), size_t(data.size())),
                                                                   rust::Str(th.constData(), size_t(th.size())),
                                                                   rust::Str(nb.constData(), size_t(nb.size())));
                if (!b.empty())
                    img.loadFromData(b.data(), int(b.size()));
            }
        }
        // --- end p2-look
        if (!img.isNull())
            img = img.convertToFormat(QImage::Format_ARGB32_Premultiplied);
        it = cache.insert(key, img); // --- p2-look: key
    }
    return *it;
}

bool has(const QString &name) { return !image(name).isNull(); }

// Height over width of picture `name`, or `fallback` when there is none.
double ratio(const QString &name, double fallback) {
    const QImage &img = image(name);
    return img.isNull() || img.width() == 0 ? fallback : double(img.height()) / img.width();
}

// Picture `name` at `size` points for a `dpr` screen, smoothly scaled once.
QPixmap scaled(const QString &name, QSizeF size, qreal dpr) {
    static QHash<QString, QPixmap> cache;
    const QSize px(std::max(1, int(std::lround(size.width() * dpr))), std::max(1, int(std::lround(size.height() * dpr))));
    const QString key = QStringLiteral("%1|%2|%3x%4").arg(Theme::instance()->current(), name).arg(px.width()).arg(px.height()); // --- p2-look: by theme
    auto it = cache.find(key);
    if (it == cache.end()) {
        if (cache.size() > 64)
            cache.clear();
        const QImage &img = image(name);
        QPixmap pm;
        if (!img.isNull())
            pm = QPixmap::fromImage(img.scaled(px, Qt::IgnoreAspectRatio, Qt::SmoothTransformation));
        it = cache.insert(key, pm);
    }
    QPixmap pm = *it;
    pm.setDevicePixelRatio(dpr);
    return pm;
}

qreal dprOf(QPainter &p) { return p.device() ? p.device()->devicePixelRatioF() : 1.0; }

// Picture `name` tiled across `rect`, `tile` points a repeat, lined up so
// a repeat starts at `origin`.
void tile(QPainter &p, const QRectF &rect, const QString &name, QSizeF tileSize, double opacity, QPointF origin) {
    const qreal dpr = dprOf(p);
    // Whole device pixels a repeat, so they meet without seams.
    tileSize = QSizeF(std::max(1.0, std::round(tileSize.width() * dpr)) / dpr,
                      std::max(1.0, std::round(tileSize.height() * dpr)) / dpr);
    const QPixmap pm = scaled(name, tileSize, dpr);
    if (pm.isNull() || rect.isEmpty())
        return;
    const double ox = std::fmod(rect.left() - origin.x(), tileSize.width());
    const double oy = std::fmod(rect.top() - origin.y(), tileSize.height());
    p.save();
    p.setOpacity(p.opacity() * opacity);
    p.drawTiledPixmap(rect, pm, QPointF(ox < 0 ? ox + tileSize.width() : ox, oy < 0 ? oy + tileSize.height() : oy));
    p.restore();
}

void picture(QPainter &p, const QRectF &rect, const QString &name, double opacity) {
    if (rect.isEmpty())
        return;
    const QPixmap pm = scaled(name, rect.size(), dprOf(p));
    if (pm.isNull())
        return;
    p.save();
    p.setOpacity(p.opacity() * opacity);
    p.drawPixmap(rect.topLeft(), pm);
    p.restore();
}

// ------------------------------------------------------------ the pieces

// The columns down one edge (`rect`, in the column's own widget).
void paintColumn(QPainter &p, const QRectF &r, bool left) {
    const Look &L = look();
    const QString k = L.realistic ? L.columns + QStringLiteral("-real") : L.columns;
    const double w = r.width();
    // The capital and base at their pictures' own shapes (the Mall ones
    // are 26 by 30 and 26 by 24). A theme without them runs its shaft the
    // column's whole length.
    const bool hasCap = has(k + "-capital"), hasBase = has(k + "-base");
    const double capH = hasCap ? w * ratio(k + "-capital", 30.0 / 26.0) : 0.0;
    const double baseH = hasBase ? w * ratio(k + "-base", 24.0 / 26.0) : 0.0;
    const QRectF cap(r.left(), r.top(), w, capH);
    const QRectF base(r.left(), r.bottom() - baseH, w, baseH);
    const QRectF shaft(r.left(), cap.bottom(), w, base.top() - cap.bottom());
    for (const auto &[name, a] : Skin::layers(k, true)) {
        // A shaft repeats at its own picture's shape (the Mall ones are 26
        // by 12; a theme's own may be taller).
        const QString shaftName = name + "-shaft";
        const double th = w * ratio(shaftName, 12.0 / 26.0);
        // With a base the repeats start under the capital; without one
        // they line up from the bottom, so the last ends flush with the foot.
        tile(p, shaft, shaftName, {w, th}, a, hasBase ? shaft.topLeft() : shaft.bottomLeft());
        if (hasCap)
            picture(p, cap, name + "-capital", a);
        // The right-hand column may have a base of its own, drawn only
        // there; without a base it is laid over the shaft's last repeat.
        const QString own = name + "-base-right";
        const bool ownThere = !left && has(own);
        if (hasBase) {
            picture(p, base, ownThere ? own : name + "-base", a);
        } else if (ownThere) {
            const double h = w * ratio(own, th / w);
            picture(p, QRectF(r.left(), r.bottom() - h, w, h), own, a);
        }
    }
}

// A bar's (or tab strip's) marble, if the theme has one.
bool paintBar(QPainter &p, const QRectF &rect) {
    const Look &L = look();
    if (!L.on || L.barPicture.isEmpty())
        return false;
    p.fillRect(rect, L.panelRaised);
    for (const auto &[name, a] : Skin::layers(L.barPicture, true))
        tile(p, rect, name, {400, 400}, a, rect.topLeft());
    return true;
}

// The checkerboard strip: squares of the theme's two checker colours, or
// glazed ceramic tiles for a realistic theme.
void paintChecker(QPainter &p, const QRectF &rect) {
    const Look &L = look();
    p.fillRect(rect, L.checkB);
    if (L.realistic && !L.columns.isEmpty()) {
        const QString name = L.columns + "-tiles";
        if (has(name)) {
            // Two rows of tiles, each 10 points square.
            for (const auto &[n, a] : Skin::layers(name, true))
                tile(p, rect, n, {160, rect.height()}, a, rect.topLeft());
            // Light off a fountain, playing on the glaze.
            MallLife::fountain(p, rect, ChromeFx::instance()->clock(), L.fountain);
            return;
        }
    }
    const double s = rect.height() / 2.0;
    int row = 0;
    for (double y = rect.top(); y < rect.bottom() - 0.5; y += s, ++row)
        for (double x = rect.left() + (row % 2 ? s : 0.0); x < rect.right(); x += 2 * s)
            p.fillRect(QRectF(x, y, s, s).intersected(rect), L.checkA);
}

// The Greek key band under the menu bar, ruled above and below.
void paintMeander(QPainter &p, const QRectF &rect) {
    const Look &L = look();
    p.fillRect(rect, L.meanderBg.isValid() ? L.meanderBg : L.panelRaised);
    const QString name = L.columns + "-meander";
    // Repeats at its picture's shape (the Mall ones are 24 by 14).
    const double h = rect.height();
    tile(p, rect, name, {h / ratio(name, 14.0 / 24.0), h}, 1.0, rect.topLeft());
    p.setPen(QPen(L.border, 1));
    p.drawLine(QPointF(rect.left(), rect.top() + 0.5), QPointF(rect.right(), rect.top() + 0.5));
    p.drawLine(QPointF(rect.left(), rect.bottom() - 0.5), QPointF(rect.right(), rect.bottom() - 0.5));
}

// Text with a soft neon halo when there is one (`glow` valid), its core
// paler than the glow so the letters read.
void neonText(QPainter &p, const QRectF &box, Qt::Alignment align, const QString &text, const QColor &col,
              const QColor &glow) {
    if (glow.isValid()) {
        for (const auto &[d, a] : {std::pair{2.4, 20}, std::pair{1.3, 42}}) {
            QColor g = glow;
            g.setAlpha(a);
            p.setPen(g);
            for (const QPointF v : {QPointF(d, 0), QPointF(-d, 0), QPointF(0, d), QPointF(0, -d)})
                p.drawText(box.translated(v), align, text);
        }
        p.setPen(mix(col, Qt::white, 0.45));
    } else {
        p.setPen(col);
    }
    p.drawText(box, align, text);
}

bool isNeon(const QString &name) {
    return name == QLatin1String("mall-day-neon") || name == QLatin1String("mall-night-neon");
}

// ------------------------------------------------------------ widgets

class Column : public QWidget {
public:
    Column(QWidget *parent, bool left) : QWidget(parent), m_left(left) {
        setAttribute(Qt::WA_TransparentForMouseEvents);
        setObjectName(left ? "SkinColumnLeft" : "SkinColumnRight");
    }
    // The part between the bars, for a theme whose bars span the window.
    void setSpan(double top, double bottom) {
        m_top = top;
        m_bottom = bottom;
        update();
    }

protected:
    void paintEvent(QPaintEvent *) override {
        QPainter p(this);
        p.setRenderHint(QPainter::SmoothPixmapTransform);
        const QRectF r = rect();
        if (look().barsFull && m_bottom > m_top) {
            // The bars run over the column's ends.
            const QRectF col(0, m_top, r.width(), m_bottom - m_top);
            if (!paintBar(p, QRectF(0, 0, r.width(), m_top)))
                p.fillRect(QRectF(0, 0, r.width(), m_top), look().panelRaised);
            if (!paintBar(p, QRectF(0, m_bottom, r.width(), r.height() - m_bottom)))
                p.fillRect(QRectF(0, m_bottom, r.width(), r.height() - m_bottom), look().panelRaised);
            paintColumn(p, col, m_left);
        } else {
            paintColumn(p, r, m_left);
        }
    }

private:
    bool m_left;
    double m_top = 0, m_bottom = 0;
};

class Checker : public QWidget {
public:
    explicit Checker(QWidget *parent) : QWidget(parent) {
        setAttribute(Qt::WA_TransparentForMouseEvents);
        setObjectName("SkinChecker");
        // The fountain's light moves on the glazed tiles.
        connect(ChromeFx::instance(), &ChromeFx::tick, this, [this] {
            if (playing())
                update();
        });
        connect(Theme::instance(), &Theme::changed, this, [this] { holdClock(); });
        holdClock();
    }
    ~Checker() override { ChromeFx::instance()->hold(this, false); }

private:
    bool playing() const {
        const Look &L = look();
        return L.on && L.realistic && L.fountain > 0 && !L.columns.isEmpty() && isVisible();
    }
    void holdClock() { ChromeFx::instance()->hold(this, playing()); }

protected:
    void showEvent(QShowEvent *) override { holdClock(); }
    void hideEvent(QHideEvent *) override { ChromeFx::instance()->hold(this, false); }

protected:
    void paintEvent(QPaintEvent *) override {
        QPainter p(this);
        paintChecker(p, rect());
    }
};

class Meander : public QWidget {
public:
    explicit Meander(QWidget *parent) : QWidget(parent) {
        setObjectName("SkinMeander");
        setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    }
    // As wide as the bar gives it (it stretches), never wider.
    QSize sizeHint() const override { return {1, height()}; }
    QSize minimumSizeHint() const override { return {1, height()}; }

protected:
    void paintEvent(QPaintEvent *) override {
        QPainter p(this);
        paintMeander(p, rect());
    }
};

// The room the title takes at the start of the menu bar.
class TitleRoom : public QWidget {
public:
    explicit TitleRoom(QWidget *parent) : QWidget(parent) {
        setObjectName("SkinTitleRoom");
        setAttribute(Qt::WA_TransparentForMouseEvents);
    }
    QSize sizeHint() const override { return m_size; }
    QSize minimumSizeHint() const override { return m_size; }
    void setRoom(QSize s) {
        m_size = s;
        setFixedSize(s);
        updateGeometry();
    }

private:
    QSize m_size{0, 0};
};

// The theme's own title, drawn over the menu bar (a neon sign's glow may
// spill past it): the sign, a picture, or a line of text.
class TitleSign : public QWidget {
public:
    explicit TitleSign(QWidget *parent) : QWidget(parent) {
        setObjectName("SkinTitle");
        setAttribute(Qt::WA_TransparentForMouseEvents);
        connect(ChromeFx::instance(), &ChromeFx::tick, this, [this] {
            if (isVisible() && m_neon)
                update();
        });
    }
    ~TitleSign() override { ChromeFx::instance()->hold(this, false); }

    // The room it needs in the menu bar (and sets itself up for the theme).
    QSize prepare() {
        const Look &L = look();
        m_neon = false;
        m_text.clear();
        m_picture.clear();
        QSize room(0, 0);
        if (L.on && isNeon(L.titlePicture) && has(L.titlePicture)) {
            m_neon = true;
            const QImage &img = image(L.titlePicture);
            m_size = QSizeF(img.width(), img.height()) / kNeonScale * kNeonZoom;
            room = QSize(int(std::ceil(m_size.width() - 2 * kNeonSpill)) + 10,
                         int(std::ceil(m_size.height() - 2 * kNeonSpill)));
        } else if (L.on && has(L.titlePicture)) {
            m_picture = L.titlePicture;
            const QImage &img = image(L.titlePicture);
            m_size = QSizeF(20.0 * img.width() / std::max(1, img.height()), 20.0);
            room = QSize(int(std::ceil(m_size.width())) + 16, 20);
        } else if (L.on && !L.titleText.isEmpty()) {
            m_text = L.titleText;
            const QFontMetricsF fm(titleFont());
            m_size = QSizeF(fm.horizontalAdvance(m_text), fm.height());
            room = QSize(int(std::ceil(m_size.width())) + 20, int(std::ceil(m_size.height())));
        }
        ChromeFx::instance()->hold(this, m_neon);
        setVisible(room.width() > 0);
        update();
        return room;
    }
    // Placed over `room` (in the parent's coordinates).
    void place(const QRect &room) {
        if (m_neon) {
            setGeometry(QRectF(QPointF(room.center()) + QPointF(0.5, 0.5) - QPointF(m_size.width(), m_size.height()) / 2, m_size)
                            .toAlignedRect());
        } else {
            setGeometry(room.adjusted(-4, -4, 4, 4));
        }
        raise();
    }

protected:
    void paintEvent(QPaintEvent *) override {
        const Look &L = look();
        QPainter p(this);
        p.setRenderHint(QPainter::SmoothPixmapTransform);
        p.setRenderHint(QPainter::TextAntialiasing);
        if (m_neon) {
            const qreal dpr = devicePixelRatioF();
            const QRectF r(QPointF(0, 0), QSizeF(width(), height()));
            if (L.neonLife > 0) {
                // It hums, and now and then a letter stutters.
                const double now = ChromeFx::instance()->clock();
                const auto levels = MallLife::letterLevels(now, float(L.neonLife));
                const double k = MallLife::hum(now, float(L.neonLife));
                for (const auto &[name, a] : Skin::layers(L.titlePicture, false))
                    drawSign(p, r, name, levels, k * a, dpr);
            } else {
                // The gas breathes, slowly and barely.
                const double t = ChromeFx::instance()->t();
                const double k = 0.96 + 0.04 * std::sin(t * 1.7) * std::cos(t * 0.43);
                std::array<float, 8> full;
                full.fill(1.0f);
                for (const auto &[name, a] : Skin::layers(L.titlePicture, false))
                    drawSign(p, r, name, full, k * a, dpr);
            }
        } else if (!m_picture.isEmpty()) {
            picture(p, QRectF(QPointF(4 + (width() - 8 - m_size.width()) / 2, (height() - m_size.height()) / 2), m_size),
                    m_picture, 1.0);
        } else if (!m_text.isEmpty()) {
            p.setFont(titleFont());
            const QColor col = L.titleColor.isValid() ? L.titleColor : L.accent;
            const QRectF box(4 + 10, 0, width() - 14, height());
            // Heavy: the title is drawn twice, a hair apart.
            neonText(p, box, Qt::AlignLeft | Qt::AlignVCenter, m_text, col, L.neon);
            p.setPen(col);
            p.drawText(box.translated(0.6, 0), Qt::AlignLeft | Qt::AlignVCenter, m_text);
        }
    }

private:
    static QFont titleFont() {
        QFont f = QApplication::font();
        f.setPixelSize(14);
        return f;
    }
    void drawSign(QPainter &p, const QRectF &r, const QString &name, const std::array<float, 8> &levels, double opacity,
                  qreal dpr) {
        Cached &c = m_signs[name];
        if (!c.tried) {
            c.tried = true;
            c.sign.load(name);
        }
        const QSize px = (r.size() * dpr).toSize();
        if (c.scaled.isNull() || c.levels != levels || c.scaled.size() != px) {
            const QImage &src = c.sign.loaded() ? c.sign.image(levels) : image(name);
            if (src.isNull())
                return;
            c.scaled = src.scaled(px, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
            c.scaled.setDevicePixelRatio(dpr);
            c.levels = levels;
        }
        p.save();
        p.setOpacity(std::clamp(opacity, 0.0, 1.0));
        p.drawImage(r.topLeft(), c.scaled);
        p.restore();
    }
    struct Cached {
        bool tried = false;
        MallLife::Sign sign;
        QImage scaled;
        std::array<float, 8> levels{};
    };
    std::map<QString, Cached> m_signs;
    bool m_neon = false;
    QSizeF m_size;
    QString m_text, m_picture;
};

// The theme's line at the right of the status bar, lit like the sign.
class StatusLine : public QWidget {
public:
    explicit StatusLine(QWidget *parent) : QWidget(parent) { setObjectName("SkinStatusLine"); }
    QSize sizeHint() const override {
        const QFontMetrics fm(lineFont());
        return {fm.horizontalAdvance(look().statusText) + 12, fm.height()};
    }
    QSize minimumSizeHint() const override { return sizeHint(); }

protected:
    void paintEvent(QPaintEvent *) override {
        const Look &L = look();
        QPainter p(this);
        p.setFont(lineFont());
        const QColor col = L.statusColor.isValid() ? L.statusColor : L.textDim;
        // The theme's neon, or a soft glow of its own colour.
        const QColor glow = L.neon.isValid() ? L.neon : (!L.columns.isEmpty() ? L.statusColor : QColor());
        neonText(p, QRectF(0, 0, width() - 4, height()), Qt::AlignRight | Qt::AlignVCenter, L.statusText, col, glow);
    }

private:
    static QFont lineFont() {
        QFont f = QApplication::font();
        f.setPixelSize(13);
        return f;
    }
};

// ------------------------------------------------------------ the window

class Controller : public QObject {
public:
    explicit Controller(QMainWindow *w) : QObject(w), m_window(w) {
        m_left = new Column(w, true);
        m_right = new Column(w, false);
        m_checker = new Checker(w);
        // The Greek key band: a bar of its own between the menu bar and
        // the tools.
        m_bandBar = new QToolBar(QStringLiteral("Skin band"), w);
        m_bandBar->setObjectName("SkinBand");
        m_bandBar->setMovable(false);
        m_bandBar->setFloatable(false);
        m_bandBar->toggleViewAction()->setVisible(false);
        m_bandBar->setStyleSheet(QStringLiteral(
            "QToolBar#SkinBand { border: none; padding: 0px; margin: 0px; spacing: 0px; background: transparent; }"));
        m_band = new Meander(m_bandBar);
        m_bandBar->addWidget(m_band);
        if (QToolBar *tools = w->findChild<QToolBar *>("ToolsToolBar")) {
            w->insertToolBar(tools, m_bandBar);
            w->insertToolBarBreak(tools);
        } else {
            w->addToolBar(Qt::TopToolBarArea, m_bandBar);
        }
        m_bars = {w->menuBar(), w->statusBar(), w->findChild<QToolBar *>("ToolsToolBar")};
        m_room = new TitleRoom(w->menuBar());
        m_sign = new TitleSign(w);
        m_status = new StatusLine(w->statusBar());
        w->statusBar()->addPermanentWidget(m_status);
        w->installEventFilter(this);
        m_room->installEventFilter(this);
        for (QWidget *bar : bars())
            bar->installEventFilter(this);
        connect(Theme::instance(), &Theme::changed, this, &Controller::apply);
        apply();
    }

protected:
    bool eventFilter(QObject *o, QEvent *e) override {
        const QEvent::Type t = e->type();
        if (o == m_window) {
            if (t == QEvent::Resize || t == QEvent::LayoutRequest || t == QEvent::Show)
                placeSoon();
            return false;
        }
        if (o == m_room) {
            if (t == QEvent::Move || t == QEvent::Resize || t == QEvent::Show)
                placeSoon();
            return false;
        }
        if (t == QEvent::Paint) {
            auto *w = qobject_cast<QWidget *>(o);
            if (!w || !w->isVisible())
                return false;
            if (bars().contains(w)) {
                QPainter p(w);
                paintBar(p, w->rect());
                return false;
            }
            // Tab strips on the marble.
            if (!m_window->isAncestorOf(w))
                return false;
            if (qobject_cast<QTabBar *>(w) || w->inherits("Chrome::DockTitle")) {
                QPainter p(w);
                paintBar(p, w->rect());
            } else if (auto *tabs = qobject_cast<QTabWidget *>(w); tabs && tabs->objectName() == "CenterTabs") {
                QPainter p(w);
                paintBar(p, QRectF(0, 0, w->width(), tabs->tabBar()->height()));
            }
        } else if (t == QEvent::Move || t == QEvent::Resize || t == QEvent::Show || t == QEvent::Hide) {
            if (bars().contains(qobject_cast<QWidget *>(o)))
                placeSoon();
        }
        return false;
    }

private:
    // The bars on marble (kept from the start: asking the window for them
    // while it is being taken down would make new ones).
    QList<QWidget *> bars() const {
        QList<QWidget *> out;
        for (const QPointer<QWidget> &w : m_bars)
            if (w)
                out << w.data();
        return out;
    }

    void apply() {
        g_look = readLook();
        const Look &L = look();
        const bool columns = L.on && !L.columns.isEmpty();
        const bool checker = L.on && L.hasChecker();
        const int cw = columns ? int(std::lround(L.columnWidth)) : 0;
        const int ch = checker ? int(std::lround(L.checkerHeight())) : 0;
        // The drawn title bar's strip (src/chrome/TitleBar) sits over it all.
        const int strip = m_window->property("af2TitleStrip").toInt();
        m_window->setContentsMargins(cw, ch + strip, cw, 0);
        m_left->setVisible(columns);
        m_right->setVisible(columns);
        m_checker->setVisible(checker);
        m_band->setFixedHeight(int(std::lround(L.bandHeight)));
        m_bandBar->setVisible(columns);
        m_room->setRoom(m_sign->prepare());
        // The menu bar lays its items out again round the title's room.
        m_window->menuBar()->setCornerWidget(m_room, Qt::TopLeftCorner);
        m_room->setVisible(m_room->sizeHint().width() > 0);
        m_status->setVisible(L.on && !L.statusText.isEmpty());
        m_status->updateGeometry();
        // Tab strips (the panels' tab bars come and go) on the marble.
        const bool strips = L.on && !L.barPicture.isEmpty();
        if (strips != m_strips) {
            m_strips = strips;
            if (strips)
                qApp->installEventFilter(this);
            else
                qApp->removeEventFilter(this);
        }
        for (QWidget *w : {static_cast<QWidget *>(m_left), static_cast<QWidget *>(m_right),
                           static_cast<QWidget *>(m_checker), static_cast<QWidget *>(m_band),
                           static_cast<QWidget *>(m_status)})
            w->update();
        place();
    }

    void placeSoon() {
        if (m_placing)
            return;
        m_placing = true;
        QMetaObject::invokeMethod(
            this,
            [this] {
                m_placing = false;
                place();
            },
            Qt::QueuedConnection);
    }

    void place() {
        const Look &L = look();
        const int W = m_window->width(), H = m_window->height();
        const QMargins m = m_window->contentsMargins();
        const int cw = m.left();
        // Under the drawn title bar's strip, when there is one.
        const int strip = std::clamp(m_window->property("af2TitleStrip").toInt(), 0, m.top());
        m_left->setGeometry(0, strip, cw, H - strip);
        m_right->setGeometry(W - cw, strip, cw, H - strip);
        if (L.barsFull) {
            // The columns between the bars.
            int top = strip;
            QList<QWidget *> tops = bars();
            tops << m_bandBar;
            int bottom = H;
            for (QWidget *bar : tops) {
                if (!bar->isVisible() || bar->parentWidget() != m_window)
                    continue;
                if (qobject_cast<QStatusBar *>(bar))
                    bottom = bar->geometry().top();
                else
                    top = std::max(top, bar->geometry().bottom() + 1);
            }
            m_left->setSpan(top - strip, bottom - strip);
            m_right->setSpan(top - strip, bottom - strip);
            m_checker->setGeometry(0, strip, W, m.top() - strip);
        } else {
            m_checker->setGeometry(cw, strip, W - 2 * cw, m.top() - strip);
        }
        m_left->raise();
        m_right->raise();
        m_checker->raise();
        if (m_room->isVisible() && m_sign->isVisible())
            m_sign->place(QRect(m_room->mapTo(m_window, QPoint(0, 0)), m_room->size()));
    }

    QMainWindow *m_window;
    Column *m_left, *m_right;
    Checker *m_checker;
    QToolBar *m_bandBar;
    Meander *m_band;
    TitleRoom *m_room;
    TitleSign *m_sign;
    StatusLine *m_status;
    QList<QPointer<QWidget>> m_bars;
    bool m_strips = false, m_placing = false;
};

QString css(const QColor &c) { return c.name(); }

} // namespace

namespace Skin {

QString styleSheet() {
    g_look = readLook();
    const Look &L = look();
    if (!L.on)
        return {};
    QString s;
    if (!L.barPicture.isEmpty()) {
        // The bars and tab strips show the marble painted under them.
        s += QStringLiteral(R"(
QMenuBar, QMenuBar::item, QToolBar#ToolsToolBar, QStatusBar, QTabWidget#CenterTabs > QTabBar,
Chrome--DockTitle { background: transparent; }
QMenuBar::item { padding: 2px 7px; }
QMenuBar::item:selected { background: %1; color: %2; }
)")
                 .arg(css(mix(L.panelRaised, L.accent, 0.22)), css(L.text));
    }
    if (L.hasBevel()) {
        const QString hi = css(L.bevelHi), lo = css(L.bevelLo), raised = css(L.panelRaised);
        const QString up = QStringLiteral("border-style: solid; border-width: 2px; border-radius: 0px; "
                                          "border-color: %1 %2 %2 %1;")
                               .arg(hi, lo);
        const QString down = QStringLiteral("border-color: %2 %1 %1 %2;").arg(hi, lo);
        // Raised bevelled keys that sink when pressed or on; the panels
        // raised in a bevel.
        s += QStringLiteral(R"(
QPushButton, QToolButton#Flat, QToolButton#HeadKey, QToolButton#RackPower,
QFrame#TransportBar QToolButton, QToolBar#ToolsToolBar QToolButton:!checked:hover {
    %1 background: %3;
}
QToolBar#ToolsToolBar QToolButton { %1 background: %3; }
QPushButton:pressed, QPushButton:checked, QToolButton#Flat:pressed, QToolButton#HeadKey:checked,
QToolButton#RackPower:checked, QFrame#TransportBar QToolButton:pressed, QFrame#TransportBar QToolButton:checked,
QToolBar#ToolsToolBar QToolButton:pressed { %2 }
QToolBar#ToolsToolBar QToolButton:checked { %2 background: %4; }
QToolButton#ModeButton { border-width: 1px; }
QDockWidget > QWidget, QTabWidget#CenterTabs::pane {
    border-style: solid; border-width: 0px 2px 2px 2px; border-color: %5 %6 %6 %5;
}
Chrome--DockTitle { border-style: solid; border-width: 2px 2px 0px 2px; border-color: %5 %6 %6 %5; }
)")
                 .arg(up, down, raised, css(mix(L.panelRaised, L.accent, 0.25)), hi, lo);
    }
    if (L.buttonOn.isValid()) {
        s += QStringLiteral("QFrame#TransportBar QToolButton:checked { background: %1; }\n").arg(css(L.buttonOn));
    } else if (L.hasBevel()) {
        s += QStringLiteral("QFrame#TransportBar QToolButton:checked { background: %1; }\n")
                 .arg(css(mix(L.panelRaised, L.accent, 0.28)));
    }
    if (L.clockFace.isValid()) {
        // A plain sunken clock: dark glass, bright digits.
        s += QStringLiteral("QFrame#TransportBar QLabel#Clock { background: %1; color: %2; border-radius: 0px; %3 }\n")
                 .arg(css(L.clockFace), css(L.clockDigits),
                      L.hasBevel() ? QStringLiteral("border-style: solid; border-width: 2px; border-color: %1 %2 %2 %1;")
                                         .arg(css(L.bevelLo), css(L.bevelHi))
                                   : QString());
    }
    if (L.tabActive.isValid()) {
        s += QStringLiteral("QTabBar::tab:selected { color: %1; }\nChrome--DockTitle QLabel { color: %1; }\n")
                 .arg(css(L.tabActive));
    }
    return s;
}

void install(QMainWindow *window) { new Controller(window); }

QList<QPair<QString, double>> layers(const QString &name, bool opaque) {
    const Look &L = look();
    const double m = L.liveMix;
    if (L.live.isEmpty() || name.isEmpty())
        return {{name, 1.0}};
    QString day = name, night = name;
    day.replace("night", "day").replace("moon", "sun");
    night.replace("day", "night").replace("sun", "moon");
    if (m <= 0.002)
        return {{day, 1.0}};
    if (m >= 0.998)
        return {{night, 1.0}};
    return {{day, opaque ? 1.0 : 1.0 - m}, {night, m}};
}

void paintLaneArt(QPainter &p, QWidget *view, bool empty) {
    const Look &L = look();
    if (!L.on || L.laneArt.isEmpty())
        return;
    // A theme file's own art, or a marker theme's (bold drawings), shows
    // only while the editor is empty, never under a waveform or clips.
    if (!empty && (L.laneArt.contains('.') || MarkerChrome::on())) // --- p2-look: marker
        return;
    // The editor: the page of the editor stack this view is part of.
    QWidget *editor = view;
    while (editor && !(editor->parentWidget() && qobject_cast<QStackedWidget *>(editor->parentWidget()) &&
                       editor->parentWidget()->objectName() == QLatin1String("EditorStack")))
        editor = editor->parentWidget();
    if (!editor)
        editor = view;
    const QRect er(view->mapFrom(editor, QPoint(0, 0)), editor->size());
    if (er.width() < 420 || er.height() < 200)
        return;
    const QRectF r(er.right() + 1 - 40 - 320, er.top() + 16, 320, 220);
    p.save();
    p.setRenderHint(QPainter::SmoothPixmapTransform);
    // A live theme's day and night pictures cross-fade in the same place.
    for (const auto &[name, a] : layers(L.laneArt, false))
        picture(p, r, name, 110.0 / 255.0 * a);
    p.restore();
    // Pastel confetti drifting over it.
    MallLife::confetti(p, QRectF(er).adjusted(2, 2, -2, -2), Theme::instance()->colors().trackColors, L.dark,
                       ChromeFx::instance()->clock(), L.confetti);
}

bool invertSelection() { return look().on && look().invert; }

bool confettiOn() { return look().on && look().confetti > 0 && !look().laneArt.isEmpty(); }

bool bevel(QPainter &p, const QRectF &rect, bool sunken) {
    const Look &L = look();
    if (!L.on || !L.hasBevel())
        return false;
    const QColor tl = sunken ? L.bevelLo : L.bevelHi, br = sunken ? L.bevelHi : L.bevelLo;
    const QRectF r = rect.adjusted(1, 1, -1, -1);
    p.save();
    p.setRenderHint(QPainter::Antialiasing, false);
    p.setPen(QPen(tl, 2, Qt::SolidLine, Qt::FlatCap, Qt::MiterJoin));
    p.drawPolyline(QPolygonF({r.bottomLeft(), r.topLeft(), r.topRight()}));
    p.setPen(QPen(br, 2, Qt::SolidLine, Qt::FlatCap, Qt::MiterJoin));
    p.drawPolyline(QPolygonF({r.topRight(), r.bottomRight(), r.bottomLeft()}));
    p.restore();
    return true;
}

} // namespace Skin
