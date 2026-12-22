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

// Déclare Panacée auprès de Firefox pour l'utilisateur courant.
QString firefoxManifestPath();
bool firefoxConnectorInstalled();
bool installFirefoxConnector(QString *error);
bool removeFirefoxConnector(QString *error);

std::shared_ptr<Provider> createProvider(Config::Engine engine, QString *error);
}

class SettingsDialog : public QDialog {
    Q_OBJECT
public:
    explicit SettingsDialog(QWidget *parent = nullptr);
    void accept() override;

private:
    void updateFirefox();
    class QLabel *m_firefoxState;
    class QPushButton *m_firefoxButton;
    QLineEdit *m_key;
    QComboBox *m_engine, *m_model, *m_effort;
    QPlainTextEdit *m_words;
    QList<std::pair<class QCheckBox *, bool Style::Options::*>> m_style;
    class QSpinBox *m_longSentence;
};
