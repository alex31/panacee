// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <QByteArray>
#include <QString>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

// Une instance par langue. L’origine des données figure dans le README.
namespace Moteur {

enum Pos : uint8_t { Noun, Adj, Verb, Adv, Det, Pron, Prep, Conj, Name, OtherPos };

// Genre et nombre sont des ensembles : « rouge » est Masc|Fem.
enum Gn : uint8_t { Masc = 1, Fem = 2, Sing = 4, Plur = 8 };

enum Mode : uint16_t {
    Inf = 1, PresPart = 2, PastPart = 4, Pres = 8, Imperf = 16, Past = 32, Fut = 64, Cond = 128,
    SubjPres = 256, SubjImp = 512, Imper = 1024,
    Finite = Pres | Imperf | Past | Fut | Cond | SubjPres | SubjImp | Imper,
};

// Constructions du verbe, d'après le lexique.
enum Valence : uint8_t { WithEtre = 1, Transitive = 2, Intransitive = 4, Indirect = 8, Pronominal = 16, OnlyPronominal = 32 };

struct Analysis {
    uint32_t lemma;
    uint16_t modes;
    uint8_t pos;
    uint8_t gn;
    uint8_t persons; // bits 0 à 5 : 1sg 2sg 3sg 1pl 2pl 3pl
    uint8_t valence; // pour un verbe, voir Valence
    uint16_t reserved = 0; // remplir aussi les deux octets d’alignement dans les fichiers
};

struct Form {
    uint32_t text;     // position dans m_strings
    uint32_t sound;    // identifiant de prononciation
    uint32_t analyses; // première analyse
    uint8_t count;
    uint8_t frequency; // indice de 0 à 9
    uint16_t countable = 0; // emploi prédicatif dénombrable attesté en anglais
};

static_assert(sizeof(Analysis) == 12 && sizeof(Form) == 16);

class Lexicon {
public:
    bool build(const QString &tsvPath, QString *error); // depuis le lexique d'origine
    QByteArray save() const;
    bool load(const QByteArray &data);

    int find(std::string_view lowercase) const; // -1 si inconnu
    int size() const { return int(m_forms.size()); }
    const Form &form(int i) const { return m_forms[i]; }
    std::string_view text(int i) const { return m_strings.data() + m_forms[i].text; }
    std::string_view lemma(uint32_t id) const { return m_strings.data() + id; }
    // Un mot inconnu (-1) n'a aucune analyse.
    const Analysis *begin(int i) const { return i < 0 ? nullptr : m_analyses.data() + m_forms[i].analyses; }
    const Analysis *end(int i) const { return i < 0 ? nullptr : begin(i) + m_forms[i].count; }

    // Formes d'un même lemme, et formes qui se prononcent pareil.
    std::pair<const int *, const int *> lemmaForms(uint32_t lemma) const;
    std::pair<const int *, const int *> soundForms(uint32_t sound) const;

private:
    void index();
    std::vector<char> m_strings;
    std::vector<Form> m_forms; // triées par texte
    std::vector<Analysis> m_analyses;
    std::vector<std::pair<uint32_t, uint32_t>> m_lemmaKeys, m_soundKeys; // clé, début
    std::vector<int> m_lemmaForms, m_soundForms;
};

} // namespace Moteur
