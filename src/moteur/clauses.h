// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "parser.h"

namespace Moteur {

// Une lecture après retrait d'une incise. origin ramène chaque mot au texte
// initial. index ne désigne que les mots du prédicat qui reprend son sujet,
// y compris ses auxiliaires, attributs et verbes coordonnés.
struct ReducedClause {
    Sentence sentence;
    std::vector<int> origin, index;
};

// De la proposition la plus intérieure à la principale.
std::vector<ReducedClause> reductions(const Sentence &s, const Lexicon &lexicon, const Parser &parser);

} // namespace Moteur
