// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "lexicon.h"
#include <QList>
#include <QString>
#include <array>
#include <memory>

namespace Dico {

// Une case du tableau : « que j' » + « aime ». Verbe vide : la forme n'existe pas.
struct Cell {
    QString subject, verb;
    QString text() const { return verb.isEmpty() ? QString() : subject + verb; }
};

struct Tense {
    QString name;
    QList<Cell> cells;
    bool compound = false;
};

struct Mood {
    QString name;
    QList<Tense> tenses;
};

enum class Voice { Active, WithAvoir, Pronominal, Passive };

struct Conjugation {
    QString infinitive, group, auxiliary, note;
    QList<Mood> moods;
    const Tense *tense(const QString &mood, const QString &name) const;
};

// Tableaux de conjugaison tirés des formes fléchies du lexique ; les temps
// composés, les pronoms et les élisions sont calculés.
class Conjugator {
public:
    explicit Conjugator(const Moteur::Lexicon &lexicon) : m_lexicon(lexicon) {}
    // Avec le lexique du moteur local, lu au premier appel ; nul s'il manque.
    static std::shared_ptr<const Conjugator> instance();

    bool knows(const QString &infinitive) const;
    QList<Voice> voices(const QString &infinitive) const; // la première est la plus courante
    Conjugation conjugate(const QString &infinitive, Voice voice, bool feminine = false) const;
    QStringList infinitives(const QString &form) const; // « suis » : être, suivre
    // « troisième personne du pluriel de l'indicatif présent » : analyses d'une forme pour ce lemme.
    QStringList describe(const QString &form, const QString &lemma) const;

private:
    struct Forms;
    Forms forms(const QString &infinitive) const;
    const Moteur::Lexicon &m_lexicon;
};

} // namespace Dico
