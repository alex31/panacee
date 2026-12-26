// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "sentence.h"
#include <QStringList>
#include <random>
#include <unordered_map>

namespace Moteur {

// Modèle linéaire à traits hachés : une ligne de poids par trait, une colonne par classe.
class LinearModel {
public:
    void reset(int bits, int classes);
    int classes() const { return m_classes; }
    void score(const uint64_t *features, int n, float *out) const;
    // Perceptron moyenné : +1 pour la bonne classe, -1 pour la classe choisie.
    void update(const uint64_t *features, int n, int good, int bad);
    void add(const uint64_t *features, int n, int column, float delta);
    void tick() { ++m_step; }
    void average();
    void save(QByteArray &out) const;
    bool load(const QByteArray &in, qsizetype &pos);

private:
    size_t row(uint64_t f) const { return size_t((f * 0x9e3779b97f4a7c15ull) >> m_shift); }
    int m_classes = 0, m_shift = 64;
    float m_step = 1;
    std::vector<float> m_weights, m_sums; // entraînement
    std::vector<int32_t> m_index;         // usage : trait -> ligne compacte, ou -1
    std::vector<int8_t> m_packed;
    float m_scale = 1;
};

struct GoldSentence { Sentence tokens; }; // tag, head et label sont ceux du corpus

// Étiqueteur séquentiel puis analyseur en dépendances « arc-eager » entraîné avec
// l'oracle dynamique de Goldberg et Nivre (COLING 2012).
class Parser {
public:
    explicit Parser(const Lexicon &lexicon, Lang language = Lang::French) : m_lexicon(lexicon), m_language(language) {}
    Lang language() const { return m_language; }
    void parse(Sentence &s) const;
    void train(const std::vector<Sentence> &gold, const Confusions &confusions, int epochs, unsigned seed);

    int tagId(const QString &t);     // crée au besoin, pendant l'entraînement
    int labelId(const QString &l);
    int findTag(const QString &t) const { return int(m_tags.indexOf(t)); }
    int findLabel(const QString &l) const { return int(m_labels.indexOf(l)); }
    const QStringList &tags() const { return m_tags; }
    const QStringList &labels() const { return m_labels; }

    void save(QByteArray &out) const;
    bool load(const QByteArray &in, qsizetype &pos);

private:
    void prepareTags();
    uint32_t possibleTags(const Token &word, const Token *next) const;
    void tag(Sentence &s, LinearModel *training = nullptr, const Sentence *gold = nullptr) const;
    const Lexicon &m_lexicon;
    Lang m_language;
    QStringList m_tags, m_labels;
    LinearModel m_tagger, m_parser;
    uint32_t m_closed = 0, m_finite = 0, m_auxiliary = 0, m_names = 0, m_infinitive = 0, m_cardinal = 0, m_punctuation = 0;
    std::unordered_map<uint64_t, uint32_t> m_licensed;
};

// Remplace quelques mots par une forme que l'on confond avec eux.
void corrupt(Sentence &s, const Lexicon &lexicon, const Confusions &confusions, double rate, std::mt19937 &random);

} // namespace Moteur
