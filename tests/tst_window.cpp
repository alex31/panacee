// SPDX-License-Identifier: GPL-3.0-or-later
#include "config.h"
#include "busybanner.h"
#include "correctoredit.h"
#include "connector.h"
#include "correctorwindow.h"
#include "settings.h"
#include <QAction>
#include <QClipboard>
#include <QFile>
#include <QFileInfo>
#include <QComboBox>
#include <QFrame>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QMessageBox>
#include <QLineEdit>
#include <QPushButton>
#include <QSettings>
#include <QStackedWidget>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QTest>
#include <QTextBrowser>
#include <QTimer>
#include <QToolButton>
#include <unistd.h>

using namespace Qt::StringLiterals;

// Moteur factice : corrige quelques mots connus, réécrit en majuscules.
class FakeProvider : public Provider {
public:
    int delay = 0;
    QString failure;
    QStringList contexts, texts;
    QString name() const override { return u"factice"_s; }
    double cost(const Usage &u) const override { return double(u.output); }
    void check(const QString &text, const QString &context, CheckCallback done) override
    {
        contexts << context;
        texts << text;
        CheckResult r;
        r.failure = failure;
        r.usage.output = 1;
        const std::tuple<QString, QString, QString> known[] = {
            {u"a mangé"_s, u"ont mangé"_s, u"accord"_s}, {u"pomme"_s, u"pommes"_s, u"accord"_s},
            {u"sèches"_s, u"mouillées"_s, u"sens"_s},    {u"Panassée"_s, u"Panacée"_s, u"orthographe"_s}};
        for (const auto &[error, correction, category] : known)
            for (qsizetype p = text.indexOf(error); p >= 0; p = text.indexOf(error, p + 1))
                r.issues << Issue{p, error.size(), error, correction, category, u"<b>règle</b>"_s};
        QTimer::singleShot(delay, &m_context, [=] { done(r); });
    }
    void rewrite(const QString &text, const QString &, RewriteCallback done) override
    {
        RewriteResult r;
        r.failure = failure;
        r.text = text.toUpper();
        QTimer::singleShot(delay, &m_context, [=] { done(r); });
    }

private:
    QObject m_context;
};

class TestWindow : public QObject {
    Q_OBJECT
    QTemporaryDir m_dir;
    std::shared_ptr<FakeProvider> m_fake;
    std::unique_ptr<CorrectorWindow> m_w;
    QList<Config::Engine> m_engines;

    void checkText(const QString &text)
    {
        m_w->setText(text);
        m_w->run();
        QTRY_VERIFY(!m_w->m_session.running());
    }

private slots:
    void initTestCase()
    {
        // Rien ne doit toucher à la vraie configuration de l'utilisateur.
        qputenv("XDG_CONFIG_HOME", m_dir.path().toUtf8());
        QCoreApplication::setOrganizationName(u"panacee"_s);
        QCoreApplication::setApplicationName(u"panacee"_s);
        QSettings::setPath(QSettings::NativeFormat, QSettings::UserScope, m_dir.path());
        QVERIFY(Config::apiKeyPath().startsWith(m_dir.path()));
    }
    void init()
    {
        QSettings().clear();
        m_engines.clear();
        m_fake = std::make_shared<FakeProvider>();
        m_w = std::make_unique<CorrectorWindow>([this](Config::Engine e, QString *) { m_engines << e; return m_fake; });
        m_w->show();
    }
    void cleanup()
    {
        m_w->m_edit->document()->setModified(false);
        m_w.reset();
    }

    void apiKeyFile()
    {
        QString error;
        QCOMPARE(Config::apiKey(), QString());
        QVERIFY(!Settings::createProvider(Config::Engine::Ai, &error));
        QVERIFY(!error.isEmpty());
        QVERIFY(Config::saveApiKey(u"abc"_s, &error));
        QCOMPARE(Config::apiKey(), u"abc"_s);
        const auto others = QFile::ReadGroup | QFile::WriteGroup | QFile::ReadOther | QFile::WriteOther;
        QVERIFY(!(QFileInfo(Config::apiKeyPath()).permissions() & others));
        QVERIFY(Settings::createProvider(Config::Engine::Ai, &error));
        QVERIFY(Config::saveApiKey({}, &error));
        QVERIFY(!QFile::exists(Config::apiKeyPath()));
    }
    void checkAcceptUndo()
    {
        const QString t = u"Les enfants a mangé les pomme.\nRoutes sèches !"_s;
        checkText(t);
        QCOMPARE(m_w->m_items.size(), 3);
        QVERIFY(m_w->m_bubble->isVisible());
        QVERIFY(m_w->m_bubbleText->text().contains(u"&lt;b&gt;"_s)); // le HTML du modèle est neutralisé
        m_w->m_accept->trigger();
        QCOMPARE(m_w->text(), u"Les enfants ont mangé les pomme.\nRoutes sèches !"_s);
        QCOMPARE(m_w->currentItem()->issue.error, u"pomme"_s); // passe à la suivante
        m_w->m_ignore->trigger();
        QCOMPARE(m_w->currentItem()->issue.error, u"sèches"_s);
        m_w->m_accept->trigger();
        QCOMPARE(m_w->text(), u"Les enfants ont mangé les pomme.\nRoutes mouillées !"_s);
        QVERIFY(m_w->m_items.isEmpty());
        m_w->m_edit->undo();
        m_w->m_edit->undo();
        QCOMPARE(m_w->text(), t);
    }
    void acceptAllIsOneUndo()
    {
        const QString t = u"Il a mangé une pomme, elle a mangé une pomme."_s;
        checkText(t);
        m_w->m_acceptAll->trigger();
        QCOMPARE(m_w->text(), u"Il ont mangé une pommes, elle ont mangé une pommes."_s);
        m_w->m_edit->undo();
        QCOMPARE(m_w->text(), t);
    }
    void filter()
    {
        checkText(u"Une pomme, routes sèches."_s);
        m_w->m_filter = Family::Meaning;
        m_w->refresh();
        QCOMPARE(m_w->shownItems().size(), 1);
        m_w->m_acceptAll->trigger(); // ne touche que ce qui est affiché
        QCOMPARE(m_w->text(), u"Une pomme, routes mouillées."_s);
    }
    void editingKeepsPositions()
    {
        checkText(u"Une pomme et une pomme."_s);
        QCOMPARE(m_w->m_items.size(), 2);
        QTextCursor c(m_w->m_edit->document());
        c.insertText(u"Voici : "_s);
        QCOMPARE(m_w->m_items.size(), 2);
        c.setPosition(m_w->m_items[0].cursor.selectionStart() + 2);
        c.insertText(u"X"_s); // mot modifié : sa faute disparaît
        QCOMPARE(m_w->m_items.size(), 1);
        m_w->acceptItem(m_w->m_items[0].id);
        QCOMPARE(m_w->text(), u"Voici : Une poXmme et une pommes."_s);
    }
    void editingDuringCheck()
    {
        m_fake->delay = 50;
        m_w->setText(u"Une pomme."_s);
        m_w->run();
        QTextCursor c(m_w->m_edit->document());
        c.insertText(u"Oui. "_s);
        QTRY_VERIFY(!m_w->m_session.running());
        QCOMPARE(m_w->m_items.size(), 1);
        m_w->m_accept->trigger();
        QCOMPARE(m_w->text(), u"Oui. Une pommes."_s);
    }
    void longTextIsSplitWithContext()
    {
        QString t;
        for (int i = 0; i < 100; ++i)
            t += u"Voici une pomme rouge sur la table du salon.\n\n"_s;
        checkText(t);
        QVERIFY(m_fake->contexts.size() >= 3);
        QVERIFY(m_fake->contexts.first().isEmpty());
        QVERIFY(!m_fake->contexts.last().isEmpty());
        QCOMPARE(m_w->m_items.size(), 100);
        m_w->m_acceptAll->trigger();
        QCOMPARE(m_w->text(), QString(t).replace(u"pomme"_s, u"pommes"_s));
    }
    void checkSelectionOnly()
    {
        const QString quoted = u"\n> Une pomme citée."_s, reply = u"Bonjour. Ma pomme verte."_s;
        m_w->setText(u"Une pomme avant. "_s + reply + quoted);
        QTextCursor c(m_w->m_edit->document());
        c.setPosition(19); // au milieu de « Bonjour » : la sélection s'étend au mot
        c.setPosition(17 + int(reply.size()), QTextCursor::KeepAnchor);
        m_w->m_edit->setTextCursor(c);
        QCOMPARE(m_w->m_run->text(), u"Corriger la sélection"_s);
        m_fake->contexts.clear();
        m_fake->texts.clear();
        m_w->run();
        QTRY_VERIFY(!m_w->m_session.running());
        QCOMPARE(m_fake->texts, QStringList{reply}); // rien d'autre n'est transmis
        QCOMPARE(m_fake->contexts.join(QString()), QString());
        QCOMPARE(m_w->m_items.size(), 1);
        QVERIFY(m_w->m_state->text().contains(u"élection"_s));
        // L'approfondissement porte sur la même partie, même si le curseur a bougé.
        m_w->m_edit->moveCursor(QTextCursor::Start);
        m_fake->texts.clear();
        m_w->m_deepen->click();
        QTRY_VERIFY(!m_w->m_session.running());
        QCOMPARE(m_fake->texts, QStringList{reply});
        m_w->acceptAll();
        QCOMPARE(m_w->text(), u"Une pomme avant. Bonjour. Ma pommes verte."_s + quoted);
        m_w->m_edit->moveCursor(QTextCursor::Start);
        QCOMPARE(m_w->m_run->text(), u"Corriger"_s);
        m_w->run();
        QTRY_VERIFY(!m_w->m_session.running());
        QVERIFY(m_w->m_items.size() >= 2); // sans sélection : tout le texte
    }
    void receivedSelection()
    {
        m_w->receive(u"Une pomme. Une pomme."_s, u"x"_s, 11, 10);
        m_fake->texts.clear();
        m_w->run();
        QTRY_VERIFY(!m_w->m_session.running());
        QCOMPARE(m_fake->texts, QStringList{u"Une pomme."_s});
        QCOMPARE(m_w->m_items.size(), 1);
        QCOMPARE(m_w->m_items[0].cursor.selectionStart(), 15);
        m_w->receive(u"Une"_s, u"x"_s, 2, 5000); // valeurs hors limites sans danger
        m_w->receive(u"Une"_s, u"x"_s, 50, 5);
        m_w->m_edit->document()->setModified(false);
    }
    void engineChoice()
    {
        QCOMPARE(m_w->engine(), Config::Engine::Local); // par défaut, rien ne part sur le réseau
        QVERIFY(m_w->m_deepen->isHidden());
        checkText(u"Une pomme."_s);
        QCOMPARE(m_engines, QList{Config::Engine::Local});
        QVERIFY(m_w->m_deepen->isVisible());
        QVERIFY(m_w->m_state->text().contains(u"peuvent subsister"_s));
        m_w->m_deepen->click();
        QTRY_VERIFY(!m_w->m_session.running());
        QCOMPARE(m_engines.last(), Config::Engine::Ai);
        QVERIFY(m_w->m_deepen->isHidden());
        m_w->m_engine->setCurrentIndex(0);
        m_w->m_directive->setText(u"plus poli"_s);
        m_w->run();
        QCOMPARE(m_engines.last(), Config::Engine::Ai);
        QTRY_COMPARE(m_w->m_center->currentIndex(), 1);
        Config::setDefaultEngine(Config::Engine::Ai);
        CorrectorWindow other([this](Config::Engine, QString *) { return m_fake; });
        QCOMPARE(other.engine(), Config::Engine::Ai);
    }
    void alternatives()
    {
        checkText(u"Une pomme sèches."_s);
        m_w->m_items[0].issue.alternatives = {u"poire"_s, u"prune"_s};
        m_w->m_items[1].issue.correction = m_w->m_items[1].issue.error; // sans remède
        m_w->refresh();
        QVERIFY(m_w->m_bubbleOthers->text().contains(u"prune"_s));
        m_w->acceptAlternative(1);
        QCOMPARE(m_w->text(), u"Une prune sèches."_s);
        QVERIFY(!m_w->m_accept->isEnabled());
        m_w->acceptAll();
        QCOMPARE(m_w->text(), u"Une prune sèches."_s);
        QCOMPARE(m_w->m_items.size(), 1);
    }
    void personalWord()
    {
        checkText(u"Panassée et Panassée."_s);
        m_w->m_learn->trigger();
        QVERIFY(m_w->m_items.isEmpty());
        checkText(u"Panassée."_s);
        QVERIFY(m_w->m_items.isEmpty());
    }
    void stopDiscardsAnswer()
    {
        m_fake->delay = 50;
        m_w->setText(u"Une pomme."_s);
        m_w->run();
        m_w->stop();
        QTest::qWait(120);
        QVERIFY(m_w->m_items.isEmpty());
        QVERIFY(!m_w->m_checked);
    }
    void busyBannerFollowsWork()
    {
        QVERIFY(m_w->m_busy->isHidden());
        m_fake->delay = 50;
        for (const QString &directive : {QString(), u"plus poli"_s}) {
            m_w->setText(u"Une pomme."_s);
            m_w->m_directive->setText(directive);
            m_w->run();
            QVERIFY(m_w->m_busy->isVisible());
            QCOMPARE(m_w->cursor().shape(), Qt::BusyCursor);
            QTRY_VERIFY(m_w->m_busy->isHidden());
            QCOMPARE(m_w->cursor().shape(), Qt::ArrowCursor);
        }
        m_w->closeProposal();
        m_w->run();
        m_w->stop();
        QVERIFY(m_w->m_busy->isHidden());
        m_fake->failure = u"panne"_s;
        m_w->run();
        QTRY_VERIFY(m_w->m_busy->isHidden());
    }
    void failureIsNotSuccess()
    {
        m_fake->failure = u"crédit épuisé"_s;
        checkText(u"Une pomme."_s);
        QVERIFY(m_w->m_state->text().contains(u"crédit épuisé"_s));
        QVERIFY(!m_w->m_checked);
    }
    void rewriteWholeText()
    {
        const QString t = u"\nBonjour,\n\nmerci.\n"_s;
        m_w->setText(t);
        m_w->m_directive->setText(u"plus fort"_s);
        QCOMPARE(m_w->m_run->text(), u"Reformuler (IA)"_s);
        m_w->run();
        QTRY_COMPARE(m_w->m_center->currentIndex(), 1);
        QCOMPARE(m_w->text(), t); // rien ne change avant accord
        m_w->m_diffToggle->setChecked(true);
        m_w->adoptProposal();
        QCOMPARE(m_w->text(), t.toUpper()); // blancs de bord conservés
        QVERIFY(m_w->m_directive->text().isEmpty());
        QVERIFY(!m_w->m_edit->isReadOnly());
        QCOMPARE(Settings::directives(), QStringList{u"plus fort"_s});
        m_w->m_edit->undo();
        QCOMPARE(m_w->text(), t);
    }
    void rewriteSelectionThenReject()
    {
        m_w->setText(u"un deux trois"_s);
        QTextCursor c(m_w->m_edit->document());
        c.setPosition(3);
        c.setPosition(7, QTextCursor::KeepAnchor);
        m_w->m_edit->setTextCursor(c);
        m_w->m_directive->setText(u"x"_s);
        m_w->run();
        QTRY_COMPARE(m_w->m_center->currentIndex(), 1);
        QCOMPARE(m_w->m_proposal, u"DEUX"_s);
        m_w->closeProposal();
        QCOMPARE(m_w->text(), u"un deux trois"_s);
        m_w->run();
        QTRY_COMPARE(m_w->m_center->currentIndex(), 1);
        m_w->adoptProposal();
        QCOMPARE(m_w->text(), u"un DEUX trois"_s);
    }
    void fileRoundTrip()
    {
        // Espace insécable, CRLF et caractère hors du plan de base doivent survivre.
        const QByteArray content = u"Il dit\u00A0: «\u00A0pomme\u00A0» 😀\r\nfin\r\n"_s.toUtf8();
        const QString path = m_dir.filePath(u"essai.txt"_s);
        QFile f(path);
        QVERIFY(f.open(QIODevice::WriteOnly) && f.write(content) > 0);
        f.close();
        QVERIFY(m_w->openFile(path));
        QVERIFY(m_w->save());
        QVERIFY(f.open(QIODevice::ReadOnly));
        QCOMPARE(f.readAll(), content);
        f.close();
        m_w->run();
        QTRY_COMPARE(m_w->m_items.size(), 1);
        m_w->m_accept->trigger();
        QVERIFY(m_w->save());
        QVERIFY(f.open(QIODevice::ReadOnly));
        QCOMPARE(f.readAll(), QByteArray(content).replace("pomme", "pommes"));
    }
    void connector_data()
    {
        QTest::addColumn<QByteArray>("reply");
        QTest::addColumn<bool>("closed");
        QTest::newRow("accepté") << QByteArray(R"({"type":"fait"})") << true;
        QTest::newRow("refusé") << QByteArray(R"({"type":"erreur","message":"Champ modifié."})") << false;
        QTest::newRow("Firefox fermé") << QByteArray() << false;
    }
    void connector()
    {
        QFETCH(QByteArray, reply);
        QFETCH(bool, closed);
        int in[2], out[2];
        QVERIFY(!pipe(in) && !pipe(out));
        const auto send = [&](const QByteArray &json) {
            const quint32 n = quint32(json.size());
            const QByteArray f = QByteArray(reinterpret_cast<const char *>(&n), 4) + json;
            for (char c : f) // octet par octet : le découpage des lectures ne doit rien changer
                QCOMPARE(::write(in[1], &c, 1), 1);
        };
        Connector link(in[0], out[1]);
        m_w->attach(&link);
        connect(&link, &Connector::textReceived, m_w.get(), [&](const QString &t, const QString &title, int start, int length) {
            m_w->receive(t, title, start, length);
            m_w->run();
        });
        send(QJsonDocument(QJsonObject{{u"type"_s, u"corriger"_s}, {u"texte"_s, u"Été : une pomme.\nFin"_s},
                                       {u"titre"_s, u"Courriel"_s}}).toJson());
        QTRY_COMPARE(m_w->m_items.size(), 1);
        m_w->m_accept->trigger();
        m_w->sendBack();
        quint32 n = 0;
        QCOMPARE(::read(out[0], &n, 4), 4);
        QByteArray json(n, 0);
        QCOMPARE(::read(out[0], json.data(), n), ssize_t(n));
        const QJsonArray changes = QJsonDocument::fromJson(json).object()[u"modifications"].toArray();
        QCOMPARE(changes.size(), 1);
        QCOMPARE(changes[0][u"debut"].toInt(), 15);
        QCOMPARE(changes[0][u"longueur"].toInt(), 0);
        QCOMPARE(changes[0][u"texte"].toString(), u"s"_s);
        QVERIFY(m_w->isVisible()); // on attend la confirmation
        if (reply.isEmpty()) ::close(in[1]); else send(reply);
        if (closed) {
            QTRY_VERIFY(!m_w->isVisible());
        } else {
            QTRY_VERIFY(!m_w->m_connector);
            QVERIFY(m_w->isVisible());
            QCOMPARE(m_w->text(), u"Été : une pommes.\nFin"_s); // rien n'est perdu
            QVERIFY(!m_w->m_edit->isReadOnly());
            QCOMPARE(m_w->m_done->text(), u"Copier et fermer"_s);
            for (auto *box : m_w->findChildren<QMessageBox *>()) box->close();
        }
        if (!reply.isEmpty()) ::close(in[1]);
        ::close(in[0]); ::close(out[0]); ::close(out[1]);
    }
    void copyAndCloseKeepsNbsp()
    {
        m_w->setText(u"Oui\u00A0!"_s);
        m_w->copyAndClose();
        QCOMPARE(QApplication::clipboard()->text(), u"Oui\u00A0!"_s);
        QVERIFY(!m_w->isVisible());
    }
};

QTEST_MAIN(TestWindow)
#include "tst_window.moc"
