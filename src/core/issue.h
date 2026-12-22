// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <QList>
#include <QString>
#include <QStringList>

// Une correction proposée, positionnée dans le texte d'origine (unités UTF-16).
struct Issue {
    qsizetype start = -1;
    qsizetype length = 0;
    QString error;
    QString correction; // égal à `error` si la faute est signalée sans remède connu
    QString category;
    QString explanation;
    QStringList alternatives = {}; // autres corrections possibles
    qsizetype end() const { return start + length; }
};

struct Usage {
    qint64 input = 0;      // total, cache compris
    qint64 cached = 0;
    qint64 output = 0;     // total, raisonnement compris
    qint64 reasoning = 0;
    Usage &operator+=(const Usage &o)
    {
        input += o.input; cached += o.cached;
        output += o.output; reasoning += o.reasoning;
        return *this;
    }
};

struct CheckResult {
    QString failure;             // vide si la requête a réussi
    QString notice;              // limite à signaler à l'utilisateur, sans être un échec
    QList<Issue> issues;         // triées par position, sans chevauchement
    QList<Issue> unlocated;      // proposées par le moteur mais introuvables dans le texte
    Usage usage;
    qint64 elapsedMs = 0;
    bool ok() const { return failure.isEmpty(); }
};
