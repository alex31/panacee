// SPDX-License-Identifier: GPL-3.0-or-later
#include "sentence.h"
#include <QRegularExpression>
#include <algorithm>
#include <mutex>

using namespace Qt::StringLiterals;

namespace Moteur {

void Token::set(const QString &t, const Lexicon &lexicon)
{
    text = t;
    lower = t.toLower().replace(QChar(0x2019), u'\'').toStdString();
    hash = hashOf(lower);
    form = lexicon.find(lower);
    if (form < 0) // « oeuvre » se tape sans ligature
        if (const size_t oe = lower.find("oe"); oe != std::string::npos)
            form = lexicon.find(lower.substr(0, oe) + "œ" + lower.substr(oe + 2));
}

std::vector<Sentence> tokenize(const QString &text, const Lexicon &lexicon, Lang language)
{
    static const QRegularExpression piece(
        u"(?:https?://|www\\.)\\S+|[\\w.+-]+@[\\w-]+\\.[\\w.-]+"           // adresses
        "|(?-i:MM|Mr|M|Dr|Me|Pr|Mgr|Ste?)\\.(?=\\s*\\p{Lu})"                // titres : « M. Durand » ne finit pas la phrase
        "|\\d+(?:[.,:\\x{202F}\\x{00A0}]\\d+)*"                             // nombres
        "|(?:aujourd|prud|quelqu(?=['’]une?\\b)|presqu(?=['’][iî]le))['’]\\p{L}+"
        "|(?:[cdjlmnst]|qu|jusqu|lorsqu|puisqu|quoiqu)['’]"                 // élisions
        "|\\p{L}[\\p{L}\\p{M}\\d]*(?:[-‑][\\p{L}\\p{M}\\d]+)*"              // mots
        "|\\.\\.\\.|\\S"_s,
        QRegularExpression::CaseInsensitiveOption | QRegularExpression::UseUnicodePropertiesOption);
    static const QRegularExpression english(
        uR"re((?:https?://|www\.)\S+|[\w.+-]+@[\w-]+\.[\w.-]+|(?-i:Mr|Mrs|Ms|Dr|Prof|St)\.(?=\s*\p{Lu})|(?:[A-Z]\.){2,}|\d+(?:[.,:]\d+)*|\p{L}[\p{L}\p{M}\d]*(?:[-‑'’][\p{L}\p{M}\d]+)*|\.\.\.|\S)re"_s,
        QRegularExpression::CaseInsensitiveOption | QRegularExpression::UseUnicodePropertiesOption);
    static const QRegularExpression clitic(
        u"((?:-t)?-(?:ils?|elles?|on)|-(?:je|tu|nous|vous|ce|moi|toi|lui|leur|les?|la|en|y))$"_s,
        QRegularExpression::CaseInsensitiveOption);

    std::vector<Sentence> out(1);
    const auto push = [&](const QString &t, qsizetype start) {
        Token k;
        k.set(t, lexicon);
        k.start = int(start);
        out.back().push_back(std::move(k));
    };
    qsizetype last = 0;
    bool closed = false; // la phrase est finie, sauf guillemet ou parenthèse fermante
    for (auto it = (language == Lang::English ? english : piece).globalMatch(text); it.hasNext();) {
        const auto m = it.next();
        QString w = m.captured();
        const qsizetype start = m.capturedStart();
        const QStringView gap = QStringView(text).mid(last, start - last);
        const bool closing = QStringView(u"»)]\"”").contains(w);
        const bool newLine = gap.contains(u'\n');
        if (!out.back().empty()
            && (newLine || (closed && !closing && !gap.isEmpty() && !w[0].isLower()) || out.back().size() > 250)) {
            out.emplace_back();
            closed = false;
        }
        last = m.capturedEnd();
        // Une puce ou un pictogramme avant le premier mot n'est pas le
        // prédicat de la phrase. Les positions des mots restent inchangées.
        const char32_t cp = w.size() >= 2 && w[0].isHighSurrogate() && w[1].isLowSurrogate()
            ? QChar::surrogateToUcs4(w[0], w[1]) : w[0].unicode();
        if (cp == 0x200B || (out.back().empty() && (QChar::category(cp) == QChar::Symbol_Other
            || cp == 0x2022 || cp == 0xFE0F || cp == 0x200D || (cp >= 0x1F3FB && cp <= 0x1F3FF)))) continue;
        const auto &words = out.back();
        const bool initial = w == u"." && !words.empty() && words.back().text.size() == 1 && words.back().text[0].isUpper()
            && (words.size() == 1 || words[words.size() - 2].text[0].isUpper()); // « Jean F. Durand »
        if (initial)
            closed = false;
        else if (w == u"." || w == u"!" || w == u"?" || w == u"…" || w == u"...")
            closed = true;
        else if (!closing)
            closed = false;
        if (language == Lang::English) {
            // Les morceaux gardent exactement leur orthographe et leur
            // position, y compris « wo|n't », « she'd|’ve » et « O’Neil|’s ».
            static const QRegularExpression contracted(uR"((?:n['’]t|['’](?:s|ll|re|ve|[dm]))$)"_s,
                                                        QRegularExpression::CaseInsensitiveOption);
            qsizetype end = w.size();
            if (w.compare(u"cannot", Qt::CaseInsensitive) == 0) {
                push(w.left(3), start);
                push(w.mid(3), start + 3);
            } else if (w.contains(u'\'') || w.contains(QChar(0x2019))) {
                std::vector<qsizetype> cuts;
                while (end > 2) {
                    const auto suffix = contracted.matchView(QStringView(w).left(end));
                    if (!suffix.hasMatch() || suffix.capturedStart() == 0) break;
                    cuts.push_back(end);
                    end = suffix.capturedStart();
                }
                push(w.left(end), start);
                for (auto k = cuts.rbegin(); k != cuts.rend(); ++k) {
                    push(w.mid(end, *k - end), start + end);
                    end = *k;
                }
            } else {
                push(w, start);
            }
            continue;
        }
        // « donne-t-il », mais pas « rendez-vous » s'il est au dictionnaire.
        std::vector<QString> tail;
        while (w.contains(u'-') && lexicon.find(w.toLower().toStdString()) < 0) {
            const auto c = clitic.match(w);
            if (!c.hasMatch() || c.capturedStart() == 0)
                break;
            tail.push_back(c.captured());
            w.chop(c.capturedLength());
        }
        push(w, start);
        qsizetype pos = start + w.size();
        for (auto t = tail.rbegin(); t != tail.rend(); ++t) {
            push(*t, pos);
            pos += t->size();
        }
    }
    if (out.back().empty())
        out.pop_back();
    return out;
}

Confusions::Confusions(const Lexicon &lexicon, Lang language) : m_lexicon(lexicon), m_cache(size_t(lexicon.size()))
{
    if (language == Lang::English) return;
    static const char *const groups[] = {
        "a à as", "et est es ait aie", "ou où", "ce se", "ces ses", "sa ça", "son sont", "on ont", "la là", "leur leurs",
        "quand quant", "peu peut peux", "mes mais met mets", "dont donc", "que dont", "ni nie", "si ci", "du dû due",
        "sur sûr sûre sûrs sûres", "tout tous toute toutes", "quel quels quelle quelles", "près prêt prête prêts prêtes",
        "sans sang", "cette cet ce ces", "auquel auxquels auxquelles", "duquel desquels desquelles",
        "lequel laquelle lesquels lesquelles", "fait fais faits", "voir voire", "fois foi", "quelque quelques",
        "même mêmes", "autre autres", "certain certains certaine certaines", "aucun aucune", "celui celle ceux celles",
        "c' s'", "pris prit prix", "mis mit", "dit dis dits", "eu eut eût", "fut fût", "vers vert verre",
    };
    std::vector<std::pair<int, int>> pairs;
    for (const char *g : groups) {
        std::vector<int> ids;
        for (const QByteArray &w : QByteArray(g).split(' '))
            if (const int f = lexicon.find(w.toStdString()); f >= 0)
                ids.push_back(f);
        for (int f : ids)
            pairs.push_back({f, int(m_groups.size())});
        m_groups.push_back(std::move(ids));
    }
    std::sort(pairs.begin(), pairs.end());
    for (const auto &[f, g] : pairs) {
        if (m_groupForms.empty() || m_groupForms.back() != f) {
            m_groupForms.push_back(f);
            m_groupsOf.emplace_back();
        }
        m_groupsOf.back().push_back(g);
    }
}

const std::vector<int> &Confusions::of(int form) const
{
    static std::mutex mutex;
    std::unique_lock lock(mutex, std::defer_lock);
    if (!m_ready)
        lock.lock();
    std::vector<int> &out = m_cache[size_t(form)];
    if (!out.empty())
        return out;
    out.push_back(form);
    const auto add = [&](int f) {
        if (std::find(out.begin(), out.end(), f) == out.end())
            out.push_back(f);
    };
    if (const auto it = std::lower_bound(m_groupForms.begin(), m_groupForms.end(), form);
        it != m_groupForms.end() && *it == form)
        for (int g : m_groupsOf[size_t(it - m_groupForms.begin())])
            for (int f : m_groups[size_t(g)])
                add(f);

    constexpr uint16_t living = Inf | PresPart | PastPart | Pres | Imperf | Fut | Cond | SubjPres | Imper;
    const uint32_t sound = m_lexicon.form(form).sound;
    for (const Analysis *a = m_lexicon.begin(form); a != m_lexicon.end(form); ++a) {
        if (a->pos == Name || a->pos == Prep || a->pos == Conj || a->pos == Adv || a->pos == OtherPos || a->pos == Pron)
            continue;
        const auto [first, last] = m_lexicon.lemmaForms(a->lemma);
        for (const int *f = first; f != last; ++f) {
            if (*f == form || m_lexicon.form(*f).frequency < 2)
                continue;
            for (const Analysis *b = m_lexicon.begin(*f); b != m_lexicon.end(*f); ++b) {
                if (b->lemma != a->lemma)
                    continue;
                const bool nominal = (a->pos == Adj || (a->pos == Verb && (a->modes & PastPart)))
                    && (b->pos == Adj || (b->pos == Verb && (b->modes & PastPart)));
                const bool same = a->pos == b->pos && a->pos != Verb;
                bool verbal = false;
                if (a->pos == Verb && b->pos == Verb && (b->modes & living)) {
                    const bool sameSound = m_lexicon.form(*f).sound == sound;
                    const bool samePerson = a->persons & b->persons;
                    const bool sameMode = (a->modes & b->modes & Finite);
                    verbal = sameSound || samePerson || sameMode
                        || ((a->modes & (Inf | PastPart)) && (b->modes & (Inf | PastPart)));
                }
                if (nominal || same || verbal) {
                    add(*f);
                    break;
                }
            }
        }
    }
    if (out.size() > 40)
        out.resize(40);
    return out;
}

void Confusions::prepare()
{
    for (int f = 0; f < m_lexicon.size(); ++f)
        of(f);
    m_ready = true;
}

double Confusions::weight(int right, int wrong) const
{
    if (right == wrong)
        return 0;
    const Form &r = m_lexicon.form(right), &w = m_lexicon.form(wrong);
    double base = r.sound && r.sound == w.sound ? 15 : 1; // on se trompe surtout sur ce qui ne s'entend pas
    for (const Analysis *a = m_lexicon.begin(right); a != m_lexicon.end(right); ++a)
        if (a->pos == Det)
            return base > 1 ? base : 0.3; // rarement « le table »
    // Fautes de mode : « il faut que tu vois », « si je serais », « vous devez remplissez ».
    if (base == 1)
        for (const Analysis *a = m_lexicon.begin(right); a != m_lexicon.end(right); ++a)
            for (const Analysis *b = m_lexicon.begin(wrong); b != m_lexicon.end(wrong); ++b) {
                if (a->pos != Verb || b->pos != Verb || a->lemma != b->lemma)
                    continue;
                const bool person = a->persons & b->persons;
                if (person && (((a->modes & SubjPres) && (b->modes & Pres)) || ((a->modes & Imperf) && (b->modes & Cond))))
                    base = 8;
                else if ((a->modes & Inf) && (b->modes & Pres) && (b->persons & 16))
                    base = 5;
            }
    // On oublie une marque muette bien plus souvent qu'on n'en ajoute une.
    if (m_lexicon.text(wrong).size() > m_lexicon.text(right).size() && base >= 15)
        base *= 0.4;
    return base * (w.frequency >= 4 ? 1.0 : 0.4);
}

} // namespace Moteur
