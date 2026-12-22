// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "issue.h"
#include <QJsonObject>
#include <QObject>
#include <QSocketNotifier>

// Dialogue avec une extension de navigateur (« native messaging ») : des messages
// JSON précédés de leur taille sur 4 octets, sur deux descripteurs de fichier.
//
//   extension -> Panacée : {"type":"corriger","texte":"...","titre":"...",
//                          "selection":{"debut","longueur"}}   (facultatif)
//   Panacée -> extension : {"type":"remplacer","modifications":[{"debut","longueur","texte"}]}
//   extension -> Panacée : {"type":"fait"} ou {"type":"erreur","message":"..."}
class Connector : public QObject {
    Q_OBJECT
public:
    Connector(int input, int output, QObject *parent = nullptr);
    bool connected() const { return m_connected; }
    // Retourne faux si le message ne peut pas partir (trop gros, navigateur fermé).
    bool replace(const QList<Issue> &changes, QString *error);

signals:
    void textReceived(const QString &text, const QString &title, int selectionStart, int selectionLength);
    void replaced();
    void refused(const QString &message);
    void disconnected();

private:
    void readAvailable();
    void handle(const QJsonObject &message);
    void drop();

    int m_input, m_output;
    bool m_connected = true;
    QByteArray m_buffer;
    QSocketNotifier m_notifier;
};
