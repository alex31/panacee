// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "corrector.h"
#include <array>

namespace Moteur {

// Choisir une expression à partir de son contexte masqué. Une variante
// peut occuper plusieurs jetons, y compris les contractions et élisions.
class Usage {
public:
    Usage(const Lexicon &lexicon, Lang language);
    bool load(const QByteArray &bytes);
    std::vector<Finding> check(const QString &text) const;
    QByteArray train(const QStringList &paths);

private:
    static constexpr int kChoices = 4, kFeatures = 22;
    static constexpr int kRows = 1 << 22, kScale = 16;
    using Features = std::array<uint32_t, kFeatures>;
    using Row = std::array<int8_t, kChoices>;
    struct Group {
        QStringList variants;
        float cutoff = 0;
    };
    struct Variant {
        int group, choice;
        Sentence words;
    };
    struct Prediction { int best; float margin; };
    const Variant *match(const Sentence &s, int i) const;
    Features features(const Sentence &s, int from, int to, int group) const;
    Prediction predict(int group, const Features &f) const;
    bool supported(const Sentence &s, int i, const Variant &match, int best, float margin) const;
    bool plausible(const Sentence &s, int i, const Variant &match, int best) const;
    const Lexicon &m_lexicon;
    Lang m_language;
    std::vector<Group> m_groups;
    std::unordered_map<uint64_t, std::vector<Variant>> m_index;
    std::vector<Row> m_weights;
    uint64_t m_signature = 0;
};

} // namespace Moteur
