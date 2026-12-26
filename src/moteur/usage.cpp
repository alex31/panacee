// SPDX-License-Identifier: GPL-3.0-or-later
#include "usage.h"
#include <QCoreApplication>
#include <QDataStream>
#include <algorithm>
#include <cmath>
#include <unordered_set>

using namespace Qt::StringLiterals;

namespace Moteur {

Usage::Usage(const Lexicon &lexicon, Lang language) : m_lexicon(lexicon), m_language(language)
{
    static const QStringList english = {
        u"their|there|they're"_s, u"its|it's"_s, u"your|you're"_s, u"effect|affect"_s, u"effects|affects"_s,
        u"then|than"_s, u"to|too|two"_s, u"who's|whose"_s, u"lose|loose"_s, u"weather|whether"_s, u"passed|past"_s,
        u"accept|except"_s, u"advice|advise"_s, u"principal|principle"_s, u"breath|breathe"_s, u"quiet|quite"_s,
        u"complement|compliment"_s, u"site|sight|cite"_s, u"break|brake"_s, u"choose|chose"_s, u"through|threw"_s,
        u"were|we're|where"_s, u"allowed|aloud"_s, u"peace|piece"_s
    };
    static const QStringList french = {
        u"c'est|ses|ces|s'est"_s, u"qu'elle|quelle|quel"_s, u"qu'elles|quelles|quels"_s,
        u"qu'en|quand"_s, u"peut-être|peut être"_s, u"c'était|s'était"_s, u"ce sont|se sont"_s,
        u"c'est-à-dire|c'est à dire"_s, u"la plupart|la plus part"_s, u"de le|du"_s, u"de les|des"_s,
        u"à le|au"_s, u"à les|aux"_s, u"mes|mais|mets"_s, u"ça|sa"_s, u"sans|s'en|m'en"_s,
        u"tort|tord"_s, u"quelquefois|quelques fois"_s, u"d'avantage|davantage"_s,
        u"par ce que|parce que"_s, u"plutôt|plus tôt"_s, u"auparavant|au par avant"_s,
        u"bien sûr|bien sur"_s, u"en train|entrain"_s, u"aussitôt|aussi tôt"_s,
        u"sensé|censé"_s, u"voire|voir"_s
    };
    const auto &groups = language == Lang::English ? english : french;
    m_signature = hashOf(groups.join(u'\n').toStdString());
    for (const auto &group : groups) {
        const int id = int(m_groups.size());
        const auto variants = group.split(u'|');
        Q_ASSERT(variants.size() <= kChoices);
        m_groups.push_back({variants});
        for (int i = 0; i < variants.size(); ++i) {
            auto words = tokenize(variants[i], lexicon, language).front();
            m_index[words[0].hash].push_back({id, i, std::move(words)});
        }
    }
}

const Usage::Variant *Usage::match(const Sentence &s, int i) const
{
    const auto entries = m_index.find(s[i].hash);
    if (entries == m_index.end()) return nullptr;
    for (const auto &v : entries->second) {
        if (i + v.words.size() > s.size()) continue;
        bool same = true;
        for (int j = 0; j < int(v.words.size()) && same; ++j) {
            same = s[i + j].lower == v.words[j].lower;
            if (j) {
                const auto joined = [](const Token &a, const Token &b) { return a.start + a.text.size() == b.start; };
                same &= joined(s[i + j - 1], s[i + j]) == joined(v.words[j - 1], v.words[j]);
            }
        }
        if (same) return &v;
    }
    return nullptr;
}

Usage::Features Usage::features(const Sentence &s, int from, int to, int group) const
{
    const int n = int(s.size());
    const auto word = [&](int k) -> uint64_t { return k < 0 ? 1 : k >= n ? 2 : s[k].hash; };
    const auto morphology = [&](int k) -> uint64_t {
        if (k < 0 || k >= n) return 1;
        const auto &t = s[k];
        if (!t.text.front().isLetter()) return t.text.front().isDigit() ? 2 : 3;
        uint64_t mask = t.text.front().isUpper() ? 4 : 0;
        if (t.form >= 0)
            for (auto a = m_lexicon.begin(t.form); a != m_lexicon.end(t.form); ++a) {
                mask |= 8ull << a->pos;
                mask |= uint64_t(a->modes) << 16;
                if (a->pos == Noun) mask |= uint64_t(a->gn) << 32;
            }
        return mask;
    };
    const auto suffix = [&](int k) -> uint64_t {
        if (k < 0 || k >= n) return 0;
        const std::string_view w(s[k].lower);
        return hashOf(w.substr(w.size() > 3 ? w.size() - 3 : 0));
    };
    const auto l = word(from - 1), r = word(to), a = word(from - 2), b = word(to + 1);
    const auto x = morphology(from - 1), y = morphology(to), p = morphology(from - 2), q = morphology(to + 1);
    // La forme écrite n'entre dans aucun trait. Toutes les substitutions
    // d'une même famille produisent exactement le même vecteur.
    const std::array<uint64_t, kFeatures> raw = {0, l, r, a, b, mix(a, l), mix(l, r), mix(r, b), x, y, p, q,
        mix(x, y), mix(p, x), mix(y, q), mix(l, y), mix(x, r), mix(y, b), mix(a, x), suffix(from - 1), suffix(to), mix(l, b)};
    Features f;
    for (int i = 0; i < kFeatures; ++i)
        f[i] = uint32_t(mix(uint64_t(group * kFeatures + i), raw[i])) & (kRows - 1);
    return f;
}

Usage::Prediction Usage::predict(int group, const Features &features) const
{
    const int size = int(m_groups[group].variants.size());
    std::array<int, kChoices> totals{};
    for (auto id : features)
        for (int j = 0; j < size; ++j) totals[j] += m_weights[id][j];
    const int best = int(std::max_element(totals.begin(), totals.begin() + size) - totals.begin());
    float others = 0;
    for (int j = 0; j < size; ++j)
        if (j != best) others += std::exp(float(totals[j] - totals[best]) / kScale);
    return {best, -std::log(std::max(others, 1.e-20f))};
}

bool Usage::load(const QByteArray &bytes)
{
    QDataStream in(bytes);
    quint64 signature;
    in >> signature;
    if (in.status() != QDataStream::Ok || signature != m_signature) return false;
    for (auto &g : m_groups) in >> g.cutoff;
    m_weights.resize(kRows);
    constexpr int size = kRows * sizeof(Row);
    if (in.readRawData(reinterpret_cast<char *>(m_weights.data()), size) != size || !in.atEnd()) {
        m_weights.clear();
        return false;
    }
    return true;
}

// Une construction syntaxique très contrainte permet d'abaisser le seuil
// appris sur l'ensemble des emplois de la paire.
bool Usage::supported(const Sentence &s, int i, const Variant &v, int best, float margin) const
{
    const auto &variants = m_groups[v.group].variants;
    const auto &from = variants[v.choice], &to = variants[best];
    const int next = i + int(v.words.size());
    const auto has = [&](int k, auto predicate) {
        if (k < 0 || k >= int(s.size()) || s[k].form < 0) return false;
        return std::any_of(m_lexicon.begin(s[k].form), m_lexicon.end(s[k].form), predicate);
    };
    if (m_language == Lang::English) {
        if (!i) return false;
        const auto &before = s[i - 1].lower;
        if (from == u"loose" && to == u"lose" && margin >= 6)
            return before == "to" || before == "will" || before == "might" || before == "would" || before == "could"
                || before == "can" || before == "may" || before == "not" || before == "n't";
        if (from == u"passed" && to == u"past" && margin >= 4) {
            static const std::unordered_set<std::string_view> motion = {
                "walk", "drive", "move", "run", "ride", "fly", "march", "swim", "go", "sail", "hurry", "cycle"};
            return has(i - 1, [&](const Analysis &a) { return a.pos == Verb && motion.contains(m_lexicon.lemma(a.lemma)); });
        }
        return false;
    }
    if (from == u"quel" && to == u"qu'elle" && margin >= 3 && next + 1 < int(s.size()))
        return has(next, [](const Analysis &a) { return a.pos == Verb && (a.modes & SubjPres); })
            && (s[next + 1].lower == "d'" || !has(next + 1, [](const Analysis &a) { return a.pos == Det; }));
    if (from == u"c'est" && (to == u"ses" || to == u"ces"))
        return has(i - 1, [](const Analysis &a) { return a.pos == Verb && (a.modes & PastPart); })
            && has(next, [](const Analysis &a) { return a.pos == Noun && (a.gn & Plur); })
            && !has(next, [](const Analysis &a) { return a.pos == Noun && (a.gn & Sing); });
    return false;
}

bool Usage::plausible(const Sentence &s, int i, const Variant &v, int best) const
{
    const auto &variants = m_groups[v.group].variants;
    const auto &from = variants[v.choice], &to = variants[best];
    const int next = i + int(v.words.size());
    if (s[i].text.size() > 1 && s[i].text.isUpper()) return false;
    if (m_language == Lang::English) {
        // « Their » et « there » ont des emplois distincts. Ne pas
        // réécrire une locution de lieu à la fin de la proposition.
        if (from == u"there" && (next == int(s.size()) || !s[next].text[0].isLetter())) return false;
        if (from == u"two" && to == u"to") return false;
        return true;
    }
    if (from == u"mets" && i > 0) return false; // nom pluriel ou verbe
    if ((from == u"ses" && to == u"ces") || (from == u"ces" && to == u"ses")) return false;
    if (from == u"du" || from == u"des" || from == u"au" || from == u"aux") return false;
    if (from == u"de le" || from == u"de les" || from == u"à le" || from == u"à les") {
        if (next >= int(s.size()) || s[next].form < 0 || s[next].text[0].isUpper()) return false;
        bool noun = false;
        for (auto a = m_lexicon.begin(s[next].form); a != m_lexicon.end(s[next].form); ++a) {
            if (a->pos == Verb && (a->modes & Inf)) return false;
            noun |= a->pos == Noun;
        }
        return noun;
    }
    return true;
}

std::vector<Finding> Usage::check(const QString &text) const
{
    std::vector<Finding> result;
    if (m_weights.empty()) return result;
    for (const auto &s : tokenize(text, m_lexicon, m_language)) {
        for (int i = 0; i < int(s.size()); ++i) {
            const auto v = match(s, i);
            if (!v) continue;
            const auto &group = m_groups[v->group];
            const int end = i + int(v->words.size());
            const auto [best, margin] = predict(v->group, features(s, i, end, v->group));
            if (best == v->choice || (margin < group.cutoff && !supported(s, i, *v, best, margin))
                || !plausible(s, i, *v, best)) continue;
            const auto &last = s[end - 1];
            const int length = last.start + int(last.text.size()) - s[i].start;
            const auto error = text.mid(s[i].start, length);
            auto correction = group.variants[best];
            if (error[0].isUpper()) correction[0] = correction[0].toUpper();
            if (error.contains(QChar(0x2019))) correction.replace(u'\'', QChar(0x2019));
            auto why = QCoreApplication::translate("Moteur", "Dans ce contexte, la forme habituelle est « %1 ».").arg(correction);
            result.push_back({s[i].start, length, error, correction, u"orthographe"_s, why, {}, 1.f / (1 + std::exp(-margin))});
            if (group.variants[v->choice] == u"c'est" && (correction == u"ses" || correction == u"ces"))
                result.back().alternatives << (correction == u"ses" ? u"ces"_s : u"ses"_s);
            i = end - 1;
        }
    }
    return result;
}

} // namespace Moteur
