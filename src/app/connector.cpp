// SPDX-License-Identifier: GPL-3.0-or-later
#include "connector.h"
#include <QJsonArray>
#include <QJsonDocument>
#include <cerrno>
#include <cstring>
#include <fcntl.h>
#include <unistd.h>

using namespace Qt::StringLiterals;

namespace {
constexpr quint32 kMaxIncoming = 64 * 1024 * 1024;
constexpr qsizetype kMaxOutgoing = 1024 * 1024; // limite imposée par Firefox et Thunderbird
}

ExtensionConnector::ExtensionConnector(int input, int output, QObject *parent)
    : Connector(parent), m_input(input), m_output(output), m_notifier(input, QSocketNotifier::Read)
{
    m_application = u"Firefox"_s; // les premières extensions ne le disaient pas
    connect(&m_notifier, &QSocketNotifier::activated, this, &ExtensionConnector::readAvailable);
}

void ExtensionConnector::drop()
{
    if (!m_connected)
        return;
    m_connected = false;
    m_notifier.setEnabled(false);
    emit disconnected();
}

bool ExtensionConnector::detach()
{
    if (m_connected) {
        m_connected = false;
        m_notifier.setEnabled(false);
        // Remplacés plutôt que fermés : ce sont l'entrée et la sortie standard. L'extension, elle,
        // voit la liaison finie et accepte aussitôt une nouvelle correction.
        const int nowhere = ::open("/dev/null", O_RDWR | O_CLOEXEC);
        ::dup2(nowhere, m_input);
        ::dup2(nowhere, m_output);
        ::close(nowhere);
    }
    return true;
}

void ExtensionConnector::readAvailable()
{
    char chunk[65536];
    const ssize_t n = ::read(m_input, chunk, sizeof chunk);
    if (n < 0 && (errno == EINTR || errno == EAGAIN))
        return;
    if (n <= 0)
        return drop();
    m_buffer.append(chunk, n);
    while (m_buffer.size() >= 4) {
        quint32 size;
        std::memcpy(&size, m_buffer.constData(), 4);
        if (size > kMaxIncoming)
            return drop();
        if (m_buffer.size() < qsizetype(size) + 4)
            return;
        const QJsonObject message = QJsonDocument::fromJson(m_buffer.mid(4, size)).object();
        m_buffer.remove(0, qsizetype(size) + 4);
        handle(message);
    }
}

void ExtensionConnector::handle(const QJsonObject &message)
{
    const QString type = message[u"type"].toString();
    if (type == u"corriger") {
        if (const QString application = message[u"application"].toString(); !application.isEmpty())
            m_application = application.left(40);
        emit textReceived(message[u"texte"].toString(), message[u"titre"].toString(),
                          message[u"selection"][u"debut"].toInt(), message[u"selection"][u"longueur"].toInt());
    } else if (type == u"fait")
        emit replaced();
    else if (type == u"erreur")
        emit refused(message[u"message"].toString());
}

bool ExtensionConnector::replace(const QList<Issue> &changes, QString *error)
{
    QJsonArray list;
    for (const Issue &c : changes)
        list << QJsonObject{{u"debut"_s, c.start}, {u"longueur"_s, c.length}, {u"texte"_s, c.correction}};
    const QByteArray json =
        QJsonDocument(QJsonObject{{u"type"_s, u"remplacer"_s}, {u"modifications"_s, list}})
            .toJson(QJsonDocument::Compact);
    if (json.size() > kMaxOutgoing) {
        *error = tr("Les modifications sont trop volumineuses pour %1.").arg(m_application);
        return false;
    }
    const quint32 size = quint32(json.size());
    const QByteArray frame = QByteArray(reinterpret_cast<const char *>(&size), 4) + json;
    for (qsizetype sent = 0; m_connected && sent < frame.size();) {
        const ssize_t n = ::write(m_output, frame.constData() + sent, size_t(frame.size() - sent));
        if (n > 0)
            sent += n;
        else if (errno != EINTR)
            drop();
    }
    if (!m_connected)
        *error = tr("%1 n'est plus connecté.").arg(m_application);
    return m_connected;
}
