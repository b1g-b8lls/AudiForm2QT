// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.
#include "multitrack/TrackHeaders.h"

#include "Prefs.h"
#include "Theme.h"
#include "dialogs/InstrumentDialog.h"
#include "dialogs/PluginControlsDialog.h" // --- p2-plug: native instruments' windows

#include <QActionGroup>
#include <QApplication> // --- hdr
#include <QKeyEvent>    // --- hdr
#include <QTimer>       // --- hdr
#include <QJsonArray>
#include <QPointer> // --- p2-plug
#include <QJsonObject>
#include <QColorDialog>
#include <QDateTime>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QMessageBox>
#include <QRegularExpression>
#include <QStandardPaths>
#include <QContextMenuEvent>
#include <QGridLayout>
#include <QGuiApplication>
#include <QLineEdit>
#include <QMenu>
#include <QMouseEvent>
#include <QPainter>
#include <QSignalBlocker>
#include <QAbstractItemView>
#include <QComboBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QSettings>
#include <QVBoxLayout>
#include "widgets/Chrome.h"
#include "widgets/Knob.h"
#include <QToolButton>
#include <algorithm>
#include <cmath>

namespace {
constexpr double kDefaultH = 84.0;
constexpr int kGrip = 4;   // bottom edge that resizes
constexpr int kRowH = 22;  // upstream's ROW_H
constexpr int kKey = 18;   // a header button's side

QString qstr(const rust::String &x) { return QString::fromUtf8(x.data(), static_cast<qsizetype>(x.size())); }

QString dbText(float db) { return db <= -90 ? QStringLiteral("-inf dB") : QStringLiteral("%1 dB").arg(db, 0, 'f', 1); }

// A combo box that lists its choices only when opened (devices and buses
// come and go; listing them on every change would cost).
class LazyCombo : public QComboBox {
public:
    explicit LazyCombo(QWidget *parent) : QComboBox(parent) {}
    std::function<void()> fill;
    void showPopup() override {
        if (fill)
            fill();
        QComboBox::showPopup();
    }
};

QToolButton *key(QWidget *parent, Chrome::Glyph g, const QString &tip, bool checkable = true) {
    auto *b = new QToolButton(parent);
    b->setObjectName("HeadKey");
    b->setIcon(Chrome::icon(g));
    b->setIconSize(QSize(13, 13));
    b->setFixedSize(kKey, kKey);
    b->setCheckable(checkable);
    b->setToolTip(tip);
    b->setFocusPolicy(Qt::NoFocus);
    return b;
}

// --- legible: a glyph drawn again in the theme's colours whenever they
// change (a pixmap made once keeps the theme it was made under, pale on
// a light theme after a dark one).
class GlyphLabel : public QLabel {
public:
    GlyphLabel(QWidget *parent, Chrome::Glyph g, int size) : QLabel(parent), m_glyph(g), m_size(size) { render(); }
    void setGlyph(Chrome::Glyph g, int size) {
        m_glyph = g;
        m_size = size;
        render();
    }

protected:
    void changeEvent(QEvent *e) override {
        QLabel::changeEvent(e);
        if (e->type() == QEvent::PaletteChange || e->type() == QEvent::StyleChange)
            render();
    }

private:
    void render() { setPixmap(Chrome::icon(m_glyph).pixmap(QSize(m_size, m_size), devicePixelRatioF())); }
    Chrome::Glyph m_glyph;
    int m_size;
};
// --- end legible

QLabel *glyphLabel(QWidget *parent, Chrome::Glyph g, const QString &tip = {}) {
    auto *l = new GlyphLabel(parent, g, 13); // --- legible
    l->setFixedWidth(16);
    l->setAlignment(Qt::AlignCenter);
    l->setToolTip(tip);
    return l;
}

QFont smallFont(const QFont &f) {
    QFont s = f;
    s.setPointSizeF(std::max(7.0, f.pointSizeF() * 0.82));
    return s;
}

// Monitor Input's and Pre-render's keys: the header key, styled as the
// rest, with their state painted over it as upstream's (monitor_key,
// prerender_key): Monitor lit in the meters' green when the input is
// heard, outlined in it while it waits for the arm; Pre-render's "R"
// grey while waiting, filling with amber as it renders, green once the
// render plays.
class LiveKey : public QToolButton {
public:
    enum Kind { Monitor, Prerender };
    LiveKey(Kind kind, QWidget *parent) : QToolButton(parent), m_kind(kind) {
        setObjectName("HeadKey");
        setFixedSize(kKey, kKey);
        setCheckable(true);
        setFocusPolicy(Qt::NoFocus);
        if (kind == Monitor) {
            setIcon(Chrome::icon(Chrome::Glyph::Monitor));
            setIconSize(QSize(13, 13));
        }
    }
    // Monitor: `on` and `armed`. Pre-render: `status` 0 off, 1 rendered,
    // 2 rendering (`progress` 0..1), 3 waiting, 4 failed.
    void setLive(bool on, bool armed, int status, float progress) {
        m_on = on;
        m_armed = armed;
        m_status = status;
        m_progress = progress;
        setChecked(m_kind == Monitor ? on && armed : status == 1);
        update();
    }
    // The modifiers of the click that just happened (or held now).
    Qt::KeyboardModifiers clickModifiers() const { return m_mods | QGuiApplication::keyboardModifiers(); }

protected:
    void mouseReleaseEvent(QMouseEvent *e) override {
        m_mods = e->modifiers();
        QToolButton::mouseReleaseEvent(e);
        m_mods = {};
    }
    void paintEvent(QPaintEvent *e) override {
        QToolButton::paintEvent(e);
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        const QRectF r = QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5);
        const QColor bg = palette().color(QPalette::Window);
        const QColor text = palette().color(QPalette::WindowText);
        const bool hot = underMouse();
        if (m_kind == Monitor) {
            const Theme::Colors &tc = Theme::instance()->colors();
            const QColor col = tc.meterLow.isValid() ? tc.meterLow : QColor(80, 200, 100);
            if (!m_on)
                return; // the plain key
            if (m_armed) {
                p.setPen(Qt::NoPen);
                p.setBrush(col);
                p.drawRoundedRect(r, 2, 2);
            } else {
                p.setPen(QPen(col, 1.5));
                p.setBrush(Qt::NoBrush);
                p.drawRoundedRect(r.adjusted(0.5, 0.5, -0.5, -0.5), 2, 2);
            }
            const qreal dpr = devicePixelRatioF();
            QPixmap pm = Chrome::icon(Chrome::Glyph::Monitor).pixmap(iconSize(), dpr);
            {
                QPainter t(&pm);
                t.setCompositionMode(QPainter::CompositionMode_SourceIn);
                t.fillRect(pm.rect(), m_armed ? bg : col);
            }
            const QSizeF sz = QSizeF(pm.size()) / pm.devicePixelRatio();
            p.drawPixmap(QPointF((width() - sz.width()) / 2, (height() - sz.height()) / 2), pm);
            return;
        }
        static const QColor ready(90, 210, 120), rendering(240, 175, 55), waiting(170, 170, 170);
        QColor ink = hot ? text : palette().color(QPalette::PlaceholderText);
        switch (m_status) {
        case 1:
            p.setPen(Qt::NoPen);
            p.setBrush(ready);
            p.drawRoundedRect(r, 2, 2);
            ink = bg;
            break;
        case 2: {
            QColor fill = rendering;
            fill.setAlpha(170);
            QRectF f = r;
            f.setWidth(r.width() * std::clamp(double(m_progress), 0.0, 1.0));
            p.setPen(Qt::NoPen);
            p.setBrush(fill);
            p.drawRoundedRect(f, 2, 2);
            p.setPen(rendering);
            p.setBrush(Qt::NoBrush);
            p.drawRoundedRect(r, 2, 2);
            ink = hot ? text : rendering;
            break;
        }
        case 3:
            p.setPen(waiting);
            p.setBrush(Qt::NoBrush);
            p.drawRoundedRect(r, 2, 2);
            ink = waiting;
            break;
        case 4: { // --- step2-jobs: the render failed (outlined in red)
            static const QColor failed(230, 80, 70);
            p.setPen(failed);
            p.setBrush(Qt::NoBrush);
            p.drawRoundedRect(r, 2, 2);
            ink = failed;
            break;
        }
        default:
            break;
        }
        QFont f = font();
        f.setPixelSize(10);
        f.setBold(true);
        p.setFont(f);
        p.setPen(ink);
        // "P" for pre-render ("R" is the record key on the top row).
        p.drawText(rect(), Qt::AlignCenter, QStringLiteral("P"));
    }

private:
    Kind m_kind;
    bool m_on = false, m_armed = false;
    int m_status = 0;
    float m_progress = -1;
    Qt::KeyboardModifiers m_mods;
};

// Mute, Solo and Record show their letters, M, S and R, as upstream 2.5
// does (track_views.rs key_letter), filled with their colour when on (the
// theme's track_keys, else its meters' middle, accent and second accent);
// a theme that asks for pictures (key_symbols) gets the struck-out
// speaker, headphones and dot.
class LetterKey : public QToolButton {
public:
    enum Which { Mute, Solo, Arm };
    LetterKey(Which w, Chrome::Glyph g, const QString &tip, QWidget *parent) : QToolButton(parent), m_which(w), m_glyph(g) {
        setObjectName("HeadKey");
        setFixedSize(kKey, kKey);
        setCheckable(true);
        setToolTip(tip);
        setFocusPolicy(Qt::NoFocus);
        setIconSize(QSize(13, 13));
        syncTheme();
        connect(Theme::instance(), &Theme::changed, this, [this] { syncTheme(); });
    }
    bool symbols() const { return m_symbols; }
    QString letter() const { return m_which == Mute ? QStringLiteral("M") : m_which == Solo ? QStringLiteral("S") : QStringLiteral("R"); }
    // upstream's Theme::mute_key / solo_key / arm_key.
    QColor keyColor() const {
        const Theme *th = Theme::instance();
        const QJsonArray keys = th->look().value(QLatin1String("track_keys")).toArray();
        if (keys.size() == 3) {
            const QJsonArray c = keys[m_which].toArray();
            if (c.size() >= 3)
                return QColor(c[0].toInt(), c[1].toInt(), c[2].toInt());
        }
        const QColor c = th->lookColor(m_which == Mute ? "meter_mid" : m_which == Solo ? "accent" : "accent_alt");
        if (c.isValid())
            return c;
        return m_which == Mute ? QColor(230, 180, 60) : m_which == Solo ? palette().color(QPalette::Highlight) : QColor(220, 70, 70);
    }

protected:
    void paintEvent(QPaintEvent *e) override {
        if (m_symbols) {
            QToolButton::paintEvent(e);
            return;
        }
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        const QRectF r = QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5);
        const QColor col = keyColor();
        QColor ink;
        if (isChecked()) {
            p.setPen(Qt::NoPen);
            p.setBrush(col);
            p.drawRoundedRect(r, 3, 3);
            // The theme's background where it reads on the key, else its text.
            const QColor bg = palette().color(QPalette::Window), fg = palette().color(QPalette::WindowText);
            auto lum = [](const QColor &c) { return 0.299 * c.redF() + 0.587 * c.greenF() + 0.114 * c.blueF(); };
            ink = std::abs(lum(bg) - lum(col)) >= std::abs(lum(fg) - lum(col)) ? bg : fg;
        } else {
            QColor edge = underMouse() ? col : palette().color(QPalette::Mid);
            p.setPen(QPen(edge, 1));
            p.setBrush(Qt::NoBrush);
            p.drawRoundedRect(r, 3, 3);
            ink = underMouse() ? palette().color(QPalette::WindowText) : palette().color(QPalette::PlaceholderText);
        }
        QFont f = font();
        f.setPixelSize(std::clamp(int(height() * 0.7), 9, 14));
        f.setBold(true);
        p.setFont(f);
        p.setPen(ink);
        p.drawText(rect().adjusted(0, 1, 0, 0), Qt::AlignCenter, letter());
    }

private:
    void syncTheme() {
        m_symbols = Theme::instance()->lookFlag("key_symbols");
        setIcon(m_symbols ? Chrome::icon(m_glyph) : QIcon());
        update();
    }
    Which m_which;
    Chrome::Glyph m_glyph;
    bool m_symbols = false;
};

// The Layers key at the right end of the volume and pan row, on an audio
// track whose clips overlap (or that is unfolded): three bars stepped
// like clips stacked on each other, lit while the track is unfolded
// (upstream's layers::header_key).
class LayersKey : public QToolButton {
public:
    explicit LayersKey(QWidget *parent) : QToolButton(parent) {
        setObjectName("LayersKey");
        setFixedSize(22, 17);
        setCheckable(true);
        setFocusPolicy(Qt::NoFocus);
    }

protected:
    void paintEvent(QPaintEvent *) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        const QRectF r = QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5);
        const QPalette &pal = palette();
        QColor accent = pal.color(QPalette::Highlight);
        QColor fill = isChecked() ? accent : underMouse() ? QColor(accent.red(), accent.green(), accent.blue(), 70)
                                                         : pal.color(QPalette::Button);
        p.setBrush(fill);
        QColor edge = pal.color(QPalette::Mid);
        edge.setAlpha(220);
        p.setPen(QPen(edge, 1));
        p.drawRoundedRect(r, 3, 3);
        const QColor ink = isChecked() ? pal.color(QPalette::HighlightedText) : pal.color(QPalette::ButtonText);
        p.setPen(Qt::NoPen);
        p.setBrush(ink);
        for (int k = 0; k < 3; ++k)
            p.drawRoundedRect(QRectF(r.left() + 4 + k * 3, r.top() + 3.5 + k * 3.6, r.width() - 14, 2.6), 1, 1);
    }
};

QWidget *row(QWidget *parent, QHBoxLayout **h) {
    auto *w = new QWidget(parent);
    w->setFixedHeight(kRowH);
    *h = new QHBoxLayout(w);
    (*h)->setContentsMargins(0, 0, 0, 0);
    (*h)->setSpacing(3);
    return w;
}
} // namespace

// --- One header ------------------------------------------------------------------------

TrackHeader::TrackHeader(Project *project, QWidget *parent) : QWidget(parent), m_project(project) {
    setAutoFillBackground(false);
    setMouseTracking(true);
    auto *v = new QVBoxLayout(this);
    v->setContentsMargins(10, 3, 6, kGrip + 1);
    v->setSpacing(2);
    const QFont small = smallFont(font());

    // The name and the keys, at every height.
    QHBoxLayout *h = nullptr;
    QWidget *top = row(this, &h);
    m_kindIcon = new GlyphLabel(top, Chrome::Glyph::Wave, 14); // --- legible
    m_kindIcon->setFixedWidth(16);
    m_name = new QLineEdit(top);
    m_name->setFrame(false);
    m_name->setReadOnly(true);
    m_name->setToolTip(tr("Double-click to rename"));
    m_name->setStyleSheet(QStringLiteral("QLineEdit { background: transparent; border: none; padding: 0; }"));
    m_name->installEventFilter(this);
    m_mute = new LetterKey(LetterKey::Mute, Chrome::Glyph::Speaker, tr("Mute"), top);
    m_solo = new LetterKey(LetterKey::Solo, Chrome::Glyph::Headphones, tr("Solo (Ctrl+click: this one only)"), top);
    m_arm = new LetterKey(LetterKey::Arm, Chrome::Glyph::Record,
                          tr("Arm for recording (Record then records onto every armed track)"), top);
    m_mono = key(top, Chrome::Glyph::Mono, tr("Mono: left and right folded to one centred signal"));
    h->addWidget(m_kindIcon);
    h->addWidget(m_name, 1);
    h->setSpacing(1);
    // A header one row high keeps its level and pan as two small dials
    // beside the letters (upstream 2.5's HeaderFit::mini_dials).
    m_miniPan = new Knob(top);
    m_miniPan->setRange(-100, 100);
    m_miniPan->setSingleStep(5);
    m_miniPan->setFixedSize(14, 14);
    m_miniVolume = new Knob(top);
    m_miniVolume->setRange(-600, 120);
    m_miniVolume->setSingleStep(10);
    m_miniVolume->setFixedSize(14, 14);
    h->addWidget(m_miniPan);
    h->addWidget(m_miniVolume);
    h->addSpacing(2);
    for (QToolButton *b : {m_mute, m_solo, m_arm, m_mono})
        h->addWidget(b);
    v->addWidget(top);

    // Mix: level and pan dials.
    m_mixRow = row(this, &h);
    m_volume = new Knob(m_mixRow);
    m_volume->setRange(-600, 120); // tenths of a dB, as upstream's dial
    m_volume->setSingleStep(10);
    m_volume->setDefaultValue(0);
    m_volumeText = new QLabel(m_mixRow);
    m_volumeText->setObjectName("Accent");
    m_volumeText->setFont(small);
    m_volumeText->setMinimumWidth(30);
    m_volume->setValueLabel(m_volumeText, [](int v) {
        return v <= -600 ? QStringLiteral("-inf") : QStringLiteral("%1%2").arg(v >= 0 ? "+" : "").arg(std::lround(v / 10.0));
    });
    m_volume->setToolTip(tr("Volume (dB). Double-click for 0 dB."));
    m_pan = new Knob(m_mixRow);
    m_pan->setRange(-100, 100);
    m_pan->setSingleStep(5);
    m_pan->setToolTip(tr("Pan. Double-click for centre."));
    m_panText = new QLabel(m_mixRow);
    m_panText->setObjectName("Accent");
    m_panText->setFont(small);
    m_pan->setValueLabel(m_panText, panText);
    // --- hdr: a click on a readout types a value
    for (QLabel *l : {m_volumeText, m_panText}) {
        l->installEventFilter(this);
        l->setCursor(Qt::IBeamCursor);
    }
    m_volumeText->setToolTip(tr("Volume (dB)") + QStringLiteral(". ") + tr("Click to type a value."));
    m_panText->setToolTip(tr("Pan") + QStringLiteral(". ") + tr("Click to type a value (L20, R50, C)."));
    // --- end hdr
    h->addWidget(glyphLabel(m_mixRow, Chrome::Glyph::Volume, tr("Volume")));
    h->addWidget(m_volume);
    h->addWidget(m_volumeText);
    h->addSpacing(6);
    h->addWidget(glyphLabel(m_mixRow, Chrome::Glyph::Pan, tr("Pan")));
    h->addWidget(m_pan);
    h->addWidget(m_panText);
    h->addStretch(1);
    m_layers = new LayersKey(m_mixRow);
    h->addWidget(m_layers);
    connect(m_layers, &QToolButton::clicked, this, [this] {
        m_project->toggleLayers(m_track.id);
    });
    v->addWidget(m_mixRow);

    // A MIDI track's instrument.
    m_instRow = row(this, &h);
    m_instrument = new QPushButton(m_instRow);
    m_instrument->setFont(small);
    m_instrument->setToolTip(tr("The instrument that plays its notes"));
    h->addWidget(glyphLabel(m_instRow, Chrome::Glyph::Midi));
    h->addWidget(m_instrument, 1);
    connect(m_instrument, &QPushButton::clicked, this, [this] {
        // --- mixwin: a plug-in instrument opens its own window (upstream
        // track_views.rs instrument_control)
        if (!m_project->session()->editor().mt_instrument_plugin(m_track.id).empty()) {
            TrackHeader::openInstrumentWindow(m_project, m_track.id, m_track.name);
            return;
        }
        // --- end mixwin
        InstrumentDialog dlg(m_project, m_track.id, this);
        dlg.exec();
    });
    v->addWidget(m_instRow);

    // Where it records from, and polarity.
    m_inRow = row(this, &h);
    auto *input = new LazyCombo(m_inRow);
    m_input = input;
    m_input->setFont(small);
    m_input->setToolTip(tr("Where it records from"));
    m_polarity = key(m_inRow, Chrome::Glyph::Polarity, tr("Invert polarity"));
    // Monitor Input beside the input it listens to, then Pre-render, then
    // polarity (upstream's order; a MIDI track has Pre-render alone).
    m_monitor = new LiveKey(LiveKey::Monitor, m_inRow);
    m_prerender = new LiveKey(LiveKey::Prerender, m_inRow);
    h->addWidget(glyphLabel(m_inRow, Chrome::Glyph::In, tr("Input")));
    h->addWidget(m_input, 1);
    h->addWidget(m_monitor);
    h->addWidget(m_prerender);
    h->addWidget(m_polarity);
    connect(m_monitor, &QToolButton::clicked, this, [this] {
        const Qt::KeyboardModifiers mods = static_cast<LiveKey *>(m_monitor)->clickModifiers();
        const bool all = (mods & Qt::ControlModifier) && (mods & Qt::ShiftModifier);
        const bool on = !m_monitorOn;
        if (m_project->session()->editor().mt_set_monitor(m_track.id, on, all)) {
            m_project->notifyEdited();
            // Once a run: speakers feed back into the microphone.
            static bool warned = false;
            if (on && !warned) {
                warned = true;
                Q_EMIT m_project->session()->message(
                    tr("Monitoring plays the input straight back out: use headphones, and keep them away from the "
                       "microphone, or it will howl."));
            }
        }
        refreshLive();
    });
    connect(m_prerender, &QToolButton::clicked, this, [this] {
        if (m_project->session()->editor().mt_set_prerender(m_track.id, !m_prerenderOn))
            m_project->notifyEdited();
        refreshLive();
    });
    input->fill = [this] {
        const QSignalBlocker b(m_input);
        const QString cur = m_input->currentData().toString();
        m_input->clear();
        if (m_track.isMidi()) {
            m_input->addItem(tr("All MIDI Inputs"), QString());
            m_input->addItem(tr("No MIDI Input"), QStringLiteral("none"));
            for (const rust::String &n : af2::midi_inputs())
                m_input->addItem(qstr(n), qstr(n));
        } else {
            m_input->addItem(tr("Default input"), QString());
            for (const af2::RecSource &r : af2::rec_sources())
                m_input->addItem(qstr(r.label), qstr(r.line));
        }
        m_input->setCurrentIndex(std::max(0, m_input->findData(cur)));
    };
    connect(m_input, &QComboBox::activated, this, [this](int i) {
        const QByteArray b = m_input->itemData(i).toString().toUtf8();
        const rust::Str line(b.constData(), static_cast<size_t>(b.size()));
        af2::Editor &ed = m_project->session()->editor();
        if (m_track.isMidi() ? ed.mt_set_midi_input(m_track.id, line) : ed.rec_set_track_line(m_track.id, line))
            m_project->notifyEdited();
    });
    connect(m_polarity, &QToolButton::clicked, this, [this](bool on) { m_project->setTrackFlag(m_track.id, 1, on); });
    v->addWidget(m_inRow);

    // Where it plays to.
    m_outRow = row(this, &h);
    auto *output = new LazyCombo(m_outRow);
    m_output = output;
    m_output->setFont(small);
    m_output->setToolTip(tr("Output: the master or a bus"));
    h->addWidget(glyphLabel(m_outRow, Chrome::Glyph::Out, tr("Output")));
    h->addWidget(m_output, 1);
    output->fill = [this] {
        const QSignalBlocker b(m_output);
        m_output->clear();
        m_output->addItem(tr("Master"), qint64(-1));
        for (const MtTrack &t : m_project->tracks())
            if (t.isBus() && t.id != m_track.id)
                m_output->addItem(t.name, static_cast<qint64>(t.id));
        m_output->setCurrentIndex(std::max(0, m_output->findData(m_track.output)));
    };
    connect(m_output, &QComboBox::activated, this,
            [this](int i) { m_project->setOutput(m_track.id, m_output->itemData(i).toLongLong()); });
    v->addWidget(m_outRow);

    // The automation mode and the lanes.
    m_optRow = row(this, &h);
    m_auto = new QComboBox(m_optRow);
    m_auto->setFont(small);
    m_auto->addItems({tr("Read"), tr("Write"), tr("Latch"), tr("Touch")});
    m_auto->setToolTip(tr("Automation: Read plays the lanes; Write, Latch and Touch record the volume and pan "
                          "you move while playing."));
    m_lanes = new QToolButton(m_optRow);
    m_lanes->setObjectName("Flat");
    m_lanes->setText(tr("Lanes"));
    m_lanes->setFont(small);
    m_lanes->setCheckable(true);
    m_lanes->setToolTip(tr("Show or hide this track's automation lanes over its clips"));
    m_lanesMenu = new QToolButton(m_optRow);
    m_lanesMenu->setObjectName("Flat");
    m_lanesMenu->setText(QStringLiteral("▾"));
    m_lanesMenu->setFont(small);
    m_lanesMenu->setPopupMode(QToolButton::InstantPopup);
    m_lanesMenu->setStyleSheet(QStringLiteral("QToolButton::menu-indicator { image: none; width: 0; }"));
    auto *lanesMenu = new QMenu(m_lanesMenu);
    connect(lanesMenu, &QMenu::aboutToShow, this, [this, lanesMenu] {
        lanesMenu->clear();
        const qint64 id = static_cast<qint64>(m_track.id);
        QMenu *add = lanesMenu->addMenu(tr("Add Lane"));
        add->addAction(tr("Volume"), this, [this, id] { m_project->setShownLane(id, m_project->addLane(id, 0)); });
        add->addAction(tr("Pan"), this, [this, id] { m_project->setShownLane(id, m_project->addLane(id, 1)); });
        const QList<MtLane> lanes = m_project->lanes(id);
        if (!lanes.isEmpty())
            lanesMenu->addSeparator();
        for (int i = 0; i < lanes.size(); ++i) {
            QAction *a = lanesMenu->addAction(lanes[i].label, this, [this, id, i] {
                m_project->setShownLane(id, i);
                m_project->showLanes(m_track.id, true);
            });
            a->setCheckable(true);
            a->setChecked(i == m_project->shownLane(id));
        }
    });
    m_lanesMenu->setMenu(lanesMenu);
    h->addWidget(m_auto);
    h->addWidget(m_lanes);
    h->addWidget(m_lanesMenu);
    h->addStretch(1);
    connect(m_auto, &QComboBox::activated, this, [this](int m) { m_project->setAutomationMode(m_track.id, m); });
    connect(m_lanes, &QToolButton::clicked, this, [this](bool on) { m_project->showLanes(m_track.id, on); });
    v->addWidget(m_optRow);

    // Sends.
    m_sendRow = row(this, &h);
    m_send = new QToolButton(m_sendRow);
    m_send->setObjectName("Flat");
    m_send->setFont(small);
    m_send->setPopupMode(QToolButton::InstantPopup);
    m_send->setStyleSheet(QStringLiteral("QToolButton::menu-indicator { image: none; width: 0; }"));
    m_send->setToolTip(tr("A send to a bus"));
    auto *sendMenu = new QMenu(m_send);
    connect(sendMenu, &QMenu::aboutToShow, this, [this, sendMenu] {
        sendMenu->clear();
        for (const MtTrack &b : m_project->tracks())
            if (b.isBus() && b.id != m_track.id)
                sendMenu->addAction(b.name, this, [this, bus = b.id] { m_project->addSend(m_track.id, bus); });
        if (sendMenu->isEmpty())
            sendMenu->addAction(tr("Add a bus first"))->setEnabled(false);
    });
    m_send->setMenu(sendMenu);
    h->addWidget(m_send);
    h->addStretch(1);
    v->addWidget(m_sendRow);

    // Effects view: the rack, by name.
    m_fxRow = new QWidget(this);
    auto *fh = new QVBoxLayout(m_fxRow);
    fh->setContentsMargins(18, 0, 0, 0);
    m_fxList = new QLabel(m_fxRow);
    m_fxList->setFont(small);
    m_fxList->setAlignment(Qt::AlignLeft | Qt::AlignTop);
    fh->addWidget(m_fxList);
    v->addWidget(m_fxRow, 1);
    v->addStretch(0);

    connect(m_mute, &QToolButton::clicked, this, [this](bool on) { m_project->setMute(m_track.id, on); });
    connect(m_mono, &QToolButton::clicked, this, [this](bool on) { m_project->setTrackFlag(m_track.id, 0, on); });
    connect(m_arm, &QToolButton::clicked, this, [this](bool on) {
        af2::Editor &ed = m_project->session()->editor();
        if (ed.mt_set_armed(m_track.id, on))
            m_project->notifyEdited();
        // While recording, R punches the track in or out of the take; one
        // on an input not being recorded says so.
        const rust::String msg = ed.rec_take_message();
        if (!msg.empty())
            Q_EMIT m_project->session()->message(tr(std::string(msg).c_str()));
    });
    connect(m_solo, &QToolButton::clicked, this, [this](bool on) {
        m_project->setSolo(m_track.id, on,
                              Prefs::exclusiveSolo() || (QGuiApplication::keyboardModifiers() & Qt::ControlModifier));
    });
    connect(m_volume, &QAbstractSlider::sliderPressed, m_project, &Project::beginLive);
    connect(m_volume, &QAbstractSlider::valueChanged, this, [this](int v) {
        if (!m_volume->isSliderDown())
            m_project->beginLive();
        m_project->setVolume(m_track.id, v <= -600 ? -120.0f : v / 10.0f);
        if (!m_volume->isSliderDown())
            m_project->endGesture(QStringLiteral("Track settings")); // keys and wheel: a step each
    });
    connect(m_volume, &QAbstractSlider::sliderReleased, this, [this] { m_project->endGesture(QStringLiteral("Track settings")); });
    connect(m_pan, &QAbstractSlider::sliderPressed, m_project, &Project::beginLive);
    connect(m_pan, &QAbstractSlider::valueChanged, this, [this](int v) {
        if (!m_pan->isSliderDown())
            m_project->beginLive();
        m_project->setPan(m_track.id, v / 100.0f);
        if (!m_pan->isSliderDown())
            m_project->endGesture(QStringLiteral("Track settings"));
    });
    connect(m_pan, &QAbstractSlider::sliderReleased, this, [this] { m_project->endGesture(QStringLiteral("Track settings")); });
    // The small dials move the same level and pan.
    for (auto [k, big] : {std::pair{m_miniVolume, m_volume}, std::pair{m_miniPan, m_pan}}) {
        Knob *mini = k, *main = big;
        connect(mini, &QAbstractSlider::sliderPressed, main, [main] { main->setSliderDown(true); });
        connect(mini, &QAbstractSlider::valueChanged, main, [main](int v) { main->setValue(v); });
        connect(mini, &QAbstractSlider::sliderReleased, main, [main] { main->setSliderDown(false); });
    }
    connect(m_name, &QLineEdit::editingFinished, this, [this] {
        if (m_name->isReadOnly())
            return;
        m_name->setReadOnly(true);
        const QString n = m_name->text().trimmed();
        if (!n.isEmpty() && n != m_track.name)
            m_project->renameTrack(m_track.id, n);
        else
            showName();
    });
}

void TrackHeader::setTrack(const MtTrack &t, int row) {
    m_track = t;
    m_row = row;
    if (m_name->isReadOnly())
        showName();
    const af2::TrackOptions o = m_project->trackOptions(t.id);
    af2::Editor &ed = m_project->session()->editor();
    const QSignalBlocker b1(m_mute), b2(m_solo), b3(m_volume), b4(m_pan), b5(m_arm), b6(m_mono), b7(m_polarity),
        b8(m_lanes), b9(m_auto), b10(m_input), b11(m_output);
    // --- legible
    static_cast<GlyphLabel *>(m_kindIcon)->setGlyph(
        t.isBus() ? Chrome::Glyph::Bus : t.isMidi() ? Chrome::Glyph::Midi : Chrome::Glyph::Wave, 14);
    // --- end legible
    m_kindIcon->setToolTip(t.isBus() ? tr("Bus") : t.isMidi() ? tr("MIDI track") : tr("Audio track"));
    m_arm->setVisible(!t.isBus());
    m_arm->setChecked(ed.mt_armed(t.id));
    m_mute->setChecked(t.mute);
    m_solo->setChecked(t.solo);
    m_mono->setChecked(o.mono);
    m_polarity->setChecked(o.polarity);
    m_polarity->setVisible(!t.isMidi());
    m_monitor->setVisible(!t.isMidi());
    refreshLive();
    if (!m_volume->isSliderDown())
        m_volume->setValue(t.volumeDb <= -60 ? -600 : static_cast<int>(std::lround(t.volumeDb * 10)));
    if (!m_pan->isSliderDown())
        m_pan->setValue(static_cast<int>(std::lround(t.pan * 100)));
    // --- hdr: the readouts follow (set with the dials' signals blocked)
    m_volume->syncLabel();
    m_pan->syncLabel();
    // --- end hdr
    {
        const QSignalBlocker b12(m_miniVolume), b13(m_miniPan);
        m_miniVolume->setValue(m_volume->value());
        m_miniPan->setValue(m_pan->value());
    }
    m_miniVolume->setToolTip(tr("Volume (dB). Double-click for 0 dB.") + ' ' + dbText(t.volumeDb));
    m_miniPan->setToolTip(tr("Pan. Double-click for centre.") + ' ' + panText(static_cast<int>(std::lround(t.pan * 100))));
    {
        // Layers: on an audio track whose clips overlap, or unfolded.
        const bool open = m_project->unfolded(t.id);
        const int n = t.isBus() || t.isMidi() ? 0 : m_project->layerCount(t.id);
        m_layers->setVisible(open || n >= 2);
        const QSignalBlocker b14(m_layers);
        m_layers->setChecked(open);
        m_layers->setToolTip(open ? tr("Fold the layers back into one row")
                                  : tr("This track's clips overlap in %1 layers. Click to unfold them: every clip in a "
                                       "band of its own, the top layer at the top. Drag a clip up or down to change "
                                       "which one is heard where they overlap.")
                                        .arg(n));
    }
    m_volume->setToolTip(tr("Volume: %1. Double-click for 0 dB.").arg(dbText(t.volumeDb)));
    m_auto->setCurrentIndex(std::clamp(int(o.automation), 0, 3));
    m_lanes->setChecked(o.show_lanes);
    // The input and output boxes show the current one; they list the rest when opened.
    if (!m_input->view()->isVisible()) {
        m_input->clear();
        if (t.isMidi()) {
            const QString in = qstr(ed.mt_midi_input(t.id));
            m_input->addItem(in.isEmpty() ? tr("All MIDI Inputs") : in == QLatin1String("none") ? tr("No MIDI Input") : in, in);
        } else {
            const QString line = qstr(ed.rec_track_line(t.id));
            m_input->addItem(line.isEmpty() ? tr("Default input") : line, line);
        }
    }
    if (!m_output->view()->isVisible()) {
        m_output->clear();
        QString out = tr("Master");
        for (const MtTrack &b : m_project->tracks())
            if (static_cast<qint64>(b.id) == t.output)
                out = b.name;
        m_output->addItem(out, t.output);
    }
    if (t.isMidi()) {
        const rust::String plug = ed.mt_instrument_plugin(t.id);
        const rust::Vec<int32_t> cur = ed.mt_instrument(t.id);
        QString name = qstr(plug);
        if (name.isEmpty() && cur.size() == 2) {
            const auto models = af2::synth_models();
            const auto kits = af2::drum_kits();
            if (cur[1] >= 0 && size_t(cur[1]) < kits.size())
                name = tr("Drums: %1").arg(qstr(kits[cur[1]]));
            else if (cur[0] >= 0 && size_t(cur[0]) < models.size())
                name = qstr(models[cur[0]]);
        }
        // --- mixwin: a SoundFont's preset (or its file)
        if (const af2::SoundFontInfo sf = ed.mt_soundfont(t.id); sf.on && qstr(plug).isEmpty())
            name = sf.preset_name.empty() ? QFileInfo(qstr(sf.path)).completeBaseName() : qstr(sf.preset_name);
        // --- end mixwin
        m_instrument->setText(name.isEmpty() ? tr("Instrument…") : name);
    }
    const int sends = static_cast<int>(m_project->sends(t.id).size());
    m_send->setText(sends > 0 ? tr("+ Send (%1)").arg(sends) : tr("+ Send"));
    if (TrackHeaders::view() == TrackHeaders::Effects) {
        QStringList names;
        int k = 0;
        for (const af2::SlotInfo &si : ed.rack_slots(0, t.id))
            names << QStringLiteral("%1. %2").arg(++k).arg(qstr(si.name));
        m_fxList->setText(names.isEmpty() ? tr("No effects: add one in the Effects panel") : names.join('\n'));
    }
    fitRows();
    QWidget::show();
    update();
}

void TrackHeader::refreshLive() {
    const af2::TrackLive l = m_project->session()->editor().mt_track_live(m_track.id);
    m_monitorOn = l.monitor;
    m_prerenderOn = l.prerender;
    const QSignalBlocker b1(m_monitor), b2(m_prerender);
    static_cast<LiveKey *>(m_monitor)->setLive(l.monitor, l.armed, 0, -1);
    static_cast<LiveKey *>(m_prerender)->setLive(l.prerender, false, l.status, l.progress);
    m_monitor->setToolTip(
        !l.monitor ? tr("Monitor input: off. Click to hear this track's input live through its effects, fader and pan "
                        "while it is armed (R). Recordings stay dry. Use headphones: speakers feed back into the "
                        "microphone. (Ctrl+Shift: every audio track)")
        : l.armed  ? tr("Monitor input: on, heard through the track's effects. Click to turn it off.")
                   : tr("Monitor input: on, heard once the track is armed (R). Click to turn it off."));
    m_prerender->setToolTip(prerenderTip(l.status, l.progress));
}

QString TrackHeader::prerenderTip(int status, float progress) {
    const QString stop = tr("Click to stop pre-rendering.");
    switch (status) {
    case 1:
        return tr("Pre-rendered: playback uses the rendered track, so its effects rest.") + ' ' + stop;
    case 2:
        if (progress >= 0)
            return tr("Pre-render: rendering, %1% done. The live track plays until it is ready.")
                       .arg(std::lround(progress * 100)) +
                   ' ' + stop;
        return tr("Rendering the track's clips and effects. The live track plays until it is ready.") + ' ' + stop;
    case 3:
        return tr("Pre-render is on and waiting to render.") + ' ' + stop;
    case 4: // --- step2-jobs
        return tr("Pre-render failed: the live track plays. Switch it off and on to try again.") + ' ' + stop;
    default:
        return tr("Pre-render: render this track's clips and effects ahead, so heavy plug-ins rest during playback. "
                  "Renders again after any change.");
    }
}

void TrackHeader::resizeEvent(QResizeEvent *) {
    fitRows();
    if (m_name->isReadOnly())
        showName();
}

// The name cut short with "…" when it does not fit (in full in its
// tooltip), as upstream 2.5's headers; a double-click edits it whole.
void TrackHeader::showName() {
    const int w = std::max(12, m_name->width() - 4);
    const QString shown = m_name->fontMetrics().elidedText(m_track.name, Qt::ElideRight, w);
    m_name->setText(shown);
    m_name->setToolTip(shown != m_track.name ? m_track.name + '\n' + tr("Double-click to rename") : tr("Double-click to rename"));
    m_name->setCursorPosition(0);
}

void TrackHeader::fitRows() {
    // Rows come and go with the track's height, in order of use, only when
    // a whole row fits (none is ever cut off), as upstream's.
    const TrackHeaders::View view = TrackHeaders::view();
    QList<QWidget *> order;
    if (view == TrackHeaders::Mix)
        order << m_mixRow;
    if (m_track.isMidi() && view != TrackHeaders::Effects)
        order << m_instRow;
    if (!m_track.isBus() && view != TrackHeaders::Effects)
        order << m_inRow;
    if (view != TrackHeaders::Effects)
        order << m_outRow;
    if (view == TrackHeaders::Mix)
        order << m_optRow;
    if (view != TrackHeaders::Effects)
        order << m_sendRow;
    int room = height() - 3 - kGrip - 1 - kRowH;
    for (QWidget *w : {m_mixRow, m_instRow, m_inRow, m_outRow, m_optRow, m_sendRow}) {
        const bool fits = order.contains(w) && room >= kRowH + 2;
        if (fits)
            room -= kRowH + 2;
        w->setVisible(fits);
    }
    // One row high in the Mix view: the small dials on the top row.
    const bool mini = view == TrackHeaders::Mix && !m_mixRow->isVisible();
    m_miniVolume->setVisible(mini);
    m_miniPan->setVisible(mini);
    // The kind icon goes once the name would be too narrow.
    m_kindIcon->setVisible(width() >= 170);
    m_fxRow->setVisible(view == TrackHeaders::Effects && room >= kRowH);
}

bool TrackHeader::eventFilter(QObject *watched, QEvent *e) {
    // --- hdr: the readouts open an edit on a click; the name, read only,
    // also moves the track when dragged.
    if (watched == m_volumeText || watched == m_panText) {
        if (e->type() == QEvent::MouseButtonPress || e->type() == QEvent::MouseButtonDblClick) {
            if (static_cast<QMouseEvent *>(e)->button() == Qt::LeftButton) {
                m_project->selectTrack(static_cast<qint64>(m_track.id));
                return true;
            }
        } else if (e->type() == QEvent::MouseButtonRelease) {
            auto *me = static_cast<QMouseEvent *>(e);
            if (me->button() == Qt::LeftButton && static_cast<QWidget *>(watched)->rect().contains(me->position().toPoint())) {
                watched == m_volumeText ? editVolume() : editPan();
                return true;
            }
        }
    }
    if (watched == m_name && m_name->isReadOnly()) {
        if (e->type() == QEvent::MouseMove && (static_cast<QMouseEvent *>(e)->buttons() & Qt::LeftButton)) {
            dragMove(static_cast<QMouseEvent *>(e));
            return true; // no selecting in the read-only name
        }
        if (e->type() == QEvent::MouseButtonRelease && dragRelease(static_cast<QMouseEvent *>(e)))
            return true;
        if (e->type() == QEvent::MouseButtonPress)
            dragPress(static_cast<QMouseEvent *>(e));
    }
    // --- end hdr
    if (watched == m_name && m_name->isReadOnly()) {
        if (e->type() == QEvent::MouseButtonDblClick) {
            m_name->setReadOnly(false);
            m_name->setText(m_track.name);
            m_name->setFocus();
            m_name->selectAll();
            return true;
        }
        if (e->type() == QEvent::MouseButtonPress)
            m_project->selectTrack(static_cast<qint64>(m_track.id));
    }
    return QWidget::eventFilter(watched, e);
}

void TrackHeader::paintEvent(QPaintEvent *) {
    QPainter p(this);
    const QPalette &pal = palette();
    QColor bg = pal.color(QPalette::Window);
    if (m_track.selected)
        bg = bg.darker(110);
    p.fillRect(rect(), bg);
    p.fillRect(QRect(0, 0, 5, height()), m_track.color);
    p.setPen(pal.color(QPalette::Mid));
    p.drawLine(0, height() - 1, width(), height() - 1);
}

void TrackHeader::mousePressEvent(QMouseEvent *e) {
    m_project->selectTrack(static_cast<qint64>(m_track.id));
    if (e->button() == Qt::LeftButton && e->position().y() >= height() - kGrip - 1) {
        m_resizing = true;
        m_pressY = e->globalPosition().y();
        m_pressH = m_track.height;
        m_project->beginLive();
    } else {
        dragPress(e); // --- hdr
    }
}

void TrackHeader::mouseMoveEvent(QMouseEvent *e) {
    if (m_resizing) {
        m_project->setHeight(m_track.id, std::clamp(m_pressH + e->globalPosition().y() - m_pressY, 30.0, 600.0));
        return;
    }
    if (dragMove(e)) // --- hdr
        return;
    setCursor(e->position().y() >= height() - kGrip - 1 ? Qt::SizeVerCursor : Qt::ArrowCursor);
}

void TrackHeader::mouseReleaseEvent(QMouseEvent *e) {
    dragRelease(e); // --- hdr
    if (m_resizing) {
        m_resizing = false;
        m_project->endGesture(QStringLiteral("Track height"));
    }
}

// --- hdr: moving the track. A left press arms it; past the usual drag
// distance the column takes over: a line where it would land, the header
// following the pointer, scrolling near the edges; the release moves it
// (one undo step, upstream's "Move track").
bool TrackHeader::dragPress(QMouseEvent *e) {
    m_dragArmed = e->button() == Qt::LeftButton;
    m_dragging = false;
    m_dragFrom = e->globalPosition().toPoint();
    return false;
}

bool TrackHeader::dragMove(QMouseEvent *e) {
    if (!m_dragArmed || !(e->buttons() & Qt::LeftButton))
        return false;
    auto *column = qobject_cast<TrackHeaders *>(parentWidget());
    if (!column)
        return false;
    const QPoint at = e->globalPosition().toPoint();
    if (!m_dragging && (at - m_dragFrom).manhattanLength() >= QApplication::startDragDistance()) {
        m_dragging = true;
        column->beginMove(this, m_dragFrom);
    }
    if (m_dragging)
        column->dragMove(at);
    return true;
}

bool TrackHeader::dragRelease(QMouseEvent *) {
    const bool was = m_dragging;
    m_dragArmed = m_dragging = false;
    if (was)
        if (auto *column = qobject_cast<TrackHeaders *>(parentWidget()))
            column->endMove(true);
    return was;
}

// The readouts, typed: Enter or clicking away sets it (one undo step,
// "Track settings" as the dials), Escape leaves it.
void TrackHeader::editVolume() {
    Project *p = m_project;
    const quint64 id = m_track.id;
    const float db = m_track.volumeDb;
    const QString cur = db <= -60 ? QStringLiteral("-inf") : QStringLiteral("%1%2").arg(db > 0 ? "+" : "").arg(db, 0, 'f', 1);
    editInline(m_volumeText, cur, [p, id](const QString &t) {
        double v = 0;
        if (!parseDb(t, &v))
            return;
        // The dial's range, -60 dB and below being off (-inf).
        const float set = v <= -60 ? -120.0f : static_cast<float>(std::min(v, 12.0));
        p->beginLive();
        p->setVolume(id, set);
        p->endGesture(QStringLiteral("Track settings"));
    });
}

void TrackHeader::editPan() {
    Project *p = m_project;
    const quint64 id = m_track.id;
    editInline(m_panText, panText(static_cast<int>(std::lround(m_track.pan * 100))), [p, id](const QString &t) {
        int v = 0;
        if (!parsePan(t, &v))
            return;
        p->beginLive();
        p->setPan(id, v / 100.0f);
        p->endGesture(QStringLiteral("Track settings"));
    });
}
// --- end hdr

void TrackHeader::mouseDoubleClickEvent(QMouseEvent *e) {
    if (e->position().y() >= height() - kGrip - 1) {
        m_project->beginLive();
        m_project->setHeight(m_track.id, kDefaultH);
        m_project->endGesture(QStringLiteral("Track height"));
        return;
    }
    // On the name: rename it.
    m_name->setReadOnly(false);
    m_name->setText(m_track.name);
    m_name->setFocus();
    m_name->selectAll();
}

void TrackHeader::fillMenu(QMenu &menu, Project *p, const MtTrack &t, int row, QWidget *parent) {
    const quint64 id = t.id;
    menu.addAction(QObject::tr("Rename…"), parent, [parent] {
        if (auto *h = qobject_cast<TrackHeader *>(parent)) {
            h->m_name->setReadOnly(false);
            h->m_name->setText(h->m_track.name);
            h->m_name->setFocus();
            h->m_name->selectAll();
        }
    });
    menu.addAction(QObject::tr("Colour…"), parent, [p, id, t, parent] {
        const QColor c = QColorDialog::getColor(t.color, parent, QObject::tr("Track Colour"));
        if (c.isValid())
            p->setTrackColor(id, c);
    });
    // Output: the master or a bus (not itself, nor one it would loop through).
    QMenu *out = menu.addMenu(QObject::tr("Output"));
    QAction *master = out->addAction(QObject::tr("Master"), parent, [p, id] { p->setOutput(id, -1); });
    master->setCheckable(true);
    master->setChecked(t.output < 0);
    QMenu *sends = menu.addMenu(QObject::tr("Add Send"));
    for (const MtTrack &b : p->tracks()) {
        if (!b.isBus() || b.id == id)
            continue;
        QAction *a = out->addAction(b.name, parent, [p, id, bus = b.id] { p->setOutput(id, static_cast<qint64>(bus)); });
        a->setCheckable(true);
        a->setChecked(t.output == static_cast<qint64>(b.id));
        sends->addAction(b.name, parent, [p, id, bus = b.id] { p->addSend(id, bus); });
    }
    sends->setEnabled(!sends->isEmpty());
    if (sends->isEmpty())
        sends->setToolTip(QObject::tr("Add a bus first"));
    // Automation: the mode, the lanes over the clips.
    QMenu *aut = menu.addMenu(QObject::tr("Automation"));
    const af2::TrackOptions o = p->trackOptions(id);
    const QStringList modes = {QObject::tr("Read"), QObject::tr("Write"), QObject::tr("Latch"), QObject::tr("Touch")};
    const QStringList modeTips = {
        QObject::tr("Lanes play; moving the controls writes nothing"),
        QObject::tr("While playing, every control of the track is recorded from the start"),
        QObject::tr("While playing, a control records from its first move until play stops"),
        QObject::tr("While playing, a control records while you hold it")};
    for (int m = 0; m < modes.size(); ++m) {
        QAction *a = aut->addAction(modes[m], parent, [p, id, m] { p->setAutomationMode(id, m); });
        a->setCheckable(true);
        a->setChecked(o.automation == m);
        a->setToolTip(modeTips[m]);
    }
    aut->setToolTipsVisible(true);
    aut->addSeparator();
    QAction *show = aut->addAction(QObject::tr("Show Lanes"), parent, [p, id](bool on) { p->showLanes(id, on); });
    show->setCheckable(true);
    show->setChecked(o.show_lanes);
    const QList<MtLane> lanes = p->lanes(static_cast<qint64>(id));
    if (!lanes.isEmpty()) {
        QMenu *which = aut->addMenu(QObject::tr("Lane Shown"));
        const int shown = std::clamp(p->shownLane(static_cast<qint64>(id)), 0, int(lanes.size()) - 1);
        for (int i = 0; i < lanes.size(); ++i) {
            QAction *a = which->addAction(lanes[i].label, parent, [p, id, i] {
                p->setShownLane(static_cast<qint64>(id), i);
                p->showLanes(id, true);
            });
            a->setCheckable(true);
            a->setChecked(i == shown);
        }
        const MtLane &l = lanes[shown];
        QAction *on = aut->addAction(QObject::tr("%1 Lane On").arg(l.label), parent,
                                     [p, id, shown](bool v) { p->setLaneEnabled(static_cast<qint64>(id), shown, v); });
        on->setCheckable(true);
        on->setChecked(l.enabled);
        aut->addAction(QObject::tr("Clear %1 Lane").arg(l.label), parent,
                       [p, id, shown] { p->clearLane(static_cast<qint64>(id), shown); });
        aut->addAction(QObject::tr("Remove %1 Lane").arg(l.label), parent, [p, id, shown] {
            p->removeLane(static_cast<qint64>(id), shown);
            p->setShownLane(static_cast<qint64>(id), 0);
        });
    }
    QMenu *add = aut->addMenu(QObject::tr("Add Lane"));
    const QStringList targets = {QObject::tr("Volume"), QObject::tr("Pan")};
    for (int k = 0; k < targets.size(); ++k) {
        add->addAction(targets[k], parent, [p, id, k] {
            const int i = p->addLane(static_cast<qint64>(id), k);
            if (i >= 0)
                p->setShownLane(static_cast<qint64>(id), i);
        });
    }
    // A value of one of the track's effects.
    auto qstr = [](const rust::String &x) { return QString::fromUtf8(x.data(), static_cast<qsizetype>(x.size())); };
    const rust::Vec<af2::SlotInfo> fxSlots = p->session()->editor().rack_slots(0, id);
    if (!fxSlots.empty())
        add->addSeparator();
    for (size_t si = 0; si < fxSlots.size(); ++si) {
        QMenu *slotMenu = add->addMenu(QStringLiteral("%1. %2").arg(si + 1).arg(qstr(fxSlots[si].name)));
        const QByteArray eb = qstr(fxSlots[si].effect).toUtf8();
        const rust::Vec<af2::FxControl> ctl = af2::fx_controls(rust::Str(eb.constData(), static_cast<size_t>(eb.size())));
        for (size_t pi = 0; pi < ctl.size(); ++pi) {
            if (ctl[pi].hidden)
                continue;
            const int s = static_cast<int>(si), k = static_cast<int>(pi);
            slotMenu->addAction(qstr(ctl[pi].name), parent, [p, id, s, k] {
                const int i = p->addEffectLane(static_cast<qint64>(id), s, k);
                if (i >= 0)
                    p->setShownLane(static_cast<qint64>(id), i);
            });
        }
    }
    // Unfold the track into its layers (when its clips overlap), or fold
    // it back (upstream's lane_menu.rs).
    if (!t.isBus() && !t.isMidi() && (p->unfolded(id) || p->layerCount(id) >= 2)) {
        QAction *a = menu.addAction(QObject::tr("Unfold Layers"), parent, [p, id] { p->toggleLayers(id); });
        a->setObjectName("TrackUnfoldLayers");
        a->setCheckable(true);
        a->setChecked(p->unfolded(id));
        a->setToolTip(QObject::tr("Every clip in a band of its own, the top layer at the top. Drag a clip up or down to "
                                  "change which one is heard where they overlap."));
        menu.setToolTipsVisible(true);
    }
    // Switches.
    QMenu *opts = menu.addMenu(QObject::tr("Track Options"));
    if (!t.isBus()) {
        // Pre-render, as upstream's track menu has it (the header's "R" too).
        const bool pre = p->session()->editor().mt_track_live(id).prerender;
        QAction *a = opts->addAction(QObject::tr("Pre-render"), parent, [p, id, pre] {
            if (p->session()->editor().mt_set_prerender(id, !pre))
                p->notifyEdited();
        });
        a->setObjectName("TrackPrerender");
        a->setCheckable(true);
        a->setChecked(pre);
        a->setToolTip(QObject::tr("Render the track's clips and effects ahead in the background; playback uses the "
                                  "render so its plug-ins rest. Fader, pan, sends and output stay live."));
        opts->addSeparator();
    }
    const QStringList flags = {QObject::tr("Mono"), QObject::tr("Polarity Flipped"), QObject::tr("Solo Safe")};
    const QStringList flagTips = {QObject::tr("Left and right folded to one centred signal before the fader"),
                                  QObject::tr("The track's sound upside down (times -1)"),
                                  QObject::tr("Stays heard while other tracks are soloed (a shared reverb bus)")};
    const bool flagOn[] = {o.mono, o.polarity, o.solo_safe};
    for (int f = 0; f < flags.size(); ++f) {
        QAction *a = opts->addAction(flags[f], parent, [p, id, f](bool v) { p->setTrackFlag(id, f, v); });
        a->setCheckable(true);
        a->setChecked(flagOn[f]);
        a->setToolTip(flagTips[f]);
    }
    opts->setToolTipsVisible(true);
    if (!t.isBus()) {
        opts->addSeparator();
        const QString note = o.stereo_clips > 0 ? QString() : QObject::tr(" (no stereo clips)");
        opts->addAction(QObject::tr("Swap Stereo Channels") + note, parent, [p, id] { p->setStereo(id, true); })
            ->setEnabled(o.stereo_clips > 0);
        opts->addAction(QObject::tr("Split Stereo to Center Mono") + note, parent, [p, id] { p->setStereo(id, false); })
            ->setEnabled(o.stereo_clips > 0);
    }
    if (t.isBus()) {
        const bool room = p->session()->editor().mt_spot(id).room;
        QAction *a = menu.addAction(QObject::tr("3D Bus"), parent, [p, id, room] {
            if (p->session()->editor().mt_set_room_bus(id, !room))
                p->notifyEdited();
        });
        a->setCheckable(true);
        a->setChecked(room);
        a->setToolTip(QObject::tr("Its inputs are placed on its own speaker bed, its effects run on every speaker"));
    }
    if (t.isMidi()) {
        // What plays its notes: a built-in synth or drum kit.
        QMenu *inst = menu.addMenu(QObject::tr("Instrument"));
        af2::Editor &ed = p->session()->editor();
        const rust::Vec<int32_t> cur = ed.mt_instrument(id);
        const rust::String plug = ed.mt_instrument_plugin(id);
        const QString curPlug = QString::fromUtf8(plug.data(), static_cast<qsizetype>(plug.size()));
        // --- mixwin: a SoundFont plays in place of the built-ins
        const bool font = ed.mt_soundfont(id).on && curPlug.isEmpty();
        // --- end mixwin
        auto *grp = new QActionGroup(inst);
        int k = 0;
        for (const rust::String &name : af2::synth_models()) {
            QAction *a = inst->addAction(QString::fromUtf8(name.data(), static_cast<qsizetype>(name.size())), parent,
                                         [p, id, k] {
                                             if (p->session()->editor().mt_set_synth(id, static_cast<uint32_t>(k)))
                                                 p->notifyEdited();
                                         });
            a->setCheckable(true);
            a->setChecked(curPlug.isEmpty() && !font && cur.size() == 2 && cur[1] < 0 && cur[0] == k);
            grp->addAction(a);
            ++k;
        }
        inst->addSeparator();
        k = 0;
        for (const rust::String &name : af2::drum_kits()) {
            QAction *a = inst->addAction(QObject::tr("Drums: %1").arg(QString::fromUtf8(name.data(), static_cast<qsizetype>(name.size()))),
                                         parent, [p, id, k] {
                                             if (p->session()->editor().mt_set_drum_kit(id, k))
                                                 p->notifyEdited();
                                         });
            a->setCheckable(true);
            a->setChecked(curPlug.isEmpty() && !font && cur.size() == 2 && cur[1] == k);
            grp->addAction(a);
            ++k;
        }
        // --- mixwin: a SoundFont (upstream instrument_picker.rs, inspector.rs)
        {
            inst->addSeparator();
            QAction *a = inst->addAction(QObject::tr("SoundFont (.sf2)..."), parent, [p, id, parent] {
                const QString f = QFileDialog::getOpenFileName(parent, QObject::tr("SoundFont"), {},
                                                               QStringLiteral("SoundFont (*.sf2)"));
                if (f.isEmpty())
                    return;
                const QByteArray b = f.toUtf8();
                const rust::String err =
                    p->session()->editor().mt_set_soundfont(id, rust::Str(b.constData(), static_cast<size_t>(b.size())));
                if (!err.empty())
                    QMessageBox::warning(parent, QObject::tr("SoundFont"),
                                         QString::fromUtf8(err.data(), static_cast<qsizetype>(err.size())));
                else
                    p->notifyEdited();
            });
            a->setObjectName("InstrumentSoundFont");
            a->setToolTip(QObject::tr("Play the track through a SoundFont file"));
            a->setCheckable(true);
            a->setChecked(font);
            grp->addAction(a);
        }
        // --- end mixwin
        // What it listens to: every MIDI input, one, or none.
        QMenu *in = menu.addMenu(QObject::tr("MIDI Input"));
        const rust::String curIn = ed.mt_midi_input(id);
        const QString curInput = QString::fromUtf8(curIn.data(), static_cast<qsizetype>(curIn.size()));
        auto *inGroup = new QActionGroup(in);
        auto pickIn = [p, id](const QString &v) {
            const QByteArray b = v.toUtf8();
            if (p->session()->editor().mt_set_midi_input(id, rust::Str(b.constData(), static_cast<size_t>(b.size()))))
                p->notifyEdited();
        };
        QStringList choices = {QString(), QStringLiteral("none")};
        for (const rust::String &n : af2::midi_inputs())
            choices << QString::fromUtf8(n.data(), static_cast<qsizetype>(n.size()));
        if (!curInput.isEmpty() && !choices.contains(curInput))
            choices << curInput;
        for (const QString &c : choices) {
            const QString label = c.isEmpty() ? QObject::tr("All Inputs") : c == QLatin1String("none") ? QObject::tr("None") : c;
            QAction *a = in->addAction(label, parent, [pickIn, c] { pickIn(c); });
            a->setCheckable(true);
            a->setChecked(c == curInput);
            inGroup->addAction(a);
        }
        if (choices.size() == 2) {
            in->addSeparator();
            in->addAction(QObject::tr("No MIDI keyboard found"))->setEnabled(false);
        }
        inst->addSeparator();
        inst->addAction(QObject::tr("Edit Instrument…"), parent, [p, id, parent] {
            InstrumentDialog dlg(p, id, parent);
            dlg.exec();
        })->setEnabled(curPlug.isEmpty());
        // Instrument plug-ins (VST3 / VST 2), each in a host process; native
        // (Rust) ones in a group of their own after the rest (upstream 2.5).
        bool anyPlug = false, anyNative = false;
        const rust::Vec<af2::PluginEntry> all = af2::plugin_list();
        auto native = [](const af2::PluginEntry &e) {
            return QString::fromUtf8(e.format.data(), static_cast<qsizetype>(e.format.size())) == QLatin1String("Native");
        };
        std::vector<const af2::PluginEntry *> entries;
        for (const af2::PluginEntry &e : all)
            entries.push_back(&e);
        std::stable_sort(entries.begin(), entries.end(),
                         [native](const af2::PluginEntry *a, const af2::PluginEntry *b) { return native(*a) < native(*b); });
        for (const af2::PluginEntry *ep : entries) {
            const af2::PluginEntry &e = *ep;
            if (!e.instrument || !e.enabled)
                continue;
            // --- mixwin: native instruments under their own heading
            if (native(e) && !anyNative) {
                inst->addSection(QObject::tr("Native (Rust)"));
                anyNative = anyPlug = true;
            }
            // --- end mixwin
            if (!anyPlug)
                inst->addSection(QObject::tr("Plug-ins"));
            anyPlug = true;
            const QString pid = QString::fromUtf8(e.id.data(), static_cast<qsizetype>(e.id.size()));
            QAction *a = inst->addAction(QString::fromUtf8(e.name.data(), static_cast<qsizetype>(e.name.size())), parent,
                                         [p, id, pid] {
                                             const QByteArray b = pid.toUtf8();
                                             if (p->session()->editor().mt_set_instrument_plugin(
                                                     id, rust::Str(b.constData(), static_cast<size_t>(b.size()))))
                                                 p->notifyEdited();
                                         });
            a->setCheckable(true);
            a->setChecked(pid == curPlug);
            grp->addAction(a);
        }
        if (!curPlug.isEmpty()) {
            inst->addSeparator();
            // --- mixwin: the Drum Roll switch (upstream instrument_picker.rs)
            QAction *roll = inst->addAction(QObject::tr("Drum Roll"), parent, [p, id] {
                if (p->session()->editor().mt_flip_drum_roll(id))
                    p->notifyEdited();
            });
            roll->setObjectName("InstrumentDrumRoll");
            roll->setCheckable(true);
            roll->setChecked(ed.mt_drum_roll(id) == 1);
            roll->setToolTip(QObject::tr("Show this instrument's notes as named drum rows in the Piano Roll"));
            inst->addAction(QObject::tr("Show Instrument Window"), parent,
                            [p, id, name = t.name] { TrackHeader::openInstrumentWindow(p, id, name); });
            inst->setToolTipsVisible(true);
            // --- end mixwin
            inst->addAction(QObject::tr("Back to the Built-in Synth"), parent, [p, id] {
                if (p->session()->editor().mt_set_instrument_plugin(id, rust::Str()))
                    p->notifyEdited();
            });
        }
    }
    if (!t.isBus() && !t.isMidi()) {
        // Where it records from: the default (by the Record button) or its own.
        QMenu *input = menu.addMenu(QObject::tr("Input"));
        auto qs = [](const rust::String &x) { return QString::fromUtf8(x.data(), static_cast<qsizetype>(x.size())); };
        af2::Editor &ed = p->session()->editor();
        const QString cur = qs(ed.rec_track_line(id));
        auto *grp = new QActionGroup(input);
        auto pick = [p, id](const QString &line) {
            const QByteArray b = line.toUtf8();
            if (p->session()->editor().rec_set_track_line(id, rust::Str(b.constData(), static_cast<size_t>(b.size()))))
                p->notifyEdited();
        };
        QAction *def = input->addAction(QObject::tr("Default (the record source beside Record)"), parent, [pick] { pick(QString()); });
        def->setCheckable(true);
        def->setChecked(cur.isEmpty());
        grp->addAction(def);
        input->addSeparator();
        for (const af2::RecSource &r : af2::rec_sources()) {
            const QString line = qs(r.line);
            QAction *a = input->addAction(qs(r.label), parent, [pick, line] { pick(line); });
            a->setCheckable(true);
            a->setChecked(line == cur);
            grp->addAction(a);
        }
    }
    menu.addSeparator();
    if (!t.isBus()) {
        menu.addAction(QObject::tr("Bounce Track to New Track"), parent, [p, id, t, parent] {
            const QString dir = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation) + "/bounces";
            QDir().mkpath(dir);
            QString name = t.name;
            name.replace(QRegularExpression(QStringLiteral("[^A-Za-z0-9 _-]")), QStringLiteral("_"));
            const QString path = QStringLiteral("%1/%2 Bounce %3.wav")
                                     .arg(dir, name)
                                     .arg(QDateTime::currentSecsSinceEpoch());
            QString error;
            if (!p->bounceTrack(id, path, &error))
                QMessageBox::warning(parent, QObject::tr("Could not bounce"), error);
        });
        menu.addAction(QObject::tr("Ripple Delete Time Selection"), parent,
                       [p, id] { p->rippleDeleteTime(static_cast<qint64>(id)); })
            ->setEnabled(p->hasSelection());
    }
    menu.addSeparator();
    const int n = static_cast<int>(p->tracks().size());
    menu.addAction(QObject::tr("Move Up"), parent, [p, id, row] { p->moveTrack(id, row - 1); })->setEnabled(row > 0);
    menu.addAction(QObject::tr("Move Down"), parent, [p, id, row] { p->moveTrack(id, row + 1); })->setEnabled(row < n - 1);
    menu.addAction(QObject::tr("Duplicate Track"), parent, [p, id] { p->duplicateTrack(id); });
    menu.addSeparator();
    // Right below this track.
    menu.addAction(QObject::tr("Add Track"), parent, [p, row] { p->addTrackAt(Project::AudioTrack, row + 1); });
    menu.addAction(QObject::tr("Add MIDI Track"), parent, [p, row] { p->addTrackAt(Project::MidiTrack, row + 1); });
    menu.addAction(QObject::tr("Add Bus"), parent, [p, row] { p->addTrackAt(Project::BusTrack, row + 1); });
    menu.addSeparator();
    menu.addAction(QObject::tr("Delete Track"), parent, [p, id] { p->deleteTrack(id); });
    menu.addAction(QObject::tr("Delete Empty Tracks"), parent, [p] { p->deleteEmptyTracks(); });
}

// --- mixwin: upstream instruments::open_editor
void TrackHeader::openInstrumentWindow(Project *p, quint64 track, const QString &trackName) {
    af2::Editor &ed = p->session()->editor();
    const rust::String plug = ed.mt_instrument_plugin(track);
    const rust::String name = af2::fx_name(rust::Str(plug.data(), plug.size()));
    const QString title = trackName + QStringLiteral(": ") + qstr(name);
    // --- p2-plug: a native instrument: AudiForm's window with its own
    // panel or its controls (a crashed one is reloaded first), one per
    // track (upstream instruments::open_editor, native_plugins::windows)
    if (qstr(plug).startsWith(QLatin1String("native:"))) {
        constexpr uint8_t kInstrument = 4; // racks.rs INSTRUMENT
        static QHash<quint64, QPointer<PluginControlsDialog>> open;
        const af2::PluginFace face = ed.rack_plugin_face(kInstrument, track, 0);
        if (face.run == 3) {
            Q_EMIT p->message(
                QObject::tr("%1 is not in the plug-ins folder. The track is silent; its settings are kept.").arg(qstr(name)));
            return;
        }
        if (face.run == 2) {
            ed.rack_plugin_reload(kInstrument, track, 0);
            Q_EMIT p->message(QObject::tr("Reloading %1 with its settings.").arg(qstr(name)));
        }
        if (PluginControlsDialog *dlg = open.value(track)) {
            if (dlg->property("af2Effect").toString() == qstr(plug)) {
                dlg->show();
                dlg->raise();
                dlg->activateWindow();
                return;
            }
            dlg->close();
        }
        auto *dlg = new PluginControlsDialog(p->session(), p, kInstrument, track, 0, title, qobject_cast<QWidget *>(p->parent()));
        dlg->setObjectName("NativeInstrumentWindow");
        dlg->setProperty("af2Effect", qstr(plug));
        dlg->setAttribute(Qt::WA_DeleteOnClose);
        // It closes when the track goes or plays something else.
        QObject::connect(p, &Project::changed, dlg, [p, track, dlg] {
            if (qstr(p->session()->editor().mt_instrument_plugin(track)) != dlg->property("af2Effect").toString())
                dlg->close();
        });
        open.insert(track, dlg);
        dlg->show();
        return;
    }
    // --- end p2-plug
    const QByteArray b = title.toUtf8();
    if (!ed.mt_open_instrument_window(track, rust::Str(b.constData(), static_cast<size_t>(b.size()))))
        Q_EMIT p->message(QObject::tr("%1 has no window of its own here.").arg(qstr(name)));
}
// --- end mixwin

void TrackHeader::contextMenuEvent(QContextMenuEvent *e) {
    QMenu menu(this);
    fillMenu(menu, m_project, m_track, m_row, this);
    menu.exec(e->globalPos());
}

// --- The column ------------------------------------------------------------------------

TrackHeaders::TrackHeaders(Project *project, QWidget *parent) : QWidget(parent), m_project(project) {
    setFixedWidth(kWidth);
    connect(project, &Project::changed, this, &TrackHeaders::reload);
    connect(project, &Project::loaded, this, &TrackHeaders::reload);
    // A render's progress, a render ready: just those keys.
    connect(project->session(), &Session::trackLiveChanged, this, [this] {
        for (TrackHeader *h : std::as_const(m_headers))
            h->refreshLive();
    });
    reload();
}

TrackHeader *TrackHeaders::header(int row) const { return m_headers.value(row); }

TrackHeaders::View TrackHeaders::view() {
    return static_cast<View>(std::clamp(QSettings().value("multitrack/headerView", 0).toInt(), 0, 2));
}

void TrackHeaders::setView(View v) {
    QSettings().setValue("multitrack/headerView", int(v));
    reload();
}

void TrackHeaders::setScroll(int px) {
    m_scroll = px;
    place();
}

void TrackHeaders::reload() {
    const QList<MtTrack> ts = m_project->tracks();
    while (m_headers.size() < ts.size())
        m_headers << new TrackHeader(m_project, this);
    while (m_headers.size() > ts.size()) {
        // Not deleted at once: its own menu may be what removed the track.
        TrackHeader *h = m_headers.takeLast();
        h->hide();
        h->deleteLater();
    }
    for (int i = 0; i < ts.size(); ++i)
        m_headers[i]->setTrack(ts[i], i);
    place();
}

void TrackHeaders::place() {
    const QList<MtTrack> ts = m_project->tracks();
    double y = -m_scroll;
    for (int i = 0; i < m_headers.size() && i < ts.size(); ++i) {
        m_headers[i]->setGeometry(0, static_cast<int>(y), width(), static_cast<int>(ts[i].height));
        y += ts[i].height;
    }
    update();
}

void TrackHeaders::resizeEvent(QResizeEvent *) {
    place();
    if (m_overlay) // --- hdr
        m_overlay->setGeometry(rect());
}

// --- hdr: moving a track by its header
// Over the column while a track moves: the slot it leaves dimmed, a line
// in the accent where it would land, and the header itself following the
// pointer.
class MoveOverlay : public QWidget {
public:
    explicit MoveOverlay(TrackHeaders *column) : QWidget(column), m_column(column) {
        setAttribute(Qt::WA_TransparentForMouseEvents);
        setObjectName(QStringLiteral("TrackMoveIndicator"));
    }
    QPixmap ghost;

protected:
    void paintEvent(QPaintEvent *) override {
        TrackHeaders *c = m_column;
        if (!c->m_moving)
            return;
        QPainter p(this);
        const QPalette &pal = palette();
        QColor dim = pal.color(QPalette::Window).darker(140);
        dim.setAlpha(150);
        p.fillRect(c->m_moving->geometry(), dim);
        const QColor accent = pal.color(QPalette::Highlight);
        if (!ghost.isNull()) {
            const QSizeF sz = QSizeF(ghost.size()) / ghost.devicePixelRatio();
            const QRectF r(0, c->m_dragAt.y() - c->m_grabDy, sz.width(), sz.height());
            p.setOpacity(0.6);
            p.drawPixmap(r.topLeft(), ghost);
            p.setOpacity(1);
            p.setPen(QPen(pal.color(QPalette::Mid), 1));
            p.setBrush(Qt::NoBrush);
            p.drawRect(r.adjusted(0.5, 0.5, -0.5, -0.5));
        }
        if (c->m_gap >= 0) {
            const int y = std::clamp(c->gapY(c->m_gap), 1, std::max(1, height() - 2));
            p.setRenderHint(QPainter::Antialiasing);
            p.setPen(QPen(accent, 3, Qt::SolidLine, Qt::FlatCap));
            p.drawLine(QPointF(0, y), QPointF(width(), y));
            // A small arrow at the left, pointing in.
            p.setPen(Qt::NoPen);
            p.setBrush(accent);
            p.drawPolygon(QPolygonF({QPointF(0, y - 6), QPointF(8, y), QPointF(0, y + 6)}));
        }
    }

private:
    TrackHeaders *m_column;
};

int TrackHeaders::gapY(int gap) const {
    const QList<MtTrack> ts = m_project->tracks();
    double y = -m_scroll;
    for (int k = 0; k < gap && k < ts.size(); ++k)
        y += ts[k].height;
    return static_cast<int>(std::lround(y));
}

void TrackHeaders::updateGap() {
    // The gap nearest the pointer, as upstream's: past a track's middle
    // is below it.
    const QList<MtTrack> ts = m_project->tracks();
    double y = -m_scroll;
    int gap = 0;
    for (int k = 0; k < ts.size(); ++k) {
        if (m_dragAt.y() > y + ts[k].height / 2.0)
            gap = k + 1;
        y += ts[k].height;
    }
    m_gap = gap;
    if (m_overlay)
        m_overlay->update();
}

void TrackHeaders::beginMove(TrackHeader *h, const QPoint &global) {
    m_moving = h;
    m_dragAt = mapFromGlobal(global);
    m_grabDy = h->mapFromGlobal(global).y();
    if (!m_overlay) {
        m_overlay = new MoveOverlay(this);
        m_edgeScroll = new QTimer(this);
        m_edgeScroll->setInterval(30);
        connect(m_edgeScroll, &QTimer::timeout, this, [this] {
            // Faster the nearer the edge (or past it).
            constexpr int kEdge = 28;
            const int y = m_dragAt.y();
            int dy = 0;
            if (y < kEdge)
                dy = -std::clamp((kEdge - y) / 2, 2, 40);
            else if (y > height() - kEdge)
                dy = std::clamp((y - height() + kEdge) / 2, 2, 40);
            if (dy != 0) {
                Q_EMIT scrollBy(dy);
                updateGap();
            }
        });
    }
    static_cast<MoveOverlay *>(m_overlay)->ghost = h->grab();
    m_overlay->setGeometry(rect());
    m_overlay->show();
    m_overlay->raise();
    m_edgeScroll->start();
    qApp->installEventFilter(this);
    updateGap();
}

void TrackHeaders::dragMove(const QPoint &global) {
    if (!m_moving)
        return;
    m_dragAt = mapFromGlobal(global);
    updateGap();
}

void TrackHeaders::endMove(bool drop) {
    if (!m_moving)
        return;
    qApp->removeEventFilter(this);
    m_edgeScroll->stop();
    m_overlay->hide();
    static_cast<MoveOverlay *>(m_overlay)->ghost = QPixmap();
    const quint64 id = m_moving->trackId();
    const int gap = m_gap;
    m_moving = nullptr;
    m_gap = -1;
    int from = -1;
    const QList<MtTrack> ts = m_project->tracks();
    for (int i = 0; i < ts.size(); ++i)
        if (ts[i].id == id)
            from = i;
    if (!drop || from < 0 || gap < 0)
        return;
    const int to = gap > from ? gap - 1 : gap;
    if (to != from)
        m_project->moveTrack(id, to);
}

bool TrackHeaders::eventFilter(QObject *watched, QEvent *e) {
    // Escape drops a move in progress.
    if (m_moving && (e->type() == QEvent::ShortcutOverride || e->type() == QEvent::KeyPress) &&
        static_cast<QKeyEvent *>(e)->key() == Qt::Key_Escape) {
        // Not a window shortcut's: taken here, then the press drops it.
        e->accept();
        if (e->type() == QEvent::KeyPress)
            endMove(false);
        return true;
    }
    return QWidget::eventFilter(watched, e);
}
// --- end hdr

void TrackHeaders::paintEvent(QPaintEvent *) {
    QPainter p(this);
    p.fillRect(rect(), palette().color(QPalette::Window).darker(103));
    if (!m_project->hasSession())
        return;
    // Under the last track: what a right-click there offers.
    double y = -m_scroll;
    for (const MtTrack &t : m_project->tracks())
        y += t.height;
    if (!m_project->lanes(-1).isEmpty()) {
        // The master's automation row (64 px, as the lanes draw it).
        const QRectF r(0, y, width(), 64);
        p.fillRect(r, palette().color(QPalette::Window).darker(110));
        p.fillRect(QRectF(0, y, 5, 64), palette().color(QPalette::Highlight));
        p.setPen(palette().color(QPalette::WindowText));
        p.drawText(r.adjusted(10, 4, -4, -4), Qt::AlignLeft | Qt::AlignTop, tr("Master automation"));
        y += 64;
    }
    p.setPen(palette().color(QPalette::PlaceholderText));
    p.drawText(QRectF(8, y + 4, width() - 16, 30), Qt::AlignLeft | Qt::AlignTop, tr("Right-click: Add Track / Bus"));
}

void TrackHeaders::contextMenuEvent(QContextMenuEvent *e) {
    QMenu menu(this);
    menu.addAction(tr("Add Track"), this, [this] { m_project->addTrack(false); });
    menu.addAction(tr("Add MIDI Track"), this, [this] { m_project->addMidiTrack(); });
    menu.addAction(tr("Add Bus"), this, [this] { m_project->addTrack(true); });
    menu.exec(e->globalPos());
}
