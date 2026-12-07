// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.
// Worded and laid out as AudiForm 2's app/src/spatialize_ui.rs (2.5.2,
// whose words are translated), © The Audiform2 contributors,
// GPL-3.0-or-later.
#include "dialogs/SpatializeDialog.h"

#include "Session.h"
#include "Theme.h"

#include <QButtonGroup>
#include <QCheckBox>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QDoubleSpinBox>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QMouseEvent>
#include <QPainter>
#include <QPushButton>
#include <QSignalBlocker>
#include <QTimer>
#include <QToolButton>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>
#include <functional>

namespace {
QString qs(const rust::String &s) { return QString::fromUtf8(s.data(), static_cast<qsizetype>(s.size())); }
struct Utf8 {
    QByteArray b;
    explicit Utf8(const QString &s) : b(s.toUtf8()) {}
    operator rust::Str() const { return rust::Str(b.constData(), static_cast<size_t>(b.size())); }
};

// A labelled row: the control, then its name (as upstream's sliders).
QWidget *row(QWidget *parent, QVBoxLayout *box, const QString &name, QWidget *w, const QString &tip = {}) {
    auto *r = new QWidget(parent);
    auto *h = new QHBoxLayout(r);
    h->setContentsMargins(0, 0, 0, 0);
    w->setParent(r);
    h->addWidget(w);
    h->addWidget(new QLabel(name, r), 1);
    if (!tip.isEmpty())
        r->setToolTip(tip);
    box->addWidget(r);
    return r;
}
} // namespace


// --- p2-spat: upstream's room view and meters (spatialize_ui.rs room,
// meters), drawn in the theme's colours.
namespace {
struct SpatColors {
    QColor accent, accentAlt, text, textDim, ground, background, high;
};
SpatColors spatColors(const QPalette &pal) {
    const Theme *t = Theme::instance();
    auto pick = [t](const char *key, const QColor &fallback) {
        const QColor c = t->lookColor(key);
        return c.isValid() ? c : fallback;
    };
    SpatColors c;
    c.accent = pick("accent", pal.color(QPalette::Highlight));
    c.accentAlt = pick("accent_alt", QColor::fromHsv((c.accent.hsvHue() + 150) % 360, 170, 230));
    c.text = pick("text", pal.color(QPalette::WindowText));
    c.textDim = pick("text_dim", pal.color(QPalette::PlaceholderText));
    c.ground = pick("wave_background", pal.color(QPalette::Base));
    c.background = pick("background", pal.color(QPalette::Window));
    c.high = t->colors().meterHigh.isValid() ? t->colors().meterHigh : QColor(230, 70, 60);
    return c;
}
QColor alpha(QColor c, int a) {
    c.setAlpha(std::clamp(a, 0, 255));
    return c;
}
} // namespace

// The room from above, front at the top: the layout's speakers (each
// glowing with how much it plays), and the file's spot (with its left and
// right sides) to drag.
class SpatRoomView : public QWidget {
public:
    explicit SpatRoomView(QWidget *parent) : QWidget(parent) {
        setObjectName("SpatializeRoom");
        setFixedSize(300, 234);
        setCursor(Qt::OpenHandCursor);
    }
    QString layout;
    af2::SpotInfo spot{};
    bool stereo = true;
    af2::SpatReading reading;
    std::function<void(double, double)> moved;

protected:
    QRectF box() const { return QRectF(rect()).adjusted(18, 18, -18, -18); }
    QPointF to(double x, double y) const {
        const QRectF b = box();
        return {b.center().x() + x * b.width() / 2, b.center().y() - y * b.height() / 2};
    }
    void paintEvent(QPaintEvent *) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        const SpatColors th = spatColors(palette());
        p.setPen(Qt::NoPen);
        p.setBrush(th.ground);
        p.drawRoundedRect(QRectF(rect()), 4, 4);
        const rust::Vec<af2::SpeakerPos> sp = af2::space_speakers(Utf8(layout));
        // Where the sound lands: a glow per speaker, by its level.
        if (reading.ready && reading.db.size() == sp.size()) {
            float top = -90.0f;
            for (float db : reading.db)
                top = std::max(top, db);
            for (size_t i = 0; i < sp.size(); ++i) {
                if (!sp[i].placed)
                    continue;
                const double k = std::clamp((reading.db[i] - top + 30.0) / 30.0, 0.0, 1.0);
                if (k <= 0)
                    continue;
                const QPointF at = to(sp[i].x, sp[i].y);
                const QColor col = sp[i].z > 0.5f ? th.accentAlt : th.accent;
                const double reach = 10 + 34 * k;
                for (auto [r, a] : {std::pair{1.0, 18.0}, std::pair{0.66, 30.0}, std::pair{0.36, 46.0}}) {
                    p.setBrush(alpha(col, int(a * k)));
                    p.drawEllipse(at, reach * r, reach * r);
                }
            }
        }
        p.setBrush(Qt::NoBrush);
        p.setPen(QPen(alpha(th.textDim, 90), 1));
        p.drawRect(box());
        QFont f = font();
        f.setPixelSize(10);
        p.setFont(f);
        p.setPen(alpha(th.textDim, 160));
        p.drawText(QRectF(0, 3, width(), 12), Qt::AlignHCenter | Qt::AlignTop, QStringLiteral("Front"));
        // The listener.
        p.setPen(QPen(alpha(th.textDim, 140), 1));
        p.drawEllipse(box().center(), 6, 6);
        f.setPixelSize(9);
        p.setFont(f);
        for (const af2::SpeakerPos &s : sp) {
            if (!s.placed)
                continue;
            const QPointF at = to(s.x, s.y);
            const bool top = s.z > 0.5f;
            const QRectF r(at.x() - 4.5, at.y() - 4.5, 9, 9);
            if (top) {
                p.setPen(QPen(alpha(th.accentAlt, 200), 1.2));
                p.setBrush(Qt::NoBrush);
                p.drawRect(r.adjusted(1, 1, -1, -1));
            } else {
                p.setPen(Qt::NoPen);
                p.setBrush(alpha(th.text, 170));
                p.drawRect(r);
            }
            p.setPen(alpha(th.textDim, 200));
            const QPointF c = at + QPointF(0, top ? -11 : 11);
            p.drawText(QRectF(c.x() - 20, c.y() - 6, 40, 12), Qt::AlignCenter, qs(s.name));
        }
        const QPointF at = to(spot.x, spot.y);
        p.setPen(Qt::NoPen);
        if (spot.size > 0) {
            const double r = 6 + spot.size * box().width() * 0.45;
            p.setBrush(alpha(th.accent, 28));
            p.drawEllipse(at, r, r);
        }
        if (stereo) {
            const rust::Vec<float> lr = af2::spat_sides(spot);
            const QPointF l = to(lr[0], lr[1]), r = to(lr[2], lr[3]);
            p.setPen(QPen(alpha(th.accent, 140), 1));
            p.drawLine(l, r);
            f.setPixelSize(10);
            p.setFont(f);
            for (auto [c, name] : {std::pair{l, "L"}, std::pair{r, "R"}}) {
                p.setPen(Qt::NoPen);
                p.setBrush(th.accent);
                p.drawEllipse(c, 7, 7);
                p.setPen(th.background);
                p.drawText(QRectF(c.x() - 7, c.y() - 7, 14, 14), Qt::AlignCenter, QString::fromLatin1(name));
            }
        }
        const double d = 6;
        p.setPen(Qt::NoPen);
        p.setBrush(th.accent);
        p.drawPolygon(QPolygonF({at + QPointF(0, -d), at + QPointF(d, 0), at + QPointF(0, d), at + QPointF(-d, 0)}));
    }
    void drag(QPointF pp) {
        const QRectF b = box();
        const double x = std::clamp((pp.x() - b.center().x()) / (b.width() / 2), -1.0, 1.0);
        const double y = std::clamp((b.center().y() - pp.y()) / (b.height() / 2), -1.0, 1.0);
        if (moved)
            moved(x, y);
    }
    void mousePressEvent(QMouseEvent *e) override {
        if (e->button() == Qt::LeftButton) {
            setCursor(Qt::ClosedHandCursor);
            drag(e->position());
        }
    }
    void mouseMoveEvent(QMouseEvent *e) override {
        if (e->buttons() & Qt::LeftButton)
            drag(e->position());
    }
    void mouseReleaseEvent(QMouseEvent *) override { setCursor(Qt::OpenHandCursor); }
};

// A meter per speaker (its level over a few seconds from the playhead).
class SpatMetersView : public QWidget {
public:
    explicit SpatMetersView(QWidget *parent) : QWidget(parent) {
        setObjectName("SpatializeMeters");
        setFixedSize(300, 44);
        setToolTip(SpatializeDialog::tr("Measured over a few seconds from the selection or the playhead"));
    }
    QString layout;
    af2::SpatReading reading;

protected:
    void paintEvent(QPaintEvent *) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        const SpatColors th = spatColors(palette());
        const rust::Vec<af2::SpeakerPos> sp = af2::space_speakers(Utf8(layout));
        const double slot = width() / double(std::max<size_t>(sp.size(), 1));
        QFont f = font();
        f.setPixelSize(9);
        p.setFont(f);
        for (size_t i = 0; i < sp.size(); ++i) {
            const double x0 = i * slot;
            const QRectF bar(QPointF(x0 + slot * 0.2, 0), QPointF(x0 + slot * 0.8, height() - 12));
            p.setPen(Qt::NoPen);
            p.setBrush(alpha(th.textDim, 40));
            p.drawRoundedRect(bar, 1, 1);
            if (reading.ready && i < reading.db.size()) {
                const float db = reading.db[i];
                const double k = std::clamp((db + 60.0) / 60.0, 0.0, 1.0);
                QRectF lit = bar;
                lit.setTop(bar.bottom() - bar.height() * k);
                p.setBrush(db > -1.0f ? th.high : th.accent);
                p.drawRoundedRect(lit, 1, 1);
            }
            p.setPen(alpha(th.textDim, 200));
            p.drawText(QRectF(x0, height() - 12, slot, 12), Qt::AlignHCenter | Qt::AlignBottom, qs(sp[i].name));
        }
    }
};
// --- end p2-spat

SpatializeDialog::SpatializeDialog(Session *session, QWidget *parent)
    : QDialog(parent), m_session(session), m_meters(af2::spat_meters_new()) {
    setWindowTitle(tr("Spatialize to Surround"));
    auto spin = [this](double lo, double hi, double step, int dec, const QString &suffix = {}) {
        auto *s = new QDoubleSpinBox(this);
        s->setRange(lo, hi);
        s->setSingleStep(step);
        s->setDecimals(dec);
        s->setSuffix(suffix);
        s->setMinimumWidth(80);
        return s;
    };
    auto *v = new QVBoxLayout(this);

    // The layout and Exact.
    auto *top = new QHBoxLayout;
    m_layout = new QComboBox(this);
    m_layout->setObjectName("SpatializeLayout");
    for (const rust::String &l : af2::space_layouts()) {
        const QString label = qs(l);
        if (label == QLatin1String("2.0"))
            continue;
        const rust::Vec<uint32_t> parts = af2::space_layout_parts(Utf8(label));
        m_layout->addItem(QStringLiteral("%1  (%2 channels)").arg(label).arg(parts.empty() ? 0 : parts[0]), label);
    }
    m_layout->setToolTip(tr("The speakers the file is written for: it gets one channel for each"));
    m_exact = new QCheckBox(tr("Exact"), this);
    m_exact->setToolTip(tr("Folding the result back to stereo gives the original exactly: whatever the upmix "
                           "changes in the fold is made up in the front pair"));
    top->addWidget(new QLabel(tr("Layout"), this));
    top->addWidget(m_layout);
    top->addWidget(m_exact);
    top->addStretch(1);
    v->addLayout(top);

    // Spot (upstream's spot_controls).
    m_x = spin(-1, 1, 0.05, 2);
    m_y = spin(-1, 1, 0.05, 2);
    m_x->setObjectName("SpatializeX"); // --- p2-spat
    m_y->setObjectName("SpatializeY"); // --- p2-spat
    m_z = spin(-100, 100, 5, 0, QStringLiteral("%"));
    m_width = spin(0, 1, 0.05, 2);
    m_rotation = spin(-180, 180, 5, 0, QStringLiteral("°"));
    m_spatialize = spin(0, 1, 0.05, 2);
    m_size = spin(0, 1, 0.05, 2);
    m_spread = spin(0, 1, 0.05, 2);
    m_lfe = spin(-60, 0, 1, 1, QStringLiteral(" dB"));
    m_mode = new QComboBox(this);
    for (const rust::String &m : af2::spatialize_modes())
        m_mode->addItem(qs(m));
    auto *spotBox = new QGroupBox(tr("Spot"), this);
    auto *sv = new QVBoxLayout(spotBox);
    row(spotBox, sv, tr("Left / right"), m_x);
    row(spotBox, sv, tr("Back / front"), m_y);
    m_heightRow = row(spotBox, sv, tr("Height"), m_z, tr("Ear level 0, ceiling 100%, below ear level down to -100%"));
    row(spotBox, sv, tr("Width"), m_width, tr("How far each side sits from the spot"));
    row(spotBox, sv, tr("Rotation"), m_rotation,
        tr("Turns the pair, clockwise seen from above (90 puts the left side in front)"));
    row(spotBox, sv, tr("Spatialize"), m_spatialize, tr("How much of the pair opens out into the room"));
    row(spotBox, sv, tr("Method"), m_mode);
    row(spotBox, sv, tr("Size"), m_size, tr("0 is a point; 1 fills the room"));
    row(spotBox, sv, tr("Spread"), m_spread, tr("How much is spread through the room as a diffuse field"));
    m_link = new QCheckBox(tr("Link"), spotBox);
    m_link->setToolTip(tr("Width, Spread, Spatialize and Ambient height move together, each from where it is"));
    sv->addWidget(m_link);
    m_diffusion = spin(0, 1, 0.05, 2);
    m_diffusionRow = row(spotBox, sv, tr("Diffusion"), m_diffusion,
                         tr("Place Elements: 0 places each part of the sound precisely; higher is smoother and "
                            "softer-edged"));

    // Centre.
    m_centre = new QGroupBox(tr("Centre"), this);
    auto *cv = new QVBoxLayout(m_centre);
    m_dialogue = spin(0, 1, 0.05, 2);
    m_divergence = spin(0, 1, 0.05, 2);
    row(m_centre, cv, tr("Dialogue focus"), m_dialogue,
        tr("What the recording has dead centre (a voice, most often) goes to the centre speaker on its own"));
    row(m_centre, cv, tr("Divergence"), m_divergence,
        tr("0 keeps the centre speaker's sound in it; 1 moves it to the front pair as a phantom centre"));
    m_centerLows = new QCheckBox(tr("Centre lows to L and R"), m_centre);
    m_centerLows->setToolTip(tr("The centre speaker's lows, below the crossover, play from the front pair"));
    cv->addWidget(m_centerLows);

    // Low frequencies.
    auto *lowBox = new QGroupBox(tr("Low frequencies"), this);
    auto *lv = new QVBoxLayout(lowBox);
    m_lfeHz = spin(40, 200, 5, 0, QStringLiteral(" Hz"));
    row(lowBox, lv, tr("Crossover"), m_lfeHz, tr("The LFE's low pass, the Split point and the centre lows' split"));
    m_lfeRow = new QWidget(lowBox);
    auto *lr = new QVBoxLayout(m_lfeRow);
    lr->setContentsMargins(0, 0, 0, 0);
    m_split = new QCheckBox(tr("Split"), m_lfeRow);
    m_split->setToolTip(tr("Every speaker's lows below the crossover move into the LFE") + QStringLiteral("\n") +
                        tr("The LFE send copies the lows into the LFE; the speakers keep theirs"));
    auto *lfeMode = new QHBoxLayout;
    lfeMode->addWidget(new QLabel(QStringLiteral("LFE"), m_lfeRow));
    lfeMode->addWidget(m_split);
    lfeMode->addStretch(1);
    lr->addLayout(lfeMode);
    row(m_lfeRow, lr, tr("LFE send"), m_lfe, tr("Also feeds the low-frequency channel (low-passed at 120 Hz). Far left is off"));
    lv->addWidget(m_lfeRow);

    // Height.
    m_heightBox = new QGroupBox(tr("Height"), this);
    auto *hv = new QVBoxLayout(m_heightBox);
    auto *direct = spin(-100, 100, 5, 0, QStringLiteral("%"));
    row(m_heightBox, hv, tr("Direct height"), direct, tr("Raises the placed sound: ear level 0, ceiling 100%"));
    connect(direct, &QDoubleSpinBox::valueChanged, m_z, &QDoubleSpinBox::setValue);
    connect(m_z, &QDoubleSpinBox::valueChanged, direct, [direct](double x) {
        const QSignalBlocker b(direct);
        direct->setValue(x);
    });
    m_heights = spin(0, 1, 0.05, 2);
    row(m_heightBox, hv, tr("Ambient height"), m_heights,
        tr("How much of the room sound (Spread, Spatialize, Place Elements' ambience) goes up to the height speakers"));
    m_keepCenter = new QCheckBox(tr("Keep the centre out of the heights"), m_heightBox);
    m_keepCenter->setToolTip(tr("The centre speaker's room sound stays at ear level (the LFE never goes up)"));
    hv->addWidget(m_keepCenter);

    // Tone.
    auto *toneBox = new QGroupBox(tr("Tone"), this);
    auto *tv = new QVBoxLayout(toneBox);
    m_rearHf = spin(-12, 0, 0.5, 1, QStringLiteral(" dB"));
    row(toneBox, tv, tr("Rear highs"), m_rearHf,
        tr("A high shelf (above about 4 kHz) on the speakers behind: softer rears draw less attention"));
    m_topHf = spin(-12, 0, 0.5, 1, QStringLiteral(" dB"));
    m_topRow = row(toneBox, tv, tr("Height highs"), m_topHf, tr("A high shelf (above about 4 kHz) on the height speakers"));

    auto *cols = new QHBoxLayout;
    auto *left = new QVBoxLayout;
    // --- p2-spat: the room and the meters, above the spot's settings
    m_room = new SpatRoomView(this);
    m_room->moved = [this](double x, double y) {
        m_x->setValue(x);
        m_y->setValue(y);
    };
    m_meterBars = new SpatMetersView(this);
    m_fold = new QLabel(this);
    m_fold->setObjectName("SpatializeFold");
    m_fold->setWordWrap(true);
    m_fold->setMaximumWidth(300);
    m_fold->setToolTip(m_meterBars->toolTip());
    QFont small = m_fold->font();
    small.setPointSizeF(small.pointSizeF() * 0.9);
    m_fold->setFont(small);
    left->addWidget(m_room, 0, Qt::AlignHCenter);
    left->addWidget(m_meterBars, 0, Qt::AlignHCenter);
    left->addWidget(m_fold);
    left->addSpacing(4);
    // --- end p2-spat
    left->addWidget(spotBox);
    left->addStretch(1);
    auto *right = new QVBoxLayout;
    right->addWidget(m_centre);
    right->addWidget(lowBox);
    right->addWidget(m_heightBox);
    right->addWidget(toneBox);
    right->addStretch(1);
    cols->addLayout(left);
    cols->addLayout(right);
    v->addLayout(cols);
    m_note = new QLabel(this);
    m_note->setForegroundRole(QPalette::PlaceholderText);
    v->addWidget(m_note);

    // --- p2-spat: Preview, what it plays (upstream's Source / Upmix / Fold),
    // Reset; then Apply.
    auto *listen = new QHBoxLayout;
    m_preview = new QPushButton(tr("Preview"), this);
    m_preview->setObjectName("SpatializePreview");
    m_preview->setToolTip(tr("Plays up to 12 seconds from the selection or the playhead"));
    listen->addWidget(m_preview);
    m_hear = new QButtonGroup(this);
    const QString hearNames[] = {tr("Source"), tr("Upmix"), tr("Fold")};
    const QString hearTips[] = {tr("The file as it is now"),
                                tr("The result, each speaker heard around your head (headphones)"),
                                tr("The result folded back to stereo, as a stereo player would play it")};
    for (int i = 0; i < 3; ++i) {
        auto *b = new QToolButton(this);
        b->setText(hearNames[i]);
        b->setToolTip(hearTips[i]);
        b->setCheckable(true);
        b->setAutoRaise(true);
        b->setObjectName(QStringLiteral("SpatializeHear%1").arg(i));
        m_hear->addButton(b, i);
        listen->addWidget(b);
    }
    m_hear->button(1)->setChecked(true); // upstream starts on Upmix
    QPushButton *resetButton = new QPushButton(tr("Reset"), this);
    resetButton->setToolTip(tr("Front centre, Place Elements at 75%, every upmix choice off"));
    listen->addWidget(resetButton);
    listen->addStretch(1);
    v->addLayout(listen);
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Cancel, this);
    m_apply = buttons->addButton(tr("Apply"), QDialogButtonBox::AcceptRole);
    m_apply->setObjectName("SpatializeApply");
    m_apply->setDefault(true);
    connect(m_preview, &QPushButton::clicked, this, [this] {
        // A second press stops the preview playing.
        if (m_previewing && m_session->isPlaying()) {
            m_session->stop();
            m_previewing = false;
            return;
        }
        if (m_session->isPlaying())
            m_session->stop();
        preview(0.0);
    });
    // Switching what is heard during a preview carries on from the same
    // place.
    connect(m_hear, &QButtonGroup::idClicked, this, [this](int) {
        if (m_previewing && m_session->isPlaying())
            preview(m_session->position());
    });
    connect(resetButton, &QPushButton::clicked, this, &SpatializeDialog::reset);
    connect(m_apply, &QPushButton::clicked, this, [this] {
        if (this->apply())
            accept();
    });
    m_timer = new QTimer(this);
    m_timer->setInterval(100);
    connect(m_timer, &QTimer::timeout, this, &SpatializeDialog::tick);
    // --- end p2-spat
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    v->addWidget(buttons);

    // Link: Width, Spread, Spatialize and Ambient height together.
    for (QDoubleSpinBox *s : {m_width, m_spread, m_spatialize, m_heights}) {
        s->setProperty("was", s->value());
        connect(s, &QDoubleSpinBox::valueChanged, this, [this, s](double) {
            const double before = s->property("was").toDouble();
            s->setProperty("was", s->value());
            linked(s, before);
        });
    }
    connect(m_mode, &QComboBox::currentIndexChanged, this, &SpatializeDialog::layoutChanged);
    connect(m_layout, &QComboBox::currentIndexChanged, this, &SpatializeDialog::layoutChanged);
    reset();
    setLayout(QStringLiteral("5.1"));
}

void SpatializeDialog::reset() {
    const af2::SpotInfo s = af2::spatialize_start();
    const af2::UpmixParams u = af2::spatialize_upmix_start();
    m_linking = true;
    m_x->setValue(s.x);
    m_y->setValue(s.y);
    m_z->setValue(s.z * 100);
    m_width->setValue(s.width);
    m_rotation->setValue(s.rotation);
    m_size->setValue(s.size);
    m_spread->setValue(s.spread);
    m_spatialize->setValue(s.spatialize);
    m_lfe->setValue(s.lfe > 0 ? std::max(-60.0, 20 * std::log10(s.lfe)) : -60.0);
    m_mode->setCurrentIndex(s.mode);
    m_exact->setChecked(u.exact);
    m_divergence->setValue(u.divergence);
    m_dialogue->setValue(u.dialogue);
    m_split->setChecked(u.lfe_split);
    m_lfeHz->setValue(u.lfe_hz);
    m_heights->setValue(u.ambient_height);
    m_diffusion->setValue(u.diffusion);
    m_centerLows->setChecked(u.center_lows);
    m_keepCenter->setChecked(u.keep_center_low);
    m_rearHf->setValue(u.rear_hf_db);
    m_topHf->setValue(u.top_hf_db);
    for (QDoubleSpinBox *w : {m_width, m_spread, m_spatialize, m_heights})
        w->setProperty("was", w->value());
    m_linking = false;
    layoutChanged();
}

void SpatializeDialog::linked(QDoubleSpinBox *moved, double before) {
    // Upstream: the others move by as much, each from where it is.
    if (m_linking || !m_link->isChecked())
        return;
    const double d = moved->value() - before;
    if (std::abs(d) < 1e-9)
        return;
    m_linking = true;
    for (QDoubleSpinBox *w : {m_width, m_spread, m_spatialize, m_heights})
        if (w != moved) {
            w->setValue(std::clamp(w->value() + d, 0.0, 1.0));
            w->setProperty("was", w->value());
        }
    m_linking = false;
}

void SpatializeDialog::layoutChanged() {
    const QString label = m_layout->currentData().toString();
    const rust::Vec<uint32_t> parts = af2::space_layout_parts(Utf8(label));
    const bool heights = parts.size() > 1 && parts[1];
    m_heightRow->setVisible(!heights);
    m_heightBox->setVisible(heights);
    m_topRow->setVisible(heights);
    m_centre->setVisible(parts.size() > 2 && parts[2]);
    m_lfeRow->setVisible(parts.size() > 3 && parts[3]);
    // Place Elements' diffusion.
    const QString steer = qs(af2::spatialize_modes()[std::min<size_t>(af2::spatialize_start().mode, af2::spatialize_modes().size() - 1)]);
    m_diffusionRow->setVisible(m_mode->currentText() == steer);
    m_note->setText(QStringLiteral("The whole file becomes %1 channels (%2). Undo puts it back.")
                        .arg(parts.empty() ? 0 : parts[0])
                        .arg(label));
    tick(); // --- p2-spat: the room and meters follow
}

void SpatializeDialog::setLayout(const QString &label) {
    m_layout->setCurrentIndex(std::max(0, m_layout->findData(label)));
}

af2::SpotInfo SpatializeDialog::spot() const {
    af2::SpotInfo s{};
    s.placed = true;
    s.x = m_x->value();
    s.y = m_y->value();
    s.z = m_z->value() / 100;
    s.width = m_width->value();
    s.rotation = m_rotation->value();
    s.size = m_size->value();
    s.spread = m_spread->value();
    s.spatialize = m_spatialize->value();
    s.lfe = m_lfe->value() <= -59.95 ? 0.0 : std::pow(10.0, m_lfe->value() / 20);
    s.mode = static_cast<uint8_t>(m_mode->currentIndex());
    return s;
}

af2::UpmixParams SpatializeDialog::upmix() const {
    af2::UpmixParams u{};
    u.exact = m_exact->isChecked();
    u.divergence = static_cast<float>(m_divergence->value());
    u.dialogue = static_cast<float>(m_dialogue->value());
    u.lfe_split = m_split->isChecked();
    u.lfe_hz = static_cast<float>(m_lfeHz->value());
    u.ambient_height = static_cast<float>(m_heights->value());
    u.diffusion = static_cast<float>(m_diffusion->value());
    u.center_lows = m_centerLows->isChecked();
    u.keep_center_low = m_keepCenter->isChecked();
    u.rear_hf_db = static_cast<float>(m_rearHf->value());
    u.top_hf_db = static_cast<float>(m_topHf->value());
    return u;
}

bool SpatializeDialog::apply() {
    if (m_session->isPlaying())
        m_session->stop();
    if (!m_session->editor().spatialize_file(Utf8(m_layout->currentData().toString()), spot(), upmix())) {
        Q_EMIT m_session->message(tr("Spatialize works on a file of one or two channels."));
        return false;
    }
    m_session->refreshAll();
    return true;
}

// --- p2-spat: Preview's listening and the meters
SpatializeDialog::~SpatializeDialog() { af2::spatialize_preview_clear(); }

int SpatializeDialog::hear() const { return std::max(0, m_hear->checkedId()); }

void SpatializeDialog::setHear(int h) {
    if (QAbstractButton *b = m_hear->button(std::clamp(h, 0, 2))) {
        b->setChecked(true);
        Q_EMIT m_hear->idClicked(m_hear->id(b));
    }
}

void SpatializeDialog::showEvent(QShowEvent *e) {
    QDialog::showEvent(e);
    m_timer->start();
    tick();
}

void SpatializeDialog::hideEvent(QHideEvent *e) {
    QDialog::hideEvent(e);
    // Only measured while the window is open; the preview's audio let go.
    m_timer->stop();
    af2::spatialize_preview_clear();
    m_previewing = false;
}

void SpatializeDialog::preview(double at) {
    const QString why = qs(m_session->editor().spatialize_refusal());
    if (!why.isEmpty()) {
        Q_EMIT m_session->message(why);
        return;
    }
    m_previewing = m_session->editor().spatialize_hear(Utf8(m_layout->currentData().toString()), spot(), upmix(),
                                                       static_cast<uint8_t>(hear()), at);
    if (!m_previewing)
        Q_EMIT m_session->message(tr("Nothing to preview (a file of up to two channels, and an audio device)."));
}

void SpatializeDialog::tick() {
    if (!m_room)
        return; // still being built
    if (m_previewing && !m_session->isPlaying())
        m_previewing = false;
    const QString layout = m_layout->currentData().toString();
    const af2::SpotInfo s = spot();
    if (isVisible()) // measured only while the window is open
        m_meters->keep(m_session->editor(), Utf8(layout), s, upmix());
    // Why the file cannot be spatialized, in the note's place.
    const QString why = qs(m_session->editor().spatialize_refusal());
    m_preview->setEnabled(why.isEmpty());
    m_apply->setEnabled(why.isEmpty());
    if (!why.isEmpty()) {
        m_note->setText(why);
        m_note->setStyleSheet(QStringLiteral("color: %1").arg(spatColors(palette()).high.name()));
    } else if (!m_note->styleSheet().isEmpty()) {
        m_note->setStyleSheet({});
        const rust::Vec<uint32_t> parts = af2::space_layout_parts(Utf8(layout));
        m_note->setText(QStringLiteral("The whole file becomes %1 channels (%2). Undo puts it back.")
                            .arg(parts.empty() ? 0 : parts[0])
                            .arg(layout));
    }
    m_room->layout = layout;
    m_room->spot = s;
    m_room->stereo = m_session->isLoaded() ? m_session->channels() >= 2 : true;
    m_meterBars->layout = layout;
    showReading();
}

void SpatializeDialog::showReading() {
    const af2::SpatReading r = m_meters->reading();
    m_room->reading = r;
    m_meterBars->reading = r;
    const SpatColors th = spatColors(palette());
    QString text;
    QColor col = th.textDim;
    if (!r.ready)
        text = QStringLiteral("Working out the levels…");
    else if (m_exact->isChecked() || r.fold_db < -40)
        text = QStringLiteral("Folds back to the original stereo");
    else if (r.fold_db < -12)
        text = QStringLiteral("The stereo fold differs a little from the original (%1 dB)").arg(std::lround(r.fold_db));
    else {
        text = QStringLiteral("The stereo fold differs from the original (%1 dB): Exact keeps it").arg(std::lround(r.fold_db));
        col = th.high;
    }
    m_fold->setText(text);
    m_fold->setStyleSheet(QStringLiteral("color: %1").arg(col.name()));
    m_room->update();
    m_meterBars->update();
}
// --- end p2-spat
