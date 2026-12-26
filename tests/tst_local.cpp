// SPDX-License-Identifier: GPL-3.0-or-later
#include "config.h"
#include "localprovider.h"
#include "localtext.h"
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
            QList<Fusion::Opinion> out;
            for (const auto &p : list) out << Fusion::Opinion{p.form == u"leurs" ? 0.9f : p.form == u"clé" ? 0.4f : p.form == u"douteux" ? 0.01f : -1.f};
            return out;
        };
        const auto kept = Fusion::arbitrate(u"leur clés vu"_s, {alert(0, u"leur"_s, u"leurs"_s, u"gn"_s, u"g__b2_a1"_s), alert(5, u"clés"_s, u"clé"_s, u"gn"_s, u"g__b2_a2"_s),
                                                                 alert(10, u"vu"_s, u"douteux"_s, u"ppas"_s, u"p__b1"_s)}, opinions);
        QCOMPARE(kept.size(), 1);
        QCOMPARE(kept[0].correction, u"leurs"_s);
    }
    void twoReadings()
    {
        const QString text = u"Il a montré."_s;
        const QList<Issue> own = {{3, 1, u"a"_s, u"à"_s, {}, {}}};
        const QList<Alert> later = {alert(5, u"montré"_s, u"montrer"_s, u"infi"_s)};
        QVERIFY(Fusion::needsOriginal(own, later));
        QVERIFY(!Fusion::needsOriginal(own, {}));
        QVERIFY(!Fusion::needsOriginal({}, later));
        // Le passage de « a » à « à » a fait inventer un infinitif à la seconde lecture.
        QVERIFY(Fusion::reconcile(text, own, {}, later, {}).isEmpty());
        const auto confirmed = Fusion::reconcile(text, own, {alert(3, u"a"_s, u"à"_s)}, later, {});
        QCOMPARE(confirmed.size(), 2);
    }
    void independentMistakes()
    {
        const QString text = u"Il ma écrit deux lettre."_s;
        const QList<Issue> own = {{3, 2, u"ma"_s, u"m'a"_s, {}, {}}};
        const auto later = alert(18, u"lettre"_s, u"lettres"_s);
        const auto corrections = Fusion::reconcile(text, own,
            {alert(3, u"ma"_s, u"m'as"_s), alert(17, u"lettre"_s, u"lettres"_s)}, {later}, {});
        QCOMPARE(corrections.size(), 2);
        QCOMPARE(corrections[0].alternatives, QStringList{u"m'as"_s});
        QCOMPARE(corrections[1].start, text.indexOf(u"lettre"_s));
        QCOMPARE(TextEdit::apply(text, corrections), u"Il m'a écrit deux lettres."_s);
    }
    void repeatedRuleInDifferentSentences()
    {
        const QString t = u"Il joue. Il joue."_s;
        auto a = alert(3, u"joue"_s, u"jouent"_s, u"conj"_s);
        auto b = a;
        b.start = 12;
        QCOMPARE(Fusion::arbitrate(t, {a, b}, {}).size(), 2);
    }
    void thresholdsByDistance()
    {
        auto check = [](int gap) {
            const auto opinions = [gap](const QString &, const QList<Fusion::Proposal> &) {
                return QList<Fusion::Opinion>{{0.05f, gap}};
            };
            return Fusion::arbitrate(u"Il ont"_s, {alert(3, u"ont"_s, u"a"_s, u"conj"_s, u"regle"_s)}, opinions).size();
        };
        QCOMPARE(check(0), 1);
        QCOMPARE(check(3), 0);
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
    void frenchSpellingInContext()
    {
        LocalProvider p(qEnvironmentVariable("PANACEE_TEST_GRAMMALECTE"));
        const QString text = u"c'est un essay pour vouar comment sa marche en globale\nI wrote an essay for my English class."_s;
        CheckResult result;
        bool done = false;
        p.check(text, {}, [&](const CheckResult &r) { result = r; done = true; });
        QTRY_VERIFY_WITH_TIMEOUT(done, 15000);
        QVERIFY2(result.ok(), qPrintable(result.failure));
        const auto corrected = TextEdit::apply(text, result.issues);
        QVERIFY2(corrected.startsWith(u"c'est un essai pour voir comment ça marche"), qPrintable(corrected));
        QVERIFY(corrected.endsWith(u"\nI wrote an essay for my English class."));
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
        p.check(u"The files are here. The books on the table is mine."_s, {}, [&](const CheckResult &x) { r = x; done = true; });
        QVERIFY(!done);
        QTRY_VERIFY(done);
        QVERIFY(r.ok() && r.notice.isEmpty());
        QCOMPARE(r.issues.size(), 1);
        QCOMPARE(r.issues[0].error, u"is"_s);
        QCOMPARE(r.issues[0].correction, u"are"_s);
    }
    void mixedLanguages()
    {
        LocalProvider p({}, LocalProvider::OwnOnly);
        const QString t = u"😀 Les voisins arrive demain. The documents is ready.\nIl dit « The report needs further review. » Les clients attend ici."_s;
        CheckResult r;
        bool done = false;
        p.check(t, {}, [&](const CheckResult &x) { r = x; done = true; });
        QTRY_VERIFY_WITH_TIMEOUT(done, 15000);
        QVERIFY(r.ok() && r.notice.isEmpty());
        QCOMPARE(r.issues.size(), 3);
        for (const auto &i : r.issues) QCOMPARE(t.mid(i.start, i.length), i.error);
        QCOMPARE(TextEdit::apply(t, r.issues),
                 u"😀 Les voisins arrivent demain. The documents are ready.\nIl dit « The report needs further review. » Les clients attendent ici."_s);
    }
    void twoLanguagesAfterContractions()
    {
        LocalProvider p({}, LocalProvider::OwnOnly);
        const auto text = u"😀 Les clés ? Je les ai laissé sur la table.\nShe's here. The manager’s assistant have already left. She enjoys to read novels."_s;
        CheckResult result;
        bool done = false;
        p.check(text, {}, [&](const CheckResult &r) { result = r; done = true; });
        QTRY_VERIFY_WITH_TIMEOUT(done, 15000);
        QVERIFY(result.ok() && result.notice.isEmpty());
        for (const auto &issue : result.issues) QCOMPARE(text.mid(issue.start, issue.length), issue.error);
        QCOMPARE(TextEdit::apply(text, result.issues),
                 u"😀 Les clés ? Je les ai laissées sur la table.\nShe's here. The manager’s assistant has already left. She enjoys reading novels."_s);
    }
    void prefixDoesNotChangeAgreement()
    {
        LocalProvider p({}, LocalProvider::OwnOnly);
        const QString t = u"😀 Les enfants joue dehors. 👩‍💻 The files the engineer reviewed is missing."_s;
        bool done = false;
        CheckResult r;
        p.check(t, {}, [&](const CheckResult &result) { r = result; done = true; });
        QTRY_VERIFY_WITH_TIMEOUT(done, 15000);
        QVERIFY(r.ok());
        QCOMPARE(TextEdit::apply(t, r.issues), u"😀 Les enfants jouent dehors. 👩‍💻 The files the engineer reviewed are missing."_s);
    }
    void protectedSpans()
    {
        const QString t = u"`The files is here.` See https://example.com/teh and mail@example.com. Les enfants joue dehors."_s;
        LocalProvider p({}, LocalProvider::OwnOnly);
        bool done = false;
        CheckResult result;
        p.check(t, {}, [&](const CheckResult &r) { result = r; done = true; });
        QTRY_VERIFY_WITH_TIMEOUT(done, 15000);
        QVERIFY(result.ok());
        QCOMPARE(result.issues.size(), 1);
        QCOMPARE(result.issues[0].start, t.indexOf(u"joue"_s));
        QCOMPARE(result.issues[0].correction, u"jouent"_s);
    }
    void grammalecteOnlySkipsEnglish()
    {
        LocalProvider p({}, LocalProvider::GrammalecteOnly);
        bool done = false;
        CheckResult result;
        p.check(u"The documents is ready."_s, {}, [&](const CheckResult &r) { result = r; done = true; });
        QVERIFY(!done);
        QTRY_VERIFY_WITH_TIMEOUT(done, 15000);
        QVERIFY(result.ok() && result.issues.isEmpty() && !result.notice.isEmpty());
    }
    void wholeSentences()
    {
        LocalProvider p;
        const QString first = u"Bonjour M. Durand. "_s;
        const QString longSentence = u"Après les travaux, "_s + QString(295, u'a') + u", les enfants jouent."_s;
        const QString text = first + longSentence + u" Dernière phrase."_s;
        const auto parts = p.checkChunks(text, 300);
        QCOMPARE(parts.size(), 3);
        QCOMPARE(parts[1].text.trimmed(), longSentence);
        QCOMPARE(parts[0].text.trimmed(), first.trimmed());
        const QString massive = QString(11999, u'a') + u"😀"_s + QString(14900, u'x');
        QString rejoined;
        for (const auto &part : p.checkChunks(massive, 300)) {
            QVERIFY(part.text.size() <= 12000 && !part.text.front().isLowSurrogate());
            QCOMPARE(part.start, rejoined.size());
            rejoined += part.text;
        }
        QCOMPARE(rejoined, massive);
        const QString wrapped = QString(65, u'a') + u"\r\n"_s + QString(70, u'b');
        QCOMPARE(p.checkChunks(wrapped, 80).size(), 1);
        QCOMPARE(LocalText::unwrapped(wrapped).size(), wrapped.size());
        QCOMPARE(LocalText::unwrapped(u"Alpha\nBeta"_s), u"Alpha\nBeta"_s);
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
