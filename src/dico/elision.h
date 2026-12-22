// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <QSet>
#include <QString>

// Le mot (en minuscules) impose-t-il l'élision ? « j'aime », « j'habite », mais « je hais ».
// Les verbes à h aspiré viennent des prononciations du Wiktionnaire.
inline bool elides(QStringView word)
{
    using namespace Qt::StringLiterals;
    static const QSet<QString> aspirated = {
        u"hacher"_s, u"hachurer"_s, u"haïr"_s, u"haler"_s, u"halener"_s, u"haleter"_s, u"hancher"_s, u"handicaper"_s, u"hannetonner"_s, u"hanter"_s,
        u"happer"_s, u"haranguer"_s, u"harasser"_s, u"harceler"_s, u"harder"_s, u"haricoter"_s, u"harnacher"_s, u"harpailler"_s, u"harper"_s,
        u"harponner"_s, u"hasarder"_s, u"haubaner"_s, u"hausser"_s, u"haver"_s, u"havir"_s, u"hennir"_s, u"hercher"_s, u"herscher"_s, u"herser"_s,
        u"heurter"_s, u"hiérarchiser"_s, u"hisser"_s, u"hocher"_s, u"hongrer"_s, u"hongroyer"_s, u"honnir"_s, u"hoqueter"_s, u"houblonner"_s,
        u"houer"_s, u"houpper"_s, u"hourder"_s, u"hourdir"_s, u"houspiller"_s, u"housser"_s, u"houssiner"_s, u"hucher"_s, u"huer"_s, u"hululer"_s,
        u"humer"_s, u"hurler"_s, u"hâbler"_s, u"hâler"_s, u"hâter"_s, u"héler"_s, u"hérisser"_s, u"hérissonner"_s, u"yodler"_s, u"yoyoter"_s};
    if (word.isEmpty())
        return false;
    if (word[0] == u'h')
        return !aspirated.contains(word.toString());
    if (word[0] == u'y')
        return word.size() == 1;
    return QStringView(u"aàâäeéèêëiîïoôöœuùûüæ").contains(word[0]);
}
