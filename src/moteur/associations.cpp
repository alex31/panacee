// SPDX-License-Identifier: GPL-3.0-or-later
#include "associations.h"
#include "sentence.h"
#include <algorithm>
#include <QList>

namespace Moteur {

void Associations::load(const QByteArray &data)
{
    m_people.clear();
    m_objects.clear();
    m_modifiers.clear();
    const auto hashField = [](const QByteArray &field) {
        return hashOf(std::string_view(field.constData(), size_t(field.size())));
    };
    for (const auto &line : data.split('\n')) {
        const auto fields = line.split('\t');
        if (fields.size() == 2 && fields[0] == "personne") {
            m_people.push_back(hashField(fields[1]));
        } else if (fields.size() == 3 && (fields[0] == "objet" || fields[0] == "adj")) {
            auto &values = fields[0] == "objet" ? m_objects : m_modifiers;
            values.push_back(mix(hashField(fields[1]), hashField(fields[2])));
        }
    }
    for (auto *values : {&m_people, &m_objects, &m_modifiers})
        std::sort(values->begin(), values->end());
}

static bool match(const Lexicon &lexicon, const std::vector<uint64_t> &values, int noun, int other, Pos kind)
{
    if (noun < 0 || values.empty()) return false;
    for (auto n = lexicon.begin(noun); n != lexicon.end(noun); ++n) {
        if (n->pos != Noun) continue;
        const auto first = hashOf(lexicon.lemma(n->lemma));
        if (kind == Noun) {
            if (std::binary_search(values.begin(), values.end(), first)) return true;
        } else if (other >= 0) {
            for (auto a = lexicon.begin(other); a != lexicon.end(other); ++a)
                if (a->pos == kind && std::binary_search(values.begin(), values.end(), mix(first, hashOf(lexicon.lemma(a->lemma)))))
                    return true;
        }
    }
    return false;
}

bool Associations::person(const Lexicon &lexicon, int noun) const { return match(lexicon, m_people, noun, -1, Noun); }
bool Associations::object(const Lexicon &lexicon, int noun, int verb) const { return match(lexicon, m_objects, noun, verb, Verb); }
bool Associations::modifier(const Lexicon &lexicon, int noun, int adjective) const { return match(lexicon, m_modifiers, noun, adjective, Adj); }

} // namespace Moteur
