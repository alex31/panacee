// SPDX-License-Identifier: GPL-3.0-or-later
#include "correctorwindow.h"
#include "dictionarywindow.h"
#include "mailfile.h"
#include "settings.h"
#include "wordcraft.h"
#include <QApplication>
#include <QClipboard>
#include <QCommandLineParser>
#include <QIcon>
#include <QLibraryInfo>
#include <QMessageBox>
#include <QTimer>
#include <QTranslator>

using namespace Qt::StringLiterals;

int main(int argc, char *argv[])
{
    QApplication app(argc, argv);
    app.setApplicationName(u"panacee"_s);
    app.setOrganizationName(u"panacee"_s);
    app.setApplicationDisplayName(u"Panacée"_s);
    app.setApplicationVersion(QString::fromLatin1(PANACEE_VERSION));
    app.setDesktopFileName(u"panacee"_s);
    app.setWindowIcon(QIcon::fromTheme(u"panacee"_s, QIcon::fromTheme(u"tools-check-spelling"_s)));

    // Panacée parle français : les boutons et menus fournis par Qt aussi.
    QTranslator qt;
    if (qt.load(u"qtbase_fr"_s, QLibraryInfo::path(QLibraryInfo::TranslationsPath)))
        app.installTranslator(&qt);

    QCommandLineParser parser;
    parser.setApplicationDescription(QObject::tr("Correcteur français et anglais"));
    parser.addHelpOption();
    parser.addVersionOption();
    const QCommandLineOption clipboard({u"p"_s, u"presse-papiers"_s},
                                       QObject::tr("Charge le contenu du presse-papiers."));
    const QCommandLineOption check({u"c"_s, u"corriger"_s},
                                   QObject::tr("Lance la correction dès l'ouverture (envoie le texte au moteur)."));
    const QCommandLineOption dictionary(u"dictionnaire"_s, QObject::tr("Ouvre les dictionnaires, au besoin sur le mot donné."));
    const QCommandLineOption message(u"message"_s, QObject::tr("Corrige un message de Claws Mail, puis lui rend la main."));
    const QCommandLineOption wordCraft(u"wordcraft"_s, QObject::tr("Corrige le document ouvert dans WordCraft."));
    parser.addOptions({clipboard, check, dictionary, message, wordCraft});
    parser.addPositionalArgument(u"fichier"_s, QObject::tr("Texte à ouvrir"), u"[fichier]"_s);
    parser.process(app);

    if (parser.isSet(dictionary)) {
        DictionaryWindow window;
        window.show();
        window.look(parser.positionalArguments().join(u' '));
        return app.exec();
    }

    CorrectorWindow window(&Settings::createProvider);
    if (parser.isSet(message)) {
        MailFile mail(u"Claws Mail"_s);
        QString error;
        if (!mail.open(parser.positionalArguments().value(0), &error))
            QMessageBox::warning(nullptr, QObject::tr("Message"), error);
        else if (mail.text().trimmed().isEmpty())
            QMessageBox::information(nullptr, QObject::tr("Message"), QObject::tr("Il n'y a pas encore de texte à corriger dans ce message."));
        else {
            window.attach(&mail);
            window.receive(mail.text(), QObject::tr("Message"));
            window.show();
            window.run();
            return app.exec();
        }
        return 0; // le message n'a pas changé
    }
    if (parser.isSet(wordCraft)) {
        WordCraftConnector document;
        QString error;
        if (!document.open(&error)) {
            QMessageBox::information(nullptr, u"WordCraft"_s, error);
            return 0;
        }
        window.attach(&document);
        window.receive(document.text(), document.title(), document.selectionStart(), document.selectionLength());
        window.show();
        window.run();
        return app.exec();
    }
    Settings::refreshExtensionManifest();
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
