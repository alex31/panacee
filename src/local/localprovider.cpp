// SPDX-License-Identifier: GPL-3.0-or-later
#include "localprovider.h"
#include "engine.h"
#include "textedit.h"
#include <QElapsedTimer>
#include <QRegularExpression>
#include <QSet>
#include <QTimer>
#include <QtConcurrentRun>

using namespace Qt::StringLiterals;

static QString missing()
{
    return QObject::tr("Les données du moteur local sont introuvables. "
                       "Réinstallez Panacée, ou installez Grammalecte : sudo apt install python3-grammalecte");
}

static QList<float> ownOpinions(const QString &text, const QList<Fusion::Proposal> &proposals)
{
    const auto engine = Moteur::Engine::instance();
    if (!engine)
        return QList<float>(proposals.size(), -1);
    std::vector<Moteur::Corrector::Proposal> list;
    for (const Fusion::Proposal &p : proposals)
        list.push_back({p.start, p.length, p.form});
    const std::vector<float> answers = engine->opinions(text, list);
    return QList<float>(answers.begin(), answers.end());
}

LocalProvider::LocalProvider(const QString &grammalectePath, Parts parts) : m_grammalecte(grammalectePath), m_parts(parts) {}

QString LocalProvider::name() const { return u"local"_s; }

bool LocalProvider::looksEnglish(const QString &text)
{
    static const QSet<QString> english = {u"the"_s, u"and"_s, u"of"_s, u"to"_s, u"is"_s, u"are"_s, u"was"_s,
        u"were"_s, u"with"_s, u"for"_s, u"that"_s, u"this"_s, u"you"_s, u"we"_s, u"he"_s, u"she"_s, u"they"_s,
        u"have"_s, u"has"_s, u"not"_s, u"it"_s, u"my"_s, u"your"_s, u"i"_s, u"will"_s, u"would"_s, u"from"_s};
    static const QSet<QString> french = {u"le"_s, u"la"_s, u"les"_s, u"un"_s, u"une"_s, u"des"_s, u"du"_s,
        u"de"_s, u"et"_s, u"est"_s, u"sont"_s, u"je"_s, u"tu"_s, u"il"_s, u"elle"_s, u"nous"_s, u"vous"_s,
        u"que"_s, u"qui"_s, u"pas"_s, u"ne"_s, u"en"_s, u"dans"_s, u"pour"_s, u"ce"_s, u"au"_s, u"sur"_s, u"à"_s};
    static const QRegularExpression word(u"\\p{L}+"_s);
    int en = 0, fr = 0;
    for (auto it = word.globalMatch(text.toLower()); it.hasNext();) {
        const QString w = it.next().captured();
        en += english.contains(w);
        fr += french.contains(w);
    }
    return en > fr + 1;
}

void LocalProvider::check(const QString &text, const QString &, CheckCallback done)
{
    CheckResult result;
    if (looksEnglish(text)) {
        result.notice = QObject::tr("La correction locale ne traite que le français.");
        // Toujours différé, comme les autres moteurs : l'appelant n'est pas encore prêt.
        QTimer::singleShot(0, &m_grammalecte, [=] { done(result); });
        return;
    }
    QElapsedTimer timer;
    timer.start();
    const auto ended = [=](CheckResult r) {
        r.elapsedMs = timer.elapsed();
        done(r);
    };
    if (m_parts == GrammalecteOnly)
        return m_grammalecte.check(text, [=](const QList<Alert> &alerts, const QString &failure) {
            CheckResult r;
            r.failure = failure;
            r.issues = Fusion::combine({}, alerts);
            ended(r);
        });
    if (m_parts == Both && !m_grammalecteMissing)
        m_grammalecte.warmUp();
    QtConcurrent::run([text] { return ownIssues(text); }).then(&m_grammalecte, [=, this](const Own &own) { complete(text, own, ended); });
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
        QtConcurrent::run([=] {
            QList<Alert> later = Fusion::arbitrate(corrected, alerts, ownOpinions);
            if (const auto engine = Moteur::Engine::instance(); engine && !later.isEmpty()) {
                // L'orthographe est l'affaire de notre moteur, qui sait passer les noms propres et les citations.
                later.removeIf([&](const Alert &a) {
                    if (a.correction.contains(u'œ'))
                        return false;
                    const bool capital = a.error[0].isUpper();
                    if (a.type.isEmpty()) // « Etat » ; mais ni « Medina », ni « ECHO »
                        return !(capital && a.error.mid(1) == a.correction.mid(1) && !(a.error.size() > 1 && a.error.isUpper()) && engine->isCommonWord(a.correction));
                    if (!capital || a.error.contains(u' ') || a.error.compare(a.correction, Qt::CaseInsensitive) == 0)
                        return false;
                    qsizetype before = a.start - 1; // « le rapport Marques » : un nom propre ne s'accorde pas
                    while (before >= 0 && (corrected[before].isSpace() || QStringView(u"«\"“(—–-").contains(corrected[before])) && corrected[before] != u'\n') --before;
                    return before >= 0 && !QStringView(u".!?…:\n").contains(corrected[before]);
                });
                for (const auto &[start, end] : engine->correct(corrected))
                    later.removeIf([&](const Alert &a) { return a.start < end && start < a.end(); });
            }
            return Fusion::combine(own.issues, later);
        })
            .then(&m_grammalecte, [=](const QList<Issue> &issues) {
                CheckResult r;
                r.issues = issues;
                done(r);
            });
    });
}

LocalProvider::Own LocalProvider::ownIssues(const QString &text)
{
    Own own;
    const auto engine = Moteur::Engine::instance();
    own.available = engine != nullptr;
    if (engine)
        for (const Moteur::Finding &f : engine->check(text))
            own.issues << Issue{f.start, f.length, f.error, f.correction, f.category, f.explanation, f.alternatives};
    return own;
}

void LocalProvider::rewrite(const QString &, const QString &, RewriteCallback done)
{
    done({QObject::tr("La reformulation demande l'IA."), {}, {}});
}
