// SPDX-License-Identifier: GPL-3.0-or-later
#include "engine.h"
#include <QCoreApplication>
#include <QFile>
#include <QStandardPaths>
#include <algorithm>
#include <mutex>

using namespace Qt::StringLiterals;

namespace Moteur {

QString Engine::dataDirectory(const QString &language)
{
    const QString app = QCoreApplication::applicationDirPath();
    QStringList places = {app + u"/moteur"_s, app + u"/../share/panacee/moteur"_s};
    for (const QString &d : QStandardPaths::standardLocations(QStandardPaths::GenericDataLocation))
        places << d + u"/panacee/moteur"_s;
    for (const QString &place : places) {
        const QString path = language.isEmpty() ? place : place + u'/' + language;
        if (QFile::exists(path + u"/lexique.bin"_s))
            return path;
    }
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
    m_usage = std::make_unique<Usage>(m_lexicon, Lang::French);
    m_usage->load(data(u"usage.bin"_s));
    m_confusions = std::make_unique<Confusions>(m_lexicon);
    m_corrector = std::make_unique<Corrector>(m_lexicon, *m_confusions, m_parser);
    QFile added(directory + u"/mots_ajoutes.txt"_s);
    m_words.load(data(u"mots.bin"_s), added.open(QIODevice::ReadOnly) ? QString::fromUtf8(added.readAll()) : QString());
    m_corrector->loadAssociations(data(u"associations.bin"_s));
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
    return m_rules.checkThen(text, [&](const QString &t) {
        return Rules::afterEdits(t, m_usage->check(t), [&](const QString &repaired) { return m_corrector->check(repaired); });
    });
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
