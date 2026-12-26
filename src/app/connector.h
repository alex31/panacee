// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "issue.h"
#include <QJsonObject>
#include <QObject>
#include <QSocketNotifier>

// Application d'où vient le texte, et où il retourne une fois corrigé.
class Connector : public QObject {
    Q_OBJECT
public:
    using QObject::QObject;
    QString application() const { return m_application; } // « Firefox », « Claws Mail »…
    // Les modifications portent sur le texte reçu. Faux si elles ne peuvent pas partir.
    // Sinon, `replaced` ou `refused` suit.
    virtual bool replace(const QList<Issue> &changes, QString *error) = 0;
    // Rend la main sans rien remplacer. Faux si l'autre application attend la fin du programme.
    virtual bool detach() { return false; }

signals:
    void textReceived(const QString &text, const QString &title, int selectionStart, int selectionLength);
    void progressed(); // le retour avance : un long document prend du temps
    void replaced();
    void refused(const QString &message);
    void disconnected();

protected:
    QString m_application;
};

// Dialogue avec l'extension de Firefox ou de Thunderbird (« native messaging ») : des messages
// JSON précédés de leur taille sur 4 octets, sur deux descripteurs de fichier.
//
//   extension -> Panacée : {"type":"corriger","application":"Firefox","texte":"...","titre":"...",
//                          "selection":{"debut","longueur"}}   (facultatif)
//   Panacée -> extension : {"type":"remplacer","modifications":[{"debut","longueur","texte"}]}
//   extension -> Panacée : {"type":"fait"} ou {"type":"erreur","message":"..."}
class ExtensionConnector : public Connector {
    Q_OBJECT
public:
    ExtensionConnector(int input, int output, QObject *parent = nullptr);
    bool connected() const { return m_connected; }
    bool replace(const QList<Issue> &changes, QString *error) override; // faux : trop gros, ou application fermée
    bool detach() override;

private:
    void readAvailable();
    void handle(const QJsonObject &message);
    void drop();

    int m_input, m_output;
    bool m_connected = true;
    QByteArray m_buffer;
    QSocketNotifier m_notifier;
};
