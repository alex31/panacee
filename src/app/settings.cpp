// SPDX-License-Identifier: GPL-3.0-or-later
#include "settings.h"
#include "localprovider.h"
#include <QCheckBox>
#include <QComboBox>
#include <QGridLayout>
#include <QSpinBox>
#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QPushButton>
#include <QSaveFile>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QSettings>

using namespace Qt::StringLiterals;

namespace Settings {

QStringList directives() { return QSettings().value(u"directives"_s).toStringList(); }

void rememberDirective(const QString &directive)
{
    QStringList all = directives();
    all.removeAll(directive);
    all.prepend(directive);
    QSettings().setValue(u"directives"_s, QStringList(all.mid(0, 20)));
}

QStringList personalWords() { return QSettings().value(u"dictionnaire/mots"_s).toStringList(); }

void setPersonalWords(const QStringList &words)
{
    QStringList sorted = words;
    sorted.removeDuplicates();
    sorted.sort(Qt::CaseInsensitive);
    QSettings().setValue(u"dictionnaire/mots"_s, sorted);
}

void addPersonalWord(const QString &word) { setPersonalWords(personalWords() << word); }

static const std::pair<QString, bool Style::Options::*> kStyleKeys[] = {
    {u"typographie"_s, &Style::Options::typography}, {u"repetitions"_s, &Style::Options::repetitions}, {u"phrases_longues"_s, &Style::Options::longSentences},
    {u"pleonasmes"_s, &Style::Options::pleonasms},   {u"tournures"_s, &Style::Options::heavy},         {u"anglicismes"_s, &Style::Options::anglicisms}};

bool styleEnabled() { return QSettings().value(u"style/actif"_s, false).toBool(); }
void setStyleEnabled(bool on) { QSettings().setValue(u"style/actif"_s, on); }

Style::Options styleOptions()
{
    const QSettings s;
    Style::Options o;
    o.repetitions = false; // la moitié sont inévitables : à la demande
    for (const auto &[key, field] : kStyleKeys)
        o.*field = s.value(u"style/"_s + key, o.*field).toBool();
    o.longSentenceWords = std::clamp(s.value(u"style/mots_par_phrase"_s, o.longSentenceWords).toInt(), 15, 100);
    return o;
}

void setStyleOptions(const Style::Options &o)
{
    QSettings s;
    for (const auto &[key, field] : kStyleKeys)
        s.setValue(u"style/"_s + key, o.*field);
    s.setValue(u"style/mots_par_phrase"_s, o.longSentenceWords);
}

QString firefoxManifestPath()
{
    return QDir::homePath() + u"/.mozilla/native-messaging-hosts/panacee.json"_s;
}

static QString connectorProgram() { return QCoreApplication::applicationDirPath() + u"/panacee-connecteur"_s; }

bool firefoxConnectorInstalled()
{
    QFile file(firefoxManifestPath());
    return file.open(QIODevice::ReadOnly)
        && QJsonDocument::fromJson(file.readAll()).object()[u"path"].toString() == connectorProgram();
}

bool installFirefoxConnector(QString *error)
{
    if (!QFileInfo(connectorProgram()).isExecutable()) {
        *error = QObject::tr("%1 est introuvable.").arg(connectorProgram());
        return false;
    }
    const QJsonObject manifest{{u"name"_s, u"panacee"_s},
                               {u"description"_s, u"Correcteur Panacée"_s},
                               {u"path"_s, connectorProgram()},
                               {u"type"_s, u"stdio"_s},
                               {u"allowed_extensions"_s, QJsonArray{u"connecteur-firefox@panacee"_s}}};
    QDir().mkpath(QFileInfo(firefoxManifestPath()).path());
    QSaveFile file(firefoxManifestPath());
    if (!file.open(QIODevice::WriteOnly) || file.write(QJsonDocument(manifest).toJson()) < 0 || !file.commit()) {
        *error = firefoxManifestPath() + u" : "_s + file.errorString();
        return false;
    }
    return true;
}

bool removeFirefoxConnector(QString *error)
{
    if (QFile::remove(firefoxManifestPath()))
        return true;
    *error = QObject::tr("Impossible de supprimer %1").arg(firefoxManifestPath());
    return false;
}

std::shared_ptr<Provider> createProvider(Config::Engine engine, QString *error)
{
    if (engine == Config::Engine::Local)
        return std::make_shared<LocalProvider>(Config::grammalectePath());
    const OpenAiProvider::Config config = Config::openAi();
    if (config.apiKey.isEmpty()) {
        *error = QObject::tr("Aucune clé d'API OpenAI n'est configurée.");
        return nullptr;
    }
    return std::make_shared<OpenAiProvider>(config);
}

} // namespace Settings

SettingsDialog::SettingsDialog(QWidget *parent) : QDialog(parent)
{
    setWindowTitle(tr("Réglages"));
    auto *form = new QFormLayout(this);

    m_engine = new QComboBox;
    m_engine->addItem(tr("Local (gratuit, rien ne quitte l'ordinateur)"));
    m_engine->addItem(tr("IA (OpenAI, plus complète)"));
    m_engine->setCurrentIndex(int(Config::defaultEngine()));
    form->addRow(tr("Correction par défaut :"), m_engine);

    m_key = new QLineEdit;
    m_key->setEchoMode(QLineEdit::Password);
    auto *hint = new QLabel;
    hint->setWordWrap(true);
    hint->setTextFormat(Qt::PlainText);
    m_key->setText(Config::apiKey());
    hint->setText(tr("Enregistrée en clair dans %1, lisible par vous seul.").arg(Config::apiKeyPath()));
    form->addRow(tr("Clé d'API OpenAI :"), m_key);
    form->addRow(QString(), hint);

    m_model = new QComboBox;
    m_model->setEditable(true);
    m_model->addItems({u"gpt-6.2-sol"_s, u"gpt-6.1-terra"_s, u"gpt-6-luna"_s});
    m_model->setCurrentText(Config::model());
    form->addRow(tr("Modèle :"), m_model);

    m_effort = new QComboBox;
    m_effort->addItem(tr("Faible (rapide)"), u"low"_s);
    m_effort->addItem(tr("Moyen"), u"medium"_s);
    m_effort->addItem(tr("Élevé (lent)"), u"high"_s);
    m_effort->setCurrentIndex(std::max(0, m_effort->findData(Config::effort())));
    form->addRow(tr("Raisonnement :"), m_effort);

    m_words = new QPlainTextEdit(Settings::personalWords().join(u'\n'));
    m_words->setPlaceholderText(tr("Un mot par ligne"));
    form->addRow(tr("Dictionnaire personnel :"), m_words);

    const Style::Options style = Settings::styleOptions();
    auto *grid = new QGridLayout;
    const auto choice = [&](int row, int column, const QString &label, bool Style::Options::*field) {
        auto *box = new QCheckBox(label);
        box->setChecked(style.*field);
        grid->addWidget(box, row, column);
        m_style << std::pair(box, field);
        return box;
    };
    choice(0, 0, tr("Typographie française"), &Style::Options::typography);
    choice(0, 1, tr("Répétitions"), &Style::Options::repetitions);
    choice(1, 0, tr("Pléonasmes"), &Style::Options::pleonasms);
    choice(1, 1, tr("Anglicismes"), &Style::Options::anglicisms);
    choice(2, 0, tr("Tournures lourdes"), &Style::Options::heavy);
    QCheckBox *sentences = choice(2, 1, tr("Phrases longues"), &Style::Options::longSentences);
    m_longSentence = new QSpinBox;
    m_longSentence->setRange(15, 100);
    m_longSentence->setPrefix(tr("plus de "));
    m_longSentence->setSuffix(tr(" mots"));
    m_longSentence->setValue(style.longSentenceWords);
    m_longSentence->setEnabled(sentences->isChecked());
    connect(sentences, &QCheckBox::toggled, m_longSentence, &QWidget::setEnabled);
    grid->addWidget(m_longSentence, 3, 1);
    form->addRow(tr("Typographie et style :"), grid);

    m_firefoxState = new QLabel;
    m_firefoxButton = new QPushButton;
    m_firefoxButton->setAutoDefault(false);
    connect(m_firefoxButton, &QPushButton::clicked, this, [this] {
        QString error;
        if (!(Settings::firefoxConnectorInstalled() ? Settings::removeFirefoxConnector(&error)
                                                    : Settings::installFirefoxConnector(&error)))
            QMessageBox::warning(this, windowTitle(), error);
        updateFirefox();
    });
    auto *firefox = new QHBoxLayout;
    firefox->addWidget(m_firefoxState, 1);
    firefox->addWidget(m_firefoxButton);
    form->addRow(tr("Connecteur Firefox :"), firefox);
    updateFirefox();

    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    connect(buttons, &QDialogButtonBox::accepted, this, &SettingsDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &SettingsDialog::reject);
    form->addRow(buttons);
    resize(600, 560);
}

void SettingsDialog::updateFirefox()
{
    const bool installed = Settings::firefoxConnectorInstalled();
    m_firefoxState->setText(installed ? tr("Activé") : tr("Désactivé"));
    m_firefoxButton->setText(installed ? tr("Désactiver") : tr("Activer"));
}

void SettingsDialog::accept()
{
    if (m_key->text().trimmed() != Config::apiKey()) {
        QString error;
        if (!Config::saveApiKey(m_key->text().trimmed(), &error)) {
            QMessageBox::warning(this, windowTitle(), error);
            return;
        }
    }
    Config::setDefaultEngine(Config::Engine(m_engine->currentIndex()));
    Config::setModel(m_model->currentText().trimmed(), m_effort->currentData().toString());
    Style::Options style;
    for (const auto &[box, field] : std::as_const(m_style))
        style.*field = box->isChecked();
    style.longSentenceWords = m_longSentence->value();
    Settings::setStyleOptions(style);
    QStringList words;
    for (const QString &w : m_words->toPlainText().split(u'\n'))
        if (!w.trimmed().isEmpty())
            words << w.trimmed();
    Settings::setPersonalWords(words);
    QDialog::accept();
}
