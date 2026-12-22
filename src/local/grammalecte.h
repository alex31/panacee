// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "fusion.h"
#include <QHash>
#include <QObject>
#include <QProcess>
#include <functional>

// Pilote Grammalecte (Python, GPLv3) dans un processus à part, gardé ouvert.
class Grammalecte : public QObject {
    Q_OBJECT
public:
    using Callback = std::function<void(const QList<Alert> &, const QString &failure)>;
    // `path` : dossier contenant le module, ou vide pour celui du système.
    explicit Grammalecte(const QString &path = {}, QObject *parent = nullptr);
    ~Grammalecte() override;
    void check(const QString &text, Callback done);
    void warmUp(); // lance le processus d'avance : Python est lent à démarrer

private:
    void readAnswers();
    void failAll(const QString &why);

    QString m_path;
    QProcess m_process;
    QHash<int, std::pair<QString, Callback>> m_pending;
    int m_nextId = 1;
};
