// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "connector.h"
#include <QFutureWatcher>
#include <QJsonArray>
#include <QJsonObject>
#include <QTcpSocket>
#include <optional>

// WordCraft n'a pas d'extensions, mais sa fenêtre se laisse piloter par un canal local, si
// l'utilisateur l'a permis (Fichier › Options › Agents). Une demande par ligne, en JSON :
// https://github.com/storytold/wordcraft/blob/v0.22.0/docs/control-protocol.md
namespace WordCraft {

struct Request {
    QString method;
    QJsonObject params;
};

// Liaison avec la fenêtre ouverte. WordCraft la coupe après 30 s de silence : à rouvrir à chaque usage.
class Link {
public:
    bool open(const QString &settings, QString *error);
    qint64 pid() const { return m_pid; } // reconnaît un WordCraft relancé entre-temps
    // Envoie tout d'un trait. Autant de réponses que de demandes ; moins si la liaison est perdue.
    QList<QJsonObject> ask(const QList<Request> &requests, const std::function<void()> &progress = {});

private:
    QTcpSocket m_socket;
    qint64 m_pid = 0;
};

// Caractères qui se suivent aussi dans le document : entre deux, un objet ou du texte supprimé.
struct Piece {
    qsizetype start, length; // dans le paragraphe
    qsizetype byte;          // dans le document, qui compte en octets
    bool fixed;              // affiché par un objet (champ, formule) : ne se modifie pas
};

struct Paragraph {
    QJsonValue story;
    QJsonArray path;
    QString text; // ce qui se lit, sans le texte supprimé en suivi des modifications
    QList<Piece> pieces;
    qsizetype bytes = -1; // longueur dans le document, tout compris ; -1 : à relire avant d'écrire
    qsizetype start = 0;  // place dans le texte entier

    static Paragraph fromBlock(const QJsonObject &block, const QList<std::pair<qsizetype, qsizetype>> &deleted);
    static Paragraph fromDetails(const QJsonObject &details); // réponse de document.paragraph
    void add(const QByteArray &utf8, qsizetype byte, bool fixed, const QList<std::pair<qsizetype, qsizetype>> &deleted);
    qsizetype byteAt(const Piece &piece, qsizetype position) const;
    QJsonObject place(qsizetype byte) const;
};

// Remplace ce qui se trouve entre deux endroits du document.
struct Step {
    QJsonObject from, to;
    QString text;
};

struct Reading {
    QString text; // un paragraphe par ligne
    QList<Paragraph> paragraphs;
    QJsonObject selection;
    int first = -1, last = -1; // blocs lus, dans un document trop long pour être lu en entier

    void finish();
    qsizetype paragraphAt(qsizetype position) const;
    qsizetype positionOf(const QJsonObject &place) const; // -1 : hors de ce qui a été lu
    // Vide si la correction toucherait un champ, une note, ou deux zones de texte à la fois.
    QList<Step> steps(const Issue &change) const;
    // Les mêmes corrections dans un document modifié ailleurs. Rien si elles ne s'y retrouvent plus.
    std::optional<QList<Issue>> follow(const Reading &before, QList<Issue> changes) const;
};

std::optional<Reading> read(Link &link, qint64 document, QString *error, int first = -1, int last = -1);

} // namespace WordCraft

class WordCraftConnector : public Connector {
    Q_OBJECT
public:
    explicit WordCraftConnector(const QString &settings = settingsFolder(), QObject *parent = nullptr);
    bool open(QString *error);
    QString text() const { return m_reading.text; }
    QString title() const { return m_title; }
    int selectionStart() const { return m_selectionStart; }
    int selectionLength() const { return m_selectionLength; }
    bool replace(const QList<Issue> &changes, QString *error) override;
    bool detach() override { return true; }

    static QString settingsFolder();
    static bool allowed(const QString &settings = settingsFolder()); // l'utilisateur a-t-il permis le pilotage ?

private:
    QString m_settings, m_title;
    qint64 m_pid = 0, m_document = 0;
    WordCraft::Reading m_reading;
    int m_selectionStart = 0, m_selectionLength = 0;
    QFutureWatcher<QString> m_writing; // rend un message, vide si tout est reporté
};
