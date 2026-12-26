// SPDX-License-Identifier: GPL-3.0-or-later
#include "wordcraft.h"
#include <QDir>
#include <QFile>
#include <QHash>
#include <QJsonDocument>
#include <QMessageAuthenticationCode>
#include <QNetworkProxy>
#include <QPromise>
#include <QRandomGenerator>
#include <QRegularExpression>
#include <QStandardPaths>
#include <QtConcurrentRun>
#include <algorithm>

using namespace Qt::StringLiterals;

namespace WordCraft {

namespace {

constexpr int kPatience = 10'000;       // pour chaque réponse, en millisecondes
constexpr int kInspectedBlocks = 2000;  // WordCraft n'en décrit pas plus d'un coup
constexpr int kSelectedBlocks = 500;    // lus un par un dans un document plus long
constexpr QChar kObject(0xfffc);        // tient la place d'un objet dans un paragraphe
constexpr qsizetype kObjectBytes = 3;

using Ranges = QList<std::pair<qsizetype, qsizetype>>;

Request command(const QString &id, qint64 document, const QJsonObject &params = {})
{
    return {u"engine.execute"_s, {{u"command"_s, id}, {u"doc"_s, document}, {u"params"_s, params}}};
}

Request details(qint64 document, const QJsonValue &story, const QJsonArray &path)
{
    return command(u"document.paragraph"_s, document, {{u"story"_s, story}, {u"path"_s, path}});
}

Request select(qint64 document, const QJsonObject &from, const QJsonObject &to)
{
    return command(u"select.range"_s, document, {{u"anchor"_s, from}, {u"focus"_s, to}});
}

bool ok(const QJsonObject &reply) { return reply[u"ok"].toBool(); }

QByteArray key(const QJsonValue &story, const QJsonArray &path)
{
    return QJsonDocument(QJsonArray{story, path}).toJson(QJsonDocument::Compact);
}

QByteArray proof(const QByteArray &token, const QByteArray &side, const QByteArray &client, const QByteArray &server)
{
    return QMessageAuthenticationCode::hash("photocraft-control-v1 " + side + '\n' + client + '\n' + server, token.toLower(),
                                            QCryptographicHash::Sha256).toHex();
}

QString lost() { return WordCraftConnector::tr("La liaison avec WordCraft s'est interrompue."); }

QString withoutEmptyLines(const QString &text) { return text.split(u'\n', Qt::SkipEmptyParts).join(u'\n'); }

} // namespace

// --- Liaison ----------------------------------------------------------------

bool Link::open(const QString &settings, QString *error)
{
    *error = WordCraftConnector::tr("Ouvrez votre document dans WordCraft.\n\nS'il est déjà ouvert, allez dans Fichier › Options › Agents et cochez "
                                    "« Let AI agents use this window » : c'est ce qui permet à Panacée de lire et de corriger le document.");
    QFile place(settings + u"/agent-connection.json"_s);
    if (!place.open(QIODevice::ReadOnly))
        return false;
    const QJsonObject where = QJsonDocument::fromJson(place.readAll()).object();
    QFile secret(where[u"tokenFile"].toString());
    const int port = where[u"port"].toInt();
    if (port <= 0 || port > 65535 || !secret.open(QIODevice::ReadOnly))
        return false;
    const QByteArray token = secret.readAll().trimmed();
    m_socket.setProxy(QNetworkProxy::NoProxy);
    m_socket.connectToHost(u"127.0.0.1"_s, quint16(port));
    if (!m_socket.waitForConnected(2'000))
        return false; // WordCraft s'est arrêté sans effacer son fichier
    // WordCraft prouve d'abord qu'il connaît le jeton : un autre programme sur ce port n'apprend rien.
    quint32 random[8];
    QRandomGenerator::system()->fillRange(random);
    const QByteArray client = QByteArray(reinterpret_cast<const char *>(random), sizeof random).toHex();
    const auto challenge = ask({{u"auth.challenge"_s, {{u"clientNonce"_s, QString::fromLatin1(client)}}}});
    if (challenge.isEmpty())
        return false;
    const QByteArray server = challenge[0][u"result"][u"serverNonce"].toString().toLatin1().toLower();
    if (server.isEmpty() || challenge[0][u"result"][u"serverProof"].toString().toLatin1().toLower() != proof(token, "server", client, server))
        return false;
    const auto reply = ask({{u"auth"_s, {{u"proof"_s, QString::fromLatin1(proof(token, "client", client, server))}}}});
    if (reply.isEmpty() || !ok(reply[0]))
        return false;
    m_pid = where[u"pid"].toInteger();
    error->clear();
    return true;
}

QList<QJsonObject> Link::ask(const QList<Request> &requests, const std::function<void()> &progress)
{
    int id = 0;
    for (const Request &r : requests)
        m_socket.write(QJsonDocument({{u"id"_s, ++id}, {u"method"_s, r.method}, {u"params"_s, r.params}}).toJson(QJsonDocument::Compact) + '\n');
    QList<QJsonObject> replies;
    while (replies.size() < requests.size()) {
        if (!m_socket.canReadLine() && !m_socket.waitForReadyRead(kPatience))
            break;
        while (m_socket.canReadLine()) {
            replies << QJsonDocument::fromJson(m_socket.readLine()).object();
            if (progress)
                progress();
        }
    }
    return replies;
}

// --- Lecture ----------------------------------------------------------------

void Paragraph::add(const QByteArray &utf8, qsizetype byte, bool fixed, const Ranges &deleted)
{
    const auto append = [&](qsizetype from, qsizetype to) {
        const QString shown = QString::fromUtf8(utf8.sliced(from - byte, to - from));
        if (shown.isEmpty())
            return;
        pieces << Piece{text.size(), shown.size(), from, fixed};
        text += shown;
    };
    qsizetype from = byte;
    const qsizetype end = byte + utf8.size();
    for (const auto &[a, b] : deleted) {
        if (fixed && a <= byte && byte < b)
            return; // un objet supprimé disparaît en entier
        if (fixed || b <= from || a >= end)
            continue;
        if (a > from)
            append(from, a);
        from = b;
    }
    if (from < end)
        append(from, end);
}

// `text` contient ce que les objets affichent, alors que les positions les comptent pour 3 octets.
Paragraph Paragraph::fromBlock(const QJsonObject &block, const Ranges &deleted)
{
    Paragraph p;
    p.story = u"body"_s;
    p.path = {block[u"index"]};
    p.bytes = block[u"len"].toInteger();
    const QByteArray all = block[u"text"].toString().toUtf8();
    qsizetype read = 0, byte = 0;
    for (const QJsonValue &object : block[u"objects"].toArray()) {
        const qsizetype at = std::clamp<qsizetype>(object[u"textAt"].toInteger(), read, all.size());
        const qsizetype shown = std::clamp<qsizetype>(object[u"textLen"].toInteger(), 0, all.size() - at);
        p.add(all.sliced(read, at - read), byte, false, deleted);
        byte = object[u"off"].toInteger();
        p.add(all.sliced(at, shown), byte, true, deleted);
        read = at + shown;
        byte += kObjectBytes;
    }
    p.add(all.sliced(read), byte, false, deleted);
    return p;
}

Paragraph Paragraph::fromDetails(const QJsonObject &details)
{
    Paragraph p;
    const QJsonObject paragraph = details[u"paragraph"].toObject();
    Ranges deleted;
    for (const QJsonValue &span : details[u"revisionSpans"].toArray())
        if (!span[u"del"].isUndefined() && span[u"ins"].isUndefined())
            deleted << std::pair(span[u"start"].toInteger(), span[u"end"].toInteger());
    const QJsonArray objects = paragraph[u"objects"].toArray();
    const QStringList parts = paragraph[u"text"].toString().split(kObject);
    qsizetype byte = 0;
    for (qsizetype i = 0; i < parts.size(); ++i) {
        if (i > 0) {
            p.add(objects[i - 1][u"result"].toString().toUtf8(), byte, true, deleted);
            byte += kObjectBytes;
        }
        const QByteArray utf8 = parts[i].toUtf8();
        p.add(utf8, byte, false, deleted);
        byte += utf8.size();
    }
    p.bytes = byte;
    return p;
}

qsizetype Paragraph::byteAt(const Piece &piece, qsizetype position) const
{
    if (piece.fixed)
        return position > piece.start ? piece.byte + kObjectBytes : piece.byte;
    return piece.byte + QStringView(text).sliced(piece.start, position - piece.start).toUtf8().size();
}

QJsonObject Paragraph::place(qsizetype byte) const { return {{u"story"_s, story}, {u"path"_s, path}, {u"off"_s, byte}}; }

void Reading::finish()
{
    text.clear();
    for (qsizetype i = 0; i < paragraphs.size(); ++i) {
        if (i > 0)
            text += u'\n';
        paragraphs[i].start = text.size();
        text += paragraphs[i].text;
    }
}

std::optional<Reading> read(Link &link, qint64 document, QString *error, int first, int last)
{
    const auto replies = link.ask({{u"document.inspect"_s, {{u"doc"_s, document}}}, command(u"review.changes"_s, document)});
    if (replies.size() < 2 || !ok(replies[0])) {
        *error = replies.size() < 2 ? lost() : WordCraftConnector::tr("Ouvrez d'abord un document dans WordCraft.");
        return {};
    }
    QHash<QByteArray, Ranges> deleted;
    for (const QJsonValue &change : replies[1][u"result"].toArray()) {
        const QString kind = change[u"kind"].toString();
        if (kind == u"delete" || kind == u"moveFrom")
            deleted[key(change[u"start"][u"story"], change[u"start"][u"path"].toArray())]
                << std::pair(change[u"start"][u"off"].toInteger(), change[u"end"][u"off"].toInteger());
    }
    const QJsonObject inspected = replies[0][u"result"].toObject();
    const QJsonArray blocks = inspected[u"blocks"].toArray();
    Reading reading;
    reading.selection = inspected[u"selection"].toObject();

    QList<Request> wanted; // paragraphes à lire un par un
    const auto ask = [&](const QJsonValue &story, const QJsonArray &path) {
        wanted << details(document, story, path);
        reading.paragraphs << Paragraph{story, path, {}, {}};
    };
    // Une case ou une note, dont seul le texte est connu. Une fin de ligne y sépare deux paragraphes ou
    // se trouve dans l'un d'eux : s'il y en a, on demande chaque paragraphe, jusqu'à dépasser le dernier.
    const auto add = [&](const QJsonValue &story, const QJsonArray &place, const QString &text) {
        const auto path = [&](int k) { QJsonArray p = place; p << k; return p; };
        const int lines = int(text.count(u'\n')) + 1;
        if (lines > 1 || deleted.contains(key(story, path(0))))
            for (int k = 0; k < lines + 2; ++k) // + 2 : un tableau imbriqué occupe aussi un rang
                ask(story, path(k));
        else if (!text.trimmed().isEmpty())
            reading.paragraphs << Paragraph{story, path(0), text, {}};
    };
    const auto addBlock = [&](const QJsonValue &block) {
        if (block[u"type"] == u"paragraph"_s) {
            if (!block[u"style"].toString().startsWith(u"TOC", Qt::CaseInsensitive)) // table des matières, refaite par WordCraft
                reading.paragraphs << Paragraph::fromBlock(block.toObject(), deleted.value(key(u"body"_s, {block[u"index"]})));
            return;
        }
        const QJsonArray rows = block[u"cells"].toArray();
        for (int r = 0; r < rows.size(); ++r)
            for (int c = 0; c < rows[r].toArray().size(); ++c)
                add(u"body"_s, {block[u"index"], r, c}, rows[r][c].toString());
    };
    bool whole = true;
    if (blocks.size() >= kInspectedBlocks) {
        const auto more = link.ask({details(document, u"body"_s, {blocks.size()}), details(document, u"body"_s, {blocks.size(), 0, 0, 0})});
        whole = more.size() == 2 && !ok(more[0]) && !ok(more[1]);
    }
    if (!whole) {
        if (first < 0) {
            const QJsonObject a = reading.selection[u"anchor"].toObject(), b = reading.selection[u"focus"].toObject();
            if (a != b && a[u"story"] == u"body"_s && b[u"story"] == u"body"_s) {
                first = std::min(a[u"path"][0].toInt(), b[u"path"][0].toInt());
                last = std::max(a[u"path"][0].toInt(), b[u"path"][0].toInt());
            }
        }
        if (first < 0 || last - first >= kSelectedBlocks) {
            *error = WordCraftConnector::tr("Ce document est très long : sélectionnez la partie à corriger (%1 paragraphes au plus).").arg(kSelectedBlocks);
            return {};
        }
        reading.first = first;
        reading.last = last;
        for (int i = first; i <= last; ++i)
            i < blocks.size() ? addBlock(blocks[i]) : ask(u"body"_s, {i});
    } else {
        for (const QJsonValue &block : blocks)
            addBlock(block);
        for (const QString &kind : {u"footnote"_s, u"endnote"_s, u"textBox"_s, u"header"_s, u"footer"_s})
            for (const QJsonValue &part : inspected[u"parts"].toArray())
                if (part[u"kind"] == kind)
                    add(QJsonObject{{u"part"_s, part[u"id"]}}, {}, part[u"text"].toString());
    }
    const auto read = link.ask(wanted);
    if (read.size() < wanted.size()) {
        *error = lost();
        return {};
    }
    qsizetype next = 0;
    QList<Paragraph> kept;
    for (const Paragraph &p : std::as_const(reading.paragraphs)) {
        if (p.bytes >= 0 || !p.text.isEmpty()) {
            kept << p;
        } else if (const QJsonObject &reply = read[next++]; ok(reply)) { // sinon : un tableau, ou la fin de la case
            kept << Paragraph::fromDetails(reply[u"result"].toObject());
            kept.last().story = p.story;
            kept.last().path = p.path;
        }
    }
    reading.paragraphs = kept;
    reading.finish();
    return reading;
}

qsizetype Reading::paragraphAt(qsizetype position) const
{
    const auto after = std::upper_bound(paragraphs.begin(), paragraphs.end(), position, [](qsizetype at, const Paragraph &p) { return at < p.start; });
    return after - paragraphs.begin() - 1;
}

qsizetype Reading::positionOf(const QJsonObject &place) const
{
    for (const Paragraph &p : paragraphs) {
        if (p.story != place[u"story"] || p.path != place[u"path"].toArray())
            continue;
        const qsizetype byte = place[u"off"].toInteger();
        qsizetype position = 0;
        for (const Piece &piece : p.pieces) {
            if (piece.byte >= byte)
                break;
            position = piece.start + piece.length;
            if (!piece.fixed)
                position = piece.start + QString::fromUtf8(QStringView(p.text).sliced(piece.start, piece.length).toUtf8().first(
                                             std::min(byte - piece.byte, p.byteAt(piece, position) - piece.byte))).size();
        }
        return p.start + position;
    }
    return -1;
}

// --- Écriture ---------------------------------------------------------------

QList<Step> Reading::steps(const Issue &change) const
{
    const qsizetype i = paragraphAt(change.start), j = paragraphAt(change.end());
    if (i < 0 || change.end() > text.size() || paragraphs[i].bytes < 0 || paragraphs[j].bytes < 0)
        return {};
    const Paragraph &p = paragraphs[i];
    const qsizetype from = change.start - p.start;

    if (i != j) { // des paragraphes à réunir : ils doivent se suivre, sans objet dans ce qui est remplacé
        const auto bare = [](const Paragraph &q, qsizetype a, qsizetype b, qsizetype bytes) {
            return QStringView(q.text).sliced(a, b - a).toUtf8().size() == bytes;
        };
        const Paragraph &q = paragraphs[j];
        const qsizetype to = change.end() - q.start;
        const auto startsAt = [from](const Piece &piece) { return piece.start <= from && from <= piece.start + piece.length; };
        const auto first = std::find_if(p.pieces.begin(), p.pieces.end(), startsAt);
        const qsizetype a = first == p.pieces.end() ? 0 : p.byteAt(*first, from);
        const qsizetype b = QStringView(q.text).first(to).toUtf8().size();
        bool plain = bare(p, from, p.text.size(), p.bytes - a) && (to == 0 || (q.pieces[0].byte == 0 && q.pieces[0].length >= to && !q.pieces[0].fixed));
        QJsonArray path = p.path;
        for (qsizetype k = i + 1; k <= j; ++k) {
            path[path.size() - 1] = path.last().toInt() + 1;
            plain = plain && paragraphs[k].story == p.story && paragraphs[k].path == path
                && (k == j || bare(paragraphs[k], 0, paragraphs[k].text.size(), paragraphs[k].bytes));
        }
        if (!plain)
            return {};
        return {{p.place(a), q.place(b), change.correction}};
    }

    if (change.length == 0) {
        const Piece *before = nullptr, *after = nullptr;
        for (const Piece &piece : p.pieces) {
            if (piece.start < from && from <= piece.start + piece.length)
                before = &piece;
            if (piece.start <= from && from < piece.start + piece.length)
                after = &piece;
        }
        // Un ajout prend la mise en forme de ce qui le précède. Au début d'un mot, on remplace donc sa
        // première lettre par l'ajout et cette lettre.
        const bool startsWord = after && !after->fixed && p.text[from].isLetterOrNumber() && (from == 0 || !p.text[from - 1].isLetterOrNumber());
        if (startsWord && !change.correction.contains(u'\n'))
            return {{p.place(p.byteAt(*after, from)), p.place(p.byteAt(*after, from + 1)), change.correction + p.text[from]}};
        const bool follows = before && !(before->fixed && after && !after->fixed);
        const qsizetype byte = follows ? p.byteAt(*before, from) : after ? p.byteAt(*after, from) : 0;
        return {{p.place(byte), p.place(byte), change.correction}};
    }

    // Les objets et le texte supprimé qui se trouvent au milieu restent en place.
    QList<Step> result;
    const qsizetype to = from + change.length;
    for (const Piece &piece : p.pieces) {
        const qsizetype a = std::max(from, piece.start), b = std::min(to, piece.start + piece.length);
        if (a >= b)
            continue;
        if (piece.fixed)
            return {};
        result.prepend({p.place(p.byteAt(piece, a)), p.place(p.byteAt(piece, b)), result.isEmpty() ? change.correction : QString()});
    }
    return result;
}

std::optional<QList<Issue>> Reading::follow(const Reading &before, QList<Issue> changes) const
{
    const auto &old = before.paragraphs;
    const auto same = [&](qsizetype i, qsizetype j) { return old[i].text == paragraphs[j].text && old[i].story == paragraphs[j].story; };
    const qsizetype common = std::min(old.size(), paragraphs.size());
    qsizetype head = 0, tail = 0;
    while (head < common && same(head, head))
        ++head;
    while (tail < common - head && same(old.size() - 1 - tail, paragraphs.size() - 1 - tail))
        ++tail;
    for (Issue &c : changes) {
        const qsizetype i = before.paragraphAt(c.start), j = before.paragraphAt(c.end());
        if (i < 0 || j < 0)
            return {};
        if (j < head)
            continue;
        if (i < old.size() - tail)
            return {}; // l'endroit même a changé
        c.start += paragraphs[i + paragraphs.size() - old.size()].start - old[i].start;
    }
    return changes;
}

namespace {

QString shortened(const QString &text) { return text.size() > 60 ? text.left(57) + u'…' : text; }

// Avec les mots entiers : l'ajout d'un « s » se présente comme « pomme » → « pommes ».
QString inClear(const QString &text, const Issue &change)
{
    qsizetype a = change.start, b = change.end();
    while (a > 0 && text[a - 1].isLetterOrNumber())
        --a;
    while (b < text.size() && text[b].isLetterOrNumber())
        ++b;
    const QString before = text.sliced(a, b - a);
    const QString after = text.sliced(a, change.start - a) + change.correction + text.sliced(change.end(), b - change.end());
    return u"« %1 » → « %2 »"_s.arg(shortened(before), shortened(after)).replace(u'\n', u'¶');
}

QString write(const QString &settings, qint64 pid, qint64 document, const Reading &before, QList<Issue> changes, const std::function<void()> &progress)
{
    using C = WordCraftConnector;
    Link link;
    QString error;
    if (!link.open(settings, &error) || link.pid() != pid)
        return C::tr("WordCraft a été fermé.");
    const auto open = link.ask({{u"view.switchWindows"_s, {}}});
    const QJsonArray documents = open.isEmpty() ? QJsonArray() : open[0][u"result"][u"documents"].toArray();
    if (std::none_of(documents.begin(), documents.end(), [&](const QJsonValue &d) { return d[u"id"].toInteger() == document; }))
        return C::tr("Ce document n'est plus ouvert dans WordCraft.");
    auto now = read(link, document, &error, before.first, before.last);
    if (!now)
        return error;
    const auto followed = now->follow(before, std::move(changes));
    if (!followed)
        return C::tr("Le document a changé entre-temps dans WordCraft. Rien n'y a été corrigé.");
    changes = *followed;

    // Le détail des paragraphes à corriger, quand la lecture d'ensemble ne le donne pas.
    QList<qsizetype> touched;
    for (const Issue &c : std::as_const(changes))
        for (qsizetype i = now->paragraphAt(c.start); i <= now->paragraphAt(c.end()); ++i)
            if (now->paragraphs[i].bytes < 0 && !touched.contains(i))
                touched << i;
    QList<Request> requests;
    for (const qsizetype i : std::as_const(touched))
        requests << details(document, now->paragraphs[i].story, now->paragraphs[i].path);
    requests << command(u"edit.undoHistory"_s, document);
    auto replies = link.ask(requests, progress);
    if (replies.size() < requests.size())
        return lost();
    const qint64 depth = replies.last()[u"result"][u"depth"].toInteger();
    for (qsizetype k = 0; k < touched.size(); ++k) {
        Paragraph &p = now->paragraphs[touched[k]];
        const Paragraph exact = Paragraph::fromDetails(replies[k][u"result"].toObject());
        if (ok(replies[k]) && exact.text == p.text) {
            p.pieces = exact.pieces;
            p.bytes = exact.bytes;
        }
    }

    // De la fin vers le début : ce qui précède ne bouge pas.
    QString expected = now->text;
    QStringList skipped;
    requests.clear();
    for (auto c = changes.crbegin(); c != changes.crend(); ++c) {
        const QList<Step> steps = now->steps(*c);
        if (steps.isEmpty()) {
            skipped.prepend(inClear(now->text, *c));
            continue;
        }
        expected.replace(c->start, c->length, c->correction);
        for (const Step &s : steps)
            requests << select(document, s.from, s.to)
                     << command(u"text.insert"_s, document, {{u"text"_s, s.text}, {u"raw"_s, true}, {u"paragraphs"_s, s.text.contains(u'\n')}});
    }
    replies = link.ask(requests, progress);
    if (replies.size() < requests.size())
        return lost() + u' ' + C::tr("Vérifiez le document : une partie des corrections y est peut-être.");
    QString refusal;
    for (qsizetype k = 0; k < replies.size() && refusal.isEmpty(); ++k) {
        const QJsonObject params = requests[k].params[u"params"].toObject();
        if (!ok(replies[k]))
            refusal = replies[k][u"error"].toString();
        else if (k % 2 == 0 && (replies[k][u"result"][u"anchor"] != params[u"anchor"] || replies[k][u"result"][u"focus"] != params[u"focus"]))
            refusal = C::tr("texte introuvable");
    }
    // L'utilisateur retrouve son curseur à peu près où il l'avait laissé.
    const QJsonObject caret = now->selection[u"anchor"].toObject();
    if (!refusal.isEmpty()) {
        const auto after = link.ask({command(u"edit.undoHistory"_s, document)});
        const qint64 done = after.isEmpty() ? 0 : after[0][u"result"][u"depth"].toInteger() - depth;
        if (done > 0)
            link.ask({command(u"edit.undoTo"_s, document, {{u"count"_s, done}})});
        link.ask({select(document, caret, caret)});
        return C::tr("WordCraft a refusé les corrections (%1). Rien n'a été changé.").arg(refusal);
    }
    link.ask({select(document, caret, caret)});
    const auto after = read(link, document, &error, before.first, before.last < 0 ? -1 : before.last + int(expected.count(u'\n') - now->text.count(u'\n')));
    if (!after || withoutEmptyLines(after->text) != withoutEmptyLines(expected))
        return C::tr("Le document a changé pendant le retour des corrections. Relisez-le dans WordCraft : Ctrl+Z y annule chaque correction.");
    if (!skipped.isEmpty())
        return C::tr("Tout est reporté dans WordCraft, sauf ce qui touche un champ, une note ou deux zones de texte :\n%1\n").arg(skipped.mid(0, 10).join(u'\n'));
    return {};
}

} // namespace
} // namespace WordCraft

// --- Connecteur -------------------------------------------------------------

WordCraftConnector::WordCraftConnector(const QString &settings, QObject *parent) : Connector(parent), m_settings(settings)
{
    m_application = u"WordCraft"_s;
    connect(&m_writing, &QFutureWatcherBase::progressValueChanged, this, &Connector::progressed);
    connect(&m_writing, &QFutureWatcherBase::finished, this, [this] {
        const QString problem = m_writing.result();
        problem.isEmpty() ? emit replaced() : emit refused(problem);
    });
}

QString WordCraftConnector::settingsFolder()
{
    const QString own = qEnvironmentVariable("WORDCRAFT_PROFILE_DIR");
    return own.isEmpty() ? QStandardPaths::writableLocation(QStandardPaths::GenericConfigLocation) + u"/wordcraft"_s : own;
}

bool WordCraftConnector::allowed(const QString &settings)
{
    QFile file(settings + u"/config.toml"_s);
    if (!file.open(QIODevice::ReadOnly))
        return false;
    static const QRegularExpression yes(u"^\\s*connectAgents\\s*=\\s*true\\b"_s, QRegularExpression::MultilineOption);
    static const QRegularExpression no(u"^\\s*allowAgentControl\\s*=\\s*false\\b"_s, QRegularExpression::MultilineOption);
    const QString content = QString::fromUtf8(file.readAll());
    return content.contains(yes) && !content.contains(no);
}

bool WordCraftConnector::open(QString *error)
{
    using namespace WordCraft;
    Link link;
    if (!link.open(m_settings, error))
        return false;
    const auto windows = link.ask({{u"view.switchWindows"_s, {}}});
    m_document = 0;
    for (const QJsonValue &d : windows.isEmpty() ? QJsonArray() : windows[0][u"result"][u"documents"].toArray())
        if (d[u"active"].toBool()) {
            m_document = d[u"id"].toInteger();
            m_title = d[u"title"].toString();
        }
    if (m_document == 0) {
        *error = tr("Ouvrez d'abord un document dans WordCraft.");
        return false;
    }
    auto reading = read(link, m_document, error);
    if (!reading)
        return false;
    if (reading->text.trimmed().isEmpty()) {
        *error = tr("Il n'y a pas de texte à corriger ici.");
        return false;
    }
    // La sélection, au besoin après avoir relu en détail les paragraphes où elle commence et finit.
    const QJsonObject ends[] = {reading->selection[u"anchor"].toObject(), reading->selection[u"focus"].toObject()};
    if (ends[0] != ends[1]) {
        qsizetype at[2];
        for (int k = 0; k < 2; ++k) {
            for (Paragraph &p : reading->paragraphs)
                if (p.bytes < 0 && p.story == ends[k][u"story"] && p.path == ends[k][u"path"].toArray())
                    if (const auto reply = link.ask({details(m_document, p.story, p.path)}); !reply.isEmpty() && ok(reply[0]))
                        if (const Paragraph exact = Paragraph::fromDetails(reply[0][u"result"].toObject()); exact.text == p.text)
                            p.pieces = exact.pieces;
            at[k] = reading->positionOf(ends[k]);
        }
        if (at[0] >= 0 && at[1] >= 0) {
            m_selectionStart = int(std::min(at[0], at[1]));
            m_selectionLength = int(std::abs(at[0] - at[1]));
        }
    }
    m_pid = link.pid();
    m_reading = *reading;
    return true;
}

bool WordCraftConnector::replace(const QList<Issue> &changes, QString *)
{
    m_writing.setFuture(QtConcurrent::run([settings = m_settings, pid = m_pid, document = m_document, before = m_reading, changes](QPromise<QString> &promise) {
        int answers = 0;
        promise.setProgressRange(0, 1'000'000);
        promise.addResult(WordCraft::write(settings, pid, document, before, changes, [&] { promise.setProgressValue(++answers); }));
    }));
    return true;
}
