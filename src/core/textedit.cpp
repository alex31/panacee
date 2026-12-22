// SPDX-License-Identifier: GPL-3.0-or-later
#include "textedit.h"
#include <QRegularExpression>
#include <QStringList>
#include <algorithm>
#include <vector>

namespace {

// Les modèles changent volontiers l'apostrophe ou l'espace insécable en
// recopiant. Chaque remplacement garde la longueur : les positions restent valables.
QString normalized(QString s)
{
    for (QChar &c : s) {
        switch (c.unicode()) {
        case 0x2019: case 0x02BC: c = u'\''; break;
        case 0x00A0: case 0x202F: case 0x2009: case u'\n': case u'\t': c = u' '; break;
        default: break;
        }
    }
    return s;
}

bool isWordChar(QChar c) { return c.isLetterOrNumber() || c.isMark(); }

bool onWordBoundaries(const QString &s, qsizetype pos, qsizetype len)
{
    if (pos > 0 && isWordChar(s[pos - 1]) && isWordChar(s[pos]))
        return false;
    const qsizetype end = pos + len;
    return !(end < s.size() && isWordChar(s[end - 1]) && isWordChar(s[end]));
}

bool overlapsAny(const QList<Issue> &used, qsizetype pos, qsizetype len)
{
    return std::any_of(used.begin(), used.end(), [&](const Issue &i) {
        return pos < i.end() && i.start < pos + len;
    });
}

QList<qsizetype> occurrences(const QString &text, const QString &error, const QList<Issue> &used,
                             qsizetype from, qsizetype to)
{
    QList<qsizetype> found;
    for (qsizetype p = text.indexOf(error, from); p >= 0 && p + error.size() <= to;
         p = text.indexOf(error, p + 1)) {
        if (onWordBoundaries(text, p, error.size()) && !overlapsAny(used, p, error.size()))
            found << p;
    }
    return found;
}

QStringList tokens(const QString &s)
{
    QStringList out;
    for (qsizetype i = 0; i < s.size();) {
        qsizetype j = i + 1;
        if (isWordChar(s[i]))
            while (j < s.size() && isWordChar(s[j])) ++j;
        else if (s[i].isSpace())
            while (j < s.size() && s[j].isSpace()) ++j;
        out << s.mid(i, j - i);
        i = j;
    }
    return out;
}

} // namespace

qsizetype TextEdit::locate(const QString &text, const QString &excerpt, const QString &error,
                           const QList<Issue> &used)
{
    if (error.isEmpty())
        return -1;
    const QString t = normalized(text), x = normalized(excerpt), e = normalized(error);
    if (!x.isEmpty()) {
        for (qsizetype p = t.indexOf(x); p >= 0; p = t.indexOf(x, p + 1)) {
            const auto found = occurrences(t, e, used, p, p + x.size());
            if (!found.isEmpty())
                return found.first();
        }
    }
    // Extrait mal recopié : on n'accepte l'erreur seule que si elle est sans ambiguïté.
    const auto found = occurrences(t, e, used, 0, t.size());
    return found.size() == 1 ? found.first() : -1;
}

namespace {

constexpr qsizetype kMaxCells = 4'000'000; // borne la mémoire du tableau de comparaison

QStringList lines(const QString &s)
{
    QStringList out;
    for (qsizetype i = 0; i < s.size();) {
        const qsizetype nl = s.indexOf(u'\n', i);
        const qsizetype j = nl < 0 ? s.size() : nl + 1;
        out << s.mid(i, j - i);
        i = j;
    }
    return out;
}

// Plus longue sous-suite commune entre deux suites de jetons.
QList<Issue> compare(const Issue &issue, const QStringList &a, const QStringList &b)
{
    qsizetype head = 0, tail = 0;
    const qsizetype shortest = std::min(a.size(), b.size());
    while (head < shortest && a[head] == b[head]) ++head;
    while (tail < shortest - head && a[a.size() - 1 - tail] == b[b.size() - 1 - tail]) ++tail;
    const qsizetype n = a.size() - tail, m = b.size() - tail;

    Issue current = issue;
    current.length = 0;
    current.error.clear();
    current.correction.clear();
    qsizetype pos = issue.start;
    for (qsizetype i = 0; i < head; ++i)
        pos += a[i].size();

    if ((n - head) * (m - head) > kMaxCells) { // trop gros : un seul bloc
        current.start = pos;
        current.error = a.mid(head, n - head).join(QString());
        current.correction = b.mid(head, m - head).join(QString());
        current.length = current.error.size();
        return {current};
    }
    std::vector<std::vector<int>> lcs(n - head + 1, std::vector<int>(m - head + 1, 0));
    for (qsizetype i = n - 1; i >= head; --i)
        for (qsizetype j = m - 1; j >= head; --j)
            lcs[i - head][j - head] = a[i] == b[j]
                ? lcs[i - head + 1][j - head + 1] + 1
                : std::max(lcs[i - head + 1][j - head], lcs[i - head][j - head + 1]);

    QList<Issue> out;
    const Issue blank = current;
    bool open = false;
    const auto begin = [&] {
        if (open) return;
        current = blank;
        current.start = pos;
        open = true;
    };
    const auto flush = [&] {
        if (open) out << current;
        open = false;
    };
    for (qsizetype i = head, j = head; i < n || j < m;) {
        if (i < n && j < m && a[i] == b[j]) {
            flush();
            pos += a[i].size();
            ++i; ++j;
        } else if (i < n && (j == m || lcs[i - head + 1][j - head] >= lcs[i - head][j - head + 1])) {
            begin();
            current.error += a[i];
            current.length += a[i].size();
            pos += a[i].size();
            ++i;
        } else {
            begin();
            current.correction += b[j++];
        }
    }
    flush();
    return out;
}

} // namespace

QList<Issue> TextEdit::atomize(const Issue &issue)
{
    const QStringList a = tokens(issue.error), b = tokens(issue.correction);
    if (a.size() * b.size() <= kMaxCells)
        return compare(issue, a, b);
    // Long texte : on compare d'abord les lignes, puis les mots des lignes modifiées.
    QList<Issue> out;
    const QStringList la = lines(issue.error), lb = lines(issue.correction);
    if (la.size() == lb.size()) { // cas courant d'une correction : ligne à ligne
        Issue line = issue;
        for (qsizetype i = 0; i < la.size(); ++i) {
            line.length = la[i].size();
            if (la[i] != lb[i])
                out += compare(line, tokens(la[i]), tokens(lb[i]));
            line.start += line.length;
        }
        return out;
    }
    for (const Issue &block : compare(issue, la, lb))
        out += compare(block, tokens(block.error), tokens(block.correction));
    return out;
}

Issue TextEdit::shrink(Issue i)
{
    // Ne coupe jamais entre une lettre et son accent, ni au milieu d'un emoji.
    const auto splits = [](const QString &s, qsizetype at) {
        return at < s.size() && (s[at].isLowSurrogate() || s[at].isMark());
    };
    const qsizetype shortest = std::min(i.error.size(), i.correction.size());
    qsizetype head = 0;
    while (head < shortest && i.error[head] == i.correction[head]) ++head;
    while (head > 0 && (splits(i.error, head) || splits(i.correction, head))) --head;
    qsizetype tail = 0;
    while (tail < shortest - head && i.error[i.error.size() - 1 - tail] == i.correction[i.correction.size() - 1 - tail]) ++tail;
    while (tail > 0 && (splits(i.error, i.error.size() - tail) || splits(i.correction, i.correction.size() - tail))) --tail;
    i.start += head;
    i.error = i.error.mid(head, i.error.size() - head - tail);
    i.correction = i.correction.mid(head, i.correction.size() - head - tail);
    i.length = i.error.size();
    return i;
}

QString TextEdit::apply(const QString &text, QList<Issue> issues, qsizetype from, qsizetype to)
{
    std::stable_sort(issues.begin(), issues.end(),
                     [](const Issue &l, const Issue &r) { return l.start < r.start; });
    QString out;
    qsizetype pos = from;
    for (const Issue &i : std::as_const(issues)) {
        if (i.start < pos || i.end() > to)
            continue;
        out += text.mid(pos, i.start - pos) + i.correction;
        pos = i.end();
    }
    return out + text.mid(pos, to - pos);
}

QString TextEdit::apply(const QString &text, const QList<Issue> &issues)
{
    return apply(text, issues, 0, text.size());
}

QString TextEdit::keepApostrophes(const QString &original, QString produced)
{
    const QChar curly(0x2019);
    return original.contains(curly) ? produced : produced.replace(curly, u'\'');
}

QList<TextEdit::Chunk> TextEdit::split(const QString &text, qsizetype maxLength)
{
    // Du meilleur point de coupe au moins bon. Un simple saut de ligne vient tard :
    // dans un courriel, il tombe souvent au milieu d'une phrase.
    static const QRegularExpression separators[] = {
        QRegularExpression(QStringLiteral("\\n\\s*\\n")),
        QRegularExpression(QStringLiteral("[.!?…][»\"')]?\\s+")),
        QRegularExpression(QStringLiteral("\\n")),
        QRegularExpression(QStringLiteral("\\s+")),
    };
    QList<Chunk> out;
    qsizetype pos = 0;
    while (text.size() - pos > maxLength) {
        const QString window = text.mid(pos, maxLength);
        qsizetype cut = 0;
        for (const auto &separator : separators) {
            for (auto it = separator.globalMatch(window); it.hasNext();)
                cut = it.next().capturedEnd();
            if (cut > maxLength / 3)
                break;
        }
        if (cut == 0)
            cut = maxLength;
        out << Chunk{pos, text.mid(pos, cut)};
        pos += cut;
    }
    if (pos < text.size())
        out << Chunk{pos, text.mid(pos)};
    return out;
}
