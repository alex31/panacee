// SPDX-License-Identifier: GPL-3.0-or-later
#include "config.h"
#include "localprovider.h"
#include <QTest>

using namespace Qt::StringLiterals;

class TestLocal : public QObject {
    Q_OBJECT
private slots:
    void language()
    {
        QVERIFY(LocalProvider::looksEnglish(u"The list of items is on the desk and it was not for you."_s));
        QVERIFY(!LocalProvider::looksEnglish(u"La liste est sur le bureau."_s));
        QVERIFY(!LocalProvider::looksEnglish(u"Bonjour,"_s));
    }
    static Alert alert(qsizetype start, const QString &error, const QString &correction, const QString &type = u"gn"_s, const QString &rule = u"r__b1"_s)
    {
        Alert a;
        a.start = start, a.length = error.size(), a.error = error, a.correction = correction, a.type = type, a.rule = rule, a.line = u"1"_s;
        return a;
    }
    void positionsAfterOurCorrections()
    {
        // « Il ma dit que sa va. » : nous corrigeons « m'a », l'autre moteur « ça » dans le texte corrigé.
        const QList<Issue> own = {{3, 2, u"ma"_s, u"m'a"_s, {}, {}, {}}};
        const auto all = Fusion::combine(own, {alert(3, u"m'a"_s, u"ma"_s), alert(15, u"sa"_s, u"ça"_s)});
        QCOMPARE(all.size(), 2); // notre correction n'est pas défaite
        QCOMPARE(all[0].correction, u"m'a"_s);
        QCOMPARE(all[1].start, 14);
        QCOMPARE(all[1].correction, u"ça"_s);
    }
    void oneFixPerDisagreement()
    {
        const auto opinions = [](const QString &, const QList<Fusion::Proposal> &list) {
            QList<float> out;
            for (const auto &p : list) out << (p.form == u"leurs" ? 0.9f : p.form == u"clé" ? 0.4f : p.form == u"douteux" ? 0.01f : -1.f);
            return out;
        };
        const auto kept = Fusion::arbitrate(u"leur clés vu"_s, {alert(0, u"leur"_s, u"leurs"_s, u"gn"_s, u"g__b2_a1"_s), alert(5, u"clés"_s, u"clé"_s, u"gn"_s, u"g__b2_a2"_s),
                                                                 alert(10, u"vu"_s, u"douteux"_s, u"ppas"_s, u"p__b1"_s)}, opinions);
        QCOMPARE(kept.size(), 1);
        QCOMPARE(kept[0].correction, u"leurs"_s);
    }
    void farSuggestionIsNotApplied()
    {
        const auto kept = Fusion::arbitrate(u"le wokisme"_s, {alert(3, u"wokisme"_s, u"noises"_s, QString())}, {});
        QCOMPARE(kept.size(), 1);
        QCOMPARE(kept[0].correction, u"wokisme"_s);
        QCOMPARE(kept[0].alternatives, QStringList{u"noises"_s});
    }
    void noise()
    {
        QVERIFY(Fusion::isNoise(u"Le CES est là"_s, alert(3, u"CES"_s, u"ces"_s)));
        QVERIFY(Fusion::isNoise(u"venu mais"_s, alert(4, u" mais"_s, u", mais"_s, u"virg"_s, u"g0__virg_virgules_manquantes__b1_a1_1"_s)));
        QVERIFY(Fusion::isNoise(u"parler le français"_s, alert(10, u"français"_s, u"Français"_s, u"maj"_s, u"g2__maj_gentilés__b1"_s)));
        QVERIFY(!Fusion::isNoise(u"tous les français"_s, alert(9, u"français"_s, u"Français"_s, u"maj"_s, u"g2__maj_gentilés__b1"_s)));
        QVERIFY(Fusion::isNoise(u"Bonjour Lagarde"_s, alert(8, u"Lagarde"_s, u"Hagarde"_s, QString())));
        QVERIFY(!Fusion::isNoise(u"Ca va"_s, alert(0, u"Ca"_s, u"Ça"_s, QString())));
        QVERIFY(!Fusion::isNoise(u"une pome"_s, alert(4, u"pome"_s, u"pomme"_s, QString())));
    }
    void together()
    {
        LocalProvider p(qEnvironmentVariable("PANACEE_TEST_GRAMMALECTE"));
        CheckResult r;
        bool done = false;
        const QString t = u"Ils ont perdu leur clés. Il ma prêté une échelle."_s;
        p.check(t, {}, [&](const CheckResult &x) { r = x; done = true; });
        QTRY_VERIFY_WITH_TIMEOUT(done, 15000);
        QVERIFY2(r.ok(), qPrintable(r.failure));
        QCOMPARE(r.issues.size(), 2);
        QCOMPARE(r.issues[0].correction, u"leurs"_s);
        QCOMPARE(r.issues[1].correction, u"m'a"_s);
    }
    void addresses() // Grammalecte y voit des pluriels : nos exceptions valent pour lui aussi
    {
        LocalProvider p(qEnvironmentVariable("PANACEE_TEST_GRAMMALECTE"));
        CheckResult r;
        bool done = false;
        p.check(u"Nos bureaux :\n5 résidence Les Pins\n3 cité Bergère\n40 esplanade du Général\n2, avenue Léo Ferré\n12 Grande Rue\n"_s, {},
                [&](const CheckResult &x) { r = x; done = true; });
        QTRY_VERIFY_WITH_TIMEOUT(done, 15000);
        QVERIFY2(r.ok(), qPrintable(r.failure));
        QVERIFY2(r.issues.isEmpty(), qPrintable(r.issues.value(0).error));
    }
    void wrappedLines()
    {
        LocalProvider p({}, LocalProvider::OwnOnly);
        for (const QString &nl : {u"\n"_s, u" \n"_s}) { // la seconde : courriels « format=flowed »
            const QString text = u"Les enfants que j'ai vus hier dans le grand parc de la ville près de la"_s + nl + u"maison était très contents."_s;
            CheckResult r;
            bool ended = false;
            p.check(text, {}, [&](const CheckResult &x) { r = x; ended = true; });
            QTRY_VERIFY(ended);
            QCOMPARE(r.issues.size(), 1);
            QCOMPARE(r.issues[0].correction, u"étaient"_s);
            QCOMPARE(text.sliced(r.issues[0].start, r.issues[0].length), u"était"_s);
        }
    }
    void englishIsAsynchronous()
    {
        LocalProvider p;
        CheckResult r;
        bool done = false;
        p.check(u"This is the end of the story and it is for you."_s, {}, [&](const CheckResult &x) { r = x; done = true; });
        QVERIFY(!done);
        QTRY_VERIFY(done);
        QVERIFY(r.ok() && !r.notice.isEmpty());
    }
    void grammalecte()
    {
        LocalProvider p(qEnvironmentVariable("PANACEE_TEST_GRAMMALECTE"), LocalProvider::GrammalecteOnly);
        CheckResult r;
        bool done = false;
        const QString t = u"Bonjour 😀.\n😀 Il a manger une pome."_s;
        p.check(t, {}, [&](const CheckResult &x) { r = x; done = true; });
        QTRY_VERIFY_WITH_TIMEOUT(done, 15000);
        if (r.failure.contains(u"pas installé"_s))
            QSKIP("Grammalecte n'est pas installé");
        QVERIFY2(r.ok(), qPrintable(r.failure));
        QCOMPARE(r.issues.size(), 2);
        QCOMPARE(r.issues[0].error, u"manger"_s); // positions justes malgré les emojis
        QCOMPARE(r.issues[0].correction, u"mangé"_s);
        QCOMPARE(r.issues[1].error, u"pome"_s);
        QVERIFY(r.issues[1].alternatives.contains(u"pommes"_s));
    }
};

QTEST_GUILESS_MAIN(TestLocal)
#include "tst_local.moc"
