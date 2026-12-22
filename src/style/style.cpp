// SPDX-License-Identifier: GPL-3.0-or-later
#include "style.h"
#include "rules.h"
#include "zones.h"
#include <QRegularExpression>
#include <QSet>
#include <algorithm>
#include <map>

using namespace Qt::StringLiterals;
using namespace Moteur;

namespace Style {

namespace {

constexpr int kRepetition = 14;   // mots entre deux emplois
constexpr int kTopic = 4;         // répété à ce point aux alentours, un mot est le sujet du texte
constexpr int kNeighbourhood = 150;

bool isWord(const Token &t) { return !t.text.isEmpty() && t.text[0].isLetterOrNumber(); }

class Stylist {
public:
    Stylist(const QString &text, const Options &options)
        : t(text), m_flow(unwrapped(text)), m_options(options), m_zones(protectedZones(text)), m_curly(text.contains(QChar(0x2019)))
    {
        // Un « mot » de mille lettres n'est pas du français, et ralentirait le découpage.
        static const QRegularExpression huge(u"\\S{200,}+"_s);
        for (auto it = huge.globalMatch(m_flow); it.hasNext();) {
            const auto m = it.next();
            m_flow.replace(m.capturedStart(), m.capturedLength(), QString(m.capturedLength(), u' '));
        }
        m_sentences = tokenize(m_flow, resources().lexicon);
        m_parsed.assign(m_sentences.size(), false);
        for (int i = 0; i < int(m_sentences.size()); ++i)
            for (int k = 0; k < int(m_sentences[size_t(i)].size()); ++k)
                if (isWord(m_sentences[size_t(i)][size_t(k)]))
                    m_words.push_back({i, k});
    }

    QList<Issue> run()
    {
        // Du plus sûr au moins sûr : une remarque ne recouvre jamais une remarque déjà faite.
        static const RuleSet pleonasms(u"pleonasmes"_s), turns(u"tournures"_s), english(u"anglicismes"_s), tics(u"tics"_s);
        if (m_options.pleonasms) apply(pleonasms, u"Pléonasme."_s);
        if (m_options.anglicisms) apply(english, {});
        if (m_options.heavy) {
            apply(turns, {});
            repeated(tics);
            existence();
            chains();
            passives();
        }
        if (m_options.repetitions) repetitions();
        if (m_options.longSentences) longSentences();
        std::sort(m_out.begin(), m_out.end(), [](const Issue &a, const Issue &b) { return a.start < b.start; });
        return m_out;
    }

private:
    struct Place { int sentence, word; };

    const Token &token(Place p) const { return m_sentences[size_t(p.sentence)][size_t(p.word)]; }
    qsizetype startOf(const Token &k) const { return k.start; }
    qsizetype endOf(const Token &k) const { return k.start + k.text.size(); }

    const Sentence &parsed(int i)
    {
        Sentence &s = m_sentences[size_t(i)];
        if (!m_parsed[size_t(i)] && resources().parses)
            resources().parser.parse(s);
        m_parsed[size_t(i)] = true;
        return s;
    }
    bool tagged(const Token &k, QStringView prefix) const { return resources().parses && resources().parser.tags()[k.tag].startsWith(prefix); }
    bool labelled(const Token &k, QStringView label) const { return resources().parses && resources().parser.labels()[k.label] == label; }

    bool add(qsizetype from, qsizetype to, QString correction, const QString &why, QStringList others = {})
    {
        for (qsizetype i = from; i < to; ++i)
            if (m_zones.testBit(i))
                return false;
        for (const Issue &i : std::as_const(m_out))
            if (from < i.end() && i.start < to)
                return false;
        const QString error = t.sliced(from, to - from);
        const auto dress = [&](QString &s) {
            if (m_curly) s.replace(u'\'', QChar(0x2019));
            if (!s.isEmpty() && error[0].isUpper()) s[0] = s[0].toUpper();
        };
        dress(correction);
        for (QString &o : others) dress(o);
        others.removeAll(error);
        others.removeDuplicates();
        m_out << Issue{from, to - from, error, correction.isEmpty() ? error : correction, u"style"_s, why, others};
        return true;
    }

    void apply(const RuleSet &set, const QString &heading)
    {
        for (int i = 0; i < int(m_sentences.size()); ++i) {
            const std::vector<Match> found = set.find(m_sentences[size_t(i)]);
            if (found.empty())
                continue;
            const Sentence &s = parsed(i);
            for (const Match &m : found)
                if (plausible(s, m))
                    propose(set, s, m, heading);
        }
    }

    // « le sort dehors », « un supporter » : un lemme de verbe doit être ici un verbe. Un nom propre n'est pas un anglicisme.
    bool plausible(const Sentence &s, const Match &m) const
    {
        const Lexicon &lex = resources().lexicon;
        for (size_t e = 0; e < m.captured.size(); ++e) {
            if (m.captured[e] < 0)
                continue;
            const Token &k = s[size_t(m.captured[e])];
            if (m.captured[e] > 0 && k.text[0].isUpper() && !(k.text.size() > 1 && k.text == k.text.toUpper() && t == t.toUpper()))
                return false;
            if (m.rule->elements[e].lemmas.empty() || k.form < 0 || !resources().parses)
                continue;
            bool other = false;
            for (const Analysis *a = lex.begin(k.form); a != lex.end(k.form); ++a)
                other |= a->pos != Verb;
            if (other && !tagged(k, u"VERB") && !tagged(k, u"AUX"))
                return false;
        }
        return true;
    }

    // « le pricing » mais « la tarification » : l'article suit le genre du nom proposé.
    static QString articleFor(const QString &article, const QString &noun)
    {
        static const QList<std::pair<QString, QString>> pairs = {{u"le"_s, u"la"_s}, {u"un"_s, u"une"_s}, {u"ce"_s, u"cette"_s}, {u"du"_s, u"de la"_s}, {u"au"_s, u"à la"_s},
                                                                 {u"mon"_s, u"ma"_s}, {u"ton"_s, u"ta"_s}, {u"son"_s, u"sa"_s}, {u"cet"_s, u"cette"_s}, {u"aucun"_s, u"aucune"_s}};
        const Lexicon &lex = resources().lexicon;
        const int f = resources().form(noun);
        if (!resources().is(f, Noun) || resources().is(f, Verb) || resources().is(f, Prep) || resources().is(f, Det))
            return article;
        uint8_t gn = 0;
        for (const Analysis *a = lex.begin(f); a != lex.end(f); ++a)
            if (a->pos == Noun) gn |= a->gn;
        const bool feminine = !(gn & Masc);
        if ((gn & Masc) && (gn & Fem))
            return article;
        const QString plain = article.toLower().replace(QChar(0x2019), u'\'');
        QString good;
        if (plain == u"l'")
            good = feminine ? u"la"_s : u"le"_s;
        for (const auto &[masculine, other] : pairs)
            if (plain == (feminine ? masculine : other)) {
                good = feminine ? other : masculine;
                break;
            }
        if (good.isEmpty() || (good.endsWith(u'a') && good != u"la" && good != u"de la" && good != u"à la" && QStringView(u"aàâeéèêiîoôuyh").contains(noun[0].toLower())))
            return article; // « mon échéance »
        if (article[0].isUpper()) good[0] = good[0].toUpper();
        return good;
    }

    void propose(const RuleSet &set, const Sentence &s, const Match &m, const QString &heading)
    {
        qsizetype from = startOf(s[size_t(m.from)]), to = endOf(s[size_t(m.to - 1)]);
        const qsizetype plainFrom = from, plainTo = to;
        struct Offer { qsizetype from, to; QString text; };
        QList<Offer> offers;
        for (const QString &replacement : m.rule->replacements) {
            QStringList words;
            bool known = true;
            for (const QString &part : replacement.split(u' ')) {
                if (part[0] != u'$' && part[0] != u'~') {
                    words << part;
                    continue;
                }
                const int e = part[1].digitValue() - 1;
                if (e < 0 || e >= int(m.captured.size())) {
                    known = false;
                    break;
                }
                const int k = m.captured[size_t(e)];
                if (k < 0)
                    continue;
                const QString w = part[0] == u'$' ? s[size_t(k)].text : set.inflect(s, k, m.rule->elements[size_t(e)], part.sliced(3));
                known &= !w.isEmpty();
                words << w;
            }
            if (!known || words.isEmpty())
                continue;
            Offer o{plainFrom, plainTo, {}};
            // Les voisins, s'ils touchent la tournure, décident des élisions aux deux bouts.
            QString previous, following;
            if (m.from > 0 && s[size_t(m.from - 1)].text[0].isLetter()) previous = s[size_t(m.from - 1)].text;
            if (m.to < int(s.size()) && s[size_t(m.to)].text[0].isLetter()) following = s[size_t(m.to)].text;
            if (!previous.isEmpty()) {
                if (const QString article = articleFor(previous, words.first().section(u' ', 0, 0)); article != previous) {
                    const auto both = join({article, words.first()});
                    if (!both)
                        continue;
                    o.from = startOf(s[size_t(m.from - 1)]);
                    words.first() = *both;
                    previous.clear();
                }
            }
            if (!previous.isEmpty()) {
                const auto both = join({previous, words.first()});
                if (!both)
                    continue;
                const QString same = previous + (previous.endsWith(u'\'') || previous.endsWith(QChar(0x2019)) ? u""_s : u" "_s) + words.first();
                if (*both != same) {
                    o.from = startOf(s[size_t(m.from - 1)]);
                    words.first() = *both;
                }
            }
            const auto text = join(words);
            if (!text)
                continue;
            o.text = *text;
            if (!following.isEmpty()) {
                const QString last = words.last();
                const auto both = join({last, following});
                if (!both)
                    continue;
                if (*both == last + u' ' + following) {
                    if (startOf(s[size_t(m.to)]) == plainTo) // on a écrit « d'... » et il faut maintenant une espace
                        o.text += u' ';
                } else if (both->endsWith(following)) {
                    o.text = text->chopped(last.size()) + both->chopped(following.size());
                    o.to = startOf(s[size_t(m.to)]);
                    if (o.text.endsWith(u' ') && o.to > plainTo) {
                        o.text.chop(1);
                        o.to = plainTo;
                    }
                }
            }
            offers << o;
        }
        // Une seule étendue pour toutes les tournures : on ramène chacune à la plus large.
        for (const Offer &o : std::as_const(offers)) from = std::min(from, o.from), to = std::max(to, o.to);
        QStringList texts;
        for (const Offer &o : std::as_const(offers))
            texts << m_flow.sliced(from, o.from - from) + o.text + m_flow.sliced(o.to, to - o.to);
        const QString why = heading.isEmpty() ? m.rule->why : heading + u' ' + m.rule->why;
        const bool choice = m.rule->choice || texts.isEmpty();
        const QString correction = choice ? QString() : texts.takeFirst();
        add(from, to, correction, why, texts);
    }

    // Mots passe-partout : une seule remarque, sur le dernier emploi de la série.
    void repeated(const RuleSet &tics)
    {
        std::map<const Rule *, std::vector<Match>> uses;
        std::map<const Rule *, std::vector<int>> sentences;
        for (int i = 0; i < int(m_sentences.size()); ++i)
            for (Match &m : tics.find(m_sentences[size_t(i)])) {
                const bool verbal = std::any_of(m.rule->elements.begin(), m.rule->elements.end(), [](const Element &e) { return !e.lemmas.empty(); });
                if (verbal && !plausible(parsed(i), m)) // « le fait que », « le permis de conduire »
                    continue;
                sentences[m.rule].push_back(i);
                uses[m.rule].push_back(std::move(m));
            }
        std::vector<int> firstWord(m_sentences.size() + 1, 0);
        for (const Place &p : m_words) ++firstWord[size_t(p.sentence) + 1];
        for (size_t i = 1; i < firstWord.size(); ++i) firstWord[i] += firstWord[i - 1];
        for (const auto &[rule, matches] : uses) {
            const int times = rule->columns[1].toInt(), window = rule->columns[2].toInt();
            std::vector<size_t> run;
            for (size_t u = 0; u < matches.size(); ++u) {
                const auto position = [&](size_t x) { return firstWord[size_t(sentences[rule][x])] + matches[x].from; };
                run.push_back(u);
                while (position(u) - position(run.front()) > window) run.erase(run.begin());
                if (int(run.size()) < times)
                    continue;
                const Sentence &s = m_sentences[size_t(sentences[rule][u])];
                const Token &first = s[size_t(matches[u].from)], &last = s[size_t(matches[u].to - 1)];
                add(startOf(first), endOf(last), {}, u"Employé %1 fois en quelques lignes. "_s.arg(run.size()) + rule->why);
                run.clear();
            }
        }
    }

    // « il y a des gens qui pensent » : « des gens pensent ». Correct en soi : signalé seulement si « il y a » revient.
    void existence()
    {
        static const QSet<std::string> determiners = {"un", "une", "des", "deux", "trois", "quatre", "plusieurs", "certains", "certaines", "quelques"};
        int rank = 0, last = -1000;
        for (int i = 0; i < int(m_sentences.size()); ++i) {
            const Sentence &raw = m_sentences[size_t(i)];
            for (int k = 0; k < int(raw.size()); ++k) {
                ++rank;
                if (k + 5 >= int(raw.size()) || raw[size_t(k)].lower != "il" || raw[size_t(k + 1)].lower != "y" || (raw[size_t(k + 2)].lower != "a" && raw[size_t(k + 2)].lower != "avait"))
                    continue;
                const bool again = rank - last <= 80;
                last = rank;
                if (!again || !determiners.contains(raw[size_t(k + 3)].lower))
                    continue;
                for (int q = k + 5; q <= k + 6 && q + 1 < int(raw.size()); ++q) {
                    if (raw[size_t(q)].lower != "qui" || !isWord(raw[size_t(q - 1)]))
                        continue;
                    const Sentence &s = parsed(i);
                    if (tagged(s[size_t(q - 1)], u"NOUN") || tagged(s[size_t(q - 2)], u"NOUN"))
                        add(startOf(s[size_t(k)]), endOf(s[size_t(k + 2)]), {},
                            u"« Il y a... qui » alourdit la phrase : « des gens pensent » dit autant que « il y a des gens qui pensent »."_s);
                    break;
                }
            }
        }
    }

    // Compléments ou subordonnées emboîtés.
    void chains()
    {
        for (int i = 0; i < int(m_sentences.size()); ++i) {
            const Sentence &raw = m_sentences[size_t(i)];
            int of = 0, that = 0;
            for (const Token &k : raw) {
                of += k.lower == "de" || k.lower == "d'" || k.lower == "du" || k.lower == "des";
                that += k.lower == "que" || k.lower == "qu'";
            }
            if (of < 5 && that < 4)
                continue;
            const Sentence &s = parsed(i);
            // « de » + nom, encore et encore, sans autre mot que déterminants et adjectifs.
            for (int k = 0; of >= 5 && k < int(s.size()); ++k) {
                if (!tagged(s[size_t(k)], u"NOUN"))
                    continue;
                int links = 0, end = k;
                bool plain = true;
                for (int j = k + 1; j < int(s.size());) {
                    while (j < int(s.size()) && tagged(s[size_t(j)], u"ADJ")) ++j;
                    if (j >= int(s.size()))
                        break;
                    const std::string &w = s[size_t(j)].lower;
                    if (w != "de" && w != "d'" && w != "du" && w != "des")
                        break;
                    int noun = j + 1;
                    while (noun < int(s.size()) && noun <= j + 3 && (tagged(s[size_t(noun)], u"DET") || tagged(s[size_t(noun)], u"ADJ"))) ++noun;
                    if (noun >= int(s.size()) || !tagged(s[size_t(noun)], u"NOUN"))
                        break;
                    plain &= !s[size_t(noun)].text[0].isUpper(); // « la Cour de justice de... » : on n'y peut rien
                    ++links;
                    end = noun;
                    j = noun + 1;
                }
                if (links >= 5 && plain)
                    add(startOf(s[size_t(k)]), endOf(s[size_t(end)]), {}, u"%1 compléments en « de » à la suite : un verbe ou une autre préposition allégerait la phrase."_s.arg(links));
                k = std::max(k, end);
            }
            // « Je pense qu'il faut que tu saches que... »
            std::vector<int> open;
            for (int k = 1; that >= 4 && k < int(s.size()); ++k) {
                const Token &q = s[size_t(k)];
                if (q.lower == ";" || q.lower == ":")
                    open.clear();
                if ((q.lower != "que" && q.lower != "qu'") || !tagged(q, u"SCONJ") || !tagged(s[size_t(k - 1)], u"VERB"))
                    continue;
                open.push_back(k);
                if (open.size() >= 4 && open.back() - open[open.size() - 4] <= 30) {
                    add(startOf(q), endOf(q), {}, u"Quatre « que » s'enchaînent dans la phrase : coupez-la, ou remplacez une subordonnée par un nom ou un infinitif."_s);
                    break;
                }
            }
        }
    }

    // Passif : seulement s'il domine tout un passage.
    void passives()
    {
        const Lexicon &lex = resources().lexicon;
        const int etre = lex.find("être");
        if (!resources().parses || etre < 0)
            return;
        const auto isBe = [&](const Token &k) {
            return k.form >= 0 && std::any_of(lex.begin(k.form), lex.end(k.form), [&](const Analysis &a) { return a.pos == Verb && lex.lemma(a.lemma) == "être"; });
        };
        std::vector<std::pair<int, Place>> run; // rang de la phrase, auxiliaire
        int rank = 0;
        for (int i = 0; i < int(m_sentences.size()); ++i) {
            const Sentence &raw = m_sentences[size_t(i)];
            if (i > 0 && !raw.empty() && t.sliced(startOf(m_sentences[size_t(i - 1)].back()), startOf(raw.front()) - startOf(m_sentences[size_t(i - 1)].back())).contains(u'\n'))
                run.clear(); // autre paragraphe
            if (raw.size() < 4)
                continue;
            ++rank;
            bool candidate = false;
            for (size_t k = 0; k + 1 < raw.size() && !candidate; ++k) candidate = isBe(raw[k]);
            if (!candidate)
                continue;
            const Sentence &s = parsed(i);
            for (int k = 0; k < int(s.size()); ++k)
                if (labelled(s[size_t(k)], u"aux:pass") && isBe(s[size_t(k)])) {
                    run.push_back({rank, {i, k}});
                    break; // une fois par phrase
                }
            if (run.empty() || run.back().first != rank)
                continue;
            while (rank - run.front().first >= 6) run.erase(run.begin());
            if (run.size() < 5)
                continue;
            const Token &be = token(run.back().second);
            if (add(startOf(be), endOf(be), {}, u"Voix passive dans %1 phrases presque à la suite : dites plutôt qui fait l'action."_s.arg(run.size())))
                run.clear();
        }
    }

    // Lemme du mot selon la nature retenue par l'analyseur ; 0 s'il ne compte pas.
    uint32_t fullLemma(const Token &k) const
    {
        if (k.form < 0 || !resources().parses)
            return 0;
        const bool noun = tagged(k, u"NOUN"), adjective = tagged(k, u"ADJ"), verb = tagged(k, u"VERB"), adverb = tagged(k, u"ADV");
        const Lexicon &lex = resources().lexicon;
        for (const Analysis *a = lex.begin(k.form); a != lex.end(k.form); ++a)
            if ((noun && a->pos == Noun) || (adjective && (a->pos == Adj || (a->modes & PastPart))) || (verb && a->pos == Verb) || (adverb && a->pos == Adv))
                return a->lemma;
        return 0;
    }

    void repetitions()
    {
        const Lexicon &lex = resources().lexicon;
        static const QSet<std::string> inevitable = [] {
            QSet<std::string> all;
            for (const QString &line : tableLines(u"inevitables"_s))
                for (const QString &w : line.split(u' ', Qt::SkipEmptyParts)) all.insert(w.toStdString());
            return all;
        }();
        std::unordered_map<uint32_t, std::vector<int>> places; // lemme -> rangs dans m_words
        for (int w = 0; w < int(m_words.size()); ++w) {
            const Token &k = token(m_words[size_t(w)]);
            if (k.form < 0 || k.text.size() < 4 ||  (m_words[size_t(w)].word > 0 && k.text[0].isUpper()))
                continue;
            bool skip = false;
            QSet<uint32_t> lemmas;
            for (const Analysis *a = lex.begin(k.form); a != lex.end(k.form); ++a) {
                if (a->pos == Noun || a->pos == Adj || a->pos == Verb || (a->pos == Adv && k.text.endsWith(u"ment")))
                    lemmas.insert(a->lemma);
                else
                    skip |= a->pos != Name;
                skip |= inevitable.contains(std::string(lex.lemma(a->lemma)));
            }
            const int frequency = lex.form(k.form).frequency; // les mots les plus courants passent inaperçus
            for (const Analysis *a = lex.begin(k.form); a != lex.end(k.form); ++a) skip |= (a->pos == Noun && frequency > 8) || (a->pos == Verb && frequency > 7);
            if (!skip)
                for (uint32_t l : lemmas) places[l].push_back(w);
        }
        std::map<int, int> pairs; // second emploi -> premier
        for (const auto &[lemma, list] : places)
            for (size_t x = 1; x < list.size(); ++x) {
                if (list[x] - list[x - 1] > kRepetition)
                    continue;
                size_t a = x, b = x;
                while (a > 0 && list[x] - list[a - 1] <= kNeighbourhood) --a;
                while (b + 1 < list.size() && list[b + 1] - list[x] <= kNeighbourhood) ++b;
                if (b - a + 1 < kTopic)
                    pairs[list[x]] = list[x - 1];
            }
        // Un adjectif de relation (« juridique ») n'a pas de synonyme ; un adjectif d'appréciation, si.
        static const QSet<std::string> judging = {"important", "intéressant", "magnifique", "nécessaire", "essentiel", "principal", "énorme", "difficile", "facile", "nombreux",
                                                  "formidable", "incroyable", "superbe", "agréable", "excellent", "remarquable", "exceptionnel", "extraordinaire", "impressionnant", "terrible"};
        for (const auto &[second, first] : pairs) {
            const Place p = m_words[size_t(first)], q = m_words[size_t(second)];
            if (second - first < 3 || q.sentence - p.sentence > 1 || !distinct(p, q))
                continue;
            parsed(p.sentence);
            parsed(q.sentence);
            const uint32_t lemma = fullLemma(token(p));
            if (!lemma || lemma != fullLemma(token(q)) || tagged(token(p), u"NOUN") != tagged(token(q), u"NOUN"))
                continue;
            if (tagged(token(q), u"ADJ") && !judging.contains(std::string(lex.lemma(lemma))))
                continue;
            if (tagged(token(q), u"VERB") && contrasted(p, q))
                continue;
            // « zones d'exclusion, zones de dynamisme » : c'est le complément qui compte.
            if (tagged(token(p), u"NOUN") && completed(p) && completed(q))
                continue;
            add(startOf(token(q)), endOf(token(q)), {}, u"« %1 » est déjà employé %2 mots plus haut : un synonyme ou un pronom éviterait la répétition."_s
                                                             .arg(token(p).text).arg(second - first));
        }
    }

    // « Je ne comprends pas, mais ils comprennent » : reprendre le verbe est ici le but.
    bool contrasted(Place p, Place q) const
    {
        static const QSet<std::string> hinges = {"mais", "pas", "comme", "quand", "si", "jamais", "alors", "non", "que", "qu'", "ne", "n'", "pour", "lorsque", "et"};
        for (Place k = p;;) {
            if (++k.word >= int(m_sentences[size_t(k.sentence)].size())) k = {k.sentence + 1, 0};
            if (k.sentence > q.sentence || (k.sentence == q.sentence && k.word >= q.word))
                return false;
            if (hinges.contains(token(k).lower))
                return true;
        }
    }

    bool completed(Place p) const
    {
        const Sentence &s = m_sentences[size_t(p.sentence)];
        if (p.word + 1 >= int(s.size()))
            return false;
        const Token &next = s[size_t(p.word + 1)];
        return next.lower == "de" || next.lower == "d'" || next.lower == "du" || next.lower == "des" || tagged(next, u"ADJ") || tagged(next, u"PROPN") || tagged(next, u"VERB-Part");
    }

    // Une répétition voulue (parallèle, reprise, dialogue, citation) n'est pas une maladresse.
    bool distinct(Place p, Place q) const
    {
        const Sentence &a = m_sentences[size_t(p.sentence)], &b = m_sentences[size_t(q.sentence)];
        const auto word = [](const Sentence &s, int i) { return i >= 0 && i < int(s.size()) ? s[size_t(i)].lower : std::string(); };
        static const QSet<std::string> pointing = {"ce", "cet", "cette", "ces", "même", "mêmes", "autre", "autres", "tel", "telle", "tels", "telles", "chaque", "aucun", "aucune",
                                                   "celui", "quel", "quelle", "quels", "quelles", "dit", "dite", "tout", "toute", "tous", "toutes", "plus", "moins", "non", "ni", "seul", "seule", "unique", "très"};
        for (int d = 1; d <= 2; ++d)
            if (pointing.contains(word(b, q.word - d)) || pointing.contains(word(a, p.word - d)))
                return false;
        // « champ de bataille », « salle de presse », « 11 saisons »
        static const QSet<std::string> bare = {"de", "d'", "à", "en"};
        if (bare.contains(word(b, q.word - 1)) || bare.contains(word(a, p.word - 1)) || (q.word > 0 && b[size_t(q.word - 1)].text[0].isDigit()))
            return false;
        // Coordination, comparaison ou reprise : « la baisse des prix et la baisse des salaires », « un but, un but noble ».
        static const QSet<std::string> joining = {",", "et", "ou", "ni", "mais", "que", "qu'", "comme", "puis", "sans", "contre", "entre", "voire", "notamment", "particulier", "savoir", "c'est-à-dire", "seulement"};
        static const QSet<std::string> small = {"le", "la", "l'", "les", "un", "une", "des", "du", "de", "d'", "à", "au", "aux", "en", "par", "pour", "dans", "sur", "son", "sa", "ses", "leur", "leurs"};
        int back = q.word - 1;
        while (back > 0 && small.contains(word(b, back))) --back;
        if (joining.contains(word(b, back)))
            return false;
        // « La cathédrale de Nantes est une cathédrale gothique » : une définition.
        const std::string hinge = word(b, back);
        if (back < q.word - 1 && (hinge == "est" || hinge == "sont" || hinge == "était" || hinge == "étaient"))
            return false;
        // Mêmes mots devant ou derrière : « plus de travail, plus de repos ».
        const auto alike = [&](int d) { return !word(a, p.word + d).empty() && word(a, p.word + d) == word(b, q.word + d); };
        static const QSet<std::string> article = {"le", "la", "l'", "les", "un", "une", "des", "du", "de", "d'", ",", "."};
        if ((alike(-1) && (alike(-2) || !article.contains(word(a, p.word - 1)))) || (alike(1) && !article.contains(word(a, p.word + 1))))
            return false;
        const qsizetype from = endOf(a[size_t(p.word)]), to = startOf(b[size_t(q.word)]);
        const QStringView between = QStringView(m_flow).sliced(from, to - from);
        for (QChar c : between)
            if (QStringView(u"\"«»“”?!:;\n()–—").contains(c))
                return false;
        return true;
    }

    // La remarque se place là où l'on pourrait couper, et non sur toute la phrase.
    void longSentences()
    {
        for (int i = 0; i < int(m_sentences.size()); ++i) {
            const Sentence &s = m_sentences[size_t(i)];
            int words = 0, commas = 0, breaks = 0;
            for (const Token &k : s) {
                words += isWord(k);
                commas += k.lower == ",";
                breaks += k.lower == ";" || k.lower == ":" || k.lower == "(";
            }
            // Une énumération est longue sans être confuse.
            if (words <= m_options.longSentenceWords || (words < 2 * m_options.longSentenceWords && (commas * 6 > words || breaks >= 3)))
                continue;
            if (s.back().lower != "." && s.back().lower != "!" && s.back().lower != "?" && s.back().lower != "…" && s.back().lower != "...")
                continue;
            static const QSet<std::string> joints = {"mais", "car", "donc", "or", "tandis", "alors", "puis", "cependant", "qui", "dont", "où", "parce", "puisque"};
            static const QSet<std::string> subjects = {"je", "j'", "tu", "il", "elle", "on", "nous", "vous", "ils", "elles", "ce", "c'", "cela", "ceci", "celui-ci", "celle-ci"};
            static const QSet<std::string> loose = {"de", "d'", "à", "au", "aux", "en", "que", "qu'", "non", "surtout", "notamment", "aussi", "également", "encore", "pas"};
            int best = -1;
            double bestScore = 0;
            int seen = 0;
            for (int k = 1; k + 1 < int(s.size()); ++k) {
                seen += isWord(s[size_t(k)]);
                const std::string &w = s[size_t(k)].lower, &next = s[size_t(k + 1)].lower;
                const bool pause = s[size_t(k - 1)].lower == ",";
                double score = 0;
                if (w == ";")
                    score = 3;
                else if (pause && joints.contains(w) && !(w == "mais" && loose.contains(next)))
                    score = 2;
                else if (w == "et" && subjects.contains(next)) // « Monsieur le Président, je » : rien à couper
                    score = 1.6;
                else if (pause && w == "et" && !loose.contains(next))
                    score = 1.4;
                else if ((w == "mais" || w == "car") && subjects.contains(next))
                    score = 1.2;
                score *= 1 - std::abs(2.0 * seen / words - 1); // près du milieu
                if (score > bestScore)
                    best = k, bestScore = score;
            }
            // Déjà bien découpée, ou sans endroit où la couper : on ne le dit que si elle est vraiment longue.
            if ((breaks > 0 || best < 0) && words <= m_options.longSentenceWords * 3 / 2)
                continue;
            const Token &at = s[size_t(std::max(0, best))];
            add(startOf(at), endOf(at), {}, best < 0 ? u"Phrase de %1 mots : elle gagnerait à être coupée."_s.arg(words)
                                                     : u"Phrase de %1 mots : vous pourriez la couper ici."_s.arg(words));
        }
    }

    const QString &t;
    QString m_flow; // sans les retours à la ligne au milieu des phrases
    const Options m_options;
    QBitArray m_zones;
    bool m_curly;
    std::vector<Sentence> m_sentences;
    std::vector<bool> m_parsed;
    std::vector<Place> m_words;
    QList<Issue> m_out;
};

} // namespace

QList<Issue> style(const QString &text, const Options &options)
{
    return Stylist(text, options).run();
}

QList<Issue> check(const QString &text, const Options &options, const Typography &typo)
{
    QList<Issue> out = options.typography ? typography(text, typo) : QList<Issue>();
    // La correction typographique est la plus sûre : elle l'emporte en cas de chevauchement.
    qsizetype k = 0;
    const qsizetype count = out.size();
    for (const Issue &i : style(text, options)) {
        while (k < count && out[k].end() <= i.start) ++k;
        if (k >= count || out[k].start >= i.end())
            out << i;
    }
    std::sort(out.begin(), out.end(), [](const Issue &a, const Issue &b) { return a.start < b.start; });
    return out;
}

} // namespace Style
