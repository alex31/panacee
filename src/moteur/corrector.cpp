// SPDX-License-Identifier: GPL-3.0-or-later
#include "corrector.h"
#include "clauses.h"
#include "subject.h"
#include <QSet>
#include <QRegularExpression>
#include <QHash>
#include <QCoreApplication>
#include <algorithm>
#include <atomic>
#include <bit>
#include <cmath>
#include <optional>
#include <thread>
#include <unordered_set>

using namespace Qt::StringLiterals;

namespace Moteur {

namespace {

constexpr int kMax = 104;
constexpr float kCertain = 0.99999f; // règle de grammaire : ne passe par aucun seuil
// En deçà, le modèle statistique croit trop à la forme écrite pour que l'arbre suffise à la contester.
// Réglés sur les corpus de développement et sur du texte courant, sans les jeux de contrôle.
constexpr float kPlausibleAgreement = 0.5f, kPlausibleVerb = 0.1f;
constexpr int kFirstGram = 7; // rang du premier trait de contexte
constexpr uint64_t kHidden = 0;
constexpr bool aboutWords(int gram) { return gram < 7 || (gram >= 12 && gram <= 14); } // contextes faits de mots précis

// 0 à 3 : accord en genre (1) et en nombre (2) ; 4 : le candidat ne s'accorde pas ; 5 : rien à comparer.
int agreement(const Lexicon &lexicon, int form, uint8_t gn, unsigned kinds)
{
    if (!gn)
        return 5;
    int best = 4, bestBits = -1;
    for (const Analysis *a = lexicon.begin(form); a != lexicon.end(form); ++a) {
        const bool participle = a->pos == Verb && (a->modes & PastPart);
        if (!(kinds >> a->pos & 1) || (a->pos == Verb && !participle) || !a->gn)
            continue;
        const uint8_t common = a->gn & gn;
        const int code = ((common & 3) ? 1 : 0) | ((common & 12) ? 2 : 0);
        const int bits = std::popcount(unsigned(code));
        if (bits > bestBits)
            best = code, bestBits = bits;
    }
    return best;
}

// 1 : la personne convient ; 2 : elle ne convient pas ; 0 : verbe non conjugué ; 3 : sujet inconnu.
int personAgreement(const Lexicon &lexicon, int form, uint8_t persons)
{
    if (!persons)
        return 3;
    int code = 0;
    for (const Analysis *a = lexicon.begin(form); a != lexicon.end(form); ++a)
        if (a->pos == Verb && (a->modes & Finite) && a->persons) {
            if (a->persons & persons)
                return 1;
            code = 2;
        }
    return code;
}

bool hasLemma(const Lexicon &lexicon, int form, const std::unordered_set<std::string_view> &lemmas)
{
    if (form >= 0)
        for (const Analysis *a = lexicon.begin(form); a != lexicon.end(form); ++a)
            if (a->pos == Verb && lemmas.contains(lexicon.lemma(a->lemma)))
                return true;
    return false;
}

uint8_t valenceOf(const Lexicon &lexicon, int form)
{
    uint8_t v = 0;
    if (form >= 0)
        for (const Analysis *a = lexicon.begin(form); a != lexicon.end(form); ++a)
            v |= a->valence;
    return v;
}

// --- Petites tables de grammaire, à compléter librement ---------------------

// Verbes et adjectifs toujours suivis du subjonctif après « que ».
const std::unordered_set<std::string_view> kSubjunctiveVerbs = {
    "falloir", "vouloir", "souhaiter", "désirer", "exiger", "préférer", "craindre", "redouter", "regretter", "douter", "tenir",
    "interdire", "empêcher", "éviter", "attendre"};
// Verbes souvent employés sans COD : « la preuve que rien n'a changé », « les heures qu'il a dormi ».
const std::unordered_set<std::string_view> kOftenIntransitive = {
    "changer", "commencer", "réussir", "vivre", "dormir", "courir", "marcher", "durer", "coûter", "valoir", "peser", "mesurer", "passer",
    "manquer", "finir", "cesser", "arrêter", "chercher", "servir", "parler", "travailler", "attendre", "jouer", "tourner", "bouger",
    "augmenter", "diminuer", "baisser", "monter", "descendre", "pouvoir", "vouloir", "devoir", "savoir", "croire", "penser", "dire"};
// Noms suivis d'une complétive ou d'une durée, où « que » n'est pas un COD.
const std::unordered_set<std::string_view> kNotAnObject = {
    "preuve", "fait", "idée", "impression", "sentiment", "espoir", "peur", "chance", "crainte", "certitude", "condition", "fois", "temps",
    "an", "ans", "année", "années", "mois", "semaine", "semaines", "jour", "jours", "heure", "heures", "minute", "minutes", "éternité", "siècle",
    "siècles", "moment", "instant", "façon", "manière", "sorte", "point", "chose", "nouvelle", "conviction", "assurance", "parents", "signe"};
// Conjonctions suivies du subjonctif, avec le mot qui doit les précéder (vide : aucun).
const std::unordered_map<std::string_view, std::string_view> kSubjunctiveConjunctions = {
    {"bien", ""}, {"avant", ""}, {"pour", ""}, {"afin", ""}, {"sans", ""}, {"pourvu", ""}, {"condition", "à"}, {"moins", "à"},
    {"peur", "de"}, {"crainte", "de"}};
// « il est important que », mais pas « un point important que ».
const std::unordered_set<std::string_view> kSubjunctiveAdjectives = {
    "important", "nécessaire", "possible", "impossible", "normal", "dommage", "urgent", "indispensable", "essentiel", "préférable",
    "souhaitable", "content", "contente", "contents", "contentes", "heureux", "heureuse", "ravi", "ravie", "ravis", "triste", "surpris",
    "surprise", "rare", "utile", "inutile", "logique", "étonnant", "regrettable", "temps", "primordial", "crucial", "naturel"};
// Verbes dont le pronom réfléchi est un complément indirect : « elles se sont parlé ».
const std::unordered_set<std::string_view> kIndirectReflexive = {
    "parler", "téléphoner", "succéder", "plaire", "déplaire", "complaire", "rire", "sourire", "nuire", "mentir", "ressembler",
    "suffire", "survivre", "convenir"};
// En présence d'un COD en « que », un pronom complément de personne
// peut désigner le destinataire, même si l'arbre lui attribue aussi « obj ».
const std::unordered_set<std::string_view> kTransfer = {
    "donner", "envoyer", "demander", "communiquer", "prêter", "proposer", "rendre", "adresser", "montrer",
    "transmettre", "offrir", "confier", "apporter", "expliquer", "vendre", "fournir", "présenter", "remettre"};

// Participes qui se construisent avec un infinitif : « je les ai vus partir », « la maison qu'il a fait construire ».
const std::unordered_set<std::string_view> kBeforeInfinitive = {
    "laisser", "voir", "entendre", "regarder", "écouter", "sentir", "pouvoir", "devoir", "vouloir", "falloir"};

uint8_t gnOf(const Lexicon &lexicon, int form, unsigned kinds)
{
    uint8_t gn = 0;
    if (form >= 0)
        for (const Analysis *a = lexicon.begin(form); a != lexicon.end(form); ++a)
            if (kinds >> a->pos & 1)
                gn |= a->gn;
    return gn;
}

bool isEtre(const Lexicon &lexicon, int form)
{
    if (form >= 0)
        for (const Analysis *a = lexicon.begin(form); a != lexicon.end(form); ++a)
            if (a->pos == Verb && lexicon.lemma(a->lemma) == "être")
                return true;
    return false;
}

constexpr unsigned kNominal = 1u << Noun | 1u << Adj | 1u << Name;

} // namespace

// Seul le prédicat qui reprend la phrase après une insertion profite d'une
// deuxième lecture. Une faute à l'intérieur reste jugée dans sa proposition.
struct Corrector::Readings {
    struct View { const Sentence &sentence; const Links &links; int index; };
    const Sentence &original;
    Links full;
    std::vector<ReducedClause> reduced;
    std::vector<Links> links;

    Readings(const Sentence &s, const Lexicon &lexicon, const Parser &parser)
        : original(s), full(s), reduced(reductions(s, lexicon, parser))
    {
        for (const auto &r : reduced) links.emplace_back(r.sentence);
    }

    View at(int i) const
    {
        for (size_t r = reduced.size(); r-- > 0;)
            if (const int index = reduced[r].index[i]; index >= 0)
                return {reduced[r].sentence, links[r], index};
        return {original, full, i};
    }
};

struct Corrector::Context {
    uint64_t grams[18];
    int count = 0;
    int tag = 0, label = 0;
    int subject = -1, antecedent = -1, agreesWith = -1; // mots qui commandent l'accord
    uint8_t persons = 0, personsDet = 0;                // d'après le nom, d'après son déterminant
    uint8_t subjectGn = 0, subjectGnDet = 0;
    uint8_t headGn = 0, headGnDet = 0;                   // nom que ce mot complète
    uint8_t detGn = 0, adjGn = 0;                        // déterminant et adjectif de ce mot
    bool objectAfter = false, undecided = false, objectClitic = false, objectSure = false;
    uint8_t expectedGn = 0; // accord transmis par une chaîne de prédicats ou une coordination
    bool perception = false; // l'antécédent est sujet ou objet de l'infinitif
    bool fronted = false; // COD antéposé confirmé par la forme de la relative
    uint8_t objectNear = 0; // COD d'après l'ordre des mots
    uint8_t objectGn = 0;                                // COD placé avant
    int auxiliary = 0;                                   // 0 aucun, 1 avoir, 2 être, 3 attribut
    uint64_t auxWord = 0, markWord = 0, subjectWord = 0, subjectRole = 0;
    bool coordinated = false;
    uint8_t coordinatedPersons = 32;
    bool inverted = false;
    uint32_t pronounSubject = 0; // 1 : le sujet est un pronom ; 2 : il touche presque le verbe
    int mood = 0;           // mode imposé par ce qui introduit la proposition
    // Réunion de tout ce qui pourrait commander l'accord. Si la forme écrite n'y trouve
    // aucune justification, le désaccord est net.
    uint8_t anyPersons = 0, anySubject = 0, anyObject = 0, anyHead = 0, anyDet = 0;
    bool reflexive = false; // « se », « me »... devant « être »
    uint8_t nearPersons = 0, nearGn = 0, nearGnDet = 0; // sujet probable d'après l'ordre des mots, sans l'arbre
    int nearDistance = 0;
};

Corrector::Corrector(const Lexicon &lexicon, const Confusions &confusions, const Parser &parser)
    : m_lexicon(lexicon), m_confusions(confusions), m_parser(parser), m_signatures(size_t(lexicon.size())), m_verbSignatures(size_t(lexicon.size()))
{
    for (int i = 0; i < lexicon.size(); ++i) {
        uint64_t h = 0, v = 0; // sommes : indépendantes de l'ordre
        for (const Analysis *a = lexicon.begin(i); a != lexicon.end(i); ++a)
        {
            const uint64_t x = mix(uint64_t(a->pos) | uint64_t(a->modes) << 8 | uint64_t(a->gn) << 24 | uint64_t(a->persons) << 32, 77);
            h += x;
            v += a->pos == Verb ? x : 0;
        }
        m_signatures[size_t(i)] = h;
        m_verbSignatures[size_t(i)] = v ? v : h;
    }
    const auto add = [&](const char *words, uint8_t persons, uint8_t gn) {
        for (const QByteArray &w : QByteArray(words).split(' '))
            m_pronouns[w.toStdString()] = {persons, gn};
    };
    add("je j' -je", 1, Sing | Masc | Fem);
    add("tu -tu", 2, Sing | Masc | Fem);
    add("il -il -t-il ça cela ceci celui celui-ci celui-là rien", 4, Sing | Masc);
    add("on -on -t-on personne", 4, Sing | Plur | Masc | Fem);
    add("quelqu'un chacun aucun", 4, Sing | Masc);
    add("elle -elle -t-elle celle celle-ci celle-là chacune aucune", 4, Sing | Fem);
    add("ce c' -ce", 4 | 32, Sing | Plur | Masc); // « ce sont »
    add("moi", 1, Sing | Masc | Fem);
    add("toi", 2, Sing | Masc | Fem);
    add("eux", 32, Plur | Masc);
    add("nous -nous", 8, Plur | Masc | Fem);
    add("vous -vous", 16, Sing | Plur | Masc | Fem);
    add("ils -ils -t-ils ceux ceux-ci ceux-là", 32, Plur | Masc);
    add("elles -elles -t-elles celles celles-ci celles-là", 32, Plur | Fem);
    resolveIds();
}

void Corrector::resolveIds()
{
    const auto l = [&](const char16_t *n) { return m_parser.findLabel(QString(n)); };
    m_ids = {l(u"nsubj"), l(u"nsubj:pass"), l(u"expl:subj"), l(u"expl"), l(u"det"), l(u"amod"), l(u"obj"), l(u"cop"), l(u"aux"),
             l(u"aux:pass"), l(u"aux:tense"), l(u"acl:relcl"), l(u"acl"), l(u"conj"), l(u"cc"),
             m_parser.findTag(u"PROPN"_s), m_parser.findTag(u"PUNCT"_s), l(u"nummod"), l(u"mark"), l(u"case"),
             m_parser.findTag(u"ADP"_s), m_parser.findTag(u"NOUN"_s), m_parser.findTag(u"PROPN"_s),
             m_parser.findTag(u"VERB-Inf"_s), m_parser.findTag(u"VERB-PPres"_s), {}, {}};
    for (const QString &t : m_parser.tags())
        m_ids.participle.push_back(t == u"VERB-Part" || t == u"AUX-Part"), m_ids.verbal.push_back(t.startsWith(u"VERB"_s) || t.startsWith(u"AUX"_s));
}

// Mode imposé par la conjonction placée en j : 1 subjonctif, 2 indicatif sans futur ni conditionnel.
int Corrector::moodAfter(const Sentence &s, int j) const
{
    const std::string &w = s[size_t(j)].lower;
    if (w == "si" || (w == "s'" && j + 1 < int(s.size()) && s[size_t(j + 1)].lower.starts_with("il"))) {
        // En tête de proposition : « je me demande si tu viendras » admet le futur.
        // Après un premier verbe, une virgule ou « et » peut reprendre une interrogation indirecte.
        const std::string opening = j > 0 ? s[size_t(j - 1)].lower : std::string();
        if (j == 0 || (j == 1 && (opening == "et" || opening == "mais" || opening == "car" || opening == "même" || opening == "\"" || opening == "«")))
            return 2;
        if (opening != "," && opening != "mais")
            return 0;
        for (int k = 0; k < j; ++k)
            if (m_ids.verbal[size_t(s[size_t(k)].tag)])
                return 0;
        return 2;
    }
    if ((w != "que" && w != "qu'") || (j + 1 < int(s.size()) && (s[size_t(j + 1)].lower == "non" || s[size_t(j + 1)].lower == "oui" || s[size_t(j + 1)].lower == "lorsque" || s[size_t(j + 1)].lower == "si" || s[size_t(j + 1)].lower == "quand")))
        return 0;
    int k = j - 1;
    if (k >= 1 && s[size_t(k)].lower == "ce" && s[size_t(k - 1)].lower.starts_with("jusqu"))
        return 1;
    if (k >= 2 && s[size_t(k)].lower == "ce" && s[size_t(k - 2)].lower.starts_with("jusqu")) // « jusqu' à ce que »
        return 1;
    while (k > 0 && (s[size_t(k)].lower == "pas" || s[size_t(k)].lower == "vraiment" || s[size_t(k)].lower == "absolument"
                     || s[size_t(k)].lower == "donc" || s[size_t(k)].lower == "aussi"))
        --k;
    if (k < 0)
        return 0;
    const Token &o = s[size_t(k)];
    const std::string before = k > 0 ? s[size_t(k - 1)].lower : std::string();
    if (const auto conjunction = kSubjunctiveConjunctions.find(o.lower); conjunction != kSubjunctiveConjunctions.end()) {
        // « si bien que », « très bien que », « je sais bien que » : indicatif.
        if (o.lower == "bien" && k > 0 && s[size_t(k - 1)].tag != m_ids.punct && before != "et" && before != "mais" && before != "car")
            return 0;
        return conjunction->second.empty() || conjunction->second == before ? 1 : 0;
    }
    static const std::unordered_set<std::string_view> worth = {"vaut", "vaudrait", "valait", "vaudra", "valût"};
    if (o.lower == "quoi") return 1; // « quoi qu'il arrive »
    if (o.form >= 0 && hasLemma(m_lexicon, o.form, {"aimer"})
        && std::any_of(m_lexicon.begin(o.form), m_lexicon.end(o.form), [](const Analysis &a) { return a.modes & Cond; }))
        return 1;
    if ((before == "ne" || before == "n'") && hasLemma(m_lexicon, o.form, {"croire", "penser"})
        && std::any_of(s.begin() + k + 1, s.begin() + j, [](const Token &t) { return t.lower == "pas"; }))
        return 1;
    if (o.lower == "mieux" && worth.contains(before))
        return 1; // « il vaut mieux que »
    if (before == "si" || before == "tellement" || before == "aussi" || before == "plus" || before == "moins")
        return 0; // conséquence ou comparaison : « si content que j'ai oublié »
    if (kSubjunctiveAdjectives.contains(o.lower)) {
        for (int e = k - 1; e >= 0 && e > k - 4 && s[size_t(e)].tag != m_ids.noun; --e)
            if (isEtre(m_lexicon, s[size_t(e)].form))
                return 1;
        return 0;
    }
    if (hasLemma(m_lexicon, o.form, {"douter"}) && (before == "me" || before == "te" || before == "se" || before == "nous" || before == "vous" || before == "ne"))
        return 0; // « je me doute que » : indicatif ; « je ne doute pas que » : les deux
    if (o.lower.starts_with("attendu") || o.lower == "tenu" || (o.lower == "empêche" && before == "n'"))
        return 0; // « attendu que », « compte tenu que », « il n'empêche que »
    return m_ids.verbal[size_t(o.tag)] && hasLemma(m_lexicon, o.form, kSubjunctiveVerbs) ? 1 : 0;
}

// Verbe principal d'une phrase en « si » : 3 si l'imparfait de la condition appelle le conditionnel,
// 4 s'il l'admet seulement (« je viendrais si… »), 5 si la condition est au présent.
int Corrector::moodOfMain(const Sentence &s, int i) const
{
    const int n = int(s.size());
    const auto finite = [&](int k) {
        const size_t t = size_t(s[size_t(k)].tag);
        return m_ids.verbal[t] && !m_ids.participle[t] && int(t) != m_ids.infinitive && int(t) != m_ids.present;
    };
    for (int j = 0; j + 1 < n; ++j) {
        const std::string &w = s[size_t(j)].lower;
        if (w != "si" && !(w == "s'" && s[size_t(j + 1)].lower.starts_with("il")))
            continue;
        int v = j + 1;
        while (v < n && !finite(v)) ++v;
        if (v >= n || v == i)
            continue;
        uint16_t modes = 0;
        if (s[size_t(v)].form < 0) continue;
        for (const Analysis *a = m_lexicon.begin(s[size_t(v)].form); a != m_lexicon.end(s[size_t(v)].form); ++a)
            if (a->pos == Verb) modes |= a->modes;
        if (hasLemma(m_lexicon, s[size_t(v)].form, {"devoir", "pouvoir"}))
            return modes & (Imperf | Cond) ? 4 : 0; // « si le prix devait monter, nous partirons »
        const bool past = modes & (Imperf | Cond), present = modes & Pres;
        if (i < j)
            return past ? 4 : 0;
        if (i < v || moodAfter(s, j) != 2)
            return past ? 4 : 0;
        for (int k = v + 1; k < i; ++k)
            if (finite(k) || s[size_t(k)].lower == "que" || s[size_t(k)].lower == "qu'" || s[size_t(k)].lower == "qui" || s[size_t(k)].lower == "dont"
                || s[size_t(k)].lower == "où" || s[size_t(k)].lower == "quand")
                return past ? 4 : 0; // une autre proposition s'intercale
        return past ? 3 : present ? 5 : 0;
    }
    return 0;
}

Corrector::Context Corrector::contextOf(const Sentence &s, const Links &links, int i) const
{
    Context c;
    const int n = int(s.size());
    const Token &t = s[size_t(i)];
    c.tag = t.tag;
    c.label = t.label;
    const auto word = [&](int k) -> uint64_t { return k < 0 ? 1 : k >= n ? 2 : s[size_t(k)].hash; };
    const auto tag = [&](int k) -> uint64_t { return k < 0 ? 901 : k >= n ? 902 : uint64_t(s[size_t(k)].tag); };
    const auto child = [&](int k, auto... labels) {
        for (int d : links.children[size_t(k)])
            if (((s[size_t(d)].label == labels) || ...))
                return d;
        return -1;
    };
    const auto gram = [&](uint64_t a, uint64_t b = 0) {
        c.grams[c.count] = mix(mix(uint64_t(c.count) + 100, a), b);
        ++c.count;
    };
    gram(word(i - 1));
    gram(word(i + 1));
    gram(word(i - 2));
    gram(word(i + 2));
    gram(word(i - 2), word(i - 1));
    gram(word(i - 1), word(i + 1));
    gram(word(i + 1), word(i + 2));
    gram(tag(i - 1), 1);
    gram(tag(i + 1), 1);
    gram(tag(i - 2), tag(i - 1));
    gram(tag(i - 1), tag(i + 1));
    gram(tag(i + 1), tag(i + 2));
    gram(word(i - 1), tag(i + 1));
    gram(tag(i - 1), word(i + 1));
    gram(t.head < 0 ? 3 : word(t.head), uint64_t(t.label));
    gram(t.head < 0 ? 903 : tag(t.head), mix(uint64_t(t.label), t.head < i));
    gram(mix(tag(i - 3), tag(i - 2)), tag(i - 1));

    // Ce qui introduit la subordonnée : « il faut que », « bien que », « si ».
    uint64_t opening = 4;
    for (int j = i - 1; j >= 0 && j > i - 8; --j) {
        const std::string &w = s[size_t(j)].lower;
        if (w == "qui" || w == "dont" || w == "où")
            break; // « il faut que ceux qui ont… » : une relative s'intercale
        if (w == "que" || w == "qu'" || w == "si" || w == "s'" || w == "quand") {
            opening = mix(s[size_t(j)].hash, w[0] == 'q' && w != "quand" ? word(j - 1) : 5);
            const bool compound = i > 0 && t.form >= 0 && (isEtre(m_lexicon, s[size_t(i - 1)].form) || hasLemma(m_lexicon, s[size_t(i - 1)].form, {"avoir"}))
                && std::any_of(m_lexicon.begin(t.form), m_lexicon.end(t.form), [](const Analysis &a) { return a.pos == Verb && (a.modes & PastPart); });
            if (m_ids.verbal[size_t(t.tag)] && !m_ids.participle[size_t(t.tag)] && t.tag != m_ids.infinitive && !compound)
                c.mood = moodAfter(s, j);
            break;
        }
        if (s[size_t(j)].tag == m_ids.punct || m_ids.verbal[size_t(s[size_t(j)].tag)])
            break;
    }
    if (!c.mood && m_ids.verbal[size_t(t.tag)] && !m_ids.participle[size_t(t.tag)] && t.tag != m_ids.infinitive) {
        // La conjonction dépend du prédicat, même si un sujet long
        // s'intercale. Dans une coordination sans nouveau marqueur, le
        // second verbe hérite du mode du premier.
        int head = i;
        if (t.head >= 0 && (t.label == m_ids.cop || t.label == m_ids.auxTense || t.label == m_ids.auxPass || t.label == m_ids.aux))
            head = t.head;
        for (int step = 0; step < 5; ++step) {
            const int mark = child(head, m_ids.mark);
            if (mark >= 0 && mark < i) {
                const auto &w = s[mark].lower;
                const auto &role = m_parser.labels()[s[head].label];
                if ((w == "que" || w == "qu'") && (role == u"ccomp" || role == u"advcl" || role == u"csubj")
                    && moodAfter(s, mark) == 1) {
                    c.mood = 1;
                    opening = mix(s[mark].hash, word(mark - 1));
                }
                if (s[head].label != m_ids.conj || (w != "que" && w != "qu'")) break;
            }
            if (s[head].label != m_ids.conj || s[head].head < 0 || s[head].head >= head) break;
            const int conjunction = child(head, m_ids.cc);
            if (conjunction < 0 || (s[conjunction].lower != "et" && s[conjunction].lower != "ou")) break;
            if (mark < 0 && child(head, m_ids.nsubj, m_ids.nsubjPass) >= 0) break;
            // Une coordination peut être rattachée au recteur à tort.
            // Le subjonctif non ambigu du premier conjoint lève le doute.
            if (mark < 0 && conjunction > 0) {
                const auto &prior = s[conjunction - 1];
                const int intro = child(conjunction - 1, m_ids.mark);
                if (intro >= 0 && moodAfter(s, intro) == 1 && prior.form >= 0
                    && std::any_of(m_lexicon.begin(prior.form), m_lexicon.end(prior.form),
                                    [](const Analysis &a) { return a.modes & SubjPres; }))
                    c.mood = 1;
            }
            head = s[head].head;
        }
        if (!c.mood) c.mood = moodOfMain(s, i);
    }
    gram(opening);

    // Genre et nombre d'un nom, d'après sa forme puis d'après son déterminant.
    const auto nounGn = [&](int k, uint8_t &own, uint8_t &byDet, bool alone = false) {
        const auto p = m_pronouns.find(s[size_t(k)].lower);
        if (p != m_pronouns.end()) {
            own = p->second.second;
            return;
        }
        if (s[size_t(k)].tag == m_ids.propnTag) {
            own = gnOf(m_lexicon, s[size_t(k)].form, 1u << Name); // « Pierre » n'est pas une pierre
            if (!(own & 12) || (own & 12) == 12)
                if (const auto number = properNumber(s, k, m_parser)) own = number | (own & 3 ? own & 3 : Masc | Fem);
            return;
        }
        if (s[size_t(k)].lower == "chose" && k > 0 && s[size_t(k - 1)].lower == "quelque") {
            own = byDet = Masc | Sing;
            return;
        }
        own = gnOf(m_lexicon, s[size_t(k)].form, 1u << Noun);
        if (!own)
            own = gnOf(m_lexicon, s[size_t(k)].form, kNominal | 1u << Pron);
        if (const int d = child(k, m_ids.det); d >= 0)
            byDet = gnOf(m_lexicon, s[size_t(d)].form, 1u << Det);
        const int other = alone ? -1 : child(k, m_ids.conj);
        if (other > k && child(other, m_ids.cc) >= 0 && s[size_t(child(other, m_ids.cc))].lower == "et") {
            // Un seul nom masculin suffit à mettre l'ensemble au masculin.
            uint8_t second = gnOf(m_lexicon, s[size_t(other)].form, 1u << Noun);
            if (const int d = child(other, m_ids.det); d >= 0 && (second & 3) == 3)
                second = gnOf(m_lexicon, s[size_t(d)].form, 1u << Det);
            const bool feminine = (own & 3) == Fem && (second & 3) == Fem;
            own = Plur | (feminine ? Fem : Masc);
            byDet = 0;
            c.coordinated = true;
            c.coordinatedPersons = s[size_t(other)].lower == "moi" || s[size_t(k)].lower == "moi" ? 8
                : s[size_t(other)].lower == "toi" || s[size_t(k)].lower == "toi" ? 16 : 32;
        }
    };

    // « beaucoup de gens croient », « la plupart des élèves travaillent » : le complément commande.
    // « un groupe de touristes attend / attendent » : les deux se disent.
    const auto quantity = [&](int k) -> uint8_t {
        static const std::unordered_map<std::string, bool> words = {
            {"beaucoup", true}, {"plupart", true}, {"combien", true}, {"peu", true}, {"trop", true}, {"tant", true}, {"assez", true},
            {"nombre", false}, {"majorité", false}, {"partie", false}, {"groupe", false}, {"dizaine", false}, {"douzaine", false},
            {"quinzaine", false}, {"vingtaine", false}, {"trentaine", false}, {"centaine", false}, {"millier", false}, {"ensemble", false},
            {"foule", false}, {"série", false}, {"moitié", false}, {"tiers", false}, {"quart", false}, {"minorité", false}, {"tas", false}};
        const auto w = words.find(s[size_t(k)].lower);
        if (w == words.end())
            return 0;
        for (int j = k + 1; j < std::min(n, k + 6); ++j)
            if (s[size_t(j)].tag == m_ids.noun) {
                const uint8_t g = gnOf(m_lexicon, s[size_t(j)].form, 1u << Noun);
                const uint8_t own = uint8_t(((g & Sing) ? 4 : 0) | ((g & Plur) ? 32 : 0));
                return w->second ? own : uint8_t(own | 4);
            }
        return 4 | 32;
    };

    // Le verbe principal porte le sujet, l'auxiliaire et la copule s'y rattachent.
    const bool helper = t.label == m_ids.aux || t.label == m_ids.auxPass || t.label == m_ids.auxTense || t.label == m_ids.cop;
    const auto link = links.subject(s, i, m_lexicon, m_parser);
    const int holder = link.holder, subject = link.head;
    const bool relative = link.raw != subject;
    if (subject >= 0) {
        c.subjectWord = s[link.raw].hash;
        c.subjectRole = uint64_t(s[link.raw].tag) | uint64_t(link.raw < i) << 8;
        c.subject = subject;
        c.inverted = subject > i;
        const auto p = m_pronouns.find(s[size_t(subject)].lower);
        nounGn(subject, c.subjectGn, c.subjectGnDet);
        if (c.coordinated) {
            c.persons = c.coordinatedPersons;
        } else if (const uint8_t q = quantity(subject); q) {
            c.persons = q;
            c.subjectGn = c.subjectGnDet = 0;
        } else if (p != m_pronouns.end()) {
            c.persons = p->second.first;
        } else {
            const auto persons = [](uint8_t gn) { return uint8_t(((gn & Sing) ? 4 : 0) | ((gn & Plur) ? 32 : 0)); };
            c.persons = persons(c.subjectGn);
            c.personsDet = persons(c.subjectGnDet);
        }
    }
    // Premier nom à gauche qui n'est pas introduit par une préposition, ou pronom sujet.
    for (int j = i - 1; j >= 0 && j > i - 25; --j) {
        const Token &o = s[size_t(j)];
        if (o.tag == m_ids.punct && o.lower != "," && o.lower != "\"" && o.lower != "»" && o.lower != ")")
            break;
        const auto p = m_pronouns.find(o.lower);
        const bool subjectPronoun = p != m_pronouns.end() && (o.label == m_ids.nsubj || o.label == m_ids.nsubjPass || o.label == m_ids.explSubj);
        if (subjectPronoun) {
            c.nearPersons = p->second.first;
            c.nearGn = p->second.second;
        } else if (o.tag == m_ids.noun || o.tag == m_ids.propnTag) {
            int before = j - 1;
            uint8_t det = 0;
            while (before >= 0 && before > j - 4 && s[size_t(before)].tag != m_ids.adp && s[size_t(before)].tag != m_ids.noun
                   && s[size_t(before)].tag != m_ids.punct) {
                const uint8_t g = gnOf(m_lexicon, s[size_t(before)].form, 1u << Det);
                if (g) det = g;
                --before;
                if (det) break;
            }
            if (before >= 0 && s[size_t(before)].tag == m_ids.adp)
                continue;
            c.nearGn = gnOf(m_lexicon, o.form, o.tag == m_ids.propnTag ? 1u << Name : 1u << Noun);
            c.nearGnDet = det;
            if (o.lower == "chose" && j > 0 && s[size_t(j - 1)].lower == "quelque")
                c.nearGn = c.nearGnDet = Masc | Sing;
            if (before >= 0 && (s[size_t(before)].lower == "et" || s[size_t(before)].lower == "ou" || s[size_t(before)].lower == "ni")) {
                c.nearGn |= Plur | Masc; // dernier terme d'une énumération
                c.nearGnDet = 0;
                det = 0;
            }
            const uint8_t number = det & 12 ? det : c.nearGn;
            c.nearPersons = uint8_t(((number & Sing) ? 4 : 0) | ((number & Plur) ? 32 : 0));
        } else {
            continue;
        }
        c.nearDistance = std::min(i - j, 6);
        break;
    }
    int a = child(i, m_ids.auxPass); // « ont été envoyées » : c'est « été » qui commande
    if (a < 0) a = child(i, m_ids.auxTense, m_ids.aux);
    if (a >= 0) {
        c.auxiliary = isEtre(m_lexicon, s[size_t(a)].form) ? 2 : 1;
        c.auxWord = s[size_t(a)].hash;
    }
    if (const int a = child(i, m_ids.cop); a >= 0) {
        c.auxiliary = 3;
        c.auxWord = s[size_t(a)].hash;
    }
    if (!c.auxiliary && link.raised && t.head >= 0
        && hasLemma(m_lexicon, s[t.head].form, {"sembler", "paraître", "devenir", "demeurer", "rester"})
        && gnOf(m_lexicon, t.form, 1u << Adj | 1u << Verb))
        c.auxiliary = 3;
    if (const int m = child(i, m_ids.mark, m_ids.xcase); m >= 0)
        c.markWord = s[size_t(m)].hash;
    for (int d : links.children[size_t(i)])
        if (d > i && s[size_t(d)].label == m_ids.obj)
            c.objectAfter = true;
        else if (d < i && s[size_t(d)].label == m_ids.obj) {
            const std::string &w = s[size_t(d)].lower;
            if ((w == "que" || w == "qu'") && t.label == m_ids.relcl && t.head >= 0) {
                uint8_t byDet = 0;
                nounGn(t.head, c.objectGn, byDet);
                c.antecedent = t.head;
            } else if (c.antecedent >= 0 && c.objectGn && (w == "m'" || w == "me" || w == "t'" || w == "te" || w == "nous" || w == "vous")
                       && hasLemma(m_lexicon, t.form, kTransfer)) {
                continue;
            } else if (w == "les") {
                c.objectGn = Plur | Masc | Fem;
            } else if (w == "la") {
                c.objectGn = Sing | Fem;
            } else if (w == "l'" || w == "le") {
                c.objectGn = Sing | (w == "le" ? Masc : Masc | Fem);
            } else {
                uint8_t byDet = 0;
                nounGn(d, c.objectGn, byDet);
                c.antecedent = d;
            }
        }
    // COD placé avant, sans se fier à l'arbre : « les », « la », « l' » devant l'auxiliaire, ou « nom que ... a pris ».
    if (c.auxiliary == 1) {
        int j = i - 1;
        while (j >= 0 && !(c.auxWord == s[size_t(j)].hash))
            --j;
        const int aux = j;
        if (aux > 0) {
            const std::string &w = s[size_t(aux - 1)].lower;
            c.objectClitic = w == "les" || w == "la";
            if (w == "les") c.objectNear = Plur | Masc | Fem;
            else if (w == "la") c.objectNear = Sing | Fem;
            else if (w == "l'") c.objectNear = Sing | Masc | Fem;
            const uint8_t topic = s[aux - 1].referent;
            if (topic && (w == "l'" || w == "les") && (topic & c.objectNear & 12)) {
                c.objectGn = c.objectNear = topic;
                c.objectClitic = true;
            }
        }
        for (j = aux - 1; !c.objectNear && j > 0 && j > aux - 9; --j) {
            const Token &o = s[size_t(j)];
            if (o.tag == m_ids.punct)
                break;
            if (o.lower != "que" && o.lower != "qu'")
                continue;
            int k = j - 1;
            while (k > 0 && k > j - 4 && s[size_t(k)].tag != m_ids.noun && s[size_t(k)].tag != m_ids.adp
                   && s[size_t(k)].tag != m_ids.punct && !m_ids.verbal[size_t(s[size_t(k)].tag)])
                --k;
            if (s[size_t(k)].tag == m_ids.noun) {
                uint8_t byDet = 0;
                const bool before = c.coordinated;
                nounGn(k, c.objectNear, byDet);
                c.coordinated = before;
                if ((c.objectNear & 12) == 12 && byDet)
                    c.objectNear &= uint8_t(3 | (byDet & 12));
                if (c.antecedent < 0)
                    c.antecedent = k;
            }
            break;
        }
    }
    const auto infinitiveAt = [&](int k) {
        if (k >= n) return false;
        if (s[k].tag == m_ids.infinitive) return true;
        const int form = s[k].form;
        return form >= 0 && std::all_of(m_lexicon.begin(form), m_lexicon.end(form), [](const Analysis &a) {
            return a.pos == Verb && a.modes == Inf;
        });
    };
    if (c.auxiliary && c.auxiliary != 3 && i + 1 < n) {
        // Participe suivi d'un infinitif.
        int next = i + 1;
        while (next < n && next < i + 3 && !m_ids.verbal[size_t(s[size_t(next)].tag)] && s[size_t(next)].tag != m_ids.punct)
            ++next;
        const bool infinitive = infinitiveAt(next);
        if (infinitive && c.auxiliary == 1) {
            if (hasLemma(m_lexicon, t.form, {"faire"})) {
                c.objectGn = c.objectNear = c.anyObject = 0; // toujours invariable
                c.objectAfter = true;
            } else if (hasLemma(m_lexicon, t.form, kBeforeInfinitive)) {
                // « les chanteuses que j'ai entendues chanter » et
                // « les chansons que j'ai entendu chanter ».
                if (c.antecedent >= 0 && c.objectNear && !c.objectAfter
                    && hasLemma(m_lexicon, t.form, {"voir", "entendre", "regarder", "écouter"})) {
                    const int noun = s[c.antecedent].form, verb = s[next].form;
                    const bool object = m_associations.object(m_lexicon, noun, verb);
                    const bool agent = m_associations.person(m_lexicon, noun);
                    if (object && !agent) {
                        c.expectedGn = Masc | Sing;
                    } else if (agent && !object && (valenceOf(m_lexicon, verb) & Intransitive)) {
                        c.expectedGn = c.objectNear;
                    }
                    c.perception = c.expectedGn != 0;
                }
                c.objectGn = c.objectNear = c.anyObject = 0;
                c.objectAfter = false;
                c.undecided = !c.perception;
            }
        }
    }
    if (c.auxiliary == 2) {
        int j = i - 1;
        while (j > 0 && s[size_t(j)].hash != c.auxWord)
            --j;
        const std::string before = j > 0 ? s[size_t(j - 1)].lower : std::string();
        c.reflexive = before == "se" || before == "s'" || (c.persons == 1 && (before == "me" || before == "m'"))
            || (c.persons == 2 && (before == "te" || before == "t'")) || (before == "nous" && j > 1 && s[size_t(j - 2)].lower == "nous")
            || (before == "vous" && j > 1 && s[size_t(j - 2)].lower == "vous");
        const uint8_t valence = valenceOf(m_lexicon, t.form);
        // « elle s'est lavé les mains », « ils se sont succédé » : le sujet ne commande plus.
        if (c.reflexive && !(valence & OnlyPronominal)
            && (c.objectAfter || !(valence & Transitive) || hasLemma(m_lexicon, t.form, kIndirectReflexive))) {
            c.auxiliary = 1;
            c.objectAfter = true;
        }
    }
    // --- Réunions prudentes, pour reconnaître un désaccord net.
    // Tous les noms du groupe qui se termine juste avant la position `end`.
    const auto group = [&](int end, bool *prepositionalCleft) {
        uint8_t all = 0;
        int j = end - 1;
        for (; j >= 0 && j > end - 16; --j) {
            const Token &o = s[size_t(j)];
            if (o.tag == m_ids.noun || o.tag == m_ids.propnTag) {
                uint8_t g = gnOf(m_lexicon, o.form, o.tag == m_ids.noun ? 1u << Noun : 1u << Name);
                if (!g)
                    g = 15;
                for (int d = j - 1; d >= 0 && d > j - 3; --d)
                    if (const uint8_t byDet = gnOf(m_lexicon, s[size_t(d)].form, 1u << Det); byDet && s[size_t(d)].tag != m_ids.noun) {
                        if ((g & byDet & 3) && (g & byDet & 12)) g &= byDet;
                        break;
                    }
                if (o.lower == "chose" || o.lower == "personne") g |= Masc;
                all |= g;
            } else if (o.lower == "et" || o.lower == "ou" || o.lower == "ni") {
                all |= Plur | Masc;
            } else if (o.tag == m_ids.punct ? o.lower != "," && o.lower != "\"" && o.lower != "»" && o.lower != "«"
                                            : m_ids.verbal[size_t(o.tag)] && !m_ids.participle[size_t(o.tag)]) {
                break;
            } else if (m_pronouns.contains(o.lower) || o.lower == "que" || o.lower == "qui" || o.lower == "dont" || o.lower == "où") {
                break;
            }
        }
        if (prepositionalCleft) // « c'est dans cet esprit que nous avons travaillé »
            *prepositionalCleft = j >= 1 && isEtre(m_lexicon, s[size_t(j)].form) && s[size_t(j + 1)].tag == m_ids.adp
                && (s[size_t(j - 1)].lower == "c'" || s[size_t(j - 1)].lower == "ce" || s[size_t(j - 1)].lower == "n'");
        return all;
    };
    const auto personsOf = [](uint8_t gn) { return uint8_t(((gn & Sing) ? 4 : 0) | ((gn & Plur) ? 32 : 0)); };
    const auto narrowed = [](uint8_t own, uint8_t byDet) { return (own & byDet & 3) && (own & byDet & 12) ? uint8_t(own & byDet) : own; };
    // « êtes-vous » : le sujet est juste après.
    if (const auto p = i + 1 < n && s[size_t(i + 1)].lower[0] == '-' ? m_pronouns.find(s[size_t(i + 1)].lower) : m_pronouns.end();
        p != m_pronouns.end() && (s[size_t(i + 1)].label == m_ids.nsubj || s[size_t(i + 1)].label == m_ids.explSubj || s[size_t(i + 1)].label == m_ids.nsubjPass)) {
        c.persons = c.nearPersons = c.anyPersons = p->second.first;
        c.personsDet = 0;
    } else if (c.subject >= 0 && c.persons && c.nearPersons) {
        const bool byQui = relative && c.subject == s[size_t(holder)].head;
        const uint8_t own = narrowed(c.subjectGn, c.subjectGnDet), near = narrowed(c.nearGn, c.nearGnDet);
        c.anyPersons = c.personsDet && (c.persons & c.personsDet) ? c.persons & c.personsDet : c.persons;
        c.anySubject = own;
        if (byQui) {
            for (int j = i - 1; j > 0; --j)
                if (s[size_t(j)].lower == "qui") {
                    const uint8_t g = group(j, nullptr);
                    c.anyPersons |= personsOf(g);
                    c.anySubject = own ? uint8_t(own | g) : 0;
                    break;
                }
        } else {
            c.anyPersons |= c.nearPersons;
            c.anySubject = own && near ? uint8_t(own | near) : 0;
        }
        if (quantity(subject)) {
            c.anyPersons |= 4 | 32;
            c.anySubject = 0;
        }
        const auto p = m_pronouns.find(s[size_t(c.subject)].lower);
        if (p != m_pronouns.end() && !byQui && c.nearPersons == p->second.first) {
            c.anyPersons = p->second.first;
            c.anySubject = p->second.second;
        }
        if (c.inverted)
            c.anyPersons = c.anySubject = 0;
    }
    // « les travaux devraient être terminés », « elles semblent prêtes
    // et disponibles ». Un autre sujet ou un COD interrompt la transmission.
    const bool attribute = t.tag == m_parser.findTag(u"ADJ"_s) || m_ids.participle[t.tag]
        || (link.raised && c.auxiliary == 3);
    const bool conjunct = t.label == m_ids.conj && t.head >= 0 && t.head < i;
    if (attribute && c.subject >= 0 && c.subject < i && !c.reflexive && !c.objectAfter && !c.inverted
        && (c.auxiliary == 2 || c.auxiliary == 3 || (conjunct && link.holder != i
            && child(link.holder, m_ids.cop, m_ids.auxPass) >= 0))) {
        const auto gn = narrowed(c.subjectGn, c.subjectGnDet);
        bool consistent = link.raised || c.coordinated || c.nearPersons == c.persons;
        if (conjunct)
            consistent = agreement(m_lexicon, s[t.head].form, gn, 1u << Adj | 1u << Verb) == 3;
        if (a >= 0 && c.auxiliary == 2 && !link.raised && s[a].form >= 0) {
            const int verb = s[a].form;
            consistent = s[a].lower == "été" || std::any_of(m_lexicon.begin(verb), m_lexicon.end(verb), [&](const Analysis &v) {
                return v.pos == Verb && (v.modes & Finite) && (v.persons & c.persons);
            });
        }
        if (consistent && !quantity(subject) && child(subject, m_ids.nummod) < 0 && (gn & 12) && (gn & 3)
            && s[c.subject].lower != "on" && s[c.subject].lower != "ce" && s[c.subject].lower != "c'"
            && (c.subjectGnDet == 0 || (c.subjectGn & c.subjectGnDet & 12))
            && (!c.coordinated || (gn & 3) == Fem) && (link.raised || conjunct || c.coordinated
                || s[c.subject].tag != m_ids.propnTag))
            c.expectedGn = gn;
    }
    if (c.subject >= 0 && c.subject < i && m_pronouns.contains(s[size_t(c.subject)].lower))
        c.pronounSubject = i - c.subject <= 3 ? 2 : 1;
    // Un participe ou un infinitif n'a pas de personne ; un nom attribut (« est un bon début ») ne suit pas le sujet.
    if (c.auxiliary == 1 || c.auxiliary == 2 || m_ids.participle[size_t(t.tag)] || t.tag == m_ids.infinitive || !m_ids.verbal[size_t(t.tag)])
        c.anyPersons = 0;
    if (c.auxiliary == 3 && (t.tag == m_ids.noun || child(i, m_ids.det) >= 0))
        c.anySubject = 0;
    if (c.auxiliary == 1 && c.objectNear) {
        bool cleft = false;
        uint8_t g = c.objectNear;
        int que = -1;
        for (int j = i - 1; j >= 0 && j > i - 12; --j)
            if (s[size_t(j)].lower == "que" || s[size_t(j)].lower == "qu'") {
                que = j;
                break;
            }
        const bool clitic = c.objectClitic;
        if (!clitic && que > 0)
            g |= group(que, &cleft);
        // Ce qui suit le participe, adverbe mis à part.
        int after = i + 1;
        while (after < n && s[size_t(after)].tag != m_ids.punct && s[size_t(after)].form >= 0
               && std::any_of(m_lexicon.begin(s[size_t(after)].form), m_lexicon.end(s[size_t(after)].form), [](const Analysis &a) { return a.pos == Adv; })
               && !gnOf(m_lexicon, s[size_t(after)].form, 1u << Det))
            ++after;
        const std::string next = after < n ? s[size_t(after)].lower : std::string();
        const bool governs = infinitiveAt(after) || ((next == "de" || next == "d'" || next == "à") && (infinitiveAt(after + 1) || infinitiveAt(after + 2)));
        if (governs && !clitic) { // « les valeurs que vous avez promis de défendre »
            c.objectGn = c.objectNear = 0;
            c.undecided = true;
        } else if (cleft) {
            c.objectGn = c.objectNear = 0;
        } else if (clitic || c.objectGn || (que > 0 && c.antecedent == que - 1)) {
            if (clitic || c.objectGn) c.anyObject = g;
            const uint8_t valence = valenceOf(m_lexicon, t.form);
            const bool anotherPredicate = after < n && (s[size_t(after)].label == m_ids.cop || s[size_t(after)].label == m_ids.auxTense
                || s[size_t(after)].label == m_ids.auxPass) && s[size_t(after)].head > after;
            const bool objectFollows = (!anotherPredicate && c.objectAfter)
                || (after < n && (gnOf(m_lexicon, s[size_t(after)].form, 1u << Det) || s[size_t(after)].tag == m_ids.noun || s[size_t(after)].text[0].isDigit()
                                  || next == "que" || next == "qu'" || next == "ce" || next == "de" || next == "d'" || next == "rien" || next == "tout"));
            const std::string clause = que > 0 ? s[size_t(que - 1)].lower : std::string();
            int aux = i - 1;
            while (aux > 0 && s[size_t(aux)].hash != c.auxWord)
                --aux;
            const std::string before = aux > 0 ? s[size_t(aux - 1)].lower : std::string();
            // Dans « les lettres que vous m'avez envoyées », « m' » est
            // destinataire. C'est l'antécédent qui reçoit l'accord.
            const bool recipient = aux > 0 && s[size_t(aux - 1)].head == i && c.objectGn && c.antecedent == que - 1
                && (m_parser.labels()[s[size_t(aux - 1)].label] == u"iobj" || hasLemma(m_lexicon, t.form, kTransfer));
            const bool otherObject = !recipient && (before == "me" || before == "m'" || before == "te" || before == "t'" || before == "y"
                || ((before == "nous" || before == "vous") && s[size_t(aux - 1)].label != m_ids.nsubj)); // « celui auquel vous nous avez habitués »
            const bool oneOf = std::any_of(s.begin() + std::max(0, que - 6), s.begin() + std::max(0, que), [](const Token &o) { return o.lower == "un" || o.lower == "une"; })
                && std::any_of(s.begin() + std::max(0, que - 6), s.begin() + std::max(0, que), [](const Token &o) { return o.lower == "des"; });
            c.objectSure = (valence & Transitive) && !hasLemma(m_lexicon, t.form, kOftenIntransitive) && !objectFollows && !governs
                && (clitic || (clause != "ce" && !kNotAnObject.contains(clause) && !otherObject && !oneOf));
            if (clitic && aux > 0 && !governs && !c.objectAfter && !c.reflexive
                && s[aux - 1].referent && c.objectGn == s[aux - 1].referent)
                c.fronted = true;
            // « Les lettres que mon père a écrites sont… ». L'analyseur
            // peut prendre « que » pour une conjonction et lui retirer son
            // rôle de COD. Exiger un antécédent sans ambiguïté et un sujet
            // distinct, dans la même proposition que l'auxiliaire.
            if (c.objectSure && !clitic && !c.reflexive && que > 0 && c.antecedent == que - 1 && g == c.objectNear
                && aux > que + 1 && hasLemma(m_lexicon, s[size_t(aux)].form, {"avoir"})
                && m_ids.participle[size_t(t.tag)] && !hasLemma(m_lexicon, t.form, {"falloir", "pleuvoir", "neiger"})) {
                const auto barrier = [&](const Token &o) {
                    return o.tag == m_ids.punct || o.lower == "en" || o.lower == "dont" || o.lower == "qui"
                        || o.lower == "que" || o.lower == "qu'" || (m_ids.verbal[size_t(o.tag)] && !m_ids.participle[size_t(o.tag)]);
                };
                const auto subjectHere = [&](const Token &o) {
                    return (o.label == m_ids.nsubj || o.label == m_ids.nsubjPass) && o.head == i;
                };
                if (std::any_of(s.begin() + que + 1, s.begin() + aux, subjectHere)
                    && std::none_of(s.begin() + que + 1, s.begin() + aux, barrier)) {
                    c.fronted = true;
                    c.objectGn = c.anyObject = g;
                }
            }
        }
    }
    if (c.auxiliary == 1 && !c.objectGn && !c.objectNear && !c.reflexive && !c.undecided && !c.perception
        && m_ids.participle[t.tag] && a >= 0 && a < i && (a == 0 || c.subject >= 0)
        && hasLemma(m_lexicon, s[a].form, {"avoir"}) && !hasLemma(m_lexicon, t.form, {"être"})) {
        // « Ils ont reçu leur commande », « Avez-vous reçu la lettre ? ».
        // Un objet resté à droite ne peut commander l'accord.
        const bool fronted = std::any_of(s.begin(), s.begin() + a, [&](const Token &o) {
            return o.lower == "que" || o.lower == "qu'" || o.lower == "combien" || o.lower == "lesquelles"
                || o.lower == "lesquels" || o.lower == "quelle" || o.lower == "quelles" || o.lower == "quels"
                || o.label == m_ids.obj || o.tag == m_ids.punct;
        });
        const bool direct = a == 0 || c.subject == a - 1 || (a > 1 && c.subject == a - 2 && s[a - 1].lower == "n'");
        if (!fronted && direct && std::all_of(s.begin() + a + 1, s.begin() + i, [&](const Token &o) {
                return m_parser.tags()[o.tag] == u"ADV" || o.lower.starts_with("-");
            }))
            c.expectedGn = Masc | Sing;
    }
    // « Elle est plus grande que son frère mais moins forte ». La
    // comparaison n'introduit pas de nouveau sujet pour le second adjectif.
    if (i >= 5 && (s[i - 1].lower == "plus" || s[i - 1].lower == "moins" || s[i - 1].lower == "aussi")
        && (s[i - 2].lower == "mais" || s[i - 2].lower == "et") && gnOf(m_lexicon, t.form, 1u << Adj)) {
        for (int j = i - 3; j > 1 && j >= i - 14; --j) {
            if (s[j].tag == m_ids.punct || m_ids.verbal[s[j].tag]) break;
            if (s[j].lower != "que" && s[j].lower != "qu'") continue;
            const int v = child(j - 1, m_ids.cop);
            if (v < 0 || !isEtre(m_lexicon, s[v].form)) break;
            const auto prior = links.subject(s, v, m_lexicon, m_parser);
            if (prior.head < 0 || prior.head >= v) break;
            uint8_t own = 0, byDet = 0;
            nounGn(prior.head, own, byDet);
            const auto gn = narrowed(own, byDet);
            if (agreement(m_lexicon, s[j - 1].form, gn, 1u << Adj) == 3) {
                c.expectedGn = c.subjectGn = gn;
                c.subject = prior.head;
                c.auxiliary = 3;
            }
            break;
        }
    }
    if (c.auxiliary == 0 && !c.objectNear && t.head >= 0 && t.head < i && i - t.head < 9 && t.tag != m_ids.noun
        && (t.label == m_ids.amod || t.label == m_ids.acl) && t.tag != m_ids.present && t.lower != "possible") {
        // Adjectif placé après : tout nom du groupe qui précède pourrait être le sien.
        c.anyHead = group(i, nullptr);
        if (i + 2 < n && (s[size_t(i + 1)].lower == "et" || s[size_t(i + 1)].lower == ",")
            && (gnOf(m_lexicon, s[size_t(i + 2)].form, 1u << Adj) || s[size_t(i + 2)].form < 0))
            c.anyHead |= Sing; // « les langues française et anglaise »
    } else if (c.auxiliary == 0 && t.head > i && t.head - i <= 2 && (t.label == m_ids.amod || t.label == m_ids.det)) {
        uint8_t own = 0, byDet = 0;
        nounGn(t.head, own, byDet, true);
        if (t.label == m_ids.det || !byDet || ((own & byDet & 3) && (own & byDet & 12)))
            c.anyHead = own;
    }
    if (i > 1 && s[size_t(i - 1)].lower == "plus" && s[size_t(i - 2)].lower == "des")
        c.anyHead = c.anySubject = c.anyPersons = 0; // « la situation est des plus graves »
    for (int d = i - 1; t.tag == m_ids.noun && d >= 0 && d > i - 3; --d)
            if (const uint8_t g = gnOf(m_lexicon, s[size_t(d)].form, 1u << Det); g && s[size_t(d)].tag != m_ids.noun) {
                c.anyDet = c.adjGn ? uint8_t(g | c.adjGn) : g;
                break;
            } else if (s[size_t(d)].tag == m_ids.noun || s[size_t(d)].tag == m_ids.punct || s[size_t(d)].text[0].isDigit()
                       || m_ids.verbal[size_t(s[size_t(d)].tag)]) {
                break;
            }
    if (t.head >= 0 && !helper) {
        const bool before = c.coordinated;
        nounGn(t.head, c.headGn, c.headGnDet, t.head > i);
        c.coordinated = before;
        c.agreesWith = t.head;
    }
    if (attribute && c.auxiliary == 0 && t.head >= 0) {
        // L'adjectif et le nom font partie du même groupe délimité
        // par un déterminant compatible. Ne pas traiter les distributions
        // du type « les langues française et anglaise ».
        if (t.label == m_ids.amod && s[t.head].tag == m_ids.noun && std::abs(t.head - i) <= 2
            && child(t.head, m_ids.det) >= 0 && s[t.head].label != m_ids.conj && child(i, m_ids.conj) < 0
            && child(t.head, m_ids.conj) < 0 && child(t.head, m_ids.cop) < 0 && t.lower != "possible"
            && std::none_of(s.begin() + std::min(t.head, i) + 1, s.begin() + std::max(t.head, i),
                            [&](const Token &o) { return m_parser.tags()[o.tag] != u"ADV"; })) {
            const int d = child(t.head, m_ids.det);
            const uint8_t own = gnOf(m_lexicon, s[t.head].form, 1u << Noun);
            const uint8_t det = gnOf(m_lexicon, s[d].form, 1u << Det);
            if ((own & det & 3) && (own & det & 12) && d < std::min(i, t.head)
                && !(d && s[d - 1].tag == m_ids.adp) && m_parser.labels()[s[t.head].label] != u"nmod"
                && (t.head == i + 1 || i + 1 == n || (s[i + 1].tag != m_ids.noun && s[i + 1].lower != "et" && s[i + 1].lower != "ou")))
                c.expectedGn = narrowed(own, det);
        }
        // « Une voiture et une moto bleus » : le pluriel écrit indique
        // que l'adjectif porte sur les deux noms et non sur le dernier.
        const int parent = s[t.head].head;
        if (t.label == m_ids.amod && s[t.head].label == m_ids.conj && parent >= 0 && parent < t.head && t.head < i
            && (gnOf(m_lexicon, t.form, kNominal) & 12) == Plur) {
            uint8_t own = 0, byDet = 0;
            nounGn(parent, own, byDet);
            if (c.coordinated && (own & 12) == Plur && (own & 3) == Fem
                && !(gnOf(m_lexicon, s[t.head].form, 1u << Noun) & Plur)) c.expectedGn = own;
        }
        if (t.label == m_ids.amod && t.head == i - 1 && parent >= 0 && parent < i - 2
            && s[t.head].tag == m_ids.noun && s[parent].tag == m_ids.noun
            && (s[i - 2].lower == "de" || s[i - 2].lower == "d'")
            && m_associations.modifier(m_lexicon, s[t.head].form, t.form)
            && !m_associations.modifier(m_lexicon, s[parent].form, t.form)) {
            // Le rattachement et l'association lexicale doivent concorder.
            const auto inner = gnOf(m_lexicon, s[t.head].form, 1u << Noun);
            const auto outer = gnOf(m_lexicon, s[parent].form, 1u << Noun);
            if ((inner & 12) == (outer & 12) && !(inner & outer & 3)) c.expectedGn = inner;
        }
        if (conjunct && s[t.head].label == m_ids.amod && parent >= 0 && s[parent].tag == m_ids.noun) {
            uint8_t own = 0, byDet = 0;
            nounGn(parent, own, byDet, true);
            const auto groupGn = narrowed(own, byDet);
            if (i - t.head <= 3 && t.head > parent && child(i, m_ids.cc) >= 0 && s[child(i, m_ids.cc)].lower == "et"
                && agreement(m_lexicon, s[t.head].form, groupGn, 1u << Adj | 1u << Verb) == 3)
                c.expectedGn = groupGn;
        }
    }
    if (const int d = child(i, m_ids.det); d >= 0)
        c.detGn = gnOf(m_lexicon, s[size_t(d)].form, 1u << Det);
    else if (const int m = child(i, m_ids.nummod); m >= 0 && s[size_t(m)].lower != "un" && s[size_t(m)].lower != "une")
        c.detGn = Plur | Masc | Fem;
    if (const int a = child(i, m_ids.amod); a >= 0)
        c.adjGn = gnOf(m_lexicon, s[size_t(a)].form, 1u << Adj | 1u << Verb);
    return c;
}

int Corrector::features(const Context &c, int candidate, int written, uint64_t *out) const
{
    int n = 0;
    const uint64_t id = hashOf(m_lexicon.text(candidate)), sig = (m_ids.verbal[size_t(c.tag)] ? m_verbSignatures : m_signatures)[size_t(candidate)];
    const auto add = [&](auto... parts) {
        uint64_t h = uint64_t(n) + 1;
        ((h = mix(h, uint64_t(parts))), ...);
        out[n++] = h;
    };
    add(candidate == written);
    add(candidate == written, c.tag);
    add(written >= 0 && m_lexicon.form(candidate).sound == m_lexicon.form(written).sound);
    add(id);
    add(sig, c.tag);
    add(sig, c.label);
    add(m_lexicon.form(candidate).frequency);
    for (int k = 0; k < c.count; ++k) {
        add(c.grams[k], id);
        add(c.grams[k], sig);
    }
    // Verbe et sujet.
    const int p = personAgreement(m_lexicon, candidate, c.persons), pd = personAgreement(m_lexicon, candidate, c.personsDet);
    add(p, pd, c.tag);
    add(p, c.subjectRole, c.label);
    add(p, pd, c.coordinated, c.subjectRole);
    add(c.subjectWord, sig);
    // Participe ou attribut, et sujet ou COD.
    constexpr unsigned adjectival = 1u << Adj | 1u << Verb, nominal = 1u << Noun | 1u << Adj;
    const int su = agreement(m_lexicon, candidate, c.subjectGn, adjectival), sd = agreement(m_lexicon, candidate, c.subjectGnDet, adjectival);
    add(c.auxiliary, su, sd);
    add(c.auxiliary, su, c.tag, c.subjectRole);
    add(c.auxiliary, agreement(m_lexicon, candidate, c.objectGn, adjectival), c.objectGn != 0);
    add(c.auxiliary, sig, c.objectGn != 0);
    add(c.auxWord, sig);
    add(c.markWord, sig);
    add(c.mood, sig);
    add(c.markWord, id);
    const int np = personAgreement(m_lexicon, candidate, c.nearPersons);
    const int ng = agreement(m_lexicon, candidate, c.nearGn, adjectival), nd = agreement(m_lexicon, candidate, c.nearGnDet, adjectival);
    add(np, p, pd, c.tag);
    add(np, c.nearDistance, p);
    add(c.auxiliary, ng, nd, su);
    add(ng, nd, c.nearDistance, c.tag, c.auxiliary);
    // Tous les indices à la fois : quand ils concordent, le doute n'est plus permis.
    const int ob = agreement(m_lexicon, candidate, c.objectGn, adjectival) * 8 + agreement(m_lexicon, candidate, c.objectNear, adjectival);
    add(c.auxiliary, ob, c.objectAfter, c.tag);
    add(p, np, c.inverted, c.tag);
    add(p, pd, np, c.tag, c.coordinated, m_ids.verbal[size_t(c.tag)] ? 0 : c.label);
    add(c.auxiliary, su, sd, ng, nd, ob, c.tag);
    if (written >= 0) {
        const Evidence e = candidate == written ? Evidence{} : evidence(c, written, candidate);
        const int level = candidate == written ? 9 : e.broken ? 4 + std::min(e.broken, 3) : std::min(e.repaired, 3);
        add(level, c.tag, c.auxiliary);
        add(level, sig);
        add(e.code, candidate == written);
        add(e.mood, c.mood, candidate == written);
        add(e.clear, c.tag, c.auxiliary);
        add(e.clear, e.broken > 0);
    }
    // Groupe du nom.
    const int hn = agreement(m_lexicon, candidate, c.headGn, 1u << Adj | 1u << Verb | 1u << Det),
              hd = agreement(m_lexicon, candidate, c.headGnDet, 1u << Adj | 1u << Verb | 1u << Det);
    add(hn, hd, c.label);
    add(hn, c.label, c.tag);
    add(hn, hd, c.label, c.auxiliary, id);
    const int dn = agreement(m_lexicon, candidate, c.detGn, nominal), an = agreement(m_lexicon, candidate, c.adjGn, nominal);
    add(dn, an, c.tag);
    add(dn, c.tag, c.label);
    add(an, c.tag);
    return n;
}

float Corrector::score(const Context &c, int candidate, int written) const
{
    uint64_t f[kMax];
    const int n = features(c, candidate, written, f);
    float all = 0;
    for (int k = 0; k < n; ++k)
        all += m_packed.empty() ? m_weights[slot(f[k])] : float(m_packed[slot(f[k])]) * m_unit;
    return all;
}

bool Corrector::eligible(const Sentence &s, int i) const
{
    const Token &t = s[size_t(i)];
    if (t.form < 0 || t.tag == m_ids.punct)
        return false;
    if (t.text[0].isUpper()) { // nom propre ou sigle ?
        if (t.text.size() > 1 && t.text == t.text.toUpper() && t.text[1].isLetter())
            return false;
        if (i > 0 && s[size_t(i - 1)].tag != m_ids.punct)
            return false;
        if (t.tag == m_ids.propn)
            return false;
    }
    return m_confusions.of(t.form).size() > 1;
}

Corrector::Evidence Corrector::evidence(const Context &c, int written, int candidate) const
{
    Evidence e;
    uint32_t place = 1;
    const auto compare = [&](bool relevant, bool before, bool after) {
        const int digit = !relevant || before == after ? 0 : after ? 1 : 2;
        e.repaired += digit == 1;
        e.broken += digit == 2;
        e.code += place * uint32_t(digit);
        place *= 3;
    };
    for (uint8_t persons : {c.persons, c.personsDet, c.nearPersons}) {
        const int a = personAgreement(m_lexicon, written, persons), b = personAgreement(m_lexicon, candidate, persons);
        compare((a == 1 || a == 2) && (b == 1 || b == 2), a == 1, b == 1);
    }
    constexpr unsigned adjectival = 1u << Adj | 1u << Verb, nominal = 1u << Noun | 1u << Adj;
    const auto gn = [&](uint8_t mask, unsigned kinds) {
        const int a = agreement(m_lexicon, written, mask, kinds), b = agreement(m_lexicon, candidate, mask, kinds);
        compare(a <= 3 && b <= 3, a == 3, b == 3);
    };
    if (c.auxiliary >= 2) {
        gn(c.subjectGn, adjectival);
        gn(c.subjectGnDet, adjectival);
        gn(c.nearGn, adjectival);
        gn(c.nearGnDet, adjectival);
    } else if (c.auxiliary == 1) {
        gn(c.objectGn, adjectival);
        gn(c.objectNear, adjectival);
        // Sans COD avant, le participe reste invariable ; encore faut-il avoir trouvé le COD après.
        gn(!c.objectGn && !c.objectNear && c.objectAfter ? uint8_t(Masc | Sing) : uint8_t(0), adjectival);
        gn(!c.objectGn && !c.objectNear && !c.objectAfter && !c.undecided ? uint8_t(Masc | Sing) : uint8_t(0), adjectival);
    } else {
        gn(c.headGn, adjectival | 1u << Det);
        gn(c.headGnDet, adjectival | 1u << Det);
        gn(c.detGn, nominal);
        gn(c.adjGn, nominal);
    }
    // Désaccord net : la forme écrite ne s'accorde avec aucun des mots possibles.
    const auto clear = [&](int a, int b, bool bad, bool good) { e.clear |= a && b && bad && good; };
    if (c.anyPersons)
        clear(1, 1, personAgreement(m_lexicon, written, c.anyPersons) == 2, personAgreement(m_lexicon, candidate, c.persons) == 1);
    const auto clearGn = [&](uint8_t any, uint8_t main, unsigned kinds) {
        if (!any || !main)
            return;
        const int a = agreement(m_lexicon, written, any, kinds), b = agreement(m_lexicon, candidate, main, kinds);
        clear(1, 1, a < 3, b == 3);
    };
    if (c.auxiliary >= 2) clearGn(c.anySubject, c.subjectGn, adjectival);
    if (c.auxiliary == 1) clearGn(c.anyObject, c.objectClitic ? c.objectNear : c.objectGn, adjectival);
    if (c.auxiliary == 0) clearGn(c.anyHead, c.headGn, adjectival | 1u << Det);
    clearGn(c.anyDet, c.anyDet, 1u << Noun);
    if (c.mood && c.mood <= 3) {
        // 1 : subjonctif imposé ; 2 : pas de conditionnel ni de futur après « si » ; 3 : pas de futur après « si » + imparfait.
        const auto fits = [&](int form) {
            bool finite = false, ok = false;
            for (const Analysis *a = m_lexicon.begin(form); a != m_lexicon.end(form); ++a)
                if (a->pos == Verb && (a->modes & Finite)) {
                    finite = true;
                    ok |= c.mood == 1 ? (a->modes & (SubjPres | SubjImp)) != 0 : c.mood == 2 ? (a->modes & (Pres | Imperf | Past)) != 0 : (a->modes & ~Fut & Finite) != 0;
                }
            return finite ? int(ok) : -1;
        };
        const int a = fits(written), b = fits(candidate);
        if (a >= 0 && b >= 0 && a != b) {
            e.mood = b ? 1 : 2;
            e.clear |= b == 1;
            ++(b ? e.repaired : e.broken);
        }
    }
    e.code = e.code * 4 + uint32_t(c.auxiliary); // moins de 65 536 combinaisons
    return e;
}

static void softmax(std::vector<std::pair<float, int>> &v)
{
    float top = -1e30f, total = 0;
    for (const auto &[x, f] : v)
        top = std::max(top, x);
    for (auto &[x, f] : v)
        total += x = std::exp(x - top);
    for (auto &[x, f] : v)
        x /= total;
}

static bool announcesFuture(const Sentence &s)
{
    return std::any_of(s.begin(), s.end(), [](const Token &t) {
        return t.lower == "demain" || t.lower == "prochain" || t.lower == "prochaine" || t.lower == "bientôt" || t.lower == "dès" || t.lower == "lorsque";
    }) && std::none_of(s.begin(), s.end(), [](const Token &t) { return t.lower == "si" || t.lower == "s'"; });
}

// Le mode que la phrase impose, à la même personne et si possible au même temps ; -1 s'il convient déjà.
int Corrector::imposedMood(const Context &c, int written, const std::vector<std::pair<float, int>> &ranking) const
{
    if (!c.mood || c.mood > 3)
        return -1;
    const uint16_t wanted = c.mood == 1 ? SubjPres : c.mood == 2 ? Imperf : Cond; // « si je serais » -> « si j'étais »
    uint8_t persons = 0;
    bool wrong = false;
    for (const Analysis *a = m_lexicon.begin(written); a != m_lexicon.end(written); ++a)
        if (a->pos == Verb && (a->modes & Finite)) {
            if (c.mood == 1 && (a->modes & (SubjPres | SubjImp))) {
                if (c.pronounSubject != 2 || !c.persons || (a->persons & c.persons) || (a->modes & SubjImp))
                    return -1;
                wrong = true;
            }
            if ((c.mood == 2 && (a->modes & (Pres | Imperf | Past))) || (c.mood == 3 && (a->modes & ~Fut & Finite)))
                return -1;
            wrong |= c.mood == 1 ? (a->modes & (Pres | Fut)) != 0 : c.mood == 2 ? (a->modes & Cond) != 0 : (a->modes & Fut) != 0;
            persons |= a->persons;
        }
    if (c.persons && (c.pronounSubject == 2 || (c.persons & persons)))
        persons = c.pronounSubject == 2 ? c.persons : persons & c.persons;
    if (!wrong)
        return -1;
    for (const auto &[p, f] : ranking)
        for (const Analysis *a = m_lexicon.begin(f); a != m_lexicon.end(f); ++a)
            if (a->pos == Verb && (a->modes & wanted) && (a->persons & persons))
                return f;
    // « Il faut que tu fait » change à la fois de personne et de mode.
    // Les ensembles de confusion ne contiennent pas toujours cette forme.
    if (c.mood == 1 && c.pronounSubject == 2 && std::has_single_bit(persons)) {
        int match = -1;
        for (auto a = m_lexicon.begin(written); a != m_lexicon.end(written); ++a) {
            if (a->pos != Verb || !(a->modes & Finite)) continue;
            const auto [first, last] = m_lexicon.lemmaForms(a->lemma);
            for (auto f = first; f != last; ++f)
                for (auto b = m_lexicon.begin(*f); b != m_lexicon.end(*f); ++b)
                    if (b->lemma == a->lemma && (b->modes & wanted) && (b->persons & persons)) {
                        if (match >= 0 && *f != match) return -1;
                        match = *f;
                    }
        }
        return match;
    }
    return -1;
}

// Personne du pronom sujet qui précède, séparé au plus par des pronoms compléments, et sa place ; {0, -1} sinon.
static std::pair<uint8_t, int> stuckSubject(const Sentence &s, int i)
{
    static const std::unordered_map<std::string_view, uint8_t> subjects = {{"je", 1}, {"j'", 1}, {"tu", 2}, {"il", 4}, {"on", 4}, {"elle", 4}, {"ils", 32}, {"elles", 32}};
    static const std::unordered_set<std::string_view> clitics = {"ne", "n'", "me", "m'", "te", "t'", "se", "s'", "le", "la", "l'", "les",
                                                                 "lui", "leur", "nous", "vous", "y", "en"};
    for (int j = i - 1; j >= 0 && j > i - 5; --j) {
        if (const auto p = subjects.find(s[size_t(j)].lower); p != subjects.end())
            return {p->second, j};
        if (!clitics.contains(s[size_t(j)].lower))
            break;
    }
    return {0, -1};
}

// Verbe d'état dont le mot i est l'attribut, même séparé par une locution (« sont par nature insaisissables ») ;
// `apart` dit s'il y en a une : l'analyseur rattache alors volontiers l'adjectif au nom de la locution. -1 sinon.
static int stateVerb(const Sentence &s, int i, const Lexicon &lexicon, bool *apart)
{
    static const std::unordered_set<std::string_view> nouns = {"nature", "point", "jour", "partie", "façon", "manière", "général", "réalité", "moyenne", "principe", "outre", "instant", "moment",
        "fait", "effet", "vérité", "pratique", "temps", "cas", "définition", "exemple", "conséquent", "fois", "titre", "occasion", "majorité", "grande"};
    static const std::unordered_set<std::string_view> small = {"par", "en", "à", "de", "d'", "du", "ce", "un", "une", "toute", "tout", "tous", "certaine", "certain", "chaque", "même", "la", "le", "bonne", "grande", "autre", "quelque"};
    static const std::unordered_set<std::string_view> adverbs = {"pas", "plus", "jamais", "très", "trop", "si", "aussi", "assez", "bien", "tout", "toujours", "encore", "souvent", "déjà", "vraiment", "également", "peu",
        "tellement", "parfois", "donc", "moins", "tous", "toutes", "presque", "ainsi", "même", "surtout", "particulièrement", "extrêmement", "totalement", "complètement", "relativement"};
    static const std::unordered_set<std::string_view> verbs = {"être", "sembler", "paraître", "rester", "demeurer", "devenir", "sentir"};
    const auto w = [&](int k) -> const std::string & { return s[size_t(k)].lower; };
    const auto skip = [&](int k) {
        for (int left = 3; k >= 0 && left > 0 && (adverbs.contains(w(k)) || w(k)[0] == '-'); --left) --k;
        return k;
    };
    int k = skip(i - 1);
    *apart = false;
    if (k >= 2 && nouns.contains(w(k)) && small.contains(w(k - 1))) {
        *apart = true;
        for (--k; k >= 0 && small.contains(w(k)); --k) {}
        k = skip(k);
    }
    return k >= 0 && s[size_t(k)].form >= 0 && hasLemma(lexicon, s[size_t(k)].form, verbs) ? k : -1;
}

// Changer seulement la personne, en conservant le temps et le lemme.
// Le passé simple et certaines formes rares ne sont pas dans les confusions.
static int inflectPerson(const Lexicon &lexicon, int written, uint8_t person, bool indicative)
{
    int match = -1;
    for (auto a = lexicon.begin(written); a != lexicon.end(written); ++a) {
        const uint16_t modes = a->modes & (indicative ? Pres | Imperf | Past | Fut | Cond : Finite & ~Imper);
        if (a->pos != Verb || !modes) continue;
        const auto [first, last] = lexicon.lemmaForms(a->lemma);
        for (auto f = first; f != last; ++f)
            for (auto b = lexicon.begin(*f); b != lexicon.end(*f); ++b) {
                if (a->lemma != b->lemma || !(modes & b->modes) || !(person & b->persons)) continue;
                if (match >= 0 && match != *f) return -1;
                match = *f;
            }
    }
    return match;
}

// « Dans la cour jouent les enfants », « nous repartirent », « la discordance entre
// les résultats et le discours » : le sujet se reconnaît sans l'aide de l'arbre.
bool Corrector::unmistakable(const Sentence &s, int subject, int verb) const
{
    if (subject > verb) return true;
    if (m_parser.tags()[s[size_t(subject)].tag] == u"PRON") return verb - subject <= 3;
    if (s[size_t(subject) + 1].lower != "entre") return false;
    return std::count_if(s.begin() + subject + 2, s.begin() + verb, [](const Token &t) { return t.lower == "et"; }) == 1
        && std::none_of(s.begin() + subject + 2, s.begin() + verb, [&](const Token &t) { return t.tag == m_ids.punct || m_ids.verbal[size_t(t.tag)]; });
}

// « Votre demande a bien été pris en compte » : rien d'autre que l'auxiliaire et des
// adverbes entre le sujet et le participe, et le sujet ouvre la proposition.
bool Corrector::adjacentSubject(const Sentence &s, int subject, int i) const
{
    const int adverb = m_parser.findTag(u"ADV"_s);
    if (subject < 1 || subject >= i - 1 || s[size_t(subject)].tag != m_ids.noun || !gnOf(m_lexicon, s[size_t(subject) - 1].form, 1u << Det)) return false;
    if (subject > 1 && s[size_t(subject) - 2].tag != m_ids.punct) return false;
    return std::all_of(s.begin() + subject + 1, s.begin() + i, [&](const Token &t) { return t.tag == adverb || m_parser.tags()[t.tag].startsWith(u"AUX"); });
}

Corrector::Choice Corrector::choose(const Sentence &s, const Links &links, int i) const
{
    const int written = s[size_t(i)].form;
    const Context c = contextOf(s, links, i);
    Choice r;
    std::vector<std::pair<float, int>> ranking;
    for (int f : m_confusions.of(written))
        ranking.push_back({score(c, f, written), f});
    softmax(ranking);
    r.written = ranking[0].first; // la forme écrite est en tête des confusions
    ranking.erase(ranking.begin());
    std::sort(ranking.begin(), ranking.end(), std::greater<>());
    if (ranking.empty())
        return r;
    // Si plusieurs corrections se partagent les voix, la forme écrite n'en est pas moins fausse.
    r.form = ranking[0].second;
    r.confidence = 1 - r.written;
    if (const int imposed = imposedMood(c, written, ranking); imposed >= 0) {
        r.form = imposed;
        r.certain = true;
    }
    if (c.perception && agreement(m_lexicon, written, c.expectedGn, 1u << Verb) == 3) return {};
    if (c.expectedGn && !r.certain) {
        const uint8_t own = gnOf(m_lexicon, written, 1u << Adj | 1u << Verb);
        uint8_t target = c.expectedGn;
        // « nous » indique le nombre mais ne dit rien du genre.
        if ((target & 3) == 3) target &= uint8_t(own | 12);
        if ((target & 12) == 12) target &= uint8_t(own | 3);
        if (own && std::has_single_bit(unsigned(target & 3)) && std::has_single_bit(unsigned(target & 12))
            && (own & target) != target) {
            int match = -1;
            for (const auto &[p, f] : ranking) {
                if (kind(written, f) != Agreement || agreement(m_lexicon, f, target, 1u << Adj | 1u << Verb) != 3) continue;
                if (match >= 0) { match = -1; break; }
                match = f;
            }
            if (match >= 0 && (c.perception || r.confidence >= kPlausibleAgreement || adjacentSubject(s, c.subject, i))) {
                r.form = match;
                r.certain = true;
            }
        }
    }
    if (c.fronted && !r.certain) {
        // Ne pas substituer un infinitif à un participe déjà bien accordé.
        if (agreement(m_lexicon, written, c.objectGn, 1u << Verb) == 3)
            return {};
        int match = -1;
        for (const auto &[p, f] : ranking) {
            if (agreement(m_lexicon, f, c.objectGn, 1u << Verb) != 3 || kind(written, f) != Agreement) continue;
            if (match >= 0) { match = -1; break; }
            match = f;
        }
        // Une autre erreur de flexion peut être mieux étayée. Le COD
        // ne doit pas imposer une analyse dont le genre reste ambigu.
        const bool certainNumber = std::has_single_bit(unsigned(c.objectGn & (Sing | Plur)));
        const bool certainGender = std::has_single_bit(unsigned(c.objectGn & (Masc | Fem)));
        if (match >= 0 && certainNumber && certainGender && (kind(written, r.form) == Agreement || r.confidence < 0.9f)) {
            r.form = match;
            r.certain = true;
        }
    }
    // « les », « l' » ne disent pas le genre : on garde celui qui est écrit, l'autre reste proposé.
    if (c.auxiliary == 1 && c.objectClitic && (c.objectNear & Masc) && (c.objectNear & Fem)) {
        const uint8_t wanted = uint8_t((gnOf(m_lexicon, written, 1u << Verb) & (Masc | Fem)) | (gnOf(m_lexicon, r.form, 1u << Verb) & (Sing | Plur)));
        for (const auto &[p, f] : ranking)
            if (gnOf(m_lexicon, f, 1u << Verb) == wanted) {
                r.form = f;
                break;
            }
    }
    // « leur clés » : on oublie un « s » muet bien plus souvent qu'on n'en ajoute un.
    const auto pluralNoun = [&](int k) {
        const Token &o = s[size_t(k)];
        return o.form >= 0 && o.tag == m_ids.noun && gnOf(m_lexicon, o.form, 1u << Noun) && !(gnOf(m_lexicon, o.form, 1u << Noun) & Sing)
            && ((s[size_t(k - 1)].tag == m_parser.findTag(u"DET"_s) && o.label == m_ids.obj)
                || std::none_of(m_lexicon.begin(o.form), m_lexicon.end(o.form), [](const Analysis &a) { return a.pos == Verb; }));
    };
    if (s[size_t(i)].lower == "leur" && i + 1 < int(s.size()) && pluralNoun(i + 1)) {
        for (const auto &[p, f] : ranking)
            if (m_lexicon.text(f) == "leurs") {
                r.form = f;
                r.certain = true;
            }
    }
    // Les numéros de voirie sont exclus en amont par les exceptions
    // d'adresse. Exiger un entier et le nom auquel il se rattache.
    if (i > 0 && s[i - 1].text.toInt() >= 2 && s[i - 1].head == i && s[i - 1].label == m_ids.nummod
        && s[i].tag == m_ids.noun && (gnOf(m_lexicon, written, 1u << Noun) & 12) == Sing) {
        for (const auto &[p, f] : ranking)
            if ((gnOf(m_lexicon, f, 1u << Noun) & 12) == Plur
                && std::any_of(m_lexicon.begin(written), m_lexicon.end(written), [&](const Analysis &a) {
                    return a.pos == Noun && std::any_of(m_lexicon.begin(f), m_lexicon.end(f), [&](const Analysis &b) {
                        return b.pos == Noun && b.lemma == a.lemma;
                    });
                })) {
                r.form = f;
                r.certain = true;
                break;
            }
    }
    // Pronom sujet collé au verbe : « tu leur portes » est juste, « je vous écrit » est faux, quoi qu'en dise l'arbre.
    uint8_t person = stuckSubject(s, i).first;
    if (const size_t t = size_t(s[size_t(i)].tag); !person && m_ids.verbal[t] && !m_ids.participle[t] && int(t) != m_ids.infinitive && int(t) != m_ids.present)
        person = clearSubject(s, i, m_lexicon, m_parser).persons;
    if (!person && i > 0 && !c.auxiliary && !r.certain
        && (m_ids.participle[c.tag] || m_parser.tags()[c.tag] == u"ADJ")
        && std::any_of(m_lexicon.begin(written), m_lexicon.end(written), [](const Analysis &a) {
            return a.pos == Verb && (a.modes & Pres);
        }) && std::none_of(s.begin(), s.end(), [&](const Token &o) {
            return m_parser.tags()[o.tag] == u"AUX" || m_parser.tags()[o.tag] == u"VERB";
        })) {
        // Sans verbe conjugué apparent, vérifier la lecture verbale de
        // l'homographe en réanalysant le texte avec la flexion attendue.
        const auto subject = clearSubject(s, i, m_lexicon, m_parser);
        if (subject.persons && personAgreement(m_lexicon, written, subject.persons) == 2) {
            const int candidate = inflectPerson(m_lexicon, written, subject.persons, true);
            if (candidate >= 0) {
                Sentence trial = s;
                trial[i].set(QString::fromUtf8(m_lexicon.text(candidate).data()), m_lexicon);
                m_parser.parse(trial);
                if (trial[subject.head].head == i && trial[subject.head].label == m_ids.nsubj
                    && m_parser.tags()[trial[i].tag] == u"VERB")
                    person = subject.persons;
            }
        }
    }
    // « Je vous contact », « je t'appel » : le nom écrit ressemble
    // à la forme verbale attendue, sans partager son lemme. Valider le
    // verbe dérivé et la personne dans le lexique.
    if (!r.certain && person && (person == 1 || person == 2 || person == 4) && !c.auxiliary
        && s[i].lower.size() >= 4 && !c.mood && stuckSubject(s, i).first
        && gnOf(m_lexicon, written, 1u << Noun)
        && std::none_of(m_lexicon.begin(written), m_lexicon.end(written), [](const Analysis &a) { return a.pos != Noun; })) {
        const auto infinitive = s[i].lower + "er";
        const int base = m_lexicon.find(infinitive);
        if (base >= 0)
            for (auto v = m_lexicon.begin(base); v != m_lexicon.end(base); ++v) {
                if (v->pos != Verb || !(v->modes & Inf) || m_lexicon.lemma(v->lemma) != infinitive) continue;
                const auto [first, last] = m_lexicon.lemmaForms(v->lemma);
                for (auto f = first; f != last; ++f) {
                    if (m_lexicon.form(*f).frequency < 3 || !m_lexicon.text(*f).starts_with(s[i].lower)) continue;
                    if (!std::any_of(m_lexicon.begin(*f), m_lexicon.end(*f), [&](const Analysis &a) {
                        return a.lemma == v->lemma && (a.modes & Pres) && (a.persons & person);
                    })) continue;
                    r.form = *f;
                    r.certain = true;
                    break;
                }
            }
    }
    const auto conjugated = [&](int form) {
        return std::any_of(m_lexicon.begin(form), m_lexicon.end(form),
                           [&](const Analysis &a) { return a.pos == Verb && (a.modes & Finite & ~Imper) && (a.persons & person); });
    };
    const bool agrees = person && conjugated(written);
    if (!r.certain && !agrees && c.mood != 1 && c.mood != 2) {
        const uint8_t wanted = person ? person : c.coordinated ? 0
            : supportedSubject(s, c.subject, i, m_lexicon, m_parser);
        if (wanted && personAgreement(m_lexicon, written, wanted) == 2) {
            // « Ils prennent » peut être un subjonctif ou un indicatif.
            // Sans subordonnant, préférer « il prend » à « il prenne ».
            const bool indicative = !c.mood && std::any_of(m_lexicon.begin(written), m_lexicon.end(written),
                [](const Analysis &a) { return a.pos == Verb && (a.modes & (Pres | Imperf | Past | Fut | Cond)); });
            int candidate = inflectPerson(m_lexicon, written, wanted, indicative);
            if (candidate < 0 && person)
                for (const auto &[p, f] : ranking)
                    if (conjugated(f) && kind(written, f) == Person) {
                        candidate = f;
                        break;
                    }
            if (candidate >= 0 && candidate != written) {
                bool confirmed = person != 0;
                if (!confirmed) {
                    // L'accord du verbe a pu tromper l'analyseur. Lorsque
                    // l'arbre est notre seul indice, exiger un lien stable.
                    Sentence trial = s;
                    trial[size_t(i)].set(QString::fromUtf8(m_lexicon.text(candidate).data()), m_lexicon);
                    m_parser.parse(trial);
                    confirmed = supportedSubject(trial, c.subject, i, m_lexicon, m_parser) == wanted;
                }
                // Sans pronom, le sujet ne tient qu'à l'arbre, qui rattache parfois le
                // verbe à un nom éloigné. Sauf construction sans équivoque, le modèle
                // statistique doit lui aussi la juger plausible.
                if (confirmed && !person && !unmistakable(s, c.subject, i)) {
                    const auto p = std::find_if(ranking.begin(), ranking.end(), [&](const auto &x) { return x.second == candidate; });
                    confirmed = p != ranking.end() && p->first >= kPlausibleVerb;
                }
                if (confirmed) {
                    r.form = candidate;
                    r.certain = true;
                }
            }
        }
    }
    const Kind k = kind(written, r.form);
    const Evidence e = evidence(c, written, r.form);
    r.pattern = uint32_t(k) << 24 | e.code << 8 | uint32_t(std::min(e.repaired, 3)) | (e.broken ? 4u : 0u) | uint32_t(k == Person ? c.pronounSubject : c.auxiliary) << 3
        | uint32_t(e.mood) << 5 | (e.clear ? 128u : 0u);
    // Un temps ne se conteste que si la phrase en impose un autre, ou si les deux s'entendent pareil (« serai / serais »).
    r.certain |= k == Agreement && e.clear && c.auxiliary == 1 && c.objectSure && !e.broken;
    if (r.certain)
        r.confidence = std::max(r.confidence, kCertain); // une règle de grammaire, pas une affaire de fréquence
    if (k == Tense && e.mood != 1) {
        const auto has = [&](int form, uint16_t mode) {
            return std::any_of(m_lexicon.begin(form), m_lexicon.end(form), [&](const Analysis &a) { return a.pos == Verb && (a.modes & mode); });
        };
        if (m_lexicon.form(written).sound != m_lexicon.form(r.form).sound
            || (has(written, Cond) && has(r.form, Fut) && c.mood != 5 && !announcesFuture(s)))
            r.confidence = 0, r.certain = false; // « je viendrais » se suffit à lui-même
    }
    if ((k == NounNumber || k == Person || k == Agreement) && agrees)
        r.confidence = 0, r.certain = false;
    // Verbe d'état et attribut du même nombre : c'est l'arbre qui se trompe de nom.
    constexpr unsigned qualifying = 1u << Adj | 1u << Verb;
    if (const uint8_t own = gnOf(m_lexicon, written, qualifying), other = gnOf(m_lexicon, r.form, qualifying); own && k != Person && !r.certain) {
        bool apart = false;
        if (const int v = stateVerb(s, i, m_lexicon, &apart); v >= 0) {
            uint8_t persons = 0;
            for (const Analysis *a = m_lexicon.begin(s[size_t(v)].form); a != m_lexicon.end(s[size_t(v)].form); ++a)
                if (a->pos == Verb && (a->modes & Finite)) persons |= a->persons;
            const uint8_t number = uint8_t((persons & (1 | 2 | 4 | 16) ? Sing : 0) | (persons & (8 | 16 | 32) ? Plur : 0));
            if (persons && (own & number) && (!(other & own & (Sing | Plur)) || apart))
                r.confidence = 0;
        }
    }
    if (k == Agreement && c.undecided && c.auxiliary == 1) return {};
    if (k == Person && i >= 3 && s[i - 1].lower == "ne" && (s[i - 2].lower == "toi" || s[i - 2].lower == "moi")
        && s[i - 3].lower == "ni") return {};
    if (k == NounNumber && i > 0 && s[size_t(i - 1)].lower == "leur" && pluralNoun(i))
        r.confidence = 0, r.certain = false;
    r.ranking = std::move(ranking);
    return r;
}

float Corrector::threshold(uint32_t pattern) const
{
    auto it = m_thresholds.find(pattern);
    if (it == m_thresholds.end())
        it = m_thresholds.find(similar(pattern));
    if (it == m_thresholds.end())
        it = m_thresholds.find(clearness(pattern));
    if (it == m_thresholds.end())
        it = m_thresholds.find(family(pattern));
    return it == m_thresholds.end() ? 0.99f : it->second;
}

Corrector::Choice Corrector::choose(const Sentence &s, int i) const
{
    const Readings readings(s, m_lexicon, m_parser);
    const auto view = readings.at(i);
    return choose(view.sentence, view.links, view.index);
}

std::vector<Corrector::Choice> Corrector::choices(const Sentence &s, const Sentence *changed) const
{
    const Readings readings(s, m_lexicon, m_parser);
    std::vector<Choice> out(s.size());
    for (int i = 0; i < int(s.size()); ++i) {
        if ((changed && s[i].form == (*changed)[i].form) || !eligible(s, i)) continue;
        const auto view = readings.at(i);
        out[i] = choose(view.sentence, view.links, view.index);
    }
    return out;
}

// --- Orthographe ------------------------------------------------------------

std::vector<std::pair<float, int>> Corrector::spelling(const Sentence &s, const Links &links, int i) const
{
    const QString w = QString::fromStdString(s[size_t(i)].lower);
    const Context c = contextOf(s, links, i);
    auto out = m_spelling.nearby(w, w.size() <= 4 ? 1.f : 2.f);
    // Pour un mot inconnu, le classement appris peut privilégier un verbe
    // même si l'arbre lui rattache un déterminant (« un essay »). Réserver
    // le bonus aux graphies très proches pour épargner les emprunts.
    const bool nominal = c.detGn && (c.tag == m_ids.noun || m_parser.tags()[c.tag] == u"X");
    for (auto &[cost, f] : out) {
        const bool agrees = nominal && cost <= 0.7f && agreement(m_lexicon, f, c.detGn, 1u << Noun) == 3;
        cost = -3.5f * cost + 0.6f * float(m_lexicon.form(f).frequency) + (agrees ? 2.5f : 0.f);
    }
    const size_t keep = std::min<size_t>(out.size(), 60);
    std::partial_sort(out.begin(), out.begin() + long(keep), out.end(), std::greater<>());
    out.resize(keep);
    // Après un sujet certain, privilégier les terminaisons compatibles
    // pour les mots inconnus (« nous recevont », « toi et moi devont »).
    uint8_t person = stuckSubject(s, i).first;
    if (!person && i && (s[i - 1].lower == "nous" || s[i - 1].lower == "vous")
        && (i == 1 || s[i - 1].label == m_ids.nsubj)) person = s[i - 1].lower == "nous" ? 8 : 16;
    if (i >= 3 && s[i - 2].lower == "et" && s[i - 1].lower == "moi") person = 8;
    for (auto &[x, f] : out) {
        x += score(c, f, -1);
        if (!person) continue;
        const auto expected = [&](const Analysis &a) {
            return a.pos == Verb && (a.modes & (Pres | Imperf | Cond | Fut)) && (a.persons & person);
        };
        if (std::any_of(m_lexicon.begin(f), m_lexicon.end(f), expected)) {
            x += 2;
            if (person == 8 && s[i].lower.ends_with("ont")
                && m_lexicon.text(f) == s[i].lower.substr(0, s[i].lower.size() - 1) + "s") x += 12;
        }
    }
    std::sort(out.begin(), out.end(), std::greater<>());
    if (out.size() > 6)
        out.resize(6);
    return out;
}

// --- Vérification d'un texte ------------------------------------------------

static QString cased(QString w, const QString &model)
{
    if (model.size() > 1 && model == model.toUpper() && model[1].isLetter())
        return w.toUpper();
    if (!w.isEmpty() && model[0].isUpper())
        w[0] = w[0].toUpper();
    return w;
}

void Corrector::explain(const Sentence &s, const Links &links, int i, int form, Finding &f) const
{
    const auto tr = [](const char *t) { return QCoreApplication::translate("Moteur", t); };
    const Context c = contextOf(s, links, i);
    const int written = s[size_t(i)].form;
    const auto name = [&](int k) { return s[size_t(k)].text; };
    constexpr unsigned adjectival = 1u << Adj | 1u << Verb;
    bool verb = false, infinitive = false, participle = false, wasInfinitive = false, sameLemma = false;
    for (const Analysis *a = m_lexicon.begin(form); a != m_lexicon.end(form); ++a) {
        verb |= a->pos == Verb && (a->modes & Finite);
        infinitive |= a->pos == Verb && (a->modes & Inf);
        participle |= a->pos == Verb && (a->modes & PastPart);
        for (const Analysis *b = m_lexicon.begin(written); b != m_lexicon.end(written); ++b) {
            sameLemma |= a->lemma == b->lemma;
            wasInfinitive |= b->pos == Verb && (b->modes & Inf);
        }
    }
    const auto better = [&](uint8_t gn, unsigned kinds) {
        return gn && agreement(m_lexicon, form, gn, kinds) == 3 && agreement(m_lexicon, written, gn, kinds) < 3;
    };
    f.category = u"accord"_s;
    if (!sameLemma) {
        f.category = u"orthographe"_s;
        f.explanation = tr("Homophone : dans ce contexte, on attend « %1 ».").arg(f.correction);
    } else if (verb && c.subject >= 0 && personAgreement(m_lexicon, form, c.persons) == 1
               && personAgreement(m_lexicon, written, c.persons) == 2) {
        f.explanation = c.coordinated ? tr("Le verbe s'accorde avec ses sujets coordonnés, « %1 » et le suivant.").arg(name(c.subject))
                                      : tr("Le verbe s'accorde avec son sujet, « %1 ».").arg(name(c.subject));
    } else if (const int pronoun = stuckSubject(s, i).second; verb && kind(written, form) == Person && pronoun >= 0) {
        f.explanation = tr("Le verbe s'accorde avec son sujet, « %1 ».").arg(name(pronoun));
    } else if (participle && wasInfinitive) {
        f.category = u"conjugaison"_s;
        f.explanation = c.auxiliary ? tr("Après l'auxiliaire, on emploie le participe passé.") : tr("On attend ici le participe passé.");
    } else if (infinitive) {
        f.category = u"conjugaison"_s;
        f.explanation = tr("On attend ici l'infinitif.");
    } else if (c.auxiliary >= 2 && c.subject >= 0 && better(c.subjectGn, adjectival)) {
        f.explanation = tr(c.auxiliary == 3 ? "L'attribut s'accorde avec le sujet, « %1 »."
                                            : "Avec « être », le participe passé s'accorde avec le sujet, « %1 ».").arg(name(c.subject));
    } else if (c.perception) {
        f.explanation = c.expectedGn == (Masc | Sing)
            ? tr("L'antécédent est l'objet de l'infinitif. Le participe reste invariable.")
            : tr("L'antécédent accomplit l'action de l'infinitif. Le participe s'accorde avec lui.");
    } else if (c.auxiliary == 1 && better(c.objectGn, adjectival)) {
        f.explanation = c.antecedent >= 0
            ? tr("Avec « avoir », le participe s'accorde avec le complément direct placé avant, « %1 ».").arg(name(c.antecedent))
            : tr("Avec « avoir », le participe s'accorde avec le complément direct placé avant.");
    } else if (c.auxiliary == 1 && participle) {
        f.explanation = tr("Avec « avoir », le participe reste invariable sans complément direct placé avant.");
    } else if (c.agreesWith >= 0 && better(c.headGn, adjectival | 1u << Det)) {
        f.explanation = tr("S'accorde en genre et en nombre avec « %1 ».").arg(name(c.agreesWith));
    } else if (better(c.detGn, 1u << Noun | 1u << Adj)) {
        f.explanation = tr("Le nom s'accorde avec son déterminant.");
    } else if (verb && c.mood && c.mood <= 3 && evidence(c, written, form).mood == 1) {
        f.category = u"conjugaison"_s;
        f.explanation = c.mood == 1 ? tr("Cette tournure demande le subjonctif.")
            : c.mood == 2           ? tr("Après « si », la condition se met à l'indicatif présent ou imparfait, pas au conditionnel.")
                                    : tr("Après « si » suivi de l'imparfait, le verbe principal se met au conditionnel.");
    } else if (verb) {
        f.category = u"conjugaison"_s;
        f.explanation = tr("Forme du verbe inattendue dans ce contexte.");
    } else {
        f.explanation = tr("Accord inattendu dans ce contexte.");
    }
}

std::vector<float> Corrector::weights(const Sentence &s, int i, int candidate) const
{
    uint64_t f[kMax];
    const int n = features(contextOf(s, Links(s), i), candidate, s[size_t(i)].form, f);
    std::vector<float> w;
    for (int k = 0; k < n; ++k)
        w.push_back(float(m_packed[slot(f[k])]) * m_unit);
    return w;
}

Kind Corrector::kind(int written, int candidate) const
{
    bool sameLemma = false, finiteW = false, finiteC = false, sharedMode = false, infW = false, infC = false, partC = false, partW = false;
    unsigned kinds = 0;
    for (const Analysis *a = m_lexicon.begin(written); a != m_lexicon.end(written); ++a)
        for (const Analysis *b = m_lexicon.begin(candidate); b != m_lexicon.end(candidate); ++b) {
            if (a->lemma != b->lemma)
                continue;
            sameLemma = true;
            if (a->pos == b->pos) kinds |= 1u << a->pos;
            if (a->pos != Verb || b->pos != Verb) continue;
            finiteW |= (a->modes & Finite) != 0;
            finiteC |= (b->modes & Finite) != 0;
            sharedMode |= (a->modes & b->modes & Finite) != 0;
            infW |= (a->modes & Inf) != 0;
            infC |= (b->modes & Inf) != 0;
            partW |= (a->modes & PastPart) != 0;
            partC |= (b->modes & PastPart) != 0;
        }
    if (!sameLemma) return Homophone;
    if (kinds >> Det & 1) return Determiner;
    if (infW != infC) return InfOrPart;
    if (partW && partC) return Agreement;
    if (finiteW && finiteC) return sharedMode ? Person : Tense;
    if (kinds >> Adj & 1) return Agreement;
    if (kinds >> Noun & 1) return NounNumber;
    return OtherKind;
}

std::vector<Corrector::Opinion> Corrector::opinions(const QString &text, const std::vector<Proposal> &proposals) const
{
    std::vector<Opinion> out(proposals.size());
    if (proposals.empty())
        return out;
    for (Sentence &s : tokenize(text, m_lexicon)) {
        std::optional<Readings> readings;
        for (size_t p = 0; p < proposals.size(); ++p) {
            const Proposal &q = proposals[p];
            const auto t = std::find_if(s.begin(), s.end(), [&](const Token &t) { return t.start == q.start && t.text.size() == q.length; });
            if (t == s.end())
                continue;
            if (!readings) {
                m_parser.parse(s);
                readings.emplace(s, m_lexicon, m_parser);
            }
            const int i = int(t - s.begin()), form = m_lexicon.find(q.form.toLower().toStdString());
            if (form < 0 || !eligible(s, i))
                continue;
            const auto view = readings->at(i);
            const Context context = contextOf(view.sentence, view.links, view.index);
            const Kind k = kind(t->form, form);
            const int link = k == Person || k == Tense ? context.subject
                : context.auxiliary == 1 ? context.antecedent : context.auxiliary >= 2 ? context.subject : context.agreesWith;
            if (link >= 0) {
                const int start = view.sentence[size_t(link)].start;
                const auto head = std::find_if(s.begin(), s.end(), [&](const Token &token) { return token.start == start; });
                if (head != s.end())
                    out[p].gap = std::abs(int(head - s.begin()) - i) - 1;
            }
            if ((context.fronted && agreement(m_lexicon, t->form, context.objectGn, 1u << Verb) == 3)
                || (context.undecided && k == Agreement && context.auxiliary == 1)) {
                out[p].support = 0;
                continue;
            }
            if (k == Person) {
                const auto sub = clearSubject(view.sentence, view.index, m_lexicon, m_parser);
                if (sub.persons && personAgreement(m_lexicon, t->form, sub.persons) == 1
                    && personAgreement(m_lexicon, form, sub.persons) == 2) {
                    out[p].support = 0;
                    continue;
                }
            }
            const Choice c = choose(view.sentence, view.links, view.index);
            for (const auto &[x, f] : c.ranking)
                if (f == form)
                    out[p].support = c.certain ? float(c.form == f) : x / std::max(1e-9f, x + c.written);
        }
    }
    return out;
}

// « je serais » -> « j'étais » : la correction peut changer la forme du petit mot qui précède.
static void adjustElision(const QString &text, const Token &before, Finding &f)
{
    static const QHash<QString, QString> elided = {{u"je"_s, u"j'"_s}, {u"ne"_s, u"n'"_s}, {u"de"_s, u"d'"_s}, {u"que"_s, u"qu'"_s},
                                                   {u"me"_s, u"m'"_s}, {u"te"_s, u"t'"_s}, {u"se"_s, u"s'"_s}};
    if (f.error.isEmpty() || f.correction == f.error || f.correction.isEmpty() || !f.error[0].isLetter())
        return;
    const auto vowel = [](QChar c) { return u"aeiou"_s.contains(c.toLower().decomposition().isEmpty() ? c.toLower() : c.toLower().decomposition()[0]) || c.toLower() == u'œ'; };
    const auto silentOrVowel = [&](const QString &w) { return vowel(w[0]) || w[0].toLower() == u'h' || w[0].toLower() == u'y'; };
    const QString word = QString::fromStdString(before.lower);
    QString joined;
    if (elided.contains(word) && !silentOrVowel(f.error) && vowel(f.correction[0])) {
        joined = elided[word];
    } else if (const QString full = elided.key(word); !full.isEmpty() && silentOrVowel(f.error) && !silentOrVowel(f.correction)) {
        joined = full + u' ';
    } else {
        return;
    }
    if (before.text[0].isUpper())
        joined[0] = joined[0].toUpper();
    if (text.contains(QChar(0x2019)) && !text.contains(u'\''))
        joined.replace(u'\'', QChar(0x2019));
    const int end = f.start + f.length;
    f.start = before.start;
    f.length = end - before.start;
    f.error = text.mid(f.start, f.length);
    f.correction = joined + f.correction;
    f.alternatives.clear();
}

// Mots d'une citation étrangère, particules de noms propres : à laisser en paix.
static std::vector<bool> foreignWords(const Sentence &s)
{
    static const QSet<QString> common = {u"the"_s, u"of"_s, u"and"_s, u"its"_s, u"is"_s, u"his"_s, u"her"_s, u"you"_s, u"my"_s, u"your"_s, u"this"_s, u"that"_s,
                                         u"with"_s, u"for"_s, u"from"_s, u"every"_s, u"it"_s, u"to"_s, u"und"_s, u"der"_s, u"das"_s, u"die"_s, u"not"_s, u"are"_s};
    static const QSet<QString> particles = {u"von"_s, u"van"_s, u"den"_s, u"der"_s, u"zu"_s, u"ten"_s, u"dos"_s, u"della"_s, u"di"_s, u"bin"_s, u"ibn"_s, u"ben"_s};
    const int n = int(s.size());
    std::vector<bool> out(s.size(), false);
    for (int i = 0; i < n; ++i) {
        const QString w = QString::fromStdString(s[size_t(i)].lower);
        if (w.startsWith(u"al-") || w.startsWith(u"el-") || (particles.contains(w) && i + 1 < n && (s[size_t(i + 1)].text[0].isUpper() || particles.contains(QString::fromStdString(s[size_t(i + 1)].lower)))))
            out[size_t(i)] = true;
        int end = i, known = 0;
        for (; end < n; ++end) {
            const QString x = QString::fromStdString(s[size_t(end)].lower);
            if (common.contains(x)) ++known;
            else if (s[size_t(end)].form >= 0 || !x[0].isLetter()) break;
        }
        if (end - i >= 4 || (end - i >= 2 && known))
            std::fill(out.begin() + i, out.begin() + end, true);
    }
    return out;
}

// « 1er », « c?ur », « M. Haarder » : ce qui précède interdit d'y voir un mot mal écrit.
static bool attached(const QString &text, const Token &t)
{
    if (t.start == 0)
        return false;
    const QChar before = text[t.start - 1];
    if (before.isDigit() || before == QChar(0xfffd) || (before == u'?' && t.text[0].isLower()))
        return true;
    static const QRegularExpression title(u"(?:^|[\\s(«\"])(?:MM?|Mr|Mrs|Dr|Me|Pr|St|[A-ZÉ])\\.\\s*$"_s);
    return t.text[0].isUpper() && title.match(text.mid(std::max(0, t.start - 6), std::min(6, t.start))).hasMatch();
}

// « Les clés ? Je les ai laissées ici. » Un seul nom, avec son
// déterminant, dans un groupe isolé. Un complément ou une coordination
// rendrait la référence incertaine.
static uint8_t topicGn(const Sentence &s, int end, const Lexicon &lexicon, const Parser &parser)
{
    if (end < 2 || end > 6) return 0;
    const auto tag = [&](int k) -> const QString & { return parser.tags()[s[k].tag]; };
    if (tag(0) != u"DET") return 0;
    uint8_t gn = gnOf(lexicon, s[0].form, 1u << Det);
    bool noun = false;
    for (int k = 1; k < end; ++k) {
        if (tag(k) == u"NOUN" && !noun) {
            noun = true;
            gn &= gnOf(lexicon, s[k].form, 1u << Noun);
        } else if (tag(k) != u"ADJ") {
            return 0;
        }
    }
    return noun && std::has_single_bit(unsigned(gn & 3)) && std::has_single_bit(unsigned(gn & 12)) ? gn : 0;
}

std::vector<Finding> Corrector::check(const QString &text) const
{
    std::vector<Finding> out;
    const auto utf = [&](int form) {
        const std::string_view w = m_lexicon.text(form);
        return QString::fromUtf8(w.data(), qsizetype(w.size()));
    };
    uint8_t previousTopic = 0;
    int previousEnd = 0;
    for (const Sentence &original : tokenize(text, m_lexicon)) {
        Sentence s = original;
        const int n = int(s.size());
        std::vector<Finding> found(s.size());
        const auto record = [&](int i, int form, float confidence, const std::vector<std::pair<float, int>> &ranking, float least) {
            Finding &f = found[size_t(i)];
            const Token &o = original[size_t(i)];
            f.start = o.start;
            f.length = int(o.text.size());
            f.error = o.text;
            f.correction = cased(utf(form), o.text);
            f.confidence = confidence;
            f.alternatives.clear();
            for (const auto &[x, g] : ranking)
                if (const QString w = cased(utf(g), o.text); x > least && w != f.correction && w != o.text)
                    f.alternatives << w;
        };
        m_parser.parse(s);
        // N'utiliser que le tout premier pronom objet après le groupe.
        uint8_t topic = QStringView(text).mid(previousEnd, s.front().start - previousEnd).contains(u'\n') ? 0 : previousTopic;
        previousTopic = s.back().lower == "?" || s.back().lower == "!" ? topicGn(s, n - 1, m_lexicon, m_parser) : 0;
        previousEnd = s.back().start + int(s.back().text.size());
        for (int k = 0; k + 1 < n && k <= 11; ++k) {
            if (s[k].lower == ",") topic = topicGn(s, k, m_lexicon, m_parser);
            if (topic && (s[k].lower == "l'" || s[k].lower == "les")
                && hasLemma(m_lexicon, s[k + 1].form, {"avoir"})) {
                s[k].referent = topic;
                break;
            }
            if (m_ids.verbal[s[k].tag] || (topic && (s[k].tag == m_ids.noun || s[k].tag == m_ids.propn))) break;
        }
        // D'abord l'orthographe, dont le reste dépend.
        bool changed = false;
        {
            const Links links(s);
            const std::vector<bool> foreign = foreignWords(s);
            for (int i = 0; i < n; ++i) {
                const Token &t = s[size_t(i)];
                if (t.form >= 0 || foreign[size_t(i)] || attached(text, t) || t.tag == m_ids.punct || !t.text[0].isLetter() || t.text.size() < 2 || t.text.contains(u'\''))
                    continue;
                if (t.text.contains(u'@') || t.text.contains(u'/') || t.text.contains(u'.')
                    || std::any_of(t.text.begin(), t.text.end(), [](QChar c) { return c.isDigit(); }))
                    continue;
                if (std::any_of(t.text.begin() + 1, t.text.end(), [](QChar c) { return c.isUpper(); }) && t.text[0].isUpper())
                    continue; // sigle, « McDonald »
                if (t.text[0].isUpper() && (i > 0 || (n > 1 && s[1].text[0].isUpper())))
                    continue; // nom propre, sigle
                const bool maybeName = t.text[0].isUpper() && t.tag == m_ids.propn;
                if (t.text.contains(u'-')) {
                    const QStringList parts = t.text.toLower().split(u'-');
                    if (std::all_of(parts.begin(), parts.end(), [&](const QString &p) { return m_lexicon.find(p.toStdString()) >= 0; }))
                        continue;
                }
                if (m_known && m_known->knows(t.text, m_lexicon))
                    continue;
                const auto options = spelling(s, links, i);
                if (maybeName) {
                    // En tête de phrase, un nom propre et un mot mal écrit se ressemblent : il faut être tout près d'un mot courant.
                    if (options.empty() || t.text.size() < 5 || m_lexicon.form(options[0].second).frequency < 4
                        || std::all_of(m_lexicon.begin(options[0].second), m_lexicon.end(options[0].second), [](const Analysis &a) { return a.pos == Name; })
                        || SpellingIndex::distance(QString::fromStdString(t.lower), utf(options[0].second), 3) > (t.text.size() > 6 ? 1.01f : 0.71f))
                        continue;
                }
                Finding &f = found[size_t(i)];
                if (options.empty()) {
                    f.start = t.start;
                    f.length = int(t.text.size());
                    f.error = f.correction = t.text;
                } else {
                    record(i, options[0].second, 1, options, -1e9f);
                    std::vector<std::pair<float, int>> odds = options;
                    softmax(odds);
                    const float d = SpellingIndex::distance(QString::fromStdString(t.lower), utf(options[0].second), 3);
                    const bool strange = (i > 0 && s[size_t(i - 1)].form < 0 && s[size_t(i - 1)].text[0].isLetter())
                        || (i + 1 < n && s[size_t(i + 1)].form < 0 && s[size_t(i + 1)].text[0].isLetter());
                    if (t.text.size() < 4 ? d > 0.5f : d > 1.35f || odds[0].first < 0.4f || (strange && d > 0.5f)) {
                        // Mot étranger ou trop loin de tout : on le signale sans le remplacer d'office.
                        f.alternatives.prepend(f.correction);
                        f.correction = f.error;
                    } else {
                        changed = true;
                    }
                }
                f.confidence = 1;
                f.category = u"orthographe"_s;
                f.explanation = QCoreApplication::translate("Moteur", "Mot absent du dictionnaire.");
            }
            if (changed) {
                for (int i = 0; i < n; ++i)
                    if (!found[size_t(i)].error.isEmpty())
                        s[size_t(i)].set(found[size_t(i)].correction, m_lexicon);
                m_parser.parse(s);
            }
        }
        // « il ma dit » : le déterminant cache un pronom et un auxiliaire.
        // Un sujet et un participe sont indispensables (« il a pris ma clé »).
        for (int i = 1; i + 1 < n; ++i) {
            static const std::unordered_map<std::string, std::pair<QString, const char *>> glued = {
                {"ma", {u"m'a"_s, "a"}}, {"ta", {u"t'a"_s, "a"}}, {"la", {u"l'a"_s, "a"}},
                {"mon", {u"m'ont"_s, "ont"}}, {"ton", {u"t'ont"_s, "ont"}}};
            const auto g = glued.find(s[size_t(i)].lower);
            const Token &t = s[size_t(i)];
            if (g == glued.end()) continue;
            const auto &before = s[size_t(i - 1)];
            const bool pronoun = m_pronouns.contains(before.lower) && before.lower != "ce";
            if (!pronoun && before.tag != m_ids.noun && before.tag != m_ids.propn) continue;
            int next = i + 1; // le participe, après un adverbe éventuel
            if (next + 1 < n && m_parser.tags()[s[size_t(next)].tag] == u"ADV")
                ++next;
            const int form = s[size_t(next)].form;
            if (form < 0) continue;
            bool participle = false, noun = false, finite = false;
            for (auto a = m_lexicon.begin(form); a != m_lexicon.end(form); ++a) {
                participle |= a->pos == Verb && (a->modes & PastPart);
                noun |= a->pos == Noun;
                finite |= a->pos == Verb && (a->modes & Finite);
            }
            if (!participle || (noun && !pronoun) || (t.lower == "la" && (!pronoun || (finite && s[next].lower != "dit")))) continue;
            Finding &f = found[size_t(i)];
            f.start = t.start;
            f.length = int(t.text.size());
            f.error = t.text;
            f.correction = cased(g->second.first, t.text);
            f.category = u"orthographe"_s;
            f.explanation = QCoreApplication::translate("Moteur", "Pronom et auxiliaire « avoir » : « %1 ».").arg(f.correction);
            f.confidence = 1;
            s[size_t(i)].set(QString::fromLatin1(g->second.second), m_lexicon);
            m_parser.parse(s);
        }
        // Puis les accords, le plus sûr d'abord : chaque correction éclaire les suivantes.
        std::vector<bool> revised(s.size(), false); // mot mal écrit déjà accordé
        for (int pass = 0; pass < 6; ++pass) {
            const Readings readings(s, m_lexicon, m_parser);
            int best = -1;
            Choice choice;
            for (int i = 0; i < n; ++i) {
                if (revised[size_t(i)] || !eligible(s, i) || (found[size_t(i)].confidence > 0 && found[size_t(i)].category != u"orthographe"))
                    continue;
                const auto view = readings.at(i);
                Choice c = choose(view.sentence, view.links, view.index);
                if (accepts(c) && (best < 0 || c.confidence > choice.confidence))
                    best = i, choice = std::move(c);
            }
            if (best < 0)
                break;
            const bool misspelt = found[size_t(best)].confidence > 0;
            const QStringList known = found[size_t(best)].alternatives;
            Finding note;
            note.correction = cased(utf(choice.form), original[size_t(best)].text);
            if (!misspelt) {
                const auto view = readings.at(best);
                explain(view.sentence, view.links, view.index, choice.form, note);
            } else
                note = found[size_t(best)];
            record(best, choice.form, choice.confidence, choice.ranking, 0.02f);
            Finding &f = found[size_t(best)];
            const QString plain = f.correction;
            if (known.isEmpty() && misspelt && note.correction.isEmpty() == false && note.correction.size() > 2 && note.correction[1] == u'\'')
                f.correction = note.correction.left(2) + plain.toLower(); // « tu ma dit » : « m'as »
            f.category = misspelt ? u"orthographe"_s : note.category;
            f.explanation = misspelt && f.correction != plain
                ? QCoreApplication::translate("Moteur", "Pronom et auxiliaire « avoir » : « %1 ».").arg(f.correction) : note.explanation;
            if (misspelt)
                f.alternatives = known;
            s[size_t(best)].set(plain, m_lexicon);
            m_parser.parse(s);
            revised[size_t(best)] = misspelt;
        }
        for (int i = 1; i < n; ++i)
            if (found[size_t(i - 1)].error.isEmpty())
                adjustElision(text, original[size_t(i - 1)], found[size_t(i)]);
        for (Finding &f : found)
            if (!f.error.isEmpty() && (f.correction != f.error || f.explanation.size()))
                out.push_back(std::move(f));
    }
    return out;
}

// --- Entraînement -----------------------------------------------------------

void Corrector::train(const std::vector<TrainingText> &sentences, int epochs, double errorRate, int threads, double dropout)
{
    resolveIds();
    m_weights.assign(size_t(1) << (64 - m_shift), 0);
    m_squares.assign(m_weights.size(), 1e-2f);
    m_packed.clear();
    constexpr int seenBits = 28;
    constexpr float rate = 0.3f;
    m_seen.assign(size_t(1) << seenBits, 0);
    // Chaque phrase est analysée en parallèle. Appliquer les gradients
    // dans l'ordre du corpus rend le résultat indépendant du nombre de
    // fils et évite les écritures concurrentes sur les mêmes poids.
    struct Example { Context context; int written, right; uint64_t hidden; };
    constexpr int kParts = 12, kAveraged = 8;
    constexpr size_t batch = 8192;
    std::vector<float> sums(m_weights.size(), 0);
    std::vector<std::array<uint64_t, kMax>> f;
    std::vector<int> counts;
    std::vector<float> p;
    for (int step = 0; step < epochs * kParts; ++step) {
        const size_t part = size_t(step % kParts), end = sentences.size() * (part + 1) / kParts;
        for (size_t first = sentences.size() * part / kParts; first < end; first += batch) {
            const size_t stop = std::min(first + batch, end);
            std::vector<std::vector<Example>> examples(stop - first);
            std::atomic<size_t> next{first};
            const auto work = [&] {
                std::uniform_real_distribution<double> unit(0, 1);
                for (size_t k; (k = next.fetch_add(1)) < stop;) {
                    std::mt19937 random(unsigned(mix(step, k)));
                    const auto &text = sentences[k];
                    const auto clean = tokenize(text.clean, m_lexicon);
                    const auto noisy = tokenize(text.noisy, m_lexicon);
                    if (!text.noisy.isEmpty() && noisy.size() != clean.size()) continue;
                    for (size_t j = 0; j < clean.size(); ++j) {
                        const Sentence &gold = clean[j];
                        if (gold.size() > 70) continue;
                        Sentence s = text.noisy.isEmpty() ? gold : noisy[j];
                        if (s.size() != gold.size()) continue;
                        if (text.noisy.isEmpty()) corrupt(s, m_lexicon, m_confusions, errorRate, random);
                        m_parser.parse(s);
                        const Readings readings(s, m_lexicon, m_parser);
                        for (int i = 0; i < int(s.size()); ++i) {
                            if (!eligible(s, i) || (!text.noisy.isEmpty() && s[i].form == gold[i].form)) continue;
                            const auto view = readings.at(i);
                            const auto c = contextOf(view.sentence, view.links, view.index);
                            // Masquer parfois le vocabulaire pour apprendre les accords.
                            uint64_t hidden = 0;
                            if (unit(random) < dropout)
                                for (int g = 0; g < c.count; ++g)
                                    if (aboutWords(g)) hidden |= 3ull << (kFirstGram + 2 * g);
                            examples[k - first].push_back({c, s[i].form, gold[i].form, hidden});
                        }
                    }
                }
            };
            std::vector<std::jthread> pool;
            for (int id = 0; id < threads; ++id) pool.emplace_back(work);
            pool.clear();
            for (const auto &sentence : examples) {
                for (const auto &[c, written, right, hidden] : sentence) {
                    const auto &options = m_confusions.of(written);
                    f.resize(options.size());
                    counts.resize(options.size());
                    p.resize(options.size());
                    int good = -1;
                    float top = -1e30f, total = 0;
                    const int m = int(options.size());
                    for (int o = 0; o < m; ++o) {
                        if (options[size_t(o)] == right) good = o;
                        counts[size_t(o)] = features(c, options[size_t(o)], written, f[size_t(o)].data());
                        for (int q = kFirstGram; q < kFirstGram + 2 * c.count; ++q)
                            if (hidden >> q & 1)
                                f[size_t(o)][size_t(q)] = kHidden;
                        for (int q = 0; q < counts[size_t(o)]; ++q) {
                            uint8_t &seen = m_seen[size_t(f[size_t(o)][size_t(q)] * 0xd6e8feb86659fd93ull >> (64 - seenBits))];
                            if (seen < 6) {
                                ++seen;
                                f[size_t(o)][size_t(q)] = kHidden;
                            }
                        }
                        float x = 0;
                        for (int q = 0; q < counts[size_t(o)]; ++q)
                            if (f[size_t(o)][size_t(q)] != kHidden)
                                x += m_weights[slot(f[size_t(o)][size_t(q)])];
                        p[size_t(o)] = x;
                        top = std::max(top, x);
                    }
                    if (good < 0)
                        continue;
                    for (int o = 0; o < m; ++o)
                        total += p[size_t(o)] = std::exp(p[size_t(o)] - top);
                    for (int o = 0; o < m; ++o) {
                        const float g = (o == good ? 1.f : 0.f) - p[size_t(o)] / total;
                        if (std::abs(g) < 0.002f)
                            continue;
                        for (int q = 0; q < counts[size_t(o)]; ++q) {
                            if (f[size_t(o)][size_t(q)] == kHidden)
                                continue;
                            const size_t w = slot(f[size_t(o)][size_t(q)]);
                            m_squares[w] += g * g;
                            m_weights[w] += rate * g / std::sqrt(m_squares[w]);
                        }
                    }
                }
            }
        }
        if (step >= epochs * kParts - kAveraged)
            for (size_t w = 0; w < sums.size(); ++w)
                sums[w] += m_weights[w] / kAveraged;
    }
    m_weights = std::move(sums);
}

void Corrector::prune(float smallest)
{
    float top = 1e-6f;
    for (float w : m_weights)
        top = std::max(top, std::abs(w));
    top = std::min(top, 5.f);
    m_unit = top / 127;
    m_packed.resize(m_weights.size());
    for (size_t i = 0; i < m_weights.size(); ++i)
        m_packed[i] = std::abs(m_weights[i]) < smallest ? int8_t(0) : int8_t(std::lround(std::clamp(m_weights[i] / m_unit, -127.f, 127.f)));
    m_weights = {};
    m_squares = {};
    m_seen = {};
}

void Corrector::save(QByteArray &out) const
{
    std::vector<std::pair<uint32_t, float>> list(m_thresholds.begin(), m_thresholds.end());
    std::sort(list.begin(), list.end());
    const uint32_t n = uint32_t(list.size());
    out.append(reinterpret_cast<const char *>(&m_unit), 4);
    out.append(reinterpret_cast<const char *>(&n), 4);
    for (const auto &[pattern, t] : list) {
        out.append(reinterpret_cast<const char *>(&pattern), 4);
        out.append(reinterpret_cast<const char *>(&t), 4);
    }
    out.append(reinterpret_cast<const char *>(m_packed.data()), qsizetype(m_packed.size()));
}

bool Corrector::load(const QByteArray &in, qsizetype &pos)
{
    const size_t size = size_t(1) << (64 - m_shift);
    uint32_t n;
    if (pos < 0 || in.isEmpty() || pos > in.size() - 8)
        return false;
    const auto *bytes = in.constData();
    memcpy(&m_unit, bytes + pos, 4);
    memcpy(&n, bytes + pos + 4, 4);
    pos += 8;
    if (quint64(in.size() - pos) < quint64(n) * 8 + size)
        return false;
    m_thresholds.clear();
    for (uint32_t k = 0; k < n; ++k, pos += 8) {
        uint32_t pattern;
        float t;
        memcpy(&pattern, bytes + pos, 4);
        memcpy(&t, bytes + pos + 4, 4);
        m_thresholds[pattern] = t;
    }
    m_packed.assign(bytes + pos, bytes + pos + size);
    pos += qsizetype(size);
    resolveIds();
    return true;
}

} // namespace Moteur
