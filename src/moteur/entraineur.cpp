// SPDX-License-Identifier: GPL-3.0-or-later
// Construit les données du moteur local : lexique, analyseur, correcteur.
#include "corrector.h"
#include "rules.h"
#include "subject.h"
#include "usage.h"
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QCoreApplication>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QTextStream>
#include <QThread>
#include <algorithm>
#include <map>
#include <thread>
#include <unordered_map>

using namespace Qt::StringLiterals;
using namespace Moteur;

static QTextStream out(stdout);

static bool writeFile(const QString &path, const QByteArray &data)
{
    QFile f(path);
    return f.open(QIODevice::WriteOnly) && f.write(data) == data.size();
}

static QByteArray readFile(const QString &path)
{
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly))
        qFatal("%s : %s", qPrintable(path), qPrintable(f.errorString()));
    return f.readAll();
}

// Lit un corpus CoNLL-U. Les mots contractés (« du », « auxquelles ») restent
// entiers, comme dans le texte ; les étiquettes de verbes précisent leur forme.
static std::vector<Sentence> readConllu(const QString &path, Parser &parser, const Lexicon &lexicon, bool create)
{
    std::vector<Sentence> result;
    struct Row { int id; QString form, tag, label; int head; int owner; };
    std::vector<Row> rows;
    std::vector<std::array<int, 2>> spans;
    QStringList spanForms;
    const auto flush = [&] {
        if (rows.empty()) return;
        std::vector<int> token(rows.size() + 1, -1); // id CoNLL -> jeton
        Sentence s;
        for (size_t i = 0; i < rows.size();) {
            size_t len = 1;
            QString form = rows[i].form;
            for (size_t k = 0; k < spans.size(); ++k)
                if (spans[k][0] == rows[i].id) {
                    len = size_t(spans[k][1] - spans[k][0] + 1);
                    form = spanForms[qsizetype(k)];
                }
            // « du » se rattache comme « de » ; « auxquelles » comme le pronom.
            size_t main = i;
            for (size_t j = i; j < i + len && j < rows.size(); ++j) {
                token[size_t(rows[j].id)] = int(s.size());
                if (rows[j].tag == u"PRON") main = j;
            }
            Token t;
            t.set(form, lexicon);
            t.tag = create ? parser.tagId(rows[main].tag) : parser.findTag(rows[main].tag);
            t.label = create ? parser.labelId(rows[main].label) : parser.findLabel(rows[main].label);
            t.head = rows[main].head;
            s.push_back(std::move(t));
            i += len;
        }
        for (Token &t : s)
            t.head = t.head == 0 ? -1 : token[size_t(t.head)];
        for (size_t i = 0; i < s.size(); ++i)
            if (s[i].head == int(i)) s[i].head = -1;
        result.push_back(std::move(s));
        rows.clear();
        spans.clear();
        spanForms.clear();
    };
    const QStringList lines = QString::fromUtf8(readFile(path)).split(u'\n');
    for (const QString &line : lines) {
        if (line.isEmpty()) { flush(); continue; }
        if (line[0] == u'#') continue;
        const QStringList c = line.split(u'\t');
        if (c.size() < 8 || c[0].contains(u'.')) continue;
        if (c[0].contains(u'-')) {
            // Les formes de surface anglaises (« he's », « can't ») sont
            // elles-mêmes découpées en mots UD à la lecture du texte.
            if (parser.language() == Lang::English) continue;
            spans.push_back({c[0].section(u'-', 0, 0).toInt(), c[0].section(u'-', 1).toInt()});
            spanForms << c[1];
            continue;
        }
        QString tag = c[3];
        if (tag == u"VERB" || tag == u"AUX") {
            if (c[5].contains(u"VerbForm=Inf"_s)) tag += u"-Inf"_s;
            else if (c[5].contains(u"VerbForm=Part"_s)) tag += c[5].contains(u"Tense=Pres"_s) ? u"-PPres"_s : u"-Part"_s;
        }
        QString label = c[7];
        static const QStringList kept = {u"acl:relcl"_s, u"nsubj:pass"_s, u"aux:pass"_s, u"aux:tense"_s, u"expl:subj"_s};
        if (!kept.contains(label)) label = label.section(u':', 0, 0);
        rows.push_back({c[0].toInt(), c[1], tag, label, c[6].toInt(), 0});
    }
    flush();
    return result;
}

static void evaluate(const char *name, const Parser &parser, const std::vector<Sentence> &gold, const Lexicon &lexicon,
                     const Confusions &confusions, double noise)
{
    std::mt19937 random(7);
    const int punct = parser.findTag(u"PUNCT"_s);
    long n = 0, tags = 0, heads = 0, both = 0;
    QElapsedTimer t;
    t.start();
    for (const Sentence &g : gold) {
        Sentence s = g;
        if (noise > 0) corrupt(s, lexicon, confusions, noise, random);
        parser.parse(s);
        for (size_t i = 0; i < g.size(); ++i) {
            if (g[i].tag == punct) continue;
            ++n;
            tags += s[i].tag == g[i].tag;
            heads += s[i].head == g[i].head;
            both += s[i].head == g[i].head && s[i].label == g[i].label;
        }
    }
    out << qSetFieldWidth(0) << name << " : natures " << QString::number(100.0 * tags / n, 'f', 1) << " %, rattachements "
        << QString::number(100.0 * heads / n, 'f', 1) << " %, avec fonction " << QString::number(100.0 * both / n, 'f', 1)
        << " %  (" << n << " mots, " << qRound(n * 1000.0 / std::max<qint64>(1, t.elapsed())) << " mots/s)" << Qt::endl;
}

static const char *const kKinds[KindCount] = {"homophones", "déterminants", "personne", "temps et mode", "infinitif/participe",
                                              "accord adj./part.", "nombre du nom", "autres"};

constexpr int kRounds = 4;
constexpr double kPrecision = 0.75; // part de vraies fautes voulue parmi les alertes les moins sûres
constexpr double kRealism = 0.5;    // nos fautes simulées sont deux fois plus fréquentes que les vraies
// Part des désaccords nets signalés à tort dans nos textes « justes » : à la lecture d'un
// échantillon de 64, la moitié sont de vraies fautes des corpus.
constexpr double kClearFalsity = 0.5;
struct Sample { uint32_t pattern; float confidence; bool good; bool certain = false; };

// Tous les choix du correcteur sur des phrases justes (alertes à tort) et sur les mêmes, fautives.
struct Trial { std::vector<Sample> samples; long words = 0, errors[KindCount] = {}; };
static Trial trial(const Corrector &corrector, const Parser &parser, const Lexicon &lexicon, const Confusions &confusions,
                   const std::vector<QString> &texts, size_t from, size_t to, int threads)
{
    std::vector<Trial> parts(static_cast<size_t>(threads));
    {
        std::vector<std::jthread> pool;
        for (int id = 0; id < threads; ++id)
            pool.emplace_back([&, id] {
                Trial &t = parts[size_t(id)];
                for (size_t k = from + size_t(id); k < to; k += size_t(threads))
                    for (const Sentence &gold : tokenize(texts[k], lexicon)) {
                        std::mt19937 random(unsigned(100 + k));
                        Sentence clean = gold, noisy = gold;
                        parser.parse(clean);
                        t.words += long(gold.size());
                        for (const auto &c : corrector.choices(clean))
                            if (c.confidence > 0.05f)
                                t.samples.push_back({c.pattern, c.confidence, false, c.certain});
                        for (int round = 0; round < kRounds; ++round) { // plusieurs versions abîmées de chaque phrase
                            noisy = gold;
                            corrupt(noisy, lexicon, confusions, 0.1, random);
                            parser.parse(noisy);
                            const auto choices = corrector.choices(noisy, &gold);
                            for (int i = 0; i < int(gold.size()); ++i) {
                                const int w = noisy[size_t(i)].form, g = gold[size_t(i)].form;
                                if (w == g) continue;
                                ++t.errors[corrector.kind(w, g)];
                                if (const auto &c = choices[i]; c.form == g)
                                    t.samples.push_back({c.pattern, c.confidence, true, c.certain});
                            }
                        }
                    }
            });
    }
    Trial all;
    for (const Trial &t : parts) {
        all.samples.insert(all.samples.end(), t.samples.begin(), t.samples.end());
        all.words += t.words;
        for (int k = 0; k < KindCount; ++k) all.errors[k] += t.errors[k];
    }
    return all;
}

// Règle un seuil par situation : on y accepte une correction tant que, dans la
// tranche concernée, au moins `target` des alertes seraient de vraies fautes, si
// l'utilisateur en fait `realism` fois autant que nos phrases abîmées.
static void calibrate(Corrector &corrector, const Parser &parser, const Lexicon &lexicon, const Confusions &confusions,
                      const std::vector<QString> &held, double target, double realism, int threads)
{
    const size_t cut = held.size() * 4 / 5;
    const Trial learn = trial(corrector, parser, lexicon, confusions, held, 0, cut, threads);
    std::map<uint32_t, std::vector<Sample>> groups;
    for (const Sample &x : learn.samples) {
        if (x.certain) continue; // ne passe par aucun seuil
        groups[x.pattern].push_back(x);
        groups[Corrector::similar(x.pattern)].push_back(x);
        groups[Corrector::clearness(x.pattern)].push_back(x);
        groups[Corrector::family(x.pattern)].push_back(x);
    }
    std::unordered_map<uint32_t, float> thresholds;
    for (auto &[pattern, list] : groups) {
        if (list.size() < 60 && pattern != Corrector::family(pattern))
            continue; // trop rare : seuil de la famille
        std::sort(list.begin(), list.end(), [](const Sample &l, const Sample &r) { return l.confidence > r.confidence; });
        double gain = 0, best = 0;
        float t = 0.999f;
        for (size_t k = 0; k < list.size(); ++k) {
            gain += list[k].good ? realism * (1 - target) / kRounds : -target * (list[k].pattern & 128 ? kClearFalsity : 1);
            if (gain > best && (k + 1 == list.size() || list[k + 1].confidence < list[k].confidence))
                best = gain, t = k + 1 < list.size() ? (list[k].confidence + list[k + 1].confidence) / 2 : list[k].confidence * 0.99f;
        }
        thresholds[pattern] = std::max(t, 0.1f);
    }
    corrector.setThresholds(thresholds);
    const Trial test = trial(corrector, parser, lexicon, confusions, held, cut, held.size(), threads);
    long good[KindCount + 1] = {}, bad[KindCount + 1] = {}, errors = 0;
    for (const Sample &x : test.samples)
        if (x.certain || x.confidence > corrector.threshold(x.pattern))
            for (uint32_t k : {x.pattern >> 24, uint32_t(KindCount)}) ++(x.good ? good : bad)[k];
    for (int k = 0; k <= KindCount; ++k) {
        const long e = k < KindCount ? test.errors[k] : errors;
        errors += e;
        out << (k < KindCount ? QString::fromUtf8(kKinds[k]) : u"total"_s).leftJustified(20) << QString::number(e).rightJustified(6)
            << " fautes, corrigées " << QString::number(100.0 * good[k] / std::max(1l, e), 'f', 1) << " %, fausses alertes "
            << QString::number(1000.0 * bad[k] / test.words, 'f', 2) << " / 1000 mots" << Qt::endl;
    }
    if (qEnvironmentVariableIsSet("GROUPES"))
        for (const auto &[pattern, list] : groups)
            if (pattern == Corrector::similar(pattern) || pattern == Corrector::clearness(pattern)) {
                long g = 0;
                for (const Sample &x : list) g += x.good;
                out << "  " << QString::fromUtf8(kKinds[pattern >> 24]) << " net " << (pattern >> 7 & 1) << " réparés " << (pattern & 3) << " cassés " << (pattern >> 2 & 1)
                    << " aux " << (pattern >> 3 & 3) << " mode " << (pattern >> 5 & 3) << " : " << g / kRounds << " bons, " << long(list.size()) - g << " à tort, seuil "
                    << corrector.threshold(pattern) << Qt::endl;
            }
    out << thresholds.size() << " seuils, d'après " << learn.words << " mots" << Qt::endl;
}

// Texte journalistique étranger à l'entraînement : tout ce qui est signalé y est suspect.
static void alarmsOn(const Corrector &corrector, const QString &conllu)
{
    long words = 0, alarms = 0, spelling = 0;
    for (const QString &line : QString::fromUtf8(readFile(conllu)).split(u'\n'))
        if (line.startsWith(u"# text = "_s)) {
            words += line.count(u' ') - 3;
            for (const Finding &f : corrector.check(line.mid(9)))
                ++(f.category == u"orthographe"_s && f.confidence == 1 ? spelling : alarms);
        }
    out << "texte UD : " << words << " mots, " << QString::number(1000.0 * alarms / words, 'f', 2) << " alertes de grammaire et "
        << QString::number(1000.0 * spelling / words, 'f', 2) << " d'orthographe / 1000 mots" << Qt::endl;
}

int main(int argc, char *argv[])
{
    QCoreApplication app(argc, argv);
    const QStringList args = app.arguments().mid(1);
    const QString command = args.value(0);
    if (command == u"lexique" && args.size() == 3) {
        Lexicon lexicon;
        QString error;
        if (!lexicon.build(args[1], &error)) { out << error << Qt::endl; return 1; }
        const QByteArray raw = lexicon.save(), packed = qCompress(raw, 9);
        out << lexicon.size() << " formes, " << raw.size() / 1024 << " Kio, " << packed.size() / 1024 << " Kio compressé" << Qt::endl;
        return writeFile(args[2], packed) ? 0 : 1;
    }
    if (command == u"flexions" && args.size() == 2) {
        Lexicon lexicon;
        if (!lexicon.load(qUncompress(readFile(args[1])))) return 1;
        for (int i = 0; i < lexicon.size(); ++i)
            for (auto a = lexicon.begin(i); a != lexicon.end(i); ++a)
                if (a->pos == Verb && (a->persons & (4 | 32)) && (a->modes & Finite))
                    out << QString::fromUtf8(lexicon.text(i).data()) << '\t' << QString::fromUtf8(lexicon.lemma(a->lemma).data())
                        << '\t' << a->modes << '\t' << int(a->persons) << '\n';
        return 0;
    }
    const Lang language = command.endsWith(u"-en") ? Lang::English : Lang::French;
    if ((command == u"usage" || command == u"usage-en") && args.size() >= 4) {
        Lexicon lexicon;
        if (!lexicon.load(qUncompress(readFile(args[1])))) return 1;
        Usage usage(lexicon, language);
        return writeFile(args[2], qCompress(usage.train(args.mid(3)), 9)) ? 0 : 1;
    }
    if ((command == u"analyseur" || command == u"analyseur-en") && args.size() >= 6) { // lexique sortie passages dev train...
        Lexicon lexicon;
        if (!lexicon.load(qUncompress(readFile(args[1])))) { out << "lexique illisible" << Qt::endl; return 1; }
        const Confusions confusions(lexicon, language);
        Parser parser(lexicon, language);
        std::vector<Sentence> gold;
        for (const QString &path : args.mid(5))
            for (Sentence &s : readConllu(path, parser, lexicon, true)) gold.push_back(std::move(s));
        const auto dev = readConllu(args[4], parser, lexicon, false);
        out << gold.size() << " phrases, " << parser.tags().size() << " natures, " << parser.labels().size() << " fonctions" << Qt::endl;
        QElapsedTimer t;
        t.start();
        parser.train(gold, confusions, args[3].toInt(), 1);
        out << "entraîné en " << t.elapsed() / 1000 << " s" << Qt::endl;
        evaluate("texte juste ", parser, dev, lexicon, confusions, 0);
        if (language == Lang::French) evaluate("texte fautif", parser, dev, lexicon, confusions, 0.2);
        QByteArray data;
        parser.save(data);
        const QByteArray packed = qCompress(data, 9);
        out << packed.size() / 1024 << " Kio compressé" << Qt::endl;
        return writeFile(args[2], packed) ? 0 : 1;
    }
    if ((command == u"analyse" || command == u"analyse-en") && args.size() == 4) { // lexique analyseur texte
        Lexicon lexicon;
        if (!lexicon.load(qUncompress(readFile(args[1])))) return 1;
        Parser parser(lexicon, language);
        qsizetype pos = 0;
        if (!parser.load(qUncompress(readFile(args[2])), pos)) return 1;
        for (Sentence &s : tokenize(args[3], lexicon, language)) {
            parser.parse(s);
            for (size_t i = 0; i < s.size(); ++i)
                out << i << '\t' << s[i].text << '\t' << parser.tags()[s[i].tag] << '\t' << parser.labels()[s[i].label] << '\t'
                    << (s[i].head < 0 ? u"-"_s : s[size_t(s[i].head)].text) << '\n';
            out << Qt::endl;
        }
        return 0;
    }
    if (command == u"lexique" && args.size() == 2) { // lexique : forme, indice de fréquence, nom propre seulement
        Lexicon lexicon;
        if (!lexicon.load(qUncompress(readFile(args[1])))) return 1;
        for (int i = 0; i < lexicon.size(); ++i) {
            const std::string_view w = lexicon.text(i);
            out << QString::fromUtf8(w.data(), qsizetype(w.size())) << '\t' << int(lexicon.form(i).frequency) << '\t'
                << int(std::all_of(lexicon.begin(i), lexicon.end(i), [](const Analysis &a) { return a.pos == Name; })) << '\n';
        }
        return 0;
    }
    if (command == u"sujets" && args.size() == 4) { // lexique analyseur texte : verbes en désaccord avec un sujet jugé limpide
        Lexicon lexicon;
        if (!lexicon.load(qUncompress(readFile(args[1])))) return 1;
        Parser parser(lexicon);
        qsizetype pos = 0;
        if (!parser.load(qUncompress(readFile(args[2])), pos)) return 1;
        long seen = 0, wrong = 0;
        for (const QString &line : QString::fromUtf8(readFile(args[3])).split(u'\n'))
            for (Sentence &s : tokenize(line, lexicon)) {
                parser.parse(s);
                for (int i = 0; i < int(s.size()); ++i) {
                    const QString &t = parser.tags()[s[size_t(i)].tag];
                    const int f = s[size_t(i)].form;
                    if (f < 0 || !(t == u"VERB" || t == u"AUX")) continue;
                    const ClearSubject c = clearSubject(s, i, lexicon, parser);
                    if (!c.persons) continue;
                    ++seen;
                    bool verb = false, agrees = false;
                    for (const Analysis *a = lexicon.begin(f); a != lexicon.end(f); ++a)
                        if (a->pos == Verb && (a->modes & Finite)) verb = true, agrees |= (a->persons & c.persons) != 0;
                    if (!verb || agrees) continue;
                    ++wrong;
                    const int from = std::max(0, s[size_t(i)].start - 80);
                    out << c.persons << '\t' << line.mid(from, s[size_t(i)].start - from) << '[' << s[size_t(i)].text << ']' << line.mid(s[size_t(i)].start + s[size_t(i)].text.size(), 30) << '\n';
                }
            }
        out << "#\t" << wrong << '/' << seen << Qt::endl;
        return 0;
    }
    if (command == u"motifs" && args.size() == 5) { // lexique analyseur regles.txt texte : tout ce que signalent les règles multi-mots
        Lexicon lexicon;
        if (!lexicon.load(qUncompress(readFile(args[1])))) return 1;
        Parser parser(lexicon);
        qsizetype pos = 0;
        if (!parser.load(qUncompress(readFile(args[2])), pos)) return 1;
        Rules rules(lexicon, parser);
        QString error;
        if (!rules.load(QString::fromUtf8(readFile(args[3])), &error)) { out << error << Qt::endl; return 1; }
        for (const QString &line : QString::fromUtf8(readFile(args[4])).split(u'\n')) {
            QStringList names;
            const auto found = rules.check(line, &names);
            for (size_t i = 0; i < found.size(); ++i) {
                const Finding &f = found[i];
                out << names[qsizetype(i)] << '\t' << line.mid(std::max(0, f.start - 50), std::min(50, f.start)) << '[' << f.error << u" → "_s << f.correction << ']'
                    << line.mid(f.start + f.length, 40) << '\n';
            }
        }
        out.flush();
        return 0;
    }
    if (command == u"regles" && args.size() == 5) { // lexique analyseur correcteur texte : désaccords vus dans un texte juste
        Lexicon lexicon;
        if (!lexicon.load(qUncompress(readFile(args[1])))) return 1;
        const Confusions confusions(lexicon);
        Parser parser(lexicon);
        qsizetype pos = 0, pos2 = 0;
        if (!parser.load(qUncompress(readFile(args[2])), pos)) return 1;
        Corrector corrector(lexicon, confusions, parser);
        if (QFile extra(QFileInfo(args[2]).absolutePath() + u"/associations.bin"_s); extra.open(QIODevice::ReadOnly))
            corrector.loadAssociations(qUncompress(extra.readAll()));
        if (!corrector.load(qUncompress(readFile(args[3])), pos2)) return 1;
        for (const QString &line : QString::fromUtf8(readFile(args[4])).split(u'\n'))
            for (Sentence &s : tokenize(line, lexicon)) {
                parser.parse(s);
                for (int i = 0; i < int(s.size()); ++i)
                    if (corrector.eligible(s, i))
                        if (const auto c = corrector.choose(s, i); (c.pattern & 128))
                            out << QString::fromUtf8(kKinds[c.pattern >> 24]) << '\t' << (c.pattern >> 8 & 0xffff) << " a" << (c.pattern >> 3 & 3) << " m" << (c.pattern >> 5 & 3) << '\t' << c.confidence << '\t'
                                << s[size_t(i)].text << " -> " << QString::fromUtf8(lexicon.text(c.form).data()) << '\t'
                                << [&] { QStringList w; for (int k = std::max(0, i - 12); k < std::min(int(s.size()), i + 5); ++k) w << (k == i ? u"[%1]"_s.arg(s[size_t(k)].text) : s[size_t(k)].text); return w.join(u' '); }() << '\n';
            }
        out.flush();
        return 0;
    }
    if (command == u"seuils" && args.size() >= 6) {
        const int threads = std::max(1, QThread::idealThreadCount() * 2 / 3); // lexique analyseur correcteur sortie textes... : règle de nouveau les seuils
        Lexicon lexicon;
        if (!lexicon.load(qUncompress(readFile(args[1])))) return 1;
        const Confusions confusions(lexicon);
        Parser parser(lexicon);
        qsizetype pos = 0, pos2 = 0;
        if (!parser.load(qUncompress(readFile(args[2])), pos)) return 1;
        Corrector corrector(lexicon, confusions, parser);
        if (QFile extra(QFileInfo(args[2]).absolutePath() + u"/associations.bin"_s); extra.open(QIODevice::ReadOnly))
            corrector.loadAssociations(qUncompress(extra.readAll()));
        if (!corrector.load(qUncompress(readFile(args[3])), pos2)) return 1;
        std::vector<QString> held;
        for (const QString &path : args.mid(5))
            for (const QString &line : QString::fromUtf8(readFile(path.startsWith(u'+') ? path.mid(1) : path)).split(u'\n'))
                if (line.size() > 8 && (path.startsWith(u'+') || hashOf(line.toStdString()) % 40 == 0)) held.push_back(line); // + : texte neuf, pris en entier
        std::shuffle(held.begin(), held.end(), std::mt19937(5));
        calibrate(corrector, parser, lexicon, confusions, held, kPrecision,
                  kRealism, threads);
        if (qEnvironmentVariableIsSet("UD")) alarmsOn(corrector, qEnvironmentVariable("UD"));
        QByteArray data;
        corrector.save(data);
        return writeFile(args[4], qCompress(data, 9)) ? 0 : 1;
    }
    if (command == u"correcteur" && args.size() >= 6) { // lexique analyseur sortie fils textes...
        Lexicon lexicon;
        if (!lexicon.load(qUncompress(readFile(args[1])))) return 1;
        Confusions confusions(lexicon);
        confusions.prepare();
        Parser parser(lexicon);
        qsizetype pos = 0;
        if (!parser.load(qUncompress(readFile(args[2])), pos)) return 1;
        const int threads = std::max(1, args[4].toInt());
        // Une phrase sur 40 est gardée pour la mesure.
        std::vector<Corrector::TrainingText> train;
        std::vector<QString> held;
        for (const QString &spec : args.mid(5)) { // fichier[:nombre de phrases], ou =fichier de paires alignées
            if (spec.startsWith(u'=')) {
                for (const auto &line : QString::fromUtf8(readFile(spec.mid(1))).split(u'\n', Qt::SkipEmptyParts)) {
                    const auto sides = line.split(u'\t');
                    if (sides.size() != 2) qFatal("Paire d’entraînement illisible");
                    train.push_back({sides[0], sides[1]});
                }
                continue;
            }
            const QStringList lines = QString::fromUtf8(readFile(spec.section(u':', 0, 0))).split(u'\n');
            const qsizetype wanted = spec.contains(u':') ? spec.section(u':', 1).toLongLong() : lines.size();
            const qsizetype step = std::max<qsizetype>(1, lines.size() / std::max<qsizetype>(1, wanted));
            for (qsizetype i = 0; i < lines.size(); i += step)
                if (lines[i].size() > 8) {
                    if (hashOf(lines[i].toStdString()) % 40 == 0) held.push_back(lines[i]);
                    else train.push_back({lines[i], {}});
                }
        }
        std::shuffle(train.begin(), train.end(), std::mt19937(3));
        out << train.size() << " phrases, " << held.size() << " de mesure" << Qt::endl;
        QElapsedTimer t;
        t.start();
        Corrector corrector(lexicon, confusions, parser);
        if (QFile extra(QFileInfo(args[2]).absolutePath() + u"/associations.bin"_s); extra.open(QIODevice::ReadOnly))
            corrector.loadAssociations(qUncompress(extra.readAll()));
        corrector.train(train, 2, 0.35, threads, 0.5);
        out << "entraîné en " << t.elapsed() / 1000 << " s" << Qt::endl;
        corrector.prune(0.05f);
        calibrate(corrector, parser, lexicon, confusions, held, kPrecision,
                  kRealism, threads);
        if (qEnvironmentVariableIsSet("UD")) alarmsOn(corrector, qEnvironmentVariable("UD"));
        QByteArray data;
        corrector.save(data);
        const QByteArray packed = qCompress(data, 9);
        out << packed.size() / 1024 << " Kio compressé" << Qt::endl;
        return writeFile(args[3], packed) ? 0 : 1;
    }
    if (command == u"alertes" && args.size() == 5) { // lexique analyseur correcteur texte : phrases mises de côté contestées
        Lexicon lexicon;
        if (!lexicon.load(qUncompress(readFile(args[1])))) return 1;
        const Confusions confusions(lexicon);
        Parser parser(lexicon);
        qsizetype pos = 0, pos2 = 0;
        if (!parser.load(qUncompress(readFile(args[2])), pos)) return 1;
        Corrector corrector(lexicon, confusions, parser);
        if (QFile extra(QFileInfo(args[2]).absolutePath() + u"/associations.bin"_s); extra.open(QIODevice::ReadOnly))
            corrector.loadAssociations(qUncompress(extra.readAll()));
        if (!corrector.load(qUncompress(readFile(args[3])), pos2)) return 1;
        for (const QString &line : QString::fromUtf8(readFile(args[4])).split(u'\n')) {
            if (line.size() <= 8 || hashOf(line.toStdString()) % 40) continue;
            for (Sentence &s : tokenize(line, lexicon)) {
                parser.parse(s);
                for (int i = 0; i < int(s.size()); ++i)
                    if (corrector.eligible(s, i))
                        if (const auto c = corrector.choose(s, i); corrector.accepts(c))
                            out << c.confidence << '\t' << corrector.threshold(c.pattern) << '\t' << QString::fromUtf8(kKinds[corrector.kind(s[size_t(i)].form, c.form)]) << '\t' << (c.pattern >> 8 & 0xffff) << '\t'
                                << s[size_t(i)].text << " -> " << QString::fromUtf8(lexicon.text(c.form).data()) << '\t' << line << '\n';
            }
        }
        out.flush();
        return 0;
    }
    if ((command == u"abimer" || command == u"avis") && args.size() >= 5) {
        // Pour mesurer un autre correcteur à côté du nôtre (outils/fiabilite_grammalecte.py), en JSON par lignes.
        Lexicon lexicon;
        if (!lexicon.load(qUncompress(readFile(args[1])))) return 1;
        const Confusions confusions(lexicon);
        Parser parser(lexicon);
        qsizetype pos = 0, pos2 = 0;
        if (!parser.load(qUncompress(readFile(args[2])), pos)) return 1;
        Corrector corrector(lexicon, confusions, parser);
        if (QFile extra(QFileInfo(args[2]).absolutePath() + u"/associations.bin"_s); extra.open(QIODevice::ReadOnly))
            corrector.loadAssociations(qUncompress(extra.readAll()));
        if (!corrector.load(qUncompress(readFile(args[3])), pos2)) return 1;
        std::mt19937 random(11);
        const double rate = args.value(5, u"0"_s).toDouble();
        for (const QByteArray &line : readFile(args[4]).split('\n')) {
            if (line.isEmpty()) continue;
            QJsonObject o;
            if (command == u"avis") { // {texte, propositions: [[début, longueur, forme]]} -> {avis}
                const QJsonObject in = QJsonDocument::fromJson(line).object();
                std::vector<Corrector::Proposal> list;
                for (const QJsonValue v : in[u"propositions"].toArray()) list.push_back({v[0].toInteger(), v[1].toInt(), v[2].toString()});
                QJsonArray answers, gaps;
                for (const auto &x : corrector.opinions(in[u"texte"].toString(), list)) {
                    answers << x.support;
                    gaps << x.gap;
                }
                o[u"avis"] = answers;
                o[u"distances"] = gaps;
            } else { // une phrase juste -> la même abîmée, puis corrigée par notre moteur
                const QString text = QString::fromUtf8(line);
                if (text.size() <= 8 || (args.contains(u"gardees"_s) && hashOf(line.toStdString()) % 40)) continue; // jamais vues à l'entraînement
                QString noisy = text, ours;
                QJsonArray words;
                auto sentences = tokenize(text, lexicon);
                for (auto s = sentences.rbegin(); s != sentences.rend(); ++s) {
                    Sentence bad = *s;
                    if (rate > 0) corrupt(bad, lexicon, confusions, rate, random);
                    for (size_t i = bad.size(); i-- > 0;)
                        if (bad[i].form != (*s)[i].form) {
                            noisy.replace((*s)[i].start, (*s)[i].text.size(), bad[i].text);
                            words.prepend(QJsonArray{(*s)[i].start, (*s)[i].text, bad[i].text});
                        }
                }
                QJsonArray fixes;
                for (const Finding &f : corrector.check(noisy)) fixes << QJsonArray{f.start, f.length, f.correction};
                o = {{u"juste"_s, text}, {u"texte"_s, noisy}, {u"fautes"_s, words}, {u"corrections"_s, fixes}};
            }
            out << QString::fromUtf8(QJsonDocument(o).toJson(QJsonDocument::Compact)) << '\n';
        }
        out.flush();
        return 0;
    }
    if (command == u"essai" && args.size() >= 5) { // lexique analyseur correcteur texte...
        Lexicon lexicon;
        if (!lexicon.load(qUncompress(readFile(args[1])))) return 1;
        const Confusions confusions(lexicon);
        Parser parser(lexicon);
        qsizetype pos = 0, pos2 = 0;
        if (!parser.load(qUncompress(readFile(args[2])), pos)) return 1;
        Corrector corrector(lexicon, confusions, parser);
        if (QFile extra(QFileInfo(args[2]).absolutePath() + u"/associations.bin"_s); extra.open(QIODevice::ReadOnly))
            corrector.loadAssociations(qUncompress(extra.readAll()));
        if (!corrector.load(qUncompress(readFile(args[3])), pos2)) return 1;
        if (qEnvironmentVariableIsSet("DETAIL"))
            for (const QString &text : args.mid(4))
                for (Sentence &s : tokenize(text, lexicon)) {
                    parser.parse(s);
                    for (int i = 0; i < int(s.size()); ++i) {
                        out << s[size_t(i)].text << " [" << parser.tags()[s[size_t(i)].tag] << ' ' << parser.labels()[s[size_t(i)].label] << "] :";
                        if (corrector.eligible(s, i))
                            for (const auto &[p, f] : corrector.choose(s, i).ranking)
                                if (p > 0.003f) out << ' ' << QString::fromUtf8(lexicon.text(f).data()) << '=' << QString::number(p, 'f', 3);
                        out << Qt::endl;
                        if (corrector.eligible(s, i)) if (const auto r = corrector.choose(s, i); r.confidence > 0.03f)
                            out << "@ " << s[size_t(i)].text << " [" << parser.tags()[s[size_t(i)].tag] << ' ' << parser.labels()[s[size_t(i)].label] << " < " << (s[size_t(i)].head < 0 ? u"-"_s : s[size_t(s[size_t(i)].head)].text) << "] indices " << (r.pattern >> 8 & 0xffff) << " seuil " << corrector.threshold(r.pattern) << " : " << QString::fromUtf8(lexicon.text(r.form).data()) << ' ' << r.confidence << ", écrit " << r.written << Qt::endl;
                        if (s[size_t(i)].text == qEnvironmentVariable("DETAIL")) {
                            const auto r = corrector.choose(s, i);
                            out << "  indices " << (r.pattern >> 8 & 0xffff) << " seuil " << corrector.threshold(r.pattern) << ", unité " << corrector.weights(s, i, r.form).size() << '\n';
                            for (size_t c = 0; c < std::min<size_t>(3, r.ranking.size()); ++c) {
                                out << "  " << QString::fromUtf8(lexicon.text(r.ranking[c].second).data()) << " :";
                                for (float w : corrector.weights(s, i, r.ranking[c].second)) out << ' ' << QString::number(w, 'f', 1);
                                out << Qt::endl;
                            }
                        }
                    }
                }
        for (const QString &text : args.mid(4))
            for (const Finding &f : corrector.check(text))
                out << f.error << " -> " << f.correction << "  " << f.confidence << "  [" << f.category << "] " << f.explanation
                    << "  (" << f.alternatives.join(u", "_s) << ")" << Qt::endl;
        return 0;
    }
    out << "panacee-entraineur lexique SOURCE SORTIE\n"
           "panacee-entraineur flexions LEXIQUE\n"
           "panacee-entraineur analyseur[-en] LEXIQUE SORTIE PASSAGES DEV TRAIN...\n"
           "panacee-entraineur usage[-en] LEXIQUE SORTIE TEXTE...\n"
           "panacee-entraineur correcteur LEXIQUE ANALYSEUR SORTIE FILS TEXTE[:PHRASES]... [=PAIRES]\n"
           "panacee-entraineur seuils LEXIQUE ANALYSEUR CORRECTEUR SORTIE [+]TEXTE...\n"
           "panacee-entraineur analyse[-en] LEXIQUE ANALYSEUR TEXTE" << Qt::endl;
    return 2;
}
