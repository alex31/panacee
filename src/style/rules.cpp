// SPDX-License-Identifier: GPL-3.0-or-later
#include "rules.h"
#include <QHash>
#include <QSet>
#include <algorithm>
#include <bit>

using namespace Qt::StringLiterals;
using namespace Moteur;

namespace Style {

namespace {

enum { kNum = 100, kInf, kPpas, kAny };

const QHash<QString, int> kClasses = {{u"nom"_s, Noun}, {u"adj"_s, Adj}, {u"adv"_s, Adv}, {u"det"_s, Det}, {u"pron"_s, Pron},
                                      {u"num"_s, kNum}, {u"inf"_s, kInf}, {u"ppas"_s, kPpas}, {u"mot"_s, kAny}};
const QHash<QString, QString> kShort = {{u"DE"_s, u"de|d'|du|des"_s}, {u"LE"_s, u"le|la|l'|les"_s}, {u"UN"_s, u"un|une"_s}, {u"QUE"_s, u"que|qu'"_s}};

const Lexicon &lexicon() { return resources().lexicon; }

// Coupe sur « | », sauf à l'intérieur de <...>.
QStringList alternatives(const QString &s)
{
    QStringList out(1);
    int depth = 0;
    for (QChar c : s) {
        depth += c == u'<' ? 1 : c == u'>' ? -1 : 0;
        if (c == u'|' && !depth)
            out << QString();
        else
            out.last() += c;
    }
    return out;
}

bool isWord(const Token &t) { return !t.text.isEmpty() && (t.text[0].isLetterOrNumber() || t.text[0] == u'-'); }

bool isNumber(const Token &t)
{
    static const QSet<std::string> names = {"deux", "trois", "quatre", "cinq", "six", "sept", "huit", "neuf", "dix", "onze", "douze", "treize",
        "quatorze", "quinze", "seize", "vingt", "trente", "quarante", "cinquante", "soixante", "cent", "mille"};
    return (!t.text.isEmpty() && t.text[0].isDigit()) || names.contains(t.lower);
}

bool startsWithVowel(const QString &w)
{
    static const QStringList aspirated = {u"haï"_s, u"hai"_s, u"hal"_s, u"han"_s, u"har"_s, u"hau"_s, u"haut"_s, u"heur"_s, u"hér"_s, u"hiss"_s, u"hon"_s,
                                          u"hors"_s, u"huit"_s, u"hurl"_s, u"hach"_s, u"hât"_s, u"onz"_s, u"oui"_s, u"yao"_s, u"yo"_s};
    static const QStringList mute = {u"harmon"_s, u"honor"_s, u"honn"_s, u"haltér"_s, u"hérit"_s};
    const QString l = w.toLower();
    const auto begins = [&](const QStringList &list) { return std::any_of(list.begin(), list.end(), [&](const QString &p) { return l.startsWith(p); }); };
    if (l.isEmpty() || (begins(aspirated) && !begins(mute)))
        return false;
    return u"aàâeéèêëiîïoôuùûüœæh"_s.contains(l[0]) || l == u"y";
}

bool endsWithApostrophe(const QString &w) { return w.endsWith(u'\'') || w.endsWith(QChar(0x2019)); }

} // namespace

std::optional<QString> join(const QStringList &words)
{
    static const QSet<QString> elided = {u"de"_s, u"que"_s, u"ne"_s, u"se"_s, u"me"_s, u"te"_s, u"je"_s, u"le"_s, u"la"_s, u"jusque"_s, u"lorsque"_s, u"puisque"_s, u"quoique"_s};
    static const QHash<QString, QString> full = {{u"d'"_s, u"de"_s}, {u"qu'"_s, u"que"_s}, {u"n'"_s, u"ne"_s}, {u"s'"_s, u"se"_s}, {u"m'"_s, u"me"_s},
                                                 {u"t'"_s, u"te"_s}, {u"j'"_s, u"je"_s}, {u"jusqu'"_s, u"jusque"_s}, {u"lorsqu'"_s, u"lorsque"_s}, {u"puisqu'"_s, u"puisque"_s}};
    QString out;
    for (qsizetype i = 0; i < words.size(); ++i) {
        QString w = words[i];
        const QString next = i + 1 < words.size() ? words[i + 1] : QString();
        if (!next.isEmpty() && next[0].isLetter()) {
            const bool vowel = startsWithVowel(next);
            const QString plain = w.toLower().replace(QChar(0x2019), u'\'');
            // Le dernier mot d'une tournure peut être « bien que ».
            const qsizetype cut = plain.lastIndexOf(u' ') + 1;
            const QString last = plain.sliced(cut);
            if (vowel && elided.contains(last)) {
                w = w.chopped(1) + u'\'';
            } else if (!vowel && endsWithApostrophe(w)) {
                const auto it = full.constFind(last);
                if (it == full.cend())
                    return {};
                const bool upper = w[cut].isUpper();
                w = w.left(cut) + it.value();
                if (upper) w[cut] = w[cut].toUpper();
            }
        }
        if (!out.isEmpty() && !endsWithApostrophe(out) && !w.startsWith(u'-'))
            out += u' ';
        out += w;
    }
    return out;
}

Element RuleSet::element(QString source, const QHash<QString, QString> &groups)
{
    Element e;
    if (source.startsWith(u'?')) e.optional = true, source.remove(0, 1);
    if (source.startsWith(u'!')) e.forbidden = true, source.remove(0, 1);
    if (source.startsWith(u'!')) e.distant = true, source.remove(0, 1);
    if (source == u"*") {
        e.gap = true;
        return e;
    }
    for (QString a : alternatives(source)) {
        if (kShort.contains(a)) a = kShort[a];
        if (a.startsWith(u'@')) {
            if (!groups.contains(a.sliced(1))) m_errors << a;
            a = groups.value(a.sliced(1));
        }
        if (a.startsWith(u'<') && a.endsWith(u'>')) {
            for (const QString &l : a.sliced(1, a.size() - 2).split(u'|'))
                e.lemmas.push_back(l.toStdString());
        } else if (a.startsWith(u'{') && a.endsWith(u'}')) {
            const auto it = kClasses.constFind(a.sliced(1, a.size() - 2));
            if (it == kClasses.cend()) m_errors << a;
            else e.classes.push_back(it.value());
        } else {
            for (const QString &w : a.split(u'|'))
                e.words.push_back(w.toStdString());
        }
    }
    return e;
}

RuleSet::RuleSet(const QString &table)
{
    QHash<QString, QString> groups;
    const Lexicon &lex = lexicon();
    const int model = lex.find("parler");
    for (const QString &line : tableLines(table)) {
        if (line.startsWith(u'@') && line.contains(u" = "_s)) {
            groups[line.sliced(1, line.indexOf(u" = "_s) - 1)] = line.sliced(line.indexOf(u" = "_s) + 3).trimmed();
            continue;
        }
        Rule r;
        r.columns = line.split(u'\t');
        if (r.columns.size() < 3) {
            m_errors << line;
            continue;
        }
        for (const QString &part : r.columns[0].split(u' ', Qt::SkipEmptyParts)) {
            Element e = element(part, groups);
            (e.forbidden && r.elements.empty() ? r.before : r.elements).push_back(std::move(e));
        }
        r.why = r.columns.last();
        QString good = r.columns[1];
        if (good.startsWith(u'=')) r.choice = true, good.remove(0, 1);
        if (good != u"-") r.replacements = good.split(u'|');
        if (r.elements.empty() || r.elements[0].optional || r.elements[0].gap || !r.elements[0].classes.empty()) {
            m_errors << line;
            continue;
        }
        const int id = int(m_rules.size());
        for (const std::string &w : r.elements[0].words) m_byWord[w].push_back(id);
        for (const std::string &l : r.elements[0].lemmas) m_byLemma[l].push_back(id);
        for (const Element &e : r.elements)
            for (const std::string &l : e.lemmas)
                if (lex.size() && lex.find(l) < 0 && l.ends_with("er") && model >= 0) {
                    const auto [first, last] = lex.lemmaForms(lex.begin(model)->lemma);
                    for (const int *f = first; f != last; ++f)
                        if (const std::string_view t = lex.text(*f); t.starts_with("parl"))
                            m_invented[l.substr(0, l.size() - 2) + std::string(t.substr(4))] = {l, *f};
                }
        m_rules.push_back(std::move(r));
    }
}

std::pair<std::string, int> RuleSet::invented(const std::string &word) const
{
    const auto it = m_invented.find(word);
    return it == m_invented.end() ? std::pair(std::string(), -1) : it->second;
}

bool RuleSet::fits(const Element &e, const Sentence &s, int i) const
{
    if (i < 0 || i >= int(s.size()))
        return false;
    const Token &t = s[size_t(i)];
    if (std::find(e.words.begin(), e.words.end(), t.lower) != e.words.end())
        return true;
    const Lexicon &lex = lexicon();
    if (!e.lemmas.empty()) {
        if (t.form >= 0)
            for (const Analysis *a = lex.begin(t.form); a != lex.end(t.form); ++a)
                if (std::find(e.lemmas.begin(), e.lemmas.end(), lex.lemma(a->lemma)) != e.lemmas.end())
                    return true;
        if (const auto [lemma, form] = invented(t.lower); form >= 0 && std::find(e.lemmas.begin(), e.lemmas.end(), lemma) != e.lemmas.end())
            return true;
    }
    for (int c : e.classes) {
        if (c == kAny ? isWord(t) : c == kNum ? isNumber(t) : false)
            return true;
        if (c < kNum && resources().is(t.form, Pos(c)))
            return true;
        if ((c == kInf || c == kPpas) && t.form >= 0)
            for (const Analysis *a = lex.begin(t.form); a != lex.end(t.form); ++a)
                if (a->modes & (c == kInf ? Inf : PastPart))
                    return true;
    }
    return false;
}

bool RuleSet::match(const Rule &r, const Sentence &s, size_t k, int i, std::vector<int> &captured, int &end) const
{
    if (k == r.elements.size()) {
        end = i;
        return true;
    }
    const Element &e = r.elements[k];
    if (e.forbidden)
        return !fits(e, s, i) && match(r, s, k + 1, i, captured, end);
    if (e.gap) {
        captured[k] = -1;
        for (int j = i; j <= i + 4 && j <= int(s.size()); ++j) {
            if (match(r, s, k + 1, j, captured, end))
                return true;
            if (j == int(s.size()) || !isWord(s[size_t(j)]))
                return false;
        }
        return false;
    }
    if (fits(e, s, i)) {
        captured[k] = i;
        if (match(r, s, k + 1, i + 1, captured, end))
            return true;
    }
    captured[k] = -1;
    return e.optional && match(r, s, k + 1, i, captured, end);
}

std::vector<Match> RuleSet::find(const Sentence &s) const
{
    std::vector<Match> out;
    const Lexicon &lex = lexicon();
    std::vector<int> tried;
    for (int i = 0; i < int(s.size()); ++i) {
        const Token &t = s[size_t(i)];
        tried.clear();
        const auto attempt = [&](const auto &index, const std::string &key) {
            const auto it = index.find(key);
            if (it != index.end())
                tried.insert(tried.end(), it->second.begin(), it->second.end());
        };
        attempt(m_byWord, t.lower);
        if (t.form >= 0)
            for (const Analysis *a = lex.begin(t.form); a != lex.end(t.form); ++a)
                attempt(m_byLemma, std::string(lex.lemma(a->lemma)));
        if (const auto [lemma, form] = invented(t.lower); form >= 0)
            attempt(m_byLemma, lemma);
        std::sort(tried.begin(), tried.end());
        tried.erase(std::unique(tried.begin(), tried.end()), tried.end());
        for (int id : tried) {
            const Rule &r = m_rules[size_t(id)];
            if (std::any_of(r.before.begin(), r.before.end(), [&](const Element &e) {
                    for (int d = 1; d <= (e.distant ? 5 : 1); ++d)
                        if (fits(e, s, i - d)) return true;
                    return false;
                }))
                continue;
            Match m{&r, i, i, std::vector<int>(r.elements.size(), -1)};
            if (match(r, s, 0, i, m.captured, m.to))
                out.push_back(std::move(m));
        }
    }
    return out;
}

QString RuleSet::inflect(const Sentence &s, int k, const Element &element, const QString &target) const
{
    const Lexicon &lex = lexicon();
    const Token &t = s[size_t(k)];
    const int goal = lex.find(target.toStdString());
    if (goal < 0)
        return {};
    // Analyses du mot écrit, réduites à ce que l'analyseur a retenu.
    std::vector<Analysis> from;
    const auto [lemma, form] = invented(t.lower);
    const int source = t.form >= 0 ? t.form : form;
    if (source < 0)
        return {};
    const QString tag = resources().parses && t.form >= 0 ? resources().parser.tags().value(t.tag) : QString();
    const uint16_t wanted = tag.endsWith(u"-Part") ? PastPart : tag.endsWith(u"-Inf") ? Inf : tag.endsWith(u"-PPres") ? PresPart
        : tag == u"VERB" || tag == u"AUX" ? Finite : 0;
    for (const Analysis *a = lex.begin(source); a != lex.end(source); ++a) {
        if (t.form >= 0 && !element.lemmas.empty() && std::find(element.lemmas.begin(), element.lemmas.end(), lex.lemma(a->lemma)) == element.lemmas.end())
            continue;
        if (!wanted || (a->modes & wanted) || a->pos != Verb)
            from.push_back(*a);
    }
    // « Paul supporte » : le sujet dit laquelle des personnes possibles est la bonne.
    if (wanted == Finite) {
        uint8_t person = 0;
        for (const Token &x : s) {
            if (x.head != k || !resources().parser.labels()[x.label].contains(u"subj"))
                continue;
            const std::string &w = x.lower;
            person = w == "je" || w == "j'" ? 1 : w == "tu" ? 2 : w == "nous" ? 8 : w == "vous" ? 16 : 4 | 32;
        }
        for (Analysis &a : from) {
            if (!person || !a.persons)
                continue;
            a.modes = a.persons & person ? uint16_t(a.modes & ~Imper) : uint16_t(0);
            a.persons &= person;
        }
    }
    if (from.empty())
        from.assign(lex.begin(source), lex.end(source));
    int best = -1, bestScore = 0;
    for (const Analysis *g = lex.begin(goal); g != lex.end(goal); ++g) {
        if (lex.lemma(g->lemma) != target.toStdString())
            continue;
        const auto [first, last] = lex.lemmaForms(g->lemma);
        for (const int *f = first; f != last; ++f) {
            int score = 0;
            for (const Analysis &a : from) {
                int covered = 0;
                for (const Analysis *b = lex.begin(*f); b != lex.end(*f); ++b) {
                    if (b->lemma != g->lemma)
                        continue;
                    int here = 0;
                    if (a.pos == Verb && b->pos == Verb && (a.modes & b->modes)) {
                        const bool nominal = a.modes & b->modes & PastPart;
                        const auto common = nominal ? std::popcount(uint8_t(a.gn & b->gn)) : std::popcount(uint8_t(a.persons & b->persons));
                        if (nominal ? common >= 2 : (common || !a.persons))
                            here = 20 * std::popcount(uint16_t(a.modes & b->modes)) + common + (a.modes & b->modes & Pres ? 3 : 0);
                    } else if ((a.pos != Verb || (a.modes & PastPart)) && (b->pos != Verb || (b->modes & PastPart))) {
                        const bool gender = (a.gn & b->gn & 3) || !(a.gn & 3) || !(b->gn & 3), number = (a.gn & b->gn & 12) || !(a.gn & 12);
                        here = gender && number ? 10 + std::popcount(uint8_t(a.gn & b->gn)) : 0;
                    }
                    covered = std::max(covered, here);
                }
                score += covered;
            }
            score = score * 10 + (score ? lex.form(*f).frequency : 0);
            if (score > bestScore)
                best = *f, bestScore = score;
        }
    }
    return best < 0 ? QString() : QString::fromUtf8(lex.text(best).data());
}

} // namespace Style
