// SPDX-License-Identifier: GPL-3.0-or-later
#include "spelling.h"
#include <algorithm>
#include <array>

namespace Moteur {

namespace {
constexpr int kLongest = 40, kDifference = 2;

QChar base(QChar c)
{
    if (c.unicode() < 128) return c;
    const QString d = c.decomposition();
    return d.isEmpty() ? c : d.front();
}

// Distance d'édition pondérée, avec transposition de lettres adjacentes.
// Le mot saisi va de gauche à droite et les préfixes candidats de haut en bas.
struct Matrix {
    int length;
    std::array<QChar, kLongest + kDifference + 1> letter, folded;
    QChar prefix[kLongest + 1];
    float drop[kLongest + kDifference + 1];
    float cost[kLongest + 1][kLongest + kDifference + 1];
    float least[kLongest + 1];

    explicit Matrix(const QString &word) : length(int(word.size()))
    {
        least[0] = cost[0][0] = 0;
        for (int j = 1; j <= length; ++j) {
            letter[j] = word[j - 1];
            folded[j] = base(letter[j]);
            drop[j] = j > 1 && letter[j] == letter[j - 1] ? 0.4f : 1.f;
            cost[0][j] = float(j);
        }
    }

    void extend(int d, QChar y, QChar simple)
    {
        prefix[d] = y;
        const float insert = d > 1 && prefix[d - 1] == y ? 0.4f : 1.f;
        const float *prev = cost[d - 1];
        float *row = cost[d];
        float best = row[0] = float(d);
        for (int j = 1; j <= length; ++j) {
            const float change = letter[j] == y ? 0 : folded[j] == simple ? 0.3f : 1;
            row[j] = std::min({prev[j - 1] + change, row[j - 1] + drop[j], prev[j] + insert});
            if (j > 1 && d > 1 && letter[j] == prefix[d - 1] && letter[j - 1] == y)
                row[j] = std::min(row[j], cost[d - 2][j - 2] + 0.7f);
            // Une graphie phonétique sur un radical intact. Cumuler la
            // remise avec une insertion ferait concurrencer « voir » par
            // « avoir » pour « vouar ». La finale -ay peut noter -ai.
            if (y == u'i' && d > 1) {
                if (prefix[d - 1] == u'o' && j >= 3 && prev[j - 2] == 0
                    && letter[j - 1] == u'u' && letter[j] == u'a')
                    row[j] = std::min(row[j], 0.7f);
                if (prefix[d - 1] == u'a' && prev[j - 1] == 0 && letter[j] == u'y'
                    && (j == length || (j + 1 == length && letter[length] == u's')))
                    row[j] = std::min(row[j], 0.7f);
            }
            best = std::min(best, row[j]);
        }
        least[d] = best;
    }

    bool possible(int d, float limit) const
    {
        // La ligne suivante peut encore sauter celle-ci par transposition.
        return least[d] <= limit || least[d - 1] + 0.7f <= limit;
    }
};
}

void SpellingIndex::build() const
{
    // Les formes sont triées par leurs octets UTF-8. Les mots qui partagent
    // un préfixe sont donc contigus. On peut construire l'arbre en une passe.
    std::vector<int> branch;
    m_nodes.reserve(size_t(m_lexicon.size()));
    const auto close = [&](size_t common) {
        while (branch.size() > common) {
            m_nodes[branch.back()].end = int(m_nodes.size());
            branch.pop_back();
        }
    };
    for (int f = 0; f < m_lexicon.size(); ++f) {
        if (m_lexicon.form(f).frequency < 2) continue;
        const auto text = m_lexicon.text(f);
        const auto word = QString::fromUtf8(text.data(), qsizetype(text.size()));
        if (word.isEmpty() || word.size() > kLongest) continue;
        const auto size = uint8_t(word.size());
        size_t k = 0;
        while (k < size && k < branch.size() && m_nodes[branch[k]].letter == word[k]) {
            auto &node = m_nodes[branch[k++]];
            node.shortest = std::min(node.shortest, size);
            node.longest = std::max(node.longest, size);
        }
        close(k);
        for (; k < size; ++k) {
            branch.push_back(int(m_nodes.size()));
            m_nodes.push_back({-1, -1, word[k], base(word[k]), uint8_t(k + 1), size, size});
        }
        m_nodes[branch.back()].form = f;
    }
    close(0);
}

std::vector<std::pair<float, int>> SpellingIndex::nearby(const QString &word, float limit) const
{
    if (word.size() > kLongest + kDifference) return {};
    std::call_once(m_ready, [this] { build(); });
    Matrix matrix(word);
    std::vector<std::pair<float, int>> result;
    for (int i = 0; i < int(m_nodes.size());) {
        const auto &node = m_nodes[i];
        const int d = node.depth;
        if (node.shortest > matrix.length + kDifference || node.longest + kDifference < matrix.length) {
            i = node.end;
            continue;
        }
        matrix.extend(d, node.letter, node.base);
        if (!matrix.possible(d, limit)) {
            i = node.end;
            continue;
        }
        const float cost = matrix.cost[d][matrix.length];
        if (node.form >= 0 && cost <= limit && std::abs(matrix.length - d) <= kDifference)
            result.emplace_back(cost, node.form);
        ++i;
    }
    return result;
}

float SpellingIndex::distance(const QString &word, const QString &candidate, float limit)
{
    const int size = int(candidate.size());
    if (size > kLongest || std::abs(word.size() - size) > kDifference) return 99;
    Matrix matrix(word);
    for (int d = 1; d <= size; ++d) {
        matrix.extend(d, candidate[d - 1], base(candidate[d - 1]));
        if (!matrix.possible(d, limit)) return 99;
    }
    return matrix.cost[size][matrix.length];
}

} // namespace Moteur
