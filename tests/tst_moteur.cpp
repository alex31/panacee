// SPDX-License-Identifier: GPL-3.0-or-later
#include "engine.h"
#include "english.h"
#include "clauses.h"
#include <QFile>
#include <QTest>

using namespace Qt::StringLiterals;
using namespace Moteur;

class TestMoteur : public QObject {
    Q_OBJECT
    std::shared_ptr<const Engine> m_engine;
    static void verify(const std::vector<Finding> &findings, const QString &text, const QString &expected)
    {
        QString corrected;
        int from = 0;
        for (const Finding &f : findings) {
            QVERIFY(f.start >= from && f.length > 0 && !f.explanation.isEmpty());
            QCOMPARE(text.mid(f.start, f.length), f.error);
            corrected += text.mid(from, f.start - from) + f.correction;
            from = f.start + f.length;
        }
        QCOMPARE(corrected + text.mid(from), expected);
        if (expected == text) QVERIFY(findings.empty());
    }
private slots:
    void initTestCase()
    {
        m_engine = Engine::instance();
        QVERIFY(m_engine);
    }
    void tokens()
    {
        Lexicon empty;
        const QString t = u"« L’arbre, dit-il. » Où va-t-on ?\nFin à 10,5 % 😀"_s;
        const auto s = tokenize(t, empty);
        QCOMPARE(s.size(), 3);
        QStringList words;
        for (const Sentence &x : s)
            for (const Token &k : x) {
                QCOMPARE(t.mid(k.start, k.text.size()), k.text); // positions exactes
                words << k.text;
            }
        QVERIFY(words.contains(u"L’"_s) && words.contains(u"-il"_s) && words.contains(u"-t-on"_s) && words.contains(u"10,5"_s));
    }
    void corrections_data()
    {
        QTest::addColumn<QString>("text");
        QTest::addColumn<QString>("error");
        QTest::addColumn<QString>("correction");
        QTest::newRow("sujet éloigné") << u"Les gens qui habite près du port sont gentils."_s << u"habite"_s << u"habitent"_s;
        QTest::newRow("infinitif") << u"J'ai oublier mes clés dans la voiture."_s << u"oublier"_s << u"oublié"_s;
        QTest::newRow("homophone") << u"Se livre appartient à mon voisin."_s << u"Se"_s << u"Ce"_s;
        QTest::newRow("attribut") << u"Ces chemises sont trop petite pour toi."_s << u"petite"_s << u"petites"_s;
        QTest::newRow("COD placé avant") << u"Nous les avons invité à dîner."_s << u"invité"_s << u"invités"_s;
        QTest::newRow("COD relatif") << u"Les chansons que nous avons écouté hier étaient belles."_s << u"écouté"_s << u"écoutées"_s;
        QTest::newRow("pronom sujet") << u"Je vous écrit au sujet de votre annonce."_s << u"écrit"_s << u"écris"_s;
        QTest::newRow("deuxième personne") << u"Tu mange trop vite."_s << u"mange"_s << u"manges"_s;
        QTest::newRow("m'as") << u"Tu ma envoyé une lettre."_s << u"ma"_s << u"m'as"_s;
        QTest::newRow("leur") << u"Ils ont perdu leur clés."_s << u"leur"_s << u"leurs"_s;
        QTest::newRow("conditionnel attendu") << u"Si j'étais riche, j'achèterai un bateau."_s << u"achèterai"_s << u"achèterais"_s;
        QTest::newRow("participe avec être") << u"Mes cousines se sont évanoui dans le métro."_s << u"évanoui"_s << u"évanouies"_s;
        QTest::newRow("subjonctif") << u"Bien qu'il est tard, je continue de lire."_s << u"est"_s << u"soit"_s;
        QTest::newRow("si + conditionnel") << u"Si j'aurais le temps, je viendrais te voir."_s << u"aurais"_s << u"avais"_s;
        QTest::newRow("élision") << u"Si je serais riche, je voyagerais davantage."_s << u"je serais"_s << u"j'étais"_s;
        QTest::newRow("m'a") << u"Son voisin ma prêté une échelle."_s << u"ma"_s << u"m'a"_s;
        QTest::newRow("orthographe") << u"Il habite dans une grande maisson."_s << u"maisson"_s << u"maison"_s;
    }
    void corrections()
    {
        QFETCH(QString, text);
        QFETCH(QString, error);
        QFETCH(QString, correction);
        const auto f = m_engine->check(text);
        QCOMPARE(f.size(), size_t(1));
        QCOMPARE(f[0].error, error);
        QCOMPARE(text.mid(f[0].start, f[0].length), error);
        QCOMPARE(f[0].correction, correction);
        QVERIFY(!f[0].explanation.isEmpty());
    }
    void correctText()
    {
        for (const QString &t : {u"Un groupe de touristes attend devant le musée."_s, u"Vous êtes sympas."_s, u"J'étais têtue."_s,
                                 u"Nous nous sommes parlé longtemps au téléphone."_s, u"Marie Dupont habite à Trifouillis."_s,
                                 // Pronominaux et compléments d'objet
                                 u"Elles se sont parlé pendant des heures."_s, u"Ma tante s'est lavé les mains avant le repas."_s,
                                 u"Les robes qu'elle a fait nettoyer sont prêtes."_s, u"Quelque chose s'est produit pendant la nuit."_s,
                                 u"C'est avec cette équipe que nous avons travaillé tout l'été."_s,
                                 // Le verbe principal après une relative
                                 u"Les chansons que nous avons écoutées hier étaient belles."_s, u"Les documents que j'ai reçus hier étaient incomplets."_s,
                                 u"Les fruits et le pain que tu as achetés sont sur la table."_s, u"Ceux que j'ai vus étaient en colère."_s,
                                 // Conditionnel et futur
                                 u"Si je pouvais, je partirais demain."_s, u"Je viendrais avec plaisir si j'avais le temps."_s,
                                 u"Je voudrais savoir si tu viendras."_s, u"Ce sont des amis de longue date."_s, u"Tu leur portes de l'eau."_s, u"Tu nous portes chance."_s,
                                 u"Voici les valeurs que vous avez promis de défendre."_s, u"Si le prix devait monter, nous partirons."_s, u"La situation est des plus graves."_s})
            for (const Finding &f : m_engine->check(t))
                QFAIL(qPrintable(t + u" : "_s + f.error + u" -> "_s + f.correction));
    }
    // Le numéro d'une rue n'est pas une quantité.
    void addresses_data()
    {
        QTest::addColumn<QString>("text");
        QTest::addColumn<QString>("corrected"); // vide : rien à corriger
        for (const char *t : {"2, avenue Léo Ferré", "2 avenue Léo Ferré", "J'habite 2, avenue Léo Ferré à Toulouse.", "Rendez-vous demain 2, avenue Léo Ferré.",
                              "Jean Dupont\n2, avenue Léo Ferré\n31000 Toulouse", "Le magasin 2, avenue Léo Ferré est fermé.", "2,avenue Léo Ferré",
                              "Rendez-vous 12 bis, rue des Lilas, 75011 Paris.", "Envoyez le colis au 8 bis passage du Désir.", "14 ter cours Gambetta",
                              "5B rue du Port", "12-14 rue de Paris", "25 quai de la Gare", "5 résidence Les Pins", "9 lotissement du Parc",
                              "30 faubourg Saint-Antoine", "11 passage du Génie", "3 cité Bergère", "18 villa Seurat", "21 montée de la Grande Côte",
                              "40 esplanade du Général", "10, allée des Tilleuls", "4 impasse du Moulin", "2 lieu-dit Le Bourg", "16 av. Foch", "12 Grande Rue",
                              "8 rue aux Ours", "J'habite 12 avenue foch à Lyon.", "Il réside au 12 avenue foch.", "Mon cabinet est 7, place du marché.",
                              "Bâtiment 2 escalier 3 porte 12"})
            QTest::newRow(t) << QString::fromUtf8(t) << QString();
        QTest::newRow("villas") << u"Il possède 2 villa à Nice."_s << u"Il possède 2 villas à Nice."_s;
        QTest::newRow("avenues") << u"Les 2 avenue principales sont fermées."_s << u"Les 2 avenues principales sont fermées."_s;
        QTest::newRow("rues") << u"Il y a 4 rue dans ce village."_s << u"Il y a 4 rues dans ce village."_s;
        QTest::newRow("passages") << u"Nous avons traversé 2 passage étroits."_s << u"Nous avons traversé 2 passages étroits."_s;
        QTest::newRow("places") << u"Il reste 5 place libres."_s << u"Il reste 5 places libres."_s;
        QTest::newRow("faute à côté") << u"Ils habite au 2, avenue Léo Ferré."_s << u"Ils habitent au 2, avenue Léo Ferré."_s;
    }
    void addresses()
    {
        QFETCH(QString, text);
        QFETCH(QString, corrected);
        QString result = text;
        const auto found = m_engine->check(text);
        for (auto f = found.rbegin(); f != found.rend(); ++f)
            result.replace(f->start, f->length, f->correction);
        QCOMPARE(result, corrected.isEmpty() ? text : corrected);
    }
    void rules_data()
    {
        QTest::addColumn<QString>("text");
        QTest::addColumn<QString>("expected"); // vide : rien à corriger
        const auto row = [](const char *name, const QString &t, const QString &e) { QTest::newRow(name) << t << e; };
        row("davantage", u"Il faudrait d'avantage de temps."_s, u"Il faudrait davantage de temps."_s);
        row("d'avantages", u"Ce poste n'offre pas d'avantage particulier."_s, {});
        row("quel que soit", u"Quelque soit la saison, il pleut."_s, u"Quelle que soit la saison, il pleut."_s);
        row("quels que soient", u"Quelques soient tes projets, préviens-moi."_s, u"Quels que soient tes projets, préviens-moi."_s);
        row("quelque part", u"Quelque part, il a raison."_s, {});
        row("censé", u"Tom est sensé arriver demain."_s, u"Tom est censé arriver demain."_s);
        row("la plupart", u"La plupart des gens pense comme toi."_s, u"La plupart des gens pensent comme toi."_s);
        row("la plupart, singulier", u"La plupart de la neige a fondu."_s, {});
        row("leurs voiture", u"Leurs voiture est en panne."_s, u"Leur voiture est en panne."_s); // « ^/, » : début de phrase ou virgule
        row("que l'on a fait", u"Les conneries que l'on a fait."_s, u"Les conneries que l'on a faites."_s);
        row("fait et infinitif", u"Les robes que l'on a fait faire sont prêtes."_s, {});
        row("il a fait, impersonnel", u"La chaleur qu'il a fait."_s, {});
        row("chacun des", u"Chacun des participants recevront un diplôme."_s, u"Chacun des participants recevra un diplôme."_s);
        // Précision : ce que de vrais textes ont montré.
        row("attribut après une locution", u"Les léopards des neiges sont par nature insaisissables et solitaires."_s, {});
        row("inversion", u"Pourquoi sommes-nous à ce point impuissants ?"_s, {});
        row("un sur cinq", u"Un enfant sur cinq vit dans la pauvreté."_s, {});
        row("mot du Wiktionnaire", u"Elle mange une bruschetta avec la rapporteure."_s, {});
        row("mot à préfixe", u"Les violences postélectorales ont cessé."_s, {});
        row("dont", u"Le livre que je t'ai parlé est épuisé."_s, u"Le livre dont je t'ai parlé est épuisé."_s);
        row("c'est de… que", u"C'est de ce livre que je t'ai parlé."_s, {});
        row("se rappeler", u"Je me rappelle de cette soirée."_s, u"Je me souviens de cette soirée."_s);
        row("s'en rappeler", u"Tu t'en rappelles ?"_s, u"Tu t'en souviens ?"_s);
        row("rappeler", u"Je me rappelle cette soirée."_s, {});
        row("pallier", u"Il faut pallier aux retards."_s, u"Il faut pallier les retards."_s);
        row("couleur composée", u"Des robes bleues foncées."_s, u"Des robes bleu foncé."_s);
        row("couleur simple", u"Des robes bleues et des vestes noires."_s, {});
        row("apostrophe courbe", u"J’en veux d’avantage, c’est à dire deux."_s, u"J’en veux davantage, c’est-à-dire deux."_s);
        row("majuscule", u"Parmis eux, deux sont partis."_s, u"Parmi eux, deux sont partis."_s);
        row("accord après la règle", u"Quelque soit les raisons, ils sont en colère."_s, u"Quelles que soient les raisons, ils sont en colère."_s);
        row("adresse", u"Voir https://exemple.fr/est-ce-que/a-peu-pres et à@parmis.fr."_s, {});
    }
    void rules()
    {
        QFETCH(QString, text);
        QFETCH(QString, expected);
        QString out = text;
        const auto found = m_engine->check(text);
        for (auto f = found.rbegin(); f != found.rend(); ++f) {
            QCOMPARE(text.mid(f->start, f->length), f->error);
            out.replace(f->start, f->length, f->correction);
        }
        QCOMPARE(out, expected.isEmpty() ? text : expected);
    }
    void clauses_data()
    {
        QTest::addColumn<QString>("text");
        QTest::addColumn<QString>("expected");
        const auto row = [](const char *name, const QString &t, const QString &e = {}) {
            QTest::newRow(name) << t << (e.isEmpty() ? t : e);
        };
        row("incise", u"Le dossier, selon les responsables du service, doivent rester ici."_s,
            u"Le dossier, selon les responsables du service, doit rester ici."_s);
        row("tirets", u"Les projets — selon la direction — sera financés."_s,
            u"Les projets — selon la direction — seront financés."_s);
        row("relative coordonnée", u"Le dossier que les responsables consultent et vérifient chaque mois ont disparu."_s,
            u"Le dossier que les responsables consultent et vérifient chaque mois a disparu."_s);
        row("relative dans la relative", u"Les dossiers que la directrice qui travaille ici examine doit rester ici."_s,
            u"Les dossiers que la directrice qui travaille ici examine doivent rester ici."_s);
        row("complétive", u"Les rapports que la directrice souhaite que nous examinions doivent rester ici."_s);
        row("passé simple", u"Il autorisèrent l'installation de pompes."_s, u"Il autorisa l'installation de pompes."_s);
        row("accord de personne et temps", u"Il prennent le train."_s, u"Il prend le train."_s);
        row("pronom objet", u"Patricia et Pierre vous feront découvrir les vins."_s);
        row("sujet après le verbe", u"Quelle erreur avez-vous commise ?"_s);
        row("COD rapporté", u"Les règles que je crois que vous avez oublié sont pourtant simples."_s,
            u"Les règles que je crois que vous avez oubliées sont pourtant simples."_s);
        row("COD et destinataire", u"Voici les documents que vous m'avez demandé hier."_s,
            u"Voici les documents que vous m'avez demandés hier."_s);
        row("COD inversé", u"Combien de livres a lus ma sœur ?"_s);
        row("COD inversé manquant", u"Combien de livres as-tu lu cette année ?"_s, u"Combien de livres as-tu lus cette année ?"_s);
        row("sujet interrogatif", u"Combien de personnes a répondu à l’enquête ?"_s, u"Combien de personnes ont répondu à l’enquête ?"_s);
        row("subjonctif distant", u"Il faut que le mécanicien qui a réparé les freins prend le volant."_s,
            u"Il faut que le mécanicien qui a réparé les freins prenne le volant."_s);
        row("mode et personne", u"Il faut que tu fait la vaisselle."_s, u"Il faut que tu fasses la vaisselle."_s);
        row("groupe nominal long", u"Il faut que le responsable des deux services de l'entreprise est disponible."_s,
            u"Il faut que le responsable des deux services de l'entreprise soit disponible."_s);
        row("auxiliaire préservé", u"Les photographies que le guide qui nous accompagnait a montrées datent de juin."_s);
        row("infinitif", u"La procédure que vous avez choisi de suivre reste valable."_s);
        row("objet ultérieur", u"Les trois lettres que le directeur nous a demandé de lire sont sur la table."_s);
        row("durée", u"Combien de jours a duré le voyage ?"_s);
        row("indirecte", u"Je voudrais savoir si les documents que je vous ai envoyés sont arrivés."_s);
        row("énumération", u"Le rapport, les annexes, les illustrations et le devis sont disponibles."_s);
    }
    void clauses()
    {
        QFETCH(QString, text);
        QFETCH(QString, expected);
        verify(m_engine->check(text), text, expected);
    }
    void englishLexicon()
    {
        const auto english = English::instance();
        QVERIFY(english);
        QVERIFY(!English::load(u"/absent"_s));
        const auto &lexicon = english->lexicon();
        const int went = lexicon.find("went");
        QVERIFY(went >= 0);
        QVERIFY(std::any_of(lexicon.begin(went), lexicon.end(went), [&](const Analysis &a) {
            return a.pos == Verb && (a.modes & Imperf) && lexicon.lemma(a.lemma) == "go";
        }));
        const auto words = tokenize(u"Don't change the manager’s file."_s, lexicon, Lang::English);
        QCOMPARE(words.size(), 1);
        QCOMPARE(words[0].size(), 6);
        QCOMPARE(words[0][0].text, u"Don't"_s);
        QCOMPARE(words[0][3].text, u"manager’s"_s);
        Rules rules(lexicon, english->parser(), Lang::English);
        QFile input(Engine::dataDirectory(u"en"_s) + u"/regles.txt"_s);
        QVERIFY(input.open(QIODevice::ReadOnly));
        QString error;
        QVERIFY2(rules.load(QString::fromUtf8(input.readAll()), &error), qPrintable(error));
        QVERIFY(rules.size() > 0);
    }
    void english_data()
    {
        QTest::addColumn<QString>("text");
        QTest::addColumn<QString>("expected");
        const auto row = [](const char *name, const QString &t, const QString &e = {}) {
            QTest::newRow(name) << t << (e.isEmpty() ? t : e);
        };
        row("relative", u"The list of items that were on the table are missing."_s,
            u"The list of items that were on the table is missing."_s);
        row("zero relative", u"The files the director reviewed is missing."_s, u"The files the director reviewed are missing."_s);
        row("two relatives", u"The letter that the assistants who work here sent yesterday were confidential."_s,
            u"The letter that the assistants who work here sent yesterday was confidential."_s);
        row("singular", u"The person who manage these accounts is on leave."_s,
            u"The person who manages these accounts is on leave."_s);
        row("past participle", u"I have never saw anything like it."_s, u"I have never seen anything like it."_s);
        row("modal", u"They should have went home before the storm."_s, u"They should have gone home before the storm."_s);
        row("contraction", u"The files I sent you isn’t on the server."_s, u"The files I sent you aren’t on the server."_s);
        row("possessive", u"The manager’s assistant have already left."_s, u"The manager’s assistant has already left."_s);
        row("question", u"When does the next train leaves for London?"_s, u"When does the next train leave for London?"_s);
        row("preposition", u"Could you explain me the answer?"_s, u"Could you explain to me the answer?"_s);
        row("gerund", u"I look forward to meet you next week."_s, u"I look forward to meeting you next week."_s);
        row("age", u"I have 30 years old."_s, u"I am 30 years old."_s);
        row("coordination", u"My brother and I is here."_s, u"My brother and I are here."_s);
        row("articles", u"She waited for an hour at a university."_s);
        row("plural", u"The aircraft are in the hangar."_s);
        row("subjunctive", u"It is essential that everyone have a ticket."_s);
        row("do is", u"All you have to do is press the button."_s);
        row("interrogative", u"How much better does it get?"_s);
        row("since", u"Since two weeks ago, it has been cold here."_s);
        row("collective uk", u"The team are playing well."_s);
        row("collective us", u"The team is ready."_s);
        row("hypothesis", u"If I were you, I would ask for help."_s);
        row("possessive noun", u"It's working, but its batteries are nearly empty."_s);
        row("noun modifier", u"We have an information system."_s);
        row("names and pronoun", u"My brother and I are already home."_s);
        row("two names", u"Alice and Bob has already left."_s, u"Alice and Bob have already left."_s);
        row("age as adjective", u"The five-year-old child is here."_s);
        row("since ago", u"Since two weeks ago, it has been cold here."_s);
        row("article sound", u"She had an useful idea."_s, u"She had a useful idea."_s);
        row("article initialism", u"It requires a MRI scan."_s, u"It requires an MRI scan."_s);
        row("countable", u"We need some informations."_s, u"We need some information."_s);
        row("contracted subject", u"I've never saw anything like that."_s, u"I've never seen anything like that."_s);
        row("possessive noun phrase", u"The company changed it's name."_s, u"The company changed its name."_s);
        row("french transfer", u"We discussed about the report."_s, u"We discussed the report."_s);
        row("partitive", u"One in five children is affected."_s);
        row("subject and modal", u"It'll take you to all the major sites."_s);
        row("not a verb", u"Thanks for fixing my garage door."_s);
        row("title", u"The price of the books on the shelves is too high."_s);
        row("plural article", u"The charts is in the report."_s, u"The charts are in the report."_s);
        row("two corrections", u"Could you explain me the answer? The files is missing."_s,
            u"Could you explain to me the answer? The files are missing."_s);
    }
    void english()
    {
        QFETCH(QString, text);
        QFETCH(QString, expected);
        const auto english = English::instance();
        QVERIFY(english);
        verify(english->check(text), text, expected);
    }
    void badRulesAreReported()
    {
        Lexicon l;
        Parser parser(l);
        Rules rules(l, parser);
        QString error;
        QVERIFY(!rules.load(u"== motifs ; syntaxe ; x\n\nabc : un [ deux => trois"_s, &error));
        QVERIFY2(error.contains(u"ligne 3"_s), qPrintable(error));
        QVERIFY(!rules.load(u"== motifs ; syntaxe ; x\na : [ %absente ] => b"_s, &error));
        QVERIFY(rules.load({}, &error));
        QVERIFY(rules.check(u"Rien à dire."_s).empty());
    }
    void foreignWordIsNotReplaced()
    {
        for (const Finding &f : m_engine->check(u"Il regarde des movies le soir."_s))
            QCOMPARE(f.correction, f.error);
    }
    void damagedData()
    {
        QVERIFY(!Engine::load(u"/nulle/part"_s));
        Lexicon l;
        QVERIFY(!l.load(QByteArray("abc")));
        QVERIFY(!l.load(QByteArray(64, '\xff')));
        for (const QString &t : {QString(), u"\n\n"_s, u"..."_s, u"-"_s, QString(5000, u'a'), u"’’’ -t-il 😀"_s})
            m_engine->check(t); // ne doit pas planter
    }
};

QTEST_GUILESS_MAIN(TestMoteur)
#include "tst_moteur.moc"
