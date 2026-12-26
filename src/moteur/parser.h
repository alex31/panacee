// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "sentence.h"
#include <QStringList>
#include <random>
#include <memory>

namespace Moteur {

// Modèle linéaire à traits hachés : une ligne de poids par trait, une colonne par classe.
class LinearModel {
public:
    void reset(int bits, int classes);
    int classes() const { return m_classes; }
    void score(const uint64_t *features, int n, float *out) const;
    // Perceptron moyenné : +1 pour la bonne classe, -1 pour la classe choisie.
    void update(const uint64_t *features, int n, int good, int bad);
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

// Étiqueteur puis analyseur en dépendances « arc-eager », gloutons, entraînés avec
// l'oracle dynamique de Goldberg et Nivre (COLING 2012).
class Parser {
public:
    explicit Parser(const Lexicon &lexicon, Lang language = Lang::French) : m_lexicon(lexicon), m_language(language) {}
    void parse(Sentence &s) const;
    // Modèle entraîné aussi sur des accords à distance. Le jeu d'étiquettes
    // doit être strictement identique à celui du correcteur.
    bool loadAgreementModel(const QByteArray &data);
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
    int tagFeatures(const Sentence &s, int i, uint64_t *out) const;
    void tag(Sentence &s) const;
    void restoreMainClause(Sentence &s) const;
    const Lexicon &m_lexicon;
    Lang m_language;
    QStringList m_tags, m_labels;
    LinearModel m_tagger, m_parser;
    std::unique_ptr<Parser> m_agreements;
};

// Remplace quelques mots par une forme que l'on confond avec eux.
void corrupt(Sentence &s, const Lexicon &lexicon, const Confusions &confusions, double rate, std::mt19937 &random);

} // namespace Moteur
