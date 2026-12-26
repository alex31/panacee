// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "associations.h"
#include "subject.h"
#include "spelling.h"
#include "words.h"
#include <functional>
#include <string>
#include <unordered_map>

namespace Moteur {

struct Finding {
    int start = 0, length = 0;
    QString error, correction, category, explanation;
    QStringList alternatives;
    float confidence = 0;
};

// Types de fautes, chacun avec son seuil de décision.
enum Kind { Homophone, Determiner, Person, Tense, InfOrPart, Agreement, NounNumber, OtherKind, KindCount };

// Pour chaque mot, compare la forme écrite aux formes que l'on confond avec elle,
// d'après le contexte et les accords lus dans l'arbre. Classement log-linéaire
// entraîné sur des phrases justes où l'on a glissé des fautes (« error
// inflation », Rozovskaya et Roth).
class Corrector {
public:
    Corrector(const Lexicon &lexicon, const Confusions &confusions, const Parser &parser);

    // Meilleure autre forme, probabilité que la forme écrite soit fausse, et indices qui appuient la correction.
    struct Choice { int form = -1; float confidence = 0; float written = 1; uint32_t pattern = 0; bool certain = false; std::vector<std::pair<float, int>> ranking; };
    // Meilleure forme pour le mot i d'une phrase déjà analysée.
    Choice choose(const Sentence &s, int i) const;
    std::vector<Choice> choices(const Sentence &s, const Sentence *changed = nullptr) const;
    void loadAssociations(const QByteArray &data) { m_associations.load(data); }
    void setKnownWords(const Words *words) { m_known = words; }
    bool eligible(const Sentence &s, int i) const;
    std::vector<Finding> check(const QString &text) const;
    // Avis sur une correction venue d'ailleurs : de 0 (la forme écrite est la bonne) à 1 (c'est
    // la forme proposée) ; -1 si ce n'est pas un mot seul, ou si l'on ne sait pas comparer.
    struct Proposal { qsizetype start; int length; QString form; };
    struct Opinion {
        float support = -1;
        int gap = -1; // mots entre la forme et son donneur d'accord, -1 si inconnu
    };
    std::vector<Opinion> opinions(const QString &text, const std::vector<Proposal> &proposals) const;
    // Poids de chaque trait, pour comprendre une décision.
    std::vector<float> weights(const Sentence &s, int i, int candidate) const;
    Kind kind(int written, int candidate) const;
    bool accepts(const Choice &c) const { return c.form >= 0 && (c.certain || c.confidence > threshold(c.pattern)); }

    struct TrainingText { QString clean, noisy; };
    void train(const std::vector<TrainingText> &sentences, int epochs, double errorRate, int threads, double dropout = 0);
    void prune(float smallest);
    // Un seuil par situation (type de faute et indices) ; à défaut, celui de sa famille.
    static uint32_t similar(uint32_t pattern) { return pattern | 0xffff00u; } // même nombre d'indices
    static uint32_t clearness(uint32_t pattern) { return (pattern & 0xff000080u) | 0xffff7eu; } // même type, désaccord net ou non
    static uint32_t family(uint32_t pattern) { return pattern | 0xffffffu; }
    void setThresholds(std::unordered_map<uint32_t, float> t) { m_thresholds = std::move(t); }
    float threshold(uint32_t pattern) const;
    void save(QByteArray &out) const;
    bool load(const QByteArray &in, qsizetype &pos);

private:
    struct Context;
    struct Readings;
    int imposedMood(const Context &c, int written, const std::vector<std::pair<float, int>> &ranking) const;
    bool unmistakable(const Sentence &s, int subject, int verb) const;
    bool adjacentSubject(const Sentence &s, int subject, int i) const;
    int moodAfter(const Sentence &s, int j) const;
    int moodOfMain(const Sentence &s, int i) const;
    Context contextOf(const Sentence &s, const Links &links, int i) const;
    int features(const Context &c, int candidate, int written, uint64_t *out) const;
    float score(const Context &c, int candidate, int written) const;
    Choice choose(const Sentence &s, const Links &links, int i) const;
    std::vector<std::pair<float, int>> spelling(const Sentence &s, const Links &links, int i) const;
    void explain(const Sentence &s, const Links &links, int i, int form, Finding &f) const;
    size_t slot(uint64_t f) const { return size_t((f * 0x9e3779b97f4a7c15ull) >> m_shift); }

    const Lexicon &m_lexicon;
    const Confusions &m_confusions;
    const Parser &m_parser;
    struct Evidence { int repaired = 0, broken = 0, mood = 0; bool clear = false; uint32_t code = 0; };
    // Désaccords que le candidat répare ou crée, source par source.
    Evidence evidence(const Context &c, int written, int candidate) const;
    std::vector<uint64_t> m_signatures, m_verbSignatures; // résumé grammatical de chaque forme, et comme verbe seulement
    std::vector<float> m_weights, m_squares;
    std::vector<uint8_t> m_seen; // un trait trop rare n'est que du bruit
    std::vector<int8_t> m_packed;
    float m_unit = 1;
    std::unordered_map<uint32_t, float> m_thresholds;
    Associations m_associations;
    SpellingIndex m_spelling{m_lexicon};
    const Words *m_known = nullptr;
    int m_shift = 64 - 25;
    struct {
        int nsubj, nsubjPass, explSubj, expl, det, amod, obj, cop, aux, auxPass, auxTense, relcl, acl, conj, cc, propn, punct,
            nummod, mark, xcase;
        int adp, noun, propnTag, infinitive, present;
        std::vector<bool> verbal, participle; // natures de verbe
    } m_ids{};
    void resolveIds();
    std::unordered_map<std::string, std::pair<uint8_t, uint8_t>> m_pronouns; // personnes, genre et nombre
};

} // namespace Moteur
