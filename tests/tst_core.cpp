// SPDX-License-Identifier: GPL-3.0-or-later
#include "corpus.h"
#include "openaiprovider.h"
#include "textedit.h"
#include <QJsonArray>
#include <QJsonDocument>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTest>

using namespace Qt::StringLiterals;

static Issue make(const QString &text, const QString &error, const QString &correction)
{
    Issue i;
    i.start = text.indexOf(error);
    i.length = error.size();
    i.error = error;
    i.correction = correction;
    return i;
}

static QJsonObject response(const QJsonArray &issues)
{
    const QString json = QString::fromUtf8(QJsonDocument(QJsonObject{{u"issues"_s, issues}}).toJson());
    return {{u"status"_s, u"completed"_s},
            {u"output"_s, QJsonArray{
                QJsonObject{{u"type"_s, u"reasoning"_s}},
                QJsonObject{{u"type"_s, u"message"_s},
                            {u"content"_s, QJsonArray{QJsonObject{{u"type"_s, u"output_text"_s},
                                                                  {u"text"_s, json}}}}}}},
            {u"usage"_s, QJsonObject{{u"input_tokens"_s, 1000},
                                     {u"input_tokens_details"_s, QJsonObject{{u"cached_tokens"_s, 500}}},
                                     {u"output_tokens"_s, 200},
                                     {u"output_tokens_details"_s, QJsonObject{{u"reasoning_tokens"_s, 50}}}}}};
}

static QJsonObject item(const QString &excerpt, const QString &error, const QString &correction)
{
    return {{u"excerpt"_s, excerpt}, {u"error"_s, error}, {u"correction"_s, correction},
            {u"category"_s, u"accord"_s}, {u"explanation"_s, u"x"_s}};
}

class TestCore : public QObject {
    Q_OBJECT
private slots:
    void locateRespectsWordsAndExcerpt()
    {
        const QString t = u"Il a la clé. Elle a mangé."_s;
        QCOMPARE(TextEdit::locate(t, u"Elle a mangé"_s, u"a"_s), 18);
        QCOMPARE(TextEdit::locate(t, u"introuvable"_s, u"a"_s), -1);   // ambigu
        QCOMPARE(TextEdit::locate(t, u"introuvable"_s, u"clé"_s), 8);  // unique
        QCOMPARE(TextEdit::locate(t, {}, u"mang"_s), -1);              // pas un mot entier
        QCOMPARE(TextEdit::locate(u"l’arbre"_s, u"l'arbre"_s, u"l'arbre"_s), 0);
    }
    void locateSkipsUsed()
    {
        const QString t = u"si si"_s;
        QCOMPARE(TextEdit::locate(t, t, u"si"_s, {make(t, u"si"_s, u"oui"_s)}), 3);
    }
    void atomizeSplitsWords()
    {
        const QString t = u"Ils a mangé les pomme."_s;
        const auto atoms = TextEdit::atomize(make(t, u"a mangé les pomme"_s, u"ont mangé les pommes"_s));
        QCOMPARE(atoms.size(), 2);
        QCOMPARE(atoms[0].error, u"a"_s);
        QCOMPARE(atoms[1].correction, u"pommes"_s);
        QCOMPARE(atoms[1].start, t.indexOf(u"pomme"_s));
        QCOMPARE(TextEdit::apply(t, atoms), u"Ils ont mangé les pommes."_s);
    }
    void atomizeLongText()
    {
        QString a;
        for (int i = 0; i < 6000; ++i)
            a += u"Ligne %1 avec une pomme.\n"_s.arg(i);
        QString b = a;
        b.replace(u"Ligne 10 avec une pomme"_s, u"Ligne 10 avec des pommes"_s)
         .replace(u"Ligne 5990 avec"_s, u"Ligne 5990 sans"_s);
        const auto atoms = TextEdit::atomize(make(a, a, b));
        QCOMPARE(atoms.size(), 3);
        QCOMPARE(atoms[2].correction, u"sans"_s);
        QCOMPARE(TextEdit::apply(a, atoms), b);
    }
    void shrink()
    {
        const Issue s = TextEdit::shrink(make(u"la pomme"_s, u"pomme"_s, u"pommes"_s));
        QCOMPARE(s.start, 8);
        QCOMPARE(s.length, 0);
        QCOMPARE(s.correction, u"s"_s);
        // Accent combinant et emoji restent entiers.
        QCOMPARE(TextEdit::shrink(make(u"e"_s, u"e"_s, u"e\u0301"_s)).correction, u"e\u0301"_s);
        QCOMPARE(TextEdit::shrink(make(u"😀"_s, u"😀"_s, u"😁"_s)).correction, u"😁"_s);
    }
    void apostrophes()
    {
        QCOMPARE(TextEdit::keepApostrophes(u"l'an"_s, u"l’été"_s), u"l'été"_s);
        QCOMPARE(TextEdit::keepApostrophes(u"l’an"_s, u"l’été"_s), u"l’été"_s);
    }
    void splitKeepsEverything()
    {
        QString t;
        for (int i = 0; i < 50; ++i)
            t += u"Une phrase. Une autre phrase.\n"_s;
        QString joined;
        for (const auto &c : TextEdit::split(t, 100)) {
            QVERIFY(c.text.size() <= 100);
            QCOMPARE(c.start, joined.size());
            joined += c.text;
        }
        QCOMPARE(joined, t);
        QCOMPARE(TextEdit::split(QString(250, u'a'), 100).size(), 3);
    }
    void scoring()
    {
        TestCase c;
        QString error;
        QVERIFY(Corpus::parseLine(u"x\tt\tJe {pas=>ne pas|n'ai pas} vu {ses=>ces} deux {chat=>chats}."_s, &c, &error));
        QCOMPARE(c.text, u"Je pas vu ses deux chat."_s);
        const Score s = Corpus::score(c, {make(c.text, u"Je pas"_s, u"Je n'ai pas"_s),
                                          make(c.text, u"ses"_s, u"les"_s),
                                          make(c.text, u"deux"_s, u"trois"_s)});
        QCOMPARE(s.corrected, 1);
        QCOMPARE(s.detected, 1);
        QCOMPARE(s.missed(), 1);
        QCOMPARE(s.falseAlarms, 1);
        QVERIFY(!Corpus::parseLine(u"x\tt\tJe {pas"_s, &c, &error));
    }
    void scoringAcceptsAdjacentInsertion()
    {
        TestCase c;
        QString error;
        QVERIFY(Corpus::parseLine(u"x\tt\tBesoin {plus temps=>de plus de temps} ici."_s, &c, &error));
        const Score good = Corpus::score(c, {make(c.text, u"Besoin plus temps"_s, u"Besoin de plus de temps"_s)});
        QCOMPARE(good.corrected, 1);
        QCOMPARE(good.falseAlarms, 0);
        const Score far = Corpus::score(c, {make(c.text, u"ici"_s, u"ici même"_s)});
        QCOMPARE(far.missed(), 1);
        QCOMPARE(far.falseAlarms, 1);
    }
    void perfectAnswerScoresFull()
    {
        // Chaque variante acceptée du corpus doit être reconnue comme juste.
        for (const char *name : {"corpus_fr.tsv", "corpus_en.tsv"}) {
            QString error;
            const auto cases = Corpus::load(QFINDTESTDATA("../bench/"_L1 + QLatin1StringView(name)), &error);
            QVERIFY2(!cases.isEmpty(), qPrintable(error));
            for (const TestCase &c : cases) {
                QList<Issue> issues;
                for (const auto &e : c.expected) {
                    const QString wrong = c.text.mid(e.start, e.length);
                    QVERIFY2(!e.accepted.contains(wrong), qPrintable(c.id));
                    Issue i;
                    i.start = e.start; i.length = e.length;
                    i.error = wrong; i.correction = e.accepted.last();
                    issues << i;
                }
                const Score s = Corpus::score(c, issues);
                QVERIFY2(s.corrected == s.expected && !s.falseAlarms, qPrintable(s.details.join(u'\n')));
            }
        }
    }
    void parse()
    {
        const QString t = u"Il a la clé. Elle a mangé."_s;
        const auto r = OpenAiProvider::parseCheck(
            response({item(u"Elle a mangé"_s, u"a"_s, u"avait"_s), item(u"Il a"_s, u"Il"_s, u"On"_s),
                      item(u"zzz"_s, u"zzz"_s, u"y"_s), item(u"clé"_s, u"clé"_s, u"clé"_s)}), t);
        QVERIFY(r.ok());
        QCOMPARE(r.issues.size(), 2);
        QCOMPARE(r.issues[0].start, 0);
        QCOMPARE(r.issues[1].start, 18);
        QCOMPARE(r.unlocated.size(), 1);
        QCOMPARE(r.usage.cached, 500);
        QVERIFY(!OpenAiProvider::parseCheck({{u"status"_s, u"incomplete"_s}}, t).ok());
    }
    void httpRoundTrip_data()
    {
        QTest::addColumn<QByteArray>("status");
        QTest::addColumn<QJsonObject>("body");
        QTest::addColumn<bool>("ok");
        QTest::newRow("ok") << QByteArray("200 OK")
                            << response({item(u"Elle a"_s, u"a"_s, u"avait"_s)}) << true;
        QTest::newRow("crédit épuisé")
            << QByteArray("429 Too Many Requests")
            << QJsonObject{{u"error"_s, QJsonObject{{u"message"_s, u"épuisé"_s}}}} << false;
    }
    void httpRoundTrip()
    {
        QFETCH(QByteArray, status);
        QFETCH(QJsonObject, body);
        QFETCH(bool, ok);
        QTcpServer server;
        QVERIFY(server.listen(QHostAddress::LocalHost));
        QByteArray received;
        connect(&server, &QTcpServer::newConnection, this, [&] {
            QTcpSocket *s = server.nextPendingConnection();
            connect(s, &QTcpSocket::readyRead, s, [&, s] {
                received += s->readAll();
                const qsizetype split = received.indexOf("\r\n\r\n");
                if (split < 0 || !received.endsWith('}')) return;
                const QByteArray payload = QJsonDocument(body).toJson();
                s->write("HTTP/1.1 " + status + "\r\nContent-Type: application/json\r\nContent-Length: "
                         + QByteArray::number(payload.size()) + "\r\nConnection: close\r\n\r\n" + payload);
                s->disconnectFromHost();
            });
        });
        OpenAiProvider::Config config;
        config.apiKey = u"cle-de-test"_s;
        config.baseUrl = QUrl(u"http://127.0.0.1:%1/v1"_s.arg(server.serverPort()));
        OpenAiProvider provider(config);
        CheckResult result;
        bool done = false;
        provider.check(u"Elle a mangé."_s, {}, [&](const CheckResult &r) { result = r; done = true; });
        QTRY_VERIFY(done);
        QVERIFY(received.startsWith("POST /v1/responses "));
        QVERIFY(received.contains("Bearer cle-de-test"));
        QCOMPARE(result.ok(), ok);
        if (ok) {
            QCOMPARE(result.issues.size(), 1);
            QCOMPARE(provider.cost(result.usage), (500 * 2.0 + 500 * 0.1 + 200 * 10.0) / 1e6);
        } else {
            QVERIFY2(result.failure.contains(u"épuisé"_s), qPrintable(result.failure));
        }
    }
};

QTEST_GUILESS_MAIN(TestCore)
#include "tst_core.moc"
