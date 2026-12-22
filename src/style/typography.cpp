// SPDX-License-Identifier: GPL-3.0-or-later
#include "resources.h"
#include "style.h"
#include "textedit.h"
#include "zones.h"
#include <QRegularExpression>
#include <algorithm>

using namespace Qt::StringLiterals;

namespace Style {

namespace {

constexpr QChar kNbsp(0x00A0), kThin(0x202F), kCurly(0x2019), kEllipsis(0x2026);

bool isBlank(QChar c) { return c == u' ' || c == kNbsp || c == kThin || c == QChar(0x2009); }
bool isHard(QChar c) { return c == kNbsp || c == kThin || c == QChar(0x2009); }
bool oneOf(QChar c, QStringView set) { return set.contains(c); }

class Typesetter {
public:
    Typesetter(const QString &text, const Typography &options)
        : t(text), n(text.size()), m_options(options), m_zones(protectedZones(text)), m_taken(text.size()) {}

    QList<Issue> run()
    {
        quotes();
        numbers();
        capitals();
        ellipses();
        dashes();
        punctuation();
        spaces();
        apostrophes();
        return result();
    }

private:
    enum Family { Visible, NonBreaking, Apostrophe, Ellipsis, FamilyCount };

    QChar at(qsizetype i) const { return i >= 0 && i < n ? t[i] : QChar(u'\n'); }
    bool isProtected(qsizetype i) const { return i >= 0 && i < n && m_zones.testBit(i); }
    static bool isEnd(QChar c) { return c == u'\n' || c == u'\r' || c == u'\t'; }

    void add(qsizetype from, qsizetype to, const QString &correction, const QString &why, Family family = Visible)
    {
        if (from >= to || t.sliced(from, to - from) == correction)
            return;
        for (qsizetype i = from; i < to; ++i)
            if (m_taken.testBit(i) || m_zones.testBit(i))
                return;
        m_taken.fill(true, from, to);
        m_found[family] << Issue{from, to - from, t.sliced(from, to - from), correction, u"typographie"_s, why};
    }

    struct Mark { qsizetype from, to; bool opening; QString good; Family family; };

    void quotes()
    {
        const QString flow = unwrapped(t);
        for (qsizetype start = 0; start < n;) {
            qsizetype end = flow.indexOf(u'\n', start);
            if (end < 0) end = n;
            quotesIn(flow, start, end);
            start = end + 1;
        }
    }

    // Guillemets d'un paragraphe : au moindre doute sur les paires, on n'y touche pas.
    void quotesIn(const QString &flow, qsizetype start, qsizetype end)
    {
        QList<Mark> marks;
        struct Open { QChar kind; qsizetype mark; };
        QList<Open> stack;
        QList<std::pair<qsizetype, qsizetype>> pairs;
        for (qsizetype i = start; i < end; ++i) {
            QChar c = flow[i];
            if (!oneOf(c, u"\"«»“”<>") || isProtected(i))
                continue;
            qsizetype last = i;
            if (c == u'<' || c == u'>') { // << mot >>
                if (at(i + 1) != c)
                    continue;
                last = i + 1;
                if (at(last + 1) == c || i == start)
                    return;
                c = c == u'<' ? QChar(u'«') : QChar(u'»');
            }
            const bool typed = flow[i] == u'"' || last > i;
            const QChar before = i > start ? flow[i - 1] : QChar(u'\n'), after = last + 1 < end ? flow[last + 1] : QChar(u'\n');
            const bool open = !stack.isEmpty();
            if (c == u'"') {
                const bool pending = open && stack.last().kind == u'"';
                if (before.isDigit() && (!pending || (i >= 2 && oneOf(at(i - 2), u"'’′")) || (i >= 3 && oneOf(at(i - 3), u"'’′"))))
                    continue; // pouces ou secondes
                const bool left = before.isSpace() || oneOf(before, u"([«“'’-–—/") , right = after.isSpace() || oneOf(after, u".,;:!?…)]»”-–—/*");
                bool opening;
                if (left && !after.isSpace())
                    opening = !(pending && right && !before.isSpace());
                else if (!before.isSpace() && (right || pending))
                    opening = false;
                else if (before.isSpace() && after.isSpace())
                    opening = !pending;
                else
                    return;
                if (opening) {
                    if (open && stack.last().kind != u'«' && stack.last().kind != u'"')
                        return;
                    if (stack.size() > 1)
                        return;
                    stack << Open{c, marks.size()};
                } else {
                    if (!open || (stack.last().kind == u'“'))
                        return;
                    pairs << std::pair(stack.last().mark, marks.size());
                    stack.removeLast();
                }
                const bool inner = !stack.isEmpty() && !(opening && stack.size() == 1);
                qsizetype from = i, to = i + 1;
                if (opening)
                    while (to < end && isBlank(t[to])) ++to;
                else
                    while (from > start && isBlank(t[from - 1])) --from;
                marks << Mark{from, to, opening, inner ? (opening ? u"“"_s : u"”"_s) : opening ? u"«"_s + kNbsp : kNbsp + u"»"_s, Visible};
                continue;
            }
            const bool opening = c == u'«' || c == u'“';
            if (opening) {
                stack << Open{c, marks.size()};
            } else {
                if (!open)
                    return;
                const QChar kind = stack.last().kind;
                if (kind != u'"' && kind != (c == u'»' ? u'«' : u'“'))
                    return;
                pairs << std::pair(stack.last().mark, marks.size());
                stack.removeLast();
            }
            if (c == u'“' || c == u'”') {
                marks << Mark{i, i + 1, opening, QString(c), Visible};
                continue;
            }
            qsizetype from = i, to = last + 1;
            if (opening)
                while (to < end && isBlank(t[to])) ++to;
            else
                while (from > start && isBlank(t[from - 1])) --from;
            const qsizetype blanks = to - from - (last + 1 - i);
            const QChar blank = opening ? at(last + 1) : at(i - 1);
            const bool fine = !typed && blanks == 1 && isHard(blank);
            marks << Mark{from, to, opening, fine ? t.sliced(from, to - from) : opening ? u"«"_s + kNbsp : kNbsp + u"»"_s,
                          !typed && blanks == 1 ? NonBreaking : Visible};
        }
        if (!stack.isEmpty())
            return;
        for (const auto &[a, b] : std::as_const(pairs)) {
            const Mark &l = marks[a], &r = marks[b];
            if (l.to >= r.from) // guillemets vides
                continue;
            const QString inside = t.sliced(l.to, r.from - l.to);
            const bool changesQuotes = l.good[0] != t[l.from];
            const QString why = !changesQuotes ? u"Une espace insécable sépare les guillemets français de leur contenu."_s
                : l.good == u"“" ? u"Une citation dans une citation prend les guillemets “ ”."_s
                                 : u"En français, les guillemets s'écrivent « », avec une espace insécable à l'intérieur."_s;
            // Une expression courte : une seule correction pour les deux guillemets.
            if (l.family == Visible && r.family == Visible && inside.size() <= 40 && inside.size() > 0 && inside.count(u' ') <= 3
                && std::all_of(inside.begin(), inside.end(), [](QChar c) { return c.isLetterOrNumber() || c == u' ' || c == u'-' || c == kCurly; })) {
                add(l.from, r.to, l.good + inside + r.good, why);
            } else {
                add(l.from, l.to, l.good, why, l.family);
                add(r.from, r.to, r.good, why, r.family);
            }
        }
    }

    void punctuation()
    {
        static const QString before = u"Une espace insécable précède « %1 » en français."_s;
        for (qsizetype i = 0; i < n; ++i) {
            const QChar c = t[i];
            if (!oneOf(c, u";:!?,.") || isProtected(i))
                continue;
            qsizetype end = i + 1;
            if (c == u'!' || c == u'?')
                while (end < n && oneOf(t[end], u"!?")) ++end;
            qsizetype from = i;
            while (from > 0 && isBlank(t[from - 1])) --from;
            const QChar prev = at(from - 1), next = at(end);
            const QString mark = t.sliced(i, end - i);
            const bool gap = from < i;
            if (isEnd(prev) || (isProtected(from - 1) && !gap)) {
                i = end - 1;
                continue;
            }
            const bool nextLetter = next.isLetter();
            if (c == u',' || c == u'.') {
                const bool alone = at(i - 1) != u'.' && next != u'.';
                const bool solid = prev.isLetterOrNumber() || oneOf(prev, u"»)”\"%€");
                if (gap && alone && solid && (isBlank(next) || isEnd(next) || (c == u',' && nextLetter))) {
                    add(from, end, mark + (nextLetter ? u" "_s : QString()), c == u',' ? u"Pas d'espace avant une virgule."_s : u"Pas d'espace avant un point."_s);
                } else if (!gap && alone && nextLetter && prev.isLetter()) {
                    if (c == u',' ? missingAfterComma(i) : missingAfterStop(i))
                        add(i, end, mark + u' ', c == u',' ? u"Il manque une espace après la virgule."_s : u"Il manque une espace après le point."_s);
                }
            } else if (!oneOf(prev, u"([{«“'’`¿¡;:!?…./\\-*_|=") || (gap && oneOf(prev, u"!?…."))) {
                const QChar good = c == u':' ? kNbsp : kThin;
                const bool stop = isBlank(next) || isEnd(next) || oneOf(next, u"»)]\"”’'*_") || next == u'…' || next == u'.' || next == u',';
                const bool glued = (c == u'!' || c == u'?') && next.isUpper() && wordBefore(from) >= 2;
                if ((stop && !(c == u':' && oneOf(next, u")]"))) || glued) {
                    const QString right = glued ? u" "_s : QString();
                    if (!gap && c != u':' && prev.isDigit() && (at(end + 1) == u'=' || t.sliced(from - 1, 1) == next))
                        ; // factorielle
                    else if (!gap)
                        add(i, end, good + mark + right, before.arg(mark));
                    else if (i - from > 1 || glued)
                        add(from, end, (i - from == 1 && isHard(t[from]) ? t[from] : good) + mark + right, glued ? u"Il manque une espace après « %1 »."_s.arg(mark) : u"Une seule espace, insécable, précède « %1 »."_s.arg(mark));
                    else if (!isHard(t[from]))
                        add(from, end, good + mark, before.arg(mark) + u" Le signe ne risque plus de se retrouver seul en début de ligne."_s, NonBreaking);
                }
            }
            i = end - 1;
        }
    }

    qsizetype wordBefore(qsizetype end) const
    {
        qsizetype k = end;
        while (k > 0 && t[k - 1].isLetter()) --k;
        return end - k;
    }
    qsizetype wordAfter(qsizetype start) const
    {
        qsizetype k = start;
        while (k < n && t[k].isLetter()) ++k;
        return k - start;
    }
    bool missingAfterComma(qsizetype i) const
    {
        const qsizetype a = wordBefore(i), b = wordAfter(i + 1);
        if (a < 2 || b < 2 || !known(i - a, a) || !known(i + 1, b))
            return false;
        // « rouge,vert,bleu » : des données, pas une phrase.
        qsizetype from = i, to = i, tight = 0, loose = 0;
        while (from > 0 && t[from - 1] != u'\n') --from;
        while (to < n && t[to] != u'\n') ++to;
        for (qsizetype k = from; k + 1 < to; ++k)
            if (t[k] == u',') ++(t[k + 1].isSpace() ? loose : tight);
        return tight <= 2 || loose >= tight;
    }
    bool missingAfterStop(qsizetype i) const
    {
        const qsizetype a = wordBefore(i), b = wordAfter(i + 1);
        if (a == 1 && t[i - 1] == u'M' && !at(i - 2).isLetterOrNumber() && at(i - 2) != u'.')
            return b >= 3 && t[i + 1].isUpper() && t[i + 2].isLower(); // M.Dupont
        return a >= 3 && t[i - 1].isLower() && t[i - 2].isLower() && t[i + 1].isUpper() && (b == 1 || t[i + 2].isLower())
            && known(i - a, a) && known(i + 1, b) && at(i + 1 + b) != u'.';
    }
    bool known(qsizetype from, qsizetype length) const { return resources().form(QStringView(t).sliced(from, length)) >= 0; }

    void spaces()
    {
        // Espaces répétées, sauf dans ce qui ressemble à un tableau ou à un dessin.
        for (qsizetype i = 0; i < n; ++i) {
            if (!isBlank(t[i]))
                continue;
            qsizetype end = i;
            bool hard = false;
            while (end < n && isBlank(t[end])) hard |= isHard(t[end++]);
            const QChar prev = at(i - 1), next = at(end);
            if (end - i >= 2 && end - i <= 3 && !isEnd(prev) && !isEnd(next) && !oneOf(prev, u"-*•|·") && next != u'|' && !aligned(i))
                add(i, end, hard ? QString(kNbsp) : u" "_s, u"Une seule espace suffit."_s);
            else if (end - i == 1 && !isEnd(prev) && !isEnd(next)) {
                if (oneOf(prev, u"([") && next.isLetterOrNumber() && !oneOf(at(i - 2), u":;-") && closes(end, prev))
                    add(i - 1, end, QString(prev), u"Pas d'espace après une parenthèse ouvrante."_s);
                else if (oneOf(next, u")]") && (prev.isLetterOrNumber() || prev == u'.') && opens(i, next))
                    add(i, end + 1, QString(next), u"Pas d'espace avant une parenthèse fermante."_s);
            }
            i = end - 1;
        }
        static const QRegularExpression elision(u"(?<![\\w'’-])((?:[cdjlmnst]|qu|jusqu|lorsqu|puisqu|quoiqu)['’])[ \\x{A0}\\x{202F}]+(?=[aeiouyhàâéèêëîïôûœæ]\\p{L})"_s,
                                                QRegularExpression::CaseInsensitiveOption | QRegularExpression::UseUnicodePropertiesOption);
        for (auto it = elision.globalMatch(t); it.hasNext();) {
            const auto m = it.next();
            QString good = m.captured(1);
            if (m_options.apostrophes == Habit::Always || (m_options.apostrophes == Habit::Auto && t.contains(kCurly)))
                good.replace(u'\'', kCurly);
            add(m.capturedStart(), m.capturedEnd(), good, u"Pas d'espace après une apostrophe."_s);
        }
    }
    bool aligned(qsizetype i) const
    {
        qsizetype from = i, runs = 0;
        while (from > 0 && t[from - 1] != u'\n') --from;
        for (qsizetype k = from; k < n && t[k] != u'\n'; ++k) {
            if (t[k] == u'\t' || t[k] == u'|')
                return true;
            if (t[k] == u' ' && at(k + 1) == u' ' && at(k + 2) == u' ' && at(k + 3) == u' ' && k > from && t[k - 1] != u' ')
                ++runs;
        }
        return runs > 0;
    }
    bool closes(qsizetype i, QChar bracket) const
    {
        const QChar good = bracket == u'(' ? u')' : u']';
        for (; i < n && t[i] != u'\n'; ++i)
            if (t[i] == good) return i > 0 && t[i - 1] != u'(' ;
        return false;
    }
    bool opens(qsizetype i, QChar bracket) const
    {
        const QChar good = bracket == u')' ? u'(' : u'[';
        for (; i >= 0 && t[i] != u'\n'; --i)
            if (t[i] == good) return t[i + 1] != bracket;
        return false;
    }

    void ellipses()
    {
        static const QRegularExpression etc(u"\\betc ?(\\.{2,}|\\.?…)"_s, QRegularExpression::CaseInsensitiveOption);
        for (auto it = etc.globalMatch(t); it.hasNext();) {
            const auto m = it.next();
            add(m.capturedStart(), m.capturedEnd(), t.sliced(m.capturedStart(), 3) + u'.', u"« etc. » prend un seul point : il signifie déjà que la liste continue."_s);
        }
        for (qsizetype i = 0; i < n; ++i) {
            if (t[i] != u'.')
                continue;
            qsizetype end = i;
            while (end < n && t[end] == u'.') ++end;
            const qsizetype size = end - i;
            const QChar prev = at(i - 1), next = at(end);
            if (size == 3)
                add(i, end, QString(kEllipsis), u"Les points de suspension forment un seul caractère : « … »."_s, Ellipsis);
            else if ((size == 4 || (size == 2 && prev.isLetter() && wordBefore(i) >= 2)) && !next.isLetterOrNumber() && next != u'/' && prev != u'/')
                add(i, end, QString(kEllipsis), u"Les points de suspension vont par trois."_s);
            i = end - 1;
        }
    }

    void dashes()
    {
        // Incises : « l'homme - un géant - entra ». Une seule paire, dans une phrase terminée.
        static const QRegularExpression sentence(u"[^.!?…\\n]+[.!?…]"_s), dash(u"(?<=[\\p{L}\\d»\")%,\\x{2019}]) (--?) (?=[\\p{L}«\"(])"_s);
        const QString flow = unwrapped(t);
        for (auto it = sentence.globalMatch(flow); it.hasNext();) {
            const auto s = it.next();
            if (!s.capturedView().contains(u" -"))
                continue;
            QList<qsizetype> single, twice;
            bool plain = true;
            for (auto d = dash.globalMatchView(s.capturedView()); d.hasNext();) {
                const auto m = d.next();
                const qsizetype i = s.capturedStart() + m.capturedStart(1);
                (m.capturedLength(1) == 2 ? twice : single) << i;
                // « Paris - Lyon », « Nom - Prénom » : pas une incise.
                plain &= at(i + 1 + m.capturedLength(1)).isLower() || oneOf(at(i + 1 + m.capturedLength(1)), u"«\"(");
            }
            const qsizetype words = s.capturedView().count(u' ');
            static const QString why = u"Une incise se place entre des tirets « – », plus longs que le trait d'union."_s;
            if (single.size() == 2 && twice.isEmpty() && plain && words >= 8 && flow.sliced(single[0], single[1] - single[0]).count(u' ') >= 3)
                for (qsizetype i : single) add(i, i + 1, u"–"_s, why);
            if (!twice.isEmpty() && twice.size() <= 2 && words >= 5)
                for (qsizetype i : twice) add(i, i + 2, u"–"_s, why);
        }
        // Dialogues : au moins deux répliques de suite, et un signe sûr que l'on parle.
        static const QRegularExpression block(u"(?:^[ \\t]*-{1,2} ?(?=[\\p{Lu}«…])[^\\n]*(?:\\n[ \\t]*)?\\n?){2,}"_s, QRegularExpression::MultilineOption);
        static const QRegularExpression spoken(
            u"[,!?…»] ?(?:dit|demanda|répondit|répliqua|cria|s'écria|murmura|fit|ajouta|reprit|déclara|lança|s'exclama|souffla|demande|répond|réplique|ajoute|lance|murmure|crie)"
            "(?:-t)?(?:-(?:il|elle|je)\\b| (?:le |la |l['’])?\\p{L}+[.,])"
            "|\\?[ »]*\\n\\s*-{1,2} ?(?:Oui|Non|Si|Ah|Oh|Bien sûr|D'accord|D’accord|Moi|Et toi|Et vous|Merci|Je|J'|J’|Tu|Mais|Peut-être|Pas)\\b"_s);
        static const QRegularExpression reply(u"^[ \\t]*(-{1,2} ?)(?=[\\p{Lu}«…])"_s, QRegularExpression::MultilineOption);
        if (!t.contains(u"\n-") && !t.contains(u"\n ") )
            return;
        for (auto it = block.globalMatch(t); it.hasNext();) {
            const auto b = it.next();
            if (!spoken.matchView(b.capturedView()).hasMatch())
                continue;
            for (auto r = reply.globalMatchView(b.capturedView()); r.hasNext();) {
                const auto m = r.next();
                add(b.capturedStart() + m.capturedStart(1), b.capturedStart() + m.capturedEnd(1), u"—"_s + kNbsp, u"Dans un dialogue, chaque réplique commence par un tiret « — »."_s);
            }
        }
    }

    void numbers()
    {
        static const QRegularExpression ordinal(
            u"(?<![\\w.,/-])(?:(1)(i?[eè]re?|er|[iI]er)(s?)|((?!1[^\\d])\\d+|[IVXLC]+)(?:i?[èeé]me|è)(s?))(?![\\w])"_s, QRegularExpression::UseUnicodePropertiesOption);
        for (auto it = ordinal.globalMatch(t); it.hasNext();) {
            const auto m = it.next();
            QString good;
            if (m.capturedLength(1)) {
                const QString e = m.captured(2);
                if (e == u"er" || e == u"e")
                    continue;
                good = e == u"ier" || e == u"Ier" ? u"1er"_s : u"1re"_s;
                good += m.captured(3);
            } else {
                if (m.captured(4) == u"C" || m.captured(4) == u"L" || m.captured(4) == u"CC") // « Cème », « Lè » : douteux
                    continue;
                good = m.captured(4) + u'e' + m.captured(5);
            }
            add(m.capturedStart(), m.capturedEnd(), good, u"Les ordinaux s'abrègent 1er, 1re, 2e, 3e, sans « ème » ni « ère »."_s);
        }
        static const QRegularExpression number(u"\\bn ?([°º])([ \\x{A0}\\x{202F}]*)(?=\\d)"_s, QRegularExpression::CaseInsensitiveOption);
        for (auto it = number.globalMatch(t); it.hasNext();) {
            const auto m = it.next();
            const bool visible = m.capturedLength(2) != 1 || m.captured(1) == u"º" || m.capturedLength() != 3;
            if (!visible && isHard(m.captured(2)[0]))
                continue;
            add(m.capturedStart(), m.capturedEnd(), t.sliced(m.capturedStart(), 1) + u'°' + kNbsp,
                u"« n° » est suivi d'une espace insécable."_s, visible ? Visible : NonBreaking);
        }
        // Milliers : seulement devant un nom qui se compte, car 75011 peut être un code postal.
        static const QString counted =
            u"(?:€|\\$|%|(?:euros?|dollars?|francs?|habitants?|personnes|km|kg|hectares|ha|tonnes|exemplaires|fois|morts|soldats|hommes|femmes|"
            "enfants|élèves|étudiants|emplois|salariés|entreprises|mots|pages|voix|spectateurs|visiteurs|mètres|kilomètres|litres|kWh|MW|ans|années|"
            "livres|places|logements|signatures|participants|membres|clients|utilisateurs|lecteurs|abonnés|étoiles|espèces|milliards|millions)\\b)"_s;
        static const QRegularExpression thousands(u"(?<![\\w.,/:#°+-])(\\d{2,3})(\\d{3})(\\d{3})?(?=[ \\x{A0}\\x{202F}]?"_s + counted + u")"_s, QRegularExpression::UseUnicodePropertiesOption);
        static const QRegularExpression dotted(u"(?<![\\w.,/:#°+-])(\\d{1,3})\\.000(\\.000)?(?=[ \\x{A0}\\x{202F}]"_s + counted + u")"_s, QRegularExpression::UseUnicodePropertiesOption);
        static const QRegularExpression groups(u"(?<![\\w.,/:#°+-]|\\d )\\d{1,3}(?: \\d{3})+(?![\\w]| \\d)"_s, QRegularExpression::UseUnicodePropertiesOption);
        for (auto it = thousands.globalMatch(t); it.hasNext();) {
            const auto m = it.next();
            add(m.capturedStart(), m.capturedEnd(), m.captured(1) + kThin + m.captured(2) + (m.capturedLength(3) ? kThin + m.captured(3) : QString()),
                u"Les grands nombres s'écrivent par tranches de trois chiffres, séparées d'une espace insécable."_s);
        }
        for (auto it = dotted.globalMatch(t); it.hasNext();) {
            const auto m = it.next();
            add(m.capturedStart(), m.capturedEnd(), m.captured().replace(u'.', kThin), u"En français, une espace insécable, et non un point, sépare les milliers."_s);
        }
        for (auto it = groups.globalMatch(t); it.hasNext();) {
            const auto m = it.next();
            add(m.capturedStart(), m.capturedEnd(), m.captured().replace(u' ', kThin), u"Une espace insécable empêche le nombre d'être coupé en fin de ligne."_s, NonBreaking);
        }
        static const QRegularExpression unit(
            u"(?:(?<![\\w.,/-])|(?<=\\s[-+]))\\d+(?:[.,]\\d+)?( ?)(%|€|°C|(?:km|cm|mm|kg|mg|ha|kWh|MWh|kW|MW|GW|dB|Mo|Go|Ko|To|kHz|MHz|GHz|km/h)(?![\\w/²³-]))(?!\\p{L})"_s,
            QRegularExpression::UseUnicodePropertiesOption);
        for (auto it = unit.globalMatch(t); it.hasNext();) {
            const auto m = it.next();
            const qsizetype from = m.capturedStart(1);
            const QString u = m.captured(2);
            if (m.capturedLength(1) && !(u == u"%" || u == u"€"))
                continue;
            add(from, m.capturedEnd(), kNbsp + u, u"Une espace insécable sépare un nombre de son unité ou de son symbole."_s, m.capturedLength(1) ? NonBreaking : Visible);
        }
    }

    void capitals()
    {
        const Resources &r = resources();
        static const QRegularExpression word(u"(?<![\\w'’.-])E\\p{Ll}{2,}(?![\\w-])"_s, QRegularExpression::UseUnicodePropertiesOption);
        if (r.lexicon.size())
            for (auto it = word.globalMatch(t); it.hasNext();) {
                const auto m = it.next();
                const QString w = m.captured();
                if (r.form(w) >= 0)
                    continue;
                // Au milieu d'une phrase, une majuscule annonce un nom propre, sauf pour l'État ou l'Église ;
                // devant une autre majuscule aussi (« Equitable Life »).
                static const QRegularExpression institution(u"^E(?:tats?|glises?|coles?|mirats?|quateur)$"_s);
                qsizetype k = m.capturedStart();
                while (k > 0 && (isBlank(t[k - 1]) || oneOf(t[k - 1], u"\"«—–-"))) --k;
                const bool first = k == 0 || oneOf(t[k - 1], u".!?…:\n");
                if (!institution.match(w).hasMatch() && (!first || (at(m.capturedEnd() + 1).isUpper() && !known(m.capturedEnd() + 1, wordAfter(m.capturedEnd() + 1)))))
                    continue;
                for (QChar accent : {u'É', u'Ê', u'È'}) {
                    const QString good = accent + w.sliced(1);
                    const int f = r.form(good);
                    if (f < 0 || r.lexicon.form(f).frequency < 4 || r.isName(f))
                        continue;
                    add(m.capturedStart(), m.capturedEnd(), good, u"Les majuscules gardent leur accent."_s);
                    break;
                }
            }
        // « A » en tête de phrase, devant une suite qui exclut le verbe avoir.
        static const QRegularExpression a = [] {
            QStringList all;
            for (QString line : tableLines(u"a_accentue"_s))
                all << QRegularExpression::escape(line).replace(u"\\*"_s, u"\\p{L}*['’]?"_s).replace(u"\\'"_s, u"['’]"_s).replace(u"\\ "_s, u"[ \\x{A0}]"_s);
            return QRegularExpression(u"(?:^|[.!?…«:] |\\n)[ \\t]*(A)(?= (?:"_s + all.join(u'|') + u")(?:(?<=['’])|(?!\\w)))"_s,
                                      QRegularExpression::MultilineOption | QRegularExpression::UseUnicodePropertiesOption);
        }();
        for (auto it = a.globalMatch(t); it.hasNext();) {
            const auto m = it.next();
            add(m.capturedStart(1), m.capturedEnd(1), u"À"_s, u"La préposition « À » garde son accent en majuscule."_s);
        }
    }

    void apostrophes()
    {
        for (qsizetype i = t.indexOf(u'\''); i >= 0; i = t.indexOf(u'\'', i + 1))
            if (at(i - 1).isLetter() && at(i + 1).isLetter())
                add(i, i + 1, QString(kCurly), u"L'apostrophe typographique est courbe : « ’ »."_s, Apostrophe);
    }

    QList<Issue> result()
    {
        QList<Issue> out = m_found[Visible];
        // On compte ce que le texte contiendra une fois corrigé, pour qu'un second passage décide pareil.
        const QString after = TextEdit::apply(t, out);
        qsizetype hard = 0;
        for (QChar c : after) hard += isHard(c);
        const QList<Issue> &spaces = m_found[NonBreaking], &marks = m_found[Apostrophe], &dots = m_found[Ellipsis];

        const auto settle = [&](const QList<Issue> &found, Habit habit, bool follows, bool silent, const QString &summary) {
            if (found.isEmpty() || habit == Habit::Never)
                return;
            if (habit == Habit::Always || follows) {
                out += found;
            } else if (!silent) {
                Issue one = found.first();
                one.correction = one.error; // une remarque, pour que « tout corriger » ne change pas un seul endroit sur cent
                one.explanation = summary.arg(found.size());
                out << one;
            }
        };
        const int few = m_options.few;
        settle(spaces, m_options.nonBreaking, spaces.size() <= few || hard >= spaces.size(), false,
               u"%1 espaces ordinaires devraient être insécables (avant « ; : ! ? », dans les guillemets, dans les nombres)."_s);
        const qsizetype curly = after.count(kCurly);
        settle(marks, m_options.apostrophes, curly >= marks.size() && marks.size() <= 4 * few, curly == 0,
               u"Le texte mélange les apostrophes droites (%1) et courbes."_s);
        const qsizetype real = after.count(kEllipsis);
        settle(dots, m_options.ellipsis, dots.size() <= few || real >= dots.size(), false,
               u"%1 fois trois points à la suite, au lieu du caractère « … »."_s);
        std::sort(out.begin(), out.end(), [](const Issue &a, const Issue &b) { return a.start < b.start; });
        return out;
    }

    const QString &t;
    const qsizetype n;
    const Typography m_options;
    QBitArray m_zones, m_taken;
    QList<Issue> m_found[FamilyCount];
};

} // namespace

QList<Issue> typography(const QString &text, const Typography &options)
{
    return Typesetter(text, options).run();
}

} // namespace Style
