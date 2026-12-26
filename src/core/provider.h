// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "textedit.h"
#include <functional>

struct RewriteResult {
    QString failure; // vide si la requête a réussi
    QString text;
    Usage usage;
    bool ok() const { return failure.isEmpty(); }
};

// Moteur de correction. Chaque fournisseur (OpenAI, modèle local...) l'implémente.
// Détruire le moteur abandonne les requêtes en cours.
class Provider {
public:
    using CheckCallback = std::function<void(const CheckResult &)>;
    using RewriteCallback = std::function<void(const RewriteResult &)>;
    virtual ~Provider() = default;
    virtual QString name() const = 0;
    // Le moteur local peut conserver une phrase au-delà de la taille cible.
    virtual QList<TextEdit::Chunk> checkChunks(const QString &text, qsizetype target) const { return TextEdit::split(text, target); }
    // `context` : texte qui précède, donné pour la compréhension et jamais corrigé.
    virtual void check(const QString &text, const QString &context, CheckCallback done) = 0;
    // Réécrit `text` selon une directive libre (« plus poli », « style administratif »...).
    virtual void rewrite(const QString &text, const QString &directive, RewriteCallback done) = 0;
    // Coût en dollars, ou une valeur négative si le tarif est inconnu.
    virtual double cost(const Usage &usage) const = 0;
};
