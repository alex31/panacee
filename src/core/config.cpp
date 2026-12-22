// SPDX-License-Identifier: GPL-3.0-or-later
#include "config.h"
#include <QDir>
#include <QFileInfo>
#include <QSaveFile>
#include <QSettings>
#include <QStandardPaths>

using namespace Qt::StringLiterals;

namespace Config {

QString apiKeyPath()
{
    return QStandardPaths::writableLocation(QStandardPaths::GenericConfigLocation)
        + u"/panacee/openai.key"_s;
}

QString apiKey()
{
    QFile file(apiKeyPath());
    return file.open(QIODevice::ReadOnly) ? QString::fromUtf8(file.readAll()).trimmed() : QString();
}

bool saveApiKey(const QString &key, QString *error)
{
    const QString path = apiKeyPath();
    if (key.isEmpty()) {
        if (!QFile::exists(path) || QFile::remove(path))
            return true;
        *error = QObject::tr("Impossible de supprimer %1").arg(path);
        return false;
    }
    QDir().mkpath(QFileInfo(path).path());
    QSaveFile file(path);
    // Droits restreints avant d'écrire : la clé n'est jamais lisible par d'autres.
    if (!file.open(QIODevice::WriteOnly)
        || !file.setPermissions(QFile::ReadOwner | QFile::WriteOwner)
        || file.write(key.toUtf8() + '\n') < 0 || !file.commit()) {
        *error = path + u" : "_s + file.errorString();
        return false;
    }
    return true;
}

Engine defaultEngine()
{
    return QSettings().value(u"moteur/defaut"_s).toString() == u"ia" ? Engine::Ai : Engine::Local;
}

void setDefaultEngine(Engine engine)
{
    QSettings().setValue(u"moteur/defaut"_s, engine == Engine::Ai ? u"ia"_s : u"local"_s);
}

QString grammalectePath() { return QSettings().value(u"moteur/grammalecte"_s).toString(); }

QString model() { return QSettings().value(u"moteur/modele"_s, u"gpt-6.2-sol"_s).toString(); }
QString effort() { return QSettings().value(u"moteur/effort"_s, u"low"_s).toString(); }

void setModel(const QString &model, const QString &effort)
{
    QSettings s;
    s.setValue(u"moteur/modele"_s, model);
    s.setValue(u"moteur/effort"_s, effort);
}

OpenAiProvider::Config openAi()
{
    OpenAiProvider::Config config;
    config.apiKey = apiKey();
    config.model = model();
    config.effort = effort();
    return config;
}

} // namespace Config
