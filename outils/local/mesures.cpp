// SPDX-License-Identifier: GPL-3.0-or-later
// Se compile aussi contre la révision de référence. Aucun texte n'est imprimé.
#include "checksession.h"
#include "corpus.h"
#include "localprovider.h"
#include <QCoreApplication>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QFileInfo>
#include <QMap>
#include <QTextStream>
#include <QTimer>
#include <algorithm>
#include <memory>

namespace {
CheckResult check(const std::shared_ptr<Provider> &provider, const QString &text, bool session)
{
    CheckResult result;
    CheckSession window;
    QEventLoop loop;
    if (session) {
        QObject::connect(&window, &CheckSession::chunkChecked, [&](int index, const CheckResult &chunk) {
            if (!chunk.notice.isEmpty())
                result.notice = chunk.notice;
            for (Issue item : chunk.issues) {
                item.start += window.chunks().at(index).start;
                result.issues.append(item);
            }
        });
        QObject::connect(&window, &CheckSession::finished, [&](const QString &failure, double) {
            result.failure = failure;
            loop.quit();
        });
        QTimer::singleShot(0, &loop, [&] { window.check(provider, text); });
    } else {
        QTimer::singleShot(0, &loop, [&] {
            provider->check(text, {}, [&](const CheckResult &r) {
                result = r;
                loop.quit();
            });
        });
    }
    loop.exec();
    std::sort(result.issues.begin(), result.issues.end(), [](const Issue &a, const Issue &b) { return a.start < b.start; });
    return result;
}

struct Stats {
    int clean = 0, alerted = 0, unchanged = 0, notices = 0;
    Score score;
    QList<qint64> times;
    void add(const TestCase &item, const CheckResult &result, qint64 us)
    {
        if (item.expected.empty()) {
            ++clean;
            if (!result.issues.empty()) ++alerted;
        }
        for (const Issue &i : result.issues)
            if (i.error == i.correction) ++unchanged;
        notices += !result.notice.isEmpty();
        score += Corpus::score(item, result.issues);
        score.details.clear();
        times << us;
    }
};
}

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    QTextStream out(stdout);
    const auto args = app.arguments();
    const QString mode = args.value(1);
    if (argc < 3 || (mode != u"maison" && mode != u"local" && mode != u"grammalecte")) return 3;
    const auto parts = mode == "maison" ? LocalProvider::OwnOnly
                     : mode == "grammalecte" ? LocalProvider::GrammalecteOnly : LocalProvider::Both;
    const auto provider = std::make_shared<LocalProvider>(QString(), parts);
    if (!check(provider, QStringLiteral("Les enfants jouent dehors."), false).ok()) return 2;
    if (mode != "grammalecte" && !check(provider, QStringLiteral("The children are playing."), false).ok()) return 2;
    out << "jeu\tfamille\tphrases\tfautes\tjustes\terronees\tmanquees\tautres_modifications\ttemoins\ttemoins_signales\tsans_remplacement\tavis\tmediane_us\tp95_us" << Qt::endl;
    for (const QString &file : args.mid(2)) {
        QString error;
        const auto entries = Corpus::load(file, &error);
        if (!error.isEmpty() || entries.empty()) return 1;
        const QString key = QFileInfo(file).baseName();
        QMap<QString, Stats> stats;
        for (const TestCase &c : entries) {
            QElapsedTimer timer;
            timer.start();
            const auto r = check(provider, c.text, key == "decoupage");
            const auto us = timer.nsecsElapsed() / 1000;
            if (!r.ok()) return 2;
            qsizetype end = 0;
            for (const Issue &i : r.issues) {
                if (i.start < end || i.end() > c.text.size() || c.text.mid(i.start, i.length) != i.error) return 4;
                end = i.end();
            }
            stats["TOTAL"].add(c, r, us);
            if (key.startsWith("complexes_") || key.startsWith("validation_") || key.startsWith("patrons_") || key == "decoupage")
                stats[c.theme].add(c, r, us);
        }
        for (auto it = stats.begin(); it != stats.end(); ++it) {
            Stats &g = it.value();
            const auto &s = g.score;
            std::sort(g.times.begin(), g.times.end());
            const auto n = g.times.size();
            out << key << '\t' << it.key() << '\t' << n << '\t' << s.expected << '\t' << s.corrected << '\t' << s.detected
                << '\t' << s.missed() << '\t' << s.falseAlarms << '\t' << g.clean << '\t' << g.alerted << '\t'
                << g.unchanged << '\t' << g.notices << '\t' << g.times[n / 2] << '\t' << g.times[n * 95 / 100] << Qt::endl;
        }
    }
}
