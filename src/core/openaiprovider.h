// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "provider.h"
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QUrl>

class OpenAiProvider : public Provider {
public:
    struct Config {
        QString apiKey;
        QString model = QStringLiteral("gpt-6.2-sol");
        QString effort = QStringLiteral("low");
        QUrl baseUrl = QUrl(QStringLiteral("https://api.openai.com/v1"));
        int timeoutMs = 180'000;
    };
    explicit OpenAiProvider(Config config);

    QString name() const override;
    void check(const QString &text, const QString &context, CheckCallback done) override;
    void rewrite(const QString &text, const QString &directive, RewriteCallback done) override;
    double cost(const Usage &usage) const override;

    // Exposées pour les tests.
    static QJsonObject checkRequest(const Config &config, const QString &text, const QString &context);
    static QJsonObject rewriteRequest(const Config &config, const QString &text, const QString &directive);
    static CheckResult parseCheck(const QJsonObject &response, const QString &text);
    static RewriteResult parseRewrite(const QJsonObject &response);

private:
    // Appelle `done(réponse, échec)` ; `échec` est vide si le serveur a répondu normalement.
    void post(const QJsonObject &request, std::function<void(const QJsonObject &, const QString &)> done);

    Config m_config;
    QNetworkAccessManager m_network;
};
