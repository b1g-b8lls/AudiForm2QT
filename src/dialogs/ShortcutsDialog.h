// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.
// Adapted from AudiForm 2's app/src/shortcuts_ui.rs.
#pragma once

#include <QDialog>
#include <QKeySequence>
#include <QVector>

#include "Shortcuts.h"

class QComboBox;
class QLabel;
class QLineEdit;
class QPushButton;
class QScrollArea;
class QToolButton;
class QVBoxLayout;
class QWidget;
class MainWindow;
class KeyboardPicture;

// Edit > Keyboard Shortcuts, as upstream's window: presets (the built-in
// sets, read only, and the user's own, with Save As and Delete), a picture
// of the keyboard showing which keys are taken (click a key to see every
// command on it with any modifier; drag a command onto a key to give it
// that key), the list of commands to search and rebind, Undo, Clear, Reset
// to Preset and Copy to Clipboard. A key already taken asks whether to
// move it. Every change takes effect (and is saved) at once.
class ShortcutsDialog : public QDialog {
    Q_OBJECT
public:
    explicit ShortcutsDialog(MainWindow *window);

    Shortcuts &keys() { return m_keys; }
    // For tests and the keyboard picture: give `id` key `k` in `slot` (past
    // the end adds one); asks first when another command has it. True when
    // it changed at once.
    bool assign(const QString &id, int slot, const QKeySequence &k);
    // The question asked about a taken key ("" when none), and its answer.
    QString pendingText() const;
    void answerPending(bool move);
    // Waits for the next key for (id, slot).
    void capture(const QString &id, int slot);
    bool capturing() const { return !m_captureId.isEmpty(); }
    void choosePreset(const QString &name);
    bool saveAs(const QString &name);
    void deletePreset(const QString &name);
    void undo();
    bool canUndo() const { return !m_undo.isEmpty(); }
    void pickKey(int qtKey); // a key on the picture (0: none)
    int pickedKey() const { return m_picked; }
    void clearPicked(); // Clear: the picked key off every command
    void setSearch(const QString &text);
    void setClashesOnly(bool on);
    // The commands the list shows now, by id.
    QStringList shownCommands() const;

    // The key cap a key sits on and the modifiers it needs there (| is
    // Shift+\ and so on), as upstream's cap_of.
    struct Cap {
        int key = 0;
        bool ctrl = false, alt = false, shift = false;
    };
    static Cap capOf(const QKeySequence &k);
    // A key pressed while capturing, as it is kept: a shifted symbol (|,
    // +, :, ?...) without its Shift, as the defaults have them.
    static QKeySequence fromPress(int key, Qt::KeyboardModifiers mods);

protected:
    void keyPressEvent(QKeyEvent *e) override;
    void closeEvent(QCloseEvent *e) override;

private:
    friend class KeyboardPicture;
    void remember();
    void changed(); // apply, save, redraw
    void rebuildPresets();
    void rebuildList();
    void rebuildPicked();
    void updateFooter();
    QString label(const Shortcuts::Command &c) const;
    QString group(const Shortcuts::Command &c) const;
    void endCapture();

    MainWindow *m_window;
    Shortcuts m_keys;
    QVector<Shortcuts::State> m_undo;
    QString m_captureId;
    int m_captureSlot = 0;
    struct Pending {
        QString id;
        int slot = 0;
        QKeySequence key;
        QStringList others;
    };
    Pending m_pending;
    bool m_hasPending = false;
    int m_picked = 0;
    QString m_search;
    bool m_onlyClashes = false;
    bool m_showCtrl = false, m_showAlt = false, m_showShift = false;

    QComboBox *m_preset = nullptr;
    QPushButton *m_delete = nullptr;
    QWidget *m_saveRow = nullptr;
    QLineEdit *m_saveName = nullptr;
    QPushButton *m_saveOk = nullptr;
    QLabel *m_saveWarn = nullptr;
    QWidget *m_deleteRow = nullptr;
    QLabel *m_deleteLabel = nullptr;
    QToolButton *m_kbToggle = nullptr;
    QWidget *m_kbBox = nullptr;
    KeyboardPicture *m_picture = nullptr;
    QWidget *m_pickedBox = nullptr;
    QVBoxLayout *m_pickedLayout = nullptr;
    QLineEdit *m_searchBox = nullptr;
    QToolButton *m_clashBox = nullptr;
    QScrollArea *m_scroll = nullptr;
    QWidget *m_pendingRow = nullptr;
    QLabel *m_pendingLabel = nullptr;
    QPushButton *m_undoButton = nullptr, *m_clearButton = nullptr, *m_resetButton = nullptr;
    QLabel *m_conflictLink = nullptr;
};
