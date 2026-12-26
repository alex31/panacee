// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "parser.h"

namespace Moteur {

// Segment inséré [begin, end[ entre un groupe nominal et le verbe qui le
// reprend. Les indices restent ceux de la phrase entière, même si deux
// relatives s'emboîtent. Le segment garde sa propre analyse grammaticale.
struct Insertion {
    int begin, end, verb;
    int position(int index) const { return index - (end - begin); }
    Sentence without(const Sentence &s, const Parser &parser) const;
};

std::vector<Insertion> insertions(const Sentence &s, const Lexicon &lexicon, const Parser &parser, Lang language);

} // namespace Moteur
