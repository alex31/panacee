// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "provider.h"
#include "textedit.h"
#include <QObject>
#include <memory>

// Traite un texte complet : le découpe, envoie plusieurs morceaux à la fois et
// livre les résultats au fil de l'eau.
class CheckSession : public QObject {
    Q_OBJECT
public:
    using QObject::QObject;

    void check(std::shared_ptr<Provider> provider, const QString &text);
    void rewrite(std::shared_ptr<Provider> provider, const QString &text, const QString &directive);
    void cancel();
    bool running() const { return m_provider != nullptr; }
    const QList<TextEdit::Chunk> &chunks() const { return m_chunks; }

signals:
    // Positions relatives au début du morceau.
    void chunkChecked(int index, const CheckResult &result);
    void progress(int done, int total);
    void rewritten(const QString &text);
    // `failure` est vide si tout a réussi ; `cost` est négatif si le tarif est inconnu.
    void finished(const QString &failure, double cost);

private:
    void begin(std::shared_ptr<Provider> provider, QList<TextEdit::Chunk> chunks);
    void launchNext();
    void chunkEnded(const Usage &usage, const QString &failure);

    std::shared_ptr<Provider> m_provider;
    QList<TextEdit::Chunk> m_chunks;
    QStringList m_rewritten;
    QString m_text, m_directive, m_failure;
    Usage m_usage;
    int m_next = 0, m_done = 0;
    quint64 m_generation = 0; // invalide les réponses d'une session annulée
};
