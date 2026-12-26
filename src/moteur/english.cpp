// SPDX-License-Identifier: GPL-3.0-or-later
#include "english.h"
#include "clauses.h"
#include "engine.h"
#include <QCoreApplication>
#include <QFile>
#include <algorithm>
#include <unordered_set>

using namespace Qt::StringLiterals;

namespace Moteur {

std::shared_ptr<const English> English::load(const QString &directory)
{
    if (directory.isEmpty()) return {};
    const auto read = [&](const QString &name) {
        QFile f(directory + u'/' + name);
        return f.open(QIODevice::ReadOnly) ? qUncompress(f.readAll()) : QByteArray();
    };
    auto e = std::shared_ptr<English>(new English);
    qsizetype pos = 0;
    if (!e->m_lexicon.load(read(u"lexique.bin"_s)) || !e->m_lexicon.size()
        || !e->m_parser.load(read(u"analyseur.bin"_s), pos))
        return {};
    QFile rules(directory + u"/regles.txt"_s);
    if (rules.open(QIODevice::ReadOnly))
        if (QString error; !e->m_rules.load(QString::fromUtf8(rules.readAll()), &error))
            qWarning("%s", qPrintable(error));
    return e;
}

std::shared_ptr<const English> English::instance()
{
    static const auto engine = load(Engine::dataDirectory(u"en"_s));
    return engine;
}

namespace {

using Words = std::unordered_set<std::string_view>;
using Pair = std::pair<std::string_view, std::string_view>;

constexpr Pair auxiliaries[] = {
    {"is", "are"}, {"was", "were"}, {"has", "have"}, {"does", "do"},
    {"isn't", "aren't"}, {"wasn't", "weren't"}, {"hasn't", "haven't"}, {"doesn't", "don't"}
};

// Les collectifs admettent notamment l'accord selon le sens en anglais britannique.
const Words collectives = {"team", "staff", "government", "group", "committee", "majority", "family", "number", "percent",
    "pair", "police", "series", "data", "company", "management", "public", "class", "population", "couple", "band", "crew",
    "cavalry", "jury", "faculty", "board", "audience", "council", "squad", "army", "union", "press", "court", "media",
    "party", "administration", "club", "minority", "headquarters", "species", "means", "proportion", "lot", "variety",
    "aircraft", "spacecraft", "sheep", "deer", "fish", "offspring"};

const Words modals = {"can", "could", "may", "might", "must", "ought", "shall", "should", "will", "would",
    "can't", "cannot", "couldn't", "mightn't", "mustn't", "shan't", "shouldn't", "won't", "wouldn't"};
const Words simpleSubjects = {"he", "she", "it", "i", "we", "you", "they", "everyone", "somebody", "someone", "everybody", "nobody"};
const Words have = {"have", "has", "had", "haven't", "hasn't", "hadn't", "i've", "you've", "we've", "they've"};
const Words doAux = {"do", "did", "does", "don't", "doesn't", "didn't"};
const Words be = {"am", "is", "are", "was", "were", "been", "be", "being", "isn't", "aren't", "wasn't", "weren't"};

QString utf(std::string_view word)
{
    return QString::fromUtf8(word.data(), qsizetype(word.size()));
}

class Reader {
public:
    Reader(const Sentence &s, const Lexicon &lexicon, const Parser &parser)
        : s(s), lexicon(lexicon), parser(parser), n(int(s.size())), resumed(s.size(), -1) {}

    void check(std::vector<Finding> &out)
    {
        for (const Insertion &r : insertions(s, lexicon, parser, Lang::English)) {
            const Sentence brief = r.without(s, parser);
            const int v = r.position(r.verb);
            const int sub = Reader(brief, lexicon, parser).subject(v);
            if (sub >= 0 && sub < r.begin)
                resumed[size_t(r.verb)] = sub;
        }
        for (int i = 0; i < n; ++i) {
            const Token &t = s[i];
            if (t.text.isEmpty() || !t.text[0].isLetter() || (t.text.size() > 1 && t.text.isUpper())) continue;
            Suggestion f = usage(i);
            if (f.form.isEmpty()) f = governed(i);
            if (f.form.isEmpty()) f = agreement(i);
            if (f.form.isEmpty()) continue;
            if (t.text[0].isUpper()) f.form[0] = f.form[0].toUpper();
            if (t.text.contains(QChar(0x2019))) f.form.replace(u'\'', QChar(0x2019));
            if (f.form != t.text)
                out.push_back({t.start, int(t.text.size()), t.text, f.form, f.category, f.why, {}, 1});
        }
    }

private:
    struct Suggestion { QString form, why; QString category = u"accord"_s; };
    const Sentence &s;
    const Lexicon &lexicon;
    const Parser &parser;
    int n;
    std::vector<int> resumed;

    const std::string &word(int i) const { return s[size_t(i)].lower; }
    const QString &tag(int i) const { return parser.tags()[s[size_t(i)].tag]; }
    const QString &label(int i) const { return parser.labels()[s[size_t(i)].label]; }
    bool has(int i, auto test) const
    {
        const int f = s[size_t(i)].form;
        return f >= 0 && std::any_of(lexicon.begin(f), lexicon.end(f), test);
    }
    bool verb(int i, int mode) const
    {
        return has(i, [&](const Analysis &a) { return a.pos == Verb && (a.modes & mode); });
    }

    // Choisir une flexion du même lemme. Si deux lectures de même fréquence
    // proposent des solutions différentes, le contexte ne suffit pas.
    QString inflect(int i, int source, int target, int person = 0) const
    {
        const int written = s[size_t(i)].form;
        if (written < 0) return {};
        int best = -1, frequency = -1;
        bool tie = false;
        for (auto a = lexicon.begin(written); a != lexicon.end(written); ++a) {
            if (a->pos != Verb || !(a->modes & source)) continue;
            const auto [first, last] = lexicon.lemmaForms(a->lemma);
            for (auto f = first; f != last; ++f) {
                const auto valid = [&](const Analysis &b) {
                    return a->lemma == b.lemma && b.pos == Verb && (b.modes & target) && (!person || (b.persons & person));
                };
                if (std::none_of(lexicon.begin(*f), lexicon.end(*f), valid)) continue;
                if (*f == written) return {};
                const auto text = lexicon.text(*f);
                if (target == Inf && text != lexicon.lemma(a->lemma)) continue;
                if (text.size() <= 1 || text.find_first_not_of("abcdefghijklmnopqrstuvwxyz") != std::string_view::npos) continue;
                const int weight = lexicon.form(*f).frequency;
                if (weight > frequency) {
                    best = *f;
                    frequency = weight;
                    tie = false;
                } else if (weight == frequency && best != *f) {
                    tie = true;
                }
            }
        }
        return best >= 0 && !tie ? utf(lexicon.text(best)) : QString();
    }

    int numberOf(int sub) const
    {
        const auto &w = word(sub);
        static const Words singular = {"he", "she", "it", "this", "that", "someone", "everyone", "somebody", "everybody", "anybody",
            "anyone", "nobody", "nothing", "something", "everything", "anything", "each", "one"};
        static const Words plural = {"they", "we", "you", "these", "those", "both", "many", "several", "people", "children"};
        if (sub >= 3 && word(sub - 2) == "in" && (word(sub - 3) == "one" || word(sub - 3) == "1")) return 0;
        if (sub >= 4 && word(sub - 2) == "of" && word(sub - 3) == "out") return 0;
        if (singular.contains(w)) return Sing;
        if (plural.contains(w)) return Plur;
        if (w == "number" && sub > 0 && word(sub - 1) == "the") return Sing;
        if (w == "number" && sub > 0 && word(sub - 1) == "a" && sub + 1 < n && word(sub + 1) == "of") return Plur;
        if (collectives.contains(w)) return 0;
        const auto &token = s[size_t(sub)];
        if ((tag(sub) == u"PROPN" || (tag(sub) == u"PRON" && token.form < 0))
            && token.text[0].isUpper() && !token.text.isUpper() && !w.ends_with("s") && w.find('\'') == std::string::npos
            && (sub == 0 || (tag(sub - 1) != u"CCONJ" && tag(sub - 1) != u"ADP"))) {
            int start = sub;
            while (start && tag(start - 1) == u"PROPN") --start;
            if (start && (tag(start - 1) == u"CCONJ" || tag(start - 1) == u"ADP")) return 0;
            return Sing;
        }
        if (tag(sub) != u"NOUN") return 0;
        int number = 0;
        const int f = token.form;
        if (f < 0 && sub > 0) {
            const auto &d = word(sub - 1);
            if (d == "this" || d == "a" || d == "an" || d == "each" || d == "every") return Sing;
            if (d == "those" || d == "these" || d == "many" || d == "several") return Plur;
        }
        if (f >= 0)
            for (auto a = lexicon.begin(f); a != lexicon.end(f); ++a)
                if (a->pos == Noun) number |= a->gn & (Sing | Plur);
        // Certains pluriels réguliers ne figurent que comme verbes dans
        // le lexique (« charts »). Vérifier le nom de base et le déterminant.
        if (!number && sub > 0 && determiner(sub - 1) && w.size() > 3 && w.ends_with("s")
            && !w.ends_with("ss") && !w.ends_with("ics") && w != "news") {
            const auto nominal = [&](const std::string &base) {
                const int singular = lexicon.find(base);
                return singular >= 0 && std::any_of(lexicon.begin(singular), lexicon.end(singular),
                    [](const Analysis &a) { return a.pos == Noun && (a.gn & Sing); });
            };
            if (nominal(w.substr(0, w.size() - 1)) || (w.ends_with("ies") && nominal(w.substr(0, w.size() - 3) + "y"))
                || (w.ends_with("es") && nominal(w.substr(0, w.size() - 2))))
                return Plur;
        }
        if (number == (Sing | Plur) && w.ends_with("s") && !w.ends_with("ss") && w.size() > 3
            && has(sub, [&](const Analysis &a) { return a.pos == Noun && (a.gn & Plur) && lexicon.lemma(a.lemma) != w; })) return Plur;
        if (number == Sing && w.size() > 3 && w.ends_with("s") && !w.ends_with("ss")
            && lexicon.find(std::string_view(w).substr(0, w.size() - 1)) >= 0)
            return 0;
        return number == Sing || number == Plur ? number : 0;
    }

    bool determiner(int k) const
    {
        static const Words possessives = {"my", "your", "his", "her", "its", "our", "their"};
        return tag(k) == u"DET" || possessives.contains(word(k));
    }

    // Groupe nominal avec compléments. Les déterminants possessifs sont des
    // pronoms dans EWT. S'arrêter au noyau avant « of », « in », « for »…
    int nominalSubject(int i) const
    {
        int start = i;
        while (start && tag(start - 1) != u"PUNCT" && tag(start - 1) != u"SCONJ") --start;
        if (start >= i || (start > 0 && word(start - 1) == "," && tag(0) != u"ADP" && tag(0) != u"ADV")) return -1;
        int k = start, head = -1;
        if (word(k) == "one" && k + 1 < i && word(k + 1) == "of") {
            head = k++;
        } else {
            if (!determiner(k)) return -1;
            ++k;
            while (k < i && (tag(k) == u"ADJ" || label(k) == u"amod")) ++k;
            if (k >= i || tag(k) != u"NOUN") return -1;
            head = k++;
            while (k < i && tag(k) == u"NOUN") head = k++;
        }
        static const Words prepositions = {"of", "with", "for", "from", "between", "in", "on", "about", "to", "at", "under", "by"};
        // Relative réduite, comme « the survey cited in the article ».
        if (k + 1 < i && verb(k, PastPart) && prepositions.contains(word(k + 1)) && word(k + 1) != "to") ++k;
        while (k < i && prepositions.contains(word(k))) {
            ++k;
            if (k < i && determiner(k)) ++k;
            while (k < i && (tag(k) == u"NUM" || tag(k) == u"ADJ")) ++k;
            if (k >= i || (tag(k) != u"NOUN" && tag(k) != u"PROPN" && tag(k) != u"PRON")) return -1;
            ++k;
            while (k < i && (tag(k) == u"NOUN" || tag(k) == u"PROPN" || tag(k) == u"VERB-PPres")) ++k;
        }
        while (k < i && (tag(k) == u"ADV" || word(k) == "not")) ++k;
        return k == i ? head : -1;
    }

    // Coordination avec deux groupes clairement distincts. « Or », « nor »,
    // quantifieurs distributifs et noms collectifs restent hors de cette règle.
    bool compoundSubject(int i) const
    {
        if (i < 3 || resumed[size_t(i)] >= 0) return false;
        int left = i - 2;
        if (tag(i - 1) != u"PROPN" && tag(i - 1) != u"NOUN" && !simpleSubjects.contains(word(i - 1))) return false;
        if (tag(i - 1) == u"NOUN" && !determiner(left)) return false;
        if (determiner(left)) {
            if (word(left) == "each" || word(left) == "every") return false;
            --left;
        }
        if (left < 1 || word(left) != "and") return false;
        --left;
        if (tag(left) != u"NOUN" && tag(left) != u"PROPN" && !simpleSubjects.contains(word(left))) return false;
        if (left > 0 && (word(left - 1) == "every" || word(left - 1) == "each")) return false;
        if (left > 0 && determiner(left - 1)) --left;
        return left == 0 || tag(left - 1) == u"SCONJ";
    }

    int postposed(int i) const
    {
        if (i + 1 >= n) return -1;
        int k = i + 1;
        if (simpleSubjects.contains(word(k))) return k;
        if (tag(k) == u"DET") ++k;
        while (k < n && (tag(k) == u"ADJ" || tag(k) == u"NUM")) ++k;
        if (k >= n || tag(k) != u"NOUN") return -1;
        while (k + 1 < n && tag(k + 1) == u"NOUN") {
            if (doAux.contains(word(i)) && verb(k + 1, Pres) && s[size_t(i)].head == k + 1) break;
            ++k;
        }
        if (k + 1 < n && (tag(k + 1) == u"CCONJ" || word(k + 1) == ",")) return -1;
        return k;
    }

    // Dernière hypothèse quand les deux flexions sont sans sujet.
    // Dans le complément d'un nom, un nom au pluriel peut avoir été lu
    // comme un verbe à la troisième personne. Refuser toute autre proposition.
    int outerGroup(int i) const
    {
        int start = i;
        while (start > 0 && tag(start - 1) != u"PUNCT" && tag(start - 1) != u"SCONJ" && tag(start - 1) != u"CCONJ") --start;
        if (start + 4 >= i || !determiner(start) || (start > 0 && tag(start - 1) == u"CCONJ")) return -1;
        int head = start + 1;
        while (head < i && (tag(head) == u"ADJ" || tag(head) == u"ADV" || label(head) == u"amod")) ++head;
        if (head >= i || tag(head) != u"NOUN") return -1;
        while (head + 1 < i && tag(head + 1) == u"NOUN") ++head;
        if (head + 2 >= i || tag(head + 1) != u"ADP") return -1;
        for (int j = head + 2; j < i; ++j) {
            if (tag(j) == u"AUX" || tag(j) == u"VERB-Inf" || tag(j) == u"VERB-Part" || tag(j) == u"PRON" || label(j).startsWith(u"nsubj"))
                return -1;
            if (tag(j) == u"VERB" && !has(j, [](const Analysis &a) { return a.pos == Noun; })) return -1;
        }
        return head;
    }

    int subject(int i) const
    {
        if (i <= 0) return -1;
        if (word(i - 1) == "to" || modals.contains(word(i - 1))) return -1;
        if ((word(i - 1) == "anyone" || word(i - 1) == "anybody") && word(n - 1) == "?") return -1;
        if (i >= 2 && word(i - 1) == "which" && word(i - 2) == ",") return -1;
        if (word(i).starts_with("were")) {
            for (int k = 0; k < i; ++k)
                if (word(k) == "if" || word(k) == "wish" || word(k) == "whether" || word(k) == "wishes") return -1;
        }
        if (resumed[size_t(i)] >= 0) return resumed[size_t(i)];
        if ((simpleSubjects.contains(word(i - 1)) || word(i - 1) == "this" || (i == 1 && word(0) == "that"))
            && !(i > 1 && tag(i - 2) == u"ADP")) {
            if (i >= 2 && ((tag(i - 2) == u"CCONJ" && word(i - 1) == "i") || tag(i - 2) == u"ADP" || modals.contains(word(i - 2))
                || doAux.contains(word(i - 2)) || (s[i - 1].text[0].isUpper() && s[i - 2].text[0].isUpper()))) return -1;
            return i - 1;
        }
        if (i >= 2 && word(i - 1) == "who" && numberOf(i - 2)) return i - 2;
        const int named = nominalSubject(i);
        if (named >= 0) return named;
        const int owner = (label(i).startsWith(u"aux") || label(i) == u"cop") ? s[i].head : i;
        if (owner < 0) return -1;
        int sub = -1;
        for (int k = 0; k < n; ++k)
            if (s[k].head == owner && label(k).startsWith(u"nsubj")) {
                if (sub >= 0) return -1;
                sub = k;
            }
        if (sub >= 0 && (word(sub) == "who" || word(sub) == "that" || word(sub) == "which")) {
            if (label(owner) != u"acl:relcl") return -1;
            sub = s[owner].head;
        }
        if (sub < 0 && i > 1 && tag(i - 1) == u"NOUN" && determiner(i - 2)
            && (be.contains(word(i)) || have.contains(word(i)) || doAux.contains(word(i)))) sub = i - 1;
        if (sub < 0 || sub >= i) return -1;
        if (sub > 0 && s[sub].text[0].isUpper() && tag(sub) == u"NOUN") return -1;
        if (sub + 1 == i && word(sub) == "you" && sub > 0 && tag(sub - 1) == u"ADP") return -1;
        for (int k = 0; k < n; ++k) {
            if (s[k].head == sub && (label(k) == u"conj" || label(k) == u"cc" || label(k) == u"case" || (tag(k) == u"NUM" && word(k) != "one" && word(k) != "1")))
                return -1;
            if (k > sub && k < i && (word(k) == "and" || word(k) == "or" || word(k) == "nor" || word(k) == ";"
                                     || (label(k).startsWith(u"nsubj") && tag(k) == u"PRON")))
                return -1;
            if (k < i && s[k].head == owner && (label(k).startsWith(u"aux") || label(k) == u"cop")) return -1;
        }
        return sub;
    }

    Suggestion agreement(int i) const;
    Suggestion governed(int i) const;
    Suggestion usage(int i) const;
};

Reader::Suggestion Reader::agreement(int i) const
{
    const auto &w = word(i);
    const bool question = (i == 0 || (i == 1 && (word(0) == "why" || word(0) == "when" || word(0) == "where"))) && word(n - 1) == "?";
    const bool existential = i > 0 && word(i - 1) == "there" && be.contains(w);
    if (!question && !existential && (i == 0 || (tag(i) != u"VERB" && tag(i) != u"AUX" && !w.ends_with("n't")
            && resumed[size_t(i)] < 0 && !simpleSubjects.contains(word(i - 1))))) return {};
    if (modals.contains(w) || w == "be" || w == "been" || w == "being") return {};
    const auto pair = std::find_if(std::begin(auxiliaries), std::end(auxiliaries),
        [&](const Pair &p) { return w == p.first || w == p.second; });
    const bool paired = pair != std::end(auxiliaries);
    if (!paired && w != "am" && (!verb(i, Pres) || verb(i, Imperf) || w == "let")) return {};
    if (paired && compoundSubject(i)) {
        if (w == pair->first)
            return {utf(pair->second), QCoreApplication::translate("Moteur", "Deux sujets reliés par « and » appellent le pluriel.")};
        return {};
    }
    int sub = (question || existential) && paired ? postposed(i) : subject(i);
    if (sub < 0 && paired && i > 0 && !question && !existential && !w.starts_with("were")
        && (tag(i) == u"AUX" || tag(i) == u"VERB") && !modals.contains(word(i - 1))
        && !simpleSubjects.contains(word(i - 1)) && word(i - 1) != "anyone" && word(i - 1) != "anybody") {
        // La forme fautive peut à elle seule empêcher de retrouver le sujet.
        // On réessaie l'autre flexion seulement si aucune analyse n'a abouti.
        Sentence trial = s;
        trial[size_t(i)].set(utf(pair->first == w ? pair->second : pair->first), lexicon);
        parser.parse(trial);
        const int other = Reader(trial, lexicon, parser).subject(i);
        if (other >= 0 && trial[size_t(other)].tag == s[size_t(other)].tag)
            sub = other;
    }
    if (sub < 0 && paired && i >= 5 && !question && !existential && !w.starts_with("were")) sub = outerGroup(i);
    if (sub < 0) return {};
    const auto &subjectWord = word(sub);
    const bool first = subjectWord == "i";
    const int number = first ? Plur : numberOf(sub); // « I have », comme « they have »
    if (!number) return {};
    if (!paired || w == "have" || w == "do") {
        // La base est aussi le subjonctif anglais (« I suggest that he leave »).
        static const Words triggers = {"suggest", "suggests", "suggested", "require", "requires", "required", "insist", "insists", "insisted",
            "essential", "necessary", "important", "vital", "recommend", "recommended", "demand", "demanded", "lest", "rather"};
        for (int k = std::max(0, sub - 6); k < sub; ++k)
            if (triggers.contains(word(k))) return {};
    }
    QString form;
    if (w == "am" || w == "is" || w == "are")
        form = first ? u"am"_s : number == Sing ? u"is"_s : u"are"_s;
    else if (paired) {
        const bool past = w.starts_with("was") || w.starts_with("were");
        form = utf(number == Sing || (first && past) ? pair->first : pair->second);
    } else {
        if (tag(sub) == u"PROPN" && (i != sub + 1 || !label(sub).startsWith(u"nsubj")
                                    || (i + 1 < n && tag(i + 1) == u"NOUN"))) return {};
        if (resumed[size_t(i)] < 0 && (label(i) == u"obj" || tag(i - 1) == u"VERB-PPres"
            || tag(i - 1) == u"DET" || tag(i - 1) == u"ADJ" || tag(i - 1) == u"PUNCT")) return {};
        if (tag(i) != u"VERB" && resumed[size_t(i)] < 0 && (tag(i) != u"VERB-Inf" || !simpleSubjects.contains(subjectWord))) return {};
        if (i > sub + 1 && resumed[size_t(i)] < 0 && !simpleSubjects.contains(subjectWord)
            && tag(i - 1) != u"ADV" && tag(i - 1) != u"PRON" && nominalSubject(i) != sub) return {};
        if (i + 1 < n && (tag(i + 1) == u"AUX" || tag(i + 1) == u"VERB") && tag(i - 1) == u"NOUN") return {};
        if (resumed[size_t(i)] < 0 && (label(i) == u"xcomp" || label(i) == u"advcl" || label(i) == u"acl")
            && nominalSubject(i) != sub) return {};
        if (s[i].text[0].isUpper() || (i > sub + 1 && (tag(i - 1) == u"DET" || tag(i - 1) == u"CCONJ"))) return {};
        if (sub + 1 < i && resumed[size_t(i)] < 0 && !label(sub).startsWith(u"nsubj") && label(i) != u"acl:relcl") return {};
        form = inflect(i, Pres, Pres, number == Sing ? 4 : 32);
    }
    if (form.isEmpty() || form == s[size_t(i)].text.toLower()) return {};
    return {form, QCoreApplication::translate("Moteur", "Le verbe anglais s'accorde avec « %1 ».").arg(s[size_t(sub)].text)};
}

Reader::Suggestion Reader::governed(int i) const
{
    if (i < 1 || !verb(i, Finite | PastPart | Inf)) return {};
    int aux = i - 1;
    while (aux >= 0 && aux >= i - 4 && (tag(aux) == u"ADV" || word(aux) == "not")) --aux;
    // Inversion interrogative, par exemple « When does the next train leave? ».
    if (aux < 0 || !(doAux.contains(word(aux)) || have.contains(word(aux)) || modals.contains(word(aux)))) {
        for (int k = std::max(0, i - 8); k < i; ++k)
            if (s[size_t(k)].head == i && (label(k).startsWith(u"aux") || (label(k) == u"cop" && word(n - 1) == "?"))) aux = k;
    }
    if (aux < 0) return {};
    const auto &helper = word(aux);
    const auto &w = word(i);
    if (have.contains(helper)) {
        if (verb(i, PastPart) || !verb(i, Imperf) || (!tag(i).startsWith(u"VERB") && tag(i) != u"ADJ")) return {};
        if (helper == "had" && w == "better") return {};
        const QString form = inflect(i, Imperf, PastPart);
        if (!form.isEmpty())
            return {form, QCoreApplication::translate("Moteur", "Dans un temps composé, « have » appelle le participe passé."), u"conjugaison"_s};
    }
    if ((!doAux.contains(helper) && !modals.contains(helper)) || verb(i, Inf) || modals.contains(w)) return {};
    if (doAux.contains(helper) && be.contains(w)) return {}; // « All I do is… »
    if (!tag(i).startsWith(u"VERB") && !tag(i).startsWith(u"AUX")
        && !(doAux.contains(helper) && word(n - 1) == "?" && aux + 1 < i && s[aux].head == i)) return {};
    if (w == "like" || w == "better" || w == "rather" || w == "well") return {};
    QString form;
    if (be.contains(w)) form = u"be"_s;
    else if (have.contains(w)) form = u"have"_s;
    else if (doAux.contains(w)) form = u"do"_s;
    else form = inflect(i, Finite | PastPart, Inf);
    if (form.isEmpty()) return {};
    return {form, QCoreApplication::translate("Moteur", "Après l'auxiliaire « %1 », le verbe se met à la base verbale.").arg(s[size_t(aux)].text),
            u"conjugaison"_s};
}

Reader::Suggestion Reader::usage(int i) const
{
    if (i + 1 >= n) return {};
    const auto &w = word(i), &next = word(i + 1);
    const auto &nextTag = tag(i + 1);
    if (w == "of" && i > 0 && (word(i - 1) == "could" || word(i - 1) == "should" || word(i - 1) == "would"
                              || word(i - 1) == "might" || word(i - 1) == "must")
        && (verb(i + 1, PastPart) || next == "been") && next != "course")
        return {u"have"_s, QCoreApplication::translate("Moteur", "Le modal est suivi de l'auxiliaire « have »."), u"conjugaison"_s};

    if ((w == "a" || w == "an") && s[size_t(i + 1)].text[0].isLetter() && next.size() >= 2
        && next.find_first_not_of("abcdefghijklmnopqrstuvwxyz-") == std::string::npos) {
        // Le choix se fait au son. Certains h et sigles ont plusieurs lectures.
        if (next.starts_with("herb") || next.starts_with("histori") || next == "one" || next == "hotel"
            || next == "and" || next == "or" || next == "to" || next == "is" || next == "of") return {};
        const auto &text = s[size_t(i + 1)].text;
        const bool acronym = text.isUpper();
        if (acronym && text.size() > 3) return {};
        const bool silent = next.starts_with("hour") || next.starts_with("honest") || next.starts_with("honor")
            || next.starts_with("honour") || next.starts_with("heir");
        const bool consonant = next.starts_with("use") || next.starts_with("usua") || next.starts_with("uni")
            || next.starts_with("euro") || next.starts_with("ewe") || next.starts_with("one-") || next.starts_with("once")
            || next.starts_with("ufo") || next.starts_with("usb") || next.starts_with("utensil") || next.starts_with("util");
        if (next.starts_with("uni") && !(next.starts_with("unit") || next.starts_with("univers") || next.starts_with("uniform")
              || next.starts_with("union") || next.starts_with("uniqu") || next.starts_with("unif") || next.starts_with("unicor"))) return {};
        const bool vowel = acronym ? std::string_view("aefhilmnorsx").find(next[0]) != std::string_view::npos
            : silent || (!consonant && std::string_view("aeiou").find(next[0]) != std::string_view::npos);
        if ((w == "an") != vowel)
            return {vowel ? u"an"_s : u"a"_s, QCoreApplication::translate("Moteur", "L'article anglais dépend du premier son du mot suivant.")};
    }
    if ((w == "this" || w == "that") && nextTag == u"NOUN" && numberOf(i + 1) == Plur
        && i + 2 < n && (word(i + 2) == "are" || word(i + 2) == "were" || word(i + 2) == "have")
        && (w == "this" || tag(i) == u"DET"))
        return {w == "this" ? u"these"_s : u"those"_s, QCoreApplication::translate("Moteur", "Un nom pluriel appelle un démonstratif pluriel.")};
    const bool going = next == "going" && i + 2 < n && word(i + 2) == "to";
    if ((w == "your" || w == "their" || w == "there" || w == "its")
        && (going || ((w != "there" && next == "not") || (w != "there" && (next == "a" || next == "an" || next == "the"))))) {
        const auto target = w == "your" ? u"you're"_s : w == "its" ? u"it's"_s : u"they're"_s;
        return {target, QCoreApplication::translate("Moteur", "On attend ici un pronom suivi de l'auxiliaire « be »."), u"orthographe"_s};
    }
    if ((w == "it's" || w == "you're" || w == "they're") && i > 0 && nextTag == u"NOUN"
        && (tag(i - 1) == u"ADP" || tag(i - 1) == u"VERB-Part" || label(i + 1) == u"obj")
        && next != "time" && next != "day" && next != "night")
        return {w == "it's" ? u"its"_s : w == "you're" ? u"your"_s : u"their"_s,
                QCoreApplication::translate("Moteur", "Ici, le nom demande un déterminant possessif."), u"orthographe"_s};
    return {};
}

} // namespace

std::vector<Finding> English::check(const QString &text) const
{
    return m_rules.checkThen(text, [&](const QString &repaired) {
        std::vector<Finding> out;
        for (Sentence &s : tokenize(repaired, m_lexicon, Lang::English)) {
            m_parser.parse(s);
            Reader(s, m_lexicon, m_parser).check(out);
        }
        return out;
    });
}

} // namespace Moteur
