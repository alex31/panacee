// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "conjugator.h"
#include "dictionary.h"
#include <QMainWindow>
#include <QTextBrowser>
#include <memory>

class QCheckBox;
class QComboBox;
class QCompleter;
class QLabel;
class QLineEdit;
class QStringListModel;
class QTabWidget;

// Page de dictionnaire : les liens et chaque mot du texte mènent à une fiche.
class WordView : public QTextBrowser {
    Q_OBJECT
public:
    explicit WordView(QWidget *parent = nullptr);
    void setPage(const QString &html, bool keepPosition = false);

signals:
    void wordClicked(const QString &word);
    void actionClicked(const QString &action); // lien « action: », par exemple « tout afficher »
    void resized();

protected:
    void mouseMoveEvent(QMouseEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;
    void leaveEvent(QEvent *event) override;
    void resizeEvent(QResizeEvent *event) override;

private:
    QTextCursor wordUnder(const QPoint &position) const;
};

// Dictionnaires hors ligne : définitions, synonymes, conjugaison, cooccurrences.
class DictionaryWindow : public QMainWindow {
    Q_OBJECT
public:
    explicit DictionaryWindow(const QString &database = Dico::Dictionary::defaultPath(), QWidget *parent = nullptr);

    void look(const QString &text); // cherche et affiche ; texte vide : champ prêt pour la saisie
    QString word() const { return m_article.word; }
    // Mot entier autour d'une position, traits d'union et apostrophes compris.
    static QString wordAt(const QString &text, qsizetype position);

protected:
    void closeEvent(QCloseEvent *event) override;
    void changeEvent(QEvent *event) override;
    bool eventFilter(QObject *watched, QEvent *event) override;

private:
    friend class TestWindow;
    enum Tab { Definitions, Synonyms, Conjugation, Collocations };
    struct Place { QString text; qint64 id; int scroll; };

    void buildUi();
    void search(const QString &text, qint64 id);
    void display(const Place &place);
    void step(int direction);
    void render();
    void renderConjugation(bool keepPosition = false);
    QString definitionsHtml() const;
    QString synonymsHtml() const;
    QString collocationsHtml() const;
    QString notFoundHtml(const QString &text) const;
    int conjugationColumns() const;
    QString conjugationHtml() const;
    WordView *view(int tab) const { return m_views[tab]; }

    Dico::Dictionary m_dictionary;
    std::shared_ptr<const Dico::Conjugator> m_conjugator;
    Dico::Article m_article;
    QList<Dico::Hit> m_hits; // autres fiches possibles pour le même texte
    QString m_text, m_verb;
    QSet<QString> m_expanded; // listes affichées en entier
    QList<Place> m_history;
    int m_place = -1;
    int m_columns = 4; // temps par ligne dans les tableaux de conjugaison
    int m_tab = Definitions; // onglet choisi, gardé quand un mot ne l'a pas

    QLineEdit *m_search;
    QStringListModel *m_suggestions;
    QCompleter *m_completer;
    QAction *m_back, *m_forward;
    QLabel *m_title, *m_subtitle, *m_credit = nullptr;
    QTabWidget *m_tabs;
    WordView *m_views[4];
    QComboBox *m_voice;
    QCheckBox *m_feminine;
    QLabel *m_verbInfo;
};
