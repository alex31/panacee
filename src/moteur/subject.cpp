// SPDX-License-Identifier: GPL-3.0-or-later
#include "subject.h"
#include <unordered_set>

using namespace Qt::StringLiterals;

namespace Moteur {

namespace {

using Words = std::unordered_set<std::string_view>;

const Words kClitics = {"ne", "n'", "me", "m'", "te", "t'", "se", "s'", "le", "la", "l'", "les", "lui", "leur", "nous", "vous", "y", "en"};
// « la plupart des gens pensent », « un groupe d'enfants joue / jouent » : les deux accords se défendent.
const Words kCollectives = {"plupart", "majorité", "minorité", "nombre", "foule", "groupe", "ensemble", "partie", "moitié", "tiers", "quart", "reste", "dizaine",
    "douzaine", "quinzaine", "vingtaine", "trentaine", "cinquantaine", "centaine", "millier", "million", "milliard", "tas", "série", "suite", "poignée", "multitude",
    "infinité", "quantité", "totalité", "sorte", "espèce", "type", "genre", "couple", "paire", "bande", "troupe", "équipe", "armée", "masse", "flot", "pourcentage",
    "pour-cent", "cohorte", "fraction", "intégralité", "quasi-totalité", "pléthore", "proportion", "cinquième", "dixième", "pour", "ribambelle", "nuée", "kyrielle", "floppée", "flopée", "collection", "variété", "combinaison"};
const Words kFractions = {"quarts", "tiers", "cinquièmes", "dixièmes", "millions", "milliards", "milliers", "centaines", "dizaines"};
const Words kInfinitiveNouns = {"pouvoir", "pouvoirs", "devoir", "devoirs", "dîner", "déjeuner", "goûter", "rire", "rires", "souvenir", "souvenirs", "être", "êtres", "savoir", "sourire", "sourires"};
// « Ce jour-là arrivent les invités » : un complément de temps ou de lieu, pas un sujet.
const Words kTimes = {"jour", "jours", "matin", "matins", "soir", "soirs", "nuit", "nuits", "année", "années", "an", "ans", "semaine", "semaines", "mois", "fois", "instant",
    "moment", "lundi", "mardi", "mercredi", "jeudi", "vendredi", "samedi", "dimanche", "heure", "heures", "minute", "minutes", "été", "hiver", "printemps", "automne", "week-end", "siècle",
    "époque", "veille", "lendemain", "côté", "part", "exemple", "après-midi", "journée", "journées", "matinée", "soirée", "temps", "façon", "manière"};

class Reader {
public:
    Reader(const Sentence &s, int verb, const Lexicon &lexicon, const Parser &parser) : s(s), v(verb), m_lexicon(lexicon), m_parser(parser) {}

    ClearSubject read()
    {
        if (w(v) == "soit")
            return {}; // « soit… soit… »
        // Du plus à gauche au plus proche : la lecture la plus longue explique le mieux la phrase.
        for (int p = std::max(0, v - 25); p < v; ++p) {
            if (!opensClause(p))
                continue;
            const ClearSubject r = subjectFrom(p);
            if (!r.persons)
                continue;
            static const Words pronouns = {"on", "il", "elle", "ils", "elles", "je", "j'", "tu", "l'on"};
            if (pronouns.contains(w(v - 1)))
                return {}; // un autre sujet, collé au verbe
            // « les projets pilotes prévus » : pas un verbe, malgré l'analyseur
            const uint8_t number = r.persons == 4 ? Sing : Plur;
            const int f = s[size_t(v)].form;
            if (f < 0 || (tag(v) != u"AUX" && w(v) != "a" && std::any_of(m_lexicon.begin(f), m_lexicon.end(f), [&](const Analysis &a) {
                    return (a.pos == Noun || a.pos == Adj || (a.pos == Verb && (a.modes & PastPart))) && (a.gn & number); })))
                return {};
            // « Ces choses, nous les partageons », « Des buissons bondit un lapin »
            for (int k = v - 1; k > r.head; --k)
                if ((w(k) == "nous" && has(8)) || (w(k) == "vous" && has(16)))
                    return {};
            if (w(p) == "des" && v + 1 < int(s.size()) && (tag(v + 1) == u"DET" || w(v + 1) == "des"))
                return {};
            return r;
        }
        return {};
    }

private:
    const std::string &w(int i) const { return s[size_t(i)].lower; }
    const QString &tag(int i) const { return m_parser.tags()[s[size_t(i)].tag]; }
    bool finite(int i) const
    {
        const QString &t = tag(i);
        return (t.startsWith(u"VERB") || t.startsWith(u"AUX")) && !t.endsWith(u"-Part") && !t.endsWith(u"-Inf") && !t.endsWith(u"-PPres");
    }
    bool has(uint8_t person) const // le verbe est à cette personne
    {
        const int f = s[size_t(v)].form;
        return f >= 0 && std::any_of(m_lexicon.begin(f), m_lexicon.end(f), [&](const Analysis &a) { return a.pos == Verb && (a.modes & Finite) && (a.persons & person); });
    }
    bool canBe(int i, auto test) const
    {
        const int f = s[size_t(i)].form;
        return f < 0 || std::any_of(m_lexicon.begin(f), m_lexicon.end(f), test);
    }
    bool qualifies(int i) const // adjectif ou participe, dans l'arbre comme au dictionnaire
    {
        return (tag(i) == u"ADJ" || tag(i) == u"VERB-Part") && canBe(i, [](const Analysis &a) { return a.pos == Adj || a.pos == Noun || (a.pos == Verb && (a.modes & PastPart)); });
    }
    uint8_t numberOf(int i, unsigned kinds) const
    {
        uint8_t gn = 0;
        if (s[size_t(i)].form >= 0)
            for (const Analysis *a = m_lexicon.begin(s[size_t(i)].form); a != m_lexicon.end(s[size_t(i)].form); ++a)
                if (kinds >> a->pos & 1) gn |= a->gn & (Sing | Plur);
        return gn;
    }
    bool is(int i, const QString &t) const { return i < v && tag(i) == t; }
    bool anyWord(int i, const Words &l) const { return i < v && l.contains(w(i)); }

    // Un sujet commence une phrase ou une proposition.
    bool opensClause(int p) const
    {
        if (p == 0)
            return true;
        static const Words openers = {";", ":", "(", "«", "\"", ",", "que", "qu'", "quand", "lorsque", "lorsqu'", "si", "puisque", "puisqu'", "car", "mais", "or",
                                      "donc", "où", "dont", "quoique", "quoiqu'", "alors", "hier", "demain", "aujourd'hui", "maintenant", "pourquoi", "comment"};
        const std::string &before = w(p - 1);
        if (before == "que" || before == "qu'") // « plus que », « ne… que », « tel que » comparent
        {
            static const Words comparing = {"plus", "moins", "autant", "aussi", "même", "mêmes", "tant", "ainsi", "meilleur", "meilleure", "meilleurs", "meilleures", "tel", "telle", "tels", "telles", "pire", "bien",
                                            "autre", "autres", "plutôt", "ne", "n'", "aussitôt"};
            if (p > 1 && (w(p - 2) == "et" || w(p - 2) == "ou"))
                return false;
            for (int k = p - 2; k >= 0; --k)
                if (comparing.contains(w(k)) && !(k == p - 2 && w(k) == "bien"))
                    return false;
        }
        if (before == "comme") // « et, comme le soulèvement est… », mais « certaines espèces, comme l'abeille »
            return p == 1 || (p > 2 && w(p - 2) == "," && (w(p - 3) == "et" || w(p - 3) == "mais" || w(p - 3) == "or" || w(p - 3) == "car"));
        if (openers.contains(before))
            return before != "," || !afterList(p - 1);
        if (before == "et" || before == "ou") // « il rit et sa sœur pleure », mais « Paul et sa sœur pleurent »
            return p == 1;
        return false;
    }
    // Virgule d'énumération : « le père, la mère, l'enfant jouent ».
    bool afterList(int comma) const
    {
        static const Words prepositions = {"dans", "sur", "sous", "pour", "avec", "sans", "en", "à", "au", "aux", "chez", "après", "avant", "pendant", "depuis", "selon", "malgré", "par", "lors",
                                           "de", "devant", "derrière", "entre", "contre", "grâce", "face", "vu", "dès"};
        int from = comma;
        while (from > 0 && w(from - 1) != "," && w(from - 1) != ";" && w(from - 1) != ":") --from;
        if (from >= comma || prepositions.contains(w(from)))
            return from > 0 && !prepositions.contains(w(0));
        bool noun = false;
        for (int i = from; i < comma; ++i) {
            if (finite(i) || kTimes.contains(w(i))) return false; // « Tous les soirs, mon grand-père »
            noun |= tag(i) == u"NOUN" || tag(i) == u"PROPN" || tag(i) == u"PRON";
        }
        return noun || from > 0;
    }

    struct Group { int end = -1, head = -1; uint8_t person = 0; bool each = false; };

    // « chacun des participants », « aucun d'eux », « la plupart des gens », « le nombre des candidats », « beaucoup de gens ».
    Group quantifier(int p) const
    {
        static const Words of = {"de", "d'", "des"};
        if (anyWord(p, {"l'"}) && anyWord(p + 1, {"un", "une"}) && anyWord(p + 2, of))
            return {p + 2, p + 1, 4, true};
        if (anyWord(p, {"chacun", "chacune", "aucun", "aucune"}) && anyWord(p + 1, of))
            return {p + 1, p, 4, true};
        if (anyWord(p, {"la"}) && anyWord(p + 1, {"plupart"}) && anyWord(p + 2, {"des", "d'"})) // « la plupart de la neige a fondu »
            return {p + 2, p + 1, 32, true};
        if (anyWord(p, {"le"}) && anyWord(p + 1, {"nombre"}) && anyWord(p + 2, of))
            return {p + 2, p + 1, 4, true};
        if (!anyWord(p, {"beaucoup", "peu", "trop", "assez", "tant", "bien"}) || !anyWord(p + 1, of))
            return {};
        int i = p + 2;
        if (anyWord(i, {"entre"}))
            return {p + 1, p, 32, true};
        while (is(i, u"ADJ"_s) && qualifies(i)) ++i;
        if (!is(i, u"NOUN"_s) || kTimes.contains(w(i)))
            return {};
        const uint8_t number = numberOf(i, 1u << Noun);
        if (number != Sing && number != Plur)
            return {};
        Group g{i + 1, i, uint8_t(number == Sing ? 4 : 32), true};
        while (g.end < v && qualifies(g.end)) ++g.end;
        return g;
    }

    // Déterminant, adjectifs, nom, adjectifs.
    Group nucleus(int p) const
    {
        Group g = quantifier(p);
        if (g.end >= 0)
            return g;
        if (is(p, u"PRON"_s)) {
            static const std::unordered_map<std::string_view, uint8_t> strong = {{"moi", 1}, {"toi", 2}, {"nous", 8}, {"vous", 16}, {"lui", 4}, {"eux", 32}, {"celui-ci", 4}, {"celle-ci", 4},
                {"celui-là", 4}, {"celle-là", 4}, {"ceux-ci", 32}, {"celles-ci", 32}, {"ceux-là", 32}, {"celles-là", 32}, {"certains", 32}, {"certaines", 32}, {"plusieurs", 32}};
            const auto f = strong.find(w(p));
            return f == strong.end() ? g : Group{p + 1, p, f->second, false};
        }
        if (is(p, u"PROPN"_s) && s[size_t(p)].text[0].isUpper() && properNumber(s, p, m_parser) == Sing) {
            int e = p + 1;
            while (is(e, u"PROPN"_s)) ++e;
            return {e, p, 4, false};
        }
        if (anyWord(p, {"tout", "toute", "tous", "toutes"})) ++p;
        int i = p;
        uint8_t number = 0;
        if (i < v && (tag(i) == u"DET" || w(i) == "des") && w(i) != "de" && w(i) != "d'" && w(i) != "quel" && w(i) != "quelle" && w(i) != "quels" && w(i) != "quelles") {
            number = numberOf(i, 1u << Det);
            ++i;
        }
        if (i < v && tag(i) == u"NUM" && w(i) != "un" && w(i) != "une") {
            if (number == Sing) return g;
            number = Plur, ++i;
        }
        if (number != Sing && number != Plur)
            return g;
        const std::string &determiner = w(p);
        while (is(i, u"ADJ"_s) && qualifies(i) && !(numberOf(i, 1u << Noun) && i + 1 < v && tag(i + 1) != u"NOUN")) ++i;
        if (i >= v || tag(i) != u"NOUN" || !(numberOf(i, 1u << Noun | 1u << Adj) & number) || kTimes.contains(w(i)))
            return g;
        if ((number == Sing && kCollectives.contains(w(i))) || kFractions.contains(w(i)))
            return g;
        if (!kInfinitiveNouns.contains(w(i)) && canBe(i, [](const Analysis &a) { return a.pos == Verb && (a.modes & Inf); }))
            return g; // « les placer »
        g.each = determiner == "chaque" || determiner == "aucun" || determiner == "aucune" || determiner == "nul" || determiner == "nulle";
        g.head = i++;
        while (i < v && (qualifies(i) || (tag(i) == u"PROPN" && s[size_t(i)].text[0].isUpper()))) ++i;
        g.end = i;
        g.person = number == Sing ? 4 : 32;
        return g;
    }

    // Compléments du nom : « du troisième étage », « des ventes et des achats », « de réduire les coûts ».
    bool complements(int &i) const
    {
        static const Words prepositions = {"de", "d'", "du", "des", "à", "au", "aux", "en", "dans", "sur", "sous", "pour", "avec", "sans", "par", "contre", "entre", "chez", "vers"};
        while (anyWord(i, prepositions)) {
            if (anyWord(i, {"d'"}) && anyWord(i + 1, {"entre"}) && anyWord(i + 2, {"nous", "vous", "eux", "elles"})) {
                i += 3;
                continue;
            }
            const bool contracted = w(i) == "du" || w(i) == "des" || w(i) == "au" || w(i) == "aux";
            ++i;
            if (anyWord(i, {"lequel", "laquelle", "lesquels", "lesquelles", "qui", "quoi"})) return false;
            if (!contracted && (is(i, u"DET"_s) || is(i, u"NUM"_s))) ++i;
            if (is(i, u"DET"_s)) return false;
            if (is(i, u"VERB-Inf"_s)) {
                ++i;
                if (is(i, u"DET"_s)) ++i;
            }
            const int from = i;
            while (i < v && (tag(i) == u"ADJ" || tag(i) == u"NUM" || tag(i) == u"NOUN" || tag(i) == u"PROPN" || tag(i) == u"VERB-Part")) ++i;
            if (i == from && !(i > 0 && tag(i - 1) == u"VERB-Inf")) return false;
            if (anyWord(i, {"et", "ou"})) {
                if (!anyWord(i + 1, prepositions) || w(i + 1) == "à") return false; // « … et le public » : autre sujet ?
                ++i;
            }
        }
        return true;
    }

    // Jusqu'au verbe : adverbes et pronoms compléments seulement.
    bool reaches(int i) const
    {
        while (i < v && tag(i) == u"ADV" && w(i) != "que" && w(i) != "plus" && w(i) != "où" && w(i) != "comment") ++i;
        while (anyWord(i, kClitics)) {
            if (tag(i) == u"DET") return false;
            ++i;
        }
        return i == v;
    }

    // « que tu as croisée hier », « qui habite ici » : une seule proposition, avec un seul verbe conjugué.
    bool relative(int i) const
    {
        if (!anyWord(i, {"que", "qu'", "qui", "dont", "où"}))
            return false;
        int verbs = 0;
        for (int k = i + 1; k < v; ++k) {
            if (anyWord(k, {",", "et", "ou", "que", "qu'", "qui", "dont", "où", "quand", "comme", "ni", "mais", "ce", "à", "si", "quel", "quelle", "quels", "quelles"}) || tag(k) == u"PUNCT" || tag(k) == u"SCONJ") return false;
            if (finite(k)) ++verbs;
        }
        const QString &last = tag(v - 1);
        // Le verbe ne doit pas appartenir à la relative : ce qui précède la clôt.
        return verbs == 1 && !anyWord(v - 1, kClitics)
            && (last == u"ADV" || last == u"VERB-Part" || (last == u"NOUN" && !anyWord(i, {"qui"})) || finite(v - 1)) && !(last == u"ADV" && w(v - 1) == "pas" && !finite(v - 2) && !tag(v - 2).endsWith(u"-Part"));
    }

    // « , fatigués par le voyage, »
    bool aside(int i) const
    {
        if (!anyWord(i, {","}) || !(is(i + 1, u"VERB-Part"_s) || is(i + 1, u"ADJ"_s) || anyWord(i + 1, {"malgré", "sans", "pourtant", "avec", "en", "très", "trop"})))
            return false;
        int k = i + 1;
        for (; k < v && w(k) != ","; ++k)
            if (finite(k) || w(k) == "et" || tag(k) == u"SCONJ" || w(k) == "qui") return false;
        return k < v && k - i < 12 && reaches(k + 1);
    }

    ClearSubject subjectFrom(int p) const
    {
        Group g = nucleus(p);
        if (g.end < 0)
            return {};
        int i = g.end;
        if (anyWord(i, {"et"}) && !(p > 0 && w(p - 1) == ",")) { // sujets coordonnés
            const Group h = nucleus(i + 1);
            if (h.end < 0 || g.each || h.each || (p > 0 && tag(g.head) == u"PRON"))
                return {};
            int e = h.end;
            const uint8_t both = g.person | h.person;
            const uint8_t person = both & (1 | 8) ? 8 : both & (2 | 16) ? 16 : 32;
            return complements(e) && reaches(e) ? ClearSubject{person, g.head} : ClearSubject{};
        }
        if (g.person != 4 && g.person != 32)
            return {}; // « moi », « nous » : l'affaire d'autres règles
        const QString &headTag = tag(g.head);
        if (w(g.head) == "lui")
            return {}; // « que lui as-tu dit »
        if (reaches(i))
            return headTag == u"PROPN" ? ClearSubject{} : ClearSubject{g.person, g.head};
        if (!complements(i))
            return {};
        if (reaches(i) || relative(i) || aside(i))
            return {g.person, g.head};
        return {};
    }

    const Sentence &s;
    const int v;
    const Lexicon &m_lexicon;
    const Parser &m_parser;
};

} // namespace

Links::Links(const Sentence &s) : children(s.size())
{
    for (size_t i = 0; i < s.size(); ++i)
        if (s[i].head >= 0)
            children[s[i].head].push_back(int(i));
}

bool Links::single(const Sentence &s, int subject, const Parser &parser) const
{
    // « les projets de Paul et de Marie » : seul le niveau du sujet compte.
    for (int d : children[subject]) {
        const auto &label = parser.labels()[s[d].label];
        if (label == u"conj" || label == u"cc" || label == u"case") return false;
    }
    return true;
}

SubjectLink Links::subject(const Sentence &s, int word, const Lexicon &lexicon, const Parser &parser) const
{
    const auto relation = [&](int k) -> const QString & { return parser.labels()[s[k].label]; };
    const bool helper = relation(word) == u"cop" || relation(word).startsWith(u"aux");
    int holder = helper && s[word].head >= 0 ? s[word].head : word;
    bool raised = false;
    for (int steps = 0; steps < 8; ++steps) {
        int sub = -1;
        for (int k : children[holder]) {
            if (!relation(k).startsWith(u"nsubj") && relation(k) != u"expl:subj") continue;
            // Une alternative de flexion peut faire remonter le deuxième
            // terme de « entre A et B » au niveau du premier sujet.
            if (sub >= 0 && k < word) {
                int between = 0, ands = 0;
                for (int j = sub + 1; j < k; ++j) {
                    const auto &w = s[j].lower;
                    if (w == "entre" || w == "between") ++between;
                    if (w == "et" || w == "and") ++ands;
                    if (w == "," || w == ";" || w == "ou" || w == "or") { between = 0; break; }
                }
                if (between == 1 && ands == 1) continue;
            }
            if (sub >= 0) return {holder};
            if (k < word && !children[k].empty()
                && std::any_of(children[k].begin(), children[k].end(), [&](int j) {
                    return relation(j) == u"case" && parser.tags()[s[j].tag] == u"ADP";
                })) continue;
            sub = k;
        }
        if (sub >= 0) {
            const auto &w = s[sub].lower;
            const bool relative = relation(holder) == u"acl:relcl" && s[holder].head >= 0
                && (w == "qui" || w == "who" || w == "that" || w == "which");
            return {holder, sub, relative ? s[holder].head : sub, raised};
        }
        // Après un complément de lieu en tête, l'analyseur peut
        // confondre le sujet postposé avec un objet. Ne retenir qu'un
        // groupe nominal, sans pronom de reprise ni autre sujet possible.
        if (parser.language() == Lang::French && holder == word && holder >= 2 && s[word].form >= 0
            && parser.tags()[s[0].tag] == u"ADP" && parser.tags()[s[word].tag] == u"VERB") {
            static const Words place = {"dans", "sur", "sous", "devant", "derrière", "au", "aux", "près", "entre"};
            static const Words movement = {"arriver", "venir", "sortir", "entrer", "pousser", "courir", "apparaître", "disparaître",
                "demeurer", "vivre", "figurer", "régner", "fleurir", "tomber", "monter", "descendre", "passer", "naître"};
            int candidate = -1;
            bool locative = false;
            for (int d : children[holder]) {
                if (d < word && (relation(d) == u"obl" || relation(d) == u"nsubj"))
                    locative |= std::find(children[d].begin(), children[d].end(), 0) != children[d].end();
                if (d > word && (relation(d) == u"obj" || relation(d) == u"xcomp")) {
                    if (candidate >= 0) return {holder};
                    candidate = d;
                }
            }
            if (locative && candidate > word + 1 && place.contains(s[0].lower) && s[candidate].form >= 0
                && std::any_of(lexicon.begin(s[word].form), lexicon.end(s[word].form), [&](const Analysis &a) {
                    return a.pos == Verb && movement.contains(lexicon.lemma(a.lemma));
                }) && std::any_of(lexicon.begin(s[candidate].form), lexicon.end(s[candidate].form),
                                   [](const Analysis &a) { return a.pos == Noun; }))
                return {holder, candidate, candidate};
        }
        const int parent = s[holder].head;
        if (parent < 0) break;
        if (relation(holder) == u"xcomp") {
            // Le sujet de « semblent être » se transmet à l'attribut.
            // Dans « elle trouve ses voisins charmants », le COD intervient.
            static const Words lifting = {"sembler", "paraître", "être", "demeurer", "devenir", "rester", "devoir", "pouvoir",
                "aller", "venir", "vouloir", "finir", "continuer", "risquer", "be", "seem", "appear", "remain"};
            const int f = s[parent].form;
            if (f < 0 || !std::any_of(lexicon.begin(f), lexicon.end(f), [&](const Analysis &a) {
                    return a.pos == Verb && lifting.contains(lexicon.lemma(a.lemma));
                })) break;
            for (int d : children[parent])
                if (relation(d) == u"obj" || relation(d) == u"iobj") return {holder};
            raised = true;
        } else if (relation(holder) != u"conj") {
            break;
        } else if (parser.tags()[s[holder].tag] == u"VERB") {
            // Si une conjonction introduit un autre groupe nominal
            // complet, ne pas reporter le sujet du verbe précédent.
            bool coordination = false, comma = false;
            for (int k = parent + 1; k < holder; ++k) {
                comma |= s[k].lower == ",";
                const auto &tag = parser.tags()[s[k].tag];
                if (tag == u"CCONJ") coordination = true;
                if (coordination && (tag == u"NOUN" || tag == u"PROPN")) return {holder};
            }
            if (!coordination && !comma) return {holder};
        }
        holder = parent;
    }
    return {holder};
}

uint8_t properNumber(const Sentence &s, int sub, const Parser &parser)
{
    if (!s[sub].text[0].isUpper()) return 0;
    const auto &word = s[sub].lower;
    if (parser.language() == Lang::French) {
        static const Words plural = {"états-unis", "etats-unis", "pays-bas", "philippines", "antilles", "alpes", "pyrénées"};
        if (plural.contains(word)) return Plur;
        if (sub && (s[sub - 1].lower == "les" || s[sub - 1].lower == "des")) return Plur;
    } else {
        static const Words plural = {"democrats", "republicans", "americans", "europeans", "britons", "russians", "germans"};
        if (plural.contains(word)) return Plur;
        if (word.ends_with("s") && !s[sub].text.isUpper() && !word.ends_with("ss")) return 0;
    }
    return Sing;
}

ClearSubject clearSubject(const Sentence &s, int verb, const Lexicon &lexicon, const Parser &parser)
{
    static const Words attributes = {"les", "des", "ces", "mes", "tes", "ses", "nos", "vos", "leurs"};
    const ClearSubject r = Reader(s, verb, lexicon, parser).read();
    // « Le problème sont les voisins » : l'usage hésite.
    if (r.persons == 4 && verb + 1 < int(s.size()) && attributes.contains(s[size_t(verb + 1)].lower) && (s[size_t(verb)].lower == "sont" || s[size_t(verb)].lower == "étaient"))
        return {};
    return r;
}

uint8_t supportedSubject(const Sentence &s, int subject, int verb, const Lexicon &lexicon, const Parser &parser)
{
    if (subject < 0 || subject == verb) return 0;
    const auto tag = [&](int i) -> const QString & { return parser.tags()[s[i].tag]; };
    const auto word = [&](int i) -> const std::string & { return s[i].lower; };
    if (tag(verb) != u"VERB" && tag(verb) != u"AUX") return 0;
    if (verb + 1 < int(s.size()) && word(verb + 1).starts_with("-")) return 0;
    const Links links(s);
    const auto link = links.subject(s, verb, lexicon, parser);
    if (link.head != subject || link.raised || !links.single(s, subject, parser)) return 0;
    for (int d : links.children[subject])
        if (parser.labels()[s[d].label] == u"nummod" && word(d) != "un" && word(d) != "une" && word(d) != "1")
            return 0; // « quatre candidat » : c'est le nom qui est fautif
    for (int d : links.children[verb])
        if (parser.labels()[s[d].label].startsWith(u"aux")) return 0;
    if (word(verb) == "soit" || word(verb) == "soient") return 0;
    if (verb + 1 < int(s.size()) && tag(verb + 1) == u"DET" && (word(verb) == "sont" || word(verb) == "étaient")) return 0;
    if (subject < verb && tag(subject) == u"PRON") {
        if (word(subject) == "nous") return 8;
        if (word(subject) == "vous") return 16;
        if (word(subject) == "je" || word(subject) == "j'") return 1;
        if (word(subject) == "tu") return 2;
        if (word(subject) == "elles" || word(subject) == "ils" || word(subject) == "ceux" || word(subject) == "celles") return 32;
        if (word(subject) == "il" || word(subject) == "elle" || word(subject) == "on" || word(subject) == "cela") return 4;
        return 0;
    }
    const bool name = tag(subject) == u"PROPN";
    if (!name && tag(subject) != u"NOUN" && !(subject > verb && tag(subject) == u"ADJ")) return 0;
    if (kCollectives.contains(word(subject)) || kFractions.contains(word(subject)) || kTimes.contains(word(subject))) return 0;
    const auto number = [&](int i, Pos pos) {
        const int f = s[i].form;
        int result = 0;
        if (f >= 0)
            for (auto a = lexicon.begin(f); a != lexicon.end(f); ++a)
                if (a->pos == pos) result |= a->gn & (Sing | Plur);
        return result;
    };
    int det = 0;
    for (int d : links.children[subject]) {
        if (parser.labels()[s[d].label] != u"det") continue;
        if (word(d) == "du" || word(d) == "d'" || (word(d) == "des" && d && subject < verb)) return 0;
        if (d && tag(d - 1) == u"ADP") return 0;
        det = number(d, Det);
        if (subject > verb && word(d) == "de" && d + 1 < subject && tag(d + 1) == u"ADJ"
            && number(d + 1, Adj) == Plur) det = Plur;
    }
    int own = number(subject, name ? Name : Noun);
    if (name && (!own || own == (Sing | Plur))) own = properNumber(s, subject, parser);
    if (!own && s[subject].text[0].isUpper()) own = det;
    const int wanted = det ? own & det : own;
    if (wanted != Sing && wanted != Plur) return 0;
    if (subject > verb) {
        // « Dans la cour jouent les enfants » : exiger une véritable
        // inversion locative, sans impersonnel ni pronom de reprise.
        if (verb < 2 || tag(0) != u"ADP" || tag(verb) != u"VERB" || !det || link.holder != verb) return 0;
        for (int j = 0; j < verb; ++j)
            if (tag(j) == u"PRON" || tag(j) == u"AUX" || tag(j) == u"VERB") return 0;
    }
    if (tag(verb) != u"AUX") {
        const int f = s[verb].form;
        if (f < 0 || std::any_of(lexicon.begin(f), lexicon.end(f), [&](const Analysis &a) {
            return (a.pos == Noun || a.pos == Adj || (a.pos == Verb && (a.modes & PastPart))) && (a.gn & wanted);
        })) return 0;
    }
    return wanted == Sing ? 4 : 32;
}

} // namespace Moteur
