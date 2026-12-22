// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "resources.h"
#include <QStringList>
#include <memory>
#include <optional>
#include <unordered_map>

// Règles déclaratives de src/style/tables ; leur syntaxe est décrite en tête de pleonasmes.txt.
namespace Style {

// Un élément du motif : plusieurs possibilités, éventuellement facultatif ou interdit.
struct Element {
    std::vector<std::string> words, lemmas;
    std::vector<int> classes;   // Moteur::Pos, ou kNum, kInf, kPpas, kAny
    bool optional = false, forbidden = false, distant = false, gap = false;
};

struct Rule {
    std::vector<Element> before; // interdits juste avant
    std::vector<Element> elements;
    QStringList replacements;    // la première est la correction, sauf si `choice`
    bool choice = false;
    QString why;
    QStringList columns;         // brutes, pour les tables qui ont d'autres colonnes
};

struct Match {
    const Rule *rule = nullptr;
    int from = 0, to = 0;        // mots [from, to[
    std::vector<int> captured;   // mot de chaque élément, ou -1
};

class RuleSet {
public:
    explicit RuleSet(const QString &table);
    std::vector<Match> find(const Moteur::Sentence &s) const;
    const std::vector<Rule> &rules() const { return m_rules; }
    const QStringList &errors() const { return m_errors; } // lignes mal écrites
    // Forme verbale absente du lexique (« forwarder ») : lemme et forme équivalente de « parler ».
    std::pair<std::string, int> invented(const std::string &word) const;
    // `lemma` accordé comme le mot k ; vide si l'on ne sait pas.
    QString inflect(const Moteur::Sentence &s, int k, const Element &element, const QString &lemma) const;

private:
    Element element(QString source, const QHash<QString, QString> &groups);
    bool fits(const Element &e, const Moteur::Sentence &s, int i) const;
    bool match(const Rule &r, const Moteur::Sentence &s, size_t e, int i, std::vector<int> &captured, int &end) const;
    std::vector<Rule> m_rules;
    QStringList m_errors;
    std::unordered_map<std::string, std::vector<int>> m_byWord, m_byLemma;
    std::unordered_map<std::string, std::pair<std::string, int>> m_invented;
};

// Colle des mots en ajustant les élisions ; vide si c'est impossible sans connaître le genre.
std::optional<QString> join(const QStringList &words);

} // namespace Style
