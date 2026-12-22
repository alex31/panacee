// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "issue.h"
#include <functional>

// Une alerte de Grammalecte, avec la règle qui l'a produite. `type` est vide pour l'orthographe.
struct Alert : Issue {
    QString type, rule, line;
};

// Réunit notre moteur et Grammalecte. Grammalecte lit le texte que nous avons déjà corrigé :
// il ne réagit donc plus aux fautes connues, et ne propose que ce qui manque. Notre moteur
// donne ensuite son avis sur chaque proposition.
namespace Fusion {

// Avis de 0 (la forme écrite est la bonne) à 1 (c'est la forme proposée), -1 si inconnu.
struct Proposal { qsizetype start; int length; QString form; };
using Opinions = std::function<QList<float>(const QString &text, const QList<Proposal> &)>;

// Règle trop souvent à tort, ou affaire de goût (outils/fiabilite_grammalecte.py).
bool isNoise(const QString &text, const Alert &alert);

// Écarte le bruit et ce que notre moteur juge improbable ; d'un même désaccord
// (« leurs » ou « clé »), ne garde que la correction la plus plausible.
QList<Alert> arbitrate(const QString &text, const QList<Alert> &alerts, const Opinions &opinions);

// Ajoute à nos corrections celles trouvées dans le texte corrigé, ramenées aux positions d'origine.
QList<Issue> combine(const QList<Issue> &own, const QList<Alert> &later);

} // namespace Fusion
