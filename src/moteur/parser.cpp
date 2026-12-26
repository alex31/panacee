// SPDX-License-Identifier: GPL-3.0-or-later
#include "parser.h"
#include <algorithm>
#include <array>
#include <map>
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

void LinearModel::add(const uint64_t *features, int n, int column, float delta)
{
    for (int k = 0; k < n; ++k) {
        const size_t index = row(features[k]) * size_t(m_classes) + size_t(column);
        m_weights[index] += delta;
        m_sums[index] += m_step * delta;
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
    int offset = 0;
    template<typename... T> void add(T... parts)
    {
        uint64_t h = uint64_t(n + offset) + 1;
        ((h = mix(h, uint64_t(parts))), ...);
        out[n++] = h;
    }
};

constexpr int kMaxFeatures = 96;

} // namespace

namespace {

// Indices indépendants du chemin. Une transition relie deux étiquettes
// consécutives, les mots et ambiguïtés voisins restent observables des deux côtés.
struct Observation {
    uint64_t word, ambiguity, shape, suffix;
};

std::vector<Observation> observe(const Sentence &s, const Lexicon &lexicon)
{
    std::vector<Observation> result;
    result.reserve(s.size() + 4);
    result.insert(result.end(), 2, Observation{1, 3, 0, 0});
    for (size_t i = 0; i < s.size(); ++i) {
        const auto &token = s[i];
        const QString &t = token.text;
        uint64_t shape = t[0].isUpper() | (t[0].isDigit() << 1) | (t[0].isPunct() << 2) | ((i == 0) << 3);
        if (t.contains(u'-')) shape |= 16;
        if (t.size() > 1 && t.isUpper()) shape |= 32;
        if (t.size() > 2 && std::any_of(t.cbegin() + 1, t.cend(), [](QChar c) { return c.isUpper(); })) shape |= 64;
        const auto w = std::string_view(token.lower);
        result.push_back({token.hash, ambiguity(lexicon, token.form), shape, hashOf(w.substr(w.size() > 3 ? w.size() - 3 : 0))});
    }
    result.insert(result.end(), 2, Observation{2, 3, 0, 0});
    return result;
}

int emission(const Observation *o, std::string_view w, uint64_t *out)
{
    Features f{out};
    const auto suffix = [&](size_t k) { return hashOf(w.substr(w.size() > k ? w.size() - k : 0)); };
    f.add(0);
    f.add(o->word);
    f.add(suffix(2));
    f.add(o->suffix);
    f.add(suffix(4), o->shape);
    f.add(o->shape);
    f.add(o->ambiguity);
    f.add(o->ambiguity, o[-1].ambiguity);
    f.add(o->ambiguity, o->shape);
    f.add(o->ambiguity, o[1].ambiguity);
    f.add(o->word, o[1].ambiguity);
    f.add(o[-1].ambiguity, o->word);
    f.add(o[-1].word, o[1].word);
    f.add(o[-1].word);
    f.add(o[-1].word, o->ambiguity);
    f.add(o[-2].word);
    f.add(o[1].word);
    f.add(o[1].word, o->ambiguity);
    f.add(o[2].word);
    f.add(o[-1].ambiguity, o->ambiguity, o[1].ambiguity);
    f.add(o[1].ambiguity, o[2].ambiguity, o->ambiguity);
    f.add(o[-1].word, o->word);
    f.add(o->word, o[1].word);
    f.add(o[-2].word, o[-1].word, o->ambiguity);
    f.add(o[-1].shape, o->shape, o[1].shape);
    f.add(o[1].suffix, o->ambiguity);
    f.add(hashOf(w.substr(0, 3)), o->shape);
    f.add(o[-1].suffix, o->suffix);
    f.add(o[1].suffix, o->suffix);
    return f.n;
}

int transition(const Observation *o, int previous, uint64_t *out)
{
    Features f{out, 0, 80};
    f.add(previous);
    f.add(previous, o->word);
    f.add(previous, o->ambiguity);
    f.add(previous, o[1].ambiguity);
    f.add(previous, o->shape);
    f.add(previous, o[-1].word);
    f.add(previous, o[1].word);
    return f.n;
}
} // namespace

void Parser::prepareTags()
{
    m_closed = m_cardinal = m_infinitive = m_finite = m_auxiliary = m_names = m_punctuation = 0;
    for (int i = 0; i < m_tags.size(); ++i) {
        const QString &t = m_tags[i];
        const uint32_t bit = 1u << i;
        if (t == u"DET" || t == u"PRON" || t == u"ADP" || t == u"CCONJ" || t == u"SCONJ" || t == u"PART" || t.startsWith(u"AUX"))
            m_closed |= bit;
        if (t == u"NUM") { m_cardinal |= bit; m_closed |= bit; }
        if (t == u"PUNCT") m_punctuation |= bit;
        if (t == u"AUX" || t == u"VERB") m_finite |= bit;
        if (t == u"AUX") m_auxiliary |= bit;
        if (t.endsWith(u"-Inf")) m_infinitive |= bit;
        if (t == u"NOUN" || t == u"PROPN") m_names |= bit;
    }
}

uint32_t Parser::possibleTags(const Token &word, const Token *next) const
{
    const auto it = m_licensed.find(word.hash);
    uint32_t mask = it == m_licensed.end() ? ~m_closed : it->second;
    // Un mot inconnu entre deux déterminants peut être pris pour une
    // virgule, ce qui le soustrairait ensuite à la correction orthographique.
    if (word.form < 0 && word.text[0].isLetter()) mask &= ~m_punctuation;
    if (word.text[0].isDigit() || word.text.contains(u'-')) mask |= m_cardinal;
    if (word.text.size() > 2 && word.text[0].isUpper() && it == m_licensed.end() && m_names) {
        const auto cap = [](QChar c) { return c.isUpper(); };
        if (word.form < 0 || std::any_of(word.text.cbegin() + 1, word.text.cend(), cap))
            return m_names;
    }
    if (word.form < 0 || !word.text[0].isLower() || m_language != Lang::French) return mask;

    // Un verbe sans autre lecture ne peut devenir adverbe. Les formes
    // d'être et avoir peu fréquentes restent possibles comme auxiliaires.
    bool onlyFinite = true, onlyInfinitive = true;
    for (auto a = m_lexicon.begin(word.form); a != m_lexicon.end(word.form); ++a) {
        onlyInfinitive &= a->pos == Verb && a->modes == Inf;
        onlyFinite &= a->pos == Verb && (a->modes & Finite) && !(a->modes & (Inf | PastPart | PresPart));
        if (a->pos == Verb && (a->modes & Finite)) {
            const auto lemma = m_lexicon.lemma(a->lemma);
            if (lemma == "être" || lemma == "avoir") mask |= m_auxiliary;
        }
    }
    if (const auto allowed = mask & m_infinitive; onlyInfinitive && allowed) return allowed;
    if (const auto allowed = mask & m_finite; onlyFinite && allowed) return allowed;
    if (word.lower == "a" && next && next->form >= 0 && m_auxiliary
        && std::any_of(m_lexicon.begin(next->form), m_lexicon.end(next->form), [](const Analysis &a) { return a.pos == Verb && (a.modes & PastPart); }))
        return m_auxiliary;
    return mask;
}

// Viterbi d'ordre un. Le meilleur préfixe par étiquette suffit pour
// reconstruire exactement le meilleur chemin dans ce modèle.
void Parser::tag(Sentence &s, LinearModel *training, const Sentence *gold) const
{
    if (s.empty()) return;
    const auto obs = observe(s, m_lexicon);
    const int count = m_tagger.classes();
    constexpr float invalid = -1.e20f;
    std::vector<uint8_t> back(s.size() * size_t(count));
    std::array<float, 32> prev{}, best{}, scores{};
    uint64_t features[kMaxFeatures]{};
    for (size_t i = 0; i < s.size(); ++i) {
        const auto *o = &obs[i + 2];
        // Les erreurs artificielles changent la forme sans changer sa fonction.
        // Le chemin de référence reste accessible pendant l'apprentissage.
        const auto mask = possibleTags(s[i], i + 1 == s.size() ? nullptr : &s[i + 1])
            | (gold ? 1u << (*gold)[i].tag : 0u);
        best.fill(invalid);
        for (int p = 0; p < (i ? count : 1); ++p) {
            if (prev[p] == invalid) continue;
            m_tagger.score(features, transition(o, i ? p : count, features), scores.data());
            for (int t = 0; t < count; ++t) {
                const float v = prev[p] + scores[t];
                if (v > best[t]) {
                    best[t] = v;
                    back[i * size_t(count) + t] = uint8_t(p);
                }
            }
        }
        m_tagger.score(features, emission(o, s[i].lower, features), scores.data());
        for (int t = 0; t < count; ++t)
            prev[t] = (mask & (1u << t)) ? best[t] + scores[t] : invalid;
    }
    int t = int(std::max_element(prev.begin(), prev.begin() + count) - prev.begin());
    for (size_t i = s.size(); i-- > 0;) {
        s[i].tag = t;
        t = back[i * size_t(count) + t];
    }
    if (!training || !gold) return;
    // Perceptron structuré : la mise à jour compare les deux séquences
    // complètes, y compris les transitions qui diffèrent après une erreur.
    for (size_t i = 0; i < s.size(); ++i) {
        const auto *o = &obs[i + 2];
        const int right = (*gold)[i].tag, wrong = s[i].tag;
        const int before = i ? (*gold)[i - 1].tag : count, guessed = i ? s[i - 1].tag : count;
        if (right != wrong)
            training->update(features, emission(o, s[i].lower, features), right, wrong);
        if (right != wrong || before != guessed) {
            training->add(features, transition(o, before, features), right, 1);
            training->add(features, transition(o, guessed, features), wrong, -1);
        }
    }
    training->tick();
}

// --- Analyseur --------------------------------------------------------------

namespace {

// Compteurs préfixes pour les traits globaux de la proposition. L'indice 0
// représente la racine, les autres comptent les mots jusqu'à i inclus.
struct Outline {
    struct Prefix { int finite = 0, commas = 0, parentheses = 0, markers = 0; };
    std::vector<Prefix> sums;
    int caseId = -1, rootId = -1;
    bool hideNumber = false;

    Outline(const Sentence &s, const Parser &parser, bool hide = false)
        : sums(s.size() + 1), caseId(parser.findLabel(u"case"_s)), rootId(parser.findLabel(u"root"_s)), hideNumber(hide)
    {
        for (size_t i = 0; i < s.size(); ++i) {
            Prefix p = sums[i];
            const auto &t = parser.tags()[s[i].tag];
            const auto &w = s[i].lower;
            p.finite += t == u"VERB" || t == u"AUX";
            p.commas += w == ",";
            p.parentheses += int(w == "(" || w == "[") - int(w == ")" || w == "]");
            p.markers += t == u"SCONJ" || w == "qui" || w == "que" || w == "qu'" || w == "dont"
                || w == "who" || w == "which" || w == "that" || w == "whom";
            sums[i + 1] = p;
        }
    }
};

// Le nœud 0 est la racine ; le mot i de la phrase est le nœud i + 1.
struct State {
    const Sentence &s;
    const Lexicon &lexicon;
    const Outline &outline;
    int n;
    std::vector<int> stack{0}, head, label, left, right, left2, right2, leftCount, rightCount;
    int next = 1, pending = 0;
    explicit State(const Sentence &sentence, const Lexicon &lex, const Outline &summary)
        : s(sentence), lexicon(lex), outline(summary), n(int(sentence.size()) + 1), head(size_t(n), -1), label(size_t(n), -1), left(size_t(n), -1),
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
        const auto num = [&](int k) -> uint64_t { return outline.hideNumber || k <= 0 || k >= n ? 9 : number(lexicon, s[size_t(k - 1)].form); };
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
        const auto &from = outline.sums[s0], &to = outline.sums[b0 - 1];
        const int remaining = std::min(outline.sums.back().finite - to.finite, 3);
        const int intervening = std::min(to.finite - from.finite, 3);
        const int punctuation = (to.commas - from.commas) % 2 + 2 * int(to.parentheses != from.parentheses);
        const int subordinate = std::min(to.markers - from.markers, 2);
        const bool governed = lab(at(left, s0)) == uint64_t(outline.caseId + 1)
            || lab(at(left2, s0)) == uint64_t(outline.caseId + 1);
        f.add(tag(s0), tag(b0), remaining);
        f.add(tag(s0), tag(b0), intervening);
        f.add(tag(s0), tag(b0), intervening, remaining);
        f.add(tag(s0), tag(b0), punctuation);
        f.add(tag(s0), tag(b0), subordinate);
        f.add(tag(s0), tag(b0), governed);
        f.add(tag(s0), tag(b0), subordinate, intervening);
        f.add(tag(s1), tag(s0), tag(b0), intervening);
        f.add(tag(s0), tag(b0), tag(b1), remaining);
        f.add(tag(s0), tag(b0), governed, punctuation);
        f.add(tag(s0), tag(b0), governed, h < 0);
        f.add(tag(s1), tag(b0), outline.sums[s0].markers != to.markers);
        f.add(tag(s0), tag(b0), s1 >= 0 && outline.sums[s1].markers != from.markers);
        Q_ASSERT(f.n <= kMaxFeatures);
        return f.n;
    }
};

// Classes : 0 empiler, 1 dépiler, puis gauche et droite pour chaque étiquette.
enum { Shift, Reduce, FirstArc };

bool legal(const State &st, int action, int labels)
{
    const int s0 = st.top();
    // Une seule racine. Avant d'absorber le dernier mot, rattacher
    // les nœuds de la pile qui attendent encore une tête à droite.
    if (action == Shift) return st.next + 1 < st.n;
    if (action == Reduce) return st.stack.size() > 2 && st.head[s0] >= 0;
    if (action < FirstArc + labels)
        return action - FirstArc != st.outline.rootId && s0 && st.head[s0] < 0;
    if (st.next + 1 == st.n && st.pending) return false;
    return (s0 == 0) == (action - FirstArc - labels == st.outline.rootId);
}

void apply(State &st, int action, int labels)
{
    const int s0 = st.top(), b0 = st.next;
    if (action == Shift) {
        ++st.pending;
        st.stack.push_back(b0);
        ++st.next;
    } else if (action == Reduce) {
        st.stack.pop_back();
    } else if (action < FirstArc + labels) {
        --st.pending;
        st.attach(b0, s0, action - FirstArc);
        st.stack.pop_back();
    } else {
        st.attach(s0, b0, action - FirstArc - labels);
        st.stack.push_back(b0);
        ++st.next;
    }
}

} // namespace

void Parser::parse(Sentence &s) const
{
    if (s.empty())
        return;
    tag(s);
    const Outline outline(s, *this);
    State st(s, m_lexicon, outline);
    const int L = int(m_labels.size());
    uint64_t f[kMaxFeatures]{};
    std::vector<float> scores(size_t(m_parser.classes()));
    while (!st.done()) {
        const int n = st.features(f);
        m_parser.score(f, n, scores.data());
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
}

void Parser::train(const std::vector<Sentence> &gold, const Confusions &confusions, int epochs, unsigned seed)
{
    std::mt19937 random(seed);
    std::uniform_real_distribution<double> unit(0, 1);
    const int T = int(m_tags.size()), L = int(m_labels.size()), C = FirstArc + 2 * L;
    if (T <= 0 || T > 32 || L == 0) qFatal("Étiquettes d’entraînement invalides");
    prepareTags();
    m_licensed.clear();
    struct Observed { uint32_t closed = 0; int total = 0, count = 0; };
    std::unordered_map<uint64_t, Observed> observed;
    for (const auto &sentence : gold)
        for (const auto &token : sentence) {
            auto &o = observed[token.hash];
            ++o.total;
            if (const auto tag = (1u << token.tag) & m_closed) {
                o.closed |= tag;
                ++o.count;
            }
        }
    for (const auto &[word, o] : observed) {
        if (!o.closed) continue;
        // « tu », « la », « it » : quand la lecture en classe fermée
        // est quasi systématique, la réciproque est elle aussi utile.
        const bool fixed = o.count >= 12 && o.count * 100 >= 99 * o.total;
        m_licensed[word] = fixed ? o.closed : (~m_closed | o.closed);
    }
    m_tagger.reset(20, T);
    m_parser.reset(20, C);
    std::vector<size_t> order(gold.size());
    std::iota(order.begin(), order.end(), 0);
    uint64_t f[kMaxFeatures]{};
    std::vector<float> scores(static_cast<size_t>(C));
    for (int epoch = 0; epoch < epochs; ++epoch) {
        std::shuffle(order.begin(), order.end(), random);
        for (size_t k : order) {
            Sentence s = gold[k];
            if (m_language == Lang::French && unit(random) < 0.5)
                corrupt(s, m_lexicon, confusions, 0.06, random);
            tag(s, &m_tagger, &gold[k]);
            const Outline outline(s, *this, unit(random) < 0.5);
            State st(s, m_lexicon, outline);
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
    std::vector<uint64_t> closed;
    const std::map<uint64_t, uint32_t> ordered(m_licensed.begin(), m_licensed.end());
    for (const auto &[word, mask] : ordered) {
        closed.push_back(word);
        closed.push_back(mask);
    }
    put(out, closed.data(), closed.size());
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
    std::vector<uint64_t> closed;
    if (!m_tagger.load(in, pos) || !m_parser.load(in, pos) || m_tagger.classes() != m_tags.size()
        || m_tagger.classes() > 32 || m_parser.classes() != FirstArc + 2 * m_labels.size()
        || !m_labels.contains(u"root"_s) || m_labels.size() < 2 || !take(in, pos, closed) || closed.size() % 2) return false;
    prepareTags();
    m_licensed.clear();
    for (size_t i = 0; i < closed.size(); i += 2)
        m_licensed.emplace(closed[i], uint32_t(closed[i + 1]));
    return true;
}

} // namespace Moteur
