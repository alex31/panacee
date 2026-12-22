// SPDX-License-Identifier: GPL-3.0-or-later
#include "resources.h"
#include <QFile>
#include <algorithm>
#include <memory>

using namespace Qt::StringLiterals;

static void initTables() { Q_INIT_RESOURCE(style); } // indispensable depuis une bibliothèque statique

namespace Style {

int Resources::form(QStringView word) const
{
    return lexicon.find(word.toString().toLower().replace(QChar(0x2019), u'\'').toStdString());
}

bool Resources::isName(int f) const
{
    return std::all_of(lexicon.begin(f), lexicon.end(f), [](const Moteur::Analysis &a) { return a.pos == Moteur::Name; });
}

bool Resources::is(int f, Moteur::Pos pos) const
{
    return f >= 0 && std::any_of(lexicon.begin(f), lexicon.end(f), [&](const Moteur::Analysis &a) { return a.pos == pos; });
}

Resources::Resources(std::shared_ptr<const Moteur::Engine> e)
    : engine(std::move(e)), lexicon(engine ? engine->lexicon() : none), parser(engine ? engine->parser() : idle), parses(engine != nullptr)
{
}

const Resources &resources()
{
    static const Resources shared(Moteur::Engine::instance());
    return shared;
}

QStringList tableLines(const QString &name)
{
    initTables();
    QFile file(u":/style/"_s + name + u".txt"_s);
    QStringList out;
    if (file.open(QIODevice::ReadOnly))
        for (const QString &line : QString::fromUtf8(file.readAll()).split(u'\n'))
            if (!line.trimmed().isEmpty() && !line.startsWith(u'#'))
                out << line;
    return out;
}

} // namespace Style
