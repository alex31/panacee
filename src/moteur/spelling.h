// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "lexicon.h"
#include <mutex>

namespace Moteur {

// Arbre des préfixes du lexique parcouru en profondeur. Chaque préfixe
// partage une ligne de la matrice des distances entre tous ses descendants.
class SpellingIndex {
public:
    explicit SpellingIndex(const Lexicon &lexicon) : m_lexicon(lexicon) {}
    std::vector<std::pair<float, int>> nearby(const QString &word, float limit) const;
    static float distance(const QString &word, const QString &candidate, float limit);

private:
    struct Node {
        int end = -1; // premier nœud après le sous-arbre
        int form = -1;
        QChar letter, base;
        uint8_t depth = 0, shortest = 0, longest = 0;
    };
    void build() const;
    const Lexicon &m_lexicon;
    mutable std::once_flag m_ready;
    mutable std::vector<Node> m_nodes;
};

} // namespace Moteur
