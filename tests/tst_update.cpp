// SPDX-License-Identifier: GPL-3.0-or-later
#include "update.h"
#include <QBuffer>
#include <QDateTime>
#include <QDir>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkReply>
#include <QProcess>
#include <QSettings>
#include <QSignalSpy>
#include <QStandardPaths>
#include <QTest>
#include <QTimer>

using namespace Qt::StringLiterals;
using Update::Distribution;

namespace {

const QString base = u"https://github.com/alex31/panacee/releases/download/v1.10.0/"_s;
const QString dataFile = u"panacee-data_1.10.0-0ubuntu1_all.deb"_s;
const QString appFile = u"panacee_1.10.0-0ubuntu1_amd64.deb"_s;
const QString debianData = u"panacee-data_1.10.0-1.debian13_all.deb"_s;
const QString debianApp = u"panacee_1.10.0-1.debian13_amd64.deb"_s;

QJsonObject asset(const QString &name, const QByteArray &bytes = "paquet")
{
    const auto digest = QCryptographicHash::hash(bytes, QCryptographicHash::Sha256).toHex();
    return {{"name", name}, {"state", "uploaded"}, {"browser_download_url", base + name},
            {"size", bytes.size()}, {"digest", "sha256:" + QString::fromLatin1(digest)}};
}

QByteArray release(const QJsonArray &assets, bool prerelease = false, bool draft = false)
{
    return QJsonDocument(QJsonObject{{"tag_name", "v1.10.0"}, {"assets", assets},
                                    {"draft", draft}, {"prerelease", prerelease}}).toJson();
}

struct Answer {
    QByteArray data;
    int status = 200;
    QUrl redirect;
};

class Reply : public QNetworkReply {
public:
    Reply(QObject *owner, const QNetworkRequest &request, const Answer &answer) : QNetworkReply(owner)
    {
        setUrl(request.url());
        setRequest(request);
        setOperation(QNetworkAccessManager::GetOperation);
        open(QIODevice::ReadOnly);
        setAttribute(QNetworkRequest::HttpStatusCodeAttribute, answer.status);
        if (!answer.redirect.isEmpty()) setAttribute(QNetworkRequest::RedirectionTargetAttribute, answer.redirect);
        if (answer.status == 404) setError(QNetworkReply::ContentNotFoundError, u"404"_s);
        QTimer::singleShot(0, this, [this, answer] {
            if (isFinished()) return;
            m_data.setData(answer.data);
            m_data.open(QIODevice::ReadOnly);
            emit readyRead();
            if (!isFinished()) {
                setFinished(true);
                emit finished();
            }
        });
    }
    void abort() override { setFinished(true); }
    qint64 bytesAvailable() const override { return m_data.bytesAvailable() + QNetworkReply::bytesAvailable(); }

protected:
    qint64 readData(char *data, qint64 length) override { return m_data.read(data, length); }

private:
    QBuffer m_data;
};

class Network : public QNetworkAccessManager {
public:
    QList<Answer> answers;
    QList<QUrl> urls;
    bool readOnly = true;

    QNetworkReply *createRequest(Operation op, const QNetworkRequest &request, QIODevice *body) override
    {
        urls << request.url();
        readOnly &= op == GetOperation && !body && !request.hasRawHeader("Authorization");
        return new Reply(this, request, answers.isEmpty() ? Answer{{}, 404, {}} : answers.takeFirst());
    }
};

QByteArray makeDeb(const QString &name, const QString &arch, const QString &version)
{
    QTemporaryDir tmp;
    if (!tmp.isValid() || !QDir(tmp.path()).mkpath(u"source/DEBIAN"_s)) return {};
    QFile control(tmp.filePath(u"source/DEBIAN/control"_s));
    if (!control.open(QIODevice::WriteOnly)) return {};
    control.write("Package: " + name.toUtf8() + "\nArchitecture: " + arch.toUtf8() +
                  "\nVersion: " + version.toUtf8() + "\nMaintainer: Test <test@example.invalid>\nDescription: Paquet test\n");
    control.close();
    QFile package(tmp.filePath(name + u".deb"_s));
    if (QProcess::execute(u"/usr/bin/dpkg-deb"_s, {u"--build"_s, u"--root-owner-group"_s, tmp.filePath(u"source"_s), package.fileName()}) != 0
        || !package.open(QIODevice::ReadOnly)) return {};
    return package.readAll();
}

}

class TestUpdate : public QObject {
    Q_OBJECT
    QTemporaryDir m_settings;

private slots:
    void initTestCase()
    {
        QVERIFY(m_settings.isValid());
        qputenv("XDG_CONFIG_HOME", m_settings.path().toUtf8());
        QCoreApplication::setOrganizationName(u"panacee-test"_s);
        QSettings::setPath(QSettings::NativeFormat, QSettings::UserScope, m_settings.path());
    }

    void init() { QSettings().clear(); }

    void distribution()
    {
        QCOMPARE(Update::distribution(u"debian"_s, u"13"_s), Distribution::Debian13);
        QCOMPARE(Update::distribution(u"debian"_s, u"13.8"_s), Distribution::Debian13);
        QCOMPARE(Update::distribution(u"ubuntu"_s, u"26.04"_s), Distribution::Ubuntu2604);
        QCOMPARE(Update::distribution(u"debian"_s, u"12"_s), Distribution::Unsupported);
        QCOMPARE(Update::distribution(u"debian"_s, u"130"_s), Distribution::Unsupported);
        QCOMPARE(Update::distribution(u"ubuntu"_s, u"24.04"_s), Distribution::Unsupported);
        QCOMPARE(Update::distribution(u"other"_s, u"13"_s), Distribution::Unsupported);
    }

    void distributionMismatch()
    {
        const auto rejected = [](const QJsonArray &assets, Distribution system) {
            QString error;
            const auto result = Update::parse(release(assets), u"1.9.0"_s, u"amd64"_s, system, &error);
            return result.packages.isEmpty() && !error.isEmpty();
        };
        const auto app = asset(debianApp), data = asset(debianData);
        QVERIFY(rejected({app, data}, Distribution::Ubuntu2604));
        QVERIFY(rejected({app, data}, Distribution::Unsupported));
        QVERIFY(rejected({asset(appFile), asset(dataFile)}, Distribution::Debian13));
        QVERIFY(rejected({app, asset(dataFile)}, Distribution::Debian13));
        QVERIFY(rejected({asset(appFile), data}, Distribution::Ubuntu2604));
        QVERIFY(rejected({app, app, data}, Distribution::Debian13));
        QVERIFY(rejected({app, asset(u"panacee-data_1.10.0-2.debian13_all.deb"_s)}, Distribution::Debian13));
        QVERIFY(rejected({asset(u"panacee_1.10.0-1.debian14_amd64.deb"_s), data}, Distribution::Debian13));
    }

    void stableVersion()
    {
        const auto json = release({asset(appFile), asset(dataFile), asset(u"panacee_1.10.0-0ubuntu1_arm64.deb"_s)});
        QString error;
        const auto proposal = Update::parse(json, u"1.9.9"_s, u"amd64"_s, Distribution::Ubuntu2604, &error);
        QVERIFY2(error.isEmpty(), qPrintable(error));
        QCOMPARE(proposal.packages.size(), 2);
        QCOMPARE(proposal.packages[0].name, u"panacee-data"_s);
        QCOMPARE(proposal.packages[1].fileName, appFile);
        QCOMPARE(proposal.size(), 12);
        const auto other = Update::parse(json, u"1.9.9"_s, u"arm64"_s, Distribution::Ubuntu2604, &error);
        QCOMPARE(other.packages.size(), 2);
        QCOMPARE(other.packages[1].architecture, u"arm64"_s);
        for (const auto &current : {u"1.10.0"_s, u"2.0.0"_s}) {
            QVERIFY(Update::parse(json, current, u"amd64"_s, Distribution::Ubuntu2604, &error).packages.isEmpty());
            QVERIFY(error.isEmpty());
        }
    }

    void rejectsIncorrectMetadata()
    {
        const auto app = asset(appFile), data = asset(dataFile);
        const auto rejected = [](const QByteArray &json) {
            QString error;
            const auto result = Update::parse(json, u"1.2.3"_s, u"amd64"_s, Distribution::Ubuntu2604, &error);
            return result.packages.isEmpty() && !error.isEmpty();
        };
        QVERIFY(rejected("not json"));
        QVERIFY(rejected(release({app, data}, true)));
        QVERIFY(rejected(release({app, data}, false, true)));
        QVERIFY(rejected(release({app})));
        QVERIFY(rejected(release({app, app, data})));
        QVERIFY(rejected(release({app, asset(u"panacee-data_1.10.0-0ubuntu2_all.deb"_s)})));
        QVERIFY(rejected(release({data, asset(u"panacee_1.10.0-0ubuntu1_arm64.deb"_s)})));
        QVERIFY(rejected(release({data, asset(u"../"_s + appFile)})));
        QVERIFY(rejected(release({app, data}).replace("v1.10.0", "v1.10.0-beta")));
        QVERIFY(rejected(release({app, data}).replace("https://github.com", "https://example.invalid")));
        QVERIFY(rejected(release({app, data}).replace("sha256:", "absent:")));
        QVERIFY(rejected(release({app, data}).replace("uploaded", "starter")));
        auto tooBig = data;
        tooBig["size"] = 2'000'000'000;
        QVERIFY(rejected(release({app, tooBig})));
    }

    void checkOnlyByRequest()
    {
        Network network;
        network.answers << Answer{release({asset(appFile), asset(dataFile)}), 200, {}};
        Update::Session session(network);
        QSignalSpy checked(&session, &Update::Session::checked);
        QVERIFY(network.urls.isEmpty());
        session.download();
        QVERIFY(network.urls.isEmpty());
        session.check(u"1.9.0"_s, u"amd64"_s, Distribution::Ubuntu2604);
        QVERIFY(checked.wait());
        QCOMPARE(network.urls, QList<QUrl>{QUrl(u"https://api.github.com/repos/alex31/panacee/releases/latest"_s)});
        QVERIFY(network.readOnly);
    }

    void automaticCheck_data()
    {
        QTest::addColumn<QString>("version");
        QTest::addColumn<QByteArray>("metadata");
        QTest::addColumn<QString>("expected");
        const auto pair = QJsonArray{asset(appFile), asset(dataFile)};
        const auto old = u"1.9.9"_s;
        QTest::newRow("nouvelle") << old << release(pair) << u"1.10.0"_s;
        QTest::newRow("identique") << u"1.10.0"_s << release(pair) << QString();
        QTest::newRow("plus ancienne") << u"1.11.0"_s << release(pair) << QString();
        QTest::newRow("autre système") << old << release({asset(debianApp), asset(debianData)}) << QString();
        QTest::newRow("incomplète") << old << release({asset(appFile)}) << QString();
        QTest::newRow("préversion") << old << release(pair, true) << QString();
        QTest::newRow("échec réseau") << old << QByteArray() << QString();
    }

    void automaticCheck()
    {
        QFETCH(QString, version);
        QFETCH(QByteArray, metadata);
        QFETCH(QString, expected);
        Network network;
        if (!metadata.isEmpty())
            network.answers << Answer{metadata, 200, {}};
        Update::Monitor monitor(network, version, u"amd64"_s, Distribution::Ubuntu2604);
        QSignalSpy offered(&monitor, &Update::Monitor::available);
        monitor.start();
        QVERIFY(offered.isEmpty());
        QVERIFY(offered.wait());
        QCOMPARE(offered.first().first().toString(), expected);
        QCOMPARE(network.urls.size(), 1);
        QVERIFY(network.readOnly);
    }

    void automaticCache()
    {
        Network network;
        const auto json = release({asset(appFile), asset(dataFile)});
        network.answers << Answer{json, 200, {}} << Answer{json, 200, {}} << Answer{json, 200, {}};
        const auto target = Distribution::Ubuntu2604;
        Update::Monitor first(network, u"1.9.0"_s, u"amd64"_s, target);
        QSignalSpy checked(&first, &Update::Monitor::available);
        first.start();
        QVERIFY(checked.wait());
        Update::Monitor second(network, u"1.9.0"_s, u"amd64"_s, target);
        QSignalSpy cached(&second, &Update::Monitor::available);
        second.start();
        QCOMPARE(cached.size(), 1);
        QCOMPARE(cached.takeFirst().first().toString(), u"1.10.0"_s);
        QCOMPARE(network.urls.size(), 1);
        // Une nouvelle installation ne réutilise pas l'annonce de l'ancienne.
        Update::Monitor upgraded(network, u"1.10.0"_s, u"amd64"_s, target);
        QSignalSpy current(&upgraded, &Update::Monitor::available);
        upgraded.start();
        QVERIFY(current.wait());
        QVERIFY(current.first().first().toString().isEmpty());
        QCOMPARE(network.urls.size(), 2);
        QSettings settings;
        const auto yesterday = QDateTime::currentDateTimeUtc().addDays(-2).toMSecsSinceEpoch();
        for (const auto &key : settings.allKeys())
            if (key.startsWith(u"miseAJour/controle-"))
                settings.setValue(key, QStringList{QString::number(yesterday), u"1.10.0"_s});
        second.start();
        QVERIFY(cached.wait());
        QCOMPARE(network.urls.size(), 3);
    }

    void automaticOptOut()
    {
        Network network;
        network.answers << Answer{release({asset(appFile), asset(dataFile)}), 200, {}};
        Update::Monitor monitor(network, u"1.9.0"_s, u"amd64"_s, Distribution::Ubuntu2604);
        monitor.setAutomatic(false);
        monitor.start();
        QVERIFY(network.urls.isEmpty());
        monitor.setAutomatic(true);
        QCOMPARE(network.urls.size(), 1);
        QSignalSpy offered(&monitor, &Update::Monitor::available);
        monitor.setAutomatic(false); // la réponse en vol ne doit pas faire réapparaître le bouton
        QCoreApplication::processEvents();
        QCOMPARE(offered.size(), 1);
        QVERIFY(offered.first().first().toString().isEmpty());
        Update::Monitor other(network, u"1.9.0"_s, u"amd64"_s, Distribution::Ubuntu2604);
        other.start();
        QCOMPARE(network.urls.size(), 1);
    }

    void refuseDownload_data()
    {
        QTest::addColumn<QByteArray>("bytes");
        QTest::addColumn<QUrl>("redirect");
        QTest::newRow("empreinte") << QByteArray("PAQUET") << QUrl();
        QTest::newRow("incomplet") << QByteArray("paqu") << QUrl();
        QTest::newRow("trop long") << QByteArray("paquets") << QUrl();
        QTest::newRow("faux deb") << QByteArray("paquet") << QUrl();
        QTest::newRow("http") << QByteArray() << QUrl(u"http://release-assets.githubusercontent.com/asset"_s);
        QTest::newRow("autre domaine") << QByteArray() << QUrl(u"https://example.invalid/asset"_s);
    }

    void refuseDownload()
    {
        QFETCH(QByteArray, bytes);
        QFETCH(QUrl, redirect);
        Network network;
        network.answers << Answer{release({asset(appFile), asset(dataFile)}), 200, {}}
                        << Answer{bytes, redirect.isEmpty() ? 200 : 302, redirect};
        Update::Session session(network);
        QSignalSpy checked(&session, &Update::Session::checked);
        QSignalSpy failed(&session, &Update::Session::failed);
        QSignalSpy ready(&session, &Update::Session::ready);
        session.check(u"1.9.0"_s, u"amd64"_s, Distribution::Ubuntu2604);
        QVERIFY(checked.wait());
        session.download();
        QVERIFY(failed.wait());
        QCOMPARE(ready.size(), 0);
        QCOMPARE(network.urls.size(), 2);
    }

    void verifiedPair_data()
    {
        QTest::addColumn<bool>("debian");
        QTest::newRow("ubuntu-26.04") << false;
        QTest::newRow("debian-13") << true;
    }

    void verifiedPair()
    {
        QFETCH(bool, debian);
        if (!QFileInfo::exists(u"/usr/bin/dpkg-deb"_s)) QSKIP("dpkg-deb absent");
        const auto version = debian ? u"1.10.0-1.debian13"_s : u"1.10.0-0ubuntu1"_s;
        const auto data = makeDeb(u"panacee-data"_s, u"all"_s, version);
        const auto app = makeDeb(u"panacee"_s, u"amd64"_s, version);
        QVERIFY(!data.isEmpty() && !app.isEmpty());
        const auto json = release({asset(appFile, app), asset(debianData, data), asset(debianApp, app), asset(dataFile, data)});
        const QUrl cdn(u"https://release-assets.githubusercontent.com/asset"_s);
        Network network;
        network.answers << Answer{json, 200, {}} << Answer{{}, 302, cdn} << Answer{data, 200, {}} << Answer{app, 200, {}};
        QStringList paths;
        {
            Update::Session session(network);
            QSignalSpy checked(&session, &Update::Session::checked);
            QSignalSpy ready(&session, &Update::Session::ready);
            session.check(u"1.9.0"_s, u"amd64"_s, debian ? Distribution::Debian13 : Distribution::Ubuntu2604);
            QVERIFY(checked.wait());
            QCOMPARE(session.release().packages.at(0).fileName, debian ? debianData : dataFile);
            QCOMPARE(session.release().packages.at(1).fileName, debian ? debianApp : appFile);
            session.download();
            QVERIFY(ready.wait());
            paths = ready.first().first().toStringList();
            QCOMPARE(paths.size(), 2);
            QVERIFY(Update::packageMatches(session.release().packages[0], paths[0]));
            QVERIFY(!Update::packageMatches(session.release().packages[1], paths[0]));
            QCOMPARE(network.urls.size(), 4);
            QCOMPARE(network.urls[1], QUrl(base + (debian ? debianData : dataFile)));
            QCOMPARE(network.urls[2], cdn);
            QCOMPARE(network.urls[3], QUrl(base + (debian ? debianApp : appFile)));
            QVERIFY(network.readOnly);
            const auto args = Update::installArguments(paths);
            QVERIFY(args.contains(u"--askpass"_s) && args.contains(u"--no-remove"_s));
            QCOMPARE(args.last(2), paths);
        }
        for (const auto &path : paths) QVERIFY(!QFileInfo::exists(path));
    }
};

QTEST_GUILESS_MAIN(TestUpdate)
#include "tst_update.moc"
