// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <QList>
#include <QSqlDatabase>
#include <QStringList>

namespace Dico {

struct Example { QString text, source; };

struct Sense {
    QString text;
    QStringList marks; // domaine, niveau de langue…
    int level = 0;     // sous-sens
    QList<Example> examples;
};

struct Word { QString text, note; };

struct WordGroup {
    QString sense; // « animal », « sens 2 »…
    QList<Word> words;
};

struct Entry {
    QString word, nature, details, pronunciation, etymology;
    bool aspirated = false;                    // h aspiré
    QList<std::pair<QString, QString>> forms;  // « pluriel », « chevaux »
    QList<Sense> senses;
    QList<WordGroup> synonyms, antonyms, hypernyms, hyponyms, derived, related, proverbs, paronyms;
    QStringList notes;
};

struct Collocation { QString word, phrase, example; };

struct CollocationGroup {
    QString nature, title;
    QList<Collocation> items;
};

struct Article {
    QString word;
    QList<Entry> entries;
    QList<CollocationGroup> collocations;
};

struct Hit {
    qint64 id = 0;
    QString word;
    QString form; // forme fléchie reconnue, vide si c'est le mot lui-même
};

// Base produite par outils/dictionnaire/construire.sh. À utiliser depuis un seul fil.
class Dictionary {
public:
    static QString defaultPath(); // vide si introuvable
    // Clé de recherche : sans accents, majuscules, traits d'union ni apostrophes.
    static QString key(const QString &text);

    explicit Dictionary(const QString &path = defaultPath());
    ~Dictionary();
    Dictionary(const Dictionary &) = delete;
    Dictionary &operator=(const Dictionary &) = delete;

    bool isOpen() const { return m_open; }
    QString error() const { return m_error; }
    QString property(const QString &name) const; // date, nombre d'articles…

    QList<Hit> find(const QString &text) const; // la meilleure fiche d'abord
    QStringList suggestions(const QString &beginning, int limit = 12) const;
    QStringList similar(const QString &text, int limit = 8) const; // mot inconnu : orthographes proches
    Article article(qint64 id) const;

private:
    QList<Hit> findExactly(const QString &text) const;
    QString m_connection, m_error;
    bool m_open = false;
};

} // namespace Dico
