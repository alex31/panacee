// SPDX-License-Identifier: GPL-3.0-or-later
#include "rules.h"
#include <algorithm>

using namespace Qt::StringLiterals;

namespace Moteur {

namespace {

const QHash<QByteArray, uint16_t> kModes = {
    {"inf", Inf}, {"part", PastPart}, {"ppres", PresPart}, {"pres", Pres}, {"imparfait", Imperf}, {"futur", Fut}, {"cond", Cond}, {"subj", SubjPres},
    {"imper", Imper}, {"conjugué", Finite}};
const QHash<QByteArray, uint8_t> kPersons = {{"1s", 1}, {"2s", 2}, {"3s", 4}, {"1p", 8}, {"2p", 16}, {"3p", 32}};
constexpr uint16_t kIndicative = Pres | Imperf | Past | Fut | Cond;

bool startsWithVowel(const QString &w)
{
    if (w.isEmpty())
        return false;
    static const QStringList hard = {u"onze"_s, u"oui"_s, u"ouistiti"_s, u"onzième"_s, u"yaourt"_s, u"uhlan"_s, u"ululer"_s};
    const QString l = w.toLower();
    const QChar c = l.normalized(QString::NormalizationForm_D)[0];
    return (u"aeiouœæ"_s.contains(c) && !hard.contains(l));
}

} // namespace

bool Rules::Item::lookaround() const
{
    return choices.size() == 1 && !choices[0].empty() && std::all_of(choices[0].begin(), choices[0].end(), [](const Atom &a) { return a.negated; });
}

// --- Lecture ----------------------------------------------------------------

bool Rules::parsePattern(const QString &source, Pattern &p, QString *error) const
{
    p.open = p.close = -1;
    for (QString word : source.simplified().split(u' ')) {
        if (word == u"[") { p.open = int(p.items.size()); continue; }
        if (word == u"]") { p.close = int(p.items.size()); continue; }
        Item item;
        if (word == u"^" || word == u"$") {
            (word == u"^" ? item.start : item.end) = true;
            p.items.push_back(item);
            continue;
        }
        if (word.size() > 1 && word.endsWith(u'?')) item.optional = true, word.chop(1);
        else if (word.size() > 1 && word.endsWith(u'*')) item.repeated = true, word.chop(1);
        if (const qsizetype colon = word.indexOf(u':'); colon > 0) {
            item.name = word.left(colon);
            word = word.mid(colon + 1);
        }
        for (const QString &choice : word.split(u'/')) {
        if (choice == u"^") { item.start = true; continue; }
        if (choice == u"$") { item.end = true; continue; }
        std::vector<Atom> atoms;
        for (QString part : choice.split(u'&')) {
            Atom a{Word, false, {}, {}};
            if (part.startsWith(u'!')) a.negated = true, part.remove(0, 1);
            if (part == u"_") continue; // n'importe quel mot
            if (part.startsWith(u'%')) {
                if (!m_sets.contains(part.mid(1))) { *error = u"liste inconnue : "_s + part; return false; }
                a.values = m_sets[part.mid(1)];
            } else {
                if (part.startsWith(u'<') && part.endsWith(u'>')) a.kind = Lemma, part = part.mid(1, part.size() - 2);
                else if (part.startsWith(u'@')) a.kind = Tag, part.remove(0, 1);
                else if (part.startsWith(u'#')) a.kind = Trait, part.remove(0, 1);
                if (part.isEmpty()) { *error = u"élément vide dans : "_s + source; return false; }
                for (const QString &v : part.split(u'|')) {
                    if (a.kind == Lemma && v.startsWith(u'%')) {
                        if (!m_sets.contains(v.mid(1))) { *error = u"liste inconnue : "_s + v; return false; }
                        a.values.unite(m_sets[v.mid(1)]);
                    } else {
                        a.values.insert(v.toUtf8());
                    }
                    if (a.kind == Tag && v[0].isUpper() && !m_parser.tags().contains(v)) { *error = u"nature inconnue : "_s + v; return false; }
                    a.tags << v;
                }
            }
            atoms.push_back(std::move(a));
        }
        item.choices.push_back(std::move(atoms));
        }
        p.items.push_back(std::move(item));
    }
    if (p.open < 0 || p.close <= p.open) { *error = u"crochets manquants : "_s + source; return false; }
    return true;
}

bool Rules::load(const QString &text, QString *error)
{
    m_patterns.clear();
    m_exceptions.clear();
    m_phrases.clear();
    m_sets.clear();
    QString category = u"syntaxe"_s, explanation;
    bool phrases = false, exceptions = false;
    QStringList alternatives;
    int number = 0;
    const auto fail = [&](const QString &why) {
        *error = u"regles.txt, ligne %1 : %2"_s.arg(number).arg(why);
        return false;
    };
    for (const QString &raw : text.split(u'\n')) {
        ++number;
        const QString line = raw.trimmed();
        if (line.isEmpty() || line.startsWith(u'#'))
            continue;
        if (line.startsWith(u"== ")) { // == locutions | motifs, catégorie, explication par défaut
            const QStringList parts = line.mid(3).split(u';');
            phrases = parts[0].trimmed() == u"locutions";
            exceptions = parts[0].trimmed() == u"exceptions";
            category = parts.value(1, u"syntaxe"_s).trimmed();
            explanation = parts.value(2).trimmed();
            continue;
        }
        if (line.startsWith(u'%')) {
            const qsizetype eq = line.indexOf(u'=');
            if (eq < 0) return fail(u"« = » manquant"_s);
            QSet<QByteArray> &set = m_sets[line.mid(1, eq - 1).trimmed()];
            for (const QString &w : line.mid(eq + 1).simplified().split(u' ', Qt::SkipEmptyParts))
                set.insert(w.toUtf8());
            continue;
        }
        if (exceptions) {
            const qsizetype colon = line.indexOf(u" : ");
            Pattern p;
            p.id = line.left(colon).trimmed();
            QString problem;
            if (colon < 0 || !parsePattern(line.mid(colon + 3), p, &problem))
                return fail(colon < 0 ? u"« identifiant : motif » attendu"_s : problem);
            m_exceptions.push_back(std::move(p));
            continue;
        }
        const qsizetype arrow = line.indexOf(u" => ");
        if (arrow < 0) return fail(u"« => » manquant"_s);
        QString left = line.left(arrow).trimmed(), right = line.mid(arrow + 4), why = explanation;
        if (const qsizetype note = right.indexOf(u" ## "); note >= 0) {
            why = right.mid(note + 4).trimmed();
            right = right.left(note);
        }
        QStringList corrections;
        for (const QString &c : right.split(u" | "_s))
            corrections << c.trimmed();
        if (phrases) {
            m_phrases[left.toLower()] = {category, why, corrections};
            QString escaped = QRegularExpression::escape(left.toLower());
            escaped.replace(u"\\ "_s, u"[ \\x{a0}]+"_s).replace(u"\\'"_s, u"['’]"_s);
            alternatives << escaped;
            continue;
        }
        const qsizetype colon = left.indexOf(u" : ");
        if (colon < 0) return fail(u"« identifiant : motif » attendu"_s);
        Pattern p;
        p.id = left.left(colon).trimmed();
        p.category = category;
        p.explanation = why;
        p.corrections = corrections;
        QString problem;
        if (!parsePattern(left.mid(colon + 3), p, &problem))
            return fail(problem);
        m_patterns.push_back(std::move(p));
    }
    // La plus longue d'abord : « tout a fait » avant « a fait ».
    std::sort(alternatives.begin(), alternatives.end(), [](const QString &a, const QString &b) { return a.size() > b.size(); });
    m_anyPhrase = QRegularExpression(u"(?<![\\p{L}\\p{N}_@/.-])(?:"_s + alternatives.join(u'|') + u")(?![\\p{L}\\p{N}_@/-]|['’]\\p{L})"_s,
                                     QRegularExpression::CaseInsensitiveOption | QRegularExpression::UseUnicodePropertiesOption);
    if (!m_anyPhrase.isValid())
        return fail(m_anyPhrase.errorString());
    m_anyPhrase.optimize();
    return true;
}

// --- Comparaison ------------------------------------------------------------

uint8_t Rules::genderNumber(const Sentence &s, int i) const
{
    static const QHash<QString, uint8_t> pronouns = {{u"il"_s, Masc | Sing}, {u"elle"_s, Fem | Sing}, {u"ils"_s, Masc | Plur}, {u"elles"_s, Fem | Plur},
                                                     {u"on"_s, Masc | Sing}, {u"ce"_s, Masc | Sing}, {u"cela"_s, Masc | Sing}, {u"ça"_s, Masc | Sing}};
    const Token &t = s[size_t(i)];
    if (const auto p = pronouns.find(QString::fromStdString(t.lower)); p != pronouns.end())
        return p.value();
    if (t.form < 0)
        return 0;
    uint8_t own = 0;
    for (const Analysis *a = m_lexicon.begin(t.form); a != m_lexicon.end(t.form); ++a)
        if (a->pos == Noun) own |= a->gn;
    if (!own)
        for (const Analysis *a = m_lexicon.begin(t.form); a != m_lexicon.end(t.form); ++a)
            own |= a->gn;
    for (int d = i - 1; d >= 0 && d > i - 4; --d) {
        const Token &o = s[size_t(d)];
        if (o.form < 0) break;
        uint8_t det = 0;
        for (const Analysis *a = m_lexicon.begin(o.form); a != m_lexicon.end(o.form); ++a)
            if (a->pos == Det) det |= a->gn;
        if (det) {
            if ((own & det & 3) && (own & det & 12)) own &= det;
            break;
        }
    }
    return own;
}

bool Rules::trait(const QByteArray &name, const Sentence &s, int i) const
{
    const Token &t = s[size_t(i)];
    if (name == "sansverbe") // aucun verbe conjugué dans la phrase
        return std::none_of(s.begin(), s.end(), [&](const Token &o) { return m_parser.tags()[o.tag] == u"VERB" || m_parser.tags()[o.tag] == u"AUX"; });
    if (name == "final") return i + 1 == int(s.size());
    if (name == "voyelle") return startsWithVowel(t.text);
    if (name == "majuscule") return t.text[0].isUpper();
    if (name == "inconnu") return t.form < 0;
    if (name == "numéro") { // d'une rue : 2, 12B, 12bis, 12-14
        static const QRegularExpression number(u"^\\d{1,4}([-/]\\d{1,4})*(bis|ter|quater|[a-z])?$"_s);
        return number.match(QString::fromStdString(t.lower)).hasMatch();
    }
    if (name == "nombre") {
        if (m_language == Lang::English)
            return m_parser.tags()[t.tag] == u"NUM" || t.text[0].isDigit();
        static const QRegularExpression number(u"^(quatre-vingt|(soixante|cinquante|quarante|trente|vingt|dix)-)"_s);
        return number.match(QString::fromStdString(t.lower)).hasMatch();
    }
    if (t.form < 0)
        return false;
    const Analysis *first = m_lexicon.begin(t.form), *last = m_lexicon.end(t.form);
    const auto any = [&](auto test) { return std::any_of(first, last, test); };
    if (const auto m = kModes.find(name); m != kModes.end())
        return any([&](const Analysis &a) { return a.pos == Verb && (a.modes & *m); });
    if (const auto p = kPersons.find(name); p != kPersons.end())
        return any([&](const Analysis &a) { return a.pos == Verb && (a.modes & Finite & ~Imper) && (a.persons & *p); });
    if (name == "subj!") // rien que du subjonctif
        return any([](const Analysis &a) { return a.pos == Verb && (a.modes & (SubjPres | SubjImp)); })
            && !any([](const Analysis &a) { return a.pos == Verb && (a.modes & (kIndicative | Inf | PastPart)); });
    if (name == "transitif") return any([](const Analysis &a) { return a.pos == Verb && (a.valence & Transitive); });
    if (name == "nom") return any([](const Analysis &a) { return a.pos == Noun; });
    if (name == "adj") return any([](const Analysis &a) { return a.pos == Adj; });
    if (name == "adv") return any([](const Analysis &a) { return a.pos == Adv; });
    if (name == "det") return any([](const Analysis &a) { return a.pos == Det; });
    if (name == "verbe") return any([](const Analysis &a) { return a.pos == Verb; });
    if (name == "plur") // nom ou adjectif au pluriel seulement
        return any([](const Analysis &a) { return (a.pos == Noun || a.pos == Adj) && (a.gn & Plur); })
            && !any([](const Analysis &a) { return (a.pos == Noun || a.pos == Adj) && (a.gn & Sing); });
    if (name == "sing")
        return any([](const Analysis &a) { return a.pos == Noun && (a.gn & Sing); });
    if (name == "mas" || name == "fem") // de ce genre seulement
        return any([&](const Analysis &a) { return a.pos == Noun && (a.gn & 3) == (name == "mas" ? Masc : Fem); })
            && !any([&](const Analysis &a) { return a.pos == Noun && (a.gn & (name == "mas" ? Fem : Masc)); });
    if (name == "être") // se conjugue avec être, et n'a pas d'emploi transitif
        return any([](const Analysis &a) { return a.pos == Verb && (a.valence & WithEtre) && !(a.valence & Transitive); });
    return false;
}

bool Rules::matches(const Atom &a, const Sentence &s, int i) const
{
    const Token &t = s[size_t(i)];
    bool ok = false;
    switch (a.kind) {
    case Word: ok = a.values.contains(QByteArray::fromStdString(t.lower)); break;
    case Tag: ok = a.tags.contains(m_parser.tags()[t.tag]) || a.values.contains(QByteArray::fromStdString(t.lower)); break;
    case Trait: ok = std::any_of(a.values.begin(), a.values.end(), [&](const QByteArray &v) { return trait(v, s, i); }); break;
    case Lemma:
        if (t.form >= 0)
            ok = std::any_of(m_lexicon.begin(t.form), m_lexicon.end(t.form), [&](const Analysis &x) {
                const std::string_view l = m_lexicon.lemma(x.lemma);
                return a.values.contains(QByteArray(l.data(), qsizetype(l.size())));
            });
        break;
    }
    return ok != a.negated;
}

bool Rules::match(const Sentence &s, const Pattern &p, size_t k, int at, Match &m) const
{
    if (int(k) == p.open) m.first = at;
    if (int(k) == p.close) m.last = at;
    if (k == p.items.size())
        return true;
    const Item &item = p.items[k];
    const int n = int(s.size());
    if (item.start && at == 0 && match(s, p, k + 1, at, m))
        return true;
    if (item.start && item.choices.empty())
        return false;
    if (item.end && (at >= n || m_parser.tags()[s[size_t(at)].tag] == u"PUNCT") && match(s, p, k + 1, at, m))
        return true;
    if (item.end && item.choices.empty())
        return false;
    const auto fits = [&](int i) {
        return std::any_of(item.choices.begin(), item.choices.end(), [&](const std::vector<Atom> &atoms) {
            return std::all_of(atoms.begin(), atoms.end(), [&](const Atom &a) { return matches(a, s, i); });
        });
    };
    if (at >= n)
        return (item.optional || item.repeated || item.lookaround()) && match(s, p, k + 1, at, m);
    if (item.repeated) { // de zéro à trois mots, le plus possible
        int most = 0;
        while (most < 3 && at + most < n && fits(at + most)) ++most;
        for (; most >= 0; --most)
            if (Match copy = m; match(s, p, k + 1, at + most, copy)) { m = copy; return true; }
        return false;
    }
    if (fits(at)) {
        Match copy = m;
        if (!item.name.isEmpty()) copy.named[item.name] = at;
        if (match(s, p, k + 1, at + 1, copy)) { m = copy; return true; }
    }
    return item.optional && match(s, p, k + 1, at, m);
}

// --- Correction ---------------------------------------------------------------

QString Rules::inflect(const Sentence &s, int i, const QString &how, const Match &m) const
{
    const Token &t = s[size_t(i)];
    if (t.form < 0)
        return {};
    const auto best = [&](uint32_t lemma, auto wanted) { // la forme la plus courante qui convient
        const auto [first, last] = m_lexicon.lemmaForms(lemma);
        int form = -1;
        for (const int *f = first; f != last; ++f)
            for (const Analysis *a = m_lexicon.begin(*f); a != m_lexicon.end(*f); ++a)
                if (a->lemma == lemma && wanted(*a) && (form < 0 || m_lexicon.form(*f).frequency > m_lexicon.form(form).frequency))
                    form = *f;
        const std::string_view w = form < 0 ? std::string_view() : m_lexicon.text(form);
        return QString::fromUtf8(w.data(), qsizetype(w.size()));
    };
    const Analysis *first = m_lexicon.begin(t.form), *last = m_lexicon.end(t.form);
    const QByteArray to = how.mid(1).toUtf8();
    const auto lemmaNamed = [&](const QByteArray &name) -> uint32_t {
        const int f = m_lexicon.find(name.toStdString());
        if (f >= 0)
            for (const Analysis *a = m_lexicon.begin(f); a != m_lexicon.end(f); ++a)
                if (m_lexicon.lemma(a->lemma) == name.toStdString()) return a->lemma;
        return 0;
    };
    if (how.startsWith(u'=')) { // même personne et même temps, autre verbe
        const uint32_t other = lemmaNamed(to);
        static const QHash<std::string, uint8_t> kBefore = {{"je", 1}, {"j'", 1}, {"me", 1}, {"m'", 1}, {"tu", 2}, {"te", 2}, {"t'", 2}, {"il", 36}, {"elle", 36},
                                                            {"on", 4}, {"se", 36}, {"s'", 36}, {"ils", 32}, {"elles", 32}};
        uint8_t person = 63;
        for (int d = i - 1; d >= 0 && d > i - 5 && person == 63; --d)
            person = kBefore.value(s[size_t(d)].lower, 63);
        for (const Analysis *a = first; other && a != last; ++a)
            if (a->pos == Verb)
                if (const QString w = best(other, [&](const Analysis &b) {
                        return b.pos == Verb && (b.modes & (a->modes & kIndicative ? a->modes & kIndicative : a->modes)) && (!(a->modes & Finite) || (b.persons & (a->persons & person ? a->persons & person : a->persons))) && (!(a->modes & PastPart) || (b.gn & a->gn) == a->gn || !b.gn);
                    }); !w.isEmpty())
                    return w;
        return {};
    }
    if (how.startsWith(u'~')) { // accordé avec un autre mot
        if (!m.named.contains(QString::fromUtf8(to))) return {};
        const uint8_t gn = genderNumber(s, m.named[QString::fromUtf8(to)]);
        if (!(gn & 12)) return {};
        const uint8_t number = (gn & Sing) ? Sing : Plur;
        uint8_t gender = gn & 3;
        if (gender == 3) { // genre inconnu : on garde celui qui est écrit
            gender = 0;
            for (const Analysis *a = first; a != last; ++a)
                if (a->pos != Verb || (a->modes & PastPart)) gender |= a->gn & 3;
            if (gender == 3) gender = 0;
        }
        const bool participle = m_parser.tags()[t.tag].endsWith(u"-Part");
        for (const Analysis *a = first; a != last; ++a) {
            if (a->pos == Verb && (a->modes & Finite) && !participle) {
                if (const QString w = best(a->lemma, [&](const Analysis &b) { return b.pos == Verb && (b.modes & a->modes & Finite) && (b.persons & (number == Sing ? 4 : 32)); }); !w.isEmpty())
                    return w;
            } else if (gender && (a->pos != Verb || (a->modes & PastPart))) {
                if (const QString w = best(a->lemma, [&](const Analysis &b) { return b.pos == a->pos && (b.gn & number) && (b.gn & gender); }); !w.isEmpty())
                    return w;
            }
        }
        return {};
    }
    // « .inf », « .sing », « .2s »… : même mot, autre forme
    const auto use = [&](uint32_t lemma) { // un lemme courant a beaucoup de formes courantes
        long total = 0;
        const auto [from, to] = m_lexicon.lemmaForms(lemma);
        for (const int *f = from; f != to; ++f) total += 1L << 2 * m_lexicon.form(*f).frequency;
        return total;
    };
    for (const Analysis *a = first; a != last; ++a) {
        if (to == "sing" || to == "plur" || to == "mas") {
            if (a->pos != Noun && a->pos != Adj && !(a->modes & PastPart)) continue;
            if (const QString w = best(a->lemma, [&](const Analysis &b) {
                    return b.pos == a->pos && (to == "mas" ? (b.gn & Masc) && (b.gn & Sing) : (b.gn & (to == "sing" ? Sing : Plur)) && (b.gn & a->gn & 3)); }); !w.isEmpty())
                return w;
        } else if (a->pos == Verb) {
            const auto person = kPersons.find(to);
            // « convient » : de « convenir » plutôt que de « convier ».
            const bool rare = std::any_of(first, last, [&](const Analysis &o) {
                return o.pos == Verb && o.lemma != a->lemma && use(o.lemma) > use(a->lemma);
            });
            if (rare) continue;
            if (const QString w = best(a->lemma, [&](const Analysis &b) {
                    if (b.pos != Verb) return false;
                    if (person != kPersons.end()) return (b.modes & a->modes & Finite) && (b.persons & *person);
                    if (to == "inf") return (b.modes & Inf) != 0;
                    if (to == "part") return (b.modes & PastPart) && (m_language == Lang::English || ((b.gn & Masc) && (b.gn & Sing)));
                    if (to == "ppres") return (b.modes & PresPart) != 0;
                    // « je/tu aurais » : la forme écrite seule ne
                    // distingue pas « aurai » de « auras ».
                    uint8_t persons = a->persons;
                    if (i > 0 && (persons & 3) == 3) {
                        if (s[i - 1].lower == "tu") persons = 2;
                        if (s[i - 1].lower == "je" || s[i - 1].lower == "j'") persons = 1;
                    }
                    return (b.modes & kModes.value(to)) && (b.persons & persons);
                }); !w.isEmpty())
                return w;
        }
    }
    return {};
}

QString Rules::fill(const QString &pattern, const Sentence &s, const Match &m) const
{
    QString out;
    for (qsizetype i = 0; i < pattern.size(); ++i) {
        if (pattern[i] != u'{') { out += pattern[i]; continue; }
        const qsizetype end = pattern.indexOf(u'}', i);
        const QString inside = pattern.mid(i + 1, end - i - 1);
        i = end;
        // {n} {n.inf} {n=souvenir} {n~m} ; {quel~n} : le mot « quel » accordé avec n ; {que'n} : « que » ou « qu' » devant n
        static const QRegularExpression cut(u"[.=~']"_s);
        const qsizetype sep = inside.indexOf(cut);
        const QString name = sep < 0 ? inside : inside.left(sep), how = sep < 0 ? QString() : inside.mid(sep);
        if (how.startsWith(u'\'')) {
            const int next = m.named.value(how.mid(1), -1);
            if (next < 0) return {};
            out += startsWithVowel(s[size_t(next)].text) ? name.chopped(1) + u'\'' : name + u' ';
            if (i + 1 < pattern.size() && pattern[i + 1] == u' ') ++i;
        } else if (m.named.contains(name)) {
            const QString w = how.isEmpty() ? s[size_t(m.named[name])].text : inflect(s, m.named[name], how, m);
            if (w.isEmpty()) return {};
            out += w;
        } else if (how.startsWith(u'~')) {
            Sentence lone(1);
            lone[0].set(name, m_lexicon);
            Sentence with = s;
            with.push_back(lone[0]);
            const QString w = inflect(with, int(with.size()) - 1, how, m);
            if (w.isEmpty()) return {};
            out += w;
        } else {
            return {};
        }
    }
    return out;
}

void Rules::scan(const Sentence &s, const std::vector<Pattern> &patterns, const std::function<void(const Pattern &, const Match &)> &found) const
{
    for (const Pattern &p : patterns)
        for (int i = 0; i < int(s.size()); ++i) {
            Match m;
            // Un premier élément négatif peut tomber avant le début de la phrase.
            const bool before = i == 0 && p.items[0].lookaround() && match(s, p, 1, 0, m);
            if ((before || match(s, p, 0, i, m)) && m.last > m.first)
                found(p, m);
        }
}

std::vector<std::pair<int, int>> Rules::correct(const QString &text) const
{
    std::vector<std::pair<int, int>> zones;
    if (m_exceptions.empty())
        return zones;
    for (Sentence &s : tokenize(text, m_lexicon, m_language)) {
        m_parser.parse(s);
        scan(s, m_exceptions, [&](const Pattern &, const Match &m) {
            const Token &last = s[size_t(m.last - 1)];
            zones.push_back({s[size_t(m.first)].start, last.start + int(last.text.size())});
        });
    }
    return zones;
}

std::vector<Finding> Rules::check(const QString &text, QStringList *names) const
{
    std::vector<std::pair<Finding, QString>> all;
    const auto overlaps = [&](int start, int end) {
        return std::any_of(all.begin(), all.end(), [&](const auto &o) { return start < o.first.start + o.first.length && o.first.start < end; });
    };
    const bool curly = text.contains(QChar(0x2019)) && !text.contains(u'\'');
    const auto add = [&](int start, int length, QStringList corrections, const QString &category, const QString &explanation, const QString &id) {
        Finding f;
        f.start = start;
        f.length = length;
        f.error = text.mid(start, length);
        for (QString &c : corrections) {
            if (f.error[0].isUpper() && !c.isEmpty()) c[0] = c[0].toUpper();
            if (curly) c.replace(u'\'', QChar(0x2019));
        }
        corrections.removeAll(QString());
        if (corrections.isEmpty() || corrections[0] == QString(f.error).replace(u"' "_s, u"'"_s) || overlaps(start, start + length))
            return;
        f.correction = corrections.takeFirst();
        f.alternatives = corrections;
        f.category = category;
        f.explanation = explanation;
        f.confidence = 1;
        all.push_back({f, id});
    };
    for (auto it = m_anyPhrase.globalMatch(text); it.hasNext();) {
        const auto m = it.next();
        const QString key = m.captured().toLower().replace(QChar(0x2019), u'\'').replace(QChar(0xa0), u' ').simplified();
        if (const auto p = m_phrases.find(key); p != m_phrases.end())
            add(int(m.capturedStart()), int(m.capturedLength()), p->corrections, p->category, p->explanation, key);
    }
    if (m_patterns.empty() && m_phrases.isEmpty())
        return {};
    for (Sentence &s : tokenize(text, m_lexicon, m_language)) {
        m_parser.parse(s);
        scan(s, m_patterns, [&](const Pattern &p, const Match &m) {
            QStringList corrections;
            for (const QString &c : p.corrections)
                corrections << fill(c, s, m);
            if (corrections[0].isEmpty())
                return;
            const int start = s[size_t(m.first)].start, end = s[size_t(m.last - 1)].start + int(s[size_t(m.last - 1)].text.size());
            add(start, end - start, corrections, p.category, p.explanation, p.id);
        });
    }
    std::sort(all.begin(), all.end(), [](const auto &a, const auto &b) { return a.first.start < b.first.start; });
    std::vector<Finding> out;
    for (auto &[f, id] : all) {
        out.push_back(std::move(f));
        if (names) *names << id;
    }
    return out;
}

std::vector<Finding> Rules::checkThen(const QString &text, const std::function<std::vector<Finding>(const QString &)> &second) const
{
    std::vector<Finding> found = check(text);
    const auto rest = [&](const QString &t) { // ce que voit le correcteur, hors des tournures justes
        std::vector<Finding> list = second(t);
        if (!list.empty())
            for (const auto &[start, end] : correct(t))
                std::erase_if(list, [&](const Finding &f) { return f.start < end && start < f.start + f.length; });
        return list;
    };
    return afterEdits(text, std::move(found), rest);
}

std::vector<Finding> Rules::afterEdits(const QString &text, std::vector<Finding> found,
                                       const std::function<std::vector<Finding>(const QString &)> &rest)
{
    if (found.empty())
        return rest(text);
    QString repaired;
    struct Piece { int start, end, shift; }; // endroit réparé, et décalage de ce qui le suit
    std::vector<Piece> pieces;
    int done = 0;
    for (const Finding &f : found) {
        repaired += QStringView(text).mid(done, f.start - done);
        const int start = int(repaired.size());
        repaired += f.correction;
        done = f.start + f.length;
        pieces.push_back({start, int(repaired.size()), done - int(repaired.size())});
    }
    repaired += QStringView(text).mid(done);
    for (Finding &f : rest(repaired)) {
        int shift = 0;
        bool touches = false;
        for (const Piece &p : pieces) {
            touches |= f.start < p.end && p.start < f.start + f.length;
            if (f.start >= p.end) shift = p.shift;
        }
        if (touches)
            continue; // la règle a le dernier mot
        f.start += shift;
        found.push_back(std::move(f));
    }
    std::sort(found.begin(), found.end(), [](const Finding &a, const Finding &b) { return a.start < b.start; });
    return found;
}

} // namespace Moteur
