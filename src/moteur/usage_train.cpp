// SPDX-License-Identifier: GPL-3.0-or-later
#include "usage.h"
#include <QDataStream>
#include <QFile>
#include <QTextStream>
#include <algorithm>
#include <cmath>

namespace Moteur {

QByteArray Usage::train(const QStringList &paths)
{
    struct Example { Features features; int group, right; };
    std::vector<Example> train, held;
    std::vector<uint8_t> support(kRows);
    QTextStream log(stdout);
    for (const auto &path : paths) {
        QFile input(path);
        if (!input.open(QIODevice::ReadOnly)) qFatal("Impossible de lire %s", qPrintable(path));
        int index = 0;
        while (!input.atEnd()) {
            const QByteArray line = input.readLine().trimmed();
            const bool reserve = index++ % 20 == 0;
            if (line.size() < 5 || line.size() > 900) continue;
            for (const auto &s : tokenize(QString::fromUtf8(line), m_lexicon, m_language))
                for (int i = 0; i < int(s.size()); ++i) {
                    const auto v = match(s, i);
                    if (!v) continue;
                    const int end = i + int(v->words.size());
                    const auto f = features(s, i, end, v->group);
                    (reserve ? held : train).push_back({f, v->group, v->choice});
                    if (!reserve)
                        for (auto id : f) if (support[id] < 6) ++support[id];
                    i = end - 1;
                }
        }
        log << path << " : " << train.size() << " contextes, " << held.size() << " réservés" << Qt::endl;
    }
    if (train.empty() || held.empty()) qFatal("Corpus d'usage vide");
    // Régression logistique multinomiale, optimisation AdaGrad. On apprend
    // le contexte commun à toutes les substitutions de la même famille.
    using Floats = std::array<float, kChoices>;
    std::vector<Floats> weights(kRows), squares(kRows);
    std::mt19937 random(17);
    for (int epoch = 0; epoch < 4; ++epoch) {
        std::shuffle(train.begin(), train.end(), random);
        for (const auto &[f, group, right] : train) {
            const int count = int(m_groups[group].variants.size());
            Floats scores{};
            for (auto id : f)
                if (support[id] >= 6)
                    for (int j = 0; j < count; ++j) scores[j] += weights[id][j];
            const float top = *std::max_element(scores.begin(), scores.begin() + count);
            float sum = 0;
            for (int j = 0; j < count; ++j) sum += scores[j] = std::exp(scores[j] - top);
            for (int j = 0; j < count; ++j) {
                const float g = float(j == right) - scores[j] / sum;
                if (std::abs(g) < 0.0001f) continue;
                for (auto id : f) {
                    if (support[id] < 6) continue;
                    squares[id][j] += g * g;
                    weights[id][j] += 0.18f * g / std::sqrt(0.1f + squares[id][j]);
                }
            }
        }
    }
    m_weights.resize(kRows);
    for (int i = 0; i < kRows; ++i)
        for (int j = 0; j < kChoices; ++j)
            m_weights[i][j] = int8_t(std::lround(std::clamp(kScale * weights[i][j], -127.f, 127.f)));

    // Seuil sur les phrases réservées. Comme l'expression est masquée, une
    // prédiction correcte répare chacune des autres variantes injectées.
    // Une erreur sur la phrase d'origine est une fausse alerte potentielle.
    QByteArray bytes;
    QDataStream out(&bytes, QIODevice::WriteOnly);
    out << quint64(m_signature);
    for (int g = 0; g < int(m_groups.size()); ++g) {
        auto &group = m_groups[g];
        std::vector<float> errors, hits;
        for (const auto &e : held) {
            if (e.group != g) continue;
            const auto p = predict(g, e.features);
            (p.best == e.right ? hits : errors).push_back(p.margin);
        }
        std::sort(errors.begin(), errors.end(), std::greater<>());
        const auto limit = (errors.size() + hits.size()) / 5000;
        group.cutoff = limit < errors.size() ? std::max(5.5f, errors[limit] + 0.001f) : 5.5f;
        const auto fixes = std::count_if(hits.begin(), hits.end(), [&](float v) { return v >= group.cutoff; });
        log << group.variants.join(u'/') << '\t' << hits.size() + errors.size() << '\t' << fixes << '\t' << group.cutoff << Qt::endl;
        out << group.cutoff;
    }
    out.writeRawData(reinterpret_cast<const char *>(m_weights.data()), kRows * sizeof(Row));
    return bytes;
}

} // namespace Moteur
