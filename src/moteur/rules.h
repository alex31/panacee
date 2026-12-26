// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "corrector.h"
#include <QHash>
#include <QRegularExpression>
#include <functional>

namespace Moteur {

// Règles écrites à la main, lues dans data/moteur/regles.txt (sa syntaxe y est expliquée) :
// locutions figées, et motifs sur les mots, leurs lemmes et leurs natures.
class Rules {
public:
    Rules(const Lexicon &lexicon, const Parser &parser, Lang language = Lang::French)
        : m_lexicon(lexicon), m_parser(parser), m_language(language) {}
    bool load(const QString &text, QString *error);
    // Fautes trouvées, triées et sans chevauchement. `names` reçoit l'identifiant de chaque règle.
    std::vector<Finding> check(const QString &text, QStringList *names = nullptr) const;
    // Remet les suggestions de la seconde passe aux positions du texte initial.
    std::vector<Finding> checkThen(const QString &text, const std::function<std::vector<Finding>(const QString &)> &second) const;
    static std::vector<Finding> afterEdits(const QString &text, std::vector<Finding> found,
                                           const std::function<std::vector<Finding>(const QString &)> &rest);
    // Tournures justes, à laisser telles quelles : [début, fin[ de chacune.
    std::vector<std::pair<int, int>> correct(const QString &text) const;
    int size() const { return int(m_patterns.size() + m_phrases.size()); }

private:
    enum AtomKind { Word, Lemma, Tag, Trait };
    struct Atom { AtomKind kind; bool negated = false; QSet<QByteArray> values; QStringList tags; };
    struct Item {
        std::vector<std::vector<Atom>> choices; // l'une des suites, toutes conditions vraies
        QString name;
        bool optional = false, repeated = false;
        bool start = false, end = false; // bord de phrase ; avec d'autres choix, « ou bien la fin »
        bool lookaround() const;     // que des négations : le bord de phrase convient aussi
    };
    struct Pattern {
        QString id, category, explanation;
        std::vector<Item> items;
        int open = 0, close = 0;     // éléments remplacés : [open, close[
        QStringList corrections;
    };
    struct Phrase { QString category, explanation; QStringList corrections; };
    struct Match { int first = 0, last = 0; QHash<QString, int> named; };

    bool parsePattern(const QString &source, Pattern &p, QString *error) const;
    bool matches(const Atom &a, const Sentence &s, int i) const;
    bool trait(const QByteArray &name, const Sentence &s, int i) const;
    bool match(const Sentence &s, const Pattern &p, size_t item, int at, Match &m) const;
    // Appelle `found` pour chaque endroit où un motif convient.
    void scan(const Sentence &s, const std::vector<Pattern> &patterns, const std::function<void(const Pattern &, const Match &)> &found) const;
    QString fill(const QString &pattern, const Sentence &s, const Match &m) const;
    QString inflect(const Sentence &s, int i, const QString &how, const Match &m) const;
    uint8_t genderNumber(const Sentence &s, int i) const;

    const Lexicon &m_lexicon;
    const Parser &m_parser;
    Lang m_language;
    std::vector<Pattern> m_patterns, m_exceptions;
    QHash<QString, QSet<QByteArray>> m_sets;
    QHash<QString, Phrase> m_phrases;
    QRegularExpression m_anyPhrase;
};

} // namespace Moteur
