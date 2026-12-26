// SPDX-License-Identifier: GPL-3.0-or-later
#include "language.h"
#include <QFile>
#include <QRegularExpression>
#include <QSet>
#include <algorithm>

using namespace Qt::StringLiterals;

static QByteArray languageWeights()
{
    Q_INIT_RESOURCE(languages);
    QFile file(u":/langues/trigrammes"_s);
    return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
}

namespace Language {

// Les mots fonctionnels discriminent aussi les phrases contenant des noms inconnus.
Tally tally(QStringView segment)
{
    static const QSet<QString> english = {
        u"the"_s, u"and"_s, u"of"_s, u"to"_s, u"is"_s, u"was"_s, u"were"_s, u"with"_s, u"for"_s, u"that"_s, u"this"_s,
        u"you"_s, u"we"_s, u"he"_s, u"she"_s, u"they"_s, u"have"_s, u"has"_s, u"not"_s, u"it"_s, u"my"_s, u"your"_s,
        u"i"_s, u"will"_s, u"would"_s, u"from"_s, u"what"_s, u"how"_s, u"who"_s, u"why"_s, u"be"_s, u"been"_s, u"do"_s,
        u"does"_s, u"don"_s, u"can"_s, u"hello"_s, u"thanks"_s, u"thank"_s, u"please"_s, u"its"_s, u"re"_s, u"ve"_s, u"ll"_s, u"yes"_s,
        u"in"_s, u"are"_s, u"at"_s, u"by"_s, u"an"_s, u"his"_s, u"her"_s, u"their"_s, u"our"_s, u"there"_s, u"all"_s,
        u"no"_s, u"good"_s, u"just"_s, u"like"_s, u"love"_s, u"those"_s, u"these"_s, u"could"_s, u"should"_s, u"may"_s, u"must"_s, u"when"_s,
        u"where"_s, u"which"_s, u"did"_s, u"had"_s, u"am"_s, u"doesn"_s, u"isn"_s, u"aren"_s, u"didn"_s, u"him"_s, u"them"_s,
        u"about"_s, u"into"_s, u"if"_s, u"some"_s, u"other"_s, u"after"_s, u"than"_s, u"but"_s, u"then"_s, u"cheers"_s, u"okay"_s, u"yours"_s, u"dear"_s};
    static const QSet<QString> french = {
        u"le"_s, u"la"_s, u"les"_s, u"l"_s, u"un"_s, u"une"_s, u"des"_s, u"du"_s, u"de"_s, u"d"_s, u"et"_s, u"est"_s,
        u"sont"_s, u"je"_s, u"j"_s, u"tu"_s, u"il"_s, u"ils"_s, u"elle"_s, u"elles"_s, u"nous"_s, u"vous"_s, u"que"_s,
        u"qu"_s, u"qui"_s, u"pas"_s, u"ne"_s, u"n"_s, u"en"_s, u"dans"_s, u"pour"_s, u"ce"_s, u"c"_s, u"au"_s, u"aux"_s,
        u"sur"_s, u"à"_s, u"ça"_s, u"mon"_s, u"ton"_s, u"son"_s, u"sa"_s, u"ses"_s, u"mais"_s, u"par"_s, u"avec"_s,
        u"se"_s, u"y"_s, u"où"_s, u"très"_s, u"plus"_s, u"cette"_s, u"ont"_s, u"votre"_s, u"notre"_s, u"leur"_s, u"leurs"_s, u"mes"_s, u"ces"_s, u"cet"_s, u"ou"_s,
        u"était"_s, u"faire"_s, u"peut"_s, u"fait"_s, u"être"_s, u"avait"_s, u"tout"_s, u"comme"_s};
    Tally t;
    for (qsizetype i = 0; i < segment.size();) {
        if (!segment[i].isLetter()) {
            ++i;
            continue;
        }
        qsizetype j = i;
        while (j < segment.size() && segment[j].isLetter()) ++j;
        ++t.words;
        if (j - i <= 6) {
            const QString w = segment.mid(i, j - i).toString().toLower();
            t.en += english.contains(w);
            t.fr += french.contains(w);
        }
        i = j;
    }
    return t;
}

// Les courriels courts n'ont parfois aucun mot fonctionnel (« Birds fly. »).
// Un poids par trigramme de lettres, tiré des lots d'entraînement UD. Une
// borne par mot empêche un nom propre isolé de décider pour toute la phrase.
static int letterScore(QStringView text)
{
    static const QByteArray weights = languageWeights();
    if (weights.size() != 27 * 27 * 27) return 0;
    int total = 0, current = 0, a = 0, b = 0;
    for (qsizetype i = 0; i <= text.size(); ++i) {
        const auto c = i == text.size() ? 0 : text[i].toLower().unicode();
        const int letter = c >= 'a' && c <= 'z' ? c - 'a' + 1 : 0;
        if (b && (a || letter))
            current += static_cast<unsigned char>(weights[(a * 27 + b) * 27 + letter]) - 128;
        if (!letter) {
            total += std::clamp(current, -240, 240);
            current = a = b = 0;
        } else {
            a = b;
            b = letter;
        }
    }
    return total;
}

bool looksEnglish(QStringView segment)
{
    const Tally t = tally(segment);
    if (t.en >= 2 && t.en > t.fr) return true;
    if (t.fr >= 2 && t.fr > t.en) return false;
    if (t.en == 1 && t.fr == 0 && t.words >= 2 && t.words <= 6) return true;
    if (t.words == 0) return false;
    if (t.words == 1 && t.en && !t.fr) return true;
    // Un indice est exprimé en 24es de logarithme du rapport de fréquences.
    return letterScore(segment) + 72 * (t.en - t.fr) > (t.words == 1 ? 210 : 144);
}

QBitArray nonProse(const QString &text)
{
    QBitArray zones(text.size());
    const auto protect = [&](qsizetype from, qsizetype to) {
        if (to > from) zones.fill(true, from, to);
    };
    // Quantificateurs possessifs et regards en arrière : le temps reste linéaire sur un texte sans espaces.
    static const QRegularExpression fixed(
        u"```.*?(?:```|\\z)|`[^`\\n]+`"                                            // code
        "|\\b(?:https?|ftps?|file|mailto|tel|git|ssh)://?\\S+|\\bwww\\.\\S+"       // adresses
        "|(?<![\\w.+-])[\\w.+-]++@[\\w-]+\\.[\\w.-]+"
        "|(?<![\\w@#])[@#][\\w-]+"
        "|(?<![\\w.-])[\\w-]++(?:\\.[\\w-]++)*?\\.(?:com|fr|org|net|eu|io|be|ch|ca|info|gouv|html?|php|txt|pdf|docx?|xlsx?|pptx?|odt|ods|csv|json|xml"
        "|ya?ml|ini|conf|cfg|log|md|py|js|ts|c|cpp|h|hpp|java|rs|go|sh|bat|exe|dll|so|zip|tar|gz|xz|deb|rpm|png|jpe?g|gif|svg|webp|mp[34]|avi|mkv|wav|ogg|css|sql"
        "|qml|cmake)(?![\\w])(?:[/?:][^\\s,;]*[\\w/])?"                              // domaines et fichiers
        "|(?<![\\w./~])(?:~|\\.{1,2})?/[\\w.@~+-]+(?:/[\\w.@~+-]*)*"               // chemins
        "|(?<!\\w)[A-Za-z]:\\\\\\S*|\\\\\\\\\\w\\S*"
        "|\\bv?\\d+(?:\\.\\d+){2,}[\\w-]*"                                         // versions
        "|&#?\\w{2,8};"                                                            // entités
        "|(?<![^\\s])(?:[:;=8xX][-'^o]?[)(\\]\\[DPpOo3/\\\\|*$]+|:'[()]|<3|\\^\\^|:[a-z0-9_+-]+:)(?![\\w])" // émoticônes
        "|(?<=[\\p{L}\\d.!?…])[:;]-?[)(DP](?=\\s|$)"
        "|(?<!\\w)\\w++(?:(?:::|->)\\w+(?:\\(\\))?|\\(\\);?)"_s,
        QRegularExpression::UseUnicodePropertiesOption | QRegularExpression::DotMatchesEverythingOption);
    for (auto it = fixed.globalMatch(text); it.hasNext();) {
        const auto m = it.next();
        qsizetype end = m.capturedEnd();
        // La ponctuation qui suit une adresse n'en fait pas partie.
        if (m.capturedView().contains(u"://") || m.capturedView().startsWith(u"www.") || m.capturedView().contains(u'@'))
            while (end > m.capturedStart() && QStringView(u".,;:!?)»”\"'").contains(text[end - 1])) --end;
        protect(m.capturedStart(), end);
    }
    // En-têtes de courriel, et lignes qui ressemblent à du code.
    static const QRegularExpression lines(
        u"(^[> ]*)(?:Re|RE|Ré|Fwd?|FWD?|Tr|TR|From|To|Cc|CC|Cci|Bcc|Subject|Sent|Date)[ \\x{A0}]?:"
        "|^[^\\n]*(?:[;{}]|\\)\\s*\\{)[ \\t]*$(?<=[{}]|\\);|\\d;|\\w\\];)"
        "|^(?:\\$|#!|//|#include|>>>) ?[^\\n]*$"
        "|^\\s*\"[\\w-]+\"\\s*:[^\\n]*$|^\\s*</?\\w[^\\n]*>\\s*$|^[^\\n]*(?:==|!=|&&|\\|\\||\\+=)[^\\n]*$"_s,
        QRegularExpression::MultilineOption);
    for (auto it = lines.globalMatch(text); it.hasNext();) {
        const auto m = it.next();
        if (m.hasCaptured(1) || Language::tally(m.capturedView()).fr < 4) // un paragraphe peut finir par « 2020); »
            protect(m.capturedStart(), m.capturedEnd());
    }
    return zones;
}

} // namespace Language
