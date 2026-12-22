// SPDX-License-Identifier: GPL-3.0-or-later
#include "correctorwindow.h"
#include "settings.h"
#include <QApplication>
#include <QClipboard>
#include <QCommandLineParser>
#include <QIcon>
#include <QTimer>

using namespace Qt::StringLiterals;

int main(int argc, char *argv[])
{
    QApplication app(argc, argv);
    app.setApplicationName(u"panacee"_s);
    app.setOrganizationName(u"panacee"_s);
    app.setApplicationDisplayName(u"Panacée"_s);
    app.setApplicationVersion(u"0.1.0"_s);
    app.setDesktopFileName(u"panacee"_s);
    app.setWindowIcon(QIcon::fromTheme(u"panacee"_s, QIcon::fromTheme(u"tools-check-spelling"_s)));

    QCommandLineParser parser;
    parser.setApplicationDescription(QObject::tr("Correcteur français et anglais"));
    parser.addHelpOption();
    parser.addVersionOption();
    const QCommandLineOption clipboard({u"p"_s, u"presse-papiers"_s},
                                       QObject::tr("Charge le contenu du presse-papiers."));
    const QCommandLineOption check({u"c"_s, u"corriger"_s},
                                   QObject::tr("Lance la correction dès l'ouverture (envoie le texte au moteur)."));
    parser.addOptions({clipboard, check});
    parser.addPositionalArgument(u"fichier"_s, QObject::tr("Texte à ouvrir"), u"[fichier]"_s);
    parser.process(app);

    CorrectorWindow window(&Settings::createProvider);
    window.show();
    const QStringList files = parser.positionalArguments();
    // Différé : sous Wayland, le presse-papiers n'est lisible qu'une fois la fenêtre active.
    QTimer::singleShot(files.isEmpty() && parser.isSet(clipboard) ? 300 : 0, &window, [&] {
        if (!files.isEmpty()) {
            if (!window.openFile(files.first()))
                return;
        } else if (parser.isSet(clipboard)) {
            window.setText(QApplication::clipboard()->text());
        }
        if (parser.isSet(check))
            window.run();
    });
    return app.exec();
}
