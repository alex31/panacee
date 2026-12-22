// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "openaiprovider.h"

// Configuration partagée par l'application, l'outil en ligne de commande et les
// connecteurs. Elle se modifie uniquement dans les réglages de l'application.
namespace Config {

// La clé est à part, dans un fichier lisible par le seul utilisateur.
QString apiKeyPath();
QString apiKey();
bool saveApiKey(const QString &key, QString *error);

enum class Engine { Local, Ai };
Engine defaultEngine();
void setDefaultEngine(Engine engine);
// Dossier d'une version particulière de Grammalecte ; vide pour celle du système.
QString grammalectePath();

QString model();
QString effort();
void setModel(const QString &model, const QString &effort);

// Réglages du moteur, clé comprise. La clé est vide si elle n'est pas renseignée.
OpenAiProvider::Config openAi();

} // namespace Config
