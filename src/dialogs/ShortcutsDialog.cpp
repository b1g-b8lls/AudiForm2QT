// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.
// Adapted from AudiForm 2's app/src/shortcuts_ui.rs.
#include "dialogs/ShortcutsDialog.h"

#include <QAction>
#include <QApplication>
#include <QClipboard>
#include <QComboBox>
#include <QDrag>
#include <QDragEnterEvent>
#include <QDropEvent>
#include <QFontDatabase>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QMimeData>
#include <QMouseEvent>
#include <QPainter>
#include <QPushButton>
#include <QScrollArea>
#include <QScrollBar>
#include <QSet>
#include <QSignalBlocker>
#include <QTimer>
#include <cmath>
#include <functional>
#include <QToolButton>
#include <QVBoxLayout>

#include "MainWindow.h"
#include "Theme.h"

namespace {
const char *kMime = "application/x-af2-command";

QColor accentAlt() {
    const QColor c = Theme::instance()->lookColor("accent_alt");
    return c.isValid() ? c : QColor(0xe0, 0x50, 0x80);
}

// Words that read on a fill: the window's text or its base, whichever reads.
QColor onFill(const QColor &fill) {
    const QPalette pal = QApplication::palette();
    auto lum = [](const QColor &c) {
        auto ch = [](double v) { return v <= 0.03928 ? v / 12.92 : std::pow((v + 0.055) / 1.055, 2.4); };
        return 0.2126 * ch(c.redF()) + 0.7152 * ch(c.greenF()) + 0.0722 * ch(c.blueF());
    };
    auto contrast = [&](const QColor &a, const QColor &b) {
        const double x = lum(a), y = lum(b);
        return (std::max(x, y) + 0.05) / (std::min(x, y) + 0.05);
    };
    for (const QColor &c : {pal.color(QPalette::Window), pal.color(QPalette::WindowText), QColor(Qt::white), QColor(Qt::black)})
        if (contrast(c, fill) >= 4.5)
            return c;
    return contrast(Qt::white, fill) > contrast(Qt::black, fill) ? QColor(Qt::white) : QColor(Qt::black);
}

QColor alpha(QColor c, int a) {
    c.setAlpha(a);
    return c;
}

// A label a command's name is dragged from onto the keyboard.
class DragName : public QLabel {
public:
    DragName(const QString &id, const QString &text, QWidget *parent) : QLabel(text, parent), m_id(id) {
        setToolTip(tr("Drag onto the keyboard to give it that key"));
        setCursor(Qt::OpenHandCursor);
    }

protected:
    void mousePressEvent(QMouseEvent *e) override { m_from = e->pos(); }
    void mouseMoveEvent(QMouseEvent *e) override {
        if (!(e->buttons() & Qt::LeftButton) || (e->pos() - m_from).manhattanLength() < QApplication::startDragDistance())
            return;
        auto *drag = new QDrag(this);
        auto *mime = new QMimeData;
        mime->setData(kMime, m_id.toUtf8());
        mime->setText(text());
        drag->setMimeData(mime);
        drag->setPixmap(grab());
        drag->exec(Qt::CopyAction);
    }

private:
    QString m_id;
    QPoint m_from;
};

// A key button on a command's row: click to change, right-click to remove.
class KeyButton : public QPushButton {
public:
    using QPushButton::QPushButton;
    std::function<void()> onRight;

protected:
    void mousePressEvent(QMouseEvent *e) override {
        if (e->button() == Qt::RightButton && onRight) {
            onRight();
            return;
        }
        QPushButton::mousePressEvent(e);
    }
};

// One key cap: its label, the key, its width in key units.
struct CapDef {
    const char *label;
    int key; // 0: a gap
    double w;
};

QVector<QVector<CapDef>> mainRows() {
    return {
        {{"Esc", Qt::Key_Escape, 1}, {"", 0, 0.5}, {"F1", Qt::Key_F1, 1}, {"F2", Qt::Key_F2, 1}, {"F3", Qt::Key_F3, 1},
         {"F4", Qt::Key_F4, 1}, {"", 0, 0.5}, {"F5", Qt::Key_F5, 1}, {"F6", Qt::Key_F6, 1}, {"F7", Qt::Key_F7, 1},
         {"F8", Qt::Key_F8, 1}, {"", 0, 0.5}, {"F9", Qt::Key_F9, 1}, {"F10", Qt::Key_F10, 1}, {"F11", Qt::Key_F11, 1},
         {"F12", Qt::Key_F12, 1}},
        {{"`", Qt::Key_QuoteLeft, 1}, {"1", Qt::Key_1, 1}, {"2", Qt::Key_2, 1}, {"3", Qt::Key_3, 1}, {"4", Qt::Key_4, 1},
         {"5", Qt::Key_5, 1}, {"6", Qt::Key_6, 1}, {"7", Qt::Key_7, 1}, {"8", Qt::Key_8, 1}, {"9", Qt::Key_9, 1},
         {"0", Qt::Key_0, 1}, {"-", Qt::Key_Minus, 1}, {"=", Qt::Key_Equal, 1}, {"Backspace", Qt::Key_Backspace, 2}},
        {{"Tab", Qt::Key_Tab, 1.5}, {"Q", Qt::Key_Q, 1}, {"W", Qt::Key_W, 1}, {"E", Qt::Key_E, 1}, {"R", Qt::Key_R, 1},
         {"T", Qt::Key_T, 1}, {"Y", Qt::Key_Y, 1}, {"U", Qt::Key_U, 1}, {"I", Qt::Key_I, 1}, {"O", Qt::Key_O, 1},
         {"P", Qt::Key_P, 1}, {"[", Qt::Key_BracketLeft, 1}, {"]", Qt::Key_BracketRight, 1}, {"\\", Qt::Key_Backslash, 1.5}},
        {{"", 0, 1.75}, {"A", Qt::Key_A, 1}, {"S", Qt::Key_S, 1}, {"D", Qt::Key_D, 1}, {"F", Qt::Key_F, 1},
         {"G", Qt::Key_G, 1}, {"H", Qt::Key_H, 1}, {"J", Qt::Key_J, 1}, {"K", Qt::Key_K, 1}, {"L", Qt::Key_L, 1},
         {";", Qt::Key_Semicolon, 1}, {"'", Qt::Key_Apostrophe, 1}, {"Enter", Qt::Key_Return, 2.25}},
        {{"", 0, 2.25}, {"Z", Qt::Key_Z, 1}, {"X", Qt::Key_X, 1}, {"C", Qt::Key_C, 1}, {"V", Qt::Key_V, 1},
         {"B", Qt::Key_B, 1}, {"N", Qt::Key_N, 1}, {"M", Qt::Key_M, 1}, {",", Qt::Key_Comma, 1}, {".", Qt::Key_Period, 1},
         {"/", Qt::Key_Slash, 1}},
        {{"", 0, 3.75}, {"Space", Qt::Key_Space, 6.25}},
    };
}

QVector<QVector<CapDef>> navRows() {
    return {
        {},
        {{"Ins", Qt::Key_Insert, 1}, {"Home", Qt::Key_Home, 1}, {"PgUp", Qt::Key_PageUp, 1}},
        {{"Del", Qt::Key_Delete, 1}, {"End", Qt::Key_End, 1}, {"PgDn", Qt::Key_PageDown, 1}},
        {},
        {{"", 0, 1}, {"↑", Qt::Key_Up, 1}},
        {{"←", Qt::Key_Left, 1}, {"↓", Qt::Key_Down, 1}, {"→", Qt::Key_Right, 1}},
    };
}

QString keyName(int key) { return QKeySequence(key).toString(QKeySequence::NativeText); }

// The modifiers of a key as text ("Ctrl+Shift"), on its cap.
QString modsText(const ShortcutsDialog::Cap &c) {
    QStringList m;
    if (c.ctrl)
        m << QKeySequence(Qt::CTRL).toString(QKeySequence::NativeText).remove('+');
    if (c.alt)
        m << QStringLiteral("Alt");
    if (c.shift)
        m << QStringLiteral("Shift");
    return m.join('+');
}

// Cuts a command name to fit on a key cap.
QString shortName(const QString &s, double width) {
    const int max = std::max(3, static_cast<int>(width / 5.0));
    return s.size() <= max ? s : s.left(max - 1) + QStringLiteral("…");
}
} // namespace

// The keyboard picture: keys taken in the modifiers shown lit (the second
// accent when they clash), keys taken only with other modifiers outlined.
class KeyboardPicture : public QWidget {
public:
    explicit KeyboardPicture(ShortcutsDialog *dlg) : QWidget(dlg), m_dlg(dlg) {
        setObjectName("KeyboardPicture");
        setAcceptDrops(true);
        setMouseTracking(true);
        setMinimumHeight(6 * 26);
    }
    QSize sizeHint() const override { return {19 * 34, 6 * 34 + 2}; }
    int heightForWidth(int w) const override { return static_cast<int>(6 * unit(w)) + 2; }
    bool hasHeightForWidth() const override { return true; }

    double unit(int w) const { return std::clamp((w - 4) / 19.5, 22.0, 40.0); }

    struct Placed {
        QRectF rect;
        QString label;
        int key;
    };
    QVector<Placed> caps() const {
        QVector<Placed> out;
        const double u = unit(width()), gap = 3;
        auto place = [&](double x0, const QVector<QVector<CapDef>> &rows) {
            double y = 0;
            for (const auto &row : rows) {
                double x = x0;
                for (const CapDef &c : row) {
                    if (c.key)
                        out.push_back({QRectF(x, y, c.w * u - gap, u - gap), QString::fromUtf8(c.label), c.key});
                    x += c.w * u;
                }
                y += u;
            }
        };
        place(0, mainRows());
        place(15.5 * u, navRows());
        return out;
    }
    // A key's point in the picture (tests).
    QPoint pointOf(int key) const {
        for (const Placed &p : caps())
            if (p.key == key)
                return p.rect.center().toPoint();
        return {};
    }

    bool layer(const ShortcutsDialog::Cap &c, Qt::KeyboardModifiers held) const {
        const bool ctrl = m_dlg->m_showCtrl || (held & Qt::ControlModifier);
        const bool alt = m_dlg->m_showAlt || (held & Qt::AltModifier);
        const bool shift = m_dlg->m_showShift || (held & Qt::ShiftModifier);
        return c.ctrl == ctrl && c.alt == alt && c.shift == shift;
    }

protected:
    void paintEvent(QPaintEvent *) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        const QPalette pal = palette();
        const QColor accent = pal.color(QPalette::Highlight), text = pal.color(QPalette::WindowText);
        const QColor dim = pal.color(QPalette::PlaceholderText);
        const Qt::KeyboardModifiers held = QApplication::queryKeyboardModifiers();
        const Shortcuts &km = m_dlg->m_keys;
        QFont capFont = font(), cmdFont = font();
        capFont.setPixelSize(11);
        cmdFont.setPixelSize(9);
        for (const Placed &c : caps()) {
            QStringList now;
            bool any = false;
            for (const Shortcuts::Command &cmd : km.commands())
                for (const QKeySequence &k : km.keys(cmd.id)) {
                    const ShortcutsDialog::Cap cap = ShortcutsDialog::capOf(k);
                    if (cap.key != c.key)
                        continue;
                    any = true;
                    if (layer(cap, held))
                        now << m_dlg->label(cmd);
                }
            const bool hovered = c.rect.contains(m_hover);
            const bool picked = m_dlg->m_picked == c.key;
            QColor fill = !now.isEmpty() ? alpha(now.size() > 1 ? accentAlt() : accent, 200)
                                         : alpha(dim, hovered ? 60 : 28);
            p.setPen(Qt::NoPen);
            p.setBrush(fill);
            p.drawRoundedRect(c.rect, 4, 4);
            p.setBrush(Qt::NoBrush);
            if (picked || (m_dragging && hovered))
                p.setPen(QPen(text, 2));
            else if (any && now.isEmpty())
                p.setPen(QPen(alpha(accent, 200), 1.5)); // taken with other modifiers
            else if (now.isEmpty())
                p.setPen(QPen(alpha(dim, 120), 1));
            else
                p.setPen(Qt::NoPen);
            p.drawRoundedRect(c.rect, 4, 4);
            const QColor tcol = now.isEmpty() ? text : onFill(fill);
            p.setPen(tcol);
            p.setFont(capFont);
            p.drawText(c.rect.adjusted(4, 1, -2, -1), Qt::AlignLeft | Qt::AlignTop, c.label);
            if (!now.isEmpty()) {
                p.setFont(cmdFont);
                p.drawText(c.rect.adjusted(3, 0, -2, -2), Qt::AlignLeft | Qt::AlignBottom,
                           shortName(now.first(), c.rect.width() - 6));
            }
        }
    }
    void mouseMoveEvent(QMouseEvent *e) override {
        m_hover = e->position();
        for (const Placed &c : caps())
            if (c.rect.contains(m_hover)) {
                QStringList names;
                for (const Shortcuts::Command &cmd : m_dlg->m_keys.commands())
                    for (const QKeySequence &k : m_dlg->m_keys.keys(cmd.id)) {
                        const auto cap = ShortcutsDialog::capOf(k);
                        if (cap.key == c.key && layer(cap, e->modifiers()))
                            names << m_dlg->label(cmd);
                    }
                setToolTip(names.join('\n'));
            }
        update();
    }
    void leaveEvent(QEvent *) override {
        m_hover = {-1, -1};
        update();
    }
    void mousePressEvent(QMouseEvent *e) override {
        for (const Placed &c : caps())
            if (c.rect.contains(e->position())) {
                m_dlg->pickKey(m_dlg->m_picked == c.key ? 0 : c.key);
                return;
            }
    }
    void dragEnterEvent(QDragEnterEvent *e) override {
        if (e->mimeData()->hasFormat(kMime)) {
            m_dragging = true;
            e->acceptProposedAction();
        }
    }
    void dragMoveEvent(QDragMoveEvent *e) override {
        m_hover = e->position();
        update();
        e->acceptProposedAction();
    }
    void dragLeaveEvent(QDragLeaveEvent *) override {
        m_dragging = false;
        update();
    }
    void dropEvent(QDropEvent *e) override {
        m_dragging = false;
        const QString id = QString::fromUtf8(e->mimeData()->data(kMime));
        for (const Placed &c : caps())
            if (c.rect.contains(e->position())) {
                // The modifiers shown, and any held as it drops.
                const Qt::KeyboardModifiers held = e->modifiers();
                int k = c.key;
                if (m_dlg->m_showCtrl || (held & Qt::ControlModifier))
                    k |= Qt::CTRL;
                if (m_dlg->m_showAlt || (held & Qt::AltModifier))
                    k |= Qt::ALT;
                if (m_dlg->m_showShift || (held & Qt::ShiftModifier))
                    k |= Qt::SHIFT;
                m_dlg->assign(id, m_dlg->m_keys.keys(id).size(), QKeySequence(k));
                m_dlg->pickKey(c.key);
                e->acceptProposedAction();
                return;
            }
    }

private:
    ShortcutsDialog *m_dlg;
    QPointF m_hover{-1, -1};
    bool m_dragging = false;
};

ShortcutsDialog::Cap ShortcutsDialog::capOf(const QKeySequence &k) {
    Cap c;
    if (k.isEmpty())
        return c;
    const QKeyCombination comb = k[0];
    const Qt::KeyboardModifiers m = comb.keyboardModifiers();
    c.ctrl = m & Qt::ControlModifier;
    c.alt = m & Qt::AltModifier;
    c.shift = m & Qt::ShiftModifier;
    int key = comb.key();
    switch (key) {
    case Qt::Key_Bar: key = Qt::Key_Backslash; c.shift = true; break;
    case Qt::Key_Plus: key = Qt::Key_Equal; c.shift = true; break;
    case Qt::Key_Colon: key = Qt::Key_Semicolon; c.shift = true; break;
    case Qt::Key_Question: key = Qt::Key_Slash; c.shift = true; break;
    case Qt::Key_Enter: key = Qt::Key_Return; break;
    default: break;
    }
    c.key = key;
    return c;
}

QKeySequence ShortcutsDialog::fromPress(int key, Qt::KeyboardModifiers mods) {
    static const QSet<int> shifted = {Qt::Key_Bar,       Qt::Key_Plus,       Qt::Key_Colon,     Qt::Key_Question,
                                      Qt::Key_Exclam,    Qt::Key_At,         Qt::Key_NumberSign, Qt::Key_Dollar,
                                      Qt::Key_Percent,   Qt::Key_AsciiCircum, Qt::Key_Ampersand, Qt::Key_Asterisk,
                                      Qt::Key_ParenLeft, Qt::Key_ParenRight, Qt::Key_Underscore, Qt::Key_BraceLeft,
                                      Qt::Key_BraceRight, Qt::Key_QuoteDbl,  Qt::Key_Less,       Qt::Key_Greater,
                                      Qt::Key_AsciiTilde};
    if (key == Qt::Key_Backtab)
        key = Qt::Key_Tab;
    Qt::KeyboardModifiers m = mods & (Qt::ControlModifier | Qt::AltModifier | Qt::ShiftModifier | Qt::MetaModifier);
    if (shifted.contains(key))
        m &= ~Qt::ShiftModifier;
    return QKeySequence(QKeyCombination(m, static_cast<Qt::Key>(key)));
}

ShortcutsDialog::ShortcutsDialog(MainWindow *window) : QDialog(window), m_window(window), m_keys(Shortcuts::load(window)) {
    setObjectName("ShortcutsDialog");
    setWindowTitle(tr("Keyboard Shortcuts"));
    resize(820, 700);
    auto *v = new QVBoxLayout(this);

    // The preset menu, Save As and Delete.
    {
        auto *row = new QHBoxLayout;
        auto *l = new QLabel(tr("Keyboard Layout Preset"), this);
        l->setObjectName("Dim");
        row->addWidget(l);
        m_preset = new QComboBox(this);
        m_preset->setObjectName("ShortcutPreset");
        m_preset->setMinimumWidth(260);
        connect(m_preset, &QComboBox::activated, this, [this](int i) { choosePreset(m_preset->itemData(i).toString()); });
        row->addWidget(m_preset);
        auto *saveAsB = new QPushButton(tr("Save As..."), this);
        saveAsB->setObjectName("ShortcutSaveAs");
        saveAsB->setToolTip(tr("Keep these keys as a preset of your own"));
        connect(saveAsB, &QPushButton::clicked, this, [this] {
            const bool builtin = m_keys.preset() == Shortcuts::audiformName() || m_keys.preset() == Shortcuts::auditionName();
            m_saveName->setText(builtin ? QString() : m_keys.preset());
            m_saveRow->show();
            m_saveName->setFocus();
        });
        row->addWidget(saveAsB);
        m_delete = new QPushButton(tr("Delete"), this);
        m_delete->setToolTip(tr("Delete this preset (the built-in ones stay)"));
        connect(m_delete, &QPushButton::clicked, this, [this] {
            m_deleteLabel->setText(tr("Delete the preset “%1”?").arg(m_keys.preset()));
            m_deleteRow->setProperty("name", m_keys.preset());
            m_deleteRow->show();
        });
        row->addWidget(m_delete);
        row->addStretch(1);
        v->addLayout(row);
    }
    {
        m_saveRow = new QWidget(this);
        auto *row = new QHBoxLayout(m_saveRow);
        row->setContentsMargins(0, 0, 0, 0);
        row->addWidget(new QLabel(tr("Preset name"), m_saveRow));
        m_saveName = new QLineEdit(m_saveRow);
        m_saveName->setObjectName("ShortcutPresetName");
        m_saveName->setMaximumWidth(220);
        row->addWidget(m_saveName);
        m_saveOk = new QPushButton(tr("Save"), m_saveRow);
        auto *cancel = new QPushButton(tr("Cancel"), m_saveRow);
        row->addWidget(m_saveOk);
        row->addWidget(cancel);
        m_saveWarn = new QLabel(tr("Replaces the preset of that name"), m_saveRow);
        QPalette wp = m_saveWarn->palette();
        wp.setColor(QPalette::WindowText, accentAlt());
        m_saveWarn->setPalette(wp);
        row->addWidget(m_saveWarn);
        row->addStretch(1);
        auto check = [this] {
            const QString n = m_saveName->text().trimmed();
            m_saveOk->setEnabled(!n.isEmpty() && n != Shortcuts::audiformName() && n != Shortcuts::auditionName());
            m_saveWarn->setVisible(Shortcuts::userPresets().contains(n));
        };
        connect(m_saveName, &QLineEdit::textChanged, this, check);
        connect(m_saveOk, &QPushButton::clicked, this, [this] {
            if (saveAs(m_saveName->text()))
                m_saveRow->hide();
        });
        connect(m_saveName, &QLineEdit::returnPressed, m_saveOk, &QPushButton::click);
        connect(cancel, &QPushButton::clicked, m_saveRow, &QWidget::hide);
        check();
        m_saveRow->hide();
        v->addWidget(m_saveRow);
    }
    {
        m_deleteRow = new QWidget(this);
        auto *row = new QHBoxLayout(m_deleteRow);
        row->setContentsMargins(0, 0, 0, 0);
        m_deleteLabel = new QLabel(m_deleteRow);
        QPalette wp = m_deleteLabel->palette();
        wp.setColor(QPalette::WindowText, accentAlt());
        m_deleteLabel->setPalette(wp);
        row->addWidget(m_deleteLabel);
        auto *yes = new QPushButton(tr("Delete"), m_deleteRow);
        auto *no = new QPushButton(tr("Cancel"), m_deleteRow);
        row->addWidget(yes);
        row->addWidget(no);
        row->addStretch(1);
        connect(yes, &QPushButton::clicked, this, [this] {
            deletePreset(m_deleteRow->property("name").toString());
            m_deleteRow->hide();
        });
        connect(no, &QPushButton::clicked, m_deleteRow, &QWidget::hide);
        m_deleteRow->hide();
        v->addWidget(m_deleteRow);
    }

    // The keyboard picture, folding.
    m_kbToggle = new QToolButton(this);
    m_kbToggle->setText(tr("Keyboard Layout"));
    m_kbToggle->setCheckable(true);
    m_kbToggle->setChecked(true);
    m_kbToggle->setAutoRaise(true);
    m_kbToggle->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    m_kbToggle->setArrowType(Qt::DownArrow);
    v->addWidget(m_kbToggle);
    m_kbBox = new QWidget(this);
    {
        auto *kv = new QVBoxLayout(m_kbBox);
        kv->setContentsMargins(0, 0, 0, 0);
        auto *row = new QHBoxLayout;
        auto *l = new QLabel(tr("Show keys with"), m_kbBox);
        l->setObjectName("Dim");
        row->addWidget(l);
        auto toggle = [this, row](const QString &name, bool *flag) {
            auto *b = new QToolButton(m_kbBox);
            b->setText(name);
            b->setCheckable(true);
            connect(b, &QToolButton::toggled, this, [this, flag](bool on) {
                *flag = on;
                m_picture->update();
            });
            row->addWidget(b);
        };
        toggle(QKeySequence(Qt::CTRL).toString(QKeySequence::NativeText).remove('+'), &m_showCtrl);
        toggle(QStringLiteral("Alt"), &m_showAlt);
        toggle(QStringLiteral("Shift"), &m_showShift);
        auto *hint = new QLabel(tr("(or hold them down)"), m_kbBox);
        hint->setObjectName("Dim");
        row->addWidget(hint);
        row->addStretch(1);
        kv->addLayout(row);
        m_picture = new KeyboardPicture(this);
        kv->addWidget(m_picture);
        m_pickedBox = new QWidget(m_kbBox);
        m_pickedLayout = new QVBoxLayout(m_pickedBox);
        m_pickedLayout->setContentsMargins(0, 0, 0, 0);
        m_pickedLayout->setSpacing(1);
        kv->addWidget(m_pickedBox);
    }
    connect(m_kbToggle, &QToolButton::toggled, this, [this](bool on) {
        m_kbBox->setVisible(on);
        m_kbToggle->setArrowType(on ? Qt::DownArrow : Qt::RightArrow);
    });
    v->addWidget(m_kbBox);

    {
        auto *row = new QHBoxLayout;
        auto *l = new QLabel(tr("Search"), this);
        l->setObjectName("Dim");
        row->addWidget(l);
        m_searchBox = new QLineEdit(this);
        m_searchBox->setObjectName("ShortcutSearch");
        m_searchBox->setPlaceholderText(tr("a command or a key"));
        m_searchBox->setClearButtonEnabled(true);
        connect(m_searchBox, &QLineEdit::textChanged, this, [this](const QString &t) {
            m_search = t;
            rebuildList();
        });
        row->addWidget(m_searchBox, 1);
        m_clashBox = new QToolButton(this);
        m_clashBox->setText(tr("Clashes only"));
        m_clashBox->setCheckable(true);
        connect(m_clashBox, &QToolButton::toggled, this, [this](bool on) {
            m_onlyClashes = on;
            rebuildList();
        });
        row->addWidget(m_clashBox);
        v->addLayout(row);
    }
    auto *note = new QLabel(tr("Click a key to change it, then press the new combination. + adds another key; right-click a key "
                               "to remove it. Drag a command's name onto the keyboard to give it that key (hold Ctrl, Alt or "
                               "Shift as you drop to add them)."),
                            this);
    note->setObjectName("Dim");
    note->setWordWrap(true);
    {
        QFont f = note->font();
        f.setPointSizeF(f.pointSizeF() * 0.9);
        note->setFont(f);
    }
    v->addWidget(note);

    m_scroll = new QScrollArea(this);
    m_scroll->setObjectName("ShortcutList");
    m_scroll->setWidgetResizable(true);
    m_scroll->setFrameShape(QFrame::NoFrame);
    v->addWidget(m_scroll, 1);

    // The question about a taken key.
    m_pendingRow = new QWidget(this);
    {
        auto *row = new QHBoxLayout(m_pendingRow);
        row->setContentsMargins(0, 4, 0, 4);
        m_pendingLabel = new QLabel(m_pendingRow);
        m_pendingLabel->setWordWrap(true);
        QPalette wp = m_pendingLabel->palette();
        wp.setColor(QPalette::WindowText, accentAlt());
        m_pendingLabel->setPalette(wp);
        row->addWidget(m_pendingLabel, 1);
        auto *yes = new QPushButton(tr("Yes, move it"), m_pendingRow);
        yes->setObjectName("ShortcutMove");
        auto *no = new QPushButton(tr("No"), m_pendingRow);
        auto *go = new QPushButton(tr("Go To"), m_pendingRow);
        go->setToolTip(tr("Show the command that has this key"));
        row->addWidget(yes);
        row->addWidget(no);
        row->addWidget(go);
        connect(yes, &QPushButton::clicked, this, [this] { answerPending(true); });
        connect(no, &QPushButton::clicked, this, [this] { answerPending(false); });
        connect(go, &QPushButton::clicked, this, [this] {
            m_clashBox->setChecked(false);
            m_searchBox->setText(m_pending.key.toString(QKeySequence::NativeText));
        });
    }
    m_pendingRow->hide();
    v->addWidget(m_pendingRow);

    // Undo, Clear, Reset to Preset, Copy to Clipboard, the clash note, Close.
    {
        auto *row = new QHBoxLayout;
        m_undoButton = new QPushButton(tr("Undo"), this);
        m_undoButton->setObjectName("ShortcutUndo");
        m_undoButton->setToolTip(tr("Take back the last change made here"));
        connect(m_undoButton, &QPushButton::clicked, this, &ShortcutsDialog::undo);
        m_clearButton = new QPushButton(tr("Clear"), this);
        connect(m_clearButton, &QPushButton::clicked, this, &ShortcutsDialog::clearPicked);
        m_resetButton = new QPushButton(tr("Reset to Preset"), this);
        m_resetButton->setObjectName("ShortcutReset");
        m_resetButton->setToolTip(tr("Every key back to the chosen preset's"));
        connect(m_resetButton, &QPushButton::clicked, this, [this] {
            remember();
            m_keys.resetAll();
            endCapture();
            changed();
        });
        auto *copy = new QPushButton(tr("Copy to Clipboard"), this);
        copy->setToolTip(tr("Every command and its keys, as text"));
        connect(copy, &QPushButton::clicked, this, [this] { QApplication::clipboard()->setText(m_keys.listing()); });
        m_conflictLink = new QLabel(this);
        m_conflictLink->setToolTip(tr("Show only the commands whose keys clash"));
        m_conflictLink->setCursor(Qt::PointingHandCursor);
        connect(m_conflictLink, &QLabel::linkActivated, this, [this] {
            m_searchBox->clear();
            m_clashBox->setChecked(true);
        });
        auto *close = new QPushButton(tr("Close"), this);
        connect(close, &QPushButton::clicked, this, &QDialog::accept);
        for (QWidget *w : {static_cast<QWidget *>(m_undoButton), static_cast<QWidget *>(m_clearButton),
                           static_cast<QWidget *>(m_resetButton), static_cast<QWidget *>(copy),
                           static_cast<QWidget *>(m_conflictLink)})
            row->addWidget(w);
        row->addStretch(1);
        row->addWidget(close);
        v->addLayout(row);
    }
    rebuildPresets();
    rebuildList();
    rebuildPicked();
    updateFooter();
}

QString ShortcutsDialog::label(const Shortcuts::Command &c) const {
    return c.upstream ? QCoreApplication::translate("MainWindow", c.label.toUtf8().constData()) : c.label;
}

QString ShortcutsDialog::group(const Shortcuts::Command &c) const {
    return c.upstream ? QCoreApplication::translate("MainWindow", c.group.toUtf8().constData()) : c.group;
}

void ShortcutsDialog::remember() {
    m_undo << m_keys.state();
    if (m_undo.size() > 100)
        m_undo.removeFirst();
}

void ShortcutsDialog::changed() {
    m_keys.apply();
    rebuildPresets();
    rebuildList();
    rebuildPicked();
    updateFooter();
    m_picture->update();
}

bool ShortcutsDialog::assign(const QString &id, int slot, const QKeySequence &k) {
    if (k.isEmpty())
        return false;
    const QList<QKeySequence> now = m_keys.keys(id);
    if (slot < now.size() && now[slot] == k)
        return false;
    const QStringList others = m_keys.clashes(id, k);
    if (others.isEmpty()) {
        remember();
        m_keys.set(id, slot, k);
        m_hasPending = false;
        m_pendingRow->hide();
        changed();
        return true;
    }
    m_pending = {id, slot, k, others};
    m_hasPending = true;
    QStringList names;
    for (const QString &o : others)
        if (const auto *c = m_keys.command(o))
            names << label(*c);
    const auto *c = m_keys.command(id);
    m_pendingLabel->setText(tr("%1 is already used by %2. Move it to %3?")
                                .arg(k.toString(QKeySequence::NativeText), names.join(QStringLiteral(", ")),
                                     c ? label(*c) : id));
    m_pendingRow->show();
    return false;
}

QString ShortcutsDialog::pendingText() const { return m_hasPending ? m_pendingLabel->text() : QString(); }

void ShortcutsDialog::answerPending(bool move) {
    if (!m_hasPending)
        return;
    m_hasPending = false;
    m_pendingRow->hide();
    if (move) {
        remember();
        m_keys.transfer(m_pending.id, m_pending.slot, m_pending.key);
        changed();
    }
}

void ShortcutsDialog::capture(const QString &id, int slot) {
    m_captureId = id;
    m_captureSlot = slot;
    m_hasPending = false;
    m_pendingRow->hide();
    grabKeyboard();
    rebuildList();
}

void ShortcutsDialog::endCapture() {
    if (m_captureId.isEmpty())
        return;
    m_captureId.clear();
    releaseKeyboard();
}

void ShortcutsDialog::keyPressEvent(QKeyEvent *e) {
    if (m_captureId.isEmpty()) {
        // Escape doesn't close the window while a name is being typed.
        if (e->key() == Qt::Key_Escape && m_saveRow->isVisible()) {
            m_saveRow->hide();
            return;
        }
        QDialog::keyPressEvent(e);
        return;
    }
    const int key = e->key();
    if (key == Qt::Key_Control || key == Qt::Key_Shift || key == Qt::Key_Alt || key == Qt::Key_Meta ||
        key == Qt::Key_AltGr || key == Qt::Key_unknown || key == 0)
        return;
    const QString id = m_captureId;
    const int slot = m_captureSlot;
    endCapture();
    if (!assign(id, slot, fromPress(key, e->modifiers())))
        rebuildList();
}

void ShortcutsDialog::closeEvent(QCloseEvent *e) {
    endCapture();
    QDialog::closeEvent(e);
}

void ShortcutsDialog::choosePreset(const QString &name) {
    if (name == m_keys.preset() && !m_keys.isCustom())
        return;
    remember();
    if (m_keys.choose(name))
        changed();
    else
        m_undo.removeLast();
}

bool ShortcutsDialog::saveAs(const QString &name) {
    if (!m_keys.saveAs(name))
        return false;
    changed();
    return true;
}

void ShortcutsDialog::deletePreset(const QString &name) {
    m_keys.deletePreset(name);
    changed();
}

void ShortcutsDialog::undo() {
    if (m_undo.isEmpty())
        return;
    m_keys.restore(m_undo.takeLast());
    changed();
}

void ShortcutsDialog::pickKey(int qtKey) {
    m_picked = qtKey;
    rebuildPicked();
    updateFooter();
    m_picture->update();
}

void ShortcutsDialog::clearPicked() {
    if (!m_picked)
        return;
    QList<QKeySequence> on;
    for (const Shortcuts::Command &c : m_keys.commands())
        for (const QKeySequence &k : m_keys.keys(c.id))
            if (capOf(k).key == m_picked)
                on << k;
    if (on.isEmpty())
        return;
    remember();
    for (const QKeySequence &k : std::as_const(on))
        m_keys.clearKey(k);
    changed();
}

void ShortcutsDialog::setSearch(const QString &text) { m_searchBox->setText(text); }
void ShortcutsDialog::setClashesOnly(bool on) { m_clashBox->setChecked(on); }

void ShortcutsDialog::rebuildPresets() {
    const QSignalBlocker block(m_preset);
    m_preset->clear();
    for (const QString &s : {Shortcuts::audiformName(), Shortcuts::auditionName()})
        m_preset->addItem(QStringLiteral("%1 (%2)").arg(tr(s.toUtf8().constData()), tr("read only")), s);
    const QStringList users = Shortcuts::userPresets();
    if (!users.isEmpty())
        m_preset->insertSeparator(m_preset->count());
    for (const QString &u : users)
        m_preset->addItem(u, u);
    const int at = m_preset->findData(m_keys.preset());
    m_preset->setCurrentIndex(std::max(0, at));
    const bool builtin = m_keys.preset() == Shortcuts::audiformName() || m_keys.preset() == Shortcuts::auditionName();
    const QString name = builtin ? tr(m_keys.preset().toUtf8().constData()) : m_keys.preset();
    if (m_keys.isCustom())
        m_preset->setItemText(m_preset->currentIndex(), QStringLiteral("%1 (%2)").arg(name, tr("Custom")));
    m_delete->setEnabled(users.contains(m_keys.preset()));
    m_delete->setToolTip(m_delete->isEnabled() ? tr("Delete this preset (the built-in ones stay)")
                                               : tr("The built-in presets can't be deleted"));
}

QStringList ShortcutsDialog::shownCommands() const {
    QStringList out;
    const QString q = m_search.trimmed().toLower();
    for (const Shortcuts::Command &c : m_keys.commands()) {
        const QList<QKeySequence> keys = m_keys.keys(c.id);
        if (m_onlyClashes) {
            bool clash = false;
            for (const QKeySequence &k : keys)
                clash |= !m_keys.clashes(c.id, k).isEmpty();
            if (!clash)
                continue;
        }
        if (!q.isEmpty()) {
            QStringList hay{c.label, label(c), c.group, group(c)};
            for (const QKeySequence &k : keys)
                hay << k.toString(QKeySequence::NativeText) << k.toString(QKeySequence::PortableText);
            if (!hay.join(' ').toLower().contains(q))
                continue;
        }
        out << c.id;
    }
    return out;
}

void ShortcutsDialog::rebuildList() {
    const int scrollY = m_scroll->verticalScrollBar()->value();
    auto *list = new QWidget;
    auto *v = new QVBoxLayout(list);
    v->setContentsMargins(0, 0, 8, 0);
    v->setSpacing(2);
    const QColor accent = palette().color(QPalette::Highlight);
    const QFont mono = QFontDatabase::systemFont(QFontDatabase::FixedFont);
    // By group, in the order groups first come.
    QStringList groups;
    QHash<QString, QStringList> byGroup;
    for (const QString &id : shownCommands()) {
        const auto *c = m_keys.command(id);
        const QString g = group(*c);
        if (!groups.contains(g))
            groups << g;
        byGroup[g] << id;
    }
    for (const QString &g : std::as_const(groups)) {
        auto *head = new QLabel(g.toUpper(), list);
        QFont f = head->font();
        f.setPointSizeF(f.pointSizeF() * 0.85);
        f.setLetterSpacing(QFont::AbsoluteSpacing, 1.2);
        head->setFont(f);
        QPalette hp = head->palette();
        hp.setColor(QPalette::WindowText, accent);
        head->setPalette(hp);
        head->setContentsMargins(0, 6, 0, 0);
        v->addWidget(head);
        for (const QString &id : byGroup.value(g)) {
            const auto *c = m_keys.command(id);
            auto *rowW = new QWidget(list);
            rowW->setObjectName(QStringLiteral("ShortcutRow:") + id);
            auto *row = new QHBoxLayout(rowW);
            row->setContentsMargins(0, 0, 0, 0);
            row->setSpacing(4);
            auto *name = new DragName(id, label(*c), rowW);
            name->setFixedWidth(230);
            row->addWidget(name);
            const QList<QKeySequence> keys = m_keys.keys(id);
            auto waiting = [this, rowW, row] {
                auto *w = new QPushButton(tr("Press keys..."), rowW);
                w->setObjectName("ShortcutWaiting");
                QPalette p = w->palette();
                const QColor a = palette().color(QPalette::Highlight);
                p.setColor(QPalette::Button, a);
                p.setColor(QPalette::ButtonText, onFill(a));
                w->setPalette(p);
                w->setAutoFillBackground(true);
                row->addWidget(w);
            };
            for (int slot = 0; slot < keys.size(); ++slot) {
                if (m_captureId == id && m_captureSlot == slot) {
                    waiting();
                    continue;
                }
                const QKeySequence k = keys[slot];
                const QStringList clash = m_keys.clashes(id, k);
                auto *b = new KeyButton(k.toString(QKeySequence::NativeText), rowW);
                b->setObjectName(QStringLiteral("ShortcutKey"));
                b->setFont(mono);
                b->setFocusPolicy(Qt::NoFocus);
                QString tip = tr("Click to change; right-click to remove");
                if (!clash.isEmpty()) {
                    QPalette p = b->palette();
                    p.setColor(QPalette::ButtonText, accentAlt());
                    b->setPalette(p);
                    QStringList names;
                    for (const QString &o : clash)
                        if (const auto *oc = m_keys.command(o))
                            names << label(*oc);
                    tip += QLatin1Char('\n') + tr("Also runs: %1").arg(names.join(QStringLiteral(", ")));
                }
                b->setToolTip(tip);
                connect(b, &QPushButton::clicked, this, [this, id, slot] { capture(id, slot); });
                b->onRight = [this, id, slot] {
                    QTimer::singleShot(0, this, [this, id, slot] {
                        remember();
                        m_keys.remove(id, slot);
                        changed();
                    });
                };
                row->addWidget(b);
            }
            if (m_captureId == id && m_captureSlot >= keys.size()) {
                waiting();
            } else {
                auto *add = new QToolButton(rowW);
                add->setText(QStringLiteral("+"));
                add->setObjectName("ShortcutAdd");
                add->setToolTip(tr("Add another key"));
                add->setFocusPolicy(Qt::NoFocus);
                connect(add, &QToolButton::clicked, this, [this, id, n = keys.size()] { capture(id, static_cast<int>(n)); });
                row->addWidget(add);
            }
            if (m_captureId == id) {
                auto *cancel = new QToolButton(rowW);
                cancel->setText(tr("Cancel"));
                connect(cancel, &QToolButton::clicked, this, [this] {
                    endCapture();
                    rebuildList();
                });
                row->addWidget(cancel);
            } else if (keys != m_keys.presetKeys(id)) {
                auto *back = new QToolButton(rowW);
                back->setText(QStringLiteral("↺"));
                back->setObjectName("ShortcutBack");
                back->setToolTip(tr("Back to this command's keys in the preset"));
                connect(back, &QToolButton::clicked, this, [this, id] {
                    QTimer::singleShot(0, this, [this, id] {
                        remember();
                        m_keys.reset(id);
                        changed();
                    });
                });
                row->addWidget(back);
            }
            row->addStretch(1);
            v->addWidget(rowW);
        }
    }
    v->addStretch(1);
    QWidget *old = m_scroll->takeWidget();
    m_scroll->setWidget(list);
    if (old)
        old->deleteLater();
    m_scroll->verticalScrollBar()->setValue(scrollY);
}

void ShortcutsDialog::rebuildPicked() {
    while (QLayoutItem *it = m_pickedLayout->takeAt(0)) {
        if (QWidget *w = it->widget())
            w->deleteLater();
        if (QLayout *l = it->layout()) {
            while (QLayoutItem *i2 = l->takeAt(0)) {
                if (i2->widget())
                    i2->widget()->deleteLater();
                delete i2;
            }
        }
        delete it;
    }
    if (!m_picked)
        return;
    struct On {
        QKeySequence k;
        QString id;
        Cap cap;
    };
    QList<On> here;
    for (const Shortcuts::Command &c : m_keys.commands())
        for (const QKeySequence &k : m_keys.keys(c.id))
            if (const Cap cap = capOf(k); cap.key == m_picked)
                here << On{k, c.id, cap};
    std::stable_sort(here.begin(), here.end(), [](const On &a, const On &b) {
        auto rank = [](const Cap &c) { return std::tuple(c.ctrl + c.alt + c.shift, c.ctrl, c.alt, c.shift); };
        return rank(a.cap) < rank(b.cap);
    });
    auto *head = new QLabel(QStringLiteral("<b>%1</b> %2")
                                .arg(tr("On %1:").arg(keyName(m_picked)).toHtmlEscaped(),
                                     here.isEmpty() ? tr("nothing yet").toHtmlEscaped() : QString()),
                            m_pickedBox);
    m_pickedLayout->addWidget(head);
    const QFont mono = QFontDatabase::systemFont(QFontDatabase::FixedFont);
    for (const On &o : std::as_const(here)) {
        auto *w = new QWidget(m_pickedBox);
        auto *row = new QHBoxLayout(w);
        row->setContentsMargins(0, 0, 0, 0);
        const QString m = modsText(o.cap);
        auto *mods = new QLabel(m.isEmpty() ? tr("(no modifier)") : m, w);
        mods->setFont(mono);
        mods->setObjectName("Dim");
        mods->setFixedWidth(120);
        row->addWidget(mods);
        const auto *c = m_keys.command(o.id);
        row->addWidget(new QLabel(label(*c), w));
        auto *x = new QToolButton(w);
        x->setText(QStringLiteral("×"));
        x->setToolTip(tr("Remove this key from the command"));
        connect(x, &QToolButton::clicked, this, [this, id = o.id, k = o.k] {
            QTimer::singleShot(0, this, [this, id, k] {
                const int slot = static_cast<int>(m_keys.keys(id).indexOf(k));
                if (slot < 0)
                    return;
                remember();
                m_keys.remove(id, slot);
                changed();
            });
        });
        row->addWidget(x);
        row->addStretch(1);
        m_pickedLayout->addWidget(w);
    }
}

void ShortcutsDialog::updateFooter() {
    m_undoButton->setEnabled(!m_undo.isEmpty());
    bool any = false;
    if (m_picked)
        for (const Shortcuts::Command &c : m_keys.commands())
            for (const QKeySequence &k : m_keys.keys(c.id))
                any |= capOf(k).key == m_picked;
    m_clearButton->setEnabled(any);
    m_clearButton->setToolTip(m_picked ? tr("Take %1 off every command, with any modifier").arg(keyName(m_picked))
                                       : tr("Pick a key on the keyboard first"));
    m_resetButton->setEnabled(m_keys.isCustom());
    const int n = m_keys.conflicts();
    m_conflictLink->setVisible(n > 0);
    const QString text = n == 1 ? tr("1 key used twice") : tr("%1 keys used twice").arg(n);
    m_conflictLink->setText(QStringLiteral("<a href=\"#\" style=\"color:%1\">%2</a>").arg(accentAlt().name(), text.toHtmlEscaped()));
}
