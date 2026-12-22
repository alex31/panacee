// SPDX-License-Identifier: GPL-3.0-or-later
#include "mailfile.h"
#include <QFile>
#include <QRegularExpression>
#include <QSaveFile>
#include <QStringDecoder>

using namespace Qt::StringLiterals;

// Lignes écrites par quelqu'un d'autre, ou par le logiciel.
static QList<bool> foreignLines(const QStringList &lines)
{
    static const QRegularExpression quote(u"^\\s*>"_s);
    static const QRegularExpression forwarded(
        u"^\\W*(begin forwarded message|forwarded message|original message|début du message|message (transféré|réexpédié|d'origine|original))\\b"_s,
        QRegularExpression::CaseInsensitiveOption | QRegularExpression::UseUnicodePropertiesOption);
    static const QRegularExpression attribution(u"(@|\\d).*(wrote|écrit|écrivait)\\s*:\\s*$"_s,
        QRegularExpression::DotMatchesEverythingOption | QRegularExpression::UseUnicodePropertiesOption);
    static const QRegularExpression date(u"^\\s*(On|Le)\\b.*\\d"_s); // la date, sur sa propre ligne
    QList<bool> foreign(lines.size(), false);
    bool signature = false;
    for (qsizetype i = 0; i < lines.size(); ++i) {
        if (forwarded.match(lines[i]).hasMatch()) {
            std::fill(foreign.begin() + i, foreign.end(), true);
            break;
        }
        const bool quoted = quote.match(lines[i]).hasMatch();
        signature = !quoted && (signature || lines[i] == u"-- ");
        foreign[i] = quoted || signature;
        if (!quoted || (i && foreign[i - 1]))
            continue;
        // « Le 12 mai, Untel a écrit : », sur trois lignes au plus, juste avant la citation.
        qsizetype last = i - 1;
        while (last >= 0 && lines[last].trimmed().isEmpty())
            --last;
        for (qsizetype first = last; first >= 0 && first > last - 3 && !foreign[first] && !lines[first].trimmed().isEmpty(); --first)
            if (attribution.match(lines.mid(first, last - first + 1).join(u'\n')).hasMatch()) {
                if (first > 0 && !foreign[first - 1] && date.match(lines[first - 1]).hasMatch())
                    --first;
                std::fill(foreign.begin() + first, foreign.begin() + i, true);
                break;
            }
    }
    return foreign;
}

MailFile::MailFile(const QString &application, QObject *parent) : Connector(parent) { m_application = application; }

bool MailFile::open(const QString &path, QString *error)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        *error = path + u" : "_s + file.errorString();
        return false;
    }
    // Décodage strict : réécrire un texte mal lu abîmerait le message.
    QStringDecoder decode(QStringDecoder::Utf8, QStringDecoder::Flag::ConvertInitialBom);
    const QString all = decode(file.readAll());
    if (decode.hasError() || all.contains(QChar::Null) || all.contains(u'\r')) {
        *error = tr("Le message n'est pas un texte en UTF-8.");
        return false;
    }
    m_path = path;
    m_all = all;
    m_own.clear();
    m_positions.clear();
    const QStringList lines = m_all.split(u'\n');
    const QList<bool> foreign = foreignLines(lines);
    qsizetype position = 0;
    for (qsizetype i = 0; i < lines.size(); ++i) {
        const qsizetype size = lines[i].size() + (i + 1 < lines.size()); // avec son saut de ligne
        if (!foreign[i])
            for (qsizetype k = 0; k < size; ++k) {
                m_own += m_all[position + k];
                m_positions << position + k;
            }
        position += size;
    }
    return true;
}

bool MailFile::replace(const QList<Issue> &changes, QString *error)
{
    QString result = m_all;
    for (auto c = changes.crbegin(); c != changes.crend(); ++c) { // de la fin vers le début
        if (c->start < 0 || c->length < 0 || c->end() > m_own.size()) {
            *error = tr("Position hors du message.");
            return false;
        }
        // Une insertion suit le caractère qui la précède, sauf en début de ligne.
        const bool follows = c->start > 0 && (m_own[c->start - 1] != u'\n' || c->start == m_own.size());
        const qsizetype at = c->length || !follows ? (c->start < m_positions.size() ? m_positions[c->start] : 0)
                                                   : m_positions[c->start - 1] + 1;
        for (qsizetype i = c->end() - 1; i >= c->start; --i)
            result.remove(m_positions[i], 1); // une citation enjambée reste en place
        result.insert(at, c->correction);
    }
    QFile now(m_path);
    if (!now.open(QIODevice::ReadOnly) || now.readAll() != m_all.toUtf8()) {
        *error = tr("%1 a abandonné ou modifié ce message entre-temps.").arg(m_application);
        return false;
    }
    now.close();
    QSaveFile file(m_path); // garde les droits d'accès du fichier
    if (!file.open(QIODevice::WriteOnly) || file.write(result.toUtf8()) < 0 || !file.commit()) {
        *error = m_path + u" : "_s + file.errorString() + u"."_s;
        return false;
    }
    m_all = result;
    QMetaObject::invokeMethod(this, &Connector::replaced, Qt::QueuedConnection);
    return true;
}
