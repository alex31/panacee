// SPDX-License-Identifier: GPL-3.0-or-later
// Connecteur d'essai : vrai dialogue avec Firefox (ou WordCraft, avec --wordcraft) et vraie fenêtre,
// mais moteur factice. Corrige « a mangé » et « pomme », applique tout, puis renvoie le texte.
#include "connector.h"
#include "correctorwindow.h"
#include "wordcraft.h"
#include <QApplication>
#include <QJsonDocument>
#include <QPushButton>
#include <QTextStream>
#include <QTimer>
#include <csignal>

using namespace Qt::StringLiterals;

class FakeProvider : public Provider {
public:
    QString name() const override { return u"factice"_s; }
    double cost(const Usage &) const override { return 0; }
    void check(const QString &text, const QString &, CheckCallback done) override
    {
        CheckResult r;
        for (const auto &[error, correction] : {std::pair(u"a mangé"_s, u"ont mangé"_s), std::pair(u"pomme"_s, u"pommes"_s)})
            for (qsizetype p = text.indexOf(error); p >= 0; p = text.indexOf(error, p + 1))
                r.issues << Issue{p, error.size(), error, correction, u"accord"_s, {}};
        QTimer::singleShot(0, &m_context, [=] { done(r); });
    }
    void rewrite(const QString &text, const QString &, RewriteCallback done) override { done({{}, text, {}}); }

private:
    QObject m_context;
};

class TestWindow {
public:
    static void acceptAndSend(CorrectorWindow &w)
    {
        w.acceptAll();
        w.sendBack();
    }
};

int main(int argc, char *argv[])
{
    qputenv("QT_QPA_PLATFORM", "offscreen");
    std::signal(SIGPIPE, SIG_IGN);
    QApplication app(argc, argv);
    CorrectorWindow window([](Config::Engine, QString *) { return std::make_shared<FakeProvider>(); });
    if (app.arguments().contains(u"--wordcraft"_s)) {
        WordCraftConnector document;
        QString error;
        const auto end = [](const QString &message) {
            QTextStream(stdout) << message << Qt::endl;
            QCoreApplication::exit(); // et non quit(), qui demanderait s'il faut abandonner le texte
        };
        if (!document.open(&error)) {
            end(error);
            return 1;
        }
        QObject::connect(&document, &Connector::replaced, &app, [&] { end(u"fait"_s); });
        QObject::connect(&document, &Connector::refused, &app, end);
        window.attach(&document);
        window.receive(document.text(), document.title(), document.selectionStart(), document.selectionLength());
        window.show();
        window.run();
        QTextStream(stdout) << QString::fromUtf8(QJsonDocument(QJsonObject{{u"texte"_s, document.text()}, {u"debut"_s, document.selectionStart()},
                                                                         {u"longueur"_s, document.selectionLength()}}).toJson(QJsonDocument::Compact)) << Qt::endl;
        // Laisse à l'essai le temps de modifier le document avant le retour.
        QTimer::singleShot(400, &window, [&] { TestWindow::acceptAndSend(window); });
        return app.exec();
    }
    ExtensionConnector connector(0, 1);
    window.attach(&connector);
    QObject::connect(&connector, &Connector::textReceived, &window, [&](const QString &text, const QString &title, int start, int length) {
        window.receive(text, title, start, length);
        window.show();
        window.run();
        // Laisse à l'essai le temps de modifier la page avant le retour.
        QTimer::singleShot(400, &window, [&] { TestWindow::acceptAndSend(window); });
    });
    QObject::connect(&connector, &Connector::refused, &app, &QCoreApplication::quit);
    QObject::connect(&connector, &Connector::disconnected, &app, &QCoreApplication::quit);
    return app.exec();
}
