// SPDX-License-Identifier: GPL-3.0-or-later
#include "engine.h"
#include <QCoreApplication>
#include <QFile>
#include <QStandardPaths>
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
    return m_corrector->load(data(u"correcteur.bin"_s), b);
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
