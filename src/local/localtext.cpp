// SPDX-License-Identifier: GPL-3.0-or-later
#include "localtext.h"
#include "language.h"
#include <QRegularExpression>
#include <QSet>

using namespace Qt::StringLiterals;

namespace LocalText {

// Certains courriels passent à la ligne vers 72 caractères, au milieu d'une phrase.
QString unwrapped(const QString &text)
{
    QString out = text;
    qsizetype begin = 0;
    for (qsizetype end; (end = text.indexOf(u'\n', begin)) >= 0 && end + 1 < text.size(); begin = end + 1) {
        const qsizetype stop = end > begin && text[end - 1] == u'\r' ? end - 1 : end;
        const qsizetype length = stop - begin;
        if (length >= 50 && length <= 120 && text[end + 1].isLower() && !QStringView(u".!?…:;").contains(text[stop - 1]) && text[begin] != u'>') {
            if (stop != end) out[stop] = u'\u200B';
            out[end] = text[stop - 1].isSpace() ? u'\u200B' : u' ';
        }
    }
    // Garder un séparateur visible pour l'analyseur, sans faire varier les
    // positions ni laisser des mots techniques influer sur le choix de langue.
    const auto zones = Language::nonProse(text);
    for (qsizetype i = 0; i < zones.size(); ++i)
        if (zones.testBit(i)) out[i] = i == 0 || !zones.testBit(i - 1) ? u'\uFFFC' : u' ';
    return out;
}

namespace {
bool abbreviation(const QString &text, qsizetype dot)
{
    if (!dot || !text[dot - 1].isLetter()) return false;
    qsizetype start = dot - 1;
    while (start && text[start - 1].isLetter()) --start;
    if (dot - start == 1 && text[start].isUpper()) return true;
    static const QSet<QString> titles = {u"Mr"_s, u"Mrs"_s, u"Ms"_s, u"Dr"_s, u"Pr"_s, u"Prof"_s,
        u"Me"_s, u"MM"_s, u"Mme"_s, u"Mmes"_s, u"Mgr"_s, u"St"_s, u"Ste"_s, u"Mlle"_s};
    return titles.contains(text.mid(start, dot - start)) || (dot >= 3 && text[dot - 2] == u'.' && text[dot - 3].isLetter());
}

// Fin de phrase, guillemets fermants compris. Ne coupe pas les décimales, adresses ou titres.
void sentences(const QString &text, auto consume)
{
    static const QRegularExpression ends(uR"re([.!?…]+(?:[\p{Zs}]*[»”"’)\]])*(?=\s|$)|[\r\n\x{2028}\x{2029}]+)re"_s,
                                         QRegularExpression::UseUnicodePropertiesOption);
    qsizetype from = 0;
    for (auto it = ends.globalMatch(text); it.hasNext();) {
        const auto m = it.next();
        if (m.capturedView() == u"." && abbreviation(text, m.capturedStart())) continue;
        consume(from, m.capturedEnd());
        from = m.capturedEnd();
    }
    if (from != text.size()) consume(from, text.size());
}
} // namespace

QList<TextEdit::Chunk> chunks(const QString &text, qsizetype target)
{
    if (text.isEmpty()) return {};
    if (text.size() <= target) return {{0, text}};
    const QString flat = unwrapped(text);
    QList<TextEdit::Chunk> result;
    qsizetype start = 0;
    const auto cut = [&](qsizetype end) {
        if (end > start) result.append({start, text.mid(start, end - start)});
        start = end;
    };
    sentences(flat, [&](qsizetype from, qsizetype end) {
        if (end - start > target && from > start) cut(from);
        // Un collage dépourvu de ponctuation ne doit pas immobiliser la fenêtre.
        constexpr qsizetype limit = 12'000;
        while (end - start > limit) {
            qsizetype at = start + limit;
            while (at > start + limit / 2 && !flat[at - 1].isSpace()) --at;
            if (at == start + limit / 2) at = start + limit;
            if (flat[at].isLowSurrogate()) --at;
            cut(at);
        }
    });
    cut(text.size());
    return result;
}

QList<Passage> passages(const QString &text)
{
    QList<Passage> result;
    const auto add = [&](qsizetype from, qsizetype to, bool english) {
        if (from == to) return;
        if (!result.isEmpty() && result.back().english == english && result.back().start + result.back().length == from)
            result.back().length += to - from;
        else
            result.append({from, to - from, english});
    };
    // Éviter qu'une longue citation anglaise fasse basculer le reste de la phrase.
    static const QRegularExpression quotes(uR"re(«[^»\n]+»|“[^”\n]+”|"[^"\n]+")re"_s);
    sentences(text, [&](qsizetype from, qsizetype to) {
        const auto sentence = QStringView(text).sliced(from, to - from);
        if (sentence.trimmed().isEmpty() || sentence.trimmed() == u"\uFFFC") return;
        auto it = quotes.globalMatchView(sentence);
        if (!it.hasNext()) {
            add(from, to, Language::looksEnglish(sentence));
            return;
        }
        QString surrounding = sentence.toString();
        QList<Passage> quoted;
        while (it.hasNext()) {
            const auto m = it.next();
            if (Language::tally(m.capturedView()).words < 2) continue;
            quoted.append({m.capturedStart(), m.capturedLength(), Language::looksEnglish(m.capturedView())});
            std::fill(surrounding.begin() + m.capturedStart(), surrounding.begin() + m.capturedEnd(), u' ');
        }
        const bool english = Language::looksEnglish(surrounding);
        qsizetype offset = 0;
        for (const Passage &q : quoted) {
            if (q.english == english || (english && !Language::tally(sentence.sliced(q.start, q.length)).fr)) continue;
            add(from + offset, from + q.start, english);
            add(from + q.start, from + q.start + q.length, q.english);
            offset = q.start + q.length;
        }
        add(from + offset, to, english);
    });
    return result;
}

} // namespace LocalText
