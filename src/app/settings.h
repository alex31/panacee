// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "config.h"
#include "provider.h"
#include "style.h"
#include <QDialog>
#include <QStringList>
#include <memory>

class QComboBox;
class QLineEdit;
class QPlainTextEdit;

namespace Settings {
QStringList directives(); // de la plus récente à la plus ancienne
void rememberDirective(const QString &directive);

QStringList personalWords();
void addPersonalWord(const QString &word);
void setPersonalWords(const QStringList &words);

// Remarques facultatives de typographie et de style : actives ou non, et lesquelles.
bool styleEnabled();
void setStyleEnabled(bool on);
Style::Options styleOptions();
void setStyleOptions(const Style::Options &options);

// Déclare Panacée auprès de Firefox et de Thunderbird, pour l'utilisateur courant.
QString extensionManifestPath();
bool extensionConnectorInstalled();
bool installExtensionConnector(QString *error);
bool removeExtensionConnector(QString *error);
void refreshExtensionManifest(); // après une mise à jour qui accepte une extension de plus

// Fait de Panacée l'« éditeur externe » de Claws Mail.
enum class Claws { Missing, Off, On };
Claws clawsConnector(QString *currentEditor = nullptr); // éditeur choisi par l'utilisateur, s'il y en a un
bool setClawsConnector(bool on, QString *error);

// Installe l'extension de LibreOffice pour l'utilisateur courant.
enum class LibreOffice { Missing, Off, Outdated, On };
LibreOffice libreOfficeConnector();
bool setLibreOfficeConnector(bool on, QString *error);

// Ajoute « Corriger dans WordCraft » au menu des applications, avec un raccourci clavier sous KDE :
// WordCraft n'accepte pas encore d'extension.
enum class WordCraft { Missing, Off, On };
WordCraft wordCraftConnector();
bool setWordCraftConnector(bool on, QString *error);

std::shared_ptr<Provider> createProvider(Config::Engine engine, QString *error);
}

class SettingsDialog : public QDialog {
    Q_OBJECT
public:
    explicit SettingsDialog(QWidget *parent = nullptr);
    void accept() override;

private:
    void updateConnectors();
    class QLabel *m_extensionState, *m_libreOfficeState, *m_wordCraftState, *m_clawsState;
    class QPushButton *m_extensionButton, *m_libreOfficeButton, *m_wordCraftButton, *m_clawsButton;
    QLineEdit *m_key;
    QComboBox *m_model, *m_effort;
    QPlainTextEdit *m_words;
    QList<std::pair<class QCheckBox *, bool Style::Options::*>> m_style;
    class QSpinBox *m_longSentence;
};
