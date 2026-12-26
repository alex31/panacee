// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <QCryptographicHash>
#include <QFile>
#include <QNetworkAccessManager>
#include <QPointer>
#include <QTemporaryDir>
#include <QTimer>
#include <memory>

class QWidget;

namespace Update {

struct Package {
    QString name, architecture, version, fileName;
    QUrl url;
    qint64 size = 0;
    QByteArray sha256;
};

struct Release {
    QString version;
    QList<Package> packages;
    qint64 size() const;
};

enum class Distribution { Ubuntu2604, Debian13, Unsupported };
Distribution distribution(const QString &os, const QString &version);
QString architecture();
Release parse(const QByteArray &json, const QString &installed, const QString &arch, Distribution system, QString *error);
bool packageMatches(const Package &package, const QString &path);
QStringList installArguments(const QStringList &files);

// Une consultation des métadonnées. Le téléchargement ne commence qu'après
// confirmation. Les fichiers restent disponibles pendant la vie de la session.
class Session final : public QObject {
    Q_OBJECT
public:
    explicit Session(QNetworkAccessManager &network);
    ~Session() override;
    void check(const QString &installed, const QString &arch, Distribution system);
    void download();
    const Release &release() const { return m_release; }

signals:
    void checked();
    void failed(const QString &message);
    void progress(qint64 bytes, qint64 total);
    void ready(const QStringList &files);

private:
    void request(const QUrl &url, int redirects = 0);
    void next();
    void consume();
    void fail(const QString &message);
    void stop();

    QNetworkAccessManager &m_network;
    QPointer<QNetworkReply> m_reply;
    QString m_installed, m_arch;
    Distribution m_system = Distribution::Unsupported;
    QByteArray m_json;
    Release m_release;
    std::unique_ptr<QTemporaryDir> m_directory;
    QFile m_output;
    QCryptographicHash m_hash{QCryptographicHash::Sha256};
    QStringList m_files;
    qint64 m_completed = 0;
    int m_index = -1;
};

// Les vérifications automatiques restent silencieuses. Seule une demande
// explicite peut ouvrir la fenêtre de téléchargement et d'installation.
class Monitor final : public QObject {
    Q_OBJECT
public:
    Monitor(QNetworkAccessManager &network, QString installed, QString arch, Distribution system, QObject *parent = nullptr);
    bool automatic() const;
    void setAutomatic(bool enabled);
    void start();
    void showDialog(QWidget *parent);

signals:
    void available(const QString &version); // vide si rien à proposer

private:
    void check(Session &session);
    QNetworkAccessManager &m_network;
    const QString m_installed, m_arch;
    const Distribution m_system;
    const QString m_cacheKey;
    QTimer m_timer;
    std::unique_ptr<Session> m_background;
    bool m_updated = false;
};

} // namespace Update
