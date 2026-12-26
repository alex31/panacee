// SPDX-License-Identifier: GPL-3.0-or-later
#include "english.h"
#include "clauses.h"
#include "engine.h"
#include "subject.h"
#include <QCoreApplication>
#include <QFile>
#include <algorithm>
#include <optional>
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
    e->m_usage = std::make_unique<Usage>(e->m_lexicon, Lang::English);
    e->m_usage->load(read(u"correcteur.bin"_s));
    e->m_words.load(read(u"mots.bin"_s), {});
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
    {"is", "are"}, {"was", "were"}, {"has", "have"}, {"does", "do"}
};

// Les collectifs admettent notamment l'accord selon le sens en anglais britannique.
const Words collectives = {"team", "staff", "government", "group", "committee", "majority", "family", "number", "percent",
    "pair", "police", "series", "data", "company", "management", "public", "class", "population", "couple", "band", "crew",
    "cavalry", "jury", "faculty", "board", "audience", "council", "squad", "army", "union", "press", "court", "media",
    "party", "administration", "club", "minority", "headquarters", "species", "means", "proportion", "lot", "variety",
    "aircraft", "spacecraft", "sheep", "deer", "fish", "offspring"};

const Words prepositions = {"of", "with", "for", "from", "between", "in", "on", "about", "to", "at", "under", "by"};
const Words modals = {"can", "could", "may", "might", "must", "ought", "shall", "should", "will", "would",
    "ca", "wo", "sha", "'ll"};
const Words simpleSubjects = {"he", "she", "it", "i", "we", "you", "they", "everyone", "somebody", "someone", "everybody", "nobody"};
const Words have = {"have", "has", "had", "'ve"};
const Words doAux = {"do", "did", "does"};
const Words be = {"am", "is", "are", "was", "were", "been", "be", "being"};

QString utf(std::string_view word)
{
    return QString::fromUtf8(word.data(), qsizetype(word.size()));
}

class Reader {
public:
    Reader(const Sentence &s, const Lexicon &lexicon, const Parser &parser)
        : s(s), lexicon(lexicon), parser(parser), n(int(s.size())), links(s), resumed(s.size(), -1), correctedNumber(s.size()) {}

    void check(const QString &text, const Moteur::Words &known, std::vector<Finding> &out)
    {
        // Déterminer le nombre avant de traiter les verbes, y compris
        // dans une interrogation où l'auxiliaire précède le nom.
        std::vector<Suggestion> nominal(s.size());
        for (int i = 1; i < n; ++i) nominal[i] = nounAgreement(i, known);
        for (const auto &r : reductions(s, lexicon, parser)) {
            const Reader brief(r.sentence, lexicon, parser);
            for (int i = 0; i < n; ++i) {
                const int v = r.index[i];
                if (v < 0) continue;
                const int sub = brief.subject(v);
                if (sub >= 0 && sub < v) resumed[i] = r.origin[sub];
            }
        }
        for (int i = 0; i < n; ++i) {
            const Token &t = s[i];
            if (t.text.isEmpty() || !t.text[0].isLetter() || (t.text.size() > 1 && t.text.isUpper())) continue;
            if (word(i) == "n't" || word(i).starts_with("'")) continue;
            Suggestion f = std::move(nominal[i]);
            if (f.form.isEmpty()) f = construction(i);
            if (f.form.isEmpty()) f = usage(i);
            if (f.form.isEmpty()) f = governed(i);
            if (f.form.isEmpty()) f = agreement(i);
            if (f.form.isEmpty()) f = spelling(i, known);
            if (f.form.isEmpty()) continue;
            QString error = t.text;
            if (f.count > 1) {
                i += f.count - 1;
                error = text.mid(t.start, s[i].start + s[i].text.size() - t.start);
            } else if (i + 1 < n && t.start + t.text.size() == s[i + 1].start && word(i + 1) == "n't") {
                const auto &suffix = s[++i].text;
                error += suffix;
                if (f.form == u"am") f.form = u"am not"_s;
                else f.form += suffix;
            }
            if (t.text[0].isUpper()) f.form[0] = f.form[0].toUpper();
            if (error.contains(QChar(0x2019))) f.form.replace(u'\'', QChar(0x2019));
            if (f.form != error)
                out.push_back({t.start, int(error.size()), error, f.form, f.category, f.why, {}, 1});
        }
    }

private:
    struct Suggestion { QString form, why; QString category = u"accord"_s; int count = 1; };
    const Sentence &s;
    const Lexicon &lexicon;
    const Parser &parser;
    int n;
    Links links;
    std::vector<int> resumed;
    std::vector<uint8_t> correctedNumber;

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

    int numberOf(int sub, bool nominal = false) const
    {
        if (correctedNumber[sub]) return correctedNumber[sub];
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
        if (w.ends_with("species") || w.ends_with("series")) return 0;
        // « CUPS is », « "sensors" reads », « 300 °C » : un sigle, un nom cité ou un symbole.
        if (s[sub].text.isUpper() && (w.size() == 1 || w.ends_with("s"))) return 0;
        static const Words quotes = {"\"", "“", "”", "`", "'", "‘", "’"};
        if (sub > 0 && sub + 1 < n && quotes.contains(word(sub - 1)) && quotes.contains(word(sub + 1))) return 0;
        if (sub > 0 && word(sub - 1) == "united" && (w == "states" || w == "nations")) return Sing;
        if (sub > 0 && s[sub].text[0].isUpper() && w.ends_with("s") && !determiner(sub - 1)
            && tag(sub - 1) != u"ADJ" && tag(sub - 1) != u"PUNCT" && !s[sub].text.isUpper()) return 0;
        const auto &token = s[size_t(sub)];
        if (tag(sub) == u"PROPN" && token.text[0].isUpper()) {
            if (w.ends_with("s") && !w.ends_with("ss") && has(sub, [](const Analysis &a) {
                    return a.pos == Noun && (a.gn & Plur);
                })) return Plur;
            return properNumber(s, sub, parser);
        }
        if (tag(sub) != u"NOUN" && !nominal) return 0;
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
        while (start && tag(start - 1) != u"PUNCT" && (tag(start - 1) != u"SCONJ" || prepositions.contains(word(start - 1)))) --start;
        if (start >= i || (start > 0 && word(start - 1) == "," && tag(0) != u"ADP" && tag(0) != u"ADV")) return -1;
        if (start > 0 && word(start - 1) == ".") return -1; // « from M. tuberculosis include »
        int k = start, head = -1;
        if (word(k) == "one" && k + 1 < i && word(k + 1) == "of") {
            head = k++;
        } else {
            if (determiner(k)) ++k;
            while (k < i && (tag(k) == u"ADJ" || label(k) == u"amod")) ++k;
            if (k >= i || (tag(k) != u"NOUN" && tag(k) != u"PROPN")) return -1;
            head = k++;
            while (k < i && (tag(k) == u"NOUN" || tag(k) == u"PROPN")) head = k++;
            // Le possessif peut avoir un nombre différent de celui du
            // sujet (« the managers' assistant », « the manager’s files »).
            if (k + 1 < i && word(k) == "'s" && (label(k) == u"case" || tag(k) == u"PART")) {
                ++k;
                while (k < i && tag(k) == u"ADJ") ++k;
                if (k >= i || tag(k) != u"NOUN") return -1;
                head = k++;
                while (k < i && tag(k) == u"NOUN") head = k++;
            }
        }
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
        return k == i && links.single(s, head, parser) ? head : -1;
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
        if (word(k) == "n't" && ++k >= n) return -1;
        if (simpleSubjects.contains(word(k)) || word(k) == "people") return k;
        if (s[k].text[0].isUpper() && k + 1 < n && s[k + 1].text[0].isUpper()) return -1;
        if (tag(k) == u"DET") ++k;
        if (k < n && collectives.contains(word(k))) return -1;
        while (k < n && (tag(k) == u"ADJ" || tag(k) == u"NUM")) ++k;
        if (k >= n || tag(k) != u"NOUN") return -1;
        while (k + 1 < n && tag(k + 1) == u"NOUN") {
            if (doAux.contains(word(i)) && verb(k + 1, Pres)
                && (s[i].head == k + 1 || (label(k).startsWith(u"nsubj") && label(k + 1).startsWith(u"nsubj")))) break;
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
        if (word(i - 1) == "to" || modals.contains(word(i - 1)) || word(i - 1) == ":" || word(i - 1) == ";"
            || word(i - 1) == "..." || word(i - 1) == "or" || word(i - 1) == "nor") return -1;
        if ((word(i - 1) == "anyone" || word(i - 1) == "anybody") && word(n - 1) == "?") return -1;
        if (i >= 2 && word(i - 1) == "which" && word(i - 2) == ",") return -1;
        if (word(i).starts_with("were")) {
            for (int k = 0; k < i; ++k)
                if (word(k) == "if" || word(k) == "wish" || word(k) == "whether" || word(k) == "wishes") return -1;
        }
        if (resumed[size_t(i)] >= 0) return resumed[size_t(i)];
        if ((simpleSubjects.contains(word(i - 1)) || word(i - 1) == "this" || (i == 1 && word(0) == "that"))
            && !(i > 1 && (tag(i - 2) == u"ADP" || prepositions.contains(word(i - 2))))) {
            if (i >= 2 && ((tag(i - 2) == u"CCONJ" && word(i - 1) == "i") || tag(i - 2) == u"ADP" || modals.contains(word(i - 2))
                || doAux.contains(word(i - 2)) || (s[i - 1].text[0].isUpper() && s[i - 2].text[0].isUpper()))) return -1;
            return i - 1;
        }
        if (i >= 2 && word(i - 1) == "who" && numberOf(i - 2)) return i - 2;
        const int named = nominalSubject(i);
        if (named >= 0) return named;
        const int owner = (label(i).startsWith(u"aux") || label(i) == u"cop") ? s[i].head : i;
        if (owner < 0) return -1;
        const auto link = links.subject(s, i, lexicon, parser);
        if (link.raised) return -1;
        int sub = link.head;
        if (sub >= 0 && !links.single(s, sub, parser)) return -1;
        if (sub < 0 && i > 1 && tag(i - 1) == u"NOUN" && determiner(i - 2)
            && (be.contains(word(i)) || have.contains(word(i)) || doAux.contains(word(i)))) sub = i - 1;
        if (sub < 0 || sub >= i) return -1;
        if (sub + 1 == i && word(sub) == "you" && sub > 0
            && (tag(sub - 1) == u"ADP" || prepositions.contains(word(sub - 1)))) return -1;
        if (word(sub) == "i" && i > sub + 1 && std::any_of(s.begin() + sub + 1, s.begin() + i, [&](const Token &t) {
                const auto &pos = parser.tags()[t.tag];
                return pos == u"VERB" || pos == u"AUX" || pos == u"CCONJ" || pos == u"SCONJ";
            })) return -1;
        for (int k = 0; k < n; ++k) {
            if (s[k].head == sub && tag(k) == u"NUM" && word(k) != "one" && word(k) != "1") return -1;
            if (k < i && s[k].head == owner && (label(k).startsWith(u"aux") || label(k) == u"cop")) return -1;
        }
        return sub;
    }

    Suggestion nounAgreement(int i, const Moteur::Words &known);
    bool grounded(int i, int sub) const;
    bool linked(int i, int sub) const;
    bool doubtful(int i, int sub, bool paired) const;
    Suggestion agreement(int i) const;
    Suggestion governed(int i) const;
    Suggestion usage(int i) const;
    std::optional<bool> vowel(int i) const;
    Suggestion construction(int i) const;
    Suggestion spelling(int i, const Moteur::Words &known) const;
};

// Nombre du nom imposé par un déterminant. Les mesures employées comme
// qualificatifs et les composés (« a sales report ») demandent une autre
// lecture. Ne pas modifier le nom dans ces constructions.
Reader::Suggestion Reader::nounAgreement(int i, const Moteur::Words &known)
{
    const auto &w = word(i);
    if (!i || !s[i].text[0].isLower() || w.size() < 3 || tag(i) == u"PROPN" || tag(i) == u"PUNCT"
        || w.find_first_not_of("abcdefghijklmnopqrstuvwxyz") != std::string::npos) return {};
    static const Words singular = {"a", "an", "each", "every"};
    static const Words plural = {"these", "those", "both", "many", "several", "few", "two", "three", "four", "five",
        "six", "seven", "eight", "nine", "ten", "eleven", "twelve", "twenty"};
    const auto wanted = [&](int k) -> int {
        if (singular.contains(word(k))) return Sing;
        if (plural.contains(word(k))) return Plur;
        // « the 1998 agreement », « category 5 storm » : une date ou
        // un identifiant ne quantifie pas le nom qui suit.
        if (tag(k) != u"NUM" || word(k).size() > 2 || s[k].text.toInt() < 2) return 0;
        if (s[k].head != i || label(k) != u"nummod" || s[k].start + s[k].text.size() >= s[k + 1].start) return 0;
        if (k && (tag(k - 1) == u"PROPN" || tag(k - 1) == u"NOUN" || tag(k - 1) == u"SYM")) return 0;
        return Plur;
    };
    int d = i - 1;
    while (d > 0 && !wanted(d) && i - d < 5
           && (tag(d) == u"ADJ" || label(d) == u"amod" || label(d) == u"compound"
               || tag(d) == u"ADV" || word(d).find('-') != std::string::npos
               || ((tag(d) == u"NOUN" || tag(d) == u"PROPN") && tag(i) == u"NOUN" && s[d].head == i)))
        --d;
    const int target = wanted(d);
    // « several scholars cite », « both versions match » : le nom attendu est déjà là.
    for (int k = d + 1; k < i; ++k)
        if (target == Plur && tag(k) == u"NOUN" && numberOf(k) == Plur) return {};
    // « both settlement and cemetery sites »
    if (word(d) == "both" && i + 1 < n && word(i + 1) == "and") return {};
    if (!target || (s[d].head != i && i > d + 1 && tag(i) != u"NOUN")) return {};
    if (target == Sing && d + 1 < i) {
        static const Words amounts = {"couple", "dozen", "pair", "hundred", "thousand", "million", "billion"};
        if (amounts.contains(word(d + 1))) return {};
        if (tag(i - 1) == u"NOUN" && s[d].head != i && verb(i, Pres)) return {};
    }
    if (target == Plur) {
        if (tag(i) != u"NOUN" || (d && word(d - 1) == "category")) return {};
        if (s[d].head != i && (tag(d) == u"PRON" || tag(d) == u"NUM")) return {};
    }
    if (i + 1 < n) {
        const auto &after = word(i + 1);
        static const Words times = {"yesterday", "today", "tomorrow", "tonight", "ago", "later", "last", "next"};
        if (after == "'s" || after == "'" || after == "’" || after == "-" || after == "old"
            || tag(i + 1) == u"PROPN" || (tag(i + 1) == u"NOUN" && !times.contains(after))
            || (label(i) == u"compound" && s[i].head > i)
            || (tag(i + 1) == u"ADJ" && !times.contains(after) && i + 2 < n && tag(i + 2) == u"NOUN")
            || (target == Plur && label(i + 1) == u"xcomp" && has(i + 1, [](const Analysis &a) {
                return a.pos == Noun && (a.gn & Plur);
            }))) return {};
    }
    static const Words exempt = {"news", "people", "means", "species", "series", "headquarters", "sheep", "fish", "deer",
        "aircraft", "offspring", "information", "advice", "equipment", "luggage", "furniture", "money", "research", "data",
        "evidence", "water", "traffic", "other", "more", "less", "few", "many", "much", "some", "several", "hundred", "thousand",
        "million", "billion", "dozen", "percent", "half", "thanks", "business", "mathematics", "physics", "economics"};
    if (exempt.contains(w)) return {};
    if (singular.contains(w) || plural.contains(w)) return {};
    if (target == Plur && (tag(d) == u"PRON" || label(d).startsWith(u"nsubj"))) return {};
    if (has(i, [&](const Analysis &a) { return a.pos == Noun && (a.gn & target); })
        && !(target == Sing && numberOf(i) == Plur)) return {};
    std::string answer;
    int best = -1;
    bool tie = false;
    const auto prefer = [&](int f) {
        const int priority = lexicon.form(f).frequency;
        const auto spelling = lexicon.text(f);
        if (spelling == w || spelling.size() < 2 || spelling.find_first_not_of("abcdefghijklmnopqrstuvwxyz") != std::string_view::npos) return;
        if (priority > best) {
            best = priority;
            answer = spelling;
            tie = false;
        } else if (priority == best && spelling != answer) tie = true;
    };
    const int f = s[i].form;
    if (f >= 0)
        for (auto a = lexicon.begin(f); a != lexicon.end(f); ++a) {
            if (a->pos != Noun || !(a->gn & (Sing | Plur))) continue;
            const auto [first, last] = lexicon.lemmaForms(a->lemma);
            for (auto b = first; b != last; ++b)
                if (std::any_of(lexicon.begin(*b), lexicon.end(*b), [&](const Analysis &form) {
                        return form.pos == Noun && form.lemma == a->lemma && (form.gn & target);
                    })) prefer(*b);
        }
    if (best < 0 && target == Sing && w.ends_with("s") && !w.ends_with("ss") && w.size() >= 4
        && (f < 0 || tag(i) == u"NOUN" || label(d) == u"det")) {
        const auto base = [&](const std::string &candidate) {
            const int id = lexicon.find(candidate);
            if (id >= 0 && std::any_of(lexicon.begin(id), lexicon.end(id), [](const Analysis &a) {
                    return a.pos == Noun && (a.gn & Sing);
                })) prefer(id);
        };
        base(w.substr(0, w.size() - 1));
        if (w.ends_with("ies")) base(w.substr(0, w.size() - 3) + "y");
        if (w.ends_with("es")) base(w.substr(0, w.size() - 2));
    } else if (best < 0 && target == Plur && has(i, [](const Analysis &a) { return a.pos == Noun && (a.gn & Sing); })) {
        std::string candidate = w + "s";
        if (w.ends_with("y") && std::string_view("aeiou").find(w[w.size() - 2]) == std::string_view::npos)
            candidate = w.substr(0, w.size() - 1) + "ies";
        else if (w.ends_with("s") || w.ends_with("x") || w.ends_with("ch") || w.ends_with("sh")) candidate = w + "es";
        if (lexicon.find(candidate) >= 0 || known.knows(utf(candidate), lexicon)) answer = candidate;
    }
    if (w == "person" && target == Plur) { answer = "people"; tie = false; }
    if (tie || answer.empty()) return {};
    correctedNumber[i] = uint8_t(target);
    return {utf(answer), QCoreApplication::translate("Moteur", "Le nombre du nom anglais est indiqué par « %1 ».").arg(s[d].text)};
}

// Le sujet se reconnaît-il à la structure de la phrase, ou à un lien solide dans l'arbre ?
bool Reader::grounded(int i, int sub) const
{
    if (resumed[size_t(i)] >= 0 || nominalSubject(i) == sub) return true;
    if (sub == i - 1 && (simpleSubjects.contains(word(sub)) || word(sub) == "this" || (i == 1 && word(sub) == "that"))) return true;
    if (sub == i - 2 && word(i - 1) == "who") return true;
    // « they also has », « if anyone else have »
    static const Words pronouns = {"they", "we", "he", "she", "it", "these", "those", "anyone", "anybody", "someone", "somebody", "everyone",
        "everybody", "something", "everything", "nothing"};
    if (pronouns.contains(word(sub)) && !(sub && (tag(sub - 1) == u"ADP" || tag(sub - 1) == u"CCONJ"))
        && std::all_of(s.begin() + sub + 1, s.begin() + i, [&](const Token &t) { return parser.tags()[t.tag] == u"ADV" || t.lower == "else"; })) return true;
    // « the discordance between the results and the rhetoric are »
    return word(sub + 1) == "between" || linked(i, sub);
}

// L'arbre seul désigne le sujet, et il rattache souvent le verbe à un nom d'une autre
// proposition. Ne le croire que si aucun autre groupe ne peut commander le verbe et
// si le lien subsiste avec l'autre flexion.
bool Reader::linked(int i, int sub) const
{
    if ((tag(sub) != u"NOUN" && !(tag(sub) == u"PROPN" && sub == i - 1 && tag(sub - 1) != u"PROPN")) || !label(sub).startsWith(u"nsubj")) return false;
    const auto &w = word(i);
    const bool plural = w == "are" || w == "were" || w == "have" || w == "do" || !w.ends_with("s");
    const auto introduced = [&](int start) { return start > 0 && (tag(start - 1) == u"ADP" || prepositions.contains(word(start - 1))); };
    const auto groupStart = [&](int k) {
        while (k > 0 && (tag(k - 1) == u"NOUN" || tag(k - 1) == u"PROPN" || tag(k - 1) == u"ADJ" || tag(k - 1) == u"NUM" || label(k - 1) == u"amod")) --k;
        return k > 0 && determiner(k - 1) ? k - 1 : k;
    };
    const int start = groupStart(sub);
    if (introduced(start)) return false;
    // « White and dark chocolate were », mais « the food was good and the service were »
    if (plural && start > 1 && tag(start - 1) == u"CCONJ" && word(start - 1) != "but"
        && (tag(start - 2) == u"NOUN" || tag(start - 2) == u"PROPN" || tag(start - 2) == u"PRON" || tag(start - 2) == u"NUM"
            || word(start - 2) == "," || (tag(start - 2) == u"ADJ" && !determiner(start)))) return false;
    if ((sub + 1 < i && tag(sub + 1) == u"NOUN") || tag(i - 1) == u"CCONJ" || tag(i - 1) == u"PUNCT") return false;
    static const Words relatives = {"which", "that", "who", "whom", "whose", "what"};
    if (relatives.contains(word(i - 1))) return false;
    // « possible only when all pending issues are resolved »
    if (tag(i - 1) == u"NOUN" || tag(i - 1) == u"PROPN") {
        const int from = groupStart(i - 1), number = numberOf(i - 1);
        if (from > sub + 1 && !introduced(from) && (!number || number == (plural ? Plur : Sing))) return false;
    }
    const auto pair = std::find_if(std::begin(auxiliaries), std::end(auxiliaries), [&](const Pair &p) { return w == p.first || w == p.second; });
    const QString form = pair == std::end(auxiliaries) ? inflect(i, Pres, Pres, plural ? 4 : 32) : utf(w == pair->first ? pair->second : pair->first);
    if (form.isEmpty()) return false;
    Sentence trial = s;
    trial[size_t(i)].set(form, lexicon);
    parser.parse(trial);
    return Links(trial).subject(trial, i, lexicon, parser).head == sub;
}

// Même avec un sujet reconnu, ces tournures trompent l'analyse.
bool Reader::doubtful(int i, int sub, bool paired) const
{
    const auto &w = word(i);
    const bool noun = has(i, [](const Analysis &a) { return a.pos == Noun; });
    const bool plural = w == "are" || w == "were" || w == "have" || w == "do" || (!paired && !w.ends_with("s"));
    static const Words personal = {"i", "you", "he", "she", "it", "we", "they"};
    if (personal.contains(word(sub)) && i > sub + 3) return true;
    // « Two methods of accomplishing this are », « this patch exports »
    if (word(i - 1) == "this" && (label(i - 1) == u"obj" || (i > 1 && tag(i - 2) == u"VERB-PPres") || (!paired && noun))) return true;
    // Un nom pris pour un verbe : « wine culture around… ».
    if (!paired && noun && (tag(i - 1) == u"NOUN" || tag(i - 1) == u"PROPN" || tag(i - 1) == u"ADJ")
        && (i + 1 >= n || (tag(i + 1) != u"DET" && tag(i + 1) != u"PRON" && tag(i + 1) != u"PUNCT"))) return true;
    for (int k = sub + 1; k < i; ++k) {
        // « makes the system believe »
        static const Words causative = {"make", "makes", "made", "let", "lets", "help", "helps", "helped", "see", "sees", "saw", "watch", "hear", "heard"};
        if (plural && !be.contains(w) && k + 1 < i && causative.contains(word(k))) return true;
        // « oases, which, with one exception, are »
        if (word(k) == "which" && word(k + 1) == "," && word(i - 1) == ",") return true;
    }
    // « amplified sound and sonic power have »
    return plural && resumed[size_t(i)] >= 0 && word(sub + 1) == "and";
}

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
    bool sure = question || existential;
    if (sub < 0 && paired && i > 0 && !question && !existential && !w.starts_with("were")
        && (tag(i) == u"AUX" || tag(i) == u"VERB") && !modals.contains(word(i - 1))
        && !simpleSubjects.contains(word(i - 1)) && word(i - 1) != "anyone" && word(i - 1) != "anybody") {
        // La forme fautive peut à elle seule empêcher de retrouver le sujet.
        // On réessaie l'autre flexion seulement si aucune analyse n'a abouti.
        Sentence trial = s;
        trial[size_t(i)].set(utf(pair->first == w ? pair->second : pair->first), lexicon);
        parser.parse(trial);
        const Reader retry(trial, lexicon, parser);
        const int other = retry.subject(i);
        if (other >= 0 && trial[size_t(other)].tag == s[size_t(other)].tag && retry.grounded(i, other)) {
            sub = other;
            sure = true;
        }
    }
    if (sub < 0 && paired && i >= 5 && !question && !existential && !w.starts_with("were")) {
        sub = outerGroup(i);
        sure = true;
    }
    if (sub < 0) return {};
    if (!question && !existential && ((!sure && !grounded(i, sub)) || doubtful(i, sub, paired))) return {};
    if (i > sub + 1 && resumed[i] < 0 && !question && !existential) {
        if (word(sub) == "i" && i > sub + 3) return {};
        for (int j = sub + 1; j < i; ++j)
            if (word(j) == ";" || word(j) == ":" || word(j) == "..." || word(j) == "?") return {};
        // « the head of research and the finance director » peut aussi
        // coordonner deux sujets. Un nouveau déterminant rend l'accord
        // incertain, sauf dans la construction liée « between … and … ».
        for (int j = sub + 2; j + 1 < i; ++j)
            if (word(j) == "and" && determiner(j + 1) && word(sub + 1) == "of"
                && std::none_of(s.begin() + sub + 1, s.begin() + j, [](const Token &t) { return t.lower == "between"; }))
                return {};
    }
    const auto &subjectWord = word(sub);
    const bool first = subjectWord == "i";
    const int number = first ? Plur : numberOf(sub, resumed[i] == sub); // « I have », comme « they have »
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
        if (resumed[size_t(i)] < 0 && tag(sub) == u"PROPN" && (!label(sub).startsWith(u"nsubj")
                                    || (i + 1 < n && tag(i + 1) == u"NOUN"))) return {};
        if (resumed[size_t(i)] < 0 && (label(i) == u"obj" || tag(i - 1) == u"VERB-PPres"
            || tag(i - 1) == u"DET" || tag(i - 1) == u"ADJ" || tag(i - 1) == u"PUNCT")) return {};
        if (tag(i) != u"VERB" && resumed[size_t(i)] < 0 && (tag(i) != u"VERB-Inf" || !simpleSubjects.contains(subjectWord))) return {};
        if (i > sub + 1 && resumed[size_t(i)] < 0 && !simpleSubjects.contains(subjectWord)
            && tag(i - 1) != u"ADV" && tag(i - 1) != u"PRON" && nominalSubject(i) != sub && links.subject(s, i, lexicon, parser).head != sub) return {};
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
    while (aux >= 0 && aux >= i - 4 && (tag(aux) == u"ADV" || word(aux) == "not" || word(aux) == "n't")) --aux;
    // Inversion interrogative, par exemple « When does the next train leave? ».
    if (aux < 0 || !(doAux.contains(word(aux)) || have.contains(word(aux)) || modals.contains(word(aux)))) {
        for (int k = std::max(0, i - 8); k < i; ++k)
            if (s[size_t(k)].head == i && (label(k).startsWith(u"aux") || (label(k) == u"cop" && word(n - 1) == "?"))) aux = k;
    }
    bool inverted = false;
    if (word(n - 1) == "?" && i > 1 && (tag(i) == u"NOUN" || tag(i).startsWith(u"VERB"))) {
        for (int k = std::max(0, i - 8); k + 1 < i; ++k) {
            if (!doAux.contains(word(k)) || (k && tag(k - 1) != u"ADV" && tag(k - 1) != u"PRON")) continue;
            if (postposed(k) == i - 1 && (label(i).startsWith(u"nsubj") || tag(i).startsWith(u"VERB"))) {
                aux = k;
                inverted = true;
                break;
            }
        }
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
    if (!inverted && !tag(i).startsWith(u"VERB") && !tag(i).startsWith(u"AUX")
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

// La graphie de la première lettre ne suffit pas (« an hour », « a user »).
// Les variantes régionales et les sigles de prononciation incertaine sont
// laissés au rédacteur.
std::optional<bool> Reader::vowel(int i) const
{
    const auto &w = word(i);
    if (w.size() < 2 || w.find_first_not_of("abcdefghijklmnopqrstuvwxyz-") != std::string::npos
        || w.starts_with("herb") || w.starts_with("histori") || w == "hotel"
        || w == "and" || w == "or" || w == "to" || w == "is" || w == "of") return {};
    if (s[i].text.isUpper()) {
        if (w.size() > 3) return {};
        return std::string_view("aefhilmnorsx").find(w[0]) != std::string_view::npos;
    }
    int f = s[i].form;
    if (f < 0 && w.find('-') != std::string::npos) f = lexicon.find(std::string_view(w).substr(0, w.find('-')));
    if (f >= 0 && lexicon.form(f).sound) {
        const auto sound = lexicon.lemma(lexicon.form(f).sound);
        if (sound.size() > 1 && sound.front() == '\x01')
            return std::string_view("AEIOU").find(sound[1]) != std::string_view::npos;
    }
    if (w.starts_with("hour") || w.starts_with("honest") || w.starts_with("honour") || w.starts_with("heir")) return true;
    if (w.starts_with("eu") || w.starts_with("use") || w.starts_with("one-") || w.starts_with("univers")) return false;
    if (w.starts_with("u") || w.starts_with("one")) return {};
    return std::string_view("aeio").find(w[0]) != std::string_view::npos;
}

Reader::Suggestion Reader::construction(int i) const
{
    const auto &w = word(i);
    const auto tr = [](const char *why) { return QCoreApplication::translate("Moteur", why); };
    const auto lemma = [&](int k, const Words &values) {
        return has(k, [&](const Analysis &a) { return a.pos == Verb && values.contains(lexicon.lemma(a.lemma)); });
    };
    if (i >= 2 && w == "would" && i + 2 < n && word(i + 1) == "have" && verb(i + 2, PastPart)
        && word(i - 2) == "if" && simpleSubjects.contains(word(i - 1)))
        return {u"had"_s, tr("Dans la condition irréelle au passé, employer le past perfect après « if »."), u"conjugaison"_s, 2};

    if (i == 0) return {};
    const auto &prev = word(i - 1);
    // Une situation qui dure depuis un point passé. Une durée prévue
    // (« we are staying for two weeks ») ne suffit pas à elle seule.
    if ((w == "am" || w == "is" || w == "are") && i + 3 < n && simpleSubjects.contains(prev)
        && verb(i + 1, PresPart)) {
        static const Words ongoing = {"living", "studying", "working", "learning", "waiting", "looking"};
        static const Words units = {"years", "months", "decades"};
        static const Words amounts = {"two", "three", "four", "five", "six", "seven", "eight", "nine", "ten", "many", "several"};
        for (int j = i + 2; j < std::min(n - 1, i + 10); ++j) {
            if (tag(j) == u"PUNCT" || tag(j) == u"CCONJ" || tag(j) == u"VERB" || tag(j) == u"AUX") break;
            const bool since = word(j) == "since" && (s[j + 1].text[0].isDigit() || word(j + 1) == "last" || word(j + 1) == "yesterday");
            const bool duration = word(j) == "for" && j + 2 < n && units.contains(word(j + 2))
                && (s[j + 1].text.toInt() >= 2 || amounts.contains(word(j + 1))) && ongoing.contains(word(i + 1));
            if (since || duration)
                return {w == "is" ? u"has been"_s : u"have been"_s,
                        tr("Pour une action commencée dans le passé et toujours en cours, employer le present perfect progressif."), u"conjugaison"_s};
        }
    }
    if (i >= 2 && s[i].form >= 0 && lexicon.form(s[i].form).countable && !s[i].text[0].isUpper()
        && (prev == "is" || prev == "am" || prev == "was" || prev == "'m" || prev == "'s")
        && (word(i - 2) == "he" || word(i - 2) == "she" || word(i - 2) == "i")
        && (i + 1 == n || tag(i + 1) == u"PUNCT" || word(i + 1) == "at" || word(i + 1) == "in")
        && !has(i, [](const Analysis &a) { return a.pos == Adj || (a.pos == Noun && (a.gn & Plur)); })) {
        static const Words titles = {"president", "king", "queen", "director", "captain", "minister", "chair", "boss", "chief"};
        if (const auto sound = vowel(i); sound && !titles.contains(w))
            return {(*sound ? u"an "_s : u"a "_s) + s[i].text, tr("Le nom dénombrable au singulier demande ici un article."), u"syntaxe"_s};
    }
    if ((w == "in" || w == "on") && (prev == "good" || prev == "bad" || prev == "skilled")
        && i + 1 < n && verb(i + 1, PresPart))
        return {u"at"_s, tr("Devant une activité, la préposition attendue est « at »."), u"syntaxe"_s};
    if (i + 1 < n && (w == "of" || w == "from" || w == "in" || w == "than")) {
        static const std::unordered_map<std::string_view, std::string_view> prepositions = {
            {"interested of", "in"}, {"afraid from", "of"}, {"similar than", "to"},
            {"different of", "from"}, {"depend in", "on"}, {"depends in", "on"}, {"depended in", "on"}
        };
        const auto it = prepositions.find(prev + " " + w);
        if (it != prepositions.end() && !verb(i + 1, Inf))
            return {utf(it->second), tr("La préposition usuelle après « %1 » est « %2 ».").arg(s[i - 1].text, utf(it->second)), u"syntaxe"_s};
    }
    static const Words gerund = {"enjoy", "avoid", "suggest", "finish", "postpone", "risk"};
    static const Words infinitive = {"decide", "agree", "promise", "refuse", "plan", "hope", "manage", "want"};
    if (w == "to" && i + 1 < n && verb(i + 1, Inf) && lemma(i - 1, gerund)
        && tag(i - 1).startsWith(u"VERB") && tag(i - 1) != u"VERB-Part") {
        const auto form = inflect(i + 1, Inf, PresPart);
        if (!form.isEmpty())
            return {form, tr("Après « %1 », employer la forme en -ing.").arg(s[i - 1].text), u"conjugaison"_s, 2};
    }
    if (verb(i, PresPart) && lemma(i - 1, infinitive) && tag(i - 1).startsWith(u"VERB")
        && (label(i) == u"xcomp" || (tag(i) == u"VERB-PPres" && !has(i, [](const Analysis &a) { return a.pos == Noun; })))) {
        const auto form = inflect(i, PresPart, Inf);
        if (!form.isEmpty())
            return {u"to "_s + form, tr("Après « %1 », employer l'infinitif avec « to ».").arg(s[i - 1].text), u"conjugaison"_s};
    }
    if (be.contains(prev) && verb(i, Imperf) && !verb(i, PastPart | PresPart)
        && (label(i - 1) == u"aux:pass" || (i + 1 < n && word(i + 1) == "by"))) {
        const auto form = inflect(i, Imperf, PastPart);
        if (!form.isEmpty())
            return {form, tr("À la voix passive, « be » appelle un participe passé."), u"conjugaison"_s};
    }
    if (i >= 3 && (prev == "or" || prev == "nor") && verb(i, Finite | PastPart) && !verb(i, Inf)
        && verb(i - 2, Inf)) {
        int aux = i - 3;
        while (aux > 0 && (word(aux) == "not" || word(aux) == "n't" || tag(aux) == u"ADV")) --aux;
        if (doAux.contains(word(aux)) || modals.contains(word(aux))) {
            const auto form = inflect(i, Finite | PastPart, Inf);
            if (!form.isEmpty())
                return {form, tr("L'auxiliaire régit les deux verbes coordonnés à la base verbale."), u"conjugaison"_s};
        }
    }
    return {};
}

// Ne proposer une correction que si une graphie courante domine
// nettement les autres à une seule édition de distance.
Reader::Suggestion Reader::spelling(int i, const Moteur::Words &known) const
{
    const auto &w = word(i);
    const int f = s[i].form;
    const bool rare = f >= 0;
    if (w.size() < 5 || w.size() > 19 || w.find_first_not_of("abcdefghijklmnopqrstuvwxyz") != std::string::npos
        || s[i].text[0].isUpper() || tag(i) == u"PROPN" || (i + 1 < n && word(i + 1) == "'s")) return {};
    if (i && word(i - 1) == "ergo") return {}; // citation latine
    if (rare && (w.size() < 7 || lexicon.form(f).frequency > 3)) return {};
    if (!rare && known.knows(s[i].text, lexicon)) return {};
    int best = -1, score = 0, second = 0;
    const auto consider = [&](const std::string &candidate, int likelihood) {
        if (rare && likelihood < 3) return;
        const int id = lexicon.find(candidate);
        if (id < 0 || id == f || lexicon.form(id).frequency < (rare ? 7 : 4)) return;
        if (std::all_of(lexicon.begin(id), lexicon.end(id), [](const Analysis &a) { return a.pos == Name; })) return;
        int weight = likelihood + lexicon.form(id).frequency;
        if (rare && lexicon.form(f).sound && lexicon.form(f).sound == lexicon.form(id).sound) ++weight;
        if (best == id) { score = std::max(score, weight); return; }
        if (weight > score) {
            second = score;
            best = id;
            score = weight;
        } else second = std::max(second, weight);
    };
    for (size_t j = 0; j < w.size(); ++j) {
        const bool doubled = (j && w[j] == w[j - 1]) || (j + 1 < w.size() && w[j] == w[j + 1]);
        auto candidate = w;
        candidate.erase(j, 1);
        consider(candidate, doubled || (w[j] == 'e' && w.substr(j) == "ement") ? 3 : 1);
        if (w[j] != 'l') consider(std::string(w).insert(j, 1, w[j]), 3);
        if (rare) continue;
        if (j + 1 < w.size()) {
            candidate = w;
            std::swap(candidate[j], candidate[j + 1]);
            consider(candidate, 3);
        }
        candidate = w;
        for (char c = 'a'; c <= 'z'; ++c) {
            candidate[j] = c;
            if ((w.ends_with("ence") && candidate.ends_with("ance")) || (w.ends_with("ance") && candidate.ends_with("ence"))) continue;
            consider(candidate, 0);
        }
    }
    if (!rare) {
        for (size_t j = 0; j <= w.size(); ++j) {
            auto candidate = w;
            candidate.insert(j, 1, 'a');
            for (char c = 'a'; c <= 'z'; ++c) {
                candidate[j] = c;
                consider(candidate, 1);
            }
        }
    }
    if (best < 0 || score < (rare ? 10 : 8) || score - second < 2) return {};
    return {utf(lexicon.text(best)), QCoreApplication::translate("Moteur", "Graphie anglaise usuelle."), u"orthographe"_s};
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

    if (w == "a" || w == "an") {
        if (const auto sound = vowel(i + 1); sound && (w == "an") != *sound)
            return {*sound ? u"an"_s : u"a"_s, QCoreApplication::translate("Moteur", "L'article anglais dépend du premier son du mot suivant.")};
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
    if (((w == "it" && next == "'s") || ((w == "you" || w == "they") && next == "'re"))
        && i + 2 < n && tag(i + 2) == u"NOUN" && s[i].start + s[i].text.size() == s[i + 1].start
        && ((i && (tag(i - 1) == u"ADP" || tag(i - 1) == u"VERB-Part" || tag(i - 1) == u"VERB"))
            || label(i + 2) == u"obj" || (i + 3 < n && (tag(i + 3) == u"VERB" || tag(i + 3) == u"AUX")))
        && word(i + 2) != "time" && word(i + 2) != "day" && word(i + 2) != "night")
        return {w == "it" ? u"its"_s : w == "you" ? u"your"_s : u"their"_s,
                QCoreApplication::translate("Moteur", "Ici, le nom demande un déterminant possessif."), u"orthographe"_s, 2};
    return {};
}

} // namespace

std::vector<Finding> English::check(const QString &text) const
{
    return m_rules.checkThen(text, [&](const QString &t) {
        return Rules::afterEdits(t, m_usage->check(t), [&](const QString &repaired) {
            std::vector<Finding> out;
            for (Sentence &s : tokenize(repaired, m_lexicon, Lang::English)) {
                m_parser.parse(s);
                Reader(s, m_lexicon, m_parser).check(repaired, m_words, out);
            }
            return out;
        });
    });
}

} // namespace Moteur
