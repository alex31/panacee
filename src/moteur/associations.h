// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "lexicon.h"

namespace Moteur {

// Des indices lexicaux, sans définitions ni exemples de phrases.
class Associations {
public:
    void load(const QByteArray &data);
    bool person(const Lexicon &lexicon, int noun) const;
    bool object(const Lexicon &lexicon, int noun, int verb) const;
    bool modifier(const Lexicon &lexicon, int noun, int adjective) const;

private:
    std::vector<uint64_t> m_people, m_objects, m_modifiers;
};

} // namespace Moteur
