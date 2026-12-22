// SPDX-License-Identifier: GPL-3.0-or-later
#include "engine.h"
#include <QCoreApplication>
#include <QFile>
#include <QStandardPaths>
#include <algorithm>
#include <mutex>

using namespace Qt::StringLiterals;

namespace Moteur {

QString Engine::dataDirectory()
{
    const QString app = QCoreApplication::applicationDirPath();
    QStringList places = {app + u"/moteur"_s, app + u"/../share/panacee/moteur"_s};
    for (const QString &d : QStandardPaths::standardLocations(QStandardPaths::GenericDataLocation))
        places << d + u"/panacee/moteur"_s;
    for (const QString &p : places)
        if (QFile::exists(p + u"/lexique.bin"_s))
            return p;
    return {};
}

bool Engine::read(const QString &directory)
{
    const auto data = [&](const QString &name) {
        QFile f(directory + u'/' + name);
        return f.open(QIODevice::ReadOnly) ? qUncompress(f.readAll()) : QByteArray();
    };
    qsizetype a = 0, b = 0;
    if (!m_lexicon.load(data(u"lexique.bin"_s)) || !m_lexicon.size() || !m_parser.load(data(u"analyseur.bin"_s), a))
        return false;
    m_confusions = std::make_unique<Confusions>(m_lexicon);
    m_corrector = std::make_unique<Corrector>(m_lexicon, *m_confusions, m_parser);
    QFile added(directory + u"/mots_ajoutes.txt"_s);
    m_words.load(data(u"mots.bin"_s), added.open(QIODevice::ReadOnly) ? QString::fromUtf8(added.readAll()) : QString());
    m_corrector->setKnownWords(&m_words);
    if (QFile f(directory + u"/regles.txt"_s); f.open(QIODevice::ReadOnly))
        if (QString error; !m_rules.load(QString::fromUtf8(f.readAll()), &error))
            qWarning("%s", qPrintable(error));
    return m_corrector->load(data(u"correcteur.bin"_s), b);
}

bool Engine::isCommonWord(const QString &word) const
{
    const int f = m_lexicon.find(word.toLower().toStdString());
    return f >= 0 && std::any_of(m_lexicon.begin(f), m_lexicon.end(f), [](const Analysis &a) { return a.pos != Name; });
}

std::vector<Finding> Engine::check(const QString &text) const
{
    std::vector<Finding> found = m_rules.check(text);
    const auto rest = [&](const QString &t) { // ce que voit le correcteur, hors des tournures justes
        std::vector<Finding> list = m_corrector->check(t);
        if (!list.empty())
            for (const auto &[start, end] : m_rules.correct(t))
                std::erase_if(list, [&](const Finding &f) { return f.start < end && start < f.start + f.length; });
        return list;
    };
    if (found.empty())
        return rest(text);
    QString repaired;
    struct Piece { int start, end, shift; }; // endroit réparé, et décalage de ce qui le suit
    std::vector<Piece> pieces;
    int done = 0;
    for (const Finding &f : found) {
        repaired += QStringView(text).mid(done, f.start - done);
        const int start = int(repaired.size());
        repaired += f.correction;
        done = f.start + f.length;
        pieces.push_back({start, int(repaired.size()), done - int(repaired.size())});
    }
    repaired += QStringView(text).mid(done);
    for (Finding &f : rest(repaired)) {
        int shift = 0;
        bool touches = false;
        for (const Piece &p : pieces) {
            touches |= f.start < p.end && p.start < f.start + f.length;
            if (f.start >= p.end) shift = p.shift;
        }
        if (touches)
            continue; // la règle a le dernier mot
        f.start += shift;
        found.push_back(std::move(f));
    }
    std::sort(found.begin(), found.end(), [](const Finding &a, const Finding &b) { return a.start < b.start; });
    return found;
}

std::shared_ptr<const Engine> Engine::load(const QString &directory)
{
    std::shared_ptr<Engine> e(new Engine);
    return !directory.isEmpty() && e->read(directory) ? e : nullptr;
}

std::shared_ptr<const Engine> Engine::instance()
{
    static std::mutex mutex;
    static std::shared_ptr<const Engine> engine;
    const std::lock_guard lock(mutex);
    if (!engine)
        engine = load(dataDirectory());
    return engine;
}

} // namespace Moteur
