// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "lexicon.h"
#include <QString>

namespace Moteur {

// Mots que l'on sait exister sans connaître leur grammaire : on ne les signale pas, c'est tout.
class Words {
public:
    // `sorted` : un mot par ligne, dans l'ordre des octets ; `added` : ajouts faits à la main, « # » pour un commentaire.
    void load(QByteArray sorted, const QString &added);
    // Dans une des listes, ou composé d'un préfixe et d'un mot du lexique (« postélectoral »).
    bool knows(const QString &word, const Lexicon &lexicon) const;

private:
    bool listed(std::string_view word) const;
    QByteArray m_text;
    std::vector<std::string_view> m_words; // dans m_text
    std::vector<std::string> m_added;      // triés
};

} // namespace Moteur
