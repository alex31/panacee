// SPDX-License-Identifier: GPL-3.0-or-later
#include "words.h"
#include <QStringList>
#include <algorithm>

using namespace Qt::StringLiterals;

namespace Moteur {

void Words::load(QByteArray sorted, const QString &added)
{
    m_text = std::move(sorted);
    m_words.clear();
    const std::string_view all(m_text.constData(), size_t(m_text.size()));
    for (size_t from = 0; from < all.size();) {
        const size_t end = std::min(all.find('\n', from), all.size());
        if (end > from)
            m_words.push_back(all.substr(from, end - from));
        from = end + 1;
    }
    m_added.clear();
    for (const QString &line : added.split(u'\n'))
        for (const QString &w : line.section(u'#', 0, 0).toLower().split(u' ', Qt::SkipEmptyParts))
            m_added.push_back(w.toStdString());
    std::sort(m_added.begin(), m_added.end());
}

bool Words::listed(std::string_view word) const
{
    return std::binary_search(m_words.begin(), m_words.end(), word) || std::binary_search(m_added.begin(), m_added.end(), word, std::less<>());
}

bool Words::knows(const QString &word, const Lexicon &lexicon) const
{
    const QString w = word.toLower();
    if (listed(w.toStdString()))
        return true;
    // Les plus courts préfixes exigent un mot plus long : « biento » n'est pas « bi » + « ento ».
    static const QStringList prefixes = {u"anti"_s, u"auto"_s, u"cyber"_s, u"euro"_s, u"extra"_s, u"géo"_s, u"hydro"_s, u"hyper"_s, u"infra"_s, u"inter"_s, u"intra"_s, u"macro"_s,
        u"mega"_s, u"méga"_s, u"micro"_s, u"mini"_s, u"mono"_s, u"multi"_s, u"nano"_s, u"néo"_s, u"non-"_s, u"pluri"_s, u"poly"_s, u"post"_s, u"pseudo"_s, u"psycho"_s, u"radio"_s, u"semi-"_s,
        u"socio"_s, u"supra"_s, u"super"_s, u"télé"_s, u"thermo"_s, u"trans"_s, u"ultra"_s, u"éco"_s, u"électro"_s, u"ex-"_s, u"co"_s, u"co-"_s, u"bi"_s, u"tri"_s, u"pré"_s, u"pro-"_s};
    for (const QString &p : prefixes) {
        if (!w.startsWith(p))
            continue;
        QString base = w.mid(p.size());
        if (base.startsWith(u'-'))
            base.remove(0, 1);
        if (base.size() < (p.size() < 4 && !p.endsWith(u'-') ? 8 : 5))
            continue;
        const int f = lexicon.find(base.toStdString());
        if (f >= 0 && lexicon.form(f).frequency >= 3 && std::any_of(lexicon.begin(f), lexicon.end(f), [](const Analysis &a) { return a.pos == Noun || a.pos == Adj; }))
            return true;
    }
    return false;
}

} // namespace Moteur
