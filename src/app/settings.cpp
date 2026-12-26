// SPDX-License-Identifier: GPL-3.0-or-later
#include "settings.h"
#include "localprovider.h"
#include "wordcraft.h"
#include <QCheckBox>
#include <QComboBox>
#include <QGridLayout>
#include <QSpinBox>
#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDir>
#include <QFileInfo>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>
#include <QPushButton>
#include <QRegularExpression>
#include <QSaveFile>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QSettings>
#include <QStandardPaths>
#include <QVersionNumber>
#include <unistd.h>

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

QString extensionManifestPath()
{
    return QDir::homePath() + u"/.mozilla/native-messaging-hosts/panacee.json"_s;
}

static QString connectorProgram() { return QCoreApplication::applicationDirPath() + u"/panacee-connecteur"_s; }

static QJsonObject extensionManifest()
{
    return {{u"name"_s, u"panacee"_s},
            {u"description"_s, u"Correcteur Panacée"_s},
            {u"path"_s, connectorProgram()},
            {u"type"_s, u"stdio"_s},
            {u"allowed_extensions"_s, QJsonArray{u"connecteur-firefox@panacee"_s, u"connecteur-thunderbird@panacee"_s}}};
}

static QJsonObject installedManifest()
{
    QFile file(extensionManifestPath());
    return file.open(QIODevice::ReadOnly) ? QJsonDocument::fromJson(file.readAll()).object() : QJsonObject();
}

bool extensionConnectorInstalled() { return installedManifest()[u"path"].toString() == connectorProgram(); }

bool installExtensionConnector(QString *error)
{
    if (!QFileInfo(connectorProgram()).isExecutable()) {
        *error = QObject::tr("%1 est introuvable.").arg(connectorProgram());
        return false;
    }
    QDir().mkpath(QFileInfo(extensionManifestPath()).path());
    QSaveFile file(extensionManifestPath());
    if (!file.open(QIODevice::WriteOnly) || file.write(QJsonDocument(extensionManifest()).toJson()) < 0 || !file.commit()) {
        *error = extensionManifestPath() + u" : "_s + file.errorString();
        return false;
    }
    return true;
}

bool removeExtensionConnector(QString *error)
{
    if (QFile::remove(extensionManifestPath()))
        return true;
    *error = QObject::tr("Impossible de supprimer %1").arg(extensionManifestPath());
    return false;
}

void refreshExtensionManifest()
{
    QString error;
    if (extensionConnectorInstalled() && installedManifest() != extensionManifest())
        installExtensionConnector(&error);
}

static bool running(const QByteArray &program)
{
    for (const QString &pid : QDir(u"/proc"_s).entryList({u"[0-9]*"_s}, QDir::Dirs)) {
        QFile name(u"/proc/"_s + pid + u"/comm"_s);
        if (QFileInfo(u"/proc/"_s + pid).ownerId() == getuid() && name.open(QIODevice::ReadOnly) && name.readAll().trimmed() == program)
            return true;
    }
    return false;
}

// --- LibreOffice ------------------------------------------------------------

static const QString kLibreOfficeExtension = u"connecteur-libreoffice@panacee"_s;
static const QString kLibreOfficeKey = u"libreoffice/extension"_s; // empreinte de l'extension installée

static QByteArray content(const QString &path)
{
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
}

// Plusieurs versions cohabitent souvent et partagent le même profil : la plus récente installe pour toutes.
static QString libreOfficeProgram()
{
    QStringList folders{u"/usr/lib/libreoffice/program"_s, u"/usr/lib64/libreoffice/program"_s};
    for (const QString &version : QDir(u"/opt"_s).entryList({u"libreoffice*"_s}, QDir::Dirs))
        folders << u"/opt/"_s + version + u"/program"_s;
    for (const QString &name : {u"lo"_s, u"libreoffice"_s, u"soffice"_s})
        if (const QString path = QStandardPaths::findExecutable(name); !path.isEmpty())
            folders << QFileInfo(QFileInfo(path).canonicalFilePath()).path();
    QString best;
    QVersionNumber bestVersion;
    for (const QString &folder : std::as_const(folders)) {
        static const QRegularExpression key(u"^ProductKey=\\D*([\\d.]+)"_s, QRegularExpression::MultilineOption);
        const auto version = QVersionNumber::fromString(key.match(QString::fromUtf8(content(folder + u"/bootstraprc"_s))).captured(1));
        if (version > bestVersion && QFileInfo(folder + u"/unopkg"_s).isExecutable()) {
            best = folder;
            bestVersion = version;
        }
    }
    return best;
}

static QString libreOfficePackage()
{
    const QString folder = QCoreApplication::applicationDirPath();
    const QString built = folder + u"/panacee-libreoffice.oxt"_s;
    return QFile::exists(built) ? built : folder + u"/../share/panacee/panacee-libreoffice.oxt"_s;
}

static QString fingerprint(const QString &path)
{
    return QString::fromLatin1(QCryptographicHash::hash(content(path), QCryptographicHash::Sha256).toHex());
}

// L'extension y lit où se trouve Panacée.
static QString programFilePath()
{
    return QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation) + u"/panacee/programme"_s;
}

LibreOffice libreOfficeConnector()
{
    if (libreOfficeProgram().isEmpty())
        return LibreOffice::Missing;
    const QString packages = QStandardPaths::writableLocation(QStandardPaths::GenericConfigLocation)
        + u"/libreoffice/4/user/uno_packages/cache/uno_packages.pmap"_s;
    if (!content(packages).contains(kLibreOfficeExtension.toUtf8())
        || QString::fromUtf8(content(programFilePath())).trimmed() != QCoreApplication::applicationDirPath())
        return LibreOffice::Off;
    return QSettings().value(kLibreOfficeKey).toString() == fingerprint(libreOfficePackage()) ? LibreOffice::On : LibreOffice::Outdated;
}

bool setLibreOfficeConnector(bool on, QString *error)
{
    if (running("soffice.bin")) {
        *error = QObject::tr("Fermez d'abord LibreOffice : ses extensions ne changent qu'à l'arrêt.");
        return false;
    }
    const QString folder = libreOfficeProgram();
    if (on && !QFile::exists(folder + u"/pythonloader.py"_s)) {
        *error = QObject::tr("Il manque la prise en charge de Python dans LibreOffice. Installez le paquet « python3-uno ».");
        return false;
    }
    if (on) {
        QDir().mkpath(QFileInfo(programFilePath()).path());
        QSaveFile file(programFilePath());
        if (!file.open(QIODevice::WriteOnly) || file.write(QCoreApplication::applicationDirPath().toUtf8() + '\n') < 0 || !file.commit()) {
            *error = programFilePath() + u" : "_s + file.errorString();
            return false;
        }
    }
    QProcess process;
    process.setProcessChannelMode(QProcess::MergedChannels);
    process.start(folder + u"/unopkg"_s, on ? QStringList{u"add"_s, u"-f"_s, u"--suppress-license"_s, libreOfficePackage()}
                                          : QStringList{u"remove"_s, kLibreOfficeExtension});
    const bool finished = process.waitForFinished(60'000);
    if (!finished || process.exitStatus() != QProcess::NormalExit || process.exitCode() != 0) {
        *error = QObject::tr("LibreOffice a refusé l'extension.") + u"\n\n"_s
            + (finished ? QString::fromUtf8(process.readAll()).trimmed().right(600) : process.errorString());
        return false;
    }
    if (on) {
        QSettings().setValue(kLibreOfficeKey, fingerprint(libreOfficePackage()));
    } else {
        QSettings().remove(kLibreOfficeKey);
        QFile::remove(programFilePath());
    }
    return true;
}

// --- WordCraft --------------------------------------------------------------

static QString wordCraftLauncherPath()
{
    return QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation) + u"/applications/panacee-wordcraft.desktop"_s;
}

static QByteArray wordCraftLauncher()
{
    // Exec est décodé deux fois : valeur du fichier .desktop, puis argument entre guillemets.
    QString program = QCoreApplication::applicationDirPath() + u"/panacee"_s;
    for (const QChar c : u"\\\"`$"_s)
        program.replace(c, u'\\' + QString(c));
    program.replace(u'\\', u"\\\\"_s).replace(u'%', u"%%"_s);
    return u"[Desktop Entry]\nType=Application\nName=Corriger dans WordCraft\nComment=Corrige avec Panacée le document ouvert dans WordCraft\n"
           "Exec=\"%1\" --wordcraft\nIcon=panacee\nCategories=Office;Qt;\nStartupWMClass=panacee\nX-KDE-Shortcuts=Meta+K\n"_s.arg(program).toUtf8();
}

WordCraft wordCraftConnector()
{
    if (content(wordCraftLauncherPath()) == wordCraftLauncher())
        return WordCraft::On;
    return QStandardPaths::findExecutable(u"wordcraft"_s).isEmpty() ? WordCraft::Missing : WordCraft::Off;
}

bool setWordCraftConnector(bool on, QString *error)
{
    const QString path = wordCraftLauncherPath();
    if (!on) {
        if (QFile::remove(path))
            return true;
        *error = QObject::tr("Impossible de supprimer %1").arg(path);
        return false;
    }
    QDir().mkpath(QFileInfo(path).path());
    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly) || file.write(wordCraftLauncher()) < 0 || !file.commit()) {
        *error = path + u" : "_s + file.errorString();
        return false;
    }
    return true;
}

// --- Claws Mail -------------------------------------------------------------

static const QByteArray kClawsKey = "ext_editor_command=";

static QString clawsConfigPath() { return QDir::homePath() + u"/.claws-mail/clawsrc"_s; }

static QByteArray clawsCommand()
{
    return "'" + (QCoreApplication::applicationDirPath() + u"/panacee"_s).toUtf8() + "' --message '%s'";
}

static QByteArrayList clawsLines()
{
    QFile file(clawsConfigPath());
    return file.open(QIODevice::ReadOnly) ? file.readAll().split('\n') : QByteArrayList();
}

static qsizetype clawsLine(const QByteArrayList &lines)
{
    for (qsizetype i = 0; i < lines.size(); ++i)
        if (lines[i].startsWith(kClawsKey))
            return i;
    return -1;
}

Claws clawsConnector(QString *currentEditor)
{
    const QByteArrayList lines = clawsLines();
    if (lines.isEmpty())
        return Claws::Missing;
    const qsizetype i = clawsLine(lines);
    const QByteArray command = i < 0 ? QByteArray() : lines[i].mid(kClawsKey.size());
    if (command == clawsCommand())
        return Claws::On;
    // « gedit » est le réglage d'origine, pas un choix ; une Panacée déplacée se remplace aussi.
    if (currentEditor && !command.isEmpty() && command != "gedit '%s'" && !command.contains("/panacee' --message"))
        *currentEditor = QString::fromUtf8(command);
    return Claws::Off;
}

bool setClawsConnector(bool on, QString *error)
{
    if (running("claws-mail")) { // il écraserait notre réglage
        *error = QObject::tr("Fermez d'abord Claws Mail : il réécrit ses réglages en se fermant.");
        return false;
    }
    QByteArrayList lines = clawsLines();
    const qsizetype i = clawsLine(lines);
    QSettings s;
    if (on) {
        QString previous;
        clawsConnector(&previous);
        if (!previous.isEmpty())
            s.setValue(u"claws/editeur_precedent"_s, previous);
    }
    const QByteArray line = kClawsKey + (on ? clawsCommand() : s.value(u"claws/editeur_precedent"_s, u"gedit '%s'"_s).toString().toUtf8());
    if (i >= 0)
        lines[i] = line;
    else
        lines.insert(lines.indexOf("[Common]") + 1, line);
    QSaveFile file(clawsConfigPath());
    if (!file.open(QIODevice::WriteOnly) || file.write(lines.join('\n')) < 0 || !file.commit()) {
        *error = clawsConfigPath() + u" : "_s + file.errorString();
        return false;
    }
    if (!on)
        s.remove(u"claws/editeur_precedent"_s);
    return true;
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

    const auto connectorRow = [&](const QString &label, QLabel *&state, QPushButton *&button, auto toggle) {
        state = new QLabel;
        state->setWordWrap(true);
        button = new QPushButton;
        button->setAutoDefault(false);
        connect(button, &QPushButton::clicked, this, [this, toggle] {
            if (QString error; !toggle(&error) && !error.isEmpty())
                QMessageBox::warning(this, windowTitle(), error);
            updateConnectors();
        });
        auto *row = new QHBoxLayout;
        row->addWidget(state, 1);
        row->addWidget(button, 0, Qt::AlignTop);
        form->addRow(label, row);
    };
    connectorRow(tr("Firefox et Thunderbird :"), m_extensionState, m_extensionButton, [](QString *error) {
        return Settings::extensionConnectorInstalled() ? Settings::removeExtensionConnector(error)
                                                       : Settings::installExtensionConnector(error);
    });
    connectorRow(tr("LibreOffice :"), m_libreOfficeState, m_libreOfficeButton, [](QString *error) {
        QGuiApplication::setOverrideCursor(Qt::WaitCursor);
        const bool done = Settings::setLibreOfficeConnector(Settings::libreOfficeConnector() != Settings::LibreOffice::On, error);
        QGuiApplication::restoreOverrideCursor();
        return done;
    });
    connectorRow(tr("WordCraft :"), m_wordCraftState, m_wordCraftButton, [](QString *error) {
        return Settings::setWordCraftConnector(Settings::wordCraftConnector() != Settings::WordCraft::On, error);
    });
    connectorRow(tr("Claws Mail :"), m_clawsState, m_clawsButton, [this](QString *error) {
        QString editor;
        const bool on = Settings::clawsConnector(&editor) != Settings::Claws::On;
        if (on && !editor.isEmpty()
            && QMessageBox::question(this, windowTitle(), tr("Claws Mail utilise déjà un éditeur externe :\n%1\n\nLe remplacer par Panacée ? "
                                                             "Il sera remis si vous désactivez le connecteur.").arg(editor)) != QMessageBox::Yes)
            return false;
        return Settings::setClawsConnector(on, error);
    });
    updateConnectors();

    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    connect(buttons, &QDialogButtonBox::accepted, this, &SettingsDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &SettingsDialog::reject);
    form->addRow(buttons);
    resize(600, 640);
}

void SettingsDialog::updateConnectors()
{
    const bool installed = Settings::extensionConnectorInstalled();
    m_extensionState->setText(installed ? tr("Activé") : tr("Désactivé"));
    m_extensionButton->setText(installed ? tr("Désactiver") : tr("Activer"));
    using Settings::LibreOffice;
    const LibreOffice office = Settings::libreOfficeConnector();
    m_libreOfficeState->setText(office == LibreOffice::On         ? tr("Activé : menu Panacée, ou Ctrl+Maj+F7")
                                : office == LibreOffice::Outdated ? tr("Une nouvelle version de l'extension est prête")
                                : office == LibreOffice::Off      ? tr("Désactivé")
                                                                  : tr("Absent de cet ordinateur"));
    m_libreOfficeButton->setText(office == LibreOffice::On         ? tr("Désactiver")
                                 : office == LibreOffice::Outdated ? tr("Mettre à jour")
                                                                   : tr("Activer"));
    m_libreOfficeButton->setEnabled(office != LibreOffice::Missing);
    const Settings::WordCraft word = Settings::wordCraftConnector();
    m_wordCraftState->setText(word == Settings::WordCraft::Missing ? tr("Absent de cet ordinateur")
                              : word == Settings::WordCraft::Off   ? tr("Désactivé")
                              : WordCraftConnector::allowed()      ? tr("Activé : Meta+K sous KDE, ou « Corriger dans WordCraft » dans le menu des applications")
                                                                   : tr("Activé. Cochez aussi dans WordCraft « Let AI agents use this window » (Fichier › Options › Agents)"));
    m_wordCraftButton->setText(word == Settings::WordCraft::On ? tr("Désactiver") : tr("Activer"));
    m_wordCraftButton->setEnabled(word != Settings::WordCraft::Missing);
    const Settings::Claws claws = Settings::clawsConnector();
    m_clawsState->setText(claws == Settings::Claws::On  ? tr("Activé : Ctrl+Maj+X dans la fenêtre de rédaction")
                          : claws == Settings::Claws::Off ? tr("Désactivé")
                                                          : tr("Pas encore configuré sur cet ordinateur"));
    m_clawsButton->setText(claws == Settings::Claws::On ? tr("Désactiver") : tr("Activer"));
    m_clawsButton->setEnabled(claws != Settings::Claws::Missing);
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
