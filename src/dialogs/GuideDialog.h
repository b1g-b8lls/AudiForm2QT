// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.
// Adapted from AudiForm 2's app/src/guide.rs, © The Audiform2 contributors,
// GPL-3.0-or-later: Getting Started, a short tour shown the first time the
// program starts, and the same material as a guide split into topics (Help >
// Getting Started). The words are upstream's own (its guide.rs compiled in
// place, through the bridge), so its translations apply; the pictures are
// in GuideScenes.
#pragma once

#include <QDialog>
#include <QList>
#include <QPointer>
#include <QStringList>

class QBoxLayout;
class QCheckBox;
class QComboBox;
class QLabel;
class QListWidget;
class QPushButton;
class QVBoxLayout;

class GuidePicture;

class GuideDialog : public QDialog {
    Q_OBJECT
public:
    // Help > Getting Started: the guide's topic list.
    static void showGuide(QWidget *parent);
    // The tour from its first page.
    static void startTour(QWidget *parent);
    // The tour is due at start-up: not yet skipped or finished
    // (QSettings "guide/seen"; the guide's box brings it back).
    static bool tourDue();
    // The window open now, if any (tests).
    static GuideDialog *current();

    struct Topic {
        QString title, scene, intro;
        QStringList steps;
    };
    struct Section {
        QString title;
        QList<Topic> topics;
    };

    bool isTour() const { return m_tour; }
    int page() const { return m_page; }
    void setPage(int k);
    int pageCount() const { return m_tourPages.size(); }

protected:
    void closeEvent(QCloseEvent *e) override;

private:
    explicit GuideDialog(QWidget *parent);
    void showTour();
    void showTopics();
    void clear();
    void tourOver(bool skipped); // ends the tour and closes the window
    void endTour(bool skipped);
    void buildTour();
    void buildGuide();
    void fillTopic(QVBoxLayout *into, const Topic &tp);
    void pickTopic(int section, int topic);
    QWidget *themePick();

    bool m_tour = false;
    bool m_over = false; // the tour has ended (do not end it again on close)
    int m_page = 0, m_section = 0, m_topic = 0;
    QList<Topic> m_tourPages;
    QList<Section> m_sections;
    QWidget *m_body = nullptr;
    GuidePicture *m_picture = nullptr;
    QVBoxLayout *m_text = nullptr;
};
