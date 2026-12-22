// SPDX-License-Identifier: GPL-3.0-or-later
// Tire du moteur local ce qu'il faut à outils/dictionnaire/construire.py :
//   formes          formes fléchies du lexique, avec leur lemme et leur fréquence
//   cooccurrences   paires de mots liés par la syntaxe, relevées dans des textes
#include "elision.h"
#include "parser.h"
#include <QCoreApplication>
#include <QFile>
#include <QSet>
#include <QTextStream>
#include <algorithm>
#include <atomic>
#include <cmath>
#include <map>
#include <thread>
#include <unordered_map>
#include <unordered_set>

using namespace Qt::StringLiterals;
using namespace Moteur;

namespace {

// Premier mot, second mot. L'ordre est celui de la dépendance, pas celui de la phrase.
enum Relation : uint8_t { NounAdj, VerbObj, VerbSubj, NounNoun, VerbObl, VerbAdv, AdjAdv, VerbAttr, Coord, RelationCount };
const char *const kRelations[] = {"nom+adj", "verbe+cod", "verbe+sujet", "nom+nom", "verbe+prep", "verbe+adv", "adj+adv", "verbe+attr", "coord"};
const char *const kPos = "navd"; // nom, adjectif, verbe, adverbe
constexpr uint32_t kAdverb = 3;

struct Event {
    uint64_t key;
    uint32_t line;
    uint16_t first, second; // positions des deux mots dans la ligne
};

struct Line {
    QByteArray text;
    uint8_t corpus;
};

uint64_t keyOf(Relation r, uint32_t a, uint32_t b) { return uint64_t(r) << 60 | uint64_t(a) << 30 | b; }
uint32_t firstOf(uint64_t k) { return uint32_t(k >> 30) & 0x3fffffff; }
uint32_t secondOf(uint64_t k) { return uint32_t(k) & 0x3fffffff; }

QByteArray readFile(const QString &path)
{
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly))
        qFatal("%s : %s", qPrintable(path), qPrintable(f.errorString()));
    return f.readAll();
}

int writeForms(const Lexicon &lexicon, const QString &path)
{
    QFile f(path);
    if (!f.open(QIODevice::WriteOnly))
        qFatal("%s", qPrintable(f.errorString()));
    for (int i = 0; i < lexicon.size(); ++i)
        for (const Analysis *a = lexicon.begin(i); a != lexicon.end(i); ++a)
            f.write(QByteArray(lexicon.text(i).data()) + '\t' + lexicon.lemma(a->lemma).data() + '\t'
                    + (a->pos <= Adv ? "navd"[a->pos] : '-') + '\t' + QByteArray::number(lexicon.form(i).frequency) + '\n');
    return 0;
}

class Extractor {
public:
    Extractor(const Lexicon &lexicon, const Parser &parser) : m_lexicon(lexicon), m_parser(parser)
    {
        for (const char *t : {"NOUN", "ADJ", "VERB", "VERB-Part", "VERB-Inf", "VERB-PPres", "ADV", "PRON", "ADP", "DET"})
            m_tag[t] = parser.findTag(QString::fromLatin1(t));
        for (const char *l : {"amod", "obj", "nsubj", "nsubj:pass", "nmod", "obl", "advmod", "xcomp", "conj", "case", "cop", "expl", "det", "aux:pass"})
            m_label[l] = parser.findLabel(QString::fromLatin1(l));
        // Mots trop généraux pour renseigner : ils vont avec tout.
        for (const char *w : {"être", "avoir", "faire", "aller", "pouvoir", "devoir", "vouloir", "falloir"})
            m_light.insert(w);
        for (const char *w : {"ne", "pas", "plus", "y", "en", "si", "très", "aussi", "que", "donc", "alors", "ainsi", "non", "oui", "où", "comme", "comment",
                              "pourquoi", "quand", "combien", "là", "ici", "ci", "puis", "même", "tout", "bien sûr", "également", "encore", "déjà", "jamais", "ensuite",
                              "enfin", "maintenant", "aujourd'hui", "aujourd’hui", "peut-être", "toujours", "peu", "trop", "assez", "moins", "certes", "notamment", "cependant", "toutefois",
                              "surtout", "seulement", "autant", "tant", "tellement", "presque", "bien", "par", "outre", "voire", "n'est-ce pas", "autrement", "auparavant",
                              "sinon", "quelque", "lors", "dès", "environ", "tard", "tôt", "hier", "demain", "loin", "après", "avant", "néanmoins", "pourtant", "finalement"})
            m_dull.insert(w);
        for (const char *w : {"tel", "même", "autre", "certain", "tout", "quelque", "premier", "deuxième", "second", "dernier", "propre", "seul", "divers", "différent",
                              "quel", "plusieurs", "ce", "leur", "troisième", "quatrième", "nul", "aucun", "maint", "un", "mien", "sien", "tien", "notre", "votre"})
            m_dullAdj.insert(w);
        for (const char *w : {"monsieur", "madame", "mademoiselle", "chose", "fait", "cas", "part", "lieu", "fois", "façon", "manière", "sorte", "sujet", "nombre",
                              "titre", "égard", "effet", "point", "terme", "cadre", "compte", "rapport", "plupart", "ensemble", "espèce", "type", "genre", "tom", "marie"})
            m_dullNoun.insert(w);
    }

    void run(const Line &line, uint32_t number, std::vector<Event> &out) const
    {
        for (Sentence &s : tokenize(QString::fromUtf8(line.text), m_lexicon)) {
            if (s.size() < 3 || s.size() > 60)
                continue;
            m_parser.parse(s);
            for (int i = 0; i < int(s.size()); ++i)
                relate(s, i, number, out);
        }
    }

private:
    bool tag(const Token &t, const char *name) const { return t.tag == m_tag.at(name); }
    bool label(const Token &t, const char *name) const { return t.label == m_label.at(name); }
    bool verb(const Token &t) const { return tag(t, "VERB") || tag(t, "VERB-Part") || tag(t, "VERB-Inf") || tag(t, "VERB-PPres"); }

    // Mot du dictionnaire et sa nature, sur 30 bits ; 0 s'il n'est pas retenu.
    uint32_t word(const Token &t, uint32_t pos) const
    {
        if (t.form < 0 || t.text.size() < 2)
            return 0;
        static constexpr Pos wanted[] = {Noun, Adj, Verb, Adv};
        const Analysis *best = nullptr;
        int bestScore = -1;
        for (const Analysis *a = m_lexicon.begin(t.form); a != m_lexicon.end(t.form); ++a) {
            if (a->pos != wanted[pos])
                continue;
            const std::string_view l = m_lexicon.lemma(a->lemma);
            const int f = m_lexicon.find(l);
            const int score = (f < 0 ? 0 : m_lexicon.form(f).frequency) + (l == t.lower && pos != 2 ? 20 : 0);
            if (score > bestScore)
                best = a, bestScore = score;
        }
        if (!best)
            return 0;
        uint32_t text = best->lemma;
        // « payé », adjectif, a pour lemme « payer » dans le lexique.
        if (pos == 1)
            for (const Analysis *a = m_lexicon.begin(t.form); a != m_lexicon.end(t.form); ++a)
                if (a->pos == Verb && a->lemma == text && (a->modes & PastPart)) {
                    const auto [first, last] = m_lexicon.lemmaForms(text);
                    for (const int *f = first; f != last; ++f)
                        for (const Analysis *b = m_lexicon.begin(*f); b != m_lexicon.end(*f); ++b)
                            if (b->lemma == best->lemma && b->pos == Verb && (b->modes & PastPart) && (b->gn & Masc) && (b->gn & Sing))
                                text = m_lexicon.form(*f).text;
                    break;
                }
        const std::string_view l = m_lexicon.lemma(text);
        if (l.size() < 2 || (pos == 0 && m_dullNoun.contains(l)) || (pos == 1 && m_dullAdj.contains(l)) || (pos == 2 && m_light.contains(l)) || (pos == 3 && m_dull.contains(l)))
            return 0;
        return text << 2 | pos;
    }

    void relate(const Sentence &s, int i, uint32_t line, std::vector<Event> &out) const
    {
        const Token &d = s[size_t(i)];
        if (d.head < 0 || std::abs(d.head - i) > 8)
            return;
        const Token &h = s[size_t(d.head)];
        const auto add = [&](Relation r, uint32_t a, uint32_t b) {
            if (a && b && a != b && h.start < 65536 && d.start < 65536)
                out.push_back({keyOf(r, a, b), line, uint16_t(h.start), uint16_t(d.start)});
        };
        const bool noun = tag(d, "NOUN"), adj = tag(d, "ADJ") || (tag(d, "VERB-Part") && label(d, "amod"));
        if (label(d, "amod") && adj && tag(h, "NOUN"))
            return add(NounAdj, word(h, 0), word(d, 1));
        if (noun && verb(h) && label(d, "obj"))
            return add(VerbObj, word(h, 2), word(d, 0));
        if (noun && verb(h) && (label(d, "nsubj") || label(d, "nsubj:pass"))) {
            const bool passive = std::any_of(s.begin(), s.end(), [&](const Token &t) { return t.head == d.head && label(t, "aux:pass"); });
            return add(passive ? VerbObj : VerbSubj, word(h, 2), word(d, 0));
        }
        if (noun && tag(h, "NOUN") && label(d, "nmod") && d.head < i)
            return add(NounNoun, word(h, 0), word(d, 0));
        if (noun && verb(h) && label(d, "obl") && d.head < i)
            return add(VerbObl, word(h, 2), word(d, 0));
        if (tag(d, "ADV") && label(d, "advmod")) {
            if (verb(h))
                return add(VerbAdv, word(h, 2), word(d, kAdverb));
            if (tag(h, "ADJ") && i < d.head)
                return add(AdjAdv, word(h, 1), word(d, kAdverb));
        }
        if (tag(d, "ADJ") && label(d, "xcomp") && verb(h) && d.head < i)
            return add(VerbAttr, word(h, 2), word(d, 1));
        if (label(d, "conj") && d.head < i && i - d.head <= 4 && ((noun && tag(h, "NOUN")) || (tag(d, "ADJ") && tag(h, "ADJ")))) {
            const uint32_t pos = noun ? 0 : 1, a = word(h, pos), b = word(d, pos);
            return add(Coord, std::min(a, b), std::max(a, b)); // sans ordre
        }
    }

    const Lexicon &m_lexicon;
    const Parser &m_parser;
    std::map<std::string, int> m_tag, m_label;
    std::unordered_set<std::string_view> m_light, m_dull, m_dullAdj, m_dullNoun;
};

// Rapport de vraisemblance de Dunning pour une table de contingence 2 × 2.
double likelihood(double both, double a, double b, double n)
{
    const auto term = [](double k, double e) { return k > 0 && e > 0 ? k * std::log(k / e) : 0.; };
    return 2 * (term(both, a * b / n) + term(a - both, a * (n - b) / n) + term(b - both, (n - a) * b / n)
                + term(n - a - b + both, (n - a) * (n - b) / n));
}

template<typename Work> void parallel(int threads, size_t count, Work work)
{
    std::atomic<size_t> next = 0;
    std::vector<std::thread> pool;
    for (int t = 0; t < threads; ++t)
        pool.emplace_back([&, t] {
            for (size_t from; (from = next.fetch_add(500)) < count;)
                for (size_t i = from; i < std::min(count, from + 500); ++i)
                    work(t, i);
        });
    for (std::thread &t : pool)
        t.join();
}

// La paire telle qu'on l'écrit : « prendre une décision », « maison de retraite ».
QString phrase(const Sentence &s, size_t h, size_t d, Relation r, const QString &verb, bool pronominal, const Lexicon &lexicon)
{
    static const QSet<QString> links = {
        u"le"_s, u"la"_s, u"les"_s, u"l'"_s, u"un"_s, u"une"_s, u"des"_s, u"du"_s, u"de"_s, u"d'"_s, u"à"_s, u"au"_s, u"aux"_s, u"en"_s, u"dans"_s, u"sur"_s,
        u"sous"_s, u"par"_s, u"pour"_s, u"avec"_s, u"sans"_s, u"contre"_s, u"vers"_s, u"entre"_s, u"et"_s, u"ou"_s, u"chez"_s, u"devant"_s, u"derrière"_s,
        u"son"_s, u"sa"_s, u"ses"_s, u"très"_s};
    const auto text = [&](size_t i) { return s[i].text.toLower().replace(QChar(0x2019), u'\''); };
    const size_t from = std::min(h, d), to = std::max(h, d);
    if (to - from > 3)
        return {};
    const bool verbal = !verb.isEmpty();
    if (verbal && (r == VerbSubj ? d > h : h > d)) // sujet avant le verbe, compléments après
        return {};
    if (r == Coord) { // « la pluie et le vent » : les articles n'apprennent rien
        for (size_t i = from + 1; i < to; ++i)
            if (text(i) == u"et" || text(i) == u"ou")
                return text(from) + u' ' + text(i) + u' ' + text(to);
        return {};
    }
    QString out;
    for (size_t i = from; i <= to; ++i) {
        QString w = text(i);
        if (i == h && verbal && r != VerbSubj) {
            bool participle = false; // « mouillé par la pluie »
            if (i < to && text(i + 1) == u"par" && s[i].form >= 0)
                for (const Analysis *a = lexicon.begin(s[i].form); a != lexicon.end(s[i].form); ++a)
                    participle |= a->pos == Verb && (a->modes & PastPart);
            // « s'est souvenu de » : le verbe garde son pronom.
            const auto own = [&](size_t k) { return s[k].lower == "se" || s[k].lower == "s'"; };
            const bool self = pronominal || (h > 0 && own(h - 1)) || (h > 1 && own(h - 2));
            if (!participle)
                w = self ? (elides(verb) ? u"s'"_s : u"se "_s) + verb : verb;
        } else if (i != h && i != d && !links.contains(w)) {
            return {};
        }
        if (!out.isEmpty() && !out.endsWith(u'\''))
            out += u' ';
        out += w;
    }
    if (r == VerbSubj && from > 0) {
        const QString w = text(from - 1);
        static const QSet<QString> articles = {u"le"_s, u"la"_s, u"les"_s, u"l'"_s, u"un"_s, u"une"_s, u"des"_s, u"son"_s, u"sa"_s, u"ses"_s};
        if (articles.contains(w))
            out.prepend(w.endsWith(u'\'') ? w : w + u' ');
    }
    return out;
}

} // namespace

int main(int argc, char *argv[])
{
    QCoreApplication app(argc, argv);
    const QStringList args = app.arguments().mid(1);
    QTextStream err(stderr);
    if (!(args.size() == 3 && args[0] == u"formes") && !(args.size() >= 6 && args[0] == u"cooccurrences")) {
        err << "panacee-extraction formes LEXIQUE SORTIE\n"
               "panacee-extraction cooccurrences LEXIQUE ANALYSEUR FILS SORTIE [-|=]TEXTE[:LIGNES]...\n"
               "  « - » : texte dont on ne tire pas d'exemples\n"
               "  « = » : texte spécialisé, qui ne suffit pas à lui seul à retenir une paire\n";
        return 2;
    }
    Lexicon lexicon;
    if (!lexicon.load(qUncompress(readFile(args[1]))))
        qFatal("lexique illisible");
    if (args[0] == u"formes")
        return writeForms(lexicon, args[2]);
    Parser parser(lexicon);
    qsizetype pos = 0;
    if (!parser.load(qUncompress(readFile(args[2])), pos))
        qFatal("analyseur illisible");
    const int threads = std::max(1, args[3].toInt());

    // Corpus 0 : général, exemples permis ; 1 : général sans exemples ; 2 : spécialisé.
    std::vector<Line> lines;
    std::unordered_set<size_t> seen;
    for (QString path : args.mid(5)) {
        uint8_t corpus = 0;
        if (path.startsWith(u'=') || path.startsWith(u'-')) {
            corpus = path[0] == u'=' ? 2 : 1;
            path.remove(0, 1);
        }
        const QStringList parts = path.split(u':');
        qsizetype left = parts.size() > 1 ? parts[1].toLongLong() : -1;
        for (const QByteArray &l : readFile(parts[0]).split('\n')) {
            if (left == 0)
                break;
            if (l.size() < 12 || l.size() > 2000 || !seen.insert(qHash(l)).second)
                continue;
            lines.push_back({l, corpus});
            --left;
        }
    }
    seen.clear();
    err << lines.size() << " lignes" << Qt::endl;

    const Extractor extractor(lexicon, parser);
    std::vector<std::vector<Event>> found(static_cast<size_t>(threads));
    parallel(threads, lines.size(), [&](int t, size_t i) { extractor.run(lines[i], uint32_t(i), found[size_t(t)]); });
    std::vector<Event> events;
    for (auto &f : found) {
        events.insert(events.end(), f.begin(), f.end());
        std::vector<Event>().swap(f);
    }
    std::sort(events.begin(), events.end(), [](const Event &a, const Event &b) { return std::tie(a.key, a.line) < std::tie(b.key, b.line); });
    err << events.size() << " relations" << Qt::endl;

    // Le texte spécialisé compte peu, pour ne pas imposer son vocabulaire.
    constexpr double weights[] = {1, 1, 0.12};
    struct Pair { size_t begin, end; double count; int general; };
    std::vector<Pair> pairs;
    std::unordered_map<uint64_t, double> firsts, seconds;
    double totals[RelationCount] = {};
    for (size_t i = 0; i < events.size();) {
        Pair p{i, i, 0, 0};
        for (; p.end < events.size() && events[p.end].key == events[i].key; ++p.end) {
            const uint8_t c = lines[events[p.end].line].corpus;
            p.count += weights[c];
            p.general += c < 2;
        }
        const uint64_t r = events[i].key >> 60;
        firsts[r << 32 | firstOf(events[i].key)] += p.count;
        seconds[r << 32 | secondOf(events[i].key)] += p.count;
        totals[r] += p.count;
        pairs.push_back(p);
        i = p.end;
    }
    struct Kept { Pair pair; double score, likelihood; QString phrase, example; };
    std::vector<Kept> kept;
    for (const Pair &p : pairs) {
        const uint64_t k = events[p.begin].key, r = k >> 60;
        const double a = firsts[r << 32 | firstOf(k)], b = seconds[r << 32 | secondOf(k)];
        const size_t raw = p.end - p.begin;
        if (raw < 3 || p.general < 1 || (p.general < 2 && raw < 12) || p.count * totals[r] <= a * b)
            continue;
        const double l = likelihood(p.count, a, b, totals[r]);
        if (l < 10.83) // seuil usuel à 0,1 %
            continue;
        kept.push_back({p, 14 + std::log2(2 * p.count / (a + b)), l, {}, {}}); // logDice (Rychlý, 2008)
    }
    err << pairs.size() << " paires, " << kept.size() << " retenues" << Qt::endl;

    parallel(threads, kept.size(), [&](int, size_t n) {
        Kept &k = kept[n];
        const uint64_t key = events[k.pair.begin].key;
        const Relation r = Relation(key >> 60);
        const QString verb = (firstOf(key) & 3) == 2 ? QString::fromUtf8(lexicon.lemma(firstOf(key) >> 2).data()) : QString();
        bool pronominal = false; // verbe qui l'est toujours : « se souvenir »
        if (!verb.isEmpty())
            if (const int f = lexicon.find(verb.toStdString()); f >= 0)
                for (const Analysis *a = lexicon.begin(f); a != lexicon.end(f); ++a)
                    pronominal |= a->pos == Verb && (a->valence & OnlyPronominal);
        std::map<QString, int> phrases;
        double best = 0;
        // Pas plus de 400 occurrences : l'usage dominant est déjà net.
        const size_t step = std::max<size_t>(1, (k.pair.end - k.pair.begin) / 400);
        for (size_t i = k.pair.begin; i < k.pair.end; i += step) {
            const Event &e = events[i];
            const Line &line = lines[e.line];
            const QString text = QString::fromUtf8(line.text);
            for (const Sentence &s : tokenize(text, lexicon)) {
                if (s.front().start > std::min(e.first, e.second) || s.back().start < std::max(e.first, e.second))
                    continue;
                size_t h = 0, d = 0;
                for (size_t t = 0; t < s.size(); ++t) {
                    if (s[t].start == e.first) h = t;
                    if (s[t].start == e.second) d = t;
                }
                if (const QString w = phrase(s, h, d, r, verb, pronominal, lexicon); !w.isEmpty())
                    phrases[w] += line.corpus < 2 ? 3 : 1;
                if (line.corpus == 1)
                    continue;
                const QString example = text.mid(s.front().start, s.back().start + s.back().text.size() - s.front().start);
                const qsizetype size = example.size();
                if (size < 20 || size > 130 || !example[0].isUpper() || !QStringView(u".!?…").contains(example.back()))
                    continue;
                if (std::any_of(example.begin(), example.end(), [](QChar c) { return c.isDigit(); }) || example.contains(u"Président"_s) || example.contains(u"Commissaire"_s)
                    || example.count(u'(') != example.count(u')') || example.count(u'«') != example.count(u'»'))
                    continue;
                const double score = (line.corpus == 0 ? 2 : 1) - std::abs(double(size) - 60) / 100;
                if (score > best)
                    best = score, k.example = example;
            }
        }
        int top = 0;
        for (const auto &[w, c] : phrases)
            if (c > top)
                top = c, k.phrase = w;
    });

    QFile file(args[4]);
    if (!file.open(QIODevice::WriteOnly))
        qFatal("%s", qPrintable(file.errorString()));
    QTextStream out(&file);
    for (const Kept &k : kept) {
        const uint64_t key = events[k.pair.begin].key;
        const uint32_t a = firstOf(key), b = secondOf(key);
        out << kRelations[key >> 60] << '\t' << QString::fromUtf8(lexicon.lemma(a >> 2).data()) << '\t' << kPos[a & 3] << '\t'
            << QString::fromUtf8(lexicon.lemma(b >> 2).data()) << '\t' << kPos[b & 3] << '\t' << k.pair.general << '\t'
            << (k.pair.end - k.pair.begin) << '\t' << QString::number(k.score, 'f', 2) << '\t' << QString::number(k.likelihood, 'f', 1) << '\t'
            << k.phrase << '\t' << k.example << '\n';
    }
    return 0;
}
