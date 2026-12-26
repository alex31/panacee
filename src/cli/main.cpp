// SPDX-License-Identifier: GPL-3.0-or-later
#include "config.h"
#include "corpus.h"
#include "localprovider.h"
#include "openaiprovider.h"
#include "style.h"
#include "textedit.h"
#include <QCommandLineParser>
#include <QCoreApplication>
#include <QDateTime>
#include <QEventLoop>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QMap>
#include <QTextStream>
#include <memory>
#include <unistd.h>

using namespace Qt::StringLiterals;

namespace {

QTextStream out(stdout);
QTextStream err(stderr);

constexpr qsizetype kMaxChunk = 12'000;
constexpr int kParallel = 6;

int fail(const QString &message)
{
    err << "Erreur : " << message << Qt::endl;
    return 1;
}

QString money(double usd)
{
    return usd < 0 ? u"tarif inconnu"_s : QString::number(usd, 'f', 5) + u" $"_s;
}

QJsonObject toJson(const Issue &i)
{
    return {{u"start"_s, i.start}, {u"length"_s, i.length}, {u"error"_s, i.error},
            {u"correction"_s, i.correction}, {u"category"_s, i.category},
            {u"explanation"_s, i.explanation}};
}

// Lance toutes les requêtes, kParallel à la fois, et attend la fin.
QList<CheckResult> checkAll(Provider &provider, const QStringList &texts)
{
    const bool interactive = isatty(STDERR_FILENO);
    QList<CheckResult> results(texts.size());
    QEventLoop loop;
    qsizetype next = 0, finished = 0;
    std::function<void()> launch = [&] {
        if (next >= texts.size())
            return;
        const qsizetype k = next++;
        provider.check(texts[k], {}, [&, k](const CheckResult &r) {
            results[k] = r;
            ++finished;
            if (interactive)
                err << '\r' << provider.name() << " : " << finished << '/' << texts.size() << Qt::flush;
            if (finished == texts.size())
                loop.quit();
            else
                launch();
        });
    };
    if (texts.isEmpty())
        return results;
    for (int i = 0; i < kParallel; ++i)
        launch();
    loop.exec();
    if (interactive)
        err << Qt::endl;
    return results;
}

int runCheck(Provider &provider, const QString &path, bool json)
{
    QFile file;
    if (path == u"-") {
        if (!file.open(stdin, QIODevice::ReadOnly))
            return fail(u"entrée standard illisible"_s);
    } else {
        file.setFileName(path);
        if (!file.open(QIODevice::ReadOnly))
            return fail(path + u" : "_s + file.errorString());
    }
    const QString text = QString::fromUtf8(file.readAll());
    const auto chunks = provider.checkChunks(text, kMaxChunk);
    QStringList texts;
    for (const auto &c : chunks)
        texts << c.text;

    CheckResult all;
    const auto results = checkAll(provider, texts);
    for (qsizetype k = 0; k < results.size(); ++k) {
        if (!results[k].ok())
            return fail(results[k].failure);
        for (Issue i : results[k].issues) {
            i.start += chunks[k].start;
            all.issues << i;
        }
        if (all.notice.isEmpty()) all.notice = results[k].notice;
        all.unlocated += results[k].unlocated;
        all.usage += results[k].usage;
        all.elapsedMs = std::max(all.elapsedMs, results[k].elapsedMs);
    }
    const double usd = provider.cost(all.usage);
    if (json) {
        QJsonArray issues, unlocated;
        for (const Issue &i : std::as_const(all.issues)) issues << toJson(i);
        for (const Issue &i : std::as_const(all.unlocated)) unlocated << toJson(i);
        QJsonObject report{{u"engine"_s, provider.name()}, {u"issues"_s, issues},
                           {u"unlocated"_s, unlocated}, {u"cost_usd"_s, usd},
                           {u"corrected"_s, TextEdit::apply(text, all.issues)}};
        if (!all.notice.isEmpty()) report.insert(u"notice"_s, all.notice);
        out << QJsonDocument(report).toJson();
        return 0;
    }
    if (!all.notice.isEmpty()) err << all.notice << Qt::endl;
    for (const Issue &i : std::as_const(all.issues)) {
        const QStringView before = QStringView(text).left(i.start);
        out << before.count(u'\n') + 1 << ':' << i.start - before.lastIndexOf(u'\n') << "  ["
            << i.category << "]  « " << i.error << " » → « " << i.correction << " »\n      "
            << i.explanation << '\n';
    }
    for (const Issue &i : std::as_const(all.unlocated))
        out << "?:?  « " << i.error << " » → « " << i.correction << " » (introuvable dans le texte)\n";
    out << "\n--- Texte corrigé ---\n" << TextEdit::apply(text, all.issues).trimmed() << "\n\n"
        << all.issues.size() << " correction(s) ; " << provider.name() << " ; "
        << all.usage.input << " tokens en entrée (" << all.usage.cached << " en cache), "
        << all.usage.output << " en sortie (dont " << all.usage.reasoning << " de raisonnement) ; "
        << money(usd) << " ; " << all.elapsedMs / 1000.0 << " s" << Qt::endl;
    return 0;
}

// Typographie et style, sans correction d'orthographe.
int runStyle(const QString &path, bool json)
{
    QFile file(path);
    if (path == u"-" ? !file.open(stdin, QIODevice::ReadOnly) : !file.open(QIODevice::ReadOnly))
        return fail(path + u" : "_s + file.errorString());
    const QString text = QString::fromUtf8(file.readAll());
    const QList<Issue> issues = Style::check(text);
    if (json) {
        QJsonArray list;
        for (const Issue &i : issues) {
            QJsonObject o = toJson(i);
            o[u"alternatives"_s] = QJsonArray::fromStringList(i.alternatives);
            list << o;
        }
        out << QJsonDocument(QJsonObject{{u"issues"_s, list}}).toJson();
        return 0;
    }
    for (const Issue &i : issues) {
        const QStringView before = QStringView(text).left(i.start);
        out << before.count(u'\n') + 1 << ':' << i.start - before.lastIndexOf(u'\n') << "  [" << i.category << "]  « " << i.error << " »";
        const QStringList offers = (i.correction == i.error ? QStringList() : QStringList{i.correction}) + i.alternatives;
        if (!offers.isEmpty())
            out << (i.correction == i.error ? " : au choix « " : " → « ") << offers.join(u" » ou « ") << " »";
        out << "\n      " << i.explanation << '\n';
    }
    out << issues.size() << " remarque(s)" << Qt::endl;
    return 0;
}

void report(const QString &engine, const Score &s, int runs)
{
    const auto pct = [&](int n) {
        return s.expected ? QString::number(100.0 * n / s.expected, 'f', 1) + u" %"_s : u"-"_s;
    };
    out << "\n== " << engine << (runs > 1 ? u" (%1 passages)"_s.arg(runs) : QString()) << " ==\n"
        << "Fautes présentes  : " << s.expected << '\n'
        << "Bien corrigées    : " << s.corrected << " (" << pct(s.corrected) << ")\n"
        << "Mal/non corrigées : " << s.detected << " (" << pct(s.detected) << ")\n"
        << "Manquées          : " << s.missed() << " (" << pct(s.missed()) << ")\n"
        << "Fausses alertes   : " << s.falseAlarms << '\n';
    for (const QString &d : s.details)
        out << "  - " << d << '\n';
    out.flush();
}

// Recalcule le score de réponses enregistrées par bench --out.
int replaySaved(const QList<TestCase> &cases, const QJsonArray &saved)
{
    QMap<QString, Score> scores;
    for (const QJsonValue entry : saved) {
        if (!entry[u"failure"].toString().isEmpty())
            continue;
        const auto test = std::find_if(cases.begin(), cases.end(), [&](const TestCase &t) {
            return t.id == entry[u"id"].toString();
        });
        if (test == cases.end())
            return fail(u"phrase absente du corpus : "_s + entry[u"id"].toString());
        QList<Issue> issues;
        for (const QJsonValue v : entry[u"issues"].toArray()) {
            Issue i;
            i.start = v[u"start"].toInteger(-1);
            i.length = v[u"length"].toInteger();
            i.error = v[u"error"].toString();
            i.correction = v[u"correction"].toString();
            if (i.start < 0 || test->text.mid(i.start, i.length) != i.error)
                return fail(u"réponse périmée, le texte de %1 a changé"_s.arg(test->id));
            issues << i;
        }
        scores[entry[u"engine"].toString()] += Corpus::score(*test, issues);
    }
    for (auto it = scores.cbegin(); it != scores.cend(); ++it)
        report(it.key(), it.value(), 1);
    return 0;
}

// Rejoue des corrections relevées ailleurs :
// {"engine": "...", "cases": {"f01": [{"error": "a", "correction": "ont"}]}}
int runReplay(const QList<TestCase> &cases, const QString &path)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        return fail(path + u" : "_s + file.errorString());
    const QJsonDocument doc = QJsonDocument::fromJson(file.readAll());
    if (doc.isArray())
        return replaySaved(cases, doc.array());
    const QJsonObject root = doc.object();
    const QJsonObject recorded = root[u"cases"].toObject();
    Score total;
    for (const TestCase &test : cases) {
        if (!recorded.contains(test.id))
            return fail(u"%1 : phrase %2 absente du relevé"_s.arg(path, test.id));
        QList<Issue> issues;
        for (const QJsonValue v : recorded[test.id].toArray()) {
            Issue i;
            i.error = v[u"error"].toString();
            i.correction = v[u"correction"].toString();
            i.start = TextEdit::locate(test.text, v[u"excerpt"].toString(), i.error, issues);
            i.length = i.error.size();
            if (i.start < 0)
                return fail(u"%1 : « %2 » introuvable ou ambigu dans %3"_s.arg(path, i.error, test.id));
            issues << i;
        }
        total += Corpus::score(test, issues);
    }
    report(root[u"engine"].toString(), total, 1);
    return 0;
}

int runBench(Provider &provider, const QList<TestCase> &cases, int runs, QJsonArray *saved)
{
    QStringList texts;
    for (int r = 0; r < runs; ++r)
        for (const TestCase &t : cases)
            texts << t.text;
    const auto results = checkAll(provider, texts);

    Score total;
    Usage usage;
    qint64 elapsed = 0;
    int failures = 0;
    qsizetype unlocated = 0;
    for (qsizetype k = 0; k < results.size(); ++k) {
        const TestCase &test = cases[k % cases.size()];
        const CheckResult &r = results[k];
        usage += r.usage;
        elapsed += r.elapsedMs;
        QJsonArray issues;
        for (const Issue &i : r.issues) issues << toJson(i);
        saved->append(QJsonObject{{u"engine"_s, provider.name()}, {u"id"_s, test.id},
                                  {u"failure"_s, r.failure}, {u"issues"_s, issues}});
        if (!r.ok()) {
            ++failures;
            err << test.id << " : " << r.failure << Qt::endl;
            continue; // une panne n'est pas une faute manquée : exclue du score
        }
        unlocated += r.unlocated.size();
        total += Corpus::score(test, r.issues);
    }
    report(provider.name(), total, runs);
    const double usd = provider.cost(usage);
    out << "Non localisées    : " << unlocated << '\n'
        << "Requêtes en échec : " << failures << " sur " << results.size() << " (exclues du score)\n"
        << "Coût total        : " << money(usd) << ", soit "
        << money(usd < 0 ? usd : usd / double(results.size())) << " par phrase\n"
        << "Durée moyenne     : " << double(elapsed) / double(results.size()) / 1000.0 << " s"
        << Qt::endl;
    return failures ? 1 : 0;
}

} // namespace

int main(int argc, char *argv[])
{
    QCoreApplication app(argc, argv);
    app.setOrganizationName(u"panacee"_s);
    app.setApplicationName(u"panacee"_s); // même configuration que l'application
    app.setApplicationVersion(QString::fromLatin1(PANACEE_VERSION));

    QCommandLineParser parser;
    parser.setApplicationDescription(
        u"Correcteur français et anglais (prototype).\n\n"
        "  panacee-cli check FICHIER            corrige un texte (- pour l'entrée standard)\n"
        "  panacee-cli style FICHIER            typographie et style, en français\n"
        "  panacee-cli bench CORPUS...          évalue un ou plusieurs modèles\n"
        "  panacee-cli bench --replay R CORPUS  évalue un relevé\n"
        "  panacee-cli texte CORPUS...          affiche les phrases sans balisage\n\n"
        "La clé d'API et le modèle par défaut viennent des réglages de Panacée."_s);
    parser.addHelpOption();
    parser.addVersionOption();
    parser.addOption({{u"m"_s, u"model"_s}, u"Modèle, sinon celui des réglages (répétable avec bench)."_s, u"nom"_s});
    parser.addOption({{u"e"_s, u"effort"_s}, u"Effort de raisonnement, sinon celui des réglages."_s, u"niveau"_s});
    parser.addOption({{u"n"_s, u"runs"_s}, u"Nombre de passages (bench)."_s, u"n"_s, u"1"_s});
    parser.addOption({u"moteur"_s, u"local (français et anglais, avec Grammalecte pour le français), maison, grammalecte ou ia."_s, u"nom"_s, u"local"_s});
    parser.addOption({u"json"_s, u"Sortie JSON (check, style)."_s});
    parser.addOption({u"replay"_s, u"Relevé JSON à évaluer (bench)."_s, u"fichier"_s});
    parser.addOption({{u"o"_s, u"out"_s}, u"Enregistre les réponses en JSON (bench)."_s, u"fichier"_s});
    parser.addPositionalArgument(u"commande"_s, u"check, style, bench ou texte"_s);
    parser.addPositionalArgument(u"fichiers"_s, u"Fichiers à traiter"_s, u"fichiers..."_s);
    parser.process(app);

    QStringList args = parser.positionalArguments();
    if (args.size() < 2)
        parser.showHelp(1);
    const QString command = args.takeFirst();
    if (command == u"style")
        return args.size() == 1 ? runStyle(args.first(), parser.isSet(u"json"_s)) : fail(u"style attend un seul fichier"_s);
    if (command != u"check" && command != u"bench" && command != u"texte")
        return fail(u"commande inconnue : "_s + command);
    if (command == u"check" && args.size() != 1)
        return fail(u"check attend un seul fichier"_s);

    QList<TestCase> cases;
    if (command != u"check") {
        for (const QString &path : std::as_const(args)) {
            QString error;
            cases += Corpus::load(path, &error);
            if (!error.isEmpty())
                return fail(error);
        }
        if (cases.isEmpty())
            return fail(u"corpus vide"_s);
    }
    if (command == u"texte") {
        for (const TestCase &t : std::as_const(cases))
            out << t.text << '\n';
        return 0;
    }
    if (parser.isSet(u"replay"_s))
        return runReplay(cases, parser.value(u"replay"_s));

    bool validRuns = false;
    const int runs = parser.value(u"runs"_s).toInt(&validRuns);
    if (!validRuns || runs < 1)
        return fail(u"--runs attend un entier positif"_s);

    const auto save = [&](const QJsonArray &saved, int status) {
        if (parser.isSet(u"out"_s)) {
            QFile file(parser.value(u"out"_s));
            if (!file.open(QIODevice::WriteOnly) || file.write(QJsonDocument(saved).toJson()) < 0)
                return fail(file.fileName() + u" : "_s + file.errorString());
        }
        return status;
    };
    const QString engine = parser.value(u"moteur"_s);
    if (engine == u"local" || engine == u"maison" || engine == u"grammalecte") {
        LocalProvider provider(Config::grammalectePath(), engine == u"local" ? LocalProvider::Both
                                    : engine == u"maison" ? LocalProvider::OwnOnly : LocalProvider::GrammalecteOnly);
        if (command == u"check") return runCheck(provider, args.first(), parser.isSet(u"json"_s));
        QJsonArray saved;
        const int status = runBench(provider, cases, runs, &saved);
        return save(saved, status);
    }
    if (engine != u"ia")
        return fail(u"moteur inconnu : "_s + engine);

    OpenAiProvider::Config config = Config::openAi();
    if (parser.isSet(u"effort"_s))
        config.effort = parser.value(u"effort"_s);
    if (config.apiKey.isEmpty())
        return fail(u"aucune clé d'API : renseignez-la dans Panacée, menu Édition > Réglages"_s);

    const QStringList models = parser.isSet(u"model"_s) ? parser.values(u"model"_s) : QStringList{config.model};
    if (command == u"check") {
        config.model = models.first();
        OpenAiProvider provider(config);
        return runCheck(provider, args.first(), parser.isSet(u"json"_s));
    }
    int status = 0;
    QJsonArray saved;
    for (const QString &model : models) {
        config.model = model;
        OpenAiProvider provider(config);
        status |= runBench(provider, cases, runs, &saved);
    }
    return save(saved, status);
}
