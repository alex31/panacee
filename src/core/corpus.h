// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "issue.h"
#include <QStringList>

// Une phrase de test. Dans le fichier : id<TAB>thème<TAB>texte, où chaque faute
// s'écrit {fautif=>juste|autre forme juste}. Sans accolades, la phrase est
// correcte et toute correction proposée est une fausse alerte.
struct TestCase {
    struct Expected {
        qsizetype start;
        qsizetype length;
        QStringList accepted;
    };
    QString id, theme, text;
    QList<Expected> expected;
};

struct Score {
    int expected = 0;     // fautes présentes
    int corrected = 0;    // repérées et bien corrigées
    int detected = 0;     // repérées mais mal corrigées
    int falseAlarms = 0;  // corrections hors de toute faute
    QStringList details;
    int missed() const { return expected - corrected - detected; }
    Score &operator+=(const Score &o);
};

namespace Corpus {
bool parseLine(const QString &line, TestCase *out, QString *error);
QList<TestCase> load(const QString &path, QString *error);
Score score(const TestCase &test, const QList<Issue> &issues);
}
