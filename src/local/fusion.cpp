// SPDX-License-Identifier: GPL-3.0-or-later
#include "fusion.h"
#include <QFile>
#include <QHash>
#include <QRegularExpression>
#include <QSet>
#include <algorithm>
#include <utility>

using namespace Qt::StringLiterals;

static void initReliability() { Q_INIT_RESOURCE(fiabilite); }

namespace {

// « g3__gn_leur_1m__b2_a1_1 » : seule la partie qui nomme la règle compte.
QString baseRule(const QString &rule) { return rule.section(u"__b"_s, 0, 0); }

// Seuils calculés par outils/local/fiabilite.py. En cas de manque
// d'exemples, repli sur la famille puis sur le seuil général.
float threshold(const Alert &alert, int gap)
{
    static const auto thresholds = [] {
        initReliability();
        QHash<QString, float> result;
        QFile file(u":/local/fiabilite.tsv"_s);
        if (file.open(QIODevice::ReadOnly)) {
            while (!file.atEnd()) {
                const auto fields = QString::fromUtf8(file.readLine()).trimmed().split(u'\t');
                if (fields.size() == 6)
                    result.insert(fields[0] + u'/' + fields[1] + u'/' + fields[2], fields[5].toFloat());
            }
        }
        return result;
    }();
    const QString distance = gap < 0 ? u"?"_s : gap < 2 ? u"0-1"_s : gap < 5 ? u"2-4"_s : u"5+"_s;
    const QString family = alert.type + u'/';
    return thresholds.value(family + baseRule(alert.rule) + u'/' + distance,
        thresholds.value(family + u"*/"_s + distance, thresholds.value(family + u"*/*"_s, 0.1f)));
}

bool isAcronym(QStringView w)
{
    return w.size() > 1 && std::all_of(w.begin(), w.end(), [](QChar c) { return !c.isLower(); })
        && std::any_of(w.begin(), w.end(), [](QChar c) { return c.isLetter(); });
}

// Sans accents ni majuscules.
QString bare(const QString &w)
{
    QString out;
    for (QChar c : w.normalized(QString::NormalizationForm_D))
        if (c.category() != QChar::Mark_NonSpacing)
            out += c.toLower();
    return out;
}

int distance(const QString &a, const QString &b)
{
    QList<int> row(b.size() + 1);
    for (int j = 0; j <= b.size(); ++j) row[j] = j;
    for (int i = 1; i <= a.size(); ++i) {
        int diagonal = std::exchange(row[0], i);
        for (int j = 1; j <= b.size(); ++j)
            diagonal = std::exchange(row[j], std::min({row[j] + 1, row[j - 1] + 1, diagonal + (a[i - 1] != b[j - 1])}));
    }
    return row.last();
}

QString wordFrom(const QString &text, qsizetype i)
{
    while (i < text.size() && text[i].isSpace()) ++i;
    const qsizetype start = i;
    while (i < text.size() && text[i].isLetterOrNumber()) ++i;
    return text.mid(start, i - start);
}

QString wordBefore(const QString &text, qsizetype i)
{
    while (i > 0 && text[i - 1].isSpace()) --i;
    const qsizetype end = i;
    while (i > 0 && text[i - 1].isLetter()) --i;
    return text.mid(i, end - i).toLower();
}

} // namespace

bool Fusion::isNoise(const QString &text, const Alert &a)
{
    if (a.type.isEmpty()) // « Jackson » -> « Jacks on » : un nom propre ne se remplace pas, sauf un accent oublié
        return !a.error.isEmpty() && a.error[0].isUpper()
            && (bare(a.correction) != bare(a.error) || a.correction.compare(a.error, Qt::CaseInsensitive) == 0);
    static const QSet<QString> mute = {
        // Affaire de goût
        u"g0__virg_virgules_manquantes"_s, u"g0__virg_fin_dialogue"_s, u"g2__maj_code"_s, u"g2__maj_Dieu"_s, u"g2__maj_Nord_Sud_Est_Ouest"_s,
        u"g2__tu_substantifs"_s, u"g2__tu_préfixe_ex"_s,
        // Le plus souvent à tort
        u"g2__conf_dès_des_dés"_s, u"g2__conf_davantage_d_avantages"_s, u"g2__conf_différent_différend"_s, u"g2__conf_incohérences_globales"_s,
        u"g2__conf_il_non_verbe"_s, u"g2__conf_la_là"_s, u"g2__eleu_élisions_superflues"_s, u"gv2__conj_que_où_comment_verbe_sujet_sing"_s};
    const QString rule = baseRule(a.rule);
    if (mute.contains(rule) || a.correction == a.error)
        return true; // sans remède, une alerte de grammaire n'aide pas
    if (rule == u"g2__maj_gentilés" && !a.correction.isEmpty() && a.correction[0].isUpper()) {
        // « Les Français », mais « parler le français ».
        static const QSet<QString> plural = {u"les"_s, u"des"_s, u"aux"_s, u"ces"_s, u"mes"_s, u"nos"_s, u"vos"_s, u"leurs"_s,
                                             u"quelques"_s, u"plusieurs"_s, u"certains"_s, u"certaines"_s, u"deux"_s};
        return !plural.contains(wordBefore(text, a.start));
    }
    if (rule == u"doublon")
        return !a.error.isEmpty() && a.error[0].isUpper(); // « Mme Dührkop Dührkop »
    if (a.type != u"maj" && a.type != u"tu" && a.type != u"virg")
        return isAcronym(a.error) || (a.type == u"gn" && isAcronym(wordFrom(text, a.end())));
    return false;
}

QList<Alert> Fusion::arbitrate(const QString &text, const QList<Alert> &alerts, const Opinions &opinions)
{
    QList<Alert> kept;
    QList<Proposal> proposals;
    for (const Alert &a : alerts)
        if (!isNoise(text, a)) {
            kept << a;
            if (!a.type.isEmpty())
                for (const QString &form : QStringList{a.correction} + a.alternatives)
                    proposals << Proposal{a.start, int(a.length), form};
        }
    const QList<Opinion> answers = opinions && !proposals.isEmpty() ? opinions(text, proposals) : QList<Opinion>(proposals.size());

    struct Judged { Alert alert; float opinion; };
    QList<Judged> out;
    qsizetype next = 0;
    for (Alert &a : kept) {
        float best = -1;
        if (a.type.isEmpty() && distance(bare(a.error), bare(a.correction)) > (a.error.size() < 6 ? 1 : 2)) {
            a.alternatives.prepend(a.correction); // trop loin : on signale le mot sans le remplacer d'office
            a.correction = a.error;
        }
        if (!a.type.isEmpty()) {
            QStringList forms = QStringList{a.correction} + a.alternatives;
            qsizetype chosen = 0;
            int gap = -1;
            for (qsizetype i = 0; i < forms.size(); ++i, ++next)
                if (next < answers.size() && answers[next].support > best) {
                    best = answers[next].support;
                    gap = answers[next].gap;
                    chosen = i;
                }
            if (best >= 0 && best < threshold(a, gap))
                continue;
            a.correction = forms.takeAt(chosen);
            a.alternatives = forms;
            // Les deux moitiés d'un même désaccord : corriger l'une suffit.
            static const QSet<QString> agreements = {u"gn"_s, u"conj"_s, u"ppas"_s, u"conf"_s};
            const auto twin = std::find_if(out.begin(), out.end(), [&](const Judged &o) {
                const qsizetype from = std::min(o.alert.start, a.start), size = std::abs(o.alert.start - a.start);
                static const QRegularExpression boundary(u"[.!?;…\n]"_s);
                return agreements.contains(a.type) && o.alert.line == a.line && baseRule(o.alert.rule) == baseRule(a.rule)
                    && size < 60 && !text.mid(from, size).contains(boundary);
            });
            if (twin != out.end()) {
                if (best > twin->opinion)
                    *twin = {a, best};
                continue;
            }
        }
        out << Judged{a, best};
    }
    QList<Alert> result;
    for (const Judged &j : out)
        result << j.alert;
    return result;
}

QList<Issue> Fusion::combine(const QList<Issue> &own, const QList<Alert> &later)
{
    QList<Issue> out = own;
    std::sort(out.begin(), out.end(), [](const Issue &l, const Issue &r) { return l.start < r.start; });
    const QList<Issue> fixed = out;
    QList<Issue> added;
    for (const Alert &a : later) {
        qsizetype shift = 0;
        bool free = true;
        for (const Issue &o : fixed) {
            const qsizetype start = o.start + shift, end = start + o.correction.size();
            if (start >= a.end())
                break;
            if (end > a.start) {
                free = false; // déjà traité par notre moteur
                break;
            }
            shift += o.correction.size() - o.length;
        }
        Issue i = a;
        i.start -= shift;
        if (free && std::none_of(added.begin(), added.end(), [&](const Issue &o) { return i.start < o.end() && o.start < i.end(); }))
            added << i;
    }
    out += added;
    std::sort(out.begin(), out.end(), [](const Issue &l, const Issue &r) { return l.start < r.start; });
    return out;
}

bool Fusion::needsOriginal(const QList<Issue> &own, const QList<Alert> &later)
{
    qsizetype shift = 0;
    for (const Issue &change : own) {
        if (change.error == change.correction) continue;
        const qsizetype start = change.start + shift, end = start + change.correction.size();
        for (const Alert &a : later)
            if (!a.type.isEmpty() && a.error != a.correction && a.start <= end + 32 && a.end() >= start - 32)
                return true;
        shift += change.correction.size() - change.length;
    }
    return false;
}

QList<Issue> Fusion::reconcile(const QString &text, const QList<Issue> &own, const QList<Alert> &before,
                               const QList<Alert> &later, const Opinions &opinions)
{
    // Tout le raisonnement qui suit porte sur le texte initial. Le décalage
    // d'une correction écartée ensuite est déjà pris en compte par combine.
    QList<Issue> result = combine(own, later);
    QSet<qsizetype> excluded;
    QList<Proposal> toCheck;
    QList<qsizetype> indexes;
    for (qsizetype i = 0; i < result.size(); ++i) {
        Issue &a = result[i];
        const auto first = std::find_if(before.begin(), before.end(), [&](const Alert &b) {
            return b.start == a.start && b.length == a.length;
        });
        if (first != before.end()) {
            for (const auto &form : QStringList{first->correction} + first->alternatives)
                if (form != a.error && form != a.correction && !a.alternatives.contains(form))
                    a.alternatives << form;
            continue;
        }
        if (std::any_of(own.begin(), own.end(), [&](const Issue &o) { return o.start == a.start; }))
            continue;
        for (const Issue &o : own) {
            if (o.error == o.correction || o.end() > a.start || a.start - o.end() > 12) continue;
            const QString between = text.mid(o.end(), a.start - o.end()).trimmed();
            if (!between.isEmpty() && between != u"pas" && between != u"déjà" && between != u"bien") continue;
            const bool confirmed = std::any_of(before.begin(), before.end(), [&](const Alert &b) {
                return b.start == o.start && b.length == o.length && (b.correction == o.correction || b.alternatives.contains(o.correction));
            });
            if (confirmed) continue;
            // Une relecture de « a montré » transformé en « à montré »
            // peut inventer une deuxième faute et produire « à montrer ».
            const auto from = o.error.toLower(), to = o.correction.toLower();
            if ((from == u"a" && to == u"à" && a.correction.endsWith(u"er"))
                || (from == u"à" && to == u"a" && a.error.endsWith(u"er"))) {
                excluded << o.start << a.start;
            } else if (o.category == a.category && (a.category == u"accord" || a.category == u"conjugaison")) {
                // Une correction orthographique peut simplement avoir
                // dévoilé une faute de grammaire indépendante.
                toCheck << Proposal{a.start, int(a.length), a.correction};
                indexes << i;
            }
            break;
        }
    }
    if (!toCheck.isEmpty() && opinions) {
        const auto votes = opinions(text, toCheck);
        for (qsizetype i = 0; i < std::min(votes.size(), indexes.size()); ++i)
            if (votes[i].support >= 0 && votes[i].support < 0.1f)
                excluded << result[indexes[i]].start;
    }
    result.removeIf([&](const Issue &i) { return excluded.contains(i.start); });
    return result;
}
