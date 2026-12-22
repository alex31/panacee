// SPDX-License-Identifier: GPL-3.0-or-later
#include "dictionary.h"
#include <QCoreApplication>
#include <QFile>
#include <QHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSet>
#include <QSqlError>
#include <QSqlQuery>
#include <QStandardPaths>
#include <QUuid>
#include <algorithm>
#include <numeric>
#include <vector>

using namespace Qt::StringLiterals;

namespace Dico {

namespace {

constexpr int kFormat = 1; // à changer avec outils/dictionnaire/construire.py

QStringList strings(const QJsonValue &v)
{
    QStringList out;
    for (const QJsonValue x : v.toArray())
        out << x.toString();
    return out;
}

QList<WordGroup> groups(const QJsonValue &v)
{
    QList<WordGroup> out;
    for (const QJsonValue g : v.toArray()) {
        WordGroup group{g[0].toString(), {}};
        for (const QJsonValue w : g[1].toArray())
            group.words << (w.isArray() ? Word{w[0].toString(), w[1].toString()} : Word{w.toString(), {}});
        out << group;
    }
    return out;
}

Entry parseEntry(const QJsonObject &o)
{
    Entry e;
    e.word = o["m"_L1].toString();
    e.nature = o["n"_L1].toString();
    e.details = o["g"_L1].toString();
    e.pronunciation = o["i"_L1].toString();
    e.etymology = o["e"_L1].toString();
    e.aspirated = o["b"_L1].toInt();
    for (const QJsonValue f : o["f"_L1].toArray())
        e.forms.append({f[0].toString(), f[1].toString()});
    for (const QJsonValue d : o["d"_L1].toArray()) {
        Sense s{d["t"_L1].toString(), strings(d["k"_L1]), d["v"_L1].toInt(), {}};
        for (const QJsonValue x : d["x"_L1].toArray())
            s.examples << Example{x[0].toString(), x[1].toString()};
        e.senses << s;
    }
    e.synonyms = groups(o["s"_L1]);
    e.antonyms = groups(o["a"_L1]);
    e.hypernyms = groups(o["h"_L1]);
    e.hyponyms = groups(o["y"_L1]);
    e.derived = groups(o["l"_L1]);
    e.related = groups(o["r"_L1]);
    e.proverbs = groups(o["p"_L1]);
    e.paronyms = groups(o["q"_L1]);
    e.notes = strings(o["o"_L1]);
    return e;
}

// Relation et côté du mot (« > » : c'est le premier de la paire) -> titre affiché.
QString relationTitle(const QString &code)
{
    static const QHash<QString, QString> titles = {
        {u"nom+adj>"_s, u"avec un adjectif"_s},          {u"nom+adj<"_s, u"avec un nom"_s},
        {u"verbe+cod>"_s, u"avec un complément d'objet direct"_s}, {u"verbe+cod<"_s, u"complément d'objet direct d'un verbe"_s},
        {u"verbe+sujet>"_s, u"avec un sujet"_s},         {u"verbe+sujet<"_s, u"sujet d'un verbe"_s},
        {u"nom+nom>"_s, u"avec un complément du nom"_s}, {u"nom+nom<"_s, u"complément d'un nom"_s},
        {u"verbe+prep>"_s, u"avec un autre complément"_s}, {u"verbe+prep<"_s, u"autre complément d'un verbe"_s},
        {u"verbe+adv>"_s, u"avec un adverbe"_s},         {u"verbe+adv<"_s, u"avec un verbe"_s},
        {u"adj+adv>"_s, u"avec un adverbe"_s},           {u"adj+adv<"_s, u"avec un adjectif"_s},
        {u"verbe+attr>"_s, u"avec un attribut"_s},       {u"verbe+attr<"_s, u"attribut après un verbe"_s},
        {u"coord>"_s, u"coordination"_s}};
    return titles.value(code, code);
}

// Lettres ajoutées, ôtées, changées ou permutées pour passer d'un mot à l'autre.
int distance(const QString &a, const QString &b)
{
    const size_t n = size_t(b.size()) + 1;
    std::vector<int> before(n), last(n), row(n);
    std::iota(last.begin(), last.end(), 0);
    for (qsizetype i = 1; i <= a.size(); ++i) {
        row[0] = int(i);
        for (size_t j = 1; j < n; ++j) {
            const bool same = a[i - 1] == b[qsizetype(j) - 1];
            row[j] = std::min({last[j] + 1, row[j - 1] + 1, last[j - 1] + !same});
            if (i > 1 && j > 1 && a[i - 1] == b[qsizetype(j) - 2] && a[i - 2] == b[qsizetype(j) - 1])
                row[j] = std::min(row[j], before[j - 2] + 1);
        }
        before.swap(last);
        last.swap(row);
    }
    return last[n - 1];
}

QString upperBound(QString key)
{
    return key + QChar(0xffff);
}

} // namespace

QString Dictionary::defaultPath()
{
    const QString app = QCoreApplication::applicationDirPath();
    QStringList places = {app + u"/dico"_s, app + u"/../share/panacee/dico"_s};
    for (const QString &d : QStandardPaths::standardLocations(QStandardPaths::GenericDataLocation))
        places << d + u"/panacee/dico"_s;
    for (const QString &p : places)
        if (const QString file = p + u"/dictionnaire.sqlite"_s; QFile::exists(file))
            return file;
    return {};
}

QString Dictionary::key(const QString &text)
{
    QString out;
    for (const QChar c : text.toLower().normalized(QString::NormalizationForm_D)) {
        if (c.category() == QChar::Mark_NonSpacing || c.category() == QChar::Mark_Enclosing)
            continue;
        if (c == u'œ')
            out += u"oe"_s;
        else if (c == u'æ')
            out += u"ae"_s;
        else if (c.isSpace() || QStringView(u"'’-‑‐–").contains(c))
            out += u' ';
        else
            out += c;
    }
    out = out.simplified();
    // Les affixes gardent leur trait d'union : « -eté » n'est pas « été ».
    if (text.startsWith(u'-'))
        out.prepend(u'-');
    if (text.size() > 1 && text.endsWith(u'-'))
        out.append(u'-');
    return out;
}

Dictionary::Dictionary(const QString &path)
{
    if (path.isEmpty() || !QFile::exists(path)) {
        m_error = QCoreApplication::translate("Dico", "La base des dictionnaires n'est pas installée.");
        return;
    }
    if (!QSqlDatabase::isDriverAvailable(u"QSQLITE"_s)) {
        m_error = QCoreApplication::translate("Dico", "Le pilote SQLite de Qt manque (paquet libqt6sql6-sqlite).");
        return;
    }
    m_connection = u"dico-"_s + QUuid::createUuid().toString(QUuid::WithoutBraces);
    QSqlDatabase db = QSqlDatabase::addDatabase(u"QSQLITE"_s, m_connection);
    db.setDatabaseName(path);
    db.setConnectOptions(u"QSQLITE_OPEN_READONLY"_s);
    if (!db.open()) {
        m_error = db.lastError().text();
        return;
    }
    m_open = true;
    if (property(u"format"_s).toInt() != kFormat) {
        m_open = false;
        m_error = QCoreApplication::translate("Dico", "La base des dictionnaires est illisible ou d'une autre version.");
    }
}

Dictionary::~Dictionary()
{
    if (m_connection.isEmpty())
        return;
    QSqlDatabase::database(m_connection, false).close();
    QSqlDatabase::removeDatabase(m_connection);
}

QString Dictionary::property(const QString &name) const
{
    if (!m_open)
        return {};
    QSqlQuery q(QSqlDatabase::database(m_connection));
    q.prepare(u"SELECT valeur FROM infos WHERE nom = ?"_s);
    q.addBindValue(name);
    return q.exec() && q.next() ? q.value(0).toString() : QString();
}

QList<Hit> Dictionary::findExactly(const QString &text) const
{
    QSqlQuery q(QSqlDatabase::database(m_connection));
    q.setForwardOnly(true);
    q.prepare(u"SELECT c.mot, c.forme, c.rang, m.mot FROM cles c JOIN mots m ON m.id = c.mot WHERE c.cle = ?"_s);
    q.addBindValue(key(text));
    if (!q.exec())
        return {};
    const QString wanted = QString(text).replace(u'’', u'\'');
    const QString lower = wanted.toLower();
    struct Ranked { Hit hit; int score; };
    QList<Ranked> found;
    while (q.next()) {
        Hit hit{q.value(0).toLongLong(), q.value(3).toString(), q.value(1).toString()};
        if (hit.form == u"=")
            hit.form = key(text);
        const QString written = QString(hit.form.isEmpty() ? hit.word : hit.form).replace(u'’', u'\'');
        // D'abord ce qui est écrit pareil, puis à la majuscule près, puis à l'accent près.
        int score = written == wanted ? 40'000 : written == lower ? 35'000 : written.toLower() == lower ? 20'000 : 0;
        if (hit.form.isEmpty())
            score += 3000;
        found.append({hit, score - q.value(2).toInt()}); // rang : 0 pour le plus courant
    }
    std::stable_sort(found.begin(), found.end(), [](const Ranked &a, const Ranked &b) { return a.score > b.score; });
    QList<Hit> out;
    QSet<qint64> seen;
    for (const Ranked &r : found)
        if (!seen.contains(r.hit.id)) {
            seen << r.hit.id;
            out << r.hit;
        }
    return out;
}

QList<Hit> Dictionary::find(const QString &text) const
{
    const QString word = text.simplified();
    if (!m_open || word.isEmpty())
        return {};
    QList<Hit> out = findExactly(word);
    if (!out.isEmpty())
        return out;
    // « l'arbre », « s'envoler » : sans l'élision ou le pronom.
    static const QStringList heads = {u"l"_s, u"d"_s, u"j"_s, u"m"_s, u"t"_s, u"s"_s, u"n"_s, u"c"_s, u"qu"_s};
    qsizetype cut = word.indexOf(u'\'');
    if (cut < 0)
        cut = word.indexOf(u'’');
    if (cut > 0 && heads.contains(word.left(cut).toLower()))
        return findExactly(word.mid(cut + 1));
    if (word.startsWith(u"se ", Qt::CaseInsensitive))
        return findExactly(word.mid(3));
    if (const qsizetype hyphen = word.indexOf(u'-'); hyphen > 0) // « donne-moi »
        return findExactly(word.left(hyphen));
    return out;
}

QStringList Dictionary::suggestions(const QString &beginning, int limit) const
{
    const QString k = key(beginning);
    if (!m_open || k.isEmpty())
        return {};
    if (beginning.size() > 1 && beginning.endsWith(u'-')) // « porte- » : pas un préfixe
        return suggestions(beginning.chopped(1), limit);
    QStringList out;
    // Le début tapé avec ses accents passe devant : « pê » donne « pêche » avant « petit ».
    const QString typed = beginning.simplified().toLower();
    const bool accented = typed != k;
    QSqlQuery q(QSqlDatabase::database(m_connection));
    q.setForwardOnly(true);
    const auto run = [&](const QString &sql) {
        q.prepare(sql);
        q.addBindValue(k);
        q.addBindValue(upperBound(k));
        q.addBindValue(accented ? limit * 20 : limit * 2);
        return q.exec();
    };
    QStringList other;
    if (run(u"SELECT m.mot FROM (SELECT mot, rang FROM cles WHERE cle >= ? AND cle < ? AND forme = '' ORDER BY rang LIMIT ?) c "
            "JOIN mots m ON m.id = c.mot ORDER BY c.rang"_s))
        while (q.next()) {
            const QString w = q.value(0).toString();
            QStringList &to = accented && !w.startsWith(typed, Qt::CaseInsensitive) ? other : out;
            if (!to.contains(w))
                to << w;
        }
    out += other;
    // Le mot entier d'abord, même s'il est rare.
    if (const Hit h = findExactly(beginning.simplified()).value(0); h.id && (h.form.isEmpty() ? h.word : h.form) == beginning.simplified()) {
        out.removeAll(h.word);
        out.prepend(h.word);
    }
    if (out.size() < limit && k.size() > 2) // « chevau » : passer par les formes fléchies
        if (run(u"SELECT m.mot FROM (SELECT mot, rang FROM cles WHERE cle >= ? AND cle < ? AND forme <> '' ORDER BY rang LIMIT ?) c "
                "JOIN mots m ON m.id = c.mot ORDER BY c.rang"_s))
            while (q.next())
                if (const QString w = q.value(0).toString(); !out.contains(w))
                    out << w;
    return out.first(std::min<qsizetype>(limit, out.size()));
}

QStringList Dictionary::similar(const QString &text, int limit) const
{
    const QString k = key(text);
    if (!m_open || k.size() < 3 || k.size() > 40)
        return {};
    // Toutes les clés à une faute de frappe : lettre en moins, en trop, changée ou permutée.
    QSet<QString> tries;
    const QString letters = u"abcdefghijklmnopqrstuvwxyz "_s;
    for (qsizetype i = 0; i <= k.size(); ++i) {
        if (i < k.size())
            tries << k.left(i) + k.mid(i + 1);
        if (i + 1 < k.size())
            tries << k.left(i) + k[i + 1] + k[i] + k.mid(i + 2);
        for (const QChar c : letters) {
            tries << k.left(i) + c + k.mid(i);
            if (i < k.size())
                tries << k.left(i) + c + k.mid(i + 1);
        }
    }
    QSqlQuery q(QSqlDatabase::database(m_connection));
    q.prepare(u"SELECT m.mot, c.rang FROM cles c JOIN mots m ON m.id = c.mot WHERE c.cle = ? ORDER BY c.rang LIMIT 3"_s);
    QList<std::pair<int, QString>> found;
    for (const QString &t : std::as_const(tries)) {
        q.bindValue(0, t);
        if (q.exec())
            while (q.next())
                found.append({q.value(1).toInt(), q.value(0).toString()});
    }
    // À défaut, deux fautes, sans toucher à la première lettre : « aceuil ».
    if (found.isEmpty()) {
        q.prepare(u"SELECT c.cle, c.rang, m.mot FROM cles c JOIN mots m ON m.id = c.mot "
                  "WHERE c.cle >= ? AND c.cle < ? AND c.rang < 900 AND length(c.cle) BETWEEN ? AND ?"_s);
        q.addBindValue(k.left(1));
        q.addBindValue(upperBound(k.left(1)));
        q.addBindValue(k.size() - 2);
        q.addBindValue(k.size() + 2);
        if (q.exec())
            while (q.next())
                if (const QString other = q.value(0).toString(); distance(k, other) <= 2) // la fin du mot est rarement fausse
                    found.append({q.value(1).toInt() + (other.endsWith(k.last(2)) ? 0 : 300), q.value(2).toString()});
    }
    std::sort(found.begin(), found.end());
    QStringList out;
    for (const auto &[rank, word] : std::as_const(found))
        if (!out.contains(word) && out.size() < limit)
            out << word;
    return out;
}

Article Dictionary::article(qint64 id) const
{
    Article out;
    if (!m_open)
        return out;
    QSqlQuery q(QSqlDatabase::database(m_connection));
    q.prepare(u"SELECT m.mot, m.debut, m.taille, b.donnees FROM mots m JOIN blocs b ON b.id = m.bloc WHERE m.id = ?"_s);
    q.addBindValue(id);
    if (!q.exec() || !q.next())
        return out;
    out.word = q.value(0).toString();
    const QByteArray block = qUncompress(q.value(3).toByteArray());
    const QJsonObject o = QJsonDocument::fromJson(block.mid(q.value(1).toLongLong(), q.value(2).toLongLong())).object();
    for (const QJsonValue e : o["e"_L1].toArray()) {
        out.entries << parseEntry(e.toObject());
        if (out.entries.last().word.isEmpty())
            out.entries.last().word = out.word;
    }
    // Deux homonymes de même nature : le mot courant avant le mot vieilli (« marche », pas avant frontière).
    const auto old = [](const Entry &e) {
        static const QStringList marks = {u"vieilli"_s, u"désuet"_s, u"archaïque"_s, u"rare"_s, u"vieux"_s, u"histoire"_s};
        return !e.senses.isEmpty() && std::any_of(e.senses[0].marks.begin(), e.senses[0].marks.end(), [&](const QString &m) { return marks.contains(m.toLower()); });
    };
    for (auto from = out.entries.begin(); from != out.entries.end();) {
        const auto to = std::find_if(from, out.entries.end(), [&](const Entry &e) { return e.nature != from->nature || e.word != from->word; });
        std::stable_partition(from, to, [&](const Entry &e) { return !old(e); });
        from = to;
    }
    static const QHash<QString, QString> natures = {{u"n"_s, u"nom"_s}, {u"a"_s, u"adjectif"_s}, {u"v"_s, u"verbe"_s}, {u"d"_s, u"adverbe"_s}};
    for (const QJsonValue g : o["c"_L1].toArray()) {
        CollocationGroup group{natures.value(g[0].toString()), relationTitle(g[1].toString()), {}};
        for (const QJsonValue c : g[2].toArray())
            group.items << Collocation{c[0].toString(), c[1].toString(), c[2].toString()};
        out.collocations << group;
    }
    return out;
}

} // namespace Dico
