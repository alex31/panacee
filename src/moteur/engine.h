// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "corrector.h"
#include <memory>

namespace Moteur {

// Lexique, analyseur et correcteur chargés ensemble. Utilisable par plusieurs fils.
class Engine {
public:
    // Chargé au premier appel, puis partagé ; nul si les données manquent.
    static std::shared_ptr<const Engine> instance();
    static QString dataDirectory(); // vide si introuvable
    static std::shared_ptr<const Engine> load(const QString &directory);
    std::vector<Finding> check(const QString &text) const { return m_corrector->check(text); }
    std::vector<float> opinions(const QString &text, const std::vector<Corrector::Proposal> &p) const { return m_corrector->opinions(text, p); }

private:
    Engine() = default;
    bool read(const QString &directory);
    Lexicon m_lexicon;
    std::unique_ptr<Confusions> m_confusions;
    Parser m_parser{m_lexicon};
    std::unique_ptr<Corrector> m_corrector;
};

} // namespace Moteur
