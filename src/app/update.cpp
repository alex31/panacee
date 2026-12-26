// SPDX-License-Identifier: GPL-3.0-or-later
#include "update.h"
#include <QCoreApplication>
#include <QDateTime>
#include <QDesktopServices>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QLocale>
#include <QMessageBox>
#include <QNetworkReply>
#include <QProcess>
#include <QProgressBar>
#include <QPushButton>
#include <QRegularExpression>
#include <QSettings>
#include <QSysInfo>
#include <QVBoxLayout>
#include <QVersionNumber>

using namespace Qt::StringLiterals;

namespace Update {

static const QUrl api(u"https://api.github.com/repos/alex31/panacee/releases/latest"_s);
static const QString releases = u"https://github.com/alex31/panacee/releases/"_s;

static QString message(const char *text)
{
    return QCoreApplication::translate("Update", text);
}

Distribution distribution(const QString &os, const QString &version)
{
    if (os == u"ubuntu" && version == u"26.04") return Distribution::Ubuntu2604;
    static const QRegularExpression trixie(uR"(^13(?:\.[0-9]+)?$)"_s);
    if (os == u"debian" && trixie.match(version).hasMatch()) return Distribution::Debian13;
    return Distribution::Unsupported;
}

QString architecture()
{
    const auto cpu = QSysInfo::currentCpuArchitecture();
    if (cpu == u"x86_64") return u"amd64"_s;
    if (cpu == u"arm64" || cpu == u"aarch64") return u"arm64"_s;
    return {};
}

qint64 Release::size() const
{
    qint64 total = 0;
    for (const Package &package : packages) total += package.size;
    return total;
}

Release parse(const QByteArray &json, const QString &installed, const QString &arch, Distribution system, QString *error)
{
    error->clear();
    const auto object = QJsonDocument::fromJson(json).object();
    const auto tag = object.value(u"tag_name"_s).toString();
    static const QRegularExpression stable(uR"(^v([0-9]{1,6}\.[0-9]{1,6}\.[0-9]{1,6})$)"_s);
    const auto match = stable.match(tag);
    if (!match.hasMatch() || object.value(u"draft"_s).toBool(true) || object.value(u"prerelease"_s).toBool(true)
        || QVersionNumber::fromString(installed).isNull()) {
        *error = message("La réponse de GitHub ne décrit pas une version stable de Panacée.");
        return {};
    }
    Release result{match.captured(1), {}};
    if (QVersionNumber::fromString(result.version) <= QVersionNumber::fromString(installed)) return result;
    if (system == Distribution::Unsupported) {
        *error = message("La version %1 est disponible. L’installation intégrée prend en charge Ubuntu 26.04 et Debian 13.").arg(result.version);
        return {};
    }
    if (arch != u"amd64" && arch != u"arm64") {
        *error = message("L'architecture de cet ordinateur n'est pas prise en charge.");
        return {};
    }

    // Les noms des deux paquets et leur révision doivent correspondre à
    // l'étiquette. Refuser les URL étrangères, les doublons et les fichiers
    // sans empreinte publiée par GitHub.
    // Même le paquet de données « all » porte la révision de sa distribution.
    static const QRegularExpression ubuntu(uR"(^(panacee(?:-data)?)_([0-9]+\.[0-9]+\.[0-9]+-[0-9]+ubuntu[0-9]+(?:\.[0-9]+)*)_(amd64|arm64|all)\.deb$)"_s);
    static const QRegularExpression debian(uR"(^(panacee(?:-data)?)_([0-9]+\.[0-9]+\.[0-9]+-[0-9]+\.debian13)_(amd64|arm64|all)\.deb$)"_s);
    const auto &name = system == Distribution::Debian13 ? debian : ubuntu;
    static const QRegularExpression digest(uR"(^sha256:([a-fA-F0-9]{64})$)"_s);
    for (const QString &expected : {u"panacee-data"_s, u"panacee"_s}) {
        const auto target = expected == u"panacee"_s ? arch : u"all"_s;
        Package package;
        for (const QJsonValue &entry : object.value(u"assets"_s).toArray()) {
            const auto asset = entry.toObject();
            const auto file = asset.value(u"name"_s).toString();
            const auto fields = name.match(file);
            if (!fields.hasMatch() || fields.captured(1) != expected || fields.captured(3) != target) continue;
            const auto version = fields.captured(2);
            const auto url = releases + u"download/"_s + tag + u'/' + file;
            const auto hash = digest.match(asset.value(u"digest"_s).toString());
            const auto size = asset.value(u"size"_s).toInteger();
            if (!package.name.isEmpty() || !version.startsWith(result.version + u'-')
                || (!result.packages.isEmpty() && version != result.packages.front().version)
                || asset.value(u"browser_download_url"_s).toString() != url || !hash.hasMatch()
                || asset.value(u"state"_s).toString() != u"uploaded" || size <= 0 || size > 1024LL * 1024 * 1024) {
                *error = message("Les informations de la mise à jour sont incomplètes ou incohérentes.");
                return {};
            }
            package = {expected, target, version, file, QUrl(url), size, QByteArray::fromHex(hash.captured(1).toLatin1())};
        }
        if (package.name.isEmpty()) {
            *error = message("Le paquet %1 pour %2 manque dans la publication.").arg(expected, target);
            return {};
        }
        result.packages << package;
    }
    return result;
}

bool packageMatches(const Package &package, const QString &path)
{
    QProcess dpkg;
    dpkg.start(u"/usr/bin/dpkg-deb"_s, {u"--showformat=${Package} ${Version} ${Architecture}"_s, u"--show"_s, path});
    if (!dpkg.waitForFinished(10000) || dpkg.exitStatus() != QProcess::NormalExit || dpkg.exitCode() != 0) return false;
    return QString::fromUtf8(dpkg.readAllStandardOutput()) == package.name + u' ' + package.version + u' ' + package.architecture;
}

QStringList installArguments(const QStringList &files)
{
    // sudo lance le dialogue système et lit lui-même la réponse.
    return QStringList{u"--askpass"_s, u"--reset-timestamp"_s, u"--prompt"_s,
        message("Mise à jour de Panacée — mot de passe de %p"), u"--"_s, u"/usr/bin/apt-get"_s,
        u"--assume-yes"_s, u"--no-remove"_s, u"install"_s} + files;
}

Session::Session(QNetworkAccessManager &network) : m_network(network) {}

Session::~Session()
{
    stop();
}

void Session::stop()
{
    if (!m_reply) return;
    m_reply->disconnect(this);
    m_reply->abort();
    m_reply->deleteLater();
    m_reply.clear();
}

void Session::fail(const QString &text)
{
    stop();
    m_output.close();
    m_release = {};
    m_directory.reset();
    emit failed(text);
}

void Session::check(const QString &installed, const QString &arch, Distribution system)
{
    if (m_reply || m_directory) return;
    m_installed = installed;
    m_arch = arch;
    m_system = system;
    m_index = -1;
    m_completed = 0;
    m_files.clear();
    m_json.clear();
    m_release = {};
    request(api);
}

static bool approvedRedirect(const QUrl &url)
{
    static const QStringList hosts{u"release-assets.githubusercontent.com"_s, u"objects.githubusercontent.com"_s,
                                   u"github-releases.githubusercontent.com"_s};
    return url.scheme() == u"https" && url.userInfo().isEmpty() && url.port(443) == 443 && hosts.contains(url.host());
}

void Session::request(const QUrl &url, int redirects)
{
    QNetworkRequest req(url);
    req.setRawHeader("User-Agent", "Panacee/" + m_installed.toLatin1());
    if (m_index < 0) req.setRawHeader("Accept", "application/vnd.github+json");
    req.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::ManualRedirectPolicy);
    req.setTransferTimeout(30000);
    m_reply = m_network.get(req);
    m_reply->setReadBufferSize(512 * 1024);
    connect(m_reply, &QNetworkReply::readyRead, this, &Session::consume);
    connect(m_reply, &QNetworkReply::finished, this, [this, redirects] {
        const int status = m_reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        const auto redirected = m_reply->attribute(QNetworkRequest::RedirectionTargetAttribute).toUrl();
        if (m_reply->error() != QNetworkReply::NoError) {
            if (m_index < 0 && status == 404)
                return fail(tr("Aucune version publique n'est encore disponible sur GitHub."));
            return fail(tr("La connexion à GitHub a échoué. %1").arg(m_reply->errorString()));
        }
        if (!redirected.isEmpty()) {
            if (m_index < 0 || redirects >= 3 || !approvedRedirect(redirected))
                return fail(tr("La redirection du téléchargement a été refusée."));
            m_reply->deleteLater();
            return request(redirected, redirects + 1);
        }
        if (status != 200) return fail(tr("Réponse HTTP inattendue de GitHub (%1).").arg(status));
        consume();
        if (!m_reply) return;
        m_reply->deleteLater();
        m_reply.clear();
        if (m_index < 0) {
            QString error;
            m_release = parse(m_json, m_installed, m_arch, m_system, &error);
            if (!error.isEmpty()) return fail(error);
            return emit checked();
        }
        const auto &package = m_release.packages[m_index];
        if (!m_output.flush() || m_output.size() != package.size || m_hash.result() != package.sha256)
            return fail(tr("Le fichier %1 est incomplet ou son empreinte SHA-256 est incorrecte.").arg(package.fileName));
        m_output.close();
        if (!packageMatches(package, m_output.fileName()))
            return fail(tr("Le contenu du paquet %1 ne correspond pas à la version annoncée.").arg(package.name));
        m_files << m_output.fileName();
        m_completed += package.size;
        ++m_index;
        next();
    });
}

void Session::consume()
{
    const QByteArray bytes = m_reply->readAll();
    if (m_reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt() != 200 || bytes.isEmpty()) return;
    if (m_index < 0) {
        if (m_json.size() + bytes.size() > 1024 * 1024) return fail(tr("La réponse de GitHub est trop volumineuse."));
        m_json += bytes;
    } else {
        const auto &package = m_release.packages[m_index];
        if (m_output.pos() + bytes.size() > package.size || m_output.write(bytes) != bytes.size())
            return fail(tr("Impossible d'enregistrer %1. Vérifiez le fichier et l'espace disponible.").arg(package.fileName));
        m_hash.addData(bytes);
        emit progress(m_completed + m_output.pos(), m_release.size());
    }
}

void Session::download()
{
    if (m_reply || m_directory || m_release.packages.size() != 2) return;
    m_directory = std::make_unique<QTemporaryDir>(u"/tmp/panacee-maj-XXXXXX"_s);
    if (!m_directory->isValid()) return fail(tr("Impossible de créer le dossier temporaire de mise à jour."));
    m_index = 0;
    next();
}

void Session::next()
{
    if (m_index == m_release.packages.size()) return emit ready(m_files);
    const auto &package = m_release.packages[m_index];
    m_output.setFileName(m_directory->filePath(package.fileName));
    if (!m_output.open(QIODevice::WriteOnly | QIODevice::NewOnly)) return fail(tr("Impossible de créer %1.").arg(package.fileName));
    m_hash.reset();
    request(package.url);
}

namespace {

class UpdateDialog final : public QDialog {
public:
    bool updated = false;
    UpdateDialog(QWidget *parent, Session &request, const QString &installed) : QDialog(parent), session(request)
    {
        setWindowTitle(tr("Mise à jour de Panacée"));
        auto *layout = new QVBoxLayout(this);
        layout->addWidget(new QLabel(tr("Version actuelle · %1").arg(installed)));
        status = new QLabel(tr("Recherche de la dernière version sur GitHub…"));
        status->setTextFormat(Qt::PlainText);
        status->setWordWrap(true);
        status->setMinimumWidth(420);
        layout->addWidget(status);
        bar = new QProgressBar;
        bar->setRange(0, 0);
        layout->addWidget(bar);
        auto *buttons = new QDialogButtonBox;
        auto *page = buttons->addButton(tr("Voir sur GitHub"), QDialogButtonBox::HelpRole);
        install = buttons->addButton(tr("Télécharger et installer"), QDialogButtonBox::ActionRole);
        install->hide();
        cancel = buttons->addButton(QDialogButtonBox::Cancel);
        layout->addWidget(buttons);
        connect(page, &QPushButton::clicked, this, [] { QDesktopServices::openUrl(QUrl(releases + u"latest"_s)); });
        connect(cancel, &QPushButton::clicked, this, &QDialog::reject);
        connect(&session, &Session::failed, this, [this](const QString &reason) { finish(reason); });
        connect(&session, &Session::checked, this, [this] {
            const auto &r = session.release();
            if (r.packages.isEmpty()) return finish(tr("Panacée est à jour."));
            if (!QFileInfo(u"/usr/bin/sudo"_s).isExecutable() || !QFileInfo(u"/usr/bin/ssh-askpass"_s).isExecutable())
                return finish(tr("La version %1 est disponible. Installez sudo et un assistant graphique ssh-askpass, ou utilisez la page GitHub.").arg(r.version));
            bar->hide();
            status->setText(tr("Panacée %1 est disponible pour %2.\n\nLes paquets panacee et panacee-data (%3) seront téléchargés depuis GitHub et vérifiés. Le système vous demandera votre mot de passe administrateur pour les installer.")
                                .arg(r.version, QSysInfo::prettyProductName(), QLocale().formattedDataSize(r.size())));
            install->show();
            cancel->setDefault(true);
            adjustSize();
        });
        connect(install, &QPushButton::clicked, this, [this] {
            install->hide();
            status->setText(tr("Téléchargement et vérification des deux paquets…"));
            bar->setRange(0, 1000);
            bar->show();
            session.download();
        });
        connect(&session, &Session::progress, this, [this](qint64 n, qint64 total) { bar->setValue(int(n * 1000 / total)); });
        connect(&session, &Session::ready, this, [this](const QStringList &files) {
            status->setText(tr("Authentification puis installation par APT…"));
            cancel->setEnabled(false);
            bar->setRange(0, 0);
            auto env = QProcessEnvironment::systemEnvironment();
            env.insert(u"SUDO_ASKPASS"_s, u"/usr/bin/ssh-askpass"_s);
            sudo.setProcessEnvironment(env);
            sudo.setWorkingDirectory(u"/"_s);
            sudo.setStandardInputFile(QProcess::nullDevice());
            sudo.setStandardOutputFile(QProcess::nullDevice());
            sudo.start(u"/usr/bin/sudo"_s, installArguments(files));
        });
        connect(&sudo, &QProcess::errorOccurred, this, [this](QProcess::ProcessError error) {
            if (error == QProcess::FailedToStart) finish(tr("Impossible de démarrer sudo. Utilisez la page GitHub."));
        });
        connect(&sudo, &QProcess::finished, this, [this](int code, QProcess::ExitStatus exit) {
            updated = exit == QProcess::NormalExit && code == 0;
            if (updated)
                finish(tr("Mise à jour installée. Enregistrez votre travail puis relancez Panacée depuis /usr/bin/panacee."));
            else
                finish(tr("Installation annulée ou refusée par le système. Vérifiez vos droits et la disponibilité d'APT.\n%1")
                           .arg(QString::fromLocal8Bit(sudo.readAllStandardError().right(600)).trimmed()));
        });
    }

    void reject() override
    {
        if (sudo.state() == QProcess::NotRunning) QDialog::reject();
    }

private:
    void finish(const QString &text)
    {
        status->setText(text);
        bar->hide();
        install->hide();
        cancel->setText(tr("Fermer"));
        cancel->setEnabled(true);
        adjustSize();
    }

    Session &session;
    QProcess sudo;
    QLabel *status;
    QProgressBar *bar;
    QPushButton *install, *cancel;
};

} // namespace

static constexpr int hour = 60 * 60 * 1000;
static constexpr int day = 24 * hour;
static const QString autoKey = u"miseAJour/automatique"_s;

Monitor::Monitor(QNetworkAccessManager &network, QString installed, QString arch, Distribution system, QObject *parent)
    : QObject(parent), m_network(network), m_installed(std::move(installed)), m_arch(std::move(arch)), m_system(system),
      m_cacheKey(u"miseAJour/controle-%1-%2-%3"_s.arg(int(system)).arg(m_arch, m_installed))
{
    m_timer.setSingleShot(true);
    connect(&m_timer, &QTimer::timeout, this, &Monitor::start);
}

bool Monitor::automatic() const
{
    return QSettings().value(autoKey, true).toBool();
}

void Monitor::setAutomatic(bool enabled)
{
    QSettings().setValue(autoKey, enabled);
    if (enabled)
        return start();
    m_timer.stop();
    m_background.reset();
    emit available({});
}

void Monitor::start()
{
    if (!automatic() || m_updated || m_installed.isEmpty() || m_arch.isEmpty() || m_system == Distribution::Unsupported)
        return;
    // Partager le résultat entre les ouvertures de Panacée, y compris les
    // fenêtres créées par les connecteurs. Ne conserver ni URL ni fichier.
    const auto cache = QSettings().value(m_cacheKey).toStringList();
    const auto age = QDateTime::currentMSecsSinceEpoch() - cache.value(0).toLongLong();
    if (cache.size() == 2 && age >= 0 && age < day) {
        const auto version = QVersionNumber::fromString(cache.at(1));
        emit available(version > QVersionNumber::fromString(m_installed) ? version.toString() : QString());
        m_timer.start(int(day - age));
        return;
    }
    m_background = std::make_unique<Session>(m_network);
    check(*m_background);
}

void Monitor::check(Session &session)
{
    connect(&session, &Session::checked, this, [this, &session] {
        const auto &release = session.release();
        const auto now = QString::number(QDateTime::currentMSecsSinceEpoch());
        QSettings().setValue(m_cacheKey, QStringList{now, release.version});
        emit available(release.packages.isEmpty() ? QString() : release.version);
        if (automatic())
            m_timer.start(day);
    });
    connect(&session, &Session::failed, this, [this] {
        QSettings().remove(m_cacheKey);
        emit available({});
        if (automatic())
            m_timer.start(hour);
    });
    session.check(m_installed, m_arch, m_system);
}

void Monitor::showDialog(QWidget *parent)
{
    if (m_updated) {
        QMessageBox::information(parent, tr("Mise à jour de Panacée"),
                                 tr("La mise à jour est installée. Relancez Panacée depuis /usr/bin/panacee."));
        return;
    }
    // Revalider la publication avant de proposer le téléchargement, même
    // si le bouton provient du résultat d'une vérification précédente.
    m_timer.stop();
    m_background.reset();
    Session session(m_network);
    UpdateDialog dialog(parent, session, m_installed);
    check(session);
    dialog.exec();
    if (dialog.updated) {
        m_updated = true;
        m_timer.stop();
        QSettings().remove(m_cacheKey);
        emit available({});
    } else if (automatic() && !m_timer.isActive()) {
        m_timer.start(hour); // consultation annulée avant la réponse
    }
}

} // namespace Update
