// SPDX-License-Identifier: GPL-3.0-or-later
#include "clauses.h"
#include "subject.h"
#include <algorithm>
#include <unordered_set>

namespace Moteur {

namespace {
struct Insertion { int begin = -1, end = -1, verb = -1; };
using Words = std::unordered_set<std::string_view>;

class Scanner {
public:
    Scanner(const Sentence &s, const Lexicon &lexicon, const Parser &parser, Lang language)
        : s(s), lexicon(lexicon), parser(parser), french(language == Lang::French), n(int(s.size())) {}

    Insertion read() const
    {
        Insertion best;
        const auto consider = [&](Insertion r) {
            if (r.verb >= 0 && (best.verb < 0 || r.end < best.end || (r.end == best.end && r.begin < best.begin)))
                best = r;
        };
        for (int i = 1; i + 2 < n && (best.verb < 0 || i < best.end); ++i) {
            if (!nominal(i - 1) && word(i - 1) != "»" && word(i - 1) != "\"") continue;
            const auto &w = word(i);
            if (w == "," || w == "(" || w == "—" || w == "–") {
                consider(aside(i));
            } else if (relative(i)) {
                consider(embedded(i, false));
                if (french && (w == "que" || w == "qu'")) consider(reported(i));
            } else if (tag(i) == u"ADP" && relative(i + 1)) {
                auto r = embedded(i + 1, false);
                r.begin = i;
                consider(r);
            } else if (!french && (tag(i - 1) == u"NOUN" || tag(i - 1) == u"ADJ")
                       && (tag(i) == u"DET" || tag(i) == u"PRON" || tag(i) == u"PROPN" || s[i].text[0].isUpper())) {
                consider(embedded(i, true));
            } else if (tag(i) == u"VERB-PPres" || tag(i) == u"VERB-Part" || tag(i) == u"VERB") {
                consider(participle(i));
            }
        }
        return best;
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

    bool participial(int i) const
    {
        if (tag(i) == u"VERB-Part" || tag(i) == u"VERB-PPres") return true;
        const int form = s[i].form;
        return form >= 0 && std::any_of(lexicon.begin(form), lexicon.end(form), [](const Analysis &a) {
            return a.pos == Verb && (a.modes & (PastPart | PresPart));
        });
    }

    Insertion aside(int i) const
    {
        const bool comma = word(i) == ",";
        const std::string_view closer = word(i) == "(" ? ")" : std::string_view(word(i));
        const int first = i + 1;
        static const Words starts = {"selon", "malgré", "contrairement", "même", "comme", "après", "sans", "avec", "en", "à", "d'",
            "lui", "elle", "elles", "eux", "alors", "aujourd'hui", "now", "then", "according", "despite", "including"};
        const bool apposition = tag(first) == u"DET" || tag(first) == u"NOUN" || tag(first) == u"PROPN"
            || tag(first) == u"NUM" || s[first].text[0].isUpper();
        if (comma && !relative(first) && !starts.contains(word(first)) && tag(first) != u"ADP"
            && tag(first) != u"ADJ" && !participial(first) && !apposition) return {};
        int verbs = 0, depth = 0;
        bool relativeClause = false;
        for (int end = first; end < n && end - i <= 56; ++end) {
            const auto &w = word(end);
            if (w == ";" || w == ":" || w == "!" || w == "?") break;
            if (w == "(") ++depth;
            if (w == ")" && depth) { --depth; continue; }
            if (depth) continue;
            if (w != closer) {
                relativeClause |= relative(end);
                if (finite(end) && !(end == first && participial(first))) ++verbs;
                // Une apposition nominale ne contient pas de verbe principal.
                if (comma && verbs && !relativeClause && word(first) != "comme" && word(first) != "as"
                    && (french || !starts.contains(word(first)))) break;
                continue;
            }
            if (end == first) return {};
            int after = end + 1;
            if (!comma && after < n && word(after) == ",") ++after;
            int verb = after;
            while (verb < n && (tag(verb) == u"ADV" || clitic(verb))) ++verb;
            if (verb < n && (finite(verb) || (!french && tag(verb) == u"VERB-Inf"))) {
                // « le père, la mère, les enfants… » et « Paul, Marie et
                // Jeanne » ne sont pas des incises.
                if (apposition && comma && !relativeClause && !participial(first)
                    && parser.labels()[s[first].label] == u"conj" && s[first].head == i - 1
                    && tag(i - 1) == u"PROPN" && end == first + 1) return {};
                return {i, after, verb};
            }
            if (!comma) break;
            // Une virgule interne peut précéder un complément ou une
            // seconde relative (« ..., à l'est du pays, ... »).
            if (!relativeClause && !participial(first) && !starts.contains(word(first))) break;
        }
        return {};
    }

    Insertion participle(int i) const
    {
        // « projets visant à réduire… », « the sites controlled by… ».
        if (!participial(i) || i + 1 >= n) return {};
        if (tag(i + 1) != u"ADP" && tag(i) != u"VERB-PPres" && word(i + 1) != "to") return {};
        for (int j = i + 1; j < n && j - i <= 30; ++j) {
            if (tag(j) == u"PUNCT" || tag(j) == u"SCONJ" || relative(j)) break;
            if (finite(j)) {
                if (j <= i + 2 || tag(j - 1) == u"CCONJ" || tag(j - 1) == u"PRON") break;
                return {i, j, j};
            }
        }
        return {};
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
            const bool bare = !french && !pending && previous >= 0 && tag(k) == u"VERB-Inf"
                && tag(previous) != u"AUX" && word(k - 1) != "to" && tag(k - 1) != u"AUX";
            // Après une relative objet complète, « needs » peut aussi
            // avoir été étiqueté comme un nom pluriel. La lecture réduite
            // devra encore confirmer la présence du verbe principal.
            const bool nominalVerb = !french && !pending && previous >= 0 && k == previous + 1 && tag(k) == u"NOUN"
                && (word(i) == "that" || word(i) == "which" || parser.labels()[s[previous].label] == u"acl:relcl")
                && s[k].form >= 0
                && std::any_of(s.begin() + i + int(!zero), s.begin() + previous, [&](const Token &o) {
                    return o.head == previous && parser.labels()[o.label].startsWith(u"nsubj");
                }) && std::any_of(lexicon.begin(s[k].form), lexicon.end(s[k].form), [](const Analysis &a) {
                    return a.pos == Verb && (a.modes & Pres) && a.persons == 4;
                });
            if (!finite(k) && !bare && !nominalVerb) continue;
            if (pending) {
                --pending;
                previous = k;
                continue;
            }
            // « the workers who the manager said would arrive ... ».
            // Le modal ouvre ici la complétive du verbe de parole.
            if (!french && previous >= 0 && tag(k) == u"AUX" && k + 1 < n && tag(k + 1) == u"VERB-Inf"
                && (word(previous) == "said" || word(previous) == "thought" || word(previous) == "believed"
                    || word(previous) == "expected" || word(previous) == "says" || word(previous) == "thinks")) {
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

std::vector<ReducedClause> reductions(const Sentence &s, const Lexicon &lexicon, const Parser &parser)
{
    std::vector<ReducedClause> result;
    // La borne limite le travail sur les listes et les textes mal ponctués.
    for (int step = 0; step < 6; ++step) {
        const auto &source = result.empty() ? s : result.back().sentence;
        const auto r = Scanner(source, lexicon, parser, parser.language()).read();
        if (r.verb < 0) break;
        ReducedClause current;
        for (int k = 0; k < int(source.size()); ++k) {
            if (k >= r.begin && k < r.end) continue;
            current.origin.push_back(result.empty() ? k : result.back().origin[k]);
            current.sentence.push_back(source[k]);
        }
        auto &brief = current.sentence;
        parser.parse(brief);
        current.index.assign(s.size(), -1);
        const int v = r.verb - (r.end - r.begin);
        const auto relation = [&](int i) -> const QString & { return parser.labels()[brief[i].label]; };
        const Links links(brief);
        std::vector<int> pending{v};
        if ((relation(v).startsWith(u"aux") || relation(v) == u"cop") && brief[v].head >= 0)
            pending.push_back(brief[v].head);
        while (!pending.empty()) {
            const int k = pending.back();
            pending.pop_back();
            auto &index = current.index[current.origin[k]];
            if (index >= 0) continue;
            index = k;
            for (int child : links.children[k]) {
                if (child < v) continue;
                const auto &role = relation(child);
                if (role.startsWith(u"aux") || role == u"cop" || role == u"xcomp"
                    || (role == u"conj" && std::none_of(links.children[child].begin(), links.children[child].end(),
                        [&](int d) { return relation(d).startsWith(u"nsubj"); })))
                    pending.push_back(child);
            }
        }
        result.push_back(std::move(current));
    }
    return result;
}

} // namespace Moteur
