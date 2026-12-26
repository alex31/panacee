// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "parser.h"

namespace Moteur {

// Le sujet UD du prédicat et le mot qui commande réellement l'accord
// diffèrent dans une relative (« les voisins qui… »).
struct SubjectLink {
    int holder, raw = -1, head = -1;
    bool raised = false;
};

struct Links {
    explicit Links(const Sentence &s);
    std::vector<std::vector<int>> children;
    SubjectLink subject(const Sentence &s, int word, const Lexicon &lexicon, const Parser &parser) const;
    bool single(const Sentence &s, int subject, const Parser &parser) const;
};

uint8_t properNumber(const Sentence &s, int sub, const Parser &parser);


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
