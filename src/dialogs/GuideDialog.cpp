// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.
// Adapted from AudiForm 2's app/src/guide.rs (window, tour, theme_pick,
// guide, topic_text), © The Audiform2 contributors, GPL-3.0-or-later.
#include "GuideDialog.h"

#include <QCheckBox>
#include <QCloseEvent>
#include <QComboBox>
#include <QCoreApplication>
#include <QElapsedTimer>
#include <QHBoxLayout>
#include <QLabel>
#include <QListWidget>
#include <QMainWindow>
#include <QPainter>
#include <QPushButton>
#include <QScrollArea>
#include <QSettings>
#include <QStandardItemModel>
#include <QStatusBar>
#include <QTimer>
#include <QVBoxLayout>

#include <cmath>
#include <functional>
#include <QMouseEvent>

#include "GuideScenes.h"
#include "Theme.h"
#include "rust/cxx.h"
#include "af2_bridge_cxx/lib.h"

namespace {
QPointer<GuideDialog> g_open;

QString qs(const rust::String &s) { return QString::fromUtf8(s.data(), static_cast<qsizetype>(s.size())); }

// Upstream's English, in the interface's language (src/Translator).
QString T(const QString &english) {
    const QByteArray b = english.toUtf8();
    return QCoreApplication::translate("GuideDialog", b.constData());
}

GuideDialog::Topic topic(const af2::GuideTopic &t) {
    GuideDialog::Topic out{qs(t.title), qs(t.scene), qs(t.intro), {}};
    for (const rust::String &s : t.steps)
        out.steps << qs(s);
    return out;
}

double luminance(const QColor &c) {
    auto ch = [](double v) { return v <= 0.03928 ? v / 12.92 : std::pow((v + 0.055) / 1.055, 2.4); };
    return 0.2126 * ch(c.redF()) + 0.7152 * ch(c.greenF()) + 0.0722 * ch(c.blueF());
}

double contrast(const QColor &a, const QColor &b) {
    double x = luminance(a), y = luminance(b);
    if (x < y)
        std::swap(x, y);
    return (x + 0.05) / (y + 0.05);
}

// The steps' colour: dim, but no dimmer than reads on the window.
QColor stepColor(const GuideScenes::Colors &th) {
    for (const QColor &c : {th.textDim, th.text})
        if (contrast(c, th.panel) >= 4.5 && contrast(c, th.panelRaised) >= 4.5)
            return c;
    return th.text;
}

// A step's number in an accent-tinted circle.
class StepNumber : public QWidget {
public:
    StepNumber(int n, QWidget *parent) : QWidget(parent), m_n(n) { setFixedSize(20, 18); }

protected:
    void paintEvent(QPaintEvent *) override {
        const GuideScenes::Colors th = GuideScenes::Colors::current();
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        QColor wash = th.accent;
        wash.setAlpha(60);
        p.setPen(Qt::NoPen);
        p.setBrush(wash);
        p.drawEllipse(QRectF(rect()).center(), 8, 8);
        QFont f = font();
        f.setPixelSize(11);
        p.setFont(f);
        p.setPen(th.accent);
        p.drawText(rect(), Qt::AlignCenter, QString::number(m_n));
    }

private:
    int m_n;
};

// The tour's page dots: one per page, the current one lit; a click goes there.
class PageDots : public QWidget {
public:
    PageDots(int n, int current, std::function<void(int)> go, QWidget *parent)
        : QWidget(parent), m_n(n), m_k(current), m_go(std::move(go)) {
        setObjectName("GuideDots");
        setFixedSize(12 * n, 12);
        setCursor(Qt::PointingHandCursor);
    }

protected:
    void paintEvent(QPaintEvent *) override {
        const GuideScenes::Colors th = GuideScenes::Colors::current();
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        p.setPen(Qt::NoPen);
        for (int j = 0; j < m_n; ++j) {
            QColor c = j == m_k ? th.accent : th.textDim;
            if (j != m_k)
                c.setAlpha(120);
            p.setBrush(c);
            p.drawEllipse(QPointF(j * 12 + 6, 6), j == m_k ? 4.0 : 3.0, j == m_k ? 4.0 : 3.0);
        }
    }
    void mousePressEvent(QMouseEvent *e) override {
        const int j = static_cast<int>(e->position().x()) / 12;
        if (j >= 0 && j < m_n && m_go)
            m_go(j);
    }

private:
    int m_n, m_k;
    std::function<void(int)> m_go;
};
} // namespace

// A page's moving picture (GuideScenes), 200 points high.
class GuidePicture : public QWidget {
public:
    explicit GuidePicture(QWidget *parent) : QWidget(parent) {
        setObjectName("GuidePicture");
        setFixedHeight(200);
        setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
        m_clock.start();
        m_tick.setInterval(33);
        connect(&m_tick, &QTimer::timeout, this, qOverload<>(&QWidget::update));
        connect(Theme::instance(), &Theme::changed, this, [this] { wake(); });
    }
    void setScene(const QString &s) {
        m_scene = s;
        update();
    }
    QString scene() const { return m_scene; }

protected:
    void showEvent(QShowEvent *e) override {
        wake();
        QWidget::showEvent(e);
    }
    void hideEvent(QHideEvent *e) override {
        m_tick.stop();
        QWidget::hideEvent(e);
    }
    void paintEvent(QPaintEvent *) override {
        const GuideScenes::Colors th = GuideScenes::Colors::current();
        QPainter p(this);
        // Time runs at the theme's motion (0 holds a still frame).
        const double t = m_clock.elapsed() / 1000.0 * std::max(0.0, th.motion);
        GuideScenes::draw(p, QRectF(rect()), m_scene, th, t);
    }

private:
    // Moves only while shown, and only on a theme that moves.
    void wake() {
        if (isVisible() && GuideScenes::Colors::current().motion > 0)
            m_tick.start();
        else
            m_tick.stop();
        update();
    }
    QString m_scene;
    QElapsedTimer m_clock;
    QTimer m_tick;
};

GuideDialog::GuideDialog(QWidget *parent) : QDialog(parent) {
    setObjectName("GuideDialog");
    setAttribute(Qt::WA_DeleteOnClose);
    setModal(false);
    for (const af2::GuideTopic &t : af2::guide_tour())
        m_tourPages << topic(t);
    for (const af2::GuideSection &s : af2::guide_sections()) {
        Section sec{qs(s.title), {}};
        for (const af2::GuideTopic &t : s.topics)
            sec.topics << topic(t);
        m_sections << sec;
    }
    auto *v = new QVBoxLayout(this);
    v->setContentsMargins(12, 12, 12, 12);
}

GuideDialog *GuideDialog::current() { return g_open; }

bool GuideDialog::tourDue() { return !QSettings().value(QStringLiteral("guide/seen"), false).toBool(); }

void GuideDialog::showGuide(QWidget *parent) {
    if (!g_open)
        g_open = new GuideDialog(parent);
    g_open->showTopics();
    g_open->show();
    g_open->raise();
    g_open->activateWindow();
}

void GuideDialog::startTour(QWidget *parent) {
    if (!g_open)
        g_open = new GuideDialog(parent);
    g_open->showTour();
    g_open->show();
    g_open->raise();
    g_open->activateWindow();
}

void GuideDialog::clear() {
    // Rebuilt only from queued calls, never from inside the old body's own
    // signals, so it can go at once.
    delete m_body;
    m_body = new QWidget(this);
    layout()->addWidget(m_body);
    m_picture = nullptr;
    m_text = nullptr;
}

void GuideDialog::showTour() {
    m_tour = true;
    m_over = false;
    m_page = 0;
    setWindowTitle(tr("Getting Started"));
    setFixedSize(640, 530);
    buildTour();
}

void GuideDialog::showTopics() {
    m_tour = false;
    setWindowTitle(tr("Getting Started: Guide"));
    setFixedSize(860, 620);
    buildGuide();
}

void GuideDialog::setPage(int k) {
    if (!m_tour || m_tourPages.isEmpty())
        return;
    m_page = std::clamp(k, 0, static_cast<int>(m_tourPages.size()) - 1);
    buildTour();
}

// A topic's title, what it is for and its numbered steps.
void GuideDialog::fillTopic(QVBoxLayout *into, const Topic &tp) {
    const GuideScenes::Colors th = GuideScenes::Colors::current();
    auto *title = new QLabel(T(tp.title));
    title->setObjectName("GuideTitle");
    QFont f = title->font();
    f.setPixelSize(20);
    f.setBold(true);
    title->setFont(f);
    title->setWordWrap(true);
    into->addWidget(title);
    into->addSpacing(2);
    auto *intro = new QLabel(T(tp.intro));
    intro->setObjectName("GuideIntro");
    intro->setWordWrap(true);
    into->addWidget(intro);
    into->addSpacing(6);
    const QColor dim = stepColor(th);
    for (int k = 0; k < tp.steps.size(); ++k) {
        auto *row = new QHBoxLayout;
        row->setSpacing(6);
        row->addWidget(new StepNumber(k + 1, m_body), 0, Qt::AlignTop);
        auto *step = new QLabel(T(tp.steps[k]));
        step->setObjectName("GuideStep");
        step->setWordWrap(true);
        QPalette pal = step->palette();
        pal.setColor(QPalette::WindowText, dim);
        step->setPalette(pal);
        row->addWidget(step, 1);
        into->addLayout(row);
    }
}

// The tour's first page: pick a look now, from the themes Settings >
// Appearance lists (not the secret ones). It takes effect at once.
QWidget *GuideDialog::themePick() {
    auto *box = new QWidget(m_body);
    auto *v = new QVBoxLayout(box);
    v->setContentsMargins(0, 0, 0, 0);
    auto *row = new QHBoxLayout;
    auto *l = new QLabel(tr("Pick a theme:"), box);
    l->setObjectName("GuidePickLabel");
    QFont bf = l->font();
    bf.setBold(true);
    l->setFont(bf);
    row->addWidget(l);
    auto *combo = new QComboBox(box);
    combo->setObjectName("GuideTheme");
    combo->setMinimumWidth(220);
    auto *model = qobject_cast<QStandardItemModel *>(combo->model());
    QString group = QStringLiteral("\x01");
    for (const Theme::Entry &t : Theme::instance()->list()) {
        if (t.group != group) {
            group = t.group;
            if (!group.isEmpty()) {
                // A group's heading, as upstream's list shows it.
                combo->insertSeparator(combo->count());
                combo->addItem(group);
                if (model)
                    if (QStandardItem *it = model->item(combo->count() - 1)) {
                        it->setFlags(it->flags() & ~(Qt::ItemIsSelectable | Qt::ItemIsEnabled));
                        QFont f = combo->font();
                        f.setPointSizeF(f.pointSizeF() * 0.85);
                        it->setFont(f);
                    }
            }
        }
        combo->addItem(t.name, t.name);
    }
    combo->setCurrentIndex(std::max(0, combo->findData(Theme::instance()->current())));
    connect(combo, &QComboBox::activated, this, [combo](int i) {
        const QString name = combo->itemData(i).toString();
        if (!name.isEmpty() && name != Theme::instance()->current())
            Theme::instance()->apply(name);
    });
    row->addWidget(combo);
    row->addStretch(1);
    v->addLayout(row);
    auto *note = new QLabel(tr("You can change it any time in Settings > Appearance."), box);
    note->setObjectName("Hint");
    QFont nf = note->font();
    nf.setPointSizeF(nf.pointSizeF() * 0.85);
    note->setFont(nf);
    QPalette pal = note->palette();
    pal.setColor(QPalette::WindowText, GuideScenes::Colors::current().textDim);
    note->setPalette(pal);
    v->addWidget(note);
    return box;
}

void GuideDialog::buildTour() {
    clear();
    const int n = static_cast<int>(m_tourPages.size());
    if (n == 0)
        return;
    const int k = std::min(m_page, n - 1);
    const Topic &page = m_tourPages[k];
    auto *v = new QVBoxLayout(m_body);
    v->setContentsMargins(0, 0, 0, 0);
    v->setSpacing(0);
    m_picture = new GuidePicture(m_body);
    m_picture->setScene(page.scene);
    v->addWidget(m_picture);
    v->addSpacing(8);
    m_text = new QVBoxLayout;
    m_text->setSpacing(4);
    fillTopic(m_text, page);
    v->addLayout(m_text);
    if (k == 0) {
        v->addSpacing(6);
        v->addWidget(themePick());
    }
    v->addStretch(1);
    // Skip, the page dots, Back and Next at the bottom.
    auto *row = new QHBoxLayout;
    auto *skip = new QPushButton(tr("Skip"), m_body);
    skip->setObjectName("GuideSkip");
    skip->setToolTip(tr("Close the tour. It stays in Help > Getting Started."));
    skip->setAutoDefault(false);
    connect(skip, &QPushButton::clicked, this, [this] { tourOver(true); });
    row->addWidget(skip);
    row->addStretch(1);
    row->addWidget(new PageDots(n, k, [this](int j) { QTimer::singleShot(0, this, [this, j] { setPage(j); }); }, m_body));
    row->addSpacing(12);
    auto *back = new QPushButton(tr("Back"), m_body);
    back->setObjectName("GuideBack");
    back->setEnabled(k > 0);
    back->setAutoDefault(false);
    connect(back, &QPushButton::clicked, this, [this, k] { QTimer::singleShot(0, this, [this, k] { setPage(k - 1); }); });
    row->addWidget(back);
    const bool last = k + 1 == n;
    auto *next = new QPushButton(last ? tr("Done") : tr("Next"), m_body);
    next->setObjectName("GuideNext");
    QFont nf = next->font();
    nf.setBold(true);
    next->setFont(nf);
    next->setMinimumSize(80, 24);
    next->setDefault(true);
    connect(next, &QPushButton::clicked, this, [this, k, last] {
        if (last)
            tourOver(false);
        else
            QTimer::singleShot(0, this, [this, k] { setPage(k + 1); });
    });
    row->addWidget(next);
    v->addLayout(row);
    next->setFocus();
}

void GuideDialog::buildGuide() {
    clear();
    if (m_sections.isEmpty())
        return;
    m_section = std::clamp(m_section, 0, static_cast<int>(m_sections.size()) - 1);
    m_topic = std::clamp(m_topic, 0, static_cast<int>(m_sections[m_section].topics.size()) - 1);
    const GuideScenes::Colors th = GuideScenes::Colors::current();
    auto *h = new QHBoxLayout(m_body);
    h->setContentsMargins(0, 0, 0, 0);
    // The topics, by section.
    auto *left = new QVBoxLayout;
    auto *list = new QListWidget(m_body);
    list->setObjectName("GuideTopics");
    list->setFixedWidth(210);
    list->setFrameShape(QFrame::NoFrame);
    QListWidgetItem *chosen = nullptr;
    for (int s = 0; s < m_sections.size(); ++s) {
        auto *head = new QListWidgetItem(T(m_sections[s].title), list);
        head->setFlags(Qt::NoItemFlags);
        QFont f = list->font();
        f.setBold(true);
        head->setFont(f);
        head->setForeground(th.accent);
        for (int k = 0; k < m_sections[s].topics.size(); ++k) {
            auto *it = new QListWidgetItem(T(m_sections[s].topics[k].title), list);
            it->setData(Qt::UserRole, s);
            it->setData(Qt::UserRole + 1, k);
            if (s == m_section && k == m_topic)
                chosen = it;
        }
    }
    if (chosen)
        list->setCurrentItem(chosen);
    connect(list, &QListWidget::currentItemChanged, this, [this](QListWidgetItem *it) {
        if (it && it->data(Qt::UserRole).isValid())
            pickTopic(it->data(Qt::UserRole).toInt(), it->data(Qt::UserRole + 1).toInt());
    });
    left->addWidget(list, 1);
    left->addSpacing(8);
    auto *tour = new QPushButton(tr("Take the Tour"), m_body);
    tour->setObjectName("GuideTourButton");
    tour->setToolTip(tr("The short tour shown when AudiForm 2 first starts"));
    tour->setAutoDefault(false);
    connect(tour, &QPushButton::clicked, this, [this] { QTimer::singleShot(0, this, [this] { showTour(); }); });
    left->addWidget(tour, 0, Qt::AlignLeft);
    auto *atStart = new QCheckBox(tr("Show the tour at start-up"), m_body);
    atStart->setObjectName("GuideAtStart");
    atStart->setChecked(tourDue());
    connect(atStart, &QCheckBox::toggled, this, [](bool on) { QSettings().setValue(QStringLiteral("guide/seen"), !on); });
    left->addWidget(atStart);
    h->addLayout(left);
    auto *sep = new QFrame(m_body);
    sep->setFrameShape(QFrame::VLine);
    sep->setFrameShadow(QFrame::Sunken);
    h->addWidget(sep);
    auto *right = new QVBoxLayout;
    m_picture = new GuidePicture(m_body);
    right->addWidget(m_picture);
    right->addSpacing(8);
    auto *scroll = new QScrollArea(m_body);
    scroll->setObjectName("GuideText");
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    auto *page = new QWidget(scroll);
    page->setAutoFillBackground(false);
    scroll->viewport()->setAutoFillBackground(false);
    auto *pv = new QVBoxLayout(page);
    pv->setContentsMargins(0, 0, 0, 0);
    m_text = new QVBoxLayout;
    m_text->setSpacing(4);
    pv->addLayout(m_text);
    pv->addStretch(1);
    scroll->setWidget(page);
    right->addWidget(scroll, 1);
    h->addLayout(right, 1);
    pickTopic(m_section, m_topic);
}

void GuideDialog::pickTopic(int section, int topic) {
    m_section = section;
    m_topic = topic;
    if (!m_text || !m_picture)
        return;
    while (QLayoutItem *it = m_text->takeAt(0)) {
        if (QWidget *w = it->widget())
            delete w;
        else if (QLayout *l = it->layout()) {
            while (QLayoutItem *c = l->takeAt(0)) {
                delete c->widget();
                delete c;
            }
        }
        delete it;
    }
    const Topic &tp = m_sections[section].topics[topic];
    m_picture->setScene(tp.scene);
    fillTopic(m_text, tp);
}

// The tour ends (skipped or done): it is not shown at start-up again.
void GuideDialog::tourOver(bool skipped) {
    if (m_over)
        return;
    endTour(skipped);
    close();
}

void GuideDialog::endTour(bool skipped) {
    m_over = true;
    QSettings().setValue(QStringLiteral("guide/seen"), true);
    if (skipped)
        if (auto *w = qobject_cast<QMainWindow *>(parentWidget()))
            w->statusBar()->showMessage(tr("The guide is in Help > Getting Started whenever you want it."), 8000);
}

void GuideDialog::closeEvent(QCloseEvent *e) {
    // Closing the tour's window skips it.
    if (m_tour && !m_over)
        endTour(true);
    QDialog::closeEvent(e);
}
