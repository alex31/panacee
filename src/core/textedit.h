// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "issue.h"

namespace TextEdit {

// Position de `error` dans `text`, à l'intérieur de `excerpt` si celui-ci est
// retrouvé. Ignore les zones déjà prises par `used`. Retourne -1 en cas d'échec.
qsizetype locate(const QString &text, const QString &excerpt, const QString &error,
                 const QList<Issue> &used = {});

// Réduit une correction à ses changements minimaux, mot à mot.
QList<Issue> atomize(const Issue &issue);

// Ne garde que les lettres qui changent : « pomme » → « pommes » devient l'ajout d'un « s ».
Issue shrink(Issue issue);

// Applique à text[from, to[ les corrections entièrement contenues dans cet intervalle.
QString apply(const QString &text, QList<Issue> issues, qsizetype from, qsizetype to);
QString apply(const QString &text, const QList<Issue> &issues);

// Rend à un texte produit par le modèle l'apostrophe droite de l'auteur, s'il
// n'utilise pas la courbe.
QString keepApostrophes(const QString &original, QString produced);

// Découpe un long texte en fins de paragraphe (à défaut, de phrase).
struct Chunk { qsizetype start; QString text; };
QList<Chunk> split(const QString &text, qsizetype maxLength);

} // namespace TextEdit
