// SPDX-License-Identifier: GPL-3.0-or-later
#include "corpus.h"
#include "textedit.h"
#include <QFile>
#include <QSet>
#include <algorithm>

using namespace Qt::StringLiterals;

Score &Score::operator+=(const Score &o)
{
    expected += o.expected; corrected += o.corrected;
    detected += o.detected; falseAlarms += o.falseAlarms;
    details += o.details;
    return *this;
}

bool Corpus::parseLine(const QString &line, TestCase *out, QString *error)
{
    const QStringList fields = line.split(u'\t');
    if (fields.size() != 3) {
        *error = u"3 champs séparés par des tabulations attendus : "_s + line;
        return false;
    }
    *out = {fields[0], fields[1], {}, {}};
    const QString &src = fields[2];
    qsizetype pos = 0;
    for (;;) {
        const qsizetype open = src.indexOf(u'{', pos);
        if (open < 0)
            break;
        const qsizetype arrow = src.indexOf(u"=>"_s, open), close = src.indexOf(u'}', open);
        if (arrow < 0 || close < arrow || arrow == open + 1) {
            *error = u"balisage invalide : "_s + line;
            return false;
        }
        out->text += src.mid(pos, open - pos);
        const QString wrong = src.mid(open + 1, arrow - open - 1);
        out->expected.append({out->text.size(), wrong.size(),
                              src.mid(arrow + 2, close - arrow - 2).split(u'|')});
        out->text += wrong;
        pos = close + 1;
    }
    out->text += src.mid(pos);
    return true;
}

QList<TestCase> Corpus::load(const QString &path, QString *error)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        *error = path + u" : "_s + file.errorString();
        return {};
    }
    QList<TestCase> cases;
    QSet<QString> ids;
    const QStringList lines = QString::fromUtf8(file.readAll()).split(u'\n');
    for (const QString &line : lines) {
        if (line.trimmed().isEmpty() || line.startsWith(u'#'))
            continue;
        TestCase test;
        if (!parseLine(line, &test, error))
            return {};
        if (ids.contains(test.id)) {
            *error = u"identifiant en double : "_s + test.id;
            return {};
        }
        ids << test.id;
        cases << test;
    }
    return cases;
}

Score Corpus::score(const TestCase &test, const QList<Issue> &issues)
{
    QList<Issue> atoms;
    for (const Issue &i : issues)
        atoms += TextEdit::atomize(i);

    Score s;
    s.expected = int(test.expected.size());
    QSet<qsizetype> usedAtoms;
    for (const auto &want : test.expected) {
        const qsizetype wantEnd = want.start + want.length;
        QList<Issue> touching;
        qsizetype from = want.start, to = wantEnd;
        for (qsizetype k = 0; k < atoms.size(); ++k) {
            const Issue &a = atoms[k];
            // Une insertion compte si seuls des espaces la séparent de la faute.
            const auto adjacent = [&](qsizetype l, qsizetype r) {
                return QStringView(test.text).mid(l, r - l).trimmed().isEmpty();
            };
            const bool touches = a.length == 0 ? (a.start >= want.start || adjacent(a.start, want.start))
                                                     && (a.start <= wantEnd || adjacent(wantEnd, a.start))
                                               : a.start < wantEnd && want.start < a.end();
            if (!touches)
                continue;
            usedAtoms << k;
            touching << a;
            from = std::min(from, a.start);
            to = std::max(to, a.end());
        }
        const QString wrong = test.text.mid(want.start, want.length);
        if (touching.isEmpty()) {
            s.details << u"%1 manquée : « %2 » → « %3 »"_s.arg(test.id, wrong, want.accepted.first());
            continue;
        }
        const QString actual = TextEdit::apply(test.text, touching, from, to);
        const bool good = std::any_of(want.accepted.begin(), want.accepted.end(), [&](const QString &w) {
            return actual == test.text.mid(from, want.start - from) + w
                                 + test.text.mid(wantEnd, to - wantEnd);
        });
        if (good) {
            ++s.corrected;
        } else {
            ++s.detected;
            s.details << u"%1 mal corrigée : « %2 » → « %3 », attendu « %4 »"_s
                             .arg(test.id, test.text.mid(from, to - from), actual,
                                  want.accepted.join(u" / "_s));
        }
    }
    for (qsizetype k = 0; k < atoms.size(); ++k) {
        if (usedAtoms.contains(k))
            continue;
        ++s.falseAlarms;
        s.details << u"%1 fausse alerte : « %2 » → « %3 »"_s.arg(test.id, atoms[k].error,
                                                                atoms[k].correction);
    }
    return s;
}
