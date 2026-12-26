// SPDX-License-Identifier: GPL-3.0-or-later
#include "lexicon.h"
#include <QDataStream>
#include <QFile>
#include <QHash>
#include <QStringList>
#include <algorithm>
#include <map>

using namespace Qt::StringLiterals;

namespace Moteur {

namespace {

const QHash<QByteArray, uint16_t> kModes = {
    {"infi", Inf}, {"ppre", PresPart}, {"ppas", PastPart}, {"ipre", Pres}, {"iimp", Imperf}, {"ipsi", Past},
    {"ifut", Fut}, {"cond", Cond}, {"spre", SubjPres}, {"simp", SubjImp}, {"impe", Imper}};
const QHash<QByteArray, uint8_t> kPersons = {{"1sg", 1}, {"2sg", 2}, {"3sg", 4}, {"1pl", 8}, {"2pl", 16}, {"3pl", 32},
                                             {"3sg!", 4}, {"3pl!", 32}};

// Une ligne du lexique peut cumuler plusieurs natures (« ppas adj »).
std::vector<Analysis> parseTags(const QByteArray &tags, uint32_t lemma)
{
    Analysis a{lemma, 0, OtherPos, 0, 0, 0};
    std::vector<uint8_t> kinds;
    const auto kind = [&](uint8_t p) {
        if (std::find(kinds.begin(), kinds.end(), p) == kinds.end())
            kinds.push_back(p);
    };
    for (const QByteArray &t : tags.split(' ')) {
        if (t == "verb") kind(Verb); // verbe sans code de valence, notamment anglais
        else if (t.size() > 3 && t[0] == 'v' && t[1] >= '0' && t[1] <= '3') {
            kind(Verb);
            // Par exemple « v1_itnq__a » : chaque lettre a sa place.
            a.valence = uint8_t((t.size() > 8 && t[8] == 'e' ? WithEtre : 0) | (t.contains('t') ? Transitive : 0) | (t.contains('i') ? Intransitive : 0)
                                | (t.contains('n') ? Indirect : 0) | (t.contains('q') ? Pronominal : 0) | (t.contains('p') || t.contains('r') ? OnlyPronominal : 0));
        } else if (t == "nom") kind(Noun);
        else if (t == "adj") kind(Adj);
        else if (t == "adv") kind(Adv);
        else if (t == "npr" || t == "prn" || t == "patr") kind(Name);
        else if (t.startsWith("det")) kind(Det);
        else if (t.startsWith("pro")) kind(Pron);
        else if (t == "prep") kind(Prep);
        else if (t.startsWith("cj")) kind(Conj);
        else if (t == "mas") a.gn |= Masc;
        else if (t == "fem") a.gn |= Fem;
        else if (t == "epi") a.gn |= Masc | Fem;
        else if (t == "sg") a.gn |= Sing;
        else if (t == "pl") a.gn |= Plur;
        else if (t == "inv") a.gn |= Sing | Plur;
        else if (kModes.contains(t)) a.modes |= kModes[t];
        else if (kPersons.contains(t)) a.persons |= kPersons[t];
    }
    if (kinds.empty())
        kinds.push_back(OtherPos);
    std::vector<Analysis> out;
    for (uint8_t k : kinds) {
        Analysis x = a;
        x.pos = k;
        if (k != Verb)
            x.modes = 0, x.valence = 0, x.persons = k == Pron ? a.persons : 0;
        out.push_back(x);
    }
    return out;
}

} // namespace

bool Lexicon::build(const QString &path, QString *error)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        *error = file.errorString();
        return false;
    }
    struct Entry { std::vector<Analysis> analyses; QByteArray sound; int frequency = 0; bool countable = false; };
    std::map<QByteArray, Entry> entries;
    QHash<QByteArray, uint32_t> strings;
    m_strings.assign(1, '\0');
    const auto intern = [&](const QByteArray &s) {
        auto it = strings.find(s);
        if (it == strings.end()) {
            it = strings.insert(s, uint32_t(m_strings.size()));
            m_strings.insert(m_strings.end(), s.begin(), s.end());
            m_strings.push_back('\0');
        }
        return it.value();
    };
    while (!file.atEnd()) {
        const QList<QByteArray> f = file.readLine().chopped(1).split('\t');
        if (f.size() < 20 || !f[0].size() || f[0] == "id" || f[2].contains(' '))
            continue;
        const int frequency = f[19].toInt();
        const QByteArray text = QString::fromUtf8(f[2]).toLower().replace(QChar(0x2019), u'\'').toUtf8();
        Entry &e = entries[text];
        for (const Analysis &a : parseTags(f[4], intern(f[3])))
            e.analyses.push_back(a);
        if (e.sound.isEmpty())
            e.sound = f[5];
        e.frequency = std::max(e.frequency, frequency);
        e.countable |= f[18] == "countable";
    }
    for (auto &[text, e] : entries) {
        // Doublons exacts : l'ancien et le nouveau classement disent souvent la même chose.
        std::vector<Analysis> unique;
        for (const Analysis &a : e.analyses)
            if (std::none_of(unique.begin(), unique.end(), [&](const Analysis &b) {
                    return a.lemma == b.lemma && a.modes == b.modes && a.pos == b.pos && a.gn == b.gn && a.persons == b.persons;
                }))
                unique.push_back(a);
        m_forms.push_back({intern(text), e.sound.isEmpty() ? 0 : intern("\x01" + e.sound), uint32_t(m_analyses.size()),
                           uint8_t(std::min<size_t>(unique.size(), 255)), uint8_t(e.frequency), uint16_t(e.countable)});
        m_analyses.insert(m_analyses.end(), unique.begin(), unique.end());
    }
    index();
    return true;
}

void Lexicon::index()
{
    const auto group = [&](std::vector<std::pair<uint32_t, int>> pairs, auto &keys, auto &forms) {
        std::sort(pairs.begin(), pairs.end());
        pairs.erase(std::unique(pairs.begin(), pairs.end()), pairs.end());
        keys.clear();
        forms.clear();
        for (const auto &[key, form] : pairs) {
            if (keys.empty() || keys.back().first != key)
                keys.push_back({key, uint32_t(forms.size())});
            forms.push_back(form);
        }
        keys.push_back({UINT32_MAX, uint32_t(forms.size())});
    };
    std::vector<std::pair<uint32_t, int>> lemmas, sounds;
    for (int i = 0; i < size(); ++i) {
        for (const Analysis *a = begin(i); a != end(i); ++a)
            lemmas.push_back({a->lemma, i});
        if (m_forms[i].sound)
            sounds.push_back({m_forms[i].sound, i});
    }
    group(std::move(lemmas), m_lemmaKeys, m_lemmaForms);
    group(std::move(sounds), m_soundKeys, m_soundForms);
}

static std::pair<const int *, const int *> lookup(const std::vector<std::pair<uint32_t, uint32_t>> &keys,
                                                  const std::vector<int> &forms, uint32_t key)
{
    const auto it = std::lower_bound(keys.begin(), keys.end(), std::pair(key, 0u));
    if (it == keys.end() || it->first != key || key == UINT32_MAX)
        return {nullptr, nullptr};
    return {forms.data() + it->second, forms.data() + (it + 1)->second};
}

std::pair<const int *, const int *> Lexicon::lemmaForms(uint32_t l) const { return lookup(m_lemmaKeys, m_lemmaForms, l); }
std::pair<const int *, const int *> Lexicon::soundForms(uint32_t s) const { return lookup(m_soundKeys, m_soundForms, s); }

int Lexicon::find(std::string_view w) const
{
    const auto it = std::lower_bound(m_forms.begin(), m_forms.end(), w,
                                     [&](const Form &f, std::string_view x) { return std::string_view(m_strings.data() + f.text) < x; });
    return it != m_forms.end() && std::string_view(m_strings.data() + it->text) == w ? int(it - m_forms.begin()) : -1;
}

template<typename T> static void put(QByteArray &out, const std::vector<T> &v)
{
    const quint32 n = quint32(v.size());
    out.append(reinterpret_cast<const char *>(&n), 4);
    out.append(reinterpret_cast<const char *>(v.data()), qsizetype(n * sizeof(T)));
}

template<typename T> static bool take(const QByteArray &in, qsizetype &pos, std::vector<T> &v)
{
    quint32 n;
    if (in.size() - pos < 4)
        return false;
    memcpy(&n, in.constData() + pos, 4);
    pos += 4;
    if (quint64(in.size() - pos) < quint64(n) * sizeof(T))
        return false;
    v.resize(n);
    memcpy(static_cast<void *>(v.data()), in.constData() + pos, n * sizeof(T));
    pos += qsizetype(n * sizeof(T));
    return true;
}

QByteArray Lexicon::save() const
{
    QByteArray out;
    put(out, m_strings);
    put(out, m_forms);
    put(out, m_analyses);
    return out;
}

bool Lexicon::load(const QByteArray &data)
{
    qsizetype pos = 0;
    if (!take(data, pos, m_strings) || !take(data, pos, m_forms) || !take(data, pos, m_analyses))
        return false;
    index();
    return true;
}

} // namespace Moteur
