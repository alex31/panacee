// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "parser.h"

namespace Moteur {

// Sujet d'un verbe, lu sans l'arbre quand la phrase est limpide : « Les voisins du
// troisième étage fait… », « Mon frère et moi pars… ». S'abstient au moindre doute.
struct ClearSubject {
    uint8_t persons = 0; // 0 : on ne sait pas ; sinon une seule personne
    int head = -1;       // le nom
};
ClearSubject clearSubject(const Sentence &s, int verb, const Lexicon &lexicon, const Parser &parser);

// En dernier recours, un sujet de l’arbre dont le nombre est confirmé
// par le groupe nominal. Les collectifs et les coordinations restent ambigus.
uint8_t supportedSubject(const Sentence &s, int subject, int verb, const Lexicon &lexicon, const Parser &parser);

} // namespace Moteur
