// SPDX-License-Identifier: GPL-3.0-or-later
#include "grammalecte.h"
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTimer>

using namespace Qt::StringLiterals;

namespace {

// Une requête JSON par ligne, une réponse JSON par ligne. Les positions sont
// rendues en unités UTF-16, celles de Qt.
const QString kService = uR"PY(
import sys, json
if len(sys.argv) > 1 and sys.argv[1]:
    sys.path.insert(0, sys.argv[1])
try:
    import grammalecte
except ImportError:
    print(json.dumps({"absent": True}), flush=True)
    sys.exit(3)
gc = grammalecte.GrammarChecker("fr")
off = ("typo", "apos", "eepi", "esp", "tab", "nbsp", "minis", "poncfin", "num", "unit", "nf", "liga",
       "mapos", "chim", "ocr", "bs", "pleo", "neg", "redon1", "redon2", "mc", "idrule")
gc.gce.setOptions({o: False for o in off})
for ligne in sys.stdin.buffer:
    demande = json.loads(ligne)
    fautes, base = [], 0
    for par in demande["texte"].split("\n"):
        grammaire, orthographe = gc.getParagraphErrors(par, bSpellSugg=True)
        large = any(ord(c) > 0xFFFF for c in par)
        u16 = (lambda i: len(par[:i].encode("utf-16-le")) // 2) if large else (lambda i: i)
        for e in list(grammaire) + list(orthographe):
            d, f = u16(e["nStart"]), u16(e["nEnd"])
            fautes.append({"debut": base + d, "longueur": f - d, "type": e["sType"], "regle": e.get("sRuleId", ""), "ligne": e.get("sLineId", ""),
                           "message": e.get("sMessage", ""), "suggestions": list(e.get("aSuggestions") or [])})
        base += u16(len(par)) + 1
    print(json.dumps({"id": demande["id"], "fautes": fautes}), flush=True)
)PY"_s;

QString categoryOf(const QString &type)
{
    if (type == u"gn" || type == u"ppas") return u"accord"_s;
    if (type == u"conj" || type == u"infi" || type == u"imp" || type == u"inte" || type == u"vmode")
        return u"conjugaison"_s;
    if (type == u"loc" || type == u"eleu") return u"syntaxe"_s;
    if (type == u"virg" || type == u"maj" || type == u"tu") return u"typographie"_s;
    if (type == u"date") return u"sens"_s;
    return u"orthographe"_s;
}

} // namespace

Grammalecte::Grammalecte(const QString &path, QObject *parent) : QObject(parent), m_path(path)
{
    m_process.setProcessChannelMode(QProcess::SeparateChannels);
    m_process.setStandardErrorFile(QProcess::nullDevice());
    connect(&m_process, &QProcess::readyReadStandardOutput, this, &Grammalecte::readAnswers);
    connect(&m_process, &QProcess::errorOccurred, this, [this](QProcess::ProcessError e) {
        if (e == QProcess::FailedToStart)
            failAll(tr("Python 3 est introuvable."));
    });
    connect(&m_process, &QProcess::finished, this, [this] {
        readAnswers();
        failAll(tr("Grammalecte s'est arrêté."));
    });
}

Grammalecte::~Grammalecte()
{
    m_process.disconnect(this);
    m_pending.clear();
    m_process.closeWriteChannel();
    if (m_process.state() != QProcess::NotRunning && !m_process.waitForFinished(500)) {
        m_process.kill();
        m_process.waitForFinished(500);
    }
}

void Grammalecte::warmUp()
{
    if (m_process.state() == QProcess::NotRunning)
        m_process.start(u"python3"_s, {u"-I"_s, u"-c"_s, kService, m_path});
}

void Grammalecte::check(const QString &text, Callback done)
{
    const int id = m_nextId++;
    m_pending.insert(id, {text, std::move(done)});
    warmUp();
    m_process.write(QJsonDocument(QJsonObject{{u"id"_s, id}, {u"texte"_s, text}}).toJson(QJsonDocument::Compact) + '\n');
}

void Grammalecte::failAll(const QString &why)
{
    const auto pending = std::exchange(m_pending, {});
    for (const auto &[text, done] : pending)
        done({}, why);
}

void Grammalecte::readAnswers()
{
    while (m_process.canReadLine()) {
        const QJsonObject answer = QJsonDocument::fromJson(m_process.readLine()).object();
        if (answer[u"absent"].toBool())
            return failAll(tr("Grammalecte n'est pas installé."));
        const auto [text, done] = m_pending.take(answer[u"id"].toInt());
        if (!done)
            continue;
        QList<Alert> alerts;
        for (const QJsonValue v : answer[u"fautes"].toArray()) {
            Alert i;
            i.start = v[u"debut"].toInteger();
            i.length = v[u"longueur"].toInteger();
            i.error = text.mid(i.start, i.length);
            i.type = v[u"type"].toString();
            if (i.type == u"WORD")
                i.type.clear();
            i.rule = v[u"regle"].toString();
            i.line = v[u"ligne"].toString();
            i.category = categoryOf(i.type);
            i.explanation = v[u"message"].toString();
            if (i.explanation.isEmpty())
                i.explanation = tr("Mot absent du dictionnaire.");
            for (const QJsonValue s : v[u"suggestions"].toArray())
                i.alternatives << s.toString().replace(QChar(0x2019), u'\'');
            i.alternatives.removeAll(i.error);
            // Sans suggestion, on signale sans rien remplacer.
            i.correction = i.alternatives.isEmpty() ? i.error : i.alternatives.takeFirst();
            alerts << i;
        }
        done(alerts, {});
    }
}
