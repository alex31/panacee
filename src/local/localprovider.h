// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "grammalecte.h"
#include "provider.h"

// Correction hors ligne : rien ne quitte l'ordinateur. Français et anglais.
// Grammalecte complète seulement les passages français, s’il est installé.
class LocalProvider : public Provider {
public:
    enum Parts { Both, OwnOnly, GrammalecteOnly }; // pour les mesures
    explicit LocalProvider(const QString &grammalectePath = {}, Parts parts = Both);
    QString name() const override;
    QList<TextEdit::Chunk> checkChunks(const QString &text, qsizetype target) const override;
    void check(const QString &text, const QString &context, CheckCallback done) override;
    void rewrite(const QString &text, const QString &directive, RewriteCallback done) override;
    double cost(const Usage &) const override { return 0; }

    static bool looksEnglish(const QString &text);

private:
    struct Own { QList<Issue> issues; bool available = false; };
    static Own ownIssues(const QString &text, bool english);
    void checkPassage(const QString &text, bool english, CheckCallback done);
    void complete(const QString &text, const Own &own, std::function<void(const CheckResult &)> done);
    Grammalecte m_grammalecte;
    Parts m_parts;
    bool m_grammalecteMissing = false; // inutile de relancer Python à chaque morceau
};
