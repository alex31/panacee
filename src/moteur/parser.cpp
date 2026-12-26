// SPDX-License-Identifier: GPL-3.0-or-later
#include "parser.h"
#include <algorithm>
#include <cmath>
#include <numeric>

using namespace Qt::StringLiterals;

namespace Moteur {

// --- Modèle linéaire --------------------------------------------------------

void LinearModel::reset(int bits, int classes)
{
    m_classes = classes;
    m_shift = 64 - bits;
    m_step = 1;
    m_weights.assign((size_t(1) << bits) * size_t(classes), 0);
    m_sums = m_weights;
    m_index.clear();
    m_packed.clear();
}

void LinearModel::score(const uint64_t *features, int n, float *out) const
{
    std::fill(out, out + m_classes, 0.f);
    if (!m_index.empty()) {
        for (int k = 0; k < n; ++k) {
            const int32_t r = m_index[row(features[k])];
            if (r < 0)
                continue;
            const int8_t *w = m_packed.data() + size_t(r) * size_t(m_classes);
            for (int c = 0; c < m_classes; ++c)
                out[c] += w[c];
        }
        return;
    }
    for (int k = 0; k < n; ++k) {
        const float *w = m_weights.data() + row(features[k]) * size_t(m_classes);
        for (int c = 0; c < m_classes; ++c)
            out[c] += w[c];
    }
}

void LinearModel::update(const uint64_t *features, int n, int good, int bad)
{
    for (int k = 0; k < n; ++k) {
        const size_t r = row(features[k]) * size_t(m_classes);
        m_weights[r + size_t(good)] += 1;
        m_sums[r + size_t(good)] += m_step;
        m_weights[r + size_t(bad)] -= 1;
        m_sums[r + size_t(bad)] -= m_step;
    }
}

void LinearModel::average()
{
    float top = 0;
    for (size_t i = 0; i < m_weights.size(); ++i) {
        m_weights[i] -= m_sums[i] / m_step;
        top = std::max(top, std::abs(m_weights[i]));
    }
    // Quelques poids extrêmes ne doivent pas écraser la précision des autres.
    std::vector<float> sample;
    for (size_t i = 0; i < m_weights.size(); i += 7)
        if (m_weights[i] != 0)
            sample.push_back(std::abs(m_weights[i]));
    if (!sample.empty()) {
        const size_t q = sample.size() * 999 / 1000;
        std::nth_element(sample.begin(), sample.begin() + long(q), sample.end());
        top = std::max(sample[q], 1e-6f);
    }
    m_scale = 127 / top;
    const size_t rows = m_weights.size() / size_t(m_classes);
    m_index.assign(rows, -1);
    m_packed.clear();
    int32_t next = 0;
    std::vector<int8_t> line(static_cast<size_t>(m_classes));
    for (size_t r = 0; r < rows; ++r) {
        bool any = false;
        for (int c = 0; c < m_classes; ++c) {
            const float v = std::clamp(std::round(m_weights[r * size_t(m_classes) + size_t(c)] * m_scale), -127.f, 127.f);
            line[size_t(c)] = int8_t(v);
            any |= v != 0;
        }
        if (any) {
            m_index[r] = next++;
            m_packed.insert(m_packed.end(), line.begin(), line.end());
        }
    }
    m_weights = {};
    m_sums = {};
}

template<typename T> static void put(QByteArray &out, const T *data, size_t n)
{
    const quint32 count = quint32(n);
    out.append(reinterpret_cast<const char *>(&count), 4);
    out.append(reinterpret_cast<const char *>(data), qsizetype(n * sizeof(T)));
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
    memcpy(v.data(), in.constData() + pos, n * sizeof(T));
    pos += qsizetype(n * sizeof(T));
    return true;
}

void LinearModel::save(QByteArray &out) const
{
    const int32_t head[2] = {m_classes, m_shift};
    put(out, head, 2);
    std::vector<uint8_t> used((m_index.size() + 7) / 8);
    for (size_t i = 0; i < m_index.size(); ++i)
        if (m_index[i] >= 0)
            used[i / 8] |= uint8_t(1 << (i % 8));
    put(out, used.data(), used.size());
    put(out, m_packed.data(), m_packed.size());
}

bool LinearModel::load(const QByteArray &in, qsizetype &pos)
{
    std::vector<int32_t> head;
    std::vector<uint8_t> used;
    if (!take(in, pos, head) || head.size() != 2 || !take(in, pos, used) || !take(in, pos, m_packed))
        return false;
    m_classes = head[0];
    m_shift = head[1];
    if (m_classes <= 0 || m_shift < 34 || m_shift > 63 || used.size() * 8 != size_t(1) << (64 - m_shift))
        return false;
    m_index.assign(used.size() * 8, -1);
    int32_t next = 0;
    for (size_t i = 0; i < m_index.size(); ++i)
        if (used[i / 8] >> (i % 8) & 1)
            m_index[i] = next++;
    return size_t(next) * size_t(m_classes) == m_packed.size();
}

// --- Fautes artificielles ---------------------------------------------------

void corrupt(Sentence &s, const Lexicon &lexicon, const Confusions &confusions, double rate, std::mt19937 &random)
{
    std::uniform_real_distribution<double> unit(0, 1);
    for (Token &t : s) {
        if (t.form < 0 || unit(random) > rate)
            continue;
        const auto &options = confusions.of(t.form);
        double total = 0, most = 0;
        for (int f : options) {
            const double w = confusions.weight(t.form, f);
            total += w;
            most = std::max(most, w);
        }
        if (total <= 0 || unit(random) > most / 15) // les mots peu sujets aux fautes en reçoivent moins
            continue;
        double pick = unit(random) * total;
        for (int f : options) {
            pick -= confusions.weight(t.form, f);
            if (pick > 0 || f == t.form)
                continue;
            const std::string_view w = lexicon.text(f);
            QString text = QString::fromUtf8(w.data(), qsizetype(w.size()));
            if (t.text[0].isUpper())
                text[0] = text[0].toUpper();
            t.set(text, lexicon);
            break;
        }
    }
}

// --- Étiqueteur -------------------------------------------------------------

int Parser::tagId(const QString &t)
{
    if (!m_tags.contains(t)) m_tags << t;
    return int(m_tags.indexOf(t));
}

int Parser::labelId(const QString &l)
{
    if (!m_labels.contains(l)) m_labels << l;
    return int(m_labels.indexOf(l));
}

namespace {

// Résumé des analyses possibles d'un mot : ses natures et ses modes.
uint64_t ambiguity(const Lexicon &lexicon, int form)
{
    if (form < 0)
        return 0;
    uint64_t kinds = 0, modes = 0;
    for (const Analysis *a = lexicon.begin(form); a != lexicon.end(form); ++a) {
        kinds |= 1u << a->pos;
        if (a->modes & Finite) modes |= 1;
        if (a->modes & Inf) modes |= 2;
        if (a->modes & PastPart) modes |= 4;
        if (a->modes & PresPart) modes |= 8;
    }
    return 1 | kinds << 1 | modes << 16;
}

unsigned number(const Lexicon &lexicon, int form)
{
    unsigned n = 0;
    if (form >= 0)
        for (const Analysis *a = lexicon.begin(form); a != lexicon.end(form); ++a) {
            n |= (a->gn >> 2) & 3;
            if (a->persons & 7) n |= 1;
            if (a->persons & 56) n |= 2;
        }
    return n;
}

struct Features {
    uint64_t *out;
    int n = 0;
    template<typename... T> void add(T... parts)
    {
        uint64_t h = uint64_t(n) + 1;
        ((h = mix(h, uint64_t(parts))), ...);
        out[n++] = h;
    }
};

constexpr int kMaxFeatures = 80;

} // namespace

int Parser::tagFeatures(const Sentence &s, int i, uint64_t *out) const
{
    const int n = int(s.size());
    const auto word = [&](int k) -> uint64_t { return k < 0 ? 1 : k >= n ? 2 : s[size_t(k)].hash; };
    const auto amb = [&](int k) -> uint64_t { return k < 0 || k >= n ? 3 : ambiguity(m_lexicon, s[size_t(k)].form); };
    const auto tag = [&](int k) -> uint64_t { return k < 0 ? 999 : uint64_t(s[size_t(k)].tag); };
    const std::string &w = s[size_t(i)].lower;
    const auto suffix = [&](size_t k) { return hashOf(std::string_view(w).substr(w.size() > k ? w.size() - k : 0)); };
    const QChar c = s[size_t(i)].text[0];
    const int shape = (c.isUpper() ? 1 : 0) | (c.isDigit() ? 2 : 0) | (c.isPunct() ? 4 : 0) | (i == 0 ? 8 : 0);
    Features f{out};
    f.add(0);
    f.add(word(i));
    f.add(suffix(2));
    f.add(suffix(3));
    f.add(suffix(4), shape);
    f.add(shape);
    f.add(amb(i));
    f.add(amb(i), tag(i - 1));
    f.add(amb(i), tag(i - 1), tag(i - 2));
    f.add(amb(i), amb(i + 1));
    f.add(tag(i - 1));
    f.add(tag(i - 1), tag(i - 2));
    f.add(tag(i - 1), word(i));
    f.add(word(i - 1));
    f.add(word(i - 1), amb(i));
    f.add(word(i - 2));
    f.add(word(i + 1));
    f.add(word(i + 1), amb(i));
    f.add(word(i + 2));
    f.add(amb(i + 1), tag(i - 1));
    f.add(amb(i + 1), amb(i + 2), amb(i));
    f.add(word(i - 1), word(i));
    f.add(word(i), word(i + 1));
    f.add(word(i - 2), word(i - 1), amb(i));
    return f.n;
}

void Parser::tag(Sentence &s) const
{
    uint64_t f[kMaxFeatures];
    std::vector<float> scores(size_t(m_tagger.classes()));
    for (size_t i = 0; i < s.size(); ++i) {
        m_tagger.score(f, tagFeatures(s, int(i), f), scores.data());
        s[i].tag = int(std::max_element(scores.begin(), scores.end()) - scores.begin());
        // Après une relative, « a reçu » est souvent étiqueté préposition
        // + participe. La lecture auxiliaire se vérifie dans le lexique.
        if (m_language == Lang::French && s[i].lower == "a" && m_tags[s[i].tag] == u"ADP" && i + 1 < s.size()
            && std::any_of(s.begin(), s.begin() + i, [](const Token &t) {
                return t.lower == "qui" || t.lower == "que" || t.lower == "qu'" || t.lower == "dont" || t.lower == "où";
            })) {
            const int next = s[i + 1].form;
            if (next >= 0 && std::any_of(m_lexicon.begin(next), m_lexicon.end(next),
                                        [](const Analysis &a) { return a.pos == Verb && (a.modes & PastPart); }))
                if (const int aux = findTag(u"AUX"_s); aux >= 0) s[i].tag = aux;
        }
        // Au voisinage d'une autre proposition, « examinent » était parfois
        // classé comme adverbe. Ne trancher que si toutes les lectures concordent.
        const int form = s[i].form;
        if (m_language == Lang::French && form >= 0 && s[i].text[0].isLower()
            && m_tags[s[i].tag] != u"VERB" && m_tags[s[i].tag] != u"AUX"
            && std::all_of(m_lexicon.begin(form), m_lexicon.end(form), [](const Analysis &a) {
                return a.pos == Verb && (a.modes & Finite) && !(a.modes & (PastPart | PresPart | Inf));
            })) {
            const int verb = findTag(u"VERB"_s), aux = findTag(u"AUX"_s);
            if (verb >= 0 && aux >= 0)
                s[i].tag = scores[size_t(aux)] > scores[size_t(verb)] ? aux : verb;
        }
    }
}

// --- Analyseur --------------------------------------------------------------

namespace {

// Le nœud 0 est la racine ; le mot i de la phrase est le nœud i + 1.
struct State {
    const Sentence &s;
    const Lexicon &lexicon;
    int n;
    std::vector<int> stack{0}, head, label, left, right, left2, right2, leftCount, rightCount;
    int next = 1;
    explicit State(const Sentence &sentence, const Lexicon &lex)
        : s(sentence), lexicon(lex), n(int(sentence.size()) + 1), head(size_t(n), -1), label(size_t(n), -1), left(size_t(n), -1),
          right(size_t(n), -1), left2(size_t(n), -1), right2(size_t(n), -1), leftCount(size_t(n)), rightCount(size_t(n)) {}
    bool done() const { return next >= n; }
    int top() const { return stack.back(); }

    void attach(int h, int d, int l)
    {
        const auto H = size_t(h);
        head[size_t(d)] = h;
        label[size_t(d)] = l;
        if (d < h) { left2[H] = left[H]; left[H] = d; ++leftCount[H]; }
        else { right2[H] = right[H]; right[H] = d; ++rightCount[H]; }
    }

    int features(uint64_t *out) const
    {
        const auto word = [&](int k) -> uint64_t { return k < 0 ? 1 : k == 0 ? 2 : k >= n ? 3 : s[size_t(k - 1)].hash; };
        const auto tag = [&](int k) -> uint64_t { return k < 0 ? 901 : k == 0 ? 902 : k >= n ? 903 : uint64_t(s[size_t(k - 1)].tag); };
        const auto lab = [&](int k) -> uint64_t { return k < 0 ? 904 : uint64_t(label[size_t(k)] + 1); };
        const auto num = [&](int k) -> uint64_t { return k <= 0 || k >= n ? 9 : number(lexicon, s[size_t(k - 1)].form); };
        const auto at = [&](const std::vector<int> &v, int k) { return k < 0 || k >= n ? -1 : v[size_t(k)]; };
        const int s0 = stack.back(), s1 = stack.size() > 1 ? stack[stack.size() - 2] : -1;
        const int b0 = next, b1 = next + 1, b2 = next + 2;
        const int h = head[size_t(s0)];
        const uint64_t distance = uint64_t(std::min(b0 - s0, 8));
        Features f{out};
        f.add(0);
        f.add(word(s0)); f.add(tag(s0)); f.add(word(s0), tag(s0));
        f.add(word(b0)); f.add(tag(b0)); f.add(word(b0), tag(b0));
        f.add(word(b1)); f.add(tag(b1)); f.add(word(b1), tag(b1));
        f.add(word(b2), tag(b2)); f.add(tag(b2));
        f.add(word(s0), tag(s0), word(b0), tag(b0));
        f.add(word(s0), tag(s0), tag(b0));
        f.add(tag(s0), word(b0), tag(b0));
        f.add(word(s0), word(b0));
        f.add(tag(s0), tag(b0));
        f.add(tag(s0), tag(b0), distance);
        f.add(tag(b0), tag(b1));
        f.add(tag(b0), tag(b1), tag(b2));
        f.add(tag(s0), tag(b0), tag(b1));
        f.add(tag(s0), tag(b0), tag(b1), tag(b2));
        f.add(tag(h), tag(s0), tag(b0));
        f.add(tag(s1), tag(s0), tag(b0));
        f.add(tag(s1), word(s1));
        f.add(tag(s0), tag(at(left, s0)), tag(b0));
        f.add(tag(s0), tag(at(right, s0)), tag(b0));
        f.add(tag(s0), tag(b0), tag(at(left, b0)));
        f.add(word(s0), distance); f.add(tag(s0), distance);
        f.add(word(b0), distance); f.add(tag(b0), distance);
        f.add(word(s0), std::min(rightCount[size_t(s0)], 5)); f.add(tag(s0), std::min(rightCount[size_t(s0)], 5));
        f.add(tag(s0), std::min(leftCount[size_t(s0)], 5));
        f.add(tag(b0), std::min(at(leftCount, b0), 5)); f.add(word(b0), std::min(at(leftCount, b0), 5));
        f.add(word(h), lab(s0)); f.add(tag(h), lab(s0)); f.add(lab(s0), tag(s0), tag(b0));
        f.add(word(at(left, s0)), lab(at(left, s0))); f.add(tag(at(left, s0)), lab(at(left, s0)));
        f.add(word(at(right, s0)), lab(at(right, s0))); f.add(tag(at(right, s0)), lab(at(right, s0)));
        f.add(word(at(left, b0)), lab(at(left, b0))); f.add(tag(at(left, b0)), lab(at(left, b0)));
        f.add(tag(s0), lab(at(left, s0)), lab(at(left2, s0)));
        f.add(tag(s0), lab(at(right, s0)), lab(at(right2, s0)), tag(b0));
        f.add(tag(b0), lab(at(left, b0)), lab(at(left2, b0)));
        f.add(tag(s0), tag(b0), num(s0), num(b0)); // l'accord aide à choisir le sujet, sans être imposé
        f.add(tag(s0), tag(b0), num(s0), num(b0), distance);
        f.add(ambiguity(lexicon, b0 >= n ? -1 : s[size_t(b0 - 1)].form), tag(s0));
        f.add(h < 0 && s0 != 0, tag(s0), tag(b0));
        return f.n;
    }
};

// Classes : 0 empiler, 1 dépiler, puis gauche et droite pour chaque étiquette.
enum { Shift, Reduce, FirstArc };

bool legal(const State &st, int action, int labels)
{
    const int s0 = st.top();
    if (action == Shift) return st.next < st.n - 0;
    if (action == Reduce) return st.head[size_t(s0)] >= 0;
    if (action < FirstArc + labels) return s0 != 0 && st.head[size_t(s0)] < 0; // gauche
    return true;
}

void apply(State &st, int action, int labels)
{
    const int s0 = st.top(), b0 = st.next;
    if (action == Shift) {
        st.stack.push_back(b0);
        ++st.next;
    } else if (action == Reduce) {
        st.stack.pop_back();
    } else if (action < FirstArc + labels) {
        st.attach(b0, s0, action - FirstArc);
        st.stack.pop_back();
    } else {
        st.attach(s0, b0, action - FirstArc - labels);
        st.stack.push_back(b0);
        ++st.next;
    }
}

} // namespace

// « Les gens que nous avons vus hier étaient pressés » : l'analyseur, glouton, range souvent
// le second verbe dans la relative. Or une relative n'a qu'un verbe conjugué : le suivant,
// sans conjonction ni virgule entre les deux, est le verbe principal, et son sujet l'antécédent.
void Parser::restoreMainClause(Sentence &s) const
{
    const int n = int(s.size());
    const auto tagged = [&](int i, const char16_t *start) { return m_tags[s[size_t(i)].tag].startsWith(QStringView(start)); };
    const auto finite = [&](int i) {
        const QString &t = m_tags[s[size_t(i)].tag];
        if (t.endsWith(u"-Part") && s[size_t(i)].form >= 0) { // « étaient » n'est jamais un participe
            uint16_t modes = 0;
            for (const Analysis *a = m_lexicon.begin(s[size_t(i)].form); a != m_lexicon.end(s[size_t(i)].form); ++a)
                if (a->pos == Verb) modes |= a->modes;
            return (modes & Finite) && !(modes & PastPart);
        }
        return (t.startsWith(u"VERB") || t.startsWith(u"AUX")) && !t.endsWith(u"-Part") && !t.endsWith(u"-Inf") && !t.endsWith(u"-PPres");
    };
    const auto helper = [&](int i) {
        const QString &l = m_labels[s[size_t(i)].label];
        return (l == u"cop" || l.startsWith(u"aux")) && s[size_t(i)].head > i;
    };
    const auto opens = [&](int i) {
        const std::string &w = s[size_t(i)].lower;
        return w == "que" || w == "qu'" || w == "qui" || w == "dont" || w == "où";
    };
    for (int that = 2; that + 3 < n; ++that) {
        if (!opens(that) || !(tagged(that - 1, u"NOUN") || tagged(that - 1, u"PROPN") || tagged(that - 1, u"ADJ")
                              || s[size_t(that - 1)].lower.starts_with("ceux") || s[size_t(that - 1)].lower.starts_with("celle")))
            continue;
        int first = -1, second = -1;
        for (int j = that + 1; j < n; ++j) {
            const std::string &w = s[size_t(j)].lower;
            if (finite(j)) {
                (first < 0 ? first : second) = j;
                if (second >= 0) break;
            } else if (tagged(j, u"PUNCT") || opens(j) || tagged(j, u"SCONJ") || tagged(j, u"CCONJ")
                       || (first >= 0 && (w == "je" || w == "j'" || w == "tu" || w == "il" || w == "ils" || w == "elle" || w == "elles" || w == "on" || w == "ce"
                                          || w == "c'"))) {
                break;
            }
        }
        if (second < 0)
            continue;
        // Le groupe de l'antécédent : son premier nom, à moins qu'un verbe le précède ou qu'une préposition l'introduise.
        int start = that - 1, noun = -1;
        bool free = true;
        for (int j = that - 1; j >= 0; --j) {
            if (tagged(j, u"PUNCT") || tagged(j, u"SCONJ") || opens(j))
                break;
            if (finite(j) || tagged(j, u"VERB-Inf") || tagged(j, u"VERB-PPres")) {
                free = false;
                break;
            }
            start = j;
        }
        for (int j = start; free && j < that && noun < 0; ++j) {
            if (tagged(j, u"ADP"))
                free = false;
            else if (tagged(j, u"NOUN") || tagged(j, u"PROPN") || (tagged(j, u"PRON") && j == that - 1))
                noun = j;
        }
        if (!free || noun < 0)
            continue;
        const auto child = [&](int k) { return helper(k) && s[size_t(k)].head == second; };
        if (child(first)) // « que nous avons mangeait » : une faute de participe, pas un second verbe
            continue;
        if (const QString &t = m_tags[s[size_t(second)].tag]; t.endsWith(u"-Part"))
            s[size_t(second)].tag = std::max(0, findTag(t.chopped(5)));
        const int main = helper(second) ? s[size_t(second)].head : second;
        const int inner = helper(first) && s[size_t(first)].head < second ? s[size_t(first)].head : first;
        const int subject = findLabel(u"nsubj"_s), root = findLabel(u"root"_s);
        if (main == inner || (s[size_t(noun)].head == main && m_labels[s[size_t(noun)].label].startsWith(u"nsubj")))
            continue;
        for (int j = that; j < second; ++j) // le sujet de la relative reste dans la relative
            if (s[size_t(j)].head == main && j != inner)
                s[size_t(j)].head = inner;
        int up = s[size_t(noun)].head;
        for (int j = up, steps = 0; j >= 0 && steps <= n; j = s[size_t(j)].head, ++steps)
            if (j == main || steps == n) {
                up = -1;
                break;
            }
        if (s[size_t(inner)].head == main || s[size_t(inner)].head < 0) {
            s[size_t(inner)].head = noun;
            s[size_t(inner)].label = findLabel(u"acl:relcl"_s);
        }
        s[size_t(main)].head = up;
        s[size_t(main)].label = up < 0 ? std::max(0, root) : s[size_t(noun)].label;
        s[size_t(noun)].head = main;
        s[size_t(noun)].label = subject;
    }
}

bool Parser::loadAgreementModel(const QByteArray &data)
{
    auto other = std::make_unique<Parser>(m_lexicon, m_language);
    qsizetype pos = 0;
    if (!other->load(data, pos) || other->tags() != m_tags || other->labels() != m_labels)
        return false;
    m_agreements = std::move(other);
    return true;
}

// Le modèle spécialisé est utile quand deux propositions s'imbriquent.
// Un « que » isolé après un verbe (« je sais que… ») ne suffit pas.
static bool complexSentence(const Sentence &s, const QStringList &tags)
{
    if (s.size() < 7) return false;
    int comma = -1, relative = -1, predicate = -1;
    for (size_t i = 1; i < s.size(); ++i) {
        const auto &w = s[i].lower;
        const auto &previous = tags[s[i - 1].tag];
        const auto &tag = tags[s[i].tag];
        if (w == "(" || w == "—" || w == "–") return true;
        if (w == ",") {
            if (comma >= 0 && i + 1 < s.size() && (tags[s[i + 1].tag] == u"VERB" || tags[s[i + 1].tag] == u"AUX"))
                return true;
            comma = int(i);
        }
        if (w == "qui" || w == "que" || w == "qu'" || w == "dont" || w == "où") {
            if (relative >= 0) return true;
            if (previous == u"NOUN" || previous == u"ADJ" || previous == u"PROPN")
                relative = int(i);
        }
        if (relative < 0 || (tag != u"AUX" && tag != u"VERB" && w != "a" && w != "est")) continue;
        if (predicate < 0) predicate = int(i);
        else if (predicate > relative + 1 && int(i) - relative >= 4) return true;
    }
    return false;
}

void Parser::parse(Sentence &s) const
{
    if (s.empty())
        return;
    tag(s);
    if (m_agreements && complexSentence(s, m_tags))
        return m_agreements->parse(s);
    State st(s, m_lexicon);
    const int L = int(m_labels.size());
    uint64_t f[kMaxFeatures];
    std::vector<float> scores(size_t(m_parser.classes()));
    while (!st.done()) {
        m_parser.score(f, st.features(f), scores.data());
        int best = -1;
        for (int a = 0; a < m_parser.classes(); ++a)
            if (legal(st, a, L) && (best < 0 || scores[size_t(a)] > scores[size_t(best)]))
                best = a;
        Moteur::apply(st, best, L);
    }
    for (size_t i = 0; i < s.size(); ++i) {
        s[i].head = st.head[i + 1] - 1; // sans tête, ou racine : -1 dans les deux cas
        if (st.head[i + 1] < 0) s[i].head = -1;
        s[i].label = std::max(0, st.label[i + 1]);
    }
    if (m_language == Lang::French) restoreMainClause(s);
}

void Parser::train(const std::vector<Sentence> &gold, const Confusions &confusions, int epochs, unsigned seed)
{
    std::mt19937 random(seed);
    std::uniform_real_distribution<double> unit(0, 1);
    const int T = int(m_tags.size()), L = int(m_labels.size()), C = FirstArc + 2 * L;
    m_tagger.reset(20, T);
    m_parser.reset(20, C);
    std::vector<size_t> order(gold.size());
    std::iota(order.begin(), order.end(), 0);
    uint64_t f[kMaxFeatures];
    std::vector<float> tagScores(static_cast<size_t>(T)), scores(static_cast<size_t>(C));
    for (int epoch = 0; epoch < epochs; ++epoch) {
        std::shuffle(order.begin(), order.end(), random);
        for (size_t k : order) {
            Sentence s = gold[k];
            if (m_language == Lang::French && unit(random) < 0.5)
                corrupt(s, m_lexicon, confusions, 0.06, random);
            // Étiqueteur : on poursuit avec ses propres prédictions.
            for (size_t i = 0; i < s.size(); ++i) {
                const int n = tagFeatures(s, int(i), f);
                m_tagger.score(f, n, tagScores.data());
                const int guess = int(std::max_element(tagScores.begin(), tagScores.end()) - tagScores.begin());
                if (guess != gold[k][i].tag)
                    m_tagger.update(f, n, gold[k][i].tag, guess);
                m_tagger.tick();
                s[i].tag = guess;
            }
            State st(s, m_lexicon);
            std::vector<int> goldHead(size_t(st.n), -1);
            for (size_t i = 0; i < s.size(); ++i)
                goldHead[i + 1] = gold[k][i].head + 1;
            while (!st.done()) {
                const int n = st.features(f);
                m_parser.score(f, n, scores.data());
                const int s0 = st.top(), b0 = st.next;
                // Ce que chaque action ferait perdre de l'arbre de référence.
                int childrenRight = 0, childrenLeft = 0, headLeft = 0;
                for (int j = b0; j < st.n; ++j)
                    childrenRight += goldHead[size_t(j)] == s0; // enfants de s0 encore à droite
                for (int j : st.stack) {
                    childrenLeft += goldHead[size_t(j)] == b0 && st.head[size_t(j)] < 0;
                    headLeft += goldHead[size_t(b0)] == j;
                }
                const bool headAfter = goldHead[size_t(b0)] > b0;
                const int costShift = headLeft + childrenLeft;
                const int costReduce = childrenRight;
                const int costLeft = childrenRight + (goldHead[size_t(s0)] > b0 ? 1 : 0);
                const int costRight = childrenLeft + (headLeft && goldHead[size_t(b0)] != s0 ? 1 : 0) + (headAfter ? 1 : 0);
                int lowest = 1 << 20;
                const auto costOf = [&](int a) {
                    if (a == Shift) return costShift;
                    if (a == Reduce) return costReduce;
                    if (a < FirstArc + L)
                        return costLeft + (goldHead[size_t(s0)] == b0 && gold[k][size_t(s0 - 1)].label != a - FirstArc ? 1 : 0);
                    return costRight + (goldHead[size_t(b0)] == s0 && gold[k][size_t(b0 - 1)].label != a - FirstArc - L ? 1 : 0);
                };
                for (int a = 0; a < C; ++a)
                    if (legal(st, a, L)) lowest = std::min(lowest, costOf(a));
                int best = -1, bestGood = -1;
                for (int a = 0; a < C; ++a) {
                    if (!legal(st, a, L)) continue;
                    if (best < 0 || scores[size_t(a)] > scores[size_t(best)]) best = a;
                    if (costOf(a) == lowest && (bestGood < 0 || scores[size_t(a)] > scores[size_t(bestGood)])) bestGood = a;
                }
                if (costOf(best) > lowest)
                    m_parser.update(f, n, bestGood, best);
                m_parser.tick();
                // Suit souvent ses propres erreurs, pour apprendre à s'en remettre.
                Moteur::apply(st, epoch > 0 && unit(random) < 0.9 ? best : bestGood, L);
            }
        }
    }
    m_tagger.average();
    m_parser.average();
}

void Parser::save(QByteArray &out) const
{
    const QByteArray names = m_tags.join(u'\n').toUtf8() + '\0' + m_labels.join(u'\n').toUtf8();
    put(out, names.constData(), size_t(names.size()));
    m_tagger.save(out);
    m_parser.save(out);
}

bool Parser::load(const QByteArray &in, qsizetype &pos)
{
    std::vector<char> names;
    if (!take(in, pos, names))
        return false;
    const QByteArray all(names.data(), qsizetype(names.size()));
    const qsizetype cut = all.indexOf('\0');
    if (cut < 0)
        return false;
    m_tags = QString::fromUtf8(all.left(cut)).split(u'\n');
    m_labels = QString::fromUtf8(all.mid(cut + 1)).split(u'\n');
    return m_tagger.load(in, pos) && m_parser.load(in, pos) && m_tagger.classes() == m_tags.size()
        && m_parser.classes() == FirstArc + 2 * m_labels.size();
}

} // namespace Moteur
