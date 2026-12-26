// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "rules.h"
#include "usage.h"
#include "words.h"
#include <memory>

namespace Moteur {

// Lexique, analyseur et correcteur chargés ensemble. Utilisable par plusieurs fils.
class Engine {
public:
    // Chargé au premier appel, puis partagé ; nul si les données manquent.
    static std::shared_ptr<const Engine> instance();
    static QString dataDirectory(const QString &language = {}); // vide si introuvable
    static std::shared_ptr<const Engine> load(const QString &directory);
    const Lexicon &lexicon() const { return m_lexicon; }
    const Parser &parser() const { return m_parser; }
    // Les règles multi-mots d'abord ; les accords se jugent ensuite sur le texte ainsi réparé.
    std::vector<Finding> check(const QString &text) const;
    // Tournures que l'on sait justes, à ne pas corriger : [début, fin[.
    std::vector<std::pair<int, int>> correct(const QString &text) const { return m_rules.correct(text); }
    bool isCommonWord(const QString &word) const; // connu, et pas seulement comme nom propre
    std::vector<Corrector::Opinion> opinions(const QString &text, const std::vector<Corrector::Proposal> &p) const { return m_corrector->opinions(text, p); }

private:
    Engine() = default;
    bool read(const QString &directory);
    Lexicon m_lexicon;
    std::unique_ptr<Usage> m_usage;
    std::unique_ptr<Confusions> m_confusions;
    Parser m_parser{m_lexicon};
    std::unique_ptr<Corrector> m_corrector;
    Words m_words;
    Rules m_rules{m_lexicon, m_parser};
};

} // namespace Moteur
