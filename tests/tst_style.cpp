// SPDX-License-Identifier: GPL-3.0-or-later
#include "rules.h"
#include "style.h"
#include "textedit.h"
#include <QElapsedTimer>
#include <QTest>

using namespace Qt::StringLiterals;

// Dans ces tests, « ~ » est une espace insécable (U+00A0) et « ^ » une fine insécable (U+202F).
static QString typed(QString s) { return s.replace(u'~', QChar(0x00A0)).replace(u'^', QChar(0x202F)); }

class TestStyle : public QObject {
    Q_OBJECT

    static void checkPositions(const QString &text, const QList<Issue> &issues, const QString &category)
    {
        qsizetype last = 0;
        for (const Issue &i : issues) {
            QVERIFY(i.start >= last && i.length > 0);
            QCOMPARE(text.mid(i.start, i.length), i.error);
            QCOMPARE(i.category, category);
            QVERIFY(!i.explanation.isEmpty() && !i.correction.isEmpty());
            last = i.end();
        }
    }

private slots:
    void tables()
    {
        int rules = 0;
        for (const QString &name : {u"pleonasmes"_s, u"tournures"_s, u"anglicismes"_s, u"tics"_s}) {
            const Style::RuleSet set(name);
            QVERIFY2(set.errors().isEmpty(), qPrintable(name + u" : "_s + set.errors().join(u" ; ")));
            QVERIFY(!set.rules().empty());
            rules += int(set.rules().size());
        }
        QVERIFY(rules > 200);
        QVERIFY(!Style::tableLines(u"inevitables"_s).isEmpty() && !Style::tableLines(u"a_accentue"_s).isEmpty());
    }

    void typography_data()
    {
        QTest::addColumn<QString>("text");
        QTest::addColumn<QString>("expected");
        const auto row = [](const char *name, const QString &a, const QString &b) { QTest::newRow(name) << typed(a) << typed(b); };
        row("point d'interrogation collé", u"Tu viens?"_s, u"Tu viens^?"_s);
        row("espace ordinaire", u"Tu viens ? Non !"_s, u"Tu viens^? Non^!"_s);
        row("deux-points", u"Voici: un livre"_s, u"Voici~: un livre"_s);
        row("point-virgule", u"Il part; elle reste."_s, u"Il part^; elle reste."_s);
        row("signes groupés", u"Quoi?! Vraiment!!!"_s, u"Quoi^?! Vraiment^!!!"_s);
        row("double espace avant", u"Quoi  ?"_s, u"Quoi^?"_s);
        row("espace manquante après", u"Tu viens ?Non."_s, u"Tu viens^? Non."_s);
        row("guillemets droits", u"Il dit \"oui\"."_s, u"Il dit «~oui~»."_s);
        row("longue citation", u"Il dit \"je viendrai demain, si tu veux bien\"."_s, u"Il dit «~je viendrai demain, si tu veux bien~»."_s);
        row("guillemets imbriqués", u"Il dit : \"J'ai lu \"Candide\" hier.\""_s, u"Il dit~: «~J'ai lu “Candide” hier.~»"_s);
        row("droits dans français", u"«~Il a dit \"non\", je crois~»"_s, u"«~Il a dit “non”, je crois~»"_s);
        row("chevrons collés", u"Le mot «chat» est court."_s, u"Le mot «~chat~» est court."_s);
        row("chevrons doublés", u"Le mot <<chat>> est court."_s, u"Le mot «~chat~» est court."_s);
        row("pouces et guillemets", u"Un écran de 27\" dit \"large\"."_s, u"Un écran de 27\" dit «~large~»."_s);
        row("points de suspension", u"Il hésite..."_s, u"Il hésite…"_s);
        row("quatre points", u"Il hésite...."_s, u"Il hésite…"_s);
        row("etc.", u"Des pommes, des poires, etc..."_s, u"Des pommes, des poires, etc."_s);
        row("espace avant virgule", u"Le chat , le chien ."_s, u"Le chat, le chien."_s);
        row("espace après virgule", u"Le chat,le chien."_s, u"Le chat, le chien."_s);
        row("espace après point", u"Il est parti.Elle reste."_s, u"Il est parti. Elle reste."_s);
        row("M.Dupont", u"Voici M.Dupont."_s, u"Voici M. Dupont."_s);
        row("espaces doubles", u"Le  chat dort."_s, u"Le chat dort."_s);
        row("parenthèses", u"Le chat ( gris ) dort."_s, u"Le chat (gris) dort."_s);
        row("élision", u"C'est l' arbre."_s, u"C'est l'arbre."_s);
        row("État", u"C'est l'affaire de l'Etat. Etant malade, il dort."_s, u"C'est l'affaire de l'Etat. Étant malade, il dort."_s);
        row("État sans élision", u"Un Etat fort."_s, u"Un État fort."_s);
        row("À", u"A partir de demain, je dors. A cause de toi."_s, u"À partir de demain, je dors. À cause de toi."_s);
        row("ordinaux", u"Le 2ème jour, la 1ère fois, les 3èmes, le XXème siècle."_s, u"Le 2e jour, la 1re fois, les 3es, le XXe siècle."_s);
        row("numéro", u"Le n°5 et le n° 6."_s, u"Le n°~5 et le n°~6."_s);
        row("milliers", u"Il a 12000 euros et 1 500 livres."_s, u"Il a 12^000 euros et 1^500 livres."_s);
        row("milliers à l'anglaise", u"Une ville de 12.000 habitants."_s, u"Une ville de 12^000 habitants."_s);
        row("unités", u"Il pèse 80kg, soit 15% de plus pour 5€."_s, u"Il pèse 80~kg, soit 15~% de plus pour 5~€."_s);
        row("incise", u"Cet homme - un géant aux cheveux roux - entra dans la pièce."_s, u"Cet homme – un géant aux cheveux roux – entra dans la pièce."_s);
        row("tirets doublés", u"Cet homme -- un géant -- entra dans la pièce."_s, u"Cet homme – un géant – entra dans la pièce."_s);
        row("dialogue", u"- Tu viens^? demanda-t-il.\n- Non, répondit Paul."_s, u"—~Tu viens^? demanda-t-il.\n—~Non, répondit Paul."_s);
        row("apostrophes mêlées", u"L’arbre d’en face n’a plus qu'une feuille."_s, u"L’arbre d’en face n’a plus qu’une feuille."_s);
        row("emoji", u"😀😀 Tu viens? 👩‍👩‍👧 Oui!"_s, u"😀😀 Tu viens^? 👩‍👩‍👧 Oui^!"_s);
        row("après une adresse", u"Voir https://a.fr/x?y=1 ou écrire?"_s, u"Voir https://a.fr/x?y=1 ou écrire^?"_s);
    }
    void typography()
    {
        QFETCH(QString, text);
        QFETCH(QString, expected);
        const auto issues = Style::typography(text);
        checkPositions(text, issues, u"typographie"_s);
        const QString once = TextEdit::apply(text, issues);
        QCOMPARE(once, expected);
        QCOMPARE(TextEdit::apply(once, Style::typography(once)), once); // un second passage ne change rien
    }

    void untouchedTypography_data()
    {
        QTest::addColumn<QString>("text");
        int k = 0;
        for (const QString &t : {
                 u"Voir https://exemple.fr/a?b=c;d:e!f et www.site.fr/x,y."_s, u"Écrire à jean.dupont@exemple.fr, merci."_s,
                 u"Le fichier notes.txt est dans /home/alex/docs,archives."_s, u"Le chemin C:\\Temp\\a.txt existe."_s,
                 u"La commande `a?b:c \"x\" ...` échoue."_s, u"```\nint a=b?c:d; \"x\"\n```"_s,
                 u"Rendez-vous à 10:30, format 16:9."_s, u"La version 2.3.1 est sortie."_s, u"Merci :-) à bientôt ;) et :D"_s,
                 u"Merci beaucoup:)"_s, u"He said \"hello, how are you?\" and left!"_s, u"Il chante « What do you want? » le soir."_s,
                 u"Il a répété \"What do you want?\""_s,
                 u"Re: votre demande"_s, u"Il a mesuré 5'10\" et 27\"."_s, u"Une \"citation jamais fermée."_s,
                 u"Il a 3,14 m et 2,5 l."_s, u"Il habite 75011 Paris, code 12000."_s, u"Appelez le 06 12 34 56 78."_s,
                 u"En 2020 nous étions 300."_s, u"- du pain\n- du lait\n- des œufs"_s, u"- Pain\n- Lait\n- Œufs"_s,
                 u"Le train Paris - Lyon est parti."_s, u"Le trajet Paris - Lyon - Marseille dure trois heures en tout."_s,
                 u"5 - 3 = 2"_s, u"A travaillé chez Renault."_s, u"A mangé une pomme."_s, u"Il lit Edgar Poe et Emily Brontë."_s,
                 u"Le 1er janvier, la 2e fois, le XXe siècle."_s, u"rouge,vert,bleu,jaune"_s,
                 u"Il a dit (?) cela (!)."_s, u"C'est l'été."_s, u"Il manque […] la fin."_s, u"Node.js et ASP.NET"_s,
                 u"Tu viens^? Non^! Voici~: «~oui~»^; bien."_s, u"Tu viens~? Non~!"_s, u"Un parent(s) d'élève"_s,
                 u"L'acide N,N-diméthyle"_s, u"#cours,suite et @alex: salut"_s, u"nom    prénom    âge\nPaul   Dupont    12"_s,
                 u"{\n  \"a\": 1\n}"_s, u"if (a == b) x = c?d:e;"_s, u"Un café 😀"_s, u"std::string est un type"_s, u"$ ls -l ; cat x"_s,
                 u"Les empreintes sont nettes."_s, u"La 3D et la 4K."_s, u"Sommaire ........ 12"_s})
            QTest::addRow("%d", ++k) << typed(t);
    }
    void untouchedTypography()
    {
        QFETCH(QString, text);
        for (const Issue &i : Style::typography(text))
            QFAIL(qPrintable(i.error + u" -> "_s + i.correction));
    }

    // Une habitude répétée partout ne donne qu'une remarque, qui ne change pas le texte.
    void habits()
    {
        const QString spaces = u"Tu viens ? "_s.repeated(200), straight = u"L'arbre d'à côté. "_s.repeated(200);
        const auto one = Style::typography(spaces);
        QCOMPARE(one.size(), 1);
        QCOMPARE(one[0].correction, one[0].error);
        QVERIFY(one[0].explanation.contains(u"200"));
        QCOMPARE(Style::typography(spaces, Style::Typography::everything()).size(), 200);
        QVERIFY(Style::typography(straight).isEmpty());
        QCOMPARE(Style::typography(straight, Style::Typography::everything()).size(), 400);
        const auto mixed = Style::typography(straight + u"L’hiver."_s);
        QCOMPARE(mixed.size(), 1);
        QCOMPARE(mixed[0].correction, mixed[0].error);
        QVERIFY(Style::typography(u"Tu viens ? L’été, l'hiver, l’automne..."_s,
                                  {Style::Habit::Never, Style::Habit::Never, Style::Habit::Never}).isEmpty());
    }

    void remarks_data()
    {
        QTest::addColumn<QString>("text");
        QTest::addColumn<QString>("error");
        QTest::addColumn<QString>("correction"); // vide : rien d'office
        QTest::addColumn<QString>("alternative");
        const auto row = [](const QString &t, const QString &e, const QString &c, const QString &a = {}) { QTest::newRow(qPrintable(e)) << t << e << c << a; };
        row(u"Ils montent en haut."_s, u"montent en haut"_s, u"montent"_s);
        row(u"Elle est sortie dehors."_s, u"sortie dehors"_s, u"sortie"_s);
        row(u"Il faut prévoir cela, et prévoir à l'avance."_s, u"prévoir à l'avance"_s, u"prévoir"_s);
        row(u"Nous l'avions prévu à l’avance."_s, u"prévu à l’avance"_s, u"prévu"_s);
        row(u"Au jour d'aujourd'hui, tout va bien."_s, u"Au jour d'aujourd'hui"_s, u"Aujourd'hui"_s);
        row(u"Il est fatigué, voire même malade."_s, u"voire même"_s, u"voire"_s);
        row(u"Ils collaborent souvent ensemble."_s, u"collaborent souvent ensemble"_s, u"collaborent souvent"_s);
        row(u"Il a reculé en arrière."_s, u"reculé en arrière"_s, u"reculé"_s);
        row(u"J'ai la possibilité de pouvoir aller à Paris."_s, u"possibilité de pouvoir aller"_s, u"possibilité d'aller"_s);
        row(u"Cela permet de pouvoir dormir."_s, u"permet de pouvoir dormir"_s, u"permet de dormir"_s);
        row(u"Il y avait environ une dizaine de chats."_s, u"environ une dizaine"_s, u"une dizaine"_s);
        row(u"Il est parti car en effet il était tard."_s, u"car en effet"_s, u"car"_s, u"en effet"_s);
        row(u"Son retard est dû à cause du train."_s, u"dû à cause du"_s, u"dû au"_s);
        row(u"On mesure le taux d'alcoolémie."_s, u"le taux d'alcoolémie"_s, {}, u"l'alcoolémie"_s);
        row(u"Cette nouvelle s'est avérée fausse."_s, u"avérée fausse"_s, {}, u"révélée fausse"_s);
        row(u"Il ne mange que seulement des pommes."_s, u"ne mange que seulement"_s, {});
        row(u"C'est plus pire qu'avant."_s, u"plus pire"_s, u"pire"_s);
        row(u"Suite à votre lettre, je viendrai."_s, u"Suite à"_s, {}, u"À la suite de"_s);
        row(u"Il est absent suite à un accident."_s, u"suite à "_s, {}, u"à la suite d'"_s);
        row(u"Il y a un souci au niveau de l'organisation."_s, u"au niveau de l'organisation"_s, {}, u"en matière d'organisation"_s);
        row(u"Il parle dans le but d'aider."_s, u"dans le but d'aider"_s, {}, u"pour aider"_s);
        row(u"Il y en a entre dix à vingt."_s, u"entre dix à vingt"_s, u"entre dix et vingt"_s);
        row(u"Il faut pallier au manque de pain."_s, u"pallier au"_s, u"pallier le"_s);
        row(u"Nous avons solutionné ce souci."_s, u"solutionné"_s, u"résolu"_s);
        row(u"Ils ont pris la décision de partir."_s, u"pris la décision de partir"_s, {}, u"décidé de partir"_s);
        row(u"Votre idée fait sens."_s, u"fait sens"_s, {}, u"a du sens"_s);
        row(u"Cela ne fait pas sens."_s, u"ne fait pas sens"_s, {}, u"n'a pas de sens"_s);
        row(u"La transformation digitale avance."_s, u"transformation digitale"_s, u"transformation numérique"_s);
        row(u"Le digital change tout."_s, u"Le digital"_s, u"Le numérique"_s);
        row(u"Cette mesure impactera les ventes."_s, u"impactera"_s, {}, u"touchera"_s);
        row(u"Les ventes ont été impactées."_s, u"impactées"_s, {}, u"touchées"_s);
        row(u"Il veut initier un projet."_s, u"initier un projet"_s, {}, u"lancer un projet"_s);
        row(u"Paul supporte cette équipe depuis dix ans."_s, u"supporte cette équipe"_s, {}, u"soutient cette équipe"_s);
        row(u"J'ai forwardé ton message."_s, u"forwardé"_s, {}, u"transféré"_s);
        row(u"La personne en charge du dossier est absente."_s, u"en charge du"_s, {}, u"chargé du"_s);
        row(u"Tu es supposé dormir."_s, u"es supposé dormir"_s, {}, u"es censé dormir"_s);
        row(u"Elles étaient supposées venir."_s, u"étaient supposées venir"_s, {}, u"étaient censées venir"_s);
        row(u"La deadline approche."_s, u"La deadline"_s, {}, u"L'échéance"_s);
        row(u"Il revoit le pricing."_s, u"le pricing"_s, {}, u"la tarification"_s);
        row(u"Il suit l'e-learning."_s, u"l'e-learning"_s, {}, u"la formation en ligne"_s);
        row(u"Il court sur une base régulière."_s, u"sur une base régulière"_s, u"régulièrement"_s);
        row(u"😀👩‍👧 Elle est venue, puis ensuite repartie."_s, u"puis ensuite"_s, u"puis"_s);
        row(u"J'ai commencé le rapport hier. Le rapport sera prêt demain."_s, u"rapport"_s, {});
    }
    void remarks()
    {
        QFETCH(QString, text);
        QFETCH(QString, error);
        QFETCH(QString, correction);
        QFETCH(QString, alternative);
        const auto issues = Style::style(text);
        checkPositions(text, issues, u"style"_s);
        QStringList found;
        for (const Issue &i : issues) found << i.error + u" -> "_s + i.correction + u" | "_s + i.alternatives.join(u'/');
        QVERIFY2(issues.size() == 1, qPrintable(found.join(u'\n')));
        QCOMPARE(issues[0].error, error);
        QCOMPARE(issues[0].correction, correction.isEmpty() ? error : correction);
        if (!alternative.isEmpty())
            QVERIFY2(issues[0].alternatives.contains(alternative), qPrintable(found[0]));
    }

    void untouchedStyle_data()
    {
        QTest::addColumn<QString>("text");
        int k = 0;
        for (const QString &t : {
                 u"Il monte en haut de la tour."_s, u"Il est descendu en bas de la rue."_s, u"Le sort dehors m'importe peu."_s,
                 u"Les empreintes digitales sont nettes."_s, u"Il a initié son fils aux échecs."_s, u"Je ne supporte pas ce bruit."_s,
                 u"Un supporter de l'équipe crie."_s, u"La suite à donner est claire."_s, u"Il a donné suite à ma demande."_s,
                 u"L'eau arrive au niveau de la mer."_s, u"Il a mal au niveau du genou."_s, u"Elle prend en charge des malades."_s,
                 u"Ce sens unique fait sens interdit plus loin."_s, u"Il n'est plus supérieur à dix."_s, u"Ce n'est plus meilleur."_s,
                 u"Il pense que tu viendras."_s, u"Il fait froid et il fait nuit."_s, u"Il y a des gens qui croient aux fantômes."_s,
                 u"Il marche jour après jour."_s, u"Plus de travail, plus de repos."_s, u"La baisse des prix et la baisse des salaires inquiètent."_s,
                 u"Nous joue-t-il ce morceau^? Ce morceau est long."_s, u"La cathédrale de Nantes est une cathédrale gothique."_s,
                 u"Je ne comprends pas le grec, mais ils comprennent le grec."_s, u"On adresse une lettre au maire."_s,
                 u"La lettre a été postée hier."_s, u"Il joue en ligne avec des amis."_s, u"Le permis de conduire est utile."_s,
                 u"Il a reporté la réunion à mardi."_s, u"Il ne reste que des pommes."_s, u"Elle a une dizaine d'années."_s,
                 u"Il répète souvent la même chose."_s, u"Il faut deux jours de marche."_s, u"Il a entré les données dedans la nuit."_s,
                 u"The process has a deadline and a feedback loop."_s, u"Le festival Feedback ouvre demain."_s,
                 u"Il est capable de courir."_s, u"Il prévoit de partir en avance."_s, u"Entre dix et vingt personnes attendent."_s,
                 u"Il suit derrière lui la trace."_s, u"Nous serons ensemble demain."_s, u"Il est tombé en arrière."_s,
                 u"Elle avance vers la porte."_s, u"Il fait ses devoirs à l'intérieur."_s, u"La période de vacances approche."_s,
                 u"Le règlement plaît. Mais le règlement change."_s /* déclaré inévitable */})
            QTest::addRow("%d", ++k) << typed(t);
    }
    void untouchedStyle()
    {
        QFETCH(QString, text);
        for (const Issue &i : Style::style(text))
            QFAIL(qPrintable(i.error + u" : "_s + i.explanation));
    }

    void longSentences()
    {
        const QString half = u"le directeur de la petite école du village voisin attendait depuis ce matin une réponse claire de la mairie au sujet du toit"_s;
        const QString text = u"Hier "_s + half + u", mais "_s + half + u"."_s;
        Style::Options o;
        o.repetitions = false;
        const auto issues = Style::style(text, o);
        QCOMPARE(issues.size(), 1);
        QCOMPARE(issues[0].error, u"mais"_s); // là où l'on peut couper
        QCOMPARE(issues[0].correction, issues[0].error);
        o.longSentenceWords = 60;
        QVERIFY(Style::style(text, o).isEmpty());
        o.longSentences = false;
        o.longSentenceWords = 10;
        QVERIFY(Style::style(text, o).isEmpty());
        // Un courriel coupé à 72 colonnes : la phrase continue à la ligne.
        o.longSentences = true;
        o.longSentenceWords = 40;
        QString wrapped = text;
        wrapped[wrapped.indexOf(u" attendait")] = u'\n';
        QCOMPARE(Style::style(wrapped, o).size(), 1);
    }

    void repeatedTurns()
    {
        const auto issues = Style::style(u"Du coup il part. Il pleut fort, du coup je rentre. Du coup, on dîne."_s);
        QCOMPARE(issues.size(), 1);
        QCOMPARE(issues[0].start, 51);
        const auto passive = Style::style(u"Le pain est vendu par Paul. La porte est fermée par Marie. Le vin est servi par Luc. Le feu est allumé par Jean. La table est mise par Anne."_s);
        QCOMPARE(passive.size(), 1);
    }

    void options()
    {
        const QString text = u"Il est malade, voire même mourant. Votre idée fait sens. Suite à votre lettre, il viendra?"_s;
        Style::Options o;
        QCOMPARE(Style::check(text, o).size(), 4);
        o.pleonasms = false;
        QCOMPARE(Style::check(text, o).size(), 3);
        o.anglicisms = false;
        QCOMPARE(Style::check(text, o).size(), 2);
        o.heavy = false;
        QCOMPARE(Style::check(text, o).size(), 1);
        o.typography = false;
        QVERIFY(Style::check(text, o).isEmpty());
    }

    void oddTexts()
    {
        for (const QString &t : {QString(), u"\n\n"_s, u" "_s, u"\""_s, u"'"_s, u"..."_s, u"?"_s, u" ?!"_s, u"«"_s, u"»«"_s, u"😀"_s, u"-\n-\n"_s, u"((((((  ))))))"_s,
                                 QString(QChar(0xD83D)), u"a\0b"_s, u"\"\"\"\"\"\""_s, u"\t\t?\t"_s})
            for (const Issue &i : Style::check(t))
                QCOMPARE(t.mid(i.start, i.length), i.error);
    }

    void speed()
    {
        const QString page = u"Le directeur a \"lu\" votre lettre; il répondra demain, voire même ce soir... Suite à la réunion du 2ème étage, "
                             "l'équipe a repris le travail - un travail difficile - dans l'Etat voisin. Tu viens ? Oui, à 10:30.\n"_s;
        Style::check(page); // chargement des données
        const QStringList texts = {page.repeated(int(120'000 / page.size()) + 1), QString(120'000, u'a'), QString(120'000, u' '), QString(120'000, u'.'),
                                   QString(120'000, u'"'), u"a "_s.repeated(60'000), u"-"_s.repeated(120'000), u"- A\n"_s.repeated(30'000), u"a.b"_s.repeated(40'000),
                                   u"1 "_s.repeated(60'000), u"( "_s.repeated(60'000), u"l'"_s.repeated(60'000)};
        for (const QString &t : texts) {
            QElapsedTimer timer;
            timer.start();
            Style::check(t);
            qInfo("%s... : %lld ms", qPrintable(t.left(5).simplified()), static_cast<long long>(timer.elapsed()));
            QVERIFY(timer.elapsed() < 1000);
        }
    }
};

QTEST_GUILESS_MAIN(TestStyle)
#include "tst_style.moc"
