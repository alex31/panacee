// SPDX-License-Identifier: GPL-3.0-or-later
#include "clauses.h"
#include <algorithm>
#include <unordered_set>

namespace Moteur {

Sentence Insertion::without(const Sentence &s, const Parser &parser) const
{
    Sentence shortened;
    shortened.reserve(s.size() - size_t(end - begin));
    shortened.insert(shortened.end(), s.begin(), s.begin() + begin);
    shortened.insert(shortened.end(), s.begin() + end, s.end());
    parser.parse(shortened);
    return shortened;
}

namespace {
using Words = std::unordered_set<std::string_view>;

class Scanner {
public:
    Scanner(const Sentence &s, const Lexicon &lexicon, const Parser &parser, Lang language)
        : s(s), lexicon(lexicon), parser(parser), french(language == Lang::French), n(int(s.size())) {}

    std::vector<Insertion> read() const
    {
        std::vector<Insertion> out;
        // La lecture la plus englobante l'emporte pour un verbe donné.
        // Limiter le nombre de réanalyses sur les énumérations très longues.
        for (int i = 1; i + 2 < n && out.size() < 6; ++i) {
            if (!nominal(i - 1)) continue;
            const auto &w = word(i);
            Insertion r{};
            if (w == "," || w == "(" || w == "—" || w == "–")
                r = aside(i);
            else if (relative(i))
                r = embedded(i, false);
            else if (!french && tag(i - 1) == u"NOUN" && (tag(i) == u"DET" || tag(i) == u"PRON"))
                r = embedded(i, true); // « the books the teacher recommended »
            if (french && (w == "que" || w == "qu'")) {
                if (const auto link = reported(i); link.verb > 0) out.push_back(link);
            }
            if (r.verb > 0 && std::none_of(out.begin(), out.end(), [&](const Insertion &a) { return a.verb == r.verb; }))
                out.push_back(r);
        }
        return out;
    }

private:
    const Sentence &s;
    const Lexicon &lexicon;
    const Parser &parser;
    bool french;
    int n;

    const std::string &word(int i) const { return s[size_t(i)].lower; }
    const QString &tag(int i) const { return parser.tags()[s[size_t(i)].tag]; }
    bool nominal(int i) const
    {
        const auto &t = tag(i);
        if (t == u"NOUN" || t == u"PROPN" || t == u"ADJ") return true;
        static const Words heads = {"ceux", "celles", "celui", "celle", "certains", "certaines", "ceux-ci", "ceux-là",
            "those", "everyone", "someone", "one", "anyone", "everybody", "people"};
        return heads.contains(word(i));
    }
    bool relative(int i) const
    {
        static const Words fr = {"qui", "que", "qu'", "dont", "où", "lequel", "laquelle", "lesquels", "lesquelles"};
        static const Words en = {"who", "that", "which", "whom", "whose"};
        return (french ? fr : en).contains(word(i));
    }
    bool finite(int i) const
    {
        const int f = s[size_t(i)].form;
        const auto &t = tag(i);
        if (f < 0) return !french && (t == u"VERB" || t == u"AUX");
        const auto isFinite = [](const Analysis &a) { return a.pos == Verb && (a.modes & Finite); };
        if (t == u"VERB" || t == u"AUX") return std::any_of(lexicon.begin(f), lexicon.end(f), isFinite);
        if (french) return false;
        // Un prétérit régulier peut être pris pour un participe en fin de relative.
        if (i > 0 && (tag(i - 1) == u"AUX" || word(i - 1) == "to")) return false;
        if (t == u"VERB-Part" || word(i).ends_with("ed"))
            return std::any_of(lexicon.begin(f), lexicon.end(f), [](const Analysis &a) { return a.pos == Verb && (a.modes & Imperf); });
        return i > 0 && (word(i - 1) == "who" || (tag(i - 1) == u"ADV" && t == u"ADJ"))
            && std::any_of(lexicon.begin(f), lexicon.end(f), isFinite);
    }
    bool clitic(int i) const
    {
        static const Words fr = {"ne", "n'", "se", "s'", "leur", "lui", "me", "m'", "te", "t'", "y", "la", "le", "les", "l'"};
        return french && tag(i) != u"DET" && fr.contains(word(i));
    }

    Insertion aside(int i) const
    {
        const bool comma = word(i) == ",";
        const std::string_view closer = word(i) == "(" ? ")" : std::string_view(word(i));
        const int first = i + 1;
        static const Words starts = {"selon", "malgré", "contrairement", "même", "comme", "après", "sans", "avec", "en", "à", "d'", "according", "despite", "including"};
        if (comma && !relative(first) && !starts.contains(word(first)) && tag(first) != u"ADP"
            && tag(first) != u"ADJ" && tag(first) != u"VERB-Part")
            return {};
        int end = first, verbs = 0;
        for (; end < n && end - i <= 32 && word(end) != closer; ++end) {
            if (tag(end) == u"PUNCT") return {};
            if (tag(end) == u"CCONJ" && (french || word(end) != "and" || tag(first) != u"VERB-Part")) return {};
            if (finite(end)) ++verbs;
        }
        if (end >= n || word(end) != closer || end == first || verbs > 1) return {};
        if (french && verbs && !relative(first) && word(first) != "comme") return {};
        int verb = end + 1;
        while (verb < n && verb - end <= 4 && (tag(verb) == u"ADV" || clitic(verb))) ++verb;
        if (verb >= n || !finite(verb)) return {};
        return {i, end + 1, verb};
    }

    Insertion reported(int i) const
    {
        // « Les lettres que [je crois que] vous avez lues » : le premier
        // « que » reste le COD de « lues ». Exiger une relative portant
        // une complétive et un auxiliaire dans la proposition dépendante.
        static const Words bridges = {"croire", "penser", "dire", "estimer", "affirmer", "savoir", "supposer"};
        for (int j = i + 2; j < n && j <= i + 6; ++j) {
            if (word(j) != "que" && word(j) != "qu'") continue;
            const auto &v = s[size_t(j - 1)];
            if (v.form < 0 || !finite(j - 1) || parser.labels()[v.label] != u"acl:relcl" || v.head != i - 1) return {};
            if (!std::any_of(lexicon.begin(v.form), lexicon.end(v.form), [&](const Analysis &a) {
                    return a.pos == Verb && bridges.contains(lexicon.lemma(a.lemma)); })) return {};
            for (int k = j + 1; k < n && k - j <= 8; ++k) {
                if (relative(k) || tag(k) == u"PUNCT" || tag(k) == u"CCONJ") return {};
                if (!finite(k)) continue;
                const int pp = s[size_t(k)].head;
                if (tag(k) == u"AUX" && pp > k && tag(pp) == u"VERB-Part" && s[size_t(pp)].head == j - 1
                    && parser.labels()[s[size_t(pp)].label] == u"ccomp")
                    return {i + 1, j + 1, k};
                return {};
            }
            return {};
        }
        return {};
    }

    Insertion embedded(int i, bool zero) const
    {
        // Un verbe conjugué est attendu par subordonnée ouverte. Les temps
        // composés ne comptent qu'une fois. Un « et » peut reprendre le même sujet.
        int pending = 1, previous = -1;
        for (int k = i + int(!zero); k < n && k - i <= 48; ++k) {
            const auto &w = word(k);
            if (tag(k) == u"PUNCT" || w == ";" || w == ":") return {};
            if (relative(k)) {
                if (++pending > 4) return {};
                continue;
            }
            if (tag(k) == u"CCONJ") {
                if (w != "et" && w != "and") return {};
                if (k + 1 >= n) return {};
                if (relative(k + 1)) continue;
                if (pending == 0) {
                    if (!finite(k + 1)) return {};
                    ++pending;
                }
                continue;
            }
            if (tag(k) == u"SCONJ") return {};
            if (!finite(k)) continue;
            if (pending) {
                --pending;
                previous = k;
                continue;
            }
            if (previous < 0 || (tag(previous) == u"AUX" && s[size_t(previous)].head == k))
                return {};
            // Une interrogative ou une reprise explicite a son propre sujet.
            static const Words pronouns = {"je", "j'", "tu", "il", "elle", "elles", "ils", "on", "ce", "c'", "i", "he", "she", "they", "we", "you", "it"};
            if (pronouns.contains(word(k - 1)) || (!french && word(k - 1) == "to")) return {};
            int end = k;
            while (end > previous + 1 && clitic(end - 1)) --end;
            return {i, end, k};
        }
        return {};
    }
};
} // namespace

std::vector<Insertion> insertions(const Sentence &s, const Lexicon &lexicon, const Parser &parser, Lang language)
{
    return Scanner(s, lexicon, parser, language).read();
}

} // namespace Moteur
