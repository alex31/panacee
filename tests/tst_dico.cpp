// SPDX-License-Identifier: GPL-3.0-or-later
#include "conjugator.h"
#include "dictionary.h"
#include "elision.h"
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSqlDatabase>
#include <QSqlQuery>
#include <QTemporaryDir>
#include <QTest>

using namespace Qt::StringLiterals;
using namespace Dico;

class TestDico : public QObject {
    Q_OBJECT
    QTemporaryDir m_dir;
    std::shared_ptr<const Conjugator> m_conjugator;

    QString path() const { return m_dir.filePath(u"dictionnaire.sqlite"_s); }

    // Une base minuscule, au format d'outils/dictionnaire/construire.py.
    void makeDatabase()
    {
        const struct { QString word; int rank; QStringList forms; QByteArray json; } words[] = {
            {u"cheval"_s, 100, {u"chevaux"_s}, R"({"e":[{"n":"Nom commun","g":"masculin","i":"ʃə.val","f":[["pluriel","chevaux"]],"e":"Du latin caballus.",
                "d":[{"t":"Grand mammifère domestique.","k":["Zoologie"],"x":[["Le cheval galope.","Buffon"]]},{"t":"Viande.","v":1}],
                "s":[["animal",["canasson",["dada","familier"]]]],"l":[["",["à cheval"]]]}],
                "c":[["n","nom+adj>",[["blanc","cheval blanc","Voici un cheval blanc."]]]]})"},
            {u"chevalier"_s, 300, {}, R"({"e":[{"n":"Nom commun","d":[{"t":"Noble."}]}]})"},
            {u"élève"_s, 150, {u"élèves"_s}, R"({"e":[{"n":"Nom commun","d":[{"t":"Écolier."}]}]})"},
            {u"élevé"_s, 200, {}, R"({"e":[{"n":"Adjectif","d":[{"t":"Haut."}]}]})"},
            {u"élever"_s, 120, {u"élève"_s, u"élevé"_s}, R"({"e":[{"n":"Verbe","d":[{"t":"Porter plus haut."}]}]})"},
            {u"œuf"_s, 210, {}, R"({"e":[{"n":"Nom commun","b":1,"d":[{"t":"Produit de la poule."}]}]})"},
            {u"porte-monnaie"_s, 400, {}, R"({"e":[{"n":"Nom commun","d":[{"t":"Petit sac."}]}]})"},
        };
        {
            QSqlDatabase db = QSqlDatabase::addDatabase(u"QSQLITE"_s, u"fabrique"_s);
            db.setDatabaseName(path());
            QVERIFY(db.open());
            QSqlQuery q(db);
            for (const char *sql : {"CREATE TABLE infos(nom TEXT PRIMARY KEY, valeur TEXT) WITHOUT ROWID", "INSERT INTO infos VALUES('format', '1')",
                                    "CREATE TABLE blocs(id INTEGER PRIMARY KEY, donnees BLOB)",
                                    "CREATE TABLE mots(id INTEGER PRIMARY KEY, mot TEXT, bloc INTEGER, debut INTEGER, taille INTEGER)",
                                    "CREATE TABLE cles(cle TEXT, rang INTEGER, mot INTEGER, forme TEXT, PRIMARY KEY(cle, rang, mot, forme)) WITHOUT ROWID"})
                QVERIFY(q.exec(QString::fromLatin1(sql)));
            QByteArray block;
            int id = 0;
            const auto insert = [&](const QString &sql, const QVariantList &values) {
                q.prepare(sql);
                for (const QVariant &v : values)
                    q.addBindValue(v);
                QVERIFY(q.exec());
            };
            for (const auto &w : words) {
                QVERIFY(QJsonDocument::fromJson(w.json).isObject());
                insert(u"INSERT INTO mots VALUES(?, ?, 1, ?, ?)"_s, {++id, w.word, block.size(), w.json.size()});
                insert(u"INSERT INTO cles VALUES(?, ?, ?, '')"_s, {Dictionary::key(w.word), w.rank, id});
                for (const QString &f : w.forms)
                    insert(u"INSERT INTO cles VALUES(?, ?, ?, ?)"_s, {Dictionary::key(f), w.rank, id, f == Dictionary::key(f) ? u"="_s : f});
                block += w.json;
            }
            insert(u"INSERT INTO blocs VALUES(1, ?)"_s, {qCompress(block)});
        }
        QSqlDatabase::removeDatabase(u"fabrique"_s);
    }

    QString line(const QString &verb, const QString &mood, const QString &tense, Voice voice = Voice::Active, bool feminine = false) const
    {
        const Dico::Conjugation c = m_conjugator->conjugate(verb, voice, feminine);
        const Tense *t = c.tense(mood, tense);
        QStringList out;
        if (t)
            for (const Cell &cell : t->cells)
                out << (cell.verb.isEmpty() ? u"—"_s : cell.text());
        return out.join(u" | "_s);
    }

private slots:
    void initTestCase()
    {
        makeDatabase();
        m_conjugator = Conjugator::instance();
        QVERIFY2(m_conjugator, "données du moteur absentes");
    }

    void keys_data()
    {
        QTest::addColumn<QString>("text");
        QTest::addColumn<QString>("key");
        QTest::newRow("accents") << u"Élève"_s << u"eleve"_s;
        QTest::newRow("ligature") << u"Œuf"_s << u"oeuf"_s;
        QTest::newRow("trait d'union") << u"porte-monnaie"_s << u"porte monnaie"_s;
        QTest::newRow("apostrophes") << u"aujourd’hui"_s << u"aujourd hui"_s;
        QTest::newRow("affixe") << u"-eté"_s << u"-ete"_s;
    }
    void keys()
    {
        QFETCH(QString, text);
        QTEST(Dictionary::key(text), "key");
    }

    void find_data()
    {
        QTest::addColumn<QString>("text");
        QTest::addColumn<QStringList>("words");
        QTest::newRow("mot") << u"cheval"_s << QStringList{u"cheval"_s};
        QTest::newRow("pluriel") << u"chevaux"_s << QStringList{u"cheval"_s};
        QTest::newRow("majuscules") << u"CHEVAUX"_s << QStringList{u"cheval"_s};
        QTest::newRow("élision") << u"l’élève"_s << QStringList{u"élève"_s, u"élever"_s, u"élevé"_s};
        QTest::newRow("accent exact") << u"élevé"_s << QStringList{u"élevé"_s, u"élever"_s, u"élève"_s};
        QTest::newRow("sans accent") << u"eleve"_s << QStringList{u"élève"_s, u"élevé"_s, u"élever"_s};
        QTest::newRow("ligature") << u"oeuf"_s << QStringList{u"œuf"_s};
        QTest::newRow("trait d'union") << u"porte monnaie"_s << QStringList{u"porte-monnaie"_s};
        QTest::newRow("inconnu") << u"zzz"_s << QStringList{};
        QTest::newRow("vide") << u"  "_s << QStringList{};
    }
    void find()
    {
        QFETCH(QString, text);
        const Dictionary d(path());
        QVERIFY2(d.isOpen(), qPrintable(d.error()));
        QStringList words;
        for (const Hit &h : d.find(text))
            words << h.word;
        QTEST(words, "words");
    }

    void suggestions()
    {
        const Dictionary d(path());
        QCOMPARE(d.suggestions(u"chev"_s), (QStringList{u"cheval"_s, u"chevalier"_s}));
        QCOMPARE(d.suggestions(u"chevau"_s), QStringList{u"cheval"_s}); // par la forme fléchie
        QCOMPARE(d.suggestions(u"ELE"_s), (QStringList{u"élever"_s, u"élève"_s, u"élevé"_s}));
        QCOMPARE(d.suggestions(u"elev"_s, 1).size(), 1);
        QCOMPARE(d.suggestions(u""_s), QStringList());
        QCOMPARE(d.suggestions(u"%"_s), QStringList());
        QCOMPARE(d.similar(u"chevall"_s), QStringList{u"cheval"_s});
        QCOMPARE(d.similar(u"cehvla"_s), QStringList{u"cheval"_s}); // deux fautes
        QCOMPARE(d.similar(u"xylophone"_s), QStringList());
    }

    void article()
    {
        const Dictionary d(path());
        const Article a = d.article(d.find(u"cheval"_s).value(0).id);
        QCOMPARE(a.word, u"cheval"_s);
        QCOMPARE(a.entries.size(), 1);
        const Entry &e = a.entries.first();
        QCOMPARE(e.nature + u' ' + e.details, u"Nom commun masculin"_s);
        QCOMPARE(e.forms.value(0).second, u"chevaux"_s);
        QCOMPARE(e.senses.size(), 2);
        QCOMPARE(e.senses[0].marks, QStringList{u"Zoologie"_s});
        QCOMPARE(e.senses[0].examples.value(0).source, u"Buffon"_s);
        QCOMPARE(e.senses[1].level, 1);
        QCOMPARE(e.synonyms.value(0).sense, u"animal"_s);
        QCOMPARE(e.synonyms.value(0).words.value(1).note, u"familier"_s);
        QCOMPARE(a.collocations.value(0).title, u"avec un adjectif"_s);
        QCOMPARE(a.collocations.value(0).items.value(0).phrase, u"cheval blanc"_s);
        QVERIFY(d.article(d.find(u"oeuf"_s).value(0).id).entries.value(0).aspirated);
        QCOMPARE(d.article(12345).word, QString());
    }

    void missingDatabase()
    {
        const Dictionary d(m_dir.filePath(u"absente.sqlite"_s));
        QVERIFY(!d.isOpen());
        QVERIFY(!d.error().isEmpty());
        QVERIFY(d.find(u"cheval"_s).isEmpty());
        QVERIFY(d.suggestions(u"ch"_s).isEmpty());
        QCOMPARE(d.article(1).word, QString());
        // Un fichier qui n'est pas une base ne doit pas passer pour bon.
        QFile f(m_dir.filePath(u"abimee.sqlite"_s));
        QVERIFY(f.open(QIODevice::WriteOnly) && f.write("n'importe quoi") > 0);
        f.close();
        const Dictionary broken(f.fileName());
        QVERIFY(!broken.isOpen());
        QVERIFY(!broken.error().isEmpty());
    }

    void elision()
    {
        QVERIFY(elides(u"aimer"));
        QVERIFY(elides(u"habiter"));
        QVERIFY(elides(u"être"));
        QVERIFY(!elides(u"haïr"));
        QVERIFY(!elides(u"yodler"));
        QVERIFY(!elides(u"manger"));
        QVERIFY(!elides(u""));
    }

    void conjugation_data()
    {
        QTest::addColumn<QString>("verb");
        QTest::addColumn<int>("voice");
        QTest::addColumn<bool>("feminine");
        QTest::addColumn<QString>("mood");
        QTest::addColumn<QString>("tense");
        QTest::addColumn<QString>("expected");
        const auto row = [](const char *name, const QString &verb, Voice voice, bool feminine, const QString &mood, const QString &tense, const QString &expected) {
            QTest::newRow(name) << verb << int(voice) << feminine << mood << tense << expected;
        };
        const QString ind = u"Indicatif"_s, present = u"Présent"_s, past = u"Passé composé"_s;
        row("aimer", u"aimer"_s, Voice::Active, false, ind, present, u"j'aime | tu aimes | il aime | nous aimons | vous aimez | ils aiment"_s);
        row("aimer, passé composé", u"aimer"_s, Voice::Active, false, ind, past, u"j'ai aimé | tu as aimé | il a aimé | nous avons aimé | vous avez aimé | ils ont aimé"_s);
        row("avoir, subjonctif", u"avoir"_s, Voice::Active, false, u"Subjonctif"_s, present, u"que j'aie | que tu aies | qu'il ait | que nous ayons | que vous ayez | qu'ils aient"_s);
        row("aller, féminin", u"aller"_s, Voice::Active, true, ind, past, u"je suis allée | tu es allée | elle est allée | nous sommes allées | vous êtes allées | elles sont allées"_s);
        row("se lever", u"lever"_s, Voice::Pronominal, false, ind, present, u"je me lève | tu te lèves | il se lève | nous nous levons | vous vous levez | ils se lèvent"_s);
        row("se lever, passé composé", u"lever"_s, Voice::Pronominal, false, ind, past, u"je me suis levé | tu t'es levé | il s'est levé | nous nous sommes levés | vous vous êtes levés | ils se sont levés"_s);
        row("se lever, impératif", u"lever"_s, Voice::Pronominal, false, u"Impératif"_s, present, u"lève-toi | levons-nous | levez-vous"_s);
        row("s'habiller", u"habiller"_s, Voice::Pronominal, false, ind, present, u"je m'habille | tu t'habilles | il s'habille | nous nous habillons | vous vous habillez | ils s'habillent"_s);
        row("se parler", u"parler"_s, Voice::Pronominal, true, ind, past, u"je me suis parlé | tu t'es parlé | elle s'est parlé | nous nous sommes parlé | vous vous êtes parlé | elles se sont parlé"_s);
        row("haïr", u"haïr"_s, Voice::Active, false, ind, present, u"je hais | tu hais | il hait | nous haïssons | vous haïssez | ils haïssent"_s);
        row("falloir", u"falloir"_s, Voice::Active, true, ind, present, u"— | — | il faut | — | — | —"_s);
        row("falloir, impératif", u"falloir"_s, Voice::Active, false, u"Impératif"_s, present, QString());
        row("pleuvoir", u"pleuvoir"_s, Voice::Active, false, ind, past, u"— | — | il a plu | — | — | ils ont plu"_s);
        row("payer", u"payer"_s, Voice::Active, false, ind, u"Futur simple"_s, u"je paierai / payerai | tu paieras / payeras | il paiera / payera | nous paierons / payerons | vous paierez / payerez | ils paieront / payeront"_s);
        row("monter avec avoir", u"monter"_s, Voice::WithAvoir, false, u"Infinitif"_s, u"Passé"_s, u"avoir monté"_s);
        row("monter", u"monter"_s, Voice::Active, false, u"Infinitif"_s, u"Passé"_s, u"être monté"_s);
        row("passif", u"voir"_s, Voice::Passive, true, ind, past, u"j'ai été vue | tu as été vue | elle a été vue | nous avons été vues | vous avez été vues | elles ont été vues"_s);
        row("participes", u"absoudre"_s, Voice::Active, false, u"Participe"_s, u"Passé"_s, u"absous | absoute | absoutes"_s);
        row("gérondif", u"souvenir"_s, Voice::Pronominal, false, u"Gérondif"_s, u"Passé"_s, u"en s'étant souvenu"_s);
        row("inconnu", u"zzzer"_s, Voice::Active, false, ind, present, QString());
    }
    void conjugation()
    {
        QFETCH(QString, verb);
        QFETCH(int, voice);
        QFETCH(bool, feminine);
        QFETCH(QString, mood);
        QFETCH(QString, tense);
        QTEST(line(verb, mood, tense, Voice(voice), feminine), "expected");
    }

    void voices()
    {
        QCOMPARE(m_conjugator->voices(u"souvenir"_s), QList{Voice::Pronominal});
        QVERIFY(m_conjugator->voices(u"monter"_s).contains(Voice::WithAvoir));
        QVERIFY(m_conjugator->voices(u"manger"_s).contains(Voice::Passive));
        QVERIFY(!m_conjugator->voices(u"venir"_s).contains(Voice::Passive));
        QVERIFY(m_conjugator->voices(u"cheval"_s).isEmpty());
        QCOMPARE(m_conjugator->conjugate(u"finir"_s, Voice::Active).group, u"2e groupe"_s);
        QCOMPARE(m_conjugator->conjugate(u"haïr"_s, Voice::Active).group, u"2e groupe"_s);
        QCOMPARE(m_conjugator->conjugate(u"partir"_s, Voice::Active).group, u"3e groupe"_s);
        QCOMPARE(m_conjugator->conjugate(u"habiller"_s, Voice::Pronominal).infinitive, u"s'habiller"_s);
    }

    void describe()
    {
        QCOMPARE(m_conjugator->describe(u"chevaux"_s, u"cheval"_s), QStringList{u"masculin pluriel"_s});
        QCOMPARE(m_conjugator->describe(u"mangeait"_s, u"manger"_s), QStringList{u"imparfait, 3e pers. du singulier"_s});
        QCOMPARE(m_conjugator->infinitives(u"suis"_s), (QStringList{u"être"_s, u"suivre"_s}));
    }
};

QTEST_GUILESS_MAIN(TestDico)
#include "tst_dico.moc"
