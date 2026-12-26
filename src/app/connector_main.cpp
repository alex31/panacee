// SPDX-License-Identifier: GPL-3.0-or-later
// Programme lancé par l'extension de Firefox ou de Thunderbird : une fenêtre par texte à corriger.
#include "connector.h"
#include "correctorwindow.h"
#include "settings.h"
#include <QApplication>
#include <QIcon>
#include <csignal>
#include <sys/wait.h>
#include <unistd.h>

using namespace Qt::StringLiterals;

int main(int argc, char *argv[])
{
    // Firefox et Thunderbird tuent le programme qu'ils ont lancé dès qu'ils se ferment. La fenêtre vit
    // donc dans un processus détaché, pour qu'un texte en cours ne soit jamais perdu.
    const pid_t child = fork();
    if (child > 0) {
        close(STDIN_FILENO);
        close(STDOUT_FILENO);
        int status = 0;
        waitpid(child, &status, 0);
        return WIFEXITED(status) ? WEXITSTATUS(status) : 1;
    }
    if (child == 0)
        setsid();
    std::signal(SIGPIPE, SIG_IGN);

    QApplication app(argc, argv);
    app.setOrganizationName(u"panacee"_s);
    app.setApplicationName(u"panacee"_s);
    app.setApplicationDisplayName(u"Panacée"_s);
    app.setApplicationVersion(QString::fromLatin1(PANACEE_VERSION));
    app.setDesktopFileName(u"panacee"_s);
    app.setWindowIcon(QIcon::fromTheme(u"panacee"_s, QIcon::fromTheme(u"tools-check-spelling"_s)));

    ExtensionConnector connector(STDIN_FILENO, STDOUT_FILENO);
    CorrectorWindow window(&Settings::createProvider);
    window.attach(&connector);
    app.setQuitOnLastWindowClosed(false); // rien n'est affiché avant l'arrivée du texte
    QObject::connect(&connector, &Connector::textReceived, &window, [&](const QString &text, const QString &title, int start, int length) {
        app.setQuitOnLastWindowClosed(true);
        window.receive(text, title, start, length);
        window.show();
        window.raise();
        window.activateWindow();
        window.run();
    });
    QObject::connect(&connector, &Connector::disconnected, &app, [&] {
        if (!window.isVisible())
            app.quit();
    });
    return app.exec();
}
