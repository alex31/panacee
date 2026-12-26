// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <QDialog>

class QLineEdit;
class QListWidget;
class QTextBrowser;

class HelpDialog final : public QDialog {
    Q_OBJECT
public:
    enum Topic { Start, Review, Keyboard, Mouse, Dictionary, Connectors, Settings };
    static void showFor(QWidget *owner, Topic topic = Start);

private:
    explicit HelpDialog(QWidget *owner);
    void selectTopic(Topic topic);
    void render();

    QLineEdit *m_search;
    QListWidget *m_topics;
    QTextBrowser *m_page;
    Topic m_topic = Start;
};
