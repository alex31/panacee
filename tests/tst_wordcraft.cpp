// SPDX-License-Identifier: GPL-3.0-or-later
// Le connecteur WordCraft face à un faux WordCraft, qui compte les octets, les objets et le texte
// supprimé comme le vrai (0.22.0). L'essai avec le vrai est dans tests/wordcraft/essai.py.
#include "settings.h"
#include "wordcraft.h"
#include <QJsonDocument>
#include <QMessageAuthenticationCode>
#include <QMutex>
#include <QSignalSpy>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTemporaryDir>
#include <QTest>
#include <QThread>

using namespace Qt::StringLiterals;

static const QChar kObject(0xfffc);

// Un paragraphe du document. « [-…-] » : supprimé en suivi des modifications ; « {n} » : appel de note ;
// « {=…} » : champ qui affiche « … ».
struct Para {
    QString text;
    QJsonArray objects;
    QList<bool> deleted;
    QString style = u"Normal"_s;

    Para() = default;
    Para(const char *source) : Para(QString::fromUtf8(source)) {}
    Para(const QString &source)
    {
        bool gone = false;
        for (qsizetype i = 0; i < source.size(); ++i) {
            if (source.mid(i, 2) == u"[-" || source.mid(i, 2) == u"-]") {
                gone = source[i++] == u'[';
            } else if (source[i] == u'{') {
                const QString inside = source.mid(i + 1, source.indexOf(u'}', i) - i - 1);
                objects << (inside.startsWith(u'=') ? QJsonObject{{u"type"_s, u"field"_s}, {u"result"_s, inside.mid(1)}} : QJsonObject{{u"type"_s, u"noteRef"_s}});
                text += kObject;
                deleted << gone;
                i += inside.size() + 1;
            } else {
                text += source[i];
                deleted << gone;
            }
        }
    }
    QString shown(qsizetype object) const { return objects[object][u"result"].toString(); }
    QString source() const // l'inverse du constructeur
    {
        QString out;
        qsizetype object = 0;
        for (qsizetype i = 0; i < text.size(); ++i) {
            const bool before = i > 0 && deleted[i - 1];
            out += deleted[i] && !before ? u"[-"_s : !deleted[i] && before ? u"-]"_s : QString();
            out += text[i] != kObject ? QString(text[i]) : shown(object).isEmpty() ? u"{n}"_s : u"{="_s + shown(object) + u'}';
            object += text[i] == kObject;
        }
        return out + (!deleted.isEmpty() && deleted.last() ? u"-]"_s : QString());
    }
    qsizetype byte(qsizetype i) const { return text.left(i).toUtf8().size(); }
    qsizetype index(qsizetype byte) const { return QString::fromUtf8(text.toUtf8().left(byte)).size(); }
    QList<std::pair<qsizetype, qsizetype>> gone() const
    {
        QList<std::pair<qsizetype, qsizetype>> out;
        for (qsizetype i = 0, j; i < text.size(); i = j + 1) {
            for (j = i; j < text.size() && deleted[j]; ++j) {}
            if (j > i)
                out << std::pair(byte(i), byte(j));
        }
        return out;
    }
    void remove(qsizetype a, qsizetype b)
    {
        for (qsizetype i = b - 1; i >= a; --i) {
            if (text[i] == kObject)
                objects.removeAt(text.left(i).count(kObject));
            text.remove(i, 1);
            deleted.removeAt(i);
        }
    }
    void insert(qsizetype at, const QString &t)
    {
        text.insert(at, t);
        deleted.insert(at, t.size(), false);
    }
};

using Cell = QList<Para>;
struct Block {
    Para para;
    QList<QList<Cell>> rows; // vide : un paragraphe
    Block() = default;
    Block(const Para &p) : para(p) {}
    Block(const char *source) : para(source) {}
    Block(const QList<QList<Cell>> &r) : rows(r) {}
};

struct Document {
    QList<Block> body;
    QList<std::pair<QString, Cell>> parts; // sorte, paragraphes ; numérotées à partir de 1
};

class FakeWordCraft : public QTcpServer {
    Q_OBJECT
public:
    QByteArray token = QByteArray(64, 'a');
    Document doc;
    QJsonObject from{{u"story"_s, u"body"_s}, {u"path"_s, QJsonArray{0}}, {u"off"_s, 0}}, to = from;
    QList<Document> history;
    QStringList received; // méthodes et commandes, dans l'ordre
    bool liar = false, readOnly = false;
    int documentId = 7, breakAfter = -1; // coupe la liaison après tant d'insertions
    QMutex lock;

    FakeWordCraft() { connect(this, &QTcpServer::newConnection, this, &FakeWordCraft::serve); }

    QStringList sources()
    {
        QMutexLocker locker(&lock);
        QStringList out;
        for (const Block &b : std::as_const(doc.body)) {
            if (b.rows.isEmpty())
                out << b.para.source();
            for (const auto &row : b.rows)
                for (const Cell &cell : row)
                    for (const Para &p : cell)
                        out << p.source();
        }
        for (const auto &[kind, paras] : std::as_const(doc.parts))
            for (const Para &p : paras)
                out << p.source();
        return out;
    }

private:
    void serve()
    {
        QTcpSocket *socket = nextPendingConnection();
        const auto nonce = std::make_shared<QByteArray>();
        connect(socket, &QTcpSocket::readyRead, this, [this, socket, nonce] {
            while (socket->canReadLine()) {
                const QJsonObject request = QJsonDocument::fromJson(socket->readLine()).object();
                QMutexLocker locker(&lock);
                QJsonObject reply = handle(request[u"method"].toString(), request[u"params"].toObject(), *nonce);
                if (breakAfter == 0)
                    return socket->abort();
                reply[u"id"_s] = request[u"id"];
                socket->write(QJsonDocument(reply).toJson(QJsonDocument::Compact) + '\n');
            }
        });
        connect(socket, &QTcpSocket::disconnected, socket, &QObject::deleteLater);
    }

    static QJsonObject good(const QJsonValue &result) { return {{u"ok"_s, true}, {u"result"_s, result}}; }
    static QJsonObject bad(const QString &error) { return {{u"ok"_s, false}, {u"error"_s, error}}; }

    Cell *container(const QJsonObject &place) // la case ou la note ; nul pour le corps
    {
        const QJsonArray path = place[u"path"].toArray();
        if (place[u"story"].isObject())
            return &doc.parts[place[u"story"][u"part"].toInt() - 1].second;
        return path.size() == 4 ? &doc.body[path[0].toInt()].rows[path[1].toInt()][path[2].toInt()] : nullptr;
    }

    Para *para(const QJsonObject &place)
    {
        const QJsonArray path = place[u"path"].toArray();
        const int first = path[0].toInt(), last = path.last().toInt();
        if (place[u"story"].isObject()) {
            const int part = place[u"story"][u"part"].toInt() - 1;
            return part < doc.parts.size() && last < doc.parts[part].second.size() ? &doc.parts[part].second[last] : nullptr;
        }
        if (first >= doc.body.size())
            return nullptr;
        Block &b = doc.body[first];
        if (path.size() == 1)
            return b.rows.isEmpty() ? &b.para : nullptr;
        const int r = path[1].toInt(), c = path[2].toInt();
        return r < b.rows.size() && c < b.rows[r].size() && last < b.rows[r][c].size() ? &b.rows[r][c][last] : nullptr;
    }

    QJsonObject handle(const QString &method, const QJsonObject &params, QByteArray &nonce)
    {
        const auto proof = [&](const char *side) {
            return QString::fromLatin1(QMessageAuthenticationCode::hash(QByteArray("photocraft-control-v1 ") + side + '\n' + nonce + '\n' + QByteArray(64, 'b'),
                                                                        token, QCryptographicHash::Sha256).toHex());
        };
        received << (method == u"engine.execute" ? params[u"command"].toString() : method);
        if (method == u"auth.challenge") {
            nonce = params[u"clientNonce"].toString().toLatin1();
            return good(QJsonObject{{u"serverNonce"_s, QString(64, u'b')}, {u"serverProof"_s, liar ? QString(64, u'0') : proof("server")}});
        }
        if (method == u"auth")
            return params[u"proof"].toString() == proof("client") ? good(QJsonObject{{u"authenticated"_s, true}}) : bad(u"authentication required"_s);
        if (method == u"view.switchWindows")
            return good(QJsonObject{{u"documents"_s, QJsonArray{QJsonObject{{u"id"_s, 3}, {u"title"_s, u"autre"_s}, {u"active"_s, false}},
                                                                QJsonObject{{u"id"_s, documentId}, {u"title"_s, u"lettre"_s}, {u"active"_s, true}}}}});
        if (params[u"doc"].toInt() != documentId)
            return bad(u"no such document"_s);
        return method == u"document.inspect" ? inspect() : execute(params[u"command"].toString(), params[u"params"].toObject());
    }

    QJsonObject inspect() const
    {
        QJsonArray blocks, parts;
        for (int i = 0; i < std::min<qsizetype>(doc.body.size(), 2000); ++i) {
            const Block &b = doc.body[i];
            if (b.rows.isEmpty()) {
                QJsonArray objects;
                QString text;
                for (qsizetype k = 0; k < b.para.text.size(); ++k) {
                    if (b.para.text[k] != kObject) {
                        text += b.para.text[k];
                        continue;
                    }
                    const QString shown = b.para.shown(objects.size());
                    objects << QJsonObject{{u"off"_s, b.para.byte(k)}, {u"textAt"_s, text.toUtf8().size()}, {u"textLen"_s, shown.toUtf8().size()}};
                    text += shown;
                }
                blocks << QJsonObject{{u"index"_s, i}, {u"type"_s, u"paragraph"_s}, {u"style"_s, b.para.style}, {u"text"_s, text},
                                      {u"len"_s, b.para.byte(b.para.text.size())}, {u"objects"_s, objects}};
                continue;
            }
            QJsonArray rows;
            for (const auto &row : b.rows) {
                QJsonArray cells;
                for (const Cell &cell : row)
                    cells << plain(cell, true);
                rows << cells;
            }
            blocks << QJsonObject{{u"index"_s, i}, {u"type"_s, u"table"_s}, {u"cells"_s, rows}};
        }
        for (int i = 0; i < doc.parts.size(); ++i)
            parts << QJsonObject{{u"id"_s, i + 1}, {u"kind"_s, doc.parts[i].first}, {u"text"_s, plain(doc.parts[i].second, false)}};
        return good(QJsonObject{{u"blocks"_s, blocks}, {u"parts"_s, parts}, {u"selection"_s, QJsonObject{{u"anchor"_s, from}, {u"focus"_s, to}}}});
    }

    static QString plain(const Cell &paras, bool withDeleted)
    {
        QStringList lines;
        for (const Para &p : paras) {
            QString line;
            qsizetype object = 0;
            for (qsizetype k = 0; k < p.text.size(); ++k) {
                if (p.text[k] == kObject)
                    line += p.shown(object++);
                else if (withDeleted || !p.deleted[k])
                    line += p.text[k];
            }
            lines << line;
        }
        return lines.join(u'\n');
    }

    QJsonObject execute(const QString &command, const QJsonObject &params)
    {
        if (command == u"review.changes") {
            QJsonArray out;
            const auto list = [&](const Para &p, const QJsonArray &path) {
                for (const auto &[a, b] : p.gone())
                    out << QJsonObject{{u"kind"_s, u"delete"_s}, {u"start"_s, QJsonObject{{u"story"_s, u"body"_s}, {u"path"_s, path}, {u"off"_s, a}}},
                                       {u"end"_s, QJsonObject{{u"story"_s, u"body"_s}, {u"path"_s, path}, {u"off"_s, b}}}};
            };
            for (int i = 0; i < doc.body.size(); ++i) {
                list(doc.body[i].para, {i});
                for (int r = 0; r < doc.body[i].rows.size(); ++r)
                    for (int c = 0; c < doc.body[i].rows[r].size(); ++c)
                        for (int k = 0; k < doc.body[i].rows[r][c].size(); ++k)
                            list(doc.body[i].rows[r][c][k], {i, r, c, k});
            }
            return good(out);
        }
        if (command == u"document.paragraph") {
            const Para *p = para(params);
            if (!p)
                return bad(u"bad parameters: no paragraph there"_s);
            QJsonArray spans;
            for (const auto &[a, b] : p->gone())
                spans << QJsonObject{{u"start"_s, a}, {u"end"_s, b}, {u"del"_s, 1}};
            return good(QJsonObject{{u"paragraph"_s, QJsonObject{{u"text"_s, p->text}, {u"objects"_s, p->objects}}}, {u"revisionSpans"_s, spans}});
        }
        if (command == u"edit.undoHistory")
            return good(QJsonObject{{u"depth"_s, history.size()}});
        if (command == u"edit.undoTo") {
            for (int n = params[u"count"].toInt(); n > 0; --n)
                doc = history.takeLast();
            return good({});
        }
        if (command == u"select.range") {
            const auto clamped = [&](QJsonObject place) {
                if (const Para *p = para(place))
                    place[u"off"_s] = p->byte(p->index(place[u"off"].toInteger()));
                return place;
            };
            from = clamped(params[u"anchor"].toObject());
            to = clamped(params[u"focus"].toObject());
            return good(QJsonObject{{u"anchor"_s, from}, {u"focus"_s, to}});
        }
        if (command != u"text.insert")
            return bad(u"unknown command"_s);
        if (readOnly)
            return bad(u"not available: text.insert: the document is protected (read only)"_s);
        if (!params[u"raw"].toBool())
            return bad(u"sans « raw », WordCraft corrigerait à son tour"_s);
        if (breakAfter > 0)
            --breakAfter;
        history << doc;
        Para &p = *para(from), &q = *para(to);
        const qsizetype a = p.index(from[u"off"].toInteger()), b = q.index(to[u"off"].toInteger());
        const int first = from[u"path"].toArray().last().toInt(), last = to[u"path"].toArray().last().toInt();
        QStringList lines = params[u"paragraphs"].toBool() ? params[u"text"].toString().split(u'\n') : QStringList{params[u"text"].toString()};
        Para tail = q;
        tail.remove(0, b);
        p.remove(a, p.text.size());
        p.insert(a, lines.takeFirst());
        QList<Para> added;
        for (const QString &line : std::as_const(lines))
            added << Para(line);
        Para &end = added.isEmpty() ? p : added.last();
        end.text += tail.text;
        end.deleted += tail.deleted;
        for (const QJsonValue &o : std::as_const(tail.objects))
            end.objects << o;
        if (Cell *cell = container(from)) {
            cell->remove(first + 1, last - first);
            for (qsizetype k = 0; k < added.size(); ++k)
                cell->insert(first + 1 + k, added[k]);
        } else {
            doc.body.remove(first + 1, last - first);
            for (qsizetype k = 0; k < added.size(); ++k)
                doc.body.insert(first + 1 + k, Block(added[k]));
        }
        return good({});
    }
};

class TestWordCraft : public QObject {
    Q_OBJECT
    QTemporaryDir m_dir;
    QThread m_thread;
    FakeWordCraft *m_word = nullptr;
    std::unique_ptr<WordCraftConnector> m_connector;

    void announce(qint64 pid = 42)
    {
        QFile secret(m_dir.filePath(u"jeton"_s)), place(m_dir.filePath(u"agent-connection.json"_s));
        QVERIFY(secret.open(QIODevice::WriteOnly) && place.open(QIODevice::WriteOnly));
        secret.write(QByteArray(64, 'a') + '\n');
        place.write(QJsonDocument(QJsonObject{{u"version"_s, 1}, {u"pid"_s, pid}, {u"port"_s, m_word->serverPort()}, {u"tokenFile"_s, secret.fileName()}}).toJson());
    }
    void open(const Document &doc)
    {
        m_word->doc = doc;
        QString error;
        m_connector = std::make_unique<WordCraftConnector>(m_dir.path());
        QVERIFY2(m_connector->open(&error), qPrintable(error));
    }
    // Remplace dans le texte reçu, comme la fenêtre de Panacée ; rend le message, ou « fait ».
    QString change(const QList<std::pair<QString, QString>> &pairs)
    {
        QList<Issue> changes;
        for (const auto &[error, correction] : pairs) {
            const qsizetype at = m_connector->text().indexOf(error);
            if (at < 0)
                return u"absent du texte : "_s + error;
            changes << Issue{at, error.size(), error, correction, {}, {}};
        }
        std::sort(changes.begin(), changes.end(), [](const Issue &a, const Issue &b) { return a.start < b.start; });
        return apply(changes);
    }
    QString apply(const QList<Issue> &changes)
    {
        QSignalSpy done(m_connector.get(), &Connector::replaced), refused(m_connector.get(), &Connector::refused);
        QString error;
        if (!m_connector->replace(changes, &error))
            return error;
        if (!QTest::qWaitFor([&] { return done.count() + refused.count() > 0; }, 15'000))
            return u"sans réponse"_s;
        return done.count() ? u"fait"_s : refused[0][0].toString();
    }
    static QJsonObject at(const QJsonValue &story, const QJsonArray &path, int off) { return {{u"story"_s, story}, {u"path"_s, path}, {u"off"_s, off}}; }

private slots:
    void initTestCase()
    {
        qputenv("XDG_CONFIG_HOME", (m_dir.path() + u"/config"_s).toUtf8()); // jamais les vrais réglages
        qputenv("XDG_DATA_HOME", (m_dir.path() + u"/donnees"_s).toUtf8());
        qunsetenv("WORDCRAFT_PROFILE_DIR");
        m_thread.start();
    }
    void init()
    {
        m_word = new FakeWordCraft;
        QVERIFY(m_word->listen(QHostAddress::LocalHost));
        m_word->moveToThread(&m_thread);
        announce();
    }
    void cleanup()
    {
        m_connector.reset();
        QMetaObject::invokeMethod(m_word, [this] { delete m_word; }, Qt::BlockingQueuedConnection);
    }
    void cleanupTestCase()
    {
        m_thread.quit();
        m_thread.wait();
    }

    void handshake()
    {
        QString error;
        m_word->doc.body = {"Bonjour."};
        m_word->liar = true; // un autre programme a pris ce port : il ne doit rien apprendre
        WordCraftConnector connector(m_dir.path());
        QVERIFY(!connector.open(&error));
        QVERIFY(error.contains(u"Let AI agents use this window"_s));
        QCOMPARE(m_word->received, QStringList{u"auth.challenge"_s});
        m_word->liar = false;
        m_word->token = QByteArray(64, 'c');
        QVERIFY(!connector.open(&error));
        m_word->token = QByteArray(64, 'a');
        QVERIFY2(connector.open(&error), qPrintable(error));
        QCOMPARE(connector.title(), u"lettre"_s);
        QCOMPARE(connector.application(), u"WordCraft"_s);
        QVERIFY(QFile::remove(m_dir.filePath(u"agent-connection.json"_s)));
        QVERIFY(!connector.open(&error));
        QVERIFY(error.contains(u"Ouvrez votre document"_s));
    }

    void reading()
    {
        Para contents("Chapitre 1");
        contents.style = u"TOC1"_s;
        open({{"Les pomme{n} 🍎 sont mûre.", contents, "Il a des route [-sèches-]mouillées, page {=12}.", "",
               QList<QList<Cell>>{{{"Les chat"}, {"Deux [-chien-]chats"}}, {{""}, {"Un", "deux{n}"}}}},
              {{u"header"_s, {"Mes entête"}}, {u"comment"_s, {"Un avis"}}, {u"footnote"_s, {"{n} Une note."}}}});
        QCOMPARE(m_connector->text(), u"Les pomme 🍎 sont mûre.\nIl a des route mouillées, page 12.\n\nLes chat\nDeux chats\nUn\ndeux\n Une note.\nMes entête"_s);
        QCOMPARE(m_connector->selectionLength(), 0);
    }

    void replacing()
    {
        open({{"Les pomme{n} 🍎 sont mûre.", "Il a des route [-sèches-]mouillées, page {=12}.",
               QList<QList<Cell>>{{{"Les chat"}, {"Deux [-chien-]poule"}}, {{"é"}, {"Un", "deux{n} mot"}}}},
              {{u"header"_s, {"Mes entête"}}, {u"footnote"_s, {"{n} Une notes."}}}});
        QCOMPARE(change({{u"pomme"_s, u"pommes"_s}, {u"mûre"_s, u"mûres"_s}, {u"route"_s, u"routes"_s}, {u"Les chat"_s, u"Le chat"_s},
                         {u"poule"_s, u"poules"_s}, {u"mot"_s, u"mots"_s}, {u"Mes"_s, u"Mon"_s}, {u"notes"_s, u"note"_s}}), u"fait"_s);
        QCOMPARE(m_word->sources(), QStringList({u"Les pommes{n} 🍎 sont mûres."_s, u"Il a des routes [-sèches-]mouillées, page {=12}."_s, u"Le chat"_s,
                                                 u"Deux [-chien-]poules"_s, u"é"_s, u"Un"_s, u"deux{n} mots"_s, u"Mon entête"_s, u"{n} Une note."_s}));
    }

    // La fenêtre n'envoie que les lettres qui changent.
    void letters()
    {
        open({{"Les pomme{n}, des ecole.", "Un[-e-] ami"}, {}});
        const QString t = m_connector->text();
        QCOMPARE(apply({Issue{t.indexOf(u','), 0, {}, u"s"_s, {}, {}},           // avant l'appel de note
                        Issue{t.indexOf(u"ecole"_s), 0, {}, u"h"_s, {}, {}},     // au début d'un mot
                        Issue{t.indexOf(u"ami"_s) - 1, 1, u" "_s, u"\u00a0"_s, {}, {}}}), u"fait"_s);
        QCOMPARE(m_word->sources(), QStringList({u"Les pommes{n}, des hecole."_s, u"Un[-e-]\u00a0ami"_s}));
    }

    // Au début d'un mot, l'ajout doit prendre la mise en forme de ce mot : sa première lettre est remplacée.
    void startOfWord()
    {
        open({{"un ecole"}, {}});
        QCOMPARE(apply({Issue{3, 0, {}, u"h"_s, {}, {}}}), u"fait"_s);
        QCOMPARE(m_word->from, at(u"body"_s, {0}, 0)); // curseur rendu
        QCOMPARE(m_word->history.size(), 1);
        WordCraft::Reading reading;
        WordCraft::Paragraph p;
        p.story = u"body"_s;
        p.path = {0};
        p.bytes = 8;
        p.add("un ecole", 0, false, {});
        reading.paragraphs << p;
        reading.finish();
        const auto steps = reading.steps(Issue{3, 0, {}, u"h"_s, {}, {}});
        QCOMPARE(steps.size(), 1);
        QCOMPARE(steps[0].from, at(u"body"_s, {0}, 3));
        QCOMPARE(steps[0].to, at(u"body"_s, {0}, 4));
        QCOMPARE(steps[0].text, u"he"_s);
    }

    // Un remplacement qui enjambe une note ou du texte supprimé les laisse en place.
    void across()
    {
        open({{"Les pomme{n} verte sont [-très -]mûre."}, {}});
        QCOMPARE(change({{u"pomme verte"_s, u"poires"_s}, {u"sont mûre"_s, u"seront mûres"_s}}), u"fait"_s);
        QCOMPARE(m_word->sources(), QStringList({u"Les poires{n} seront mûres[-très -]."_s}));
    }

    // Un saut de ligne dans un paragraphe se lit comme une fin de paragraphe, sans en être une.
    void lineBreaks()
    {
        open({{"Un\nmot", "Des pomme.", QList<QList<Cell>>{{{"Les\nchat", "Fin rouge"}}}}, {{u"footnote"_s, {"Une\nnote", "Deux note"}}}});
        QCOMPARE(m_connector->text(), u"Un\nmot\nDes pomme.\nLes\nchat\nFin rouge\nUne\nnote\nDeux note"_s);
        QCOMPARE(change({{u"mot"_s, u"mots"_s}, {u"pomme"_s, u"pommes"_s}, {u"chat"_s, u"chats"_s}, {u"rouge"_s, u"rouges"_s}, {u"Deux note"_s, u"Deux notes"_s}}),
                 u"fait"_s);
        QCOMPARE(m_word->sources(), QStringList({u"Un\nmots"_s, u"Des pommes."_s, u"Les\nchats"_s, u"Fin rouges"_s, u"Une\nnote"_s, u"Deux notes"_s}));
    }

    void untouchable()
    {
        open({{"Page {=12} des chat.", QList<QList<Cell>>{{{"un"}, {"deux"}}}}, {}});
        const QString answer = change({{u"12"_s, u"13"_s}, {u"chat"_s, u"chats"_s}, {u"un\ndeux"_s, u"trois"_s}});
        QVERIFY2(answer.contains(u"« 12 » → « 13 »"_s) && answer.contains(u"« un¶deux » → « trois »"_s) && !answer.contains(u"chat"_s), qPrintable(answer));
        QCOMPARE(m_word->sources(), QStringList({u"Page {=12} des chats."_s, u"un"_s, u"deux"_s})); // le reste est reporté
    }

    void paragraphs()
    {
        open({{"Un.", "Deux.", "Trois. Quatre.", "Cinq{n}", "Six"}, {}});
        QCOMPARE(change({{u"Un.\nDeux"_s, u"Un, deux"_s}, {u" Quatre"_s, u"\nQuatre"_s}}), u"fait"_s);
        QCOMPARE(m_word->sources(), QStringList({u"Un, deux."_s, u"Trois."_s, u"Quatre."_s, u"Cinq{n}"_s, u"Six"_s}));
        open({{"Cinq{n}", "Six"}, {}});
        QVERIFY(change({{u"\n"_s, u" "_s}}).contains(u"sauf"_s)); // la note disparaîtrait
        QCOMPARE(m_word->sources(), QStringList({u"Cinq{n}"_s, u"Six"_s}));
    }

    void changedMeanwhile()
    {
        const Document before{{"Un chat.", "Des pomme.", "Fin."}, {}};
        open(before);
        m_word->doc.body = {"Titre", "Un chat noir.", "Des pomme.", "Fin."}; // ailleurs : on retrouve l'endroit
        QCOMPARE(change({{u"pomme"_s, u"pommes"_s}}), u"fait"_s);
        QCOMPARE(m_word->sources(), QStringList({u"Titre"_s, u"Un chat noir."_s, u"Des pommes."_s, u"Fin."_s}));
        open(before);
        m_word->history.clear();
        m_word->doc.body = {"Un chat.", "Des belles pomme.", "Fin."}; // au même endroit : rien n'est écrit
        QVERIFY(change({{u"Fin"_s, u"La fin"_s}, {u"pomme"_s, u"pommes"_s}}).contains(u"a changé entre-temps"_s));
        QVERIFY(m_word->history.isEmpty());
    }

    void refusals()
    {
        const Document doc{{"Des pomme."}, {}};
        open(doc);
        m_word->readOnly = true;
        const QString answer = change({{u"pomme"_s, u"pommes"_s}});
        QVERIFY(answer.contains(u"protected"_s) && answer.contains(u"Rien n'a été changé"_s));
        QCOMPARE(m_word->sources(), QStringList{u"Des pomme."_s});
        m_word->readOnly = false;
        m_word->documentId = 8; // fermé, un autre est ouvert
        QVERIFY(change({{u"pomme"_s, u"pommes"_s}}).contains(u"n'est plus ouvert"_s));
        m_word->documentId = 7;
        announce(43); // WordCraft relancé : les numéros de documents ont recommencé
        QVERIFY(change({{u"pomme"_s, u"pommes"_s}}).contains(u"a été fermé"_s));
        QCOMPARE(m_word->sources(), QStringList{u"Des pomme."_s});
        announce();
        m_word->breakAfter = 1; // fermé en plein travail
        QVERIFY(change({{u"pomme"_s, u"pommes"_s}}).contains(u"interrompue"_s));
    }

    void selection_data()
    {
        QTest::addColumn<QJsonObject>("from");
        QTest::addColumn<QJsonObject>("to");
        QTest::addColumn<QString>("expected");
        const QJsonObject note{{u"part"_s, 1}};
        QTest::newRow("corps") << at(u"body"_s, {0}, 19) << at(u"body"_s, {0}, 4) << u"pomme été"_s; // à rebours, note au milieu
        QTest::newRow("case") << at(u"body"_s, {1, 0, 1, 0}, 5) << at(u"body"_s, {1, 0, 1, 0}, 10) << u"chien"_s;
        QTest::newRow("note") << at(note, {0}, 4) << at(note, {0}, 7) << u"Une"_s;
        QTest::newRow("deux paragraphes") << at(u"body"_s, {0}, 21) << at(u"body"_s, {1, 0, 0, 0}, 3) << u"fin.\nLes"_s;
        QTest::newRow("hors du texte") << at(QJsonObject{{u"part"_s, 9}}, {0}, 0) << at(QJsonObject{{u"part"_s, 9}}, {0}, 3) << QString();
    }
    void selection()
    {
        QFETCH(QJsonObject, from);
        QFETCH(QJsonObject, to);
        QFETCH(QString, expected);
        m_word->from = from;
        m_word->to = to;
        open({{"Les pomme{n} [-x-]été, fin.", QList<QList<Cell>>{{{"Les chat"}, {"Deux chiens"}}}}, {{u"footnote"_s, {"{n} Une note."}}}});
        // La note compte 3 octets, le « x » supprimé 1, chaque « é » 2.
        QCOMPARE(m_connector->text().mid(m_connector->selectionStart(), m_connector->selectionLength()), expected);
    }

    void longDocument()
    {
        Document doc;
        for (int i = 0; i < 2100; ++i)
            doc.body << Block(Para(i == 2050 ? u"Des pomme."_s : u"Rien."_s));
        m_word->doc = doc;
        QString error;
        WordCraftConnector connector(m_dir.path());
        QVERIFY(!connector.open(&error)); // plutôt que d'en oublier la fin sans le dire
        QVERIFY(error.contains(u"sélectionnez"_s));
        m_word->from = at(u"body"_s, {2049}, 0);
        m_word->to = at(u"body"_s, {2051}, 5);
        open(doc);
        QCOMPARE(m_connector->text(), u"Rien.\nDes pomme.\nRien."_s);
        QCOMPARE(change({{u"pomme"_s, u"pommes"_s}}), u"fait"_s);
        QCOMPARE(m_word->sources()[2050], u"Des pommes."_s);
        doc.body[5] = Block(QList<QList<Cell>>{{{"Une pomme"}}}); // un tableau, au début
        m_word->from = m_word->to = at(u"body"_s, {5, 0, 0, 0}, 0);
        m_word->to[u"off"_s] = 9;
        open(doc);
        QCOMPARE(m_connector->text(), u"Une pomme"_s);
        QCOMPARE(change({{u"pomme"_s, u"pommes"_s}}), u"fait"_s);
        QCOMPARE(m_word->sources()[5], u"Une pommes"_s);
        doc.body.resize(2000); // juste à la limite : tout est lu
        m_word->from = m_word->to = at(u"body"_s, {0}, 0);
        open(doc);
        QCOMPARE(m_connector->text().count(u'\n'), 1999);
    }

    void empty()
    {
        m_word->doc.body = {"", " "};
        QString error;
        WordCraftConnector connector(m_dir.path());
        QVERIFY(!connector.open(&error));
        QVERIFY(error.contains(u"pas de texte"_s));
    }

    void permission()
    {
        const auto write = [&](const QByteArray &content) {
            QFile f(m_dir.filePath(u"config.toml"_s));
            QVERIFY(f.open(QIODevice::WriteOnly));
            f.write(content);
        };
        QVERIFY(!WordCraftConnector::allowed(m_dir.filePath(u"absent"_s)));
        write("[integrations]\nallowAgentControl = true\nconnectAgents = false\n");
        QVERIFY(!WordCraftConnector::allowed(m_dir.path()));
        write("[integrations]\nallowAgentControl = true\nconnectAgents = true\n");
        QVERIFY(WordCraftConnector::allowed(m_dir.path()));
        write("[integrations]\nallowAgentControl = false\nconnectAgents = true\n");
        QVERIFY(!WordCraftConnector::allowed(m_dir.path()));
    }

    void launcher()
    {
        QString error;
        QVERIFY(Settings::wordCraftConnector() != Settings::WordCraft::On);
        QVERIFY2(Settings::setWordCraftConnector(true, &error), qPrintable(error));
        QCOMPARE(Settings::wordCraftConnector(), Settings::WordCraft::On);
        QFile f(m_dir.filePath(u"donnees/applications/panacee-wordcraft.desktop"_s));
        QVERIFY(f.open(QIODevice::ReadOnly));
        const QString content = QString::fromUtf8(f.readAll());
        QVERIFY(content.contains(u"\nExec=\""_s + QCoreApplication::applicationDirPath() + u"/panacee\" --wordcraft\n"_s));
        QVERIFY(content.contains(u"\nX-KDE-Shortcuts=Meta+K\n"_s));
        QVERIFY(Settings::setWordCraftConnector(false, &error));
        QVERIFY(Settings::wordCraftConnector() != Settings::WordCraft::On);
        QVERIFY(!f.exists());
    }
};

QTEST_MAIN(TestWordCraft)
#include "tst_wordcraft.moc"
