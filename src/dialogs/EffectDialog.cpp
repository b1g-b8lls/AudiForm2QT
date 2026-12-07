// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.
// The presets row follows AudiForm 2's app/src/fx_windows/mod.rs
// (presets_row, load_preset), © The Audiform2 contributors,
// GPL-3.0-or-later.
#include "dialogs/EffectDialog.h"

#include "MainWindow.h"
#include "widgets/EqGraph.h"

#include <QApplication>
#include <QComboBox>
#include <QDir>
#include <QFile>
#include <QFileDialog>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QInputDialog>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QMenu>
#include <QMessageBox>
#include <QPushButton>
#include <QScrollArea>
#include <QScreen>
#include <QStandardPaths>
#include <QTimer>
#include <QVBoxLayout>
#include <cmath>

#include "Project.h"
#include "Session.h"
#include "fx/FxFaces.h"
#include "fx/FxModel.h"

namespace {
QString qs(const rust::String &s) { return QString::fromUtf8(s.data(), static_cast<qsizetype>(s.size())); }
rust::Str rs(const QByteArray &b) { return rust::Str(b.constData(), static_cast<size_t>(b.size())); }

// Where your presets of effect `id` live (upstream's effect-presets).
QString presetsDir(const QString &id) {
    QString safe;
    for (QChar ch : id)
        safe += (ch.isLetterOrNumber() && ch.unicode() < 128) || ch == '.' || ch == '-' ? ch : QChar('_');
    return QStandardPaths::writableLocation(QStandardPaths::AppDataLocation) + "/effect-presets/" + safe;
}

constexpr int kDefaultItem = 0;
} // namespace

QHash<QString, QList<float>> &EffectDialog::remembered() {
    static QHash<QString, QList<float>> values;
    return values;
}

EffectDialog::EffectDialog(Session *session, const QString &effect, QWidget *parent)
    : QDialog(parent), m_session(session), m_effect(effect) {
    build(remembered().value(effect));
}

EffectDialog::EffectDialog(Session *session, Project *project, int kind, quint64 id, int index, QWidget *parent)
    : QDialog(parent), m_session(session), m_project(project), m_slot(true), m_kind(kind), m_index(index), m_id(id) {
    QList<float> start;
    const rust::Vec<af2::SlotInfo> slots = session->editor().rack_slots(static_cast<uint8_t>(kind), id);
    if (index >= 0 && static_cast<size_t>(index) < slots.size()) {
        m_effect = qs(slots[index].effect);
        for (float v : slots[index].values)
            start << v;
        m_data = qs(session->editor().rack_slot_data(static_cast<uint8_t>(kind), id, static_cast<uint32_t>(index)));
    }
    build(start);
}

QList<float> EffectDialog::values() const { return m_model->values(); }

void EffectDialog::setValues(const QList<float> &v) {
    if (v.size() == m_model->values().size())
        m_model->setAll(v);
}

void EffectDialog::build(const QList<float> &start) {
    const QByteArray idb = m_effect.toUtf8();
    setWindowTitle(qs(af2::fx_name(rs(idb))));
    m_model = new FxModel(m_effect, this);
    if (start.size() == m_model->values().size())
        m_model->setAll(start);
    // Where it runs.
    if (m_slot && m_kind != 3) {
        m_model->rate = static_cast<int>(m_session->editor().mt_rate());
        m_model->tempo = m_session->editor().mt_tempo().bpm;
        m_model->spatial = !qs(m_session->editor().mt_space().layout).isEmpty();
    } else {
        m_model->rate = m_session->isLoaded() ? m_session->rate() : 48000;
        m_model->spatial = m_session->isLoaded() && m_session->channels() > 2;
    }
    m_model->playing = m_session->isPlaying();
    connect(m_session, &Session::playingChanged, m_model, [this](bool on) { m_model->playing = on; });
    if (m_slot) {
        m_model->setHasLevels(m_kind != 3);
        connect(m_session, &Session::rackLevels, m_model, [this](const QList<float> &peaks) {
            if (m_kind != 0 || !m_project)
                return;
            const QList<MtTrack> tracks = m_project->tracks();
            for (int i = 0; i < tracks.size(); ++i)
                if (tracks[i].id == m_id)
                    m_model->setLevels(peaks.value(2 * i), peaks.value(2 * i + 1));
        });
        connect(m_session, &Session::levels, m_model, [this](float l, float r) {
            if (m_kind == 1 || (m_kind == 3 && m_session->isPlaying()))
                m_model->setLevels(std::max(l, r), std::max(l, r));
        });
    }
    connect(m_model, &FxModel::edited, this, &EffectDialog::changed);
    // What faces ask for: files, another effect; what plays now.
    m_model->setData(m_data);
    connect(m_model, &FxModel::loadRequested, this, &EffectDialog::loadFile);
    connect(m_model, &FxModel::clearRequested, this, [this](int which) {
        const QByteArray p = m_data.toUtf8();
        m_model->setLoadError({});
        setData(which == 2 ? QString() : qs(af2::fx_data_clear(rs(p), static_cast<uint8_t>(which))));
    });
    connect(m_model, &FxModel::effectRequested, this,
            [this](const QString &id, const QList<QPair<QString, double>> &carry) {
                // Not from inside the face that asked: it goes with the rebuild.
                QTimer::singleShot(0, this, [this, id, carry] { switchEffect(id, carry); });
            });
    m_model->spectrum = [this] {
        const rust::Vec<float> v = m_session->editor().spectrum_now(4096);
        return QList<float>(v.begin(), v.end());
    };
    m_model->tubeMeter = [this] {
        // A rack's Tube Master gets a meter of its own; Apply's preview
        // plays through the shared one.
        const uint32_t idx = m_slot ? m_session->editor().rack_claim_tube_meter(
                                          static_cast<uint8_t>(m_kind), m_id, static_cast<uint32_t>(m_index))
                                    : 0;
        const af2::TubeMeterInfo t = af2::tube_meter(idx);
        FxTubeReading r;
        r.channels = static_cast<int>(t.channels);
        r.passed = t.passed;
        r.ms = t.ms;
        r.inputDb = QList<float>(t.input_db.begin(), t.input_db.end());
        r.grDb = QList<float>(t.gr_db.begin(), t.gr_db.end());
        r.lufs = t.lufs;
        r.peakDb = t.peak_db;
        return r;
    };

    auto *v = new QVBoxLayout(this);
    v->setSpacing(6);

    // Presets: Default, the effect's own, yours; previous, next; Save….
    auto *presetRow = new QHBoxLayout;
    presetRow->setSpacing(4);
    auto *pl = new QLabel(tr("Preset"), this);
    pl->setObjectName("Hint");
    presetRow->addWidget(pl);
    m_presets = new QComboBox(this);
    m_presets->setObjectName("EffectPresets");
    m_presets->setMinimumWidth(210);
    m_presets->setContextMenuPolicy(Qt::CustomContextMenu);
    presetRow->addWidget(m_presets, 1);
    auto *prev = new QPushButton(QStringLiteral("◀"), this);
    auto *next = new QPushButton(QStringLiteral("▶"), this);
    prev->setToolTip(tr("Previous preset"));
    next->setToolTip(tr("Next preset"));
    auto *save = new QPushButton(tr("Save…"), this);
    save->setObjectName("EffectSavePreset");
    save->setToolTip(tr("Save these settings as a preset of this effect"));
    for (QPushButton *b : {prev, next})
        b->setFixedWidth(28);
    presetRow->addWidget(prev);
    presetRow->addWidget(next);
    presetRow->addWidget(save);
    v->addLayout(presetRow);
    fillPresets();
    connect(m_presets, &QComboBox::activated, this, &EffectDialog::pickPreset);
    auto step = [this](int d) {
        // The items that load (the separator is not one).
        QList<int> items;
        for (int i = 0; i < m_presets->count(); ++i)
            if (!m_presets->itemData(i).isNull())
                items << i;
        if (items.isEmpty())
            return;
        const int at = items.indexOf(m_presets->currentIndex());
        const int n = static_cast<int>(items.size());
        const int to = at < 0 ? (d > 0 ? 0 : n - 1) : (at + d + n) % n;
        pickPreset(items[to]);
    };
    connect(prev, &QPushButton::clicked, this, [step] { step(-1); });
    connect(next, &QPushButton::clicked, this, [step] { step(1); });
    connect(save, &QPushButton::clicked, this, &EffectDialog::savePreset);
    connect(m_presets, &QWidget::customContextMenuRequested, this, [this](const QPoint &pos) {
        const QStringList saved = savedPresets();
        if (saved.isEmpty())
            return;
        QMenu menu(this);
        for (const QString &n : saved)
            menu.addAction(tr("Delete “%1”").arg(n), this, [this, n] {
                QFile::remove(presetsDir(m_effect) + '/' + n + ".json");
                if (m_loadedName == n)
                    m_loadedName.clear();
                fillPresets();
            });
        menu.exec(m_presets->mapToGlobal(pos));
    });

    // The face: its own, or the dial columns.
    auto *scroll = new QScrollArea(this);
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    auto *inner = new QWidget(scroll);
    auto *iv = new QVBoxLayout(inner);
    iv->setContentsMargins(0, 4, 0, 0);
    QWidget *face = Fx::buildFace(m_model, inner);

    // The response curve (Parametric EQ with its band nodes; the filters), over the dial columns.
    {
        std::vector<float> vals(m_model->values().begin(), m_model->values().end());
        const double probe = 1000.0;
        if (!af2::fx_response(rs(idb), rust::Slice<const float>(vals.data(), vals.size()), 48000,
                              rust::Slice<const double>(&probe, 1))
                 .empty() &&
            face->objectName() == QLatin1String("FxColumns")) {
            m_graph = new EqGraph(
                m_effect, m_model->rate, [this] { return m_model->values(); },
                [this](int k, float x, bool final) { m_model->setAt(k, x, final); }, this);
            v->addWidget(m_graph);
        }
    }

    iv->addWidget(face);

    // Effects that play a file: the Amp Model's capture and cabinet, the
    // Convolution Reverb's impulse response.
    const uint8_t fileKind = af2::fx_data_kind(rs(idb));
    if (fileKind) {
        auto *box = new QGroupBox(fileKind == 1 ? tr("Capture and cabinet") : tr("Impulse response"), inner);
        auto *bv = new QVBoxLayout(box);
        m_fileLabel = new QLabel(box);
        m_fileLabel->setObjectName("EffectFile");
        m_fileLabel->setWordWrap(true);
        bv->addWidget(m_fileLabel);
        auto *row = new QHBoxLayout;
        auto button = [&](const QString &text, std::function<void()> f) {
            auto *b = new QPushButton(text, box);
            connect(b, &QPushButton::clicked, this, std::move(f));
            row->addWidget(b);
        };
        if (fileKind == 1) {
            button(tr("Load Capture…"), [this] { loadFile(0); });
            button(tr("Load Cabinet…"), [this] { loadFile(1); });
            button(tr("No Cabinet"), [this] {
                const QByteArray p = m_data.toUtf8();
                setData(qs(af2::fx_data_clear(rs(p), 1)));
            });
        } else {
            button(tr("Load Impulse Response…"), [this] { loadFile(2); });
            button(tr("Built-in Room"), [this] { setData(QString()); });
        }
        row->addStretch();
        bv->addLayout(row);
        iv->addWidget(box);
        setData(m_data);
        // A face with its own file rows (the Amp Model's, the Convolution
        // Reverb's) does without the box.
        m_faceOwnsData = face->property("ownsData").toBool();
        box->setVisible(!m_faceOwnsData);
    }
    iv->addStretch(1);
    scroll->setWidget(inner);
    // The window fits its face (up to most of the screen).
    // The window fits its face (up to most of the screen), and grows when
    // the face does (the Band EQ's 30 bands, a reverb kind's page).
    auto fit = [this, scroll, inner, face] {
        inner->ensurePolished();
        const QSize want =
            inner->sizeHint().expandedTo(inner->minimumSizeHint()).expandedTo(face->minimumSize()) + QSize(4, 4);
        const QRect avail = screen() ? screen()->availableGeometry() : QRect(0, 0, 1600, 1000);
        const QSize min(std::min(want.width(), avail.width() - 80), std::min(want.height(), avail.height() - 220));
        if (min.width() > scroll->minimumWidth() || min.height() > scroll->minimumHeight()) {
            scroll->setMinimumSize(min.expandedTo(scroll->minimumSize()));
            if (isVisible())
                adjustSize();
        }
    };
    fit();
    m_fitFace = fit;
    face->installEventFilter(this);
    m_face = face;
    v->addWidget(scroll, 1);

    auto *buttons = new QHBoxLayout;
    if (!m_slot) {
        auto *preview = new QPushButton(tr("▶ Preview"), this);
        preview->setToolTip(tr("Play the selection (its first 30 seconds) as the effect would make it"));
        connect(preview, &QPushButton::clicked, this, [this] {
            if (m_session->isPlaying())
                m_session->stop();
            else
                m_session->previewEffect(m_effect, m_model->values(), m_data);
        });
        connect(m_session, &Session::playingChanged, preview,
                [preview](bool on) { preview->setText(on ? tr("■ Stop") : tr("▶ Preview")); });
        buttons->addWidget(preview);
    }
    buttons->addStretch(1);
    if (!m_slot) {
        auto *apply = new QPushButton(tr("Apply"), this);
        apply->setObjectName("ApplyEffect");
        apply->setDefault(true);
        apply->setToolTip(tr("Change the selection (the whole file without one)"));
        connect(apply, &QPushButton::clicked, this, [this] {
            remembered().insert(m_effect, m_model->values());
            if (m_session->isPlaying())
                m_session->stop();
            if (m_session->applyEffect(m_effect, m_model->values(), m_data))
                accept();
        });
        buttons->addWidget(apply);
    }
    // ☆: a favorite, on the Favorites bar and menu.
    auto *fav = new QPushButton(this);
    fav->setObjectName("EffectFavorite");
    fav->setCheckable(true);
    fav->setFlat(true);
    for (QWidget *w : QApplication::topLevelWidgets())
        if (auto *mw = qobject_cast<MainWindow *>(w))
            fav->setChecked(mw->favorites().contains(m_effect));
    auto showFav = [fav](bool on) {
        fav->setText(on ? QStringLiteral("★") : QStringLiteral("☆"));
        fav->setToolTip(on ? tr("A favorite: on the Favorites bar and menu (click to remove)") : tr("Add to Favorites"));
    };
    showFav(fav->isChecked());
    connect(fav, &QPushButton::toggled, this, [this, showFav](bool on) {
        showFav(on);
        for (QWidget *w : QApplication::topLevelWidgets())
            if (auto *mw = qobject_cast<MainWindow *>(w))
                mw->setFavorite(m_effect, on);
    });
    buttons->insertWidget(0, fav);
    auto *close = new QPushButton(tr("Close"), this);
    connect(close, &QPushButton::clicked, this, &QDialog::reject);
    buttons->addWidget(close);
    v->addLayout(buttons);
}

bool EffectDialog::eventFilter(QObject *o, QEvent *e) {
    if (o == m_face && e->type() == QEvent::LayoutRequest && m_fitFace)
        QTimer::singleShot(0, this, [this] { m_fitFace(); });
    return QDialog::eventFilter(o, e);
}

// ---------------------------------------------------------------- presets

QStringList EffectDialog::savedPresets() const {
    QStringList out;
    for (const QString &f : QDir(presetsDir(m_effect)).entryList({"*.json"}, QDir::Files, QDir::Name))
        out << QFileInfo(f).completeBaseName();
    return out;
}

void EffectDialog::fillPresets() {
    // Item data: 0 Default, 1 + i the effect's own preset i, a string a
    // saved one; a separator has none.
    m_presets->clear();
    m_presets->addItem(tr("Default"), 0);
    const QByteArray idb = m_effect.toUtf8();
    const rust::Vec<af2::FxPreset> ps = af2::fx_presets(rs(idb));
    for (size_t i = 0; i < ps.size(); ++i)
        m_presets->addItem(qs(ps[i].name), static_cast<int>(i) + 1);
    const QStringList saved = savedPresets();
    if (!saved.isEmpty())
        m_presets->insertSeparator(m_presets->count());
    for (const QString &n : saved) {
        m_presets->addItem(n, n);
        m_presets->setItemData(m_presets->count() - 1, tr("Yours (right-click the list to delete)"), Qt::ToolTipRole);
    }
    syncPresetShown();
}

void EffectDialog::pickPreset(int item) {
    const QVariant d = m_presets->itemData(item);
    if (d.isNull())
        return;
    QList<float> vals;
    QString name = m_presets->itemText(item);
    const QByteArray idb = m_effect.toUtf8();
    const QList<FxCtl> &ctls = m_model->ctls();
    if (d.typeId() == QMetaType::QString) {
        QFile f(presetsDir(m_effect) + '/' + d.toString() + ".json");
        if (!f.open(QIODevice::ReadOnly))
            return;
        const QJsonObject values = QJsonDocument::fromJson(f.readAll()).object().value("values").toObject();
        vals = m_model->values();
        for (int k = 0; k < ctls.size(); ++k)
            if (values.contains(ctls[k].key))
                vals[k] = static_cast<float>(
                    std::clamp(values.value(ctls[k].key).toDouble(), std::min(ctls[k].min, ctls[k].max),
                               std::max(ctls[k].min, ctls[k].max)));
    } else if (d.toInt() == kDefaultItem) {
        for (const FxCtl &c : ctls)
            vals << static_cast<float>(c.def);
    } else {
        const rust::Vec<af2::FxPreset> ps = af2::fx_presets(rs(idb));
        const size_t i = static_cast<size_t>(d.toInt() - 1);
        if (i >= ps.size())
            return;
        for (float x : ps[i].values)
            vals << x;
    }
    if (vals.size() != ctls.size())
        return;
    // Synced to the tempo: it keeps the session's.
    const int sync = m_model->k("sync"), tempo = m_model->k("tempo");
    if (sync >= 0 && tempo >= 0 && vals[sync] >= 0.5f)
        vals[tempo] = static_cast<float>(m_model->tempo > 0 ? m_model->tempo : m_model->values()[tempo]);
    m_loadedName = name;
    m_settingPreset = true;
    if (m_slot && m_kind != 3) {
        m_project->beginLive();
        m_gesture = true;
    }
    m_model->setAll(vals);
    if (m_gesture) {
        m_gesture = false;
        m_project->endGesture(qs(af2::fx_name(rs(m_effect.toUtf8())))); // named after the effect, as upstream's
    }
    m_settingPreset = false;
    m_loadedVals = m_model->values();
    syncPresetShown();
}

void EffectDialog::syncPresetShown() {
    // The shown values: hidden controls don't count.
    auto shown = [this](const QList<float> &v) {
        QList<float> out;
        for (int k = 0; k < v.size() && k < m_model->ctls().size(); ++k)
            out << (m_model->ctls()[k].hidden ? 0.0f : v[k]);
        return out;
    };
    const QList<float> now = shown(m_model->values());
    int at = -1;
    if (!m_loadedName.isEmpty() && shown(m_loadedVals) == now)
        at = m_presets->findText(m_loadedName);
    bool defaults = true;
    for (int k = 0; k < m_model->ctls().size(); ++k) {
        const FxCtl &c = m_model->ctls()[k];
        if (!c.hidden && std::abs(m_model->values()[k] - c.def) > 1e-4 * (1 + std::abs(c.def)))
            defaults = false;
    }
    if (at < 0 && m_loadedName.isEmpty() && defaults)
        at = 0;
    m_presets->setCurrentIndex(at);
    if (at < 0)
        m_presets->setPlaceholderText(!m_loadedName.isEmpty() ? tr("%1 (edited)").arg(m_loadedName) : tr("Custom"));
}

void EffectDialog::savePreset() {
    const QStringList saved = savedPresets();
    bool ok = false;
    QString name = QInputDialog::getText(this, tr("Save Preset"), tr("Save preset as:"), QLineEdit::Normal,
                                         saved.contains(m_loadedName) ? m_loadedName : QString(), &ok);
    for (QChar &ch : name)
        if (QStringLiteral(R"(\/:*?"<>|)").contains(ch))
            ch = '_';
    name = name.trimmed();
    if (!ok || name.isEmpty())
        return;
    QJsonObject values;
    for (int k = 0; k < m_model->ctls().size(); ++k)
        values.insert(m_model->ctls()[k].key, m_model->values()[k]);
    QDir().mkpath(presetsDir(m_effect));
    QFile f(presetsDir(m_effect) + '/' + name + ".json");
    if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate))
        return;
    f.write(QJsonDocument(QJsonObject{{"effect", m_effect}, {"values", values}}).toJson());
    f.close();
    m_loadedName = name;
    m_loadedVals = m_model->values();
    fillPresets();
}

// ---------------------------------------------------------------- changes

void EffectDialog::changed(int, bool final) {
    if (m_graph)
        m_graph->update();
    if (!m_settingPreset)
        syncPresetShown();
    if (!m_slot) {
        remembered().insert(m_effect, m_model->values());
        return;
    }
    // Slot mode: to the rack (and the playing mix) now; a gesture is one
    // undo step for a session rack.
    const bool session = m_kind != 3;
    if (session && !m_gesture) {
        m_project->beginLive();
        m_gesture = true;
    }
    rust::Vec<float> vals;
    for (float x : m_model->values())
        vals.push_back(x);
    m_session->editor().rack_set_values(static_cast<uint8_t>(m_kind), m_id, static_cast<uint32_t>(m_index),
                                        rust::Slice<const float>(vals.data(), vals.size()));
    if (session)
        m_project->notifyLive();
    else
        m_session->fileRackEdited();
    if (final && m_gesture && !m_settingPreset) {
        m_gesture = false;
        m_project->endGesture(qs(af2::fx_name(rs(m_effect.toUtf8()))));
    }
}

void EffectDialog::setData(const QString &data) {
    const bool changed = data != m_data;
    m_data = data;
    if (m_model)
        m_model->setData(data);
    if (m_fileLabel) {
        const QByteArray id = m_effect.toUtf8(), d = m_data.toUtf8();
        const QString text = qs(af2::fx_data_summary(rs(id), rs(d)));
        m_fileLabel->setText(text.isEmpty() ? tr("Nothing loaded.") : text);
    }
    if (changed && m_slot) {
        const QByteArray d = m_data.toUtf8();
        if (m_session->editor().rack_set_slot_data(static_cast<uint8_t>(m_kind), m_id, static_cast<uint32_t>(m_index),
                                                   rs(d)) &&
            m_project && m_kind != 3)
            m_project->notifyEdited();
        else if (m_kind == 3)
            Q_EMIT m_session->fileRackChanged();
    }
}

bool EffectDialog::loadFilePath(int which, const QString &path, QString *error) {
    try {
        const QByteArray prev = m_data.toUtf8(), p = path.toUtf8();
        setData(qs(af2::fx_data_load(rs(prev), static_cast<uint8_t>(which), rs(p))));
        if (m_model)
            m_model->setLoadError({});
        return true;
    } catch (const rust::Error &e) {
        const QString why = QString::fromUtf8(e.what());
        if (m_model)
            m_model->setLoadError(which == 0 ? tr("That capture did not load: %1").arg(why)
                                  : which == 1 ? tr("That cabinet did not load: %1").arg(why)
                                               : why);
        if (error)
            *error = why;
        return false;
    }
}

void EffectDialog::loadFile(int which) {
    const QString filter = which == 0 ? tr("Neural amp captures (*.nam)")
                                      : tr("Audio files (*.wav *.flac *.aif *.aiff *.mp3 *.ogg *.m4a)");
    const QString path = QFileDialog::getOpenFileName(
        this, which == 0 ? tr("Load Capture") : tr("Load Impulse Response"), QString(), filter);
    if (path.isEmpty())
        return;
    QString error;
    // A face with its own file rows shows why; otherwise a message.
    if (!loadFilePath(which, path, &error) && !m_faceOwnsData)
        QMessageBox::warning(this, windowTitle(), error);
}

void EffectDialog::switchEffect(const QString &id, const QList<QPair<QString, double>> &carry) {
    const QList<float> vals = FxModel::valuesFor(id, carry);
    if (m_slot) {
        // The slot becomes the other effect (its data, power and row
        // kept), one undo step; the mix is rebuilt.
        if (m_gesture) {
            m_gesture = false;
            m_project->endGesture(qs(af2::fx_name(rs(m_effect.toUtf8()))));
        }
        const QByteArray b = id.toUtf8();
        std::vector<float> v(vals.begin(), vals.end());
        if (!m_session->editor().rack_set_effect(static_cast<uint8_t>(m_kind), m_id, static_cast<uint32_t>(m_index),
                                                 rs(b), rust::Slice<const float>(v.data(), v.size())))
            return;
        if (m_kind == 3)
            m_session->fileRackEdited();
        else
            m_project->notifyEdited();
    }
    // The window becomes the other effect's, where it stands.
    m_effect = id;
    delete layout();
    for (QObject *o : children())
        if (o->isWidgetType() || o == m_model)
            delete o;
    m_model = nullptr;
    m_graph = nullptr;
    m_fileLabel = nullptr;
    m_presets = nullptr;
    m_face = nullptr;
    m_fitFace = {};
    m_faceOwnsData = false;
    m_loadedName.clear();
    m_loadedVals.clear();
    build(vals);
    if (!m_slot)
        remembered().insert(m_effect, vals);
    adjustSize();
}
