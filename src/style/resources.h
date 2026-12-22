// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "engine.h"
#include <QStringList>

// Lexique et analyseur du moteur local, chargés au premier appel puis partagés.
namespace Style {

struct Resources {
    explicit Resources(std::shared_ptr<const Moteur::Engine> engine);
    std::shared_ptr<const Moteur::Engine> engine; // nul si les données manquent
    Moteur::Lexicon none;
    Moteur::Parser idle{none};
    const Moteur::Lexicon &lexicon; // vide si les données manquent : les règles qui en dépendent se taisent
    const Moteur::Parser &parser;
    bool parses = false;

    int form(QStringView word) const;        // -1 si inconnu
    bool isName(int form) const;             // seulement un nom propre
    bool is(int form, Moteur::Pos pos) const;
};

const Resources &resources();

// Lignes utiles d'une table de src/style/tables, sans les commentaires.
QStringList tableLines(const QString &name);

} // namespace Style
