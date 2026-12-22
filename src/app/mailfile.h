// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "connector.h"

// Courriel en cours de rédaction, confié dans un fichier par un logiciel comme Claws Mail
// (« éditeur externe »). Seul ce que l'utilisateur écrit est montré : ni citations, ni
// signature, ni message transféré. Le reste du fichier n'est jamais modifié.
class MailFile : public Connector {
    Q_OBJECT
public:
    explicit MailFile(const QString &application, QObject *parent = nullptr);
    bool open(const QString &path, QString *error);
    QString text() const { return m_own; }
    bool replace(const QList<Issue> &changes, QString *error) override;

private:
    QString m_path, m_all, m_own;
    QList<qsizetype> m_positions; // place dans le fichier de chaque caractère montré
};
