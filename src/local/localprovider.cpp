// SPDX-License-Identifier: GPL-3.0-or-later
#include "localprovider.h"
#include "engine.h"
#include "english.h"
#include "language.h"
#include "localtext.h"
#include "textedit.h"
#include <QElapsedTimer>
#include <algorithm>
#include <QTimer>
#include <QtConcurrentRun>

using namespace Qt::StringLiterals;

static QString missing()
{
    return QObject::tr("Les données du moteur local sont introuvables. "
                       "Réinstallez Panacée, ou installez Grammalecte : sudo apt install python3-grammalecte");
}

static QList<Fusion::Opinion> ownOpinions(const QString &text, const QList<Fusion::Proposal> &proposals)
{
    const auto engine = Moteur::Engine::instance();
    if (!engine)
        return QList<Fusion::Opinion>(proposals.size());
    std::vector<Moteur::Corrector::Proposal> list;
    for (const Fusion::Proposal &p : proposals)
        list.push_back({p.start, p.length, p.form});
    QList<Fusion::Opinion> answers;
    for (const auto &answer : engine->opinions(text, list))
        answers.append({answer.support, answer.gap});
    return answers;
}

LocalProvider::LocalProvider(const QString &grammalectePath, Parts parts) : m_grammalecte(grammalectePath), m_parts(parts) {}

QString LocalProvider::name() const
{
    return m_parts == OwnOnly ? u"maison"_s : m_parts == GrammalecteOnly ? u"grammalecte"_s : u"local"_s;
}

bool LocalProvider::looksEnglish(const QString &text)
{
    return Language::looksEnglish(text);
}

QList<TextEdit::Chunk> LocalProvider::checkChunks(const QString &text, qsizetype target) const
{
    return LocalText::chunks(text, target);
}

void LocalProvider::check(const QString &original, const QString &, CheckCallback done)
{
    const QString flat = LocalText::unwrapped(original);
    const auto passages = LocalText::passages(flat);
    if (passages.isEmpty()) {
        QTimer::singleShot(0, &m_grammalecte, [done] { done({}); });
        return;
    }
    struct Batch {
        CheckResult result;
        QElapsedTimer timer;
        qsizetype pending;
    };
    auto batch = std::make_shared<Batch>();
    batch->timer.start();
    batch->pending = passages.size();
    for (const auto &part : passages) {
        checkPassage(flat.mid(part.start, part.length), part.english, [=](const CheckResult &r) {
            CheckResult &all = batch->result;
            if (all.failure.isEmpty()) all.failure = r.failure;
            if (all.notice.isEmpty()) all.notice = r.notice;
            for (Issue i : r.issues) {
                if (i.start < 0 || i.length < 0 || i.end() > part.length || i.error.contains(u'\uFFFC')) continue;
                i.start += part.start;
                if (QStringView(flat).sliced(i.start, i.length) != i.error) continue;
                const QString before = original.mid(i.start, i.length);
                if (before != i.error && i.correction.count(u' ') == i.error.count(u' ')) {
                    // Remet les coupures de ligne d'origine.
                    qsizetype to = -1;
                    for (qsizetype from = i.error.indexOf(u' '); from >= 0; from = i.error.indexOf(u' ', from + 1)) {
                        to = i.correction.indexOf(u' ', to + 1);
                        i.correction[to] = before[from];
                    }
                }
                i.error = before;
                all.issues << std::move(i);
            }
            if (--batch->pending) return;
            std::sort(all.issues.begin(), all.issues.end(), [](const Issue &a, const Issue &b) { return a.start < b.start; });
            all.elapsedMs = batch->timer.elapsed();
            done(all);
        });
    }
}

void LocalProvider::checkPassage(const QString &text, bool english, CheckCallback done)
{
    if (m_parts == GrammalecteOnly) {
        if (english) {
            QTimer::singleShot(0, &m_grammalecte, [done] {
                CheckResult r;
                r.notice = QObject::tr("Grammalecte traite uniquement le français.");
                done(r);
            });
            return;
        }
        m_grammalecte.check(text, [done](const QList<Alert> &alerts, const QString &failure) {
            CheckResult r;
            r.failure = failure;
            r.issues = Fusion::combine({}, alerts);
            done(r);
        });
        return;
    }
    if (!english && m_parts == Both && !m_grammalecteMissing)
        m_grammalecte.warmUp();
    // Une tâche déjà terminée peut exécuter sa continuation immédiatement.
    // Le contrat du fournisseur exige dans tous les cas une réponse différée.
    QTimer::singleShot(0, &m_grammalecte, [=, this] {
        QtConcurrent::run([text, english] { return ownIssues(text, english); }).then(&m_grammalecte, [=, this](const Own &own) {
            if (!english) return complete(text, own, done);
            CheckResult r;
            r.issues = own.issues;
            if (!own.available)
                r.notice = QObject::tr("Données anglaises introuvables. Réinstallez les données du moteur local.");
            done(r);
        });
    });
}

static QList<Alert> filterAlerts(const QString &text, const QList<Alert> &alerts)
{
    QList<Alert> later = Fusion::arbitrate(text, alerts, ownOpinions);
    if (const auto engine = Moteur::Engine::instance(); engine && !later.isEmpty()) {
        // L'orthographe est l'affaire de notre moteur, qui sait passer les noms propres et les citations.
        later.removeIf([&](const Alert &a) {
            if (a.correction.contains(u'œ'))
                return false;
            const bool capital = !a.error.isEmpty() && a.error[0].isUpper();
            if (a.type.isEmpty()) // « Etat » ; mais ni « Medina », ni « ECHO »
                return !(capital && a.error.mid(1) == a.correction.mid(1) && !(a.error.size() > 1 && a.error.isUpper()) && engine->isCommonWord(a.correction));
            if (!capital || a.error.contains(u' ') || a.error.compare(a.correction, Qt::CaseInsensitive) == 0)
                return false;
            qsizetype before = a.start - 1; // « le rapport Marques » : un nom propre ne s'accorde pas
            while (before >= 0 && (text[before].isSpace() || QStringView(u"«\"“(—–-").contains(text[before])) && text[before] != u'\n') --before;
            return before >= 0 && !QStringView(u".!?…:\n").contains(text[before]);
        });
        for (const auto &[start, end] : engine->correct(text))
            later.removeIf([&](const Alert &a) { return a.start < end && start < a.end(); });
    }
    return later;
}

// Grammalecte passe après notre moteur, sur le texte corrigé.
void LocalProvider::complete(const QString &text, const Own &own, std::function<void(const CheckResult &)> done)
{
    CheckResult result;
    result.issues = own.issues;
    if (m_parts == OwnOnly || m_grammalecteMissing) {
        if (!own.available)
            result.failure = missing();
        return done(result);
    }
    const QString corrected = TextEdit::apply(text, own.issues);
    m_grammalecte.check(corrected, [=, this](const QList<Alert> &alerts, const QString &failure) {
        if (!failure.isEmpty()) {
            m_grammalecteMissing = true;
            CheckResult r = result;
            if (!own.available)
                r.failure = missing();
            return done(r);
        }
        const auto finish = [=, this](const QList<Alert> &prior, bool compared) {
            QtConcurrent::run([=] {
                const auto later = filterAlerts(corrected, alerts);
                if (!compared || later.isEmpty())
                    return Fusion::combine(own.issues, later);
                return Fusion::reconcile(text, own.issues, filterAlerts(text, prior), later, ownOpinions);
            }).then(&m_grammalecte, [=](const QList<Issue> &issues) {
                CheckResult r = result;
                r.issues = issues;
                done(r);
            });
        };
        if (Fusion::needsOriginal(own.issues, alerts)) {
            m_grammalecte.check(text, [finish](const QList<Alert> &prior, const QString &error) {
                finish(prior, error.isEmpty());
            });
        } else {
            finish({}, false);
        }
    });
}

LocalProvider::Own LocalProvider::ownIssues(const QString &text, bool english)
{
    Own own;
    const auto run = [&](const auto &engine) {
        if (!engine) return;
        own.available = true;
        for (const Moteur::Finding &f : engine->check(text))
            own.issues << Issue{f.start, f.length, f.error, f.correction, f.category, f.explanation, f.alternatives};
    };
    if (english) run(Moteur::English::instance());
    else run(Moteur::Engine::instance());
    return own;
}

void LocalProvider::rewrite(const QString &, const QString &, RewriteCallback done)
{
    done({QObject::tr("La reformulation demande l'IA."), {}, {}});
}
