// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "issue.h"

// Typographie et style du français. Tout y est facultatif : l'utilisateur choisit.
// À appeler sur le texte entier, et non morceau par morceau : plusieurs règles
// (habitudes du texte, répétitions) ont besoin de voir l'ensemble. Fonctions pures,
// utilisables depuis plusieurs fils ; les positions sont en unités UTF-16.
namespace Style {

// Une convention invisible à l'œil (espace insécable, apostrophe courbe, « … » en un
// seul caractère) ne mérite pas 200 lignes de remarques.
enum class Habit {
    Never,
    Auto,   // endroit par endroit s'il y en a peu ou si le texte suit déjà la convention ; sinon une seule remarque
    Always, // endroit par endroit, sans limite
};

struct Typography {
    Habit nonBreaking = Habit::Auto; // espace ordinaire là où il faut une insécable
    Habit apostrophes = Habit::Auto; // droite → courbe ; muet si le texte n'en a aucune courbe
    Habit ellipsis = Habit::Auto;    // « ... » → « … »
    int few = 5;                     // au-delà, Habit::Auto résume
    static constexpr Typography everything() { return {Habit::Always, Habit::Always, Habit::Always, 0}; }
};

struct Options {
    bool typography = true;
    bool repetitions = true;
    bool longSentences = true;
    bool pleonasms = true;
    bool heavy = true;      // tournures lourdes, cascades, passif en excès
    bool anglicisms = true;
    int longSentenceWords = 40;
};

// Corrections applicables d'un clic. Les appliquer toutes puis recommencer ne change plus rien.
// Insécables : U+00A0 avant « : », dans les guillemets et entre un nombre et son unité ;
// U+202F (fine) avant « ; », « ! », « ? » et entre les tranches de trois chiffres.
QList<Issue> typography(const QString &text, const Typography &options = {});

// Remarques. `correction` est égal à `error` s'il n'y a rien à remplacer d'office ;
// `alternatives` propose alors, si possible, d'autres tournures.
QList<Issue> style(const QString &text, const Options &options = {});

// Les deux, selon les options, triées et sans chevauchement.
QList<Issue> check(const QString &text, const Options &options = {}, const Typography &typography = {});

} // namespace Style
