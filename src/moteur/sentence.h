// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "lexicon.h"

namespace Moteur {

inline uint64_t hashOf(std::string_view s, uint64_t h = 14695981039346656037ull)
{
    for (unsigned char c : s)
        h = (h ^ c) * 1099511628211ull;
    return h;
}

inline uint64_t mix(uint64_t a, uint64_t b)
{
    uint64_t h = (a ^ (b + 0x9e3779b97f4a7c15ull + (a << 6) + (a >> 2))) * 0xff51afd7ed558ccdull;
    return h ^ (h >> 32);
}

enum class Lang { French, English };

struct Token {
    QString text;
    int start = 0;      // position dans le texte d'origine
    std::string lower;
    uint64_t hash = 0;
    int form = -1;      // dans le lexique
    int tag = 0;        // nature décidée par l'analyseur
    int head = -1;      // -1 : racine
    int label = 0;
    uint8_t referent = 0; // genre et nombre d’un antécédent local non ambigu

    void set(const QString &t, const Lexicon &lexicon);
};

using Sentence = std::vector<Token>;

// Découpe un texte en phrases, puis en mots à la façon d'Universal Dependencies
// (« l' | arbre », « donne | -t-il »).
std::vector<Sentence> tokenize(const QString &text, const Lexicon &lexicon, Lang language = Lang::French);

// Formes que l'on confond avec celle-ci : autres accords, autres terminaisons,
// homophones. La forme elle-même vient en premier.
class Confusions {
public:
    explicit Confusions(const Lexicon &lexicon, Lang language = Lang::French);
    const std::vector<int> &of(int form) const;
    void prepare(); // calcule tout d'avance, pour un usage à plusieurs fils
    // Poids d'une faute « on voulait `right`, on a écrit `wrong` », pour en fabriquer.
    double weight(int right, int wrong) const;

private:
    bool m_ready = false;
    const Lexicon &m_lexicon;
    std::vector<std::vector<int>> m_groups;       // homophones grammaticaux
    std::vector<std::vector<int>> m_groupsOf;     // forme -> groupes (petit index trié)
    std::vector<int> m_groupForms;
    mutable std::vector<std::vector<int>> m_cache;
};

} // namespace Moteur
