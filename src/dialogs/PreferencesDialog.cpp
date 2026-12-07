// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.
#include "dialogs/PreferencesDialog.h"

#include "Prefs.h"
#include "Theme.h"
#include "Translator.h"
#include "Session.h"
#include "chrome/Jingles.h" // Start-up: splash screens and jingles
#include "chrome/LiveTheme.h" // --- p2-motion: Live themes' place // --- end p2-motion
#include <QDoubleSpinBox>
#include "rust/cxx.h"
#include "af2_bridge_cxx/lib.h"

#include <QCheckBox>
#include <QMessageBox>
#include <QLineEdit>
#include <QUrl>
#include <QDir>
#include <QDesktopServices>
#include <QRadioButton>
#include <QButtonGroup>
#include <QComboBox>
#include <QFileInfo>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QListWidget>
#include <QPushButton>
#include <QSettings>
#include <QSpinBox>
#include <QStackedWidget>
#include <QStandardPaths>
#include <QVBoxLayout>

namespace {
QString qs(const rust::String &s) { return QString::fromUtf8(s.data(), static_cast<qsizetype>(s.size())); }
rust::String rs(const QString &s) { return rust::String(s.toStdString()); }
struct Utf8 {
    QByteArray b;
    explicit Utf8(const QString &s) : b(s.toUtf8()) {}
    operator rust::Str() const { return rust::Str(b.constData(), static_cast<size_t>(b.size())); }
};

// Defaults as upstream's.
constexpr bool kAutosave = true;
constexpr int kMinutes = 2;
constexpr bool kBackups = true;
constexpr int kKeep = 10;
const int kBuffers[] = {64, 128, 256, 512, 1024, 2048, 4096};

af2::DeviceSetup savedSetup() {
    const QSettings s;
    af2::DeviceSetup d;
    d.output = rs(s.value("prefs/output").toString());
    d.input = rs(s.value("prefs/input").toString());
    d.buffer = s.value("prefs/buffer", 0).toUInt();
    d.rate = s.value("prefs/rate", 0).toUInt();
    d.left = static_cast<uint16_t>(s.value("prefs/left", 0).toUInt());
    d.right = static_cast<uint16_t>(s.value("prefs/right", 1).toUInt());
    return d;
}

void configureMedia(Session *session) {
    const QSettings s;
    const QString cache = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation) + QStringLiteral("/cache");
    session->editor().media_configure(s.value("prefs/copyOnSave", true).toBool(),
                                      Utf8(s.value("prefs/mediaFolder", QStringLiteral("Audio")).toString()), Utf8(cache));
}

void configureAutosave(Session *session) {
    const QSettings s;
    session->editor().autosave_configure(Utf8(PreferencesDialog::autosaveDir()),
                                         s.value("prefs/autosave", kAutosave).toBool(),
                                         s.value("prefs/autosaveMinutes", kMinutes).toUInt(),
                                         s.value("prefs/backups", kBackups).toBool(),
                                         s.value("prefs/backupsKeep", kKeep).toUInt());
}
} // namespace

QString PreferencesDialog::autosaveDir() {
    return QStandardPaths::writableLocation(QStandardPaths::AppDataLocation) + QStringLiteral("/autosave");
}

void PreferencesDialog::applySaved(Session *session) {
    configureAutosave(session);
    configureMedia(session);
    session->editor().set_clip_tails(Prefs::clipTails());
    session->editor().set_crossfade_prefs(Prefs::autoCrossfade(), Prefs::linkCrossfades());
    const af2::DeviceSetup d = savedSetup();
    // The defaults are what the engine opened with already.
    if (!d.output.empty() || !d.input.empty() || d.buffer || d.rate || d.left != 0 || d.right != 1)
        session->setDevices(d);
}

PreferencesDialog::PreferencesDialog(Session *session, QWidget *parent) : QDialog(parent), m_session(session) {
    setWindowTitle(tr("Settings")); // --- shell: upstream 2.5 calls it Settings
    resize(640, 420);
    m_pages = new QListWidget(this);
    m_pages->setObjectName("PreferencesPages");
    m_pages->setMaximumWidth(170);
    m_stack = new QStackedWidget(this);
    auto add = [this](const QString &name, QWidget *page) {
        m_pages->addItem(name);
        m_stack->addWidget(page);
    };
    // Upstream's pages, in its order (those with settings here).
    add(tr("General"), generalPage());
    add(tr("Appearance"), appearancePage());
    add(tr("Audio Devices"), audioPage());
    add(tr("Channel Routing"), routingPage());
    add(tr("Autosave"), autosavePage());
    add(tr("Session Media"), sessionMediaPage());
    add(tr("Multitrack"), multitrackPage());
    add(tr("Clips"), clipsPage());
    add(tr("Audio Separation"), separationPage());
    add(tr("Cache and Files"), filesPage());
    add(tr("Playback and Recording"), playbackPage());
    add(tr("Time Display"), timePage());
    connect(m_pages, &QListWidget::currentRowChanged, m_stack, &QStackedWidget::setCurrentIndex);
    m_pages->setCurrentRow(0);

    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel | QDialogButtonBox::Apply, this);
    connect(buttons, &QDialogButtonBox::accepted, this, [this] {
        if (apply())
            accept();
    });
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    connect(buttons->button(QDialogButtonBox::Apply), &QPushButton::clicked, this, [this] { apply(); });

    auto *h = new QHBoxLayout;
    h->addWidget(m_pages);
    h->addWidget(m_stack, 1);
    auto *v = new QVBoxLayout(this);
    v->addLayout(h, 1);
    v->addWidget(buttons);
    load();
}

QStringList PreferencesDialog::importAf1(QWidget *parent, Session *session, const QString &dir, bool settings, bool plugins) {
    QStringList report;
    if (settings) {
        QSettings s;
        QStringList groups;
        for (const rust::String &line : af2::af1_settings(Utf8(dir))) {
            const QStringList f = qs(line).split('\t');
            if (f.size() < 3)
                continue;
            s.setValue(f[0], f[1] == QLatin1String("true") ? QVariant(true) : f[1] == QLatin1String("false") ? QVariant(false) : QVariant(f[1]));
            if (!groups.contains(f[2]))
                groups << f[2];
        }
        if (!groups.isEmpty()) {
            report << tr("Settings: %1").arg(groups.join(QStringLiteral(", ")));
            applySaved(session);
            Prefs::instance()->notify();
        }
    }
    if (plugins) {
        try {
            const rust::Vec<uint32_t> r = af2::af1_import_plugins(Utf8(dir));
            report << tr("Plug-ins: %n added", nullptr, static_cast<int>(r[0])) + tr(", %n folder(s)", nullptr, static_cast<int>(r[1]));
        } catch (const rust::Error &e) {
            report << QString::fromUtf8(e.what());
        }
    }
    QMessageBox::information(parent, tr("Import from Audiform 1"),
                             report.isEmpty() ? tr("Nothing to bring over.") : report.join(QStringLiteral("\n")));
    return report;
}

void PreferencesDialog::offerAf1Once(QWidget *parent, Session *session) {
    QSettings s;
    if (s.value("af1/asked").toBool())
        return;
    const af2::Af1Found found = af2::af1_find();
    if (!found.found)
        return;
    s.setValue("af1/asked", true);
    if (QMessageBox::question(parent, tr("Audiform 1"),
                              tr("Bring your settings and plug-in scan over from Audiform 1? (Preferences > General can do "
                                 "this later.)")) == QMessageBox::Yes)
        importAf1(parent, session, qs(found.dir), found.settings, found.plugins + found.folders > 0);
}

void PreferencesDialog::showPage(const QString &name) {
    const auto found = m_pages->findItems(name, Qt::MatchExactly);
    if (!found.isEmpty())
        m_pages->setCurrentItem(found.first());
}

QCheckBox *PreferencesDialog::flag(QWidget *parent, const QString &key, bool def, const QString &text) {
    auto *c = new QCheckBox(text, parent);
    c->setObjectName(QStringLiteral("Pref_") + key);
    m_flags.insert(key, {c, def});
    return c;
}

namespace {
QGroupBox *group(QWidget *page, QVBoxLayout *v, const QString &title) {
    auto *g = new QGroupBox(title, page);
    new QVBoxLayout(g);
    v->addWidget(g);
    return g;
}
QLabel *note(QWidget *parent, const QString &text) {
    auto *l = new QLabel(text, parent);
    l->setWordWrap(true);
    QFont f = l->font();
    f.setPointSizeF(f.pointSizeF() * 0.92);
    l->setFont(f);
    return l;
}
} // namespace

QWidget *PreferencesDialog::generalPage() {
    auto *page = new QWidget(this);
    auto *v = new QVBoxLayout(page);
    QGroupBox *g = group(page, v, tr("Start-up"));
    auto *row = new QHBoxLayout;
    row->addWidget(new QLabel(tr("Open in"), g));
    m_startup = new QComboBox(g);
    m_startup->setObjectName("PrefStartup");
    m_startup->addItems({tr("Waveform Editor"), tr("Multitrack Editor")});
    row->addWidget(m_startup);
    row->addStretch();
    static_cast<QVBoxLayout *>(g->layout())->addLayout(row);
    g->layout()->addWidget(note(g, tr("The editor in front when the app starts. Opening a session still brings up the Multitrack.")));
    // --- Splash screens and jingles (src/chrome/Boot, Jingles), as upstream's Start-up group.
    g->layout()->addWidget(flag(g, QStringLiteral("splashes"), true, tr("Play splash screens at start-up")));
    g->layout()->addWidget(note(g, tr("Off: AudiForm 2 opens straight away, whatever the theme.")));
    QCheckBox *jingle = flag(g, QStringLiteral("jingle"), true, tr("Play a jingle with the splash"));
    g->layout()->addWidget(jingle);
    {
        auto *jr = new QHBoxLayout;
        jr->addWidget(new QLabel(tr("Jingle volume"), g));
        auto *db = new QDoubleSpinBox(g);
        db->setObjectName("PrefJingleDb");
        db->setRange(-40.0, 0.0);
        db->setSingleStep(0.5);
        db->setDecimals(1);
        db->setSuffix(tr(" dB"));
        db->setValue(Jingles::jingleDb());
        jr->addWidget(db);
        auto *tryIt = new QPushButton(tr("Play"), g);
        tryIt->setToolTip(tr("Hear the chosen theme's jingle at this volume"));
        connect(tryIt, &QPushButton::clicked, this, [this, db] {
            Jingles::play(m_session->editor(), Jingles::currentName(), Theme::instance()->current(), db->value());
        });
        jr->addWidget(tryIt);
        jr->addStretch();
        connect(jingle, &QCheckBox::toggled, db, &QWidget::setEnabled);
        connect(jingle, &QCheckBox::toggled, tryIt, &QWidget::setEnabled);
        static_cast<QVBoxLayout *>(g->layout())->addLayout(jr);
    }
    g->layout()->addWidget(note(g, tr("Each theme's own short tune, on the output device, as its splash starts. Off: no jingle, ever. Skipping the splash fades it out.")));
    // --- end splash screens and jingles
    QGroupBox *af1 = group(page, v, tr("Audiform 1"));
    const af2::Af1Found found = af2::af1_find();
    if (found.found) {
        af1->layout()->addWidget(note(af1, tr("Found in %1.").arg(qs(found.dir).toHtmlEscaped())));
        auto *b = new QPushButton(tr("Import from Audiform 1…"), af1);
        b->setObjectName("Af1Import");
        const QString dir = qs(found.dir);
        connect(b, &QPushButton::clicked, this, [this, dir] {
            const QStringList report = importAf1(this, m_session, dir, true, true);
            if (!report.isEmpty())
                load(); // show what came over
        });
        af1->layout()->addWidget(b);
    } else {
        af1->layout()->addWidget(note(af1, tr("Audiform 1 isn't installed here (its settings and plug-in scan can be brought over when it is).")));
    }
    v->addStretch();
    return page;
}

QWidget *PreferencesDialog::appearancePage() {
    auto *page = new QWidget(this);
    auto *v = new QVBoxLayout(page);
    // --- shell: Interface Size (upstream's ui_scale), applied at start through QT_SCALE_FACTOR
    {
        QGroupBox *zg = group(page, v, tr("Interface Size"));
        auto *zoom = new QComboBox(zg);
        zoom->setObjectName("PrefInterfaceSize");
        zoom->setMaximumWidth(110);
        for (double z : Prefs::uiScales())
            zoom->addItem(QStringLiteral("%1%").arg(qRound(z * 100)), z);
        zg->layout()->addWidget(zoom);
        zg->layout()->addWidget(note(zg, tr("Makes everything in the window bigger or smaller. Ctrl+Plus, Ctrl+Minus and Ctrl+0 change it too.")));
        zg->layout()->addWidget(note(zg, tr("Takes effect when the app starts again.")));
    }
    // --- end shell
    QGroupBox *g = group(page, v, tr("Theme"));
    m_theme = new QComboBox(g);
    m_theme->setObjectName("PrefTheme");
    for (const Theme::Entry &t : Theme::instance()->list())
        m_theme->addItem(t.group.isEmpty() ? t.name : QStringLiteral("%1 — %2").arg(t.group, t.name), t.name);
    g->layout()->addWidget(m_theme);
    g->layout()->addWidget(note(g, tr("Also in View > Theme, with Save Current Theme As and Import.")));
    g->layout()->addWidget(flag(g, QStringLiteral("customTitleBar"), true,
                                tr("Draw the window's title bar in the theme (every theme but System)")));
    // --- Theme performance (upstream's Settings > Appearance group of that name).
    {
        QGroupBox *pg = group(page, v, tr("Theme performance"));
        pg->layout()->addWidget(note(pg, tr("How much the theme draws, and how the window is drawn.")));
        auto *head = new QLabel(tr("Visual effects"), pg);
        QFont bold = head->font();
        bold.setBold(true);
        head->setFont(bold);
        pg->layout()->addWidget(head);
        auto *visuals = new QButtonGroup(pg);
        visuals->setObjectName("PrefVisuals");
        const char *labels[] = {
            QT_TR_NOOP("Auto: every effect, cut back on its own if this device draws slowly"),
            QT_TR_NOOP("Full: every effect, always"),
            QT_TR_NOOP("Lite: no moving backdrop, glow or scan lines (lightest on slow or battery-powered devices)"),
        };
        for (int k = 0; k < 3; ++k) {
            auto *r = new QRadioButton(tr(labels[k]), pg);
            r->setObjectName(QStringLiteral("PrefVisuals%1").arg(k));
            visuals->addButton(r, k);
            pg->layout()->addWidget(r);
        }
        auto *chose = note(pg, tr("Auto chose Lite for this device."));
        chose->setObjectName("PrefAutoLite");
        pg->layout()->addWidget(chose);
        QCheckBox *motion = flag(pg, QStringLiteral("themeMotion"), true,
                                 tr("Animate theme backgrounds (wind in the trees, moving water and light)"));
        pg->layout()->addWidget(motion);
        auto *fr = new QHBoxLayout;
        auto *frLabel = new QLabel(tr("Theme animation frame rate"), pg);
        fr->addWidget(frLabel);
        auto *fps = new QComboBox(pg);
        fps->setObjectName("PrefAnimFps");
        for (int f : Prefs::animFpsChoices())
            fps->addItem(f == 0 ? tr("Match the screen") : tr("%1 fps").arg(f), f);
        fr->addWidget(fps);
        fr->addStretch();
        static_cast<QVBoxLayout *>(pg->layout())->addLayout(fr);
        connect(motion, &QCheckBox::toggled, fps, &QWidget::setEnabled);
        connect(motion, &QCheckBox::toggled, frLabel, &QWidget::setEnabled);
        pg->layout()->addWidget(note(pg, tr("While nothing else is moving. Lower rates save power; playing, recording and using the app run at full speed.")));
    }
    // --- end theme performance
    // --- p2-motion: Live themes (upstream's Settings > Appearance group of
    // that name): where the sun is worked out for.
    {
        QGroupBox *lg = group(page, v, tr("Live themes"));
        QString where;
        const QPointF zone = LiveTheme::zonePlace(&where);
        where.replace(QLatin1String("your "), QLatin1String("my "));
        auto *placeGroup = new QButtonGroup(lg);
        placeGroup->setObjectName("PrefLivePlace");
        auto *byZone = new QRadioButton(tr("Follow the sun where %1").arg(where), lg);
        auto *byCoords = new QRadioButton(tr("Follow the sun at these coordinates"), lg);
        byZone->setObjectName("PrefLivePlaceZone");
        byCoords->setObjectName("PrefLivePlaceCoords");
        placeGroup->addButton(byZone, 0);
        placeGroup->addButton(byCoords, 1);
        lg->layout()->addWidget(byZone);
        lg->layout()->addWidget(byCoords);
        auto *coords = new QWidget(lg);
        auto *cr = new QHBoxLayout(coords);
        cr->setContentsMargins(0, 0, 0, 0);
        auto degrees = [coords](const char *name, double range) {
            auto *d = new QDoubleSpinBox(coords);
            d->setObjectName(QLatin1String(name));
            d->setRange(-range, range);
            d->setDecimals(2);
            d->setSingleStep(0.05);
            d->setSuffix(QStringLiteral("°"));
            return d;
        };
        QDoubleSpinBox *lat = degrees("PrefLiveLat", 90.0), *lon = degrees("PrefLiveLon", 180.0);
        cr->addWidget(new QLabel(tr("Latitude"), coords));
        cr->addWidget(lat);
        cr->addWidget(new QLabel(tr("Longitude"), coords));
        cr->addWidget(lon);
        cr->addStretch();
        lg->layout()->addWidget(coords);
        auto *hint = note(lg, tr("North and east are positive: Denver is 39.74, -104.99."));
        lg->layout()->addWidget(hint);
        auto *today = note(lg, QString());
        today->setObjectName("PrefLiveToday");
        lg->layout()->addWidget(today);
        // Today's sunrise and sunset at the place shown, as it is edited.
        auto update = [=] {
            const bool custom = byCoords->isChecked();
            coords->setVisible(custom);
            hint->setVisible(custom);
            const QPointF at = custom ? QPointF(lat->value(), lon->value()) : zone;
            today->setText(LiveTheme::todayThere(at) + QLatin1Char(' ') +
                           tr("Mall Pastel '95 Live turns from day to night as the sun goes from 4° up to 9° below the horizon, so dusk and dawn last as long as they do there, on this date. This stays on your computer."));
        };
        // (Coordinates not set yet start from the time zone's place: load.)
        connect(byCoords, &QRadioButton::toggled, this, update);
        connect(lat, &QDoubleSpinBox::valueChanged, this, update);
        connect(lon, &QDoubleSpinBox::valueChanged, this, update);
        update();
    }
    // --- end p2-motion
    // --- Language (upstream's Settings > Appearance > Language): AudiForm
    // 2's own translations, through src/Translator.
    {
        QGroupBox *lg = group(page, v, tr("Language"));
        auto *lang = new QComboBox(lg);
        lang->setObjectName("PrefLanguage");
        auto u = [](const rust::String &t) { return QString::fromUtf8(t.data(), static_cast<qsizetype>(t.size())); };
        const QString sys = u(af2::i18n_system());
        QString sysName = sys;
        for (const af2::LangEntry &l : af2::i18n_languages())
            if (u(l.code) == sys)
                sysName = u(l.name);
        lang->addItem(tr("System (%1)").arg(sysName), QString());
        for (const af2::LangEntry &l : af2::i18n_languages())
            lang->addItem(u(l.name), u(l.code));
        lang->setCurrentIndex(std::max(0, lang->findData(Translator::preference())));
        lg->layout()->addWidget(lang);
        lg->layout()->addWidget(note(lg, tr("AudiForm 2's translations. Takes effect when the app starts again.")));
    }
    // --- end Language
    v->addStretch();
    return page;
}

QWidget *PreferencesDialog::routingPage() {
    auto *page = new QWidget(this);
    auto *v = new QVBoxLayout(page);
    QGroupBox *g = group(page, v, tr("3D Space speakers"));
    m_speakersOut = new QCheckBox(tr("Play each speaker of a 3D session on its own output (when listening on Speakers)"), g);
    m_speakersOut->setObjectName("PrefSpeakersOut");
    g->layout()->addWidget(m_speakersOut);
    auto *grid = new QFormLayout;
    const af2::SpaceInfo space = m_session->editor().mt_space();
    const rust::Vec<int32_t> outs = m_session->editor().speaker_outputs();
    int k = 0;
    for (const af2::SpeakerPos &sp : af2::space_speakers(rust::Str(space.layout.data(), space.layout.size()))) {
        auto *out = new QSpinBox(g);
        out->setRange(1, 64);
        out->setValue(k < static_cast<int>(outs.size()) ? outs[k] + 1 : k + 1);
        grid->addRow(tr("%1 on output:").arg(qs(sp.name)), out);
        m_speakerSpins << out;
        ++k;
    }
    static_cast<QVBoxLayout *>(g->layout())->addLayout(grid);
    g->layout()->addWidget(note(g, space.layout.empty()
                                       ? tr("Open a 3D Space session to route its speakers.")
                                       : tr("The session's %1 speakers. The stereo mix's outputs are on the Audio Devices page.")
                                             .arg(qs(space.layout))));
    v->addStretch();
    return page;
}

QWidget *PreferencesDialog::sessionMediaPage() {
    auto *page = new QWidget(this);
    auto *v = new QVBoxLayout(page);
    QGroupBox *g = group(page, v, tr("Saving sessions"));
    g->layout()->addWidget(new QLabel(tr("New sessions save as:"), g));
    m_storageGroup = new QButtonGroup(g);
    auto *folder = new QRadioButton(tr("Audio in the session's folder (.audfrm)"), g);
    auto *one = new QRadioButton(tr("Everything in one file (.audpack)"), g);
    one->setObjectName("PrefOneFile");
    m_storageGroup->addButton(folder, 0);
    m_storageGroup->addButton(one, 1);
    g->layout()->addWidget(folder);
    g->layout()->addWidget(one);
    QGroupBox *m = group(page, v, tr("Audio from elsewhere (folder sessions)"));
    m->layout()->addWidget(flag(m, "copyOnSave", true, tr("Copy it into the session's audio folder when the session is saved")));
    auto *row = new QHBoxLayout;
    row->addWidget(new QLabel(tr("Audio folder name:"), m));
    m_mediaFolder = new QLineEdit(m);
    m_mediaFolder->setObjectName("PrefMediaFolder");
    row->addWidget(m_mediaFolder);
    static_cast<QVBoxLayout *>(m->layout())->addLayout(row);
    m->layout()->addWidget(note(m, tr("Audio with no file of its own yet (a recording, a new or generated file) is always written "
                                      "there when the session is saved. File > Collect Session Media copies in everything "
                                      "the session uses.")));
    v->addStretch();
    return page;
}

QWidget *PreferencesDialog::multitrackPage() {
    auto *page = new QWidget(this);
    auto *v = new QVBoxLayout(page);
    QGroupBox *solo = group(page, v, tr("Solo"));
    solo->layout()->addWidget(flag(solo, "exclusiveSolo", false, tr("Exclusive solo: soloing a track or bus un-solos the others")));
    solo->layout()->addWidget(note(solo, tr("Ctrl+click on S always solos that track only.")));
    QGroupBox *fx = group(page, v, tr("Clip effects"));
    fx->layout()->addWidget(flag(fx, "clipTails", true, tr("Clip effects ring past the clip: a reverb or echo in a clip's own rack carries on after it ends")));
    fx->layout()->addWidget(note(fx, tr("Off, a clip's effects stop at its end, so the clip's fade-out also fades them.")));
    v->addStretch();
    return page;
}

QWidget *PreferencesDialog::clipsPage() {
    auto *page = new QWidget(this);
    auto *v = new QVBoxLayout(page);
    QGroupBox *g = group(page, v, tr("Overlapping clips"));
    g->layout()->addWidget(flag(g, "autoCrossfade", true, tr("Automatic crossfades: clips moved or trimmed to overlap crossfade across the overlap")));
    g->layout()->addWidget(flag(g, "linkCrossfades", true, tr("Link crossfades: bending one half of a crossfade bends the other the opposite way")));
    v->addStretch();
    return page;
}

QWidget *PreferencesDialog::playbackPage() {
    auto *page = new QWidget(this);
    auto *v = new QVBoxLayout(page);
    QGroupBox *stop = group(page, v, tr("Stop (Space while playing)"));
    m_stopGroup = new QButtonGroup(stop);
    auto *leave = new QRadioButton(tr("Leaves the playhead where playback reached"), stop);
    auto *back = new QRadioButton(tr("Returns to where playback started"), stop);
    back->setObjectName("PrefReturnOnStop");
    m_stopGroup->addButton(leave, 0);
    m_stopGroup->addButton(back, 1);
    stop->layout()->addWidget(leave);
    stop->layout()->addWidget(back);
    QGroupBox *play = group(page, v, tr("While playing"));
    play->layout()->addWidget(flag(play, "followPlayhead", true, tr("Follow the playhead: the view scrolls along when it reaches the edge")));
    play->layout()->addWidget(flag(play, "stopAtSelectionEnd", true, tr("Stop at the end of the selection when playback starts inside it")));
    QGroupBox *mouse = group(page, v, tr("Beside the mouse (Waveform editor)"));
    mouse->layout()->addWidget(flag(mouse, "hoverTime", true, tr("The time under the mouse, as the clock shows time")));
    mouse->layout()->addWidget(flag(mouse, "hoverFreq", true, tr("Over the spectrum, the frequency under the mouse")));
    v->addStretch();
    return page;
}

QWidget *PreferencesDialog::timePage() {
    auto *page = new QWidget(this);
    auto *v = new QVBoxLayout(page);
    QGroupBox *g = group(page, v, tr("Time format"));
    m_timeGroup = new QButtonGroup(g);
    for (int f = Prefs::MinSec; f <= Prefs::Timecode; ++f) {
        auto *r = new QRadioButton(Prefs::formatName(static_cast<Prefs::TimeFormat>(f)), g);
        r->setObjectName(QStringLiteral("PrefTime%1").arg(f));
        m_timeGroup->addButton(r, f);
        g->layout()->addWidget(r);
    }
    g->layout()->addWidget(note(g, tr("How the clock, the selection and the time beside the mouse show time. Bars and beats "
                                      "follow the session's tempo. Right-click the clock to change it any time.")));
    v->addStretch();
    return page;
}

QWidget *PreferencesDialog::separationPage() {
    auto *page = new QWidget(this);
    auto *v = new QVBoxLayout(page);
    QGroupBox *g = group(page, v, tr("Model folders"));
    const rust::Vec<rust::String> dirs = af2::sep_folders();
    QStringList names = {tr("AudiForm 2"), tr("Audiform")};
    for (size_t i = 0; i < dirs.size(); ++i) {
        auto *l = new QLabel(QStringLiteral("<b>%1:</b> %2").arg(names.value(static_cast<int>(i)), qs(dirs[i]).toHtmlEscaped()), g);
        l->setTextInteractionFlags(Qt::TextSelectableByMouse);
        l->setWordWrap(true);
        g->layout()->addWidget(l);
    }
    g->layout()->addWidget(note(g, tr("Stem separation models and the engine are looked for in these folders, so nothing "
                                      "Audiform downloaded is fetched again.")));
    v->addStretch();
    return page;
}

QWidget *PreferencesDialog::filesPage() {
    auto *page = new QWidget(this);
    auto *v = new QVBoxLayout(page);
    QGroupBox *g = group(page, v, tr("Data folder"));
    const QString data = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
    auto *l = new QLabel(data.toHtmlEscaped(), g);
    l->setTextInteractionFlags(Qt::TextSelectableByMouse);
    l->setWordWrap(true);
    g->layout()->addWidget(l);
    auto *open = new QPushButton(tr("Open Folder"), g);
    connect(open, &QPushButton::clicked, this, [data] {
        QDir().mkpath(data);
        QDesktopServices::openUrl(QUrl::fromLocalFile(data));
    });
    auto *row = new QHBoxLayout;
    row->addWidget(open);
    row->addStretch();
    static_cast<QVBoxLayout *>(g->layout())->addLayout(row);
    g->layout()->addWidget(note(g, tr("Recovery copies, recordings, themes, the plug-in list and separation results with no "
                                      "folder of their own are kept here.")));
    v->addStretch();
    return page;
}

QWidget *PreferencesDialog::autosavePage() {
    auto *page = new QWidget(this);
    auto *v = new QVBoxLayout(page);
    auto *auto_ = new QGroupBox(tr("Autosave"), page);
    auto *af = new QFormLayout(auto_);
    m_autosave = new QCheckBox(tr("Keep recovery copies of sessions with unsaved changes"), auto_);
    m_autosave->setObjectName("PrefAutosave");
    m_minutes = new QSpinBox(auto_);
    m_minutes->setObjectName("PrefAutosaveMinutes");
    m_minutes->setRange(1, 60);
    m_minutes->setSuffix(tr(" min"));
    af->addRow(m_autosave);
    af->addRow(tr("Every:"), m_minutes);
    auto *note = new QLabel(tr("If the app doesn't quit cleanly, the copies are offered at the next start."), auto_);
    note->setWordWrap(true);
    af->addRow(note);
    connect(m_autosave, &QCheckBox::toggled, m_minutes, &QWidget::setEnabled);

    auto *back = new QGroupBox(tr("Backups"), page);
    auto *bf = new QFormLayout(back);
    m_backups = new QCheckBox(tr("Keep backups of session files when saving over them"), back);
    m_backups->setObjectName("PrefBackups");
    m_keep = new QSpinBox(back);
    m_keep->setRange(1, 50);
    m_keep->setObjectName("PrefBackupsKeep");
    bf->addRow(m_backups);
    bf->addRow(tr("Keep the newest:"), m_keep);
    auto *bnote = new QLabel(tr("In a Backups folder beside the session."), back);
    bf->addRow(bnote);
    // --- shell: one-file backups note and Show Backups Folder (upstream 2.5)
    {
        auto *pack = new QLabel(tr("A one-file session's backup holds only its session part, a few KB: its audio stays in the session file, and audio a later save leaves out is kept beside the backups while one still needs it. File > Restore From Backup... opens one as a new session."), back);
        pack->setWordWrap(true);
        bf->addRow(pack);
        const QString session = qs(m_session->editor().mt_session_path());
        const QString dir = session.isEmpty() ? QString() : QFileInfo(session).absolutePath() + QStringLiteral("/Backups");
        auto *show = new QPushButton(tr("Show Backups Folder"), back);
        show->setObjectName("PrefShowBackups");
        const bool has = !dir.isEmpty() && QFileInfo(dir).isDir();
        show->setEnabled(has);
        show->setToolTip(has ? tr("The Backups folder beside the session in front") : tr("The session in front has no backups yet"));
        connect(show, &QPushButton::clicked, this, [dir] { QDesktopServices::openUrl(QUrl::fromLocalFile(dir)); });
        bf->addRow(show);
    }
    // --- end shell
    connect(m_backups, &QCheckBox::toggled, m_keep, &QWidget::setEnabled);

    auto *wave = new QGroupBox(tr("Saving in the Waveform editor"), page);
    auto *wv = new QVBoxLayout(wave);
    wv->addWidget(flag(wave, "askBeforeSave", false, tr("Ask before Save writes over the original audio file")));
    wv->addWidget(new QLabel(tr("Save As and Save Selection As always ask for a name instead."), wave));
    v->addWidget(auto_);
    v->addWidget(wave);
    v->addWidget(back);
    v->addStretch();
    return page;
}

QWidget *PreferencesDialog::audioPage() {
    auto *page = new QWidget(this);
    auto *f = new QFormLayout(page);
    m_driver = new QLabel(page);
    m_output = new QComboBox(page);
    m_output->setObjectName("PrefOutput");
    m_input = new QComboBox(page);
    m_input->setObjectName("PrefInput");
    m_rate = new QComboBox(page);
    m_rate->setObjectName("PrefRate");
    m_buffer = new QComboBox(page);
    m_buffer->setObjectName("PrefBuffer");
    m_left = new QComboBox(page);
    m_left->setObjectName("PrefLeft");
    m_right = new QComboBox(page);
    m_right->setObjectName("PrefRight");
    auto *pair = new QHBoxLayout;
    pair->addWidget(new QLabel(tr("L"), page));
    pair->addWidget(m_left);
    pair->addWidget(new QLabel(tr("R"), page));
    pair->addWidget(m_right);
    pair->addStretch();
    m_deviceStatus = new QLabel(page);
    m_deviceStatus->setObjectName("PrefDeviceStatus");
    m_deviceStatus->setWordWrap(true);
    auto *refresh = new QPushButton(tr("Refresh List"), page);
    connect(refresh, &QPushButton::clicked, this, &PreferencesDialog::fillDevices);
    f->addRow(tr("Driver:"), m_driver);
    f->addRow(tr("Output:"), m_output);
    f->addRow(tr("Input (recording):"), m_input);
    f->addRow(tr("Sample rate:"), m_rate);
    f->addRow(tr("Buffer size:"), m_buffer);
    f->addRow(tr("Stereo mix on outputs:"), pair);
    f->addRow(refresh);
    f->addRow(m_deviceStatus);
    connect(m_output, &QComboBox::currentIndexChanged, this, &PreferencesDialog::fillOutputDetails);
    return page;
}

void PreferencesDialog::fillDevices() {
    const QString keepOut = m_output->currentData().toString(), keepIn = m_input->currentData().toString();
    const af2::DeviceListing l = af2::audio_devices(Utf8(QString()));
    m_driver->setText(qs(l.driver));
    {
        const QSignalBlocker b(m_output);
        m_output->clear();
        const QString def = qs(l.default_out);
        m_output->addItem(def.isEmpty() ? tr("System default") : tr("System default (%1)").arg(def), QString());
        for (size_t i = 0; i < l.outputs.size(); ++i)
            m_output->addItem(tr("%1 (%n out)", nullptr, l.output_channels[i]).arg(qs(l.outputs[i])), qs(l.outputs[i]));
        int k = m_output->findData(keepOut);
        if (k < 0 && !keepOut.isEmpty()) {
            // Chosen before and not here now: kept, for when it comes back.
            m_output->addItem(tr("%1 (not connected)").arg(keepOut), keepOut);
            k = m_output->count() - 1;
        }
        m_output->setCurrentIndex(std::max(0, k));
    }
    m_input->clear();
    const QString defIn = qs(l.default_in);
    m_input->addItem(defIn.isEmpty() ? tr("System default") : tr("System default (%1)").arg(defIn), QString());
    for (const rust::String &n : l.inputs)
        m_input->addItem(qs(n), qs(n));
    int k = m_input->findData(keepIn);
    if (k < 0 && !keepIn.isEmpty()) {
        m_input->addItem(tr("%1 (not connected)").arg(keepIn), keepIn);
        k = m_input->count() - 1;
    }
    m_input->setCurrentIndex(std::max(0, k));
    if (!qs(l.error).isEmpty())
        m_deviceStatus->setText(qs(l.error));
    fillOutputDetails();
}

void PreferencesDialog::fillOutputDetails() {
    // Rates, buffer sizes and channels of the output picked.
    const QString out = m_output->currentData().toString();
    const af2::DeviceListing l = af2::audio_devices(Utf8(out));
    const uint32_t keepRate = m_rate->count() ? m_rate->currentData().toUInt() : savedSetup().rate;
    const uint32_t keepBuf = m_buffer->count() ? m_buffer->currentData().toUInt() : savedSetup().buffer;
    m_rate->clear();
    m_rate->addItem(l.rate ? tr("Device's own (%1 Hz)").arg(l.rate) : tr("Device's own"), 0u);
    for (uint32_t r : l.rates)
        m_rate->addItem(tr("%1 Hz").arg(r), r);
    m_rate->setCurrentIndex(std::max(0, m_rate->findData(keepRate)));
    m_buffer->clear();
    m_buffer->addItem(tr("Driver's choice"), 0u);
    for (int b : kBuffers) {
        if (l.buffer_max && (static_cast<uint32_t>(b) < l.buffer_min || static_cast<uint32_t>(b) > l.buffer_max))
            continue;
        const double ms = 1000.0 * b / std::max<uint32_t>(1, l.rate ? l.rate : 48000);
        m_buffer->addItem(tr("%1 frames (%2 ms)").arg(b).arg(ms, 0, 'f', 1), static_cast<uint32_t>(b));
    }
    m_buffer->setCurrentIndex(std::max(0, m_buffer->findData(keepBuf)));
    int chans = 2;
    for (size_t i = 0; i < l.outputs.size(); ++i)
        if (out.isEmpty() ? qs(l.outputs[i]) == qs(l.default_out) : qs(l.outputs[i]) == out)
            chans = std::max<int>(2, l.output_channels[i]);
    const int keepL = m_left->count() ? m_left->currentIndex() : savedSetup().left;
    const int keepR = m_right->count() ? m_right->currentIndex() : savedSetup().right;
    m_left->clear();
    m_right->clear();
    for (int c = 0; c < chans; ++c) {
        m_left->addItem(QString::number(c + 1));
        m_right->addItem(QString::number(c + 1));
    }
    m_left->setCurrentIndex(std::clamp(keepL, 0, chans - 1));
    m_right->setCurrentIndex(std::clamp(keepR, 0, chans - 1));
}

QStringList PreferencesDialog::pageNames() const {
    QStringList out;
    for (int i = 0; i < m_pages->count(); ++i)
        out << m_pages->item(i)->text();
    return out;
}

void PreferencesDialog::load() {
    const QSettings s;
    for (auto it = m_flags.cbegin(); it != m_flags.cend(); ++it)
        it->first->setChecked(s.value(QStringLiteral("prefs/") + it.key(), it->second).toBool());
    m_startup->setCurrentIndex(Prefs::startInMultitrack() ? 1 : 0);
    m_theme->setCurrentIndex(std::max(0, m_theme->findData(Theme::instance()->current())));
    m_stopGroup->button(Prefs::returnOnStop() ? 1 : 0)->setChecked(true);
    m_timeGroup->button(Prefs::timeFormat())->setChecked(true);
    m_storageGroup->button(s.value("prefs/onefile", false).toBool() ? 1 : 0)->setChecked(true);
    m_speakersOut->setChecked(m_session->editor().speakers_out());
    m_mediaFolder->setText(s.value("prefs/mediaFolder", QStringLiteral("Audio")).toString());
    m_autosave->setChecked(s.value("prefs/autosave", kAutosave).toBool());
    m_minutes->setValue(s.value("prefs/autosaveMinutes", kMinutes).toInt());
    m_minutes->setEnabled(m_autosave->isChecked());
    m_backups->setChecked(s.value("prefs/backups", kBackups).toBool());
    m_keep->setValue(s.value("prefs/backupsKeep", kKeep).toInt());
    m_keep->setEnabled(m_backups->isChecked());
    if (auto *zoom = findChild<QComboBox *>(QStringLiteral("PrefInterfaceSize"))) // --- shell: Interface Size
        zoom->setCurrentIndex(std::max(0, zoom->findData(Prefs::uiScale())));
    if (auto *visuals = findChild<QButtonGroup *>(QStringLiteral("PrefVisuals"))) { // --- theme performance
        visuals->button(Prefs::visualsMode())->setChecked(true);
        findChild<QLabel *>(QStringLiteral("PrefAutoLite"))->setVisible(Prefs::visualsMode() == Prefs::VisualsAuto && Prefs::autoLite());
        auto *fps = findChild<QComboBox *>(QStringLiteral("PrefAnimFps"));
        fps->setCurrentIndex(std::max(0, fps->findData(Prefs::animFps())));
        const bool motion = Prefs::themeMotion();
        fps->setEnabled(motion);
    }
    if (auto *places = findChild<QButtonGroup *>(QStringLiteral("PrefLivePlace"))) { // --- p2-motion: Live themes
        const std::optional<QPointF> at = LiveTheme::place();
        const QPointF shown = at.value_or(LiveTheme::zonePlace());
        findChild<QDoubleSpinBox *>(QStringLiteral("PrefLiveLat"))->setValue(shown.x());
        findChild<QDoubleSpinBox *>(QStringLiteral("PrefLiveLon"))->setValue(shown.y());
        places->button(at ? 1 : 0)->setChecked(true);
    } // --- end p2-motion
    // The device choice as saved: listed first so it's selected.
    const af2::DeviceSetup d = savedSetup();
    m_output->addItem(QString(), qs(d.output));
    m_input->addItem(QString(), qs(d.input));
    fillDevices();
    m_deviceStatus->setText(m_session->deviceDescription());
}

bool PreferencesDialog::apply() {
    QSettings s;
    // Theme performance: what it was, to tell the theme only of a change.
    const bool wasMotion = Prefs::themeMotion();
    const int wasVisuals = Prefs::visualsMode();
    if (auto *fps = findChild<QComboBox *>(QStringLiteral("PrefAnimFps")))
        s.setValue("prefs/animFps", fps->currentData().toInt());
    for (auto it = m_flags.cbegin(); it != m_flags.cend(); ++it)
        s.setValue(QStringLiteral("prefs/") + it.key(), it->first->isChecked());
    s.setValue("prefs/startInMultitrack", m_startup->currentIndex() == 1);
    if (auto *db = findChild<QDoubleSpinBox *>(QStringLiteral("PrefJingleDb"))) // the jingle's level
        s.setValue("prefs/jingleDb", db->value());
    s.setValue("prefs/returnOnStop", m_stopGroup->checkedId() == 1);
    s.setValue("prefs/timeFormat", std::max(0, m_timeGroup->checkedId()));
    s.setValue("prefs/onefile", m_storageGroup->checkedId() == 1);
    s.setValue("prefs/mediaFolder", m_mediaFolder->text().trimmed().isEmpty() ? QStringLiteral("Audio") : m_mediaFolder->text().trimmed());
    configureMedia(m_session);
    if (auto *places = findChild<QButtonGroup *>(QStringLiteral("PrefLivePlace"))) { // --- p2-motion: Live themes
        if (places->checkedId() == 1)
            LiveTheme::setPlace(QPointF(findChild<QDoubleSpinBox *>(QStringLiteral("PrefLiveLat"))->value(),
                                        findChild<QDoubleSpinBox *>(QStringLiteral("PrefLiveLon"))->value()));
        else
            LiveTheme::setPlace(std::nullopt);
    } // --- end p2-motion
    if (auto *lang = findChild<QComboBox *>(QStringLiteral("PrefLanguage"))) // the language
        Translator::setPreference(lang->currentData().toString());
    const QString theme = m_theme->currentData().toString();
    if (!theme.isEmpty() && theme != Theme::instance()->current())
        Theme::instance()->apply(theme);
    m_session->editor().set_clip_tails(Prefs::clipTails());
    m_session->editor().set_crossfade_prefs(Prefs::autoCrossfade(), Prefs::linkCrossfades());
    Prefs::instance()->notify();
    if (auto *visuals = findChild<QButtonGroup *>(QStringLiteral("PrefVisuals"))) { // --- theme performance
        if (visuals->checkedId() >= 0 && visuals->checkedId() != wasVisuals)
            Prefs::setVisualsMode(visuals->checkedId()); // also tells the theme
        else if (Prefs::themeMotion() != wasMotion)
            Theme::instance()->refreshEffects();
    }
    s.setValue("prefs/autosave", m_autosave->isChecked());
    s.setValue("prefs/autosaveMinutes", m_minutes->value());
    s.setValue("prefs/backups", m_backups->isChecked());
    s.setValue("prefs/backupsKeep", m_keep->value());
    if (auto *zoom = findChild<QComboBox *>(QStringLiteral("PrefInterfaceSize"))) // --- shell: Interface Size
        s.setValue("prefs/uiScale", zoom->currentData().toDouble());
    configureAutosave(m_session);

    af2::DeviceSetup d;
    d.output = rs(m_output->currentData().toString());
    d.input = rs(m_input->currentData().toString());
    d.rate = m_rate->currentData().toUInt();
    d.buffer = m_buffer->currentData().toUInt();
    d.left = static_cast<uint16_t>(std::max(0, m_left->currentIndex()));
    d.right = static_cast<uint16_t>(std::max(0, m_right->currentIndex()));
    // Channel Routing: the 3D session's speakers to their outputs.
    {
        std::vector<int32_t> outs;
        for (QSpinBox *sp : std::as_const(m_speakerSpins))
            outs.push_back(sp->value() - 1);
        const rust::Vec<int32_t> was = m_session->editor().speaker_outputs();
        const bool changed = m_speakersOut->isChecked() != m_session->editor().speakers_out() ||
                             !std::equal(outs.begin(), outs.end(), was.begin(), was.end());
        if (changed)
            m_session->editor().set_speaker_outputs(m_speakersOut->isChecked(),
                                                    rust::Slice<const int32_t>(outs.data(), outs.size()));
    }
    const af2::DeviceSetup was = m_session->editor().device_setup();
    const bool changed = qs(d.output) != qs(was.output) || qs(d.input) != qs(was.input) || d.rate != was.rate ||
                         d.buffer != was.buffer || d.left != was.left || d.right != was.right;
    s.setValue("prefs/output", qs(d.output));
    s.setValue("prefs/input", qs(d.input));
    s.setValue("prefs/rate", d.rate);
    s.setValue("prefs/buffer", d.buffer);
    s.setValue("prefs/left", d.left);
    s.setValue("prefs/right", d.right);
    if (!changed)
        return true;
    const bool ok = m_session->setDevices(d);
    QString status = m_session->deviceDescription();
    const QString note = qs(m_session->editor().device_note());
    if (!note.isEmpty())
        status += QStringLiteral("\n") + note;
    m_deviceStatus->setText(status);
    if (!ok)
        showPage(tr("Audio Devices")); // show why
    return ok;
}
