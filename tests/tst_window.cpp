// SPDX-License-Identifier: GPL-3.0-or-later
#include "config.h"
#include "busybanner.h"
#include "correctoredit.h"
#include "correctionpreview.h"
#include "connector.h"
#include "correctorwindow.h"
#include "dictionarywindow.h"
#include "helpdialog.h"
#include "mailfile.h"
#include "settings.h"
#include "update.h"
#include <QAction>
#include <QClipboard>
#include <QFile>
#include <QFileInfo>
#include <QComboBox>
#include <QFrame>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QMessageBox>
#include <QLineEdit>
#include <QListWidget>
#include <QMenu>
#include <QMenuBar>
#include <QProcess>
#include <QPushButton>
#include <QSettings>
#include <QStackedWidget>
#include <QStandardPaths>
#include <QTabWidget>
#include <QTemporaryDir>
#include <QScopeGuard>
#include <QTest>
#include <QTextBrowser>
#include <QTextBlock>
#include <QTimer>
#include <QToolButton>
#include <unistd.h>

using namespace Qt::StringLiterals;

// Moteur factice : corrige quelques mots connus, réécrit en majuscules.
class FakeProvider : public Provider {
public:
    int delay = 0;
    QString failure;
    QStringList contexts, texts;
    QString name() const override { return u"factice"_s; }
    double cost(const Usage &u) const override { return double(u.output); }
    void check(const QString &text, const QString &context, CheckCallback done) override
    {
        contexts << context;
        texts << text;
        CheckResult r;
        r.failure = failure;
        r.usage.output = 1;
        const std::tuple<QString, QString, QString> known[] = {
            {u"a mangé"_s, u"ont mangé"_s, u"accord"_s}, {u"pomme"_s, u"pommes"_s, u"accord"_s},
            {u"sèches"_s, u"mouillées"_s, u"sens"_s},    {u"Panassée"_s, u"Panacée"_s, u"orthographe"_s}};
        for (const auto &[error, correction, category] : known)
            for (qsizetype p = text.indexOf(error); p >= 0; p = text.indexOf(error, p + 1))
                r.issues << Issue{p, error.size(), error, correction, category, u"<b>règle</b>"_s};
        QTimer::singleShot(delay, &m_context, [=] { done(r); });
    }
    void rewrite(const QString &text, const QString &, RewriteCallback done) override
    {
        RewriteResult r;
        r.failure = failure;
        r.text = text.toUpper();
        QTimer::singleShot(delay, &m_context, [=] { done(r); });
    }

private:
    QObject m_context;
};

class TestWindow : public QObject {
    Q_OBJECT
    QTemporaryDir m_dir;
    std::shared_ptr<FakeProvider> m_fake;
    std::unique_ptr<CorrectorWindow> m_w;
    QList<Config::Engine> m_engines;

    void checkText(const QString &text)
    {
        m_w->setText(text);
        m_w->run();
        QTRY_VERIFY(!m_w->m_session.running());
    }

private slots:
    void initTestCase()
    {
        // Rien ne doit toucher à la vraie configuration de l'utilisateur.
        qputenv("XDG_CONFIG_HOME", m_dir.path().toUtf8());
        QCoreApplication::setOrganizationName(u"panacee"_s);
        QCoreApplication::setApplicationName(u"panacee"_s);
        QSettings::setPath(QSettings::NativeFormat, QSettings::UserScope, m_dir.path());
        QVERIFY(Config::apiKeyPath().startsWith(m_dir.path()));
    }
    void init()
    {
        QSettings().clear();
        m_engines.clear();
        m_fake = std::make_shared<FakeProvider>();
        m_w = std::make_unique<CorrectorWindow>([this](Config::Engine e, QString *) { m_engines << e; return m_fake; });
        m_w->show();
    }
    void cleanup()
    {
        m_w->m_edit->document()->setModified(false);
        m_w.reset();
    }

    void updateButton()
    {
        auto *button = m_w->findChild<QPushButton *>(u"miseAJour"_s);
        auto *manual = m_w->findChild<QAction *>(u"verifierMisesAJour"_s);
        auto *automatic = m_w->findChild<QAction *>(u"misesAJourAutomatiques"_s);
        auto *updates = m_w->findChild<Update::Monitor *>();
        QVERIFY(button && button->isHidden());
        QVERIFY(manual && manual->isEnabled() && automatic && automatic->isChecked());
        QVERIFY(updates);
        updates->available(u"1.2.3"_s);
        QVERIFY(button->isVisible() && button->isEnabled());
        QVERIFY(button->toolTip().contains(u"GitHub"));
        QVERIFY(button->toolTip().contains(u"1.2.3"));
        updates->available({});
        QVERIFY(button->isHidden());
        updates->available(u"1.2.3"_s);
        automatic->trigger();
        QVERIFY(!updates->automatic());
        QVERIFY(button->isHidden() && manual->isEnabled());
    }

    void helpFromEditor()
    {
        const QString text = u"Voici mon texte."_s;
        m_w->setText(text);
        m_w->m_edit->selectAll();
        m_w->activateWindow();
        m_w->m_edit->setFocus();
        QVERIFY(QTest::qWaitForWindowActive(m_w.get()));
        QTest::keyClick(m_w->m_edit, Qt::Key_F1);
        auto *help = m_w->findChild<HelpDialog *>();
        QVERIFY(help && help->isVisible() && !help->isModal());
        auto *page = help->findChild<QTextBrowser *>();
        auto *search = help->findChild<QLineEdit *>();
        auto *topics = help->findChild<QListWidget *>();
        QVERIFY(page && search && topics);
        QVERIFY(page->toPlainText().contains(u"Corriger en local"));
        QVERIFY(page->toPlainText().contains(u"Passer en revue"));
        // Qt peut déclarer une boîte non modale active avant le transfert du focus.
        QTRY_VERIFY(topics->hasFocus());
        QTest::keyClick(topics, Qt::Key_F, Qt::ControlModifier);
        QTRY_VERIFY(search->hasFocus());
        search->setText(u"ctrl + maj + entree"_s);
        QVERIFY(page->toPlainText().contains(u"Ctrl+Maj+Entrée"));
        QVERIFY(!page->toPlainText().contains(u"Premiers pas"));
        search->setText(u"double clic"_s);
        QVERIFY(page->toPlainText().contains(u"double-clic"));
        search->setText(u"zzzzzzz"_s);
        QVERIFY(page->toPlainText().contains(u"Aucun résultat"));
        search->clear();
        QVERIFY(page->toPlainText().contains(u"Premiers pas"));
        QTest::keyClick(search, Qt::Key_Escape);
        QTRY_VERIFY(!help->isVisible());
        QCOMPARE(m_w->m_edit->textCursor().selectedText(), text);
        QVERIFY(!m_w->m_edit->document()->isModified());
        QVERIFY(m_engines.isEmpty());
    }

    void helpMenuDuringReview()
    {
        checkText(u"Une pomme."_s);
        QVERIFY(m_w->m_preview->isVisible());
        QMenu *menu = nullptr;
        for (auto *action : m_w->menuBar()->actions())
            if (action->text().remove(u'&') == u"Aide")
                menu = action->menu();
        QVERIFY(menu);
        QVERIFY(menu->actions().contains(m_w->findChild<QAction *>(u"verifierMisesAJour"_s)));
        QCOMPARE(menu->actions().first()->shortcut(), QKeySequence(Qt::Key_F1));
        m_w->activateWindow();
        m_w->m_preview->setFocus();
        QTRY_VERIFY(m_w->m_preview->hasFocus());
        QTest::keyClick(m_w->m_preview, Qt::Key_F1);
        auto *help = m_w->findChild<HelpDialog *>();
        QVERIFY(help && help->isVisible());
        auto *page = help->findChild<QTextBrowser *>();
        QVERIFY(page->toPlainText().contains(u"Premiers pas"));
        menu->actions().at(1)->trigger();
        QVERIFY(page->toPlainText().contains(u"Ctrl+K"));
        QVERIFY(page->toPlainText().contains(u"F7"));
        menu->actions().at(2)->trigger();
        QCOMPARE(m_w->findChildren<HelpDialog *>().size(), 1);
        QVERIFY(page->toPlainText().contains(u"Clic gauche"));
        QVERIFY(page->toPlainText().contains(u"Clic droit"));
        auto *topics = help->findChild<QListWidget *>();
        QTRY_VERIFY(topics->hasFocus());
        QTest::keyClick(topics, Qt::Key_Escape);
        QTRY_VERIFY(!help->isVisible());
        QVERIFY(m_w->m_preview->isVisible());
        QCOMPARE(m_w->text(), u"Une pomme."_s);
        QCOMPARE(m_fake->texts.size(), 1);
    }

    void dictionaryHelp()
    {
        DictionaryWindow dictionary(m_dir.filePath(u"absente.sqlite"_s));
        dictionary.show();
        dictionary.activateWindow();
        QVERIFY(QTest::qWaitForWindowActive(&dictionary));
        QTest::keyClick(dictionary.m_search, Qt::Key_F1);
        auto *help = dictionary.findChild<HelpDialog *>();
        QVERIFY(help && help->isVisible());
        auto *page = help->findChild<QTextBrowser *>();
        QVERIFY(page->toPlainText().contains(u"Alt+4"));
        QVERIFY(page->toPlainText().contains(u"cooccurrences"));
        auto *topics = help->findChild<QListWidget *>();
        QTRY_VERIFY(topics->hasFocus());
        QTest::keyClick(topics, Qt::Key_F, Qt::ControlModifier);
        QTRY_VERIFY(help->findChild<QLineEdit *>()->hasFocus());
        help->close();
        QVERIFY(dictionary.isVisible());
    }

    void apiKeyFile()
    {
        QString error;
        QCOMPARE(Config::apiKey(), QString());
        QVERIFY(!Settings::createProvider(Config::Engine::Ai, &error));
        QVERIFY(!error.isEmpty());
        QVERIFY(Config::saveApiKey(u"abc"_s, &error));
        QCOMPARE(Config::apiKey(), u"abc"_s);
        const auto others = QFile::ReadGroup | QFile::WriteGroup | QFile::ReadOther | QFile::WriteOther;
        QVERIFY(!(QFileInfo(Config::apiKeyPath()).permissions() & others));
        QVERIFY(Settings::createProvider(Config::Engine::Ai, &error));
        QVERIFY(Config::saveApiKey({}, &error));
        QVERIFY(!QFile::exists(Config::apiKeyPath()));
    }
    void bilingualSelectionOffline()
    {
        QString error;
        m_w->m_local = Settings::createProvider(Config::Engine::Local, &error);
        QVERIFY2(m_w->m_local, qPrintable(error));
        const QString outside = u"Les enfants joue ici. "_s;
        const QString selected = u"😀 Les documents que le guide a signé sont ici. The files on the table is ready."_s;
        m_w->setText(outside + selected);
        QTextCursor c(m_w->m_edit->document());
        c.setPosition(outside.size());
        c.movePosition(QTextCursor::End, QTextCursor::KeepAnchor);
        m_w->m_edit->setTextCursor(c);
        m_w->m_withLocal->click();
        QTRY_VERIFY_WITH_TIMEOUT(!m_w->m_session.running(), 15000);
        QVERIFY(m_engines.isEmpty());
        QCOMPARE(m_w->m_items.size(), 2);
        m_w->acceptAll();
        QCOMPARE(m_w->text(), outside + u"😀 Les documents que le guide a signés sont ici. The files on the table are ready."_s);
        m_w->m_edit->undo();
        QCOMPARE(m_w->text(), outside + selected);
    }
    void checkAcceptUndo()
    {
        const QString t = u"Les enfants a mangé les pomme.\nRoutes sèches !"_s;
        checkText(t);
        QCOMPARE(m_w->m_items.size(), 3);
        m_w->m_review->click();
        QVERIFY(m_w->m_bubble->isVisible());
        QVERIFY(m_w->m_bubbleText->text().contains(u"&lt;b&gt;"_s)); // le HTML du modèle est neutralisé
        m_w->m_accept->trigger();
        QCOMPARE(m_w->text(), u"Les enfants ont mangé les pomme.\nRoutes sèches !"_s);
        QCOMPARE(m_w->currentItem()->issue.error, u"pomme"_s); // passe à la suivante
        m_w->m_ignore->trigger();
        QCOMPARE(m_w->currentItem()->issue.error, u"sèches"_s);
        m_w->m_accept->trigger();
        QCOMPARE(m_w->text(), u"Les enfants ont mangé les pomme.\nRoutes mouillées !"_s);
        QVERIFY(m_w->m_items.isEmpty());
        m_w->m_edit->undo();
        m_w->m_edit->undo();
        QCOMPARE(m_w->text(), t);
    }
    void overviewBeforeAnyChange()
    {
        const QString t = u"😀 Les enfants a mangé les pomme.\nRoutes\u00a0sèches !"_s;
        m_w->setText(t);
        m_w->m_withLocal->click();
        QTRY_VERIFY(!m_w->m_session.running());
        auto *preview = m_w->m_preview;
        QVERIFY(preview->isVisible() && preview->isReadOnly());
        QVERIFY(!m_w->m_bubble->isVisible());
        QVERIFY(m_w->m_review->isVisible() && m_w->m_review->isEnabled());
        QVERIFY(m_w->m_acceptGroup->isVisible() && m_w->m_acceptGroup->isEnabled());
        QVERIFY(!m_w->m_accept->isEnabled());
        QCOMPARE(m_w->text(), t);
        QVERIFY(!m_w->m_edit->document()->isModified());
        QVERIFY(!m_w->m_edit->document()->isUndoAvailable());
        QStringList errors, labels;
        int lastFrame = 0;
        for (auto block = preview->document()->begin(); block.isValid(); block = block.next()) {
            for (auto it = block.begin(); !it.atEnd(); ++it) {
                const auto f = it.fragment().charFormat();
                if (f.underlineStyle() == QTextCharFormat::WaveUnderline) {
                    errors << it.fragment().text();
                    QVERIFY(f.underlineColor().red() > f.underlineColor().green());
                }
                if (f.objectType() >= QTextFormat::UserObject) {
                    labels << f.stringProperty(QTextFormat::UserProperty);
                    lastFrame = it.fragment().position();
                }
            }
        }
        QCOMPARE(errors, QStringList({u"a mangé"_s, u"pomme"_s, u"sèches"_s}));
        QCOMPARE(labels, QStringList({u"ont mangé"_s, u"pommes"_s, u"mouillées"_s}));
        preview->selectAll();
        preview->copy();
        QCOMPARE(QApplication::clipboard()->text(), t);
        QTextCursor c(preview->document());
        c.setPosition(lastFrame);
        preview->setTextCursor(c);
        const QPoint begin = preview->cursorRect(c).center();
        c.movePosition(QTextCursor::NextCharacter);
        const QPoint end = preview->cursorRect(c).center();
        QVERIFY(end.x() - begin.x() > 10);
        QTest::mouseClick(preview->viewport(), Qt::LeftButton, Qt::NoModifier, (begin + end) / 2);
        QTRY_VERIFY(m_w->m_bubble->isVisible());
        QCOMPARE(m_w->currentItem()->issue.error, u"sèches"_s);
        QCOMPARE(m_w->m_edit->extraSelections().size(), 3);
        QCOMPARE(m_w->m_edit->extraSelections().last().format.underlineStyle(), QTextCharFormat::WaveUnderline);
        m_w->m_togglePreview->click();
        QVERIFY(preview->isVisible());
        m_w->m_togglePreview->click();
        QVERIFY(m_w->m_edit->isVisible() && !m_w->m_bubble->isVisible());
        QCOMPARE(m_w->text(), t);
        QCOMPARE(m_fake->texts.size(), 1);
        checkText(u"Tout va bien."_s);
        QVERIFY(!preview->isVisible() && !m_w->m_choices->isVisible());
        QVERIFY(m_w->m_edit->extraSelections().isEmpty());
    }
    void identicalCorrectionsOnly()
    {
        const QString t = u"Une pomme. Une pomme. Une pomme. Une pomme. Une pomme."_s;
        // La première occurrence est hors sélection.
        m_w->receive(t, {}, 11, t.size() - 11);
        m_w->run();
        QTRY_VERIFY(!m_w->m_session.running());
        QCOMPARE(m_w->m_items.size(), 4);
        m_w->m_items[1].issue.correction = u"poire"_s;
        m_w->m_items[3].issue.category = u"sens"_s;
        m_w->refresh();
        m_w->m_review->click();
        QVERIFY(m_w->m_bubbleSimilar->isVisible());
        QVERIFY(m_w->m_bubbleSimilar->text().contains(u'2'));
        m_w->m_bubbleSimilar->click();
        QCOMPARE(m_w->text(), u"Une pomme. Une pommes. Une pomme. Une pommes. Une pomme."_s);
        QCOMPARE(m_w->m_items.size(), 2);
        QCOMPARE(m_w->currentItem()->issue.correction, u"poire"_s);
        QVERIFY(!m_w->m_bubbleSimilar->isVisible());
        m_w->m_edit->undo();
        QCOMPARE(m_w->text(), t);
    }
    void selectionInPreview()
    {
        const QString privatePart = u"Une pomme. 😀\u2060\ufffc\n"_s;
        const QString middle = u"Ma pomme et la pomme."_s;
        const QString t = privatePart + middle + u" Une autre pomme."_s;
        checkText(t);
        auto *preview = m_w->m_preview;
        preview->selectAll();
        preview->copy();
        QCOMPARE(QApplication::clipboard()->text(), t);
        const auto displayed = preview->toPlainText();
        QTextCursor c(preview->document());
        c.setPosition(displayed.indexOf(u"Ma "_s));
        c.setPosition(displayed.indexOf(u" Une autre"_s), QTextCursor::KeepAnchor);
        preview->setTextCursor(c);
        preview->copy();
        QCOMPARE(QApplication::clipboard()->text(), middle);
        m_w->m_withAi->click(); // moteur factice, seule la partie sélectionnée lui parvient
        QTRY_VERIFY(!m_w->m_session.running());
        QCOMPARE(m_fake->texts.last(), middle);
        QCOMPARE(m_w->m_items.size(), 2);
        QTextCursor label(preview->document());
        label.setPosition(preview->toPlainText().lastIndexOf(QChar::ObjectReplacementCharacter));
        label.movePosition(QTextCursor::NextCharacter, QTextCursor::KeepAnchor);
        preview->setTextCursor(label);
        QCOMPARE(m_w->activeCursor().selectedText(), u"pomme"_s);
        m_w->m_acceptGroup->click();
        QCOMPARE(m_w->text(), privatePart + u"Ma pommes et la pommes. Une autre pomme."_s);
    }
    void overviewKeyboard()
    {
        m_w->activateWindow();
        QVERIFY(QTest::qWaitForWindowActive(m_w.get()));
        checkText(u"Une pomme. Une pomme."_s);
        QTest::keyClick(m_w->m_preview, Qt::Key_Down, Qt::AltModifier);
        QVERIFY(m_w->m_bubble->isVisible());
        QTest::keyClick(m_w->m_edit, Qt::Key_Escape);
        QVERIFY(m_w->m_preview->isVisible());
        QTest::keyClick(m_w->m_preview, Qt::Key_Return, Qt::ControlModifier | Qt::ShiftModifier);
        QCOMPARE(m_w->text(), u"Une pommes. Une pommes."_s);
        QTest::keyClick(m_w->m_edit, Qt::Key_Z, Qt::ControlModifier);
        QCOMPARE(m_w->text(), u"Une pomme. Une pomme."_s);
    }
    void reviewOneAtATime()
    {
        checkText(u"Une pomme, une pomme, une pomme."_s);
        m_w->m_next->trigger();
        QVERIFY(m_w->m_bubbleSimilar->isVisible());
        m_w->m_ignore->trigger();
        m_w->m_bubbleAccept->click();
        QCOMPARE(m_w->text(), u"Une pomme, une pommes, une pomme."_s);
        QVERIFY(!m_w->m_bubbleSimilar->isVisible());
        m_w->m_togglePreview->click();
        QCOMPARE(m_w->m_preview->toPlainText(), u"Une pomme, une pommes, une pomme\u2060\ufffc."_s);
        m_w->m_acceptGroup->click();
        QCOMPARE(m_w->text(), u"Une pomme, une pommes, une pommes."_s);
        QVERIFY(m_w->m_edit->isVisible() && !m_w->m_choices->isVisible());
    }
    void acceptAllIsOneUndo()
    {
        const QString t = u"Il a mangé une pomme, elle a mangé une pomme."_s;
        checkText(t);
        m_w->m_acceptAll->trigger();
        QCOMPARE(m_w->text(), u"Il ont mangé une pommes, elle ont mangé une pommes."_s);
        m_w->m_edit->undo();
        QCOMPARE(m_w->text(), t);
    }
    void filter()
    {
        checkText(u"Une pomme, routes sèches."_s);
        m_w->m_filter = Family::Meaning;
        m_w->refresh();
        QCOMPARE(m_w->shownItems().size(), 1);
        QCOMPARE(m_w->m_preview->toPlainText().count(QChar::ObjectReplacementCharacter), 1);
        m_w->m_acceptAll->trigger(); // ne touche que ce qui est affiché
        QCOMPARE(m_w->text(), u"Une pomme, routes mouillées."_s);
        m_w->m_filters->setCurrentRow(2);
        checkText(u"Une pomme."_s);
        QCOMPARE(m_w->shownItems().size(), 1);
        QCOMPARE(m_w->m_filters->currentRow(), 0);
    }
    void editingKeepsPositions()
    {
        checkText(u"Une pomme et une pomme."_s);
        QCOMPARE(m_w->m_items.size(), 2);
        QTextCursor c(m_w->m_edit->document());
        c.insertText(u"Voici : "_s);
        QCOMPARE(m_w->m_items.size(), 2);
        c.setPosition(m_w->m_items[0].cursor.selectionStart() + 2);
        c.insertText(u"X"_s); // mot modifié : sa faute disparaît
        QCOMPARE(m_w->m_items.size(), 1);
        m_w->acceptItem(m_w->m_items[0].id);
        QCOMPARE(m_w->text(), u"Voici : Une poXmme et une pommes."_s);
    }
    void editingDuringCheck()
    {
        m_fake->delay = 50;
        m_w->setText(u"Une pomme."_s);
        m_w->run();
        QTextCursor c(m_w->m_edit->document());
        c.insertText(u"Oui. "_s);
        QTRY_VERIFY(!m_w->m_session.running());
        QCOMPARE(m_w->m_items.size(), 1);
        m_w->m_review->click();
        m_w->m_accept->trigger();
        QCOMPARE(m_w->text(), u"Oui. Une pommes."_s);
    }
    // Écrire pendant et après la correction : aucune lettre ne doit se perdre.
    void typingWhileCheckEnds_data()
    {
        QTest::addColumn<bool>("style");
        QTest::newRow("langue") << false;
        QTest::newRow("style") << true;
    }
    void typingWhileCheckEnds()
    {
        QFETCH(bool, style);
        if (style)
            m_w->m_style->trigger();
        m_fake->delay = 60;
        m_w->setText(style ? u"Il faut monter en haut. "_s : u"Une pomme. "_s);
        m_w->m_edit->setFocus();
        m_w->m_edit->moveCursor(QTextCursor::End);
        m_w->run();
        const QString typed = u"Je continue."_s;
        for (const QChar c : typed) {
            QTest::keyClicks(m_w->focusWidget(), QString(c));
            QTest::qWait(20);
        }
        QTRY_VERIFY(!m_w->m_session.running() && !m_w->m_items.isEmpty());
        QVERIFY(m_w->text().endsWith(typed));
        QCOMPARE(m_w->m_center->currentWidget(), m_w->m_edit);
        // L'aperçu reste à un clic.
        QVERIFY(m_w->m_togglePreview->isVisible());
        m_w->m_togglePreview->click();
        QCOMPARE(m_w->m_center->currentWidget(), m_w->m_preview);
    }
    void longTextIsSplitWithContext()
    {
        QString t;
        for (int i = 0; i < 100; ++i)
            t += u"Voici une pomme rouge sur la table du salon.\n\n"_s;
        checkText(t);
        QVERIFY(m_fake->contexts.size() >= 3);
        QVERIFY(m_fake->contexts.first().isEmpty());
        QVERIFY(!m_fake->contexts.last().isEmpty());
        QCOMPARE(m_w->m_items.size(), 100);
        m_w->m_acceptAll->trigger();
        QCOMPARE(m_w->text(), QString(t).replace(u"pomme"_s, u"pommes"_s));
    }
    void checkSelectionOnly()
    {
        const QString quoted = u"\n> Une pomme citée."_s, reply = u"Bonjour. Ma pomme verte."_s;
        m_w->setText(u"Une pomme avant. "_s + reply + quoted);
        QTextCursor c(m_w->m_edit->document());
        c.setPosition(19); // au milieu de « Bonjour » : la sélection s'étend au mot
        c.setPosition(17 + int(reply.size()), QTextCursor::KeepAnchor);
        m_w->m_edit->setTextCursor(c);
        QCOMPARE(m_w->m_state->text(), u"Seule la sélection sera corrigée."_s);
        m_fake->contexts.clear();
        m_fake->texts.clear();
        m_w->run();
        QTRY_VERIFY(!m_w->m_session.running());
        QCOMPARE(m_fake->texts, QStringList{reply}); // rien d'autre n'est transmis
        QCOMPARE(m_fake->contexts.join(QString()), QString());
        QCOMPARE(m_w->m_items.size(), 1);
        QVERIFY(m_w->m_state->text().contains(u"élection"_s));
        // L'autre moteur reprend la même partie, même si le curseur a bougé.
        m_w->m_edit->moveCursor(QTextCursor::Start);
        m_fake->texts.clear();
        m_w->m_withAi->click();
        QTRY_VERIFY(!m_w->m_session.running());
        QCOMPARE(m_fake->texts, QStringList{reply});
        m_w->acceptAll();
        QCOMPARE(m_w->text(), u"Une pomme avant. Bonjour. Ma pommes verte."_s + quoted);
        m_w->m_edit->moveCursor(QTextCursor::Start);
        QVERIFY(!m_w->m_state->text().contains(u"sera corrigée"_s));
        m_w->run();
        QTRY_VERIFY(!m_w->m_session.running());
        QVERIFY(m_w->m_items.size() >= 2); // sans sélection : tout le texte
    }
    void receivedSelection()
    {
        m_w->receive(u"Une pomme. Une pomme."_s, u"x"_s, 11, 10);
        m_fake->texts.clear();
        m_w->run();
        QTRY_VERIFY(!m_w->m_session.running());
        QCOMPARE(m_fake->texts, QStringList{u"Une pomme."_s});
        QCOMPARE(m_w->m_items.size(), 1);
        QCOMPARE(m_w->m_items[0].cursor.selectionStart(), 15);
        m_w->receive(u"Une"_s, u"x"_s, 2, 5000); // valeurs hors limites sans danger
        m_w->receive(u"Une"_s, u"x"_s, 50, 5);
        m_w->m_edit->document()->setModified(false);
    }
    void engineChoice() // un bouton par moteur ; Ctrl+K et F7 reprennent le dernier utilisé
    {
        const auto bold = [&] { return QList{m_w->m_withLocal->font().bold(), m_w->m_withAi->font().bold()}; };
        QCOMPARE(m_w->m_active, Config::Engine::Local); // par défaut, rien ne part sur le réseau
        QVERIFY(!m_w->m_withLocal->isEnabled());        // pas de texte
        m_w->setText(u"Une pomme.\nUne pomme."_s);
        const int width = m_w->m_withLocal->width();
        m_w->activateWindow();
        m_w->m_edit->setFocus();
        QVERIFY(QTest::qWaitForWindowActive(m_w.get())); // sans quoi les raccourcis dorment
        m_fake->delay = 30;
        QTest::keyClick(m_w->m_edit, Qt::Key_K, Qt::ControlModifier); // curseur en début de ligne : rien ne doit s'effacer
        QVERIFY(m_w->m_session.running());
        QCOMPARE(m_w->text(), u"Une pomme.\nUne pomme."_s);
        QCOMPARE(m_w->m_withLocal->text(), u"Arrêter"_s);
        QVERIFY(m_w->m_withLocal->isEnabled() && !m_w->m_withAi->isEnabled());
        QTRY_VERIFY(!m_w->m_session.running());
        QCOMPARE(m_engines, QList{Config::Engine::Local});
        QVERIFY(m_w->m_state->text().contains(u"peuvent subsister"_s));
        m_w->m_withAi->click();
        QCOMPARE(m_w->m_withAi->text(), u"Arrêter"_s);
        QTRY_VERIFY(!m_w->m_session.running());
        QCOMPARE(m_engines.last(), Config::Engine::Ai);
        QVERIFY(m_w->m_withLocal->isVisible() && m_w->m_withLocal->isEnabled() && m_w->m_withAi->isVisible() && m_w->m_withAi->isEnabled());
        QCOMPARE(bold(), QList({false, true}));
        QTest::keyClick(m_w->m_edit, Qt::Key_F7);
        QCOMPARE(m_w->m_checkedWith, Config::Engine::Ai);
        QTest::keyClick(m_w->m_edit, Qt::Key_K, Qt::ControlModifier); // une seconde fois : arrête
        QVERIFY(!m_w->m_session.running());
        m_w->m_withLocal->click();
        QTRY_VERIFY(!m_w->m_session.running());
        QCOMPARE(m_w->m_checkedWith, Config::Engine::Local);
        QCOMPARE(bold(), QList({true, false}));
        QCOMPARE(m_w->m_withLocal->width(), width);
        m_w->m_directive->setText(u"plus poli"_s); // une directive passe toujours par l'IA
        m_w->run();
        QCOMPARE(m_w->m_withAi->text(), u"Arrêter"_s);
        QTRY_COMPARE(m_w->m_center->currentIndex(), 1);
        CorrectorWindow other([this](Config::Engine, QString *) { return m_fake; });
        QCOMPARE(other.m_active, Config::Engine::Local); // on ouvre toujours en local
    }
    void alternatives()
    {
        checkText(u"Une pomme sèches."_s);
        m_w->m_items[0].issue.alternatives = {u"poire"_s, u"prune"_s};
        m_w->m_items[1].issue.correction = m_w->m_items[1].issue.error; // sans remède
        m_w->refresh();
        QCOMPARE(m_w->m_preview->toPlainText().count(QChar::ObjectReplacementCharacter), 1);
        m_w->m_review->click();
        QVERIFY(m_w->m_bubbleOthers->text().contains(u"prune"_s));
        m_w->acceptAlternative(1);
        QCOMPARE(m_w->text(), u"Une prune sèches."_s);
        QVERIFY(!m_w->m_accept->isEnabled());
        m_w->acceptAll();
        QCOMPARE(m_w->text(), u"Une prune sèches."_s);
        QCOMPARE(m_w->m_items.size(), 1);
    }
    void personalWord()
    {
        checkText(u"Panassée et Panassée."_s);
        m_w->m_review->click();
        m_w->m_learn->trigger();
        QVERIFY(m_w->m_items.isEmpty());
        checkText(u"Panassée."_s);
        QVERIFY(m_w->m_items.isEmpty());
    }
    void styleIsOptional()
    {
        const QString t = u"Il faut monter en haut  avec la pomme !"_s;
        const auto count = [&](bool optional) {
            return std::count_if(m_w->m_items.begin(), m_w->m_items.end(), [&](const auto &i) { return i.optional == optional; });
        };
        checkText(t);
        QCOMPARE(count(true), 0); // éteint par défaut
        QVERIFY(m_w->m_filters->item(4)->isHidden());
        m_w->m_style->trigger();
        QTRY_VERIFY(count(true) >= 2);
        QVERIFY(!m_w->m_filters->item(4)->isHidden());
        QVERIFY(Settings::styleEnabled());
        QCOMPARE(count(false), 1);
        // « Tout corriger » : la langue et la typographie, jamais le style d'office.
        m_w->acceptAll();
        QCOMPARE(m_w->text(), u"Il faut monter en haut avec la pommes\u202F!"_s);
        QCOMPARE(count(true), 1);
        QVERIFY(familyOf(m_w->m_items[0].issue) == Family::Style);
        m_w->m_style->trigger();
        QCOMPARE(m_w->m_items.size(), 0);
    }
    void styleYieldsToLanguage()
    {
        Settings::setStyleEnabled(true);
        m_w->m_style->setChecked(true);
        m_fake->delay = 60; // la réponse du moteur arrive après les remarques de style
        checkText(u"Une pomme, une autre pomme, encore une pomme  verte et une pomme."_s);
        QTest::qWait(200);
        for (const auto &a : m_w->m_items)
            for (const auto &b : m_w->m_items)
                QVERIFY(&a == &b || a.cursor.selectionEnd() <= b.cursor.selectionStart() || b.cursor.selectionEnd() <= a.cursor.selectionStart());
        m_w->setText(u"Un autre texte."_s);
        QTest::qWait(100);
        QCOMPARE(m_w->m_items.size(), 0);
        Settings::setStyleEnabled(false);
    }
    void styleSettings()
    {
        Style::Options o = Settings::styleOptions();
        QVERIFY(o.typography && o.pleonasms && !o.repetitions && o.longSentenceWords == 40);
        o.repetitions = true;
        o.longSentenceWords = 25;
        Settings::setStyleOptions(o);
        QVERIFY(Settings::styleOptions().repetitions);
        SettingsDialog dialog;
        dialog.accept(); // sans rien toucher : rien ne change
        QVERIFY(Settings::styleOptions().repetitions);
        QCOMPARE(Settings::styleOptions().longSentenceWords, 25);
    }
    void stopDiscardsAnswer()
    {
        m_fake->delay = 50;
        m_w->setText(u"Une pomme."_s);
        m_w->run();
        m_w->stop();
        QTest::qWait(120);
        QVERIFY(m_w->m_items.isEmpty());
        QVERIFY(!m_w->m_checked);
    }
    void busyBannerFollowsWork()
    {
        QVERIFY(m_w->m_busy->isHidden());
        m_fake->delay = 50;
        for (const QString &directive : {QString(), u"plus poli"_s}) {
            m_w->setText(u"Une pomme."_s);
            m_w->m_directive->setText(directive);
            m_w->run();
            QVERIFY(m_w->m_busy->isVisible());
            QCOMPARE(m_w->cursor().shape(), Qt::BusyCursor);
            QTRY_VERIFY(m_w->m_busy->isHidden());
            QCOMPARE(m_w->cursor().shape(), Qt::ArrowCursor);
        }
        m_w->closeProposal();
        m_w->run();
        m_w->stop();
        QVERIFY(m_w->m_busy->isHidden());
        m_fake->failure = u"panne"_s;
        m_w->run();
        QTRY_VERIFY(m_w->m_busy->isHidden());
    }
    void failureIsNotSuccess()
    {
        m_fake->failure = u"crédit épuisé"_s;
        checkText(u"Une pomme."_s);
        QVERIFY(m_w->m_state->text().contains(u"crédit épuisé"_s));
        QVERIFY(!m_w->m_checked);
    }
    void rewriteWholeText()
    {
        const QString t = u"\nBonjour,\n\nmerci.\n"_s;
        m_w->setText(t);
        m_w->m_directive->setText(u"plus fort"_s);
        QCOMPARE(m_w->m_withAi->text(), u"Reformuler avec l'IA"_s);
        QCOMPARE(m_w->m_withLocal->text(), u"Corriger en local"_s);
        m_w->run();
        QTRY_COMPARE(m_w->m_center->currentIndex(), 1);
        QCOMPARE(m_w->text(), t); // rien ne change avant accord
        m_w->m_diffToggle->setChecked(true);
        m_w->adoptProposal();
        QCOMPARE(m_w->text(), t.toUpper()); // blancs de bord conservés
        QVERIFY(m_w->m_directive->text().isEmpty());
        QVERIFY(!m_w->m_edit->isReadOnly());
        QCOMPARE(Settings::directives(), QStringList{u"plus fort"_s});
        m_w->m_edit->undo();
        QCOMPARE(m_w->text(), t);
    }
    void rewriteSelectionThenReject()
    {
        m_w->setText(u"un deux trois"_s);
        QTextCursor c(m_w->m_edit->document());
        c.setPosition(3);
        c.setPosition(7, QTextCursor::KeepAnchor);
        m_w->m_edit->setTextCursor(c);
        m_w->m_directive->setText(u"x"_s);
        m_w->run();
        QTRY_COMPARE(m_w->m_center->currentIndex(), 1);
        QCOMPARE(m_w->m_proposal, u"DEUX"_s);
        m_w->closeProposal();
        QCOMPARE(m_w->text(), u"un deux trois"_s);
        m_w->run();
        QTRY_COMPARE(m_w->m_center->currentIndex(), 1);
        m_w->adoptProposal();
        QCOMPARE(m_w->text(), u"un DEUX trois"_s);
    }
    void fileRoundTrip()
    {
        // Espace insécable, CRLF et caractère hors du plan de base doivent survivre.
        const QByteArray content = u"Il dit\u00A0: «\u00A0pomme\u00A0» 😀\r\nfin\r\n"_s.toUtf8();
        const QString path = m_dir.filePath(u"essai.txt"_s);
        QFile f(path);
        QVERIFY(f.open(QIODevice::WriteOnly) && f.write(content) > 0);
        f.close();
        QVERIFY(m_w->openFile(path));
        QVERIFY(m_w->save());
        QVERIFY(f.open(QIODevice::ReadOnly));
        QCOMPARE(f.readAll(), content);
        f.close();
        m_w->run();
        QTRY_COMPARE(m_w->m_items.size(), 1);
        m_w->m_review->click();
        m_w->m_accept->trigger();
        QVERIFY(m_w->save());
        QVERIFY(f.open(QIODevice::ReadOnly));
        QCOMPARE(f.readAll(), QByteArray(content).replace("pomme", "pommes"));
    }
    void dictionaryWords_data()
    {
        QTest::addColumn<int>("position");
        QTest::addColumn<QString>("word");
        QTest::newRow("début") << 0 << u"L'arbre"_s;
        QTest::newRow("milieu") << 4 << u"L'arbre"_s;
        QTest::newRow("trait d'union") << 12 << u"porte-monnaie"_s;
        QTest::newRow("après la virgule") << 7 << u"L'arbre"_s;
        QTest::newRow("hors d'un mot") << 25 << QString();
        QTest::newRow("fin") << 30 << u"été"_s;
    }
    void dictionaryWords()
    {
        QFETCH(int, position);
        QTEST(DictionaryWindow::wordAt(u"L'arbre, « porte-monnaie » ! été"_s, position), "word");
    }
    void dictionary()
    {
        // Le mot sous le curseur, puis la sélection ; la conjugaison ne demande que le lexique.
        m_w->setText(u"Nous mangeons du pain."_s);
        QTextCursor c(m_w->m_edit->document());
        c.setPosition(8);
        m_w->m_edit->setTextCursor(c);
        QAction *open = nullptr;
        for (QAction *a : m_w->findChildren<QAction *>())
            if (a->shortcut() == QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_D))
                open = a;
        QVERIFY(open);
        open->trigger();
        DictionaryWindow *d = m_w->m_dictionary.get();
        QVERIFY(d && d->isVisible());
        QCOMPARE(d->m_text, u"mangeons"_s);
        QCOMPARE(d->m_verb, u"manger"_s);
        QVERIFY(d->m_tabs->isTabEnabled(DictionaryWindow::Conjugation));
        QVERIFY(d->view(DictionaryWindow::Conjugation)->toPlainText().contains(u"nous mangeons"_s));
        c.setPosition(0);
        c.setPosition(4, QTextCursor::KeepAnchor);
        m_w->m_edit->setTextCursor(c);
        open->trigger();
        QCOMPARE(m_w->m_dictionary.get(), d); // la même fenêtre resert
        QCOMPARE(d->m_text, u"Nous"_s);

        // Chaque mot affiché mène à sa fiche, et l'historique y ramène.
        d->look(u"finir"_s);
        emit d->view(DictionaryWindow::Conjugation)->wordClicked(u"chantait"_s);
        QCOMPARE(d->m_verb, u"chanter"_s);
        d->m_back->trigger();
        QCOMPARE(d->m_verb, u"finir"_s);
        d->m_forward->trigger();
        QCOMPARE(d->m_verb, u"chanter"_s);
        QVERIFY(!d->m_forward->isEnabled());

        // Un vrai clic sur un mot du tableau, puis le retour au clavier.
        WordView *table = d->view(DictionaryWindow::Conjugation);
        d->activateWindow();
        QVERIFY(QTest::qWaitForWindowActive(d));
        QTest::keyClick(d, Qt::Key_3, Qt::AltModifier);
        QCOMPARE(d->m_tabs->currentIndex(), int(DictionaryWindow::Conjugation));
        table->setFocus();
        const auto click = [&](const QString &word) {
            QTextCursor at = table->document()->find(word);
            at.setPosition(at.selectionStart() + 2);
            QTest::mouseClick(table->viewport(), Qt::LeftButton, {}, table->cursorRect(at).center());
        };
        QCOMPARE(d->m_verb, u"chanter"_s);
        click(u"chantons"_s);
        QCOMPARE(d->m_text, u"chantons"_s);
        QTest::keyClick(table, Qt::Key_Left, Qt::AltModifier);
        QCOMPARE(d->m_text, u"chantait"_s);
        QTest::keyClick(table, Qt::Key_D); // taper lance une recherche
        QCOMPARE(d->m_search->text(), u"d"_s);

        // Clic droit sur « pain ».
        QTextCursor pain = m_w->m_edit->document()->find(u"pain"_s);
        pain.setPosition(pain.selectionStart() + 1);
        QString label;
        QTimer::singleShot(100, this, [&] {
            if (auto *menu = qobject_cast<QMenu *>(QApplication::activePopupWidget())) {
                label = menu->actions().first()->text();
                menu->actions().first()->trigger();
                menu->close();
            }
        });
        m_w->showEditMenu(m_w->m_edit->cursorRect(pain).center());
        QCOMPARE(label, u"Chercher « pain » dans les dictionnaires"_s);
        QCOMPARE(d->m_text, u"pain"_s);

        m_w->m_edit->document()->setModified(false);
        m_w->close();
        QVERIFY(!d->isVisible());
    }
    void dictionaryWithoutDatabase()
    {
        DictionaryWindow d(m_dir.filePath(u"absente.sqlite"_s));
        d.show();
        d.look(u"arbre"_s);
        QVERIFY(d.view(DictionaryWindow::Definitions)->toPlainText().contains(u"construire.sh"_s));
        QVERIFY(!d.m_tabs->isTabEnabled(DictionaryWindow::Synonyms));
        d.look(u"arriva"_s);
        QCOMPARE(d.m_verb, u"arriver"_s);
        QCOMPARE(d.m_tabs->currentIndex(), int(DictionaryWindow::Conjugation));
    }
    void connector_data()
    {
        QTest::addColumn<QByteArray>("reply");
        QTest::addColumn<bool>("closed");
        QTest::newRow("accepté") << QByteArray(R"({"type":"fait"})") << true;
        QTest::newRow("refusé") << QByteArray(R"({"type":"erreur","message":"Champ modifié."})") << false;
        QTest::newRow("Firefox fermé") << QByteArray() << false;
    }
    void connector()
    {
        QFETCH(QByteArray, reply);
        QFETCH(bool, closed);
        int in[2], out[2];
        QVERIFY(!pipe(in) && !pipe(out));
        const auto send = [&](const QByteArray &json) {
            const quint32 n = quint32(json.size());
            const QByteArray f = QByteArray(reinterpret_cast<const char *>(&n), 4) + json;
            for (char c : f) // octet par octet : le découpage des lectures ne doit rien changer
                QCOMPARE(::write(in[1], &c, 1), 1);
        };
        ExtensionConnector link(in[0], out[1]);
        m_w->attach(&link);
        connect(&link, &Connector::textReceived, m_w.get(), [&](const QString &t, const QString &title, int start, int length) {
            m_w->receive(t, title, start, length);
            m_w->run();
        });
        send(QJsonDocument(QJsonObject{{u"type"_s, u"corriger"_s}, {u"texte"_s, u"Été : une pomme.\nFin"_s},
                                       {u"titre"_s, u"Courriel"_s}}).toJson());
        QTRY_COMPARE(m_w->m_items.size(), 1);
        m_w->m_review->click();
        m_w->m_accept->trigger();
        m_w->sendBack();
        quint32 n = 0;
        QCOMPARE(::read(out[0], &n, 4), 4);
        QByteArray json(n, 0);
        QCOMPARE(::read(out[0], json.data(), n), ssize_t(n));
        const QJsonArray changes = QJsonDocument::fromJson(json).object()[u"modifications"].toArray();
        QCOMPARE(changes.size(), 1);
        QCOMPARE(changes[0][u"debut"].toInt(), 15);
        QCOMPARE(changes[0][u"longueur"].toInt(), 0);
        QCOMPARE(changes[0][u"texte"].toString(), u"s"_s);
        QVERIFY(m_w->isVisible()); // on attend la confirmation
        if (reply.isEmpty()) ::close(in[1]); else send(reply);
        if (closed) {
            QTRY_VERIFY(!m_w->isVisible());
        } else {
            QTRY_VERIFY(!m_w->m_connector);
            QVERIFY(m_w->isVisible());
            QCOMPARE(m_w->text(), u"Été : une pommes.\nFin"_s); // rien n'est perdu
            QVERIFY(!m_w->m_edit->isReadOnly());
            QCOMPARE(m_w->m_done->text(), u"Copier et fermer"_s);
            for (auto *box : m_w->findChildren<QMessageBox *>()) box->close();
        }
        if (!reply.isEmpty()) ::close(in[1]);
        ::close(in[0]); ::close(out[0]); ::close(out[1]);
    }
    void copyAndCloseFreesTheBrowser()
    {
        int in[2], out[2];
        QVERIFY(!pipe(in) && !pipe(out));
        ExtensionConnector link(in[0], out[1]);
        m_w->attach(&link);
        m_w->receive(u"Une pomme."_s, u"Page"_s);
        m_w->show();
        m_w->copyAndClose();
        QVERIFY(!m_w->isVisible());
        QCOMPARE(QApplication::clipboard()->text(), u"Une pomme."_s);
        QVERIFY(!link.connected());
        char c;
        QCOMPARE(::read(out[0], &c, 1), 0); // canal fermé : l'extension accepte une nouvelle correction
        ::close(in[0]); ::close(in[1]); ::close(out[0]); ::close(out[1]);
    }
    void mailFile_data()
    {
        QTest::addColumn<QString>("mail");
        QTest::addColumn<QString>("own");
        QTest::newRow("simple") << u"Une pomme.\n"_s << u"Une pomme.\n"_s;
        QTest::newRow("sans saut final") << u"Une pomme"_s << u"Une pomme"_s;
        QTest::newRow("citation, réponse intercalée, signature")
            << u"Bonjour,\n\nLe mar. 12 mai 2026,\nUntel <u@x.fr> a écrit :\n\n> une pomme\n> deux\nMa pomme\n> une pomme\n\nEncore une pomme\n-- \nMoi, une pomme\n"_s
            << u"Bonjour,\n\nMa pomme\n\nEncore une pomme\n"_s;
        QTest::newRow("deux points qui sont à moi") << u"Je réponds :\n\n> une pomme\nUne pomme"_s << u"Je réponds :\n\nUne pomme"_s;
        QTest::newRow("message transféré") << u"Une pomme.\n\nDébut du message transféré :\n\nDate: hier\n\nUne pomme."_s << u"Une pomme.\n\n"_s;
        QTest::newRow("début de ligne après citation") << u"> x\npomme rouge\n"_s << u"pomme rouge\n"_s;
    }
    void mailFile()
    {
        QFETCH(QString, mail);
        QFETCH(QString, own);
        const QString path = m_dir.filePath(u"tmpmsg.0x1"_s);
        const auto write = [&](const QString &t) { QFile f(path); QVERIFY(f.open(QIODevice::WriteOnly)); f.write(t.toUtf8()); f.setPermissions(QFile::ReadOwner | QFile::WriteOwner); };
        const auto read = [&] { QFile f(path); return f.open(QIODevice::ReadOnly) ? QString::fromUtf8(f.readAll()) : QString(); };
        write(mail);
        MailFile file(u"Claws Mail"_s);
        QString error;
        QVERIFY(file.open(path, &error));
        QCOMPARE(file.text(), own);
        m_w->attach(&file);
        m_w->receive(file.text(), u"Message"_s);
        QCOMPARE(m_w->m_done->text(), u"Remplacer dans Claws Mail"_s);
        m_w->run();
        QTRY_VERIFY(!m_w->m_session.running());
        m_w->acceptAll();
        m_w->sendBack();
        QTRY_VERIFY(!m_w->isVisible());
        QString expected = mail; // seules mes lignes changent
        QStringList lines = expected.split(u'\n');
        const QStringList mine = own.split(u'\n');
        bool forwarded = false, signature = false;
        for (QString &l : lines) {
            forwarded |= l.startsWith(u"Début du message"_s);
            signature |= l == u"-- "_s;
            if (!forwarded && !signature && !l.startsWith(u'>') && mine.contains(l)) l.replace(u"pomme"_s, u"pommes"_s);
        }
        QCOMPARE(read(), lines.join(u'\n'));
        QCOMPARE(QFile::permissions(path) & (QFile::ReadGroup | QFile::ReadOther), QFile::Permissions());
    }
    void mailFileEdits()
    {
        const QString path = m_dir.filePath(u"tmpmsg.0x2"_s);
        const auto apply = [&](const QString &mail, const QList<Issue> &changes) {
            QFile f(path); if (!f.open(QIODevice::WriteOnly)) return QString(); f.write(mail.toUtf8()); f.close();
            MailFile file(u"Claws Mail"_s); QString error;
            if (!file.open(path, &error) || !file.replace(changes, &error)) return error;
            return f.open(QIODevice::ReadOnly) ? QString::fromUtf8(f.readAll()) : QString();
        };
        const auto change = [](qsizetype start, qsizetype length, const QString &t) { Issue i; i.start = start; i.length = length; i.correction = t; return i; };
        QCOMPARE(apply(u"ab\n> q\ncd"_s, {change(5, 0, u"!"_s)}), u"ab\n> q\ncd!"_s);
        QCOMPARE(apply(u"ab\n> q\ncd"_s, {change(3, 0, u"X"_s)}), u"ab\n> q\nXcd"_s);
        QCOMPARE(apply(u"ab\n> q\ncd"_s, {change(0, 0, u"X"_s), change(2, 0, u"Y"_s)}), u"XabY\n> q\ncd"_s);
        QCOMPARE(apply(u"ab\n> q\ncd"_s, {change(1, 3, u"-"_s)}), u"a-> q\nd"_s); // la citation reste
        QVERIFY(apply(u"ab"_s, {change(1, 9, u"X"_s)}).startsWith(u"Position"_s));
        // Fichier disparu ou changé pendant la correction : rien n'est écrit.
        QFile f(path); QVERIFY(f.open(QIODevice::WriteOnly)); f.write("Une pomme"); f.close();
        MailFile file(u"Claws Mail"_s); QString error;
        QVERIFY(file.open(path, &error));
        QVERIFY(QFile::remove(path));
        QVERIFY(!file.replace({change(0, 0, u"X"_s)}, &error));
        QVERIFY(!QFile::exists(path));
        QVERIFY(f.open(QIODevice::WriteOnly)); f.write("\xE9t\xE9"); f.close();
        QVERIFY(!file.open(path, &error)); // pas de l'UTF-8
    }
    void clawsSettings()
    {
        const QByteArray home = qgetenv("HOME");
        QTemporaryDir temporary;
        qputenv("HOME", temporary.path().toUtf8());
        const auto restore = qScopeGuard([&] { qputenv("HOME", home); });
        QCOMPARE(Settings::clawsConnector(), Settings::Claws::Missing);
        QVERIFY(QDir().mkpath(temporary.filePath(u".claws-mail"_s)));
        QFile f(temporary.filePath(u".claws-mail/clawsrc"_s));
        const auto write = [&](const QByteArray &t) { QVERIFY(f.open(QIODevice::WriteOnly)); f.write(t); f.close(); };
        const auto read = [&] { f.open(QIODevice::ReadOnly); const QByteArray t = f.readAll(); f.close(); return t; };
        QString error, editor;
        const QByteArray original = "[Common]\nmail_x=1\next_editor_command=gvim -f '%s'\nmime_y=\xE9\n\n[Autre]\nz=2\n";
        write(original);
        QCOMPARE(Settings::clawsConnector(&editor), Settings::Claws::Off);
        QCOMPARE(editor, u"gvim -f '%s'"_s);
        if (!Settings::setClawsConnector(true, &error)) QSKIP("Claws Mail est ouvert");
        QCOMPARE(Settings::clawsConnector(), Settings::Claws::On);
        QVERIFY(read().contains("/panacee' --message '%s'\nmime_y=\xE9\n\n[Autre]\nz=2\n"));
        QVERIFY(Settings::setClawsConnector(false, &error));
        QCOMPARE(read(), original); // rien d'autre n'a bougé
        editor.clear();
        write("[Common]\next_editor_command=gedit '%s'\n");
        Settings::clawsConnector(&editor);
        QVERIFY(editor.isEmpty()); // réglage d'origine : pas de question à poser
        write("[Common]\na=1\n");
        QVERIFY(Settings::setClawsConnector(true, &error));
        QCOMPARE(Settings::clawsConnector(), Settings::Claws::On);
    }
    void libreOfficeSettings()
    {
        // Un LibreOffice plus récent que tout autre, dont l'installateur d'extensions est factice.
        QTemporaryDir temporary;
        const QString home = temporary.path();
        QHash<const char *, QByteArray> saved;
        for (const auto &[name, value] : {std::pair("HOME", home), std::pair("XDG_CONFIG_HOME", home + u"/config"_s),
                                          std::pair("XDG_DATA_HOME", home + u"/donnees"_s), std::pair("PATH", home + u"/lo:/usr/bin:/bin"_s)}) {
            saved[name] = qgetenv(name);
            qputenv(name, value.toUtf8());
        }
        const auto restore = qScopeGuard([&] {
            for (auto it = saved.cbegin(); it != saved.cend(); ++it)
                it->isNull() ? qunsetenv(it.key()) : qputenv(it.key(), *it);
        });
        const auto write = [&](const QString &path, const QByteArray &text, bool program = false) {
            QDir().mkpath(QFileInfo(path).path());
            QFile f(path);
            QVERIFY(f.open(QIODevice::WriteOnly));
            f.write(text);
            if (program)
                f.setPermissions(f.permissions() | QFile::ExeOwner);
        };
        const QString list = home + u"/config/libreoffice/4/user/uno_packages/cache/uno_packages.pmap"_s;
        write(home + u"/lo/bootstraprc"_s, "[Bootstrap]\nProductKey=LibreOffice 99.1\n");
        write(home + u"/lo/lo"_s, "#!/bin/sh\n", true);
        write(list, "");
        write(home + u"/lo/unopkg"_s, "#!/bin/sh\ncase $1 in add) echo connecteur-libreoffice@panacee > \"" + list.toUtf8()
                  + "\";; remove) : > \"" + list.toUtf8() + "\";; esac\n", true);

        QString error;
        QVERIFY(Settings::libreOfficeConnector() == Settings::LibreOffice::Off);
        if (QProcess::execute(u"pgrep"_s, {u"-u"_s, QString::number(getuid()), u"-x"_s, u"soffice.bin"_s}) == 0)
            QSKIP("LibreOffice est ouvert : l'installation est refusée, comme prévu.");
        QVERIFY(!Settings::setLibreOfficeConnector(true, &error)); // sans Python
        QVERIFY(error.contains(u"python3-uno"_s));
        write(home + u"/lo/pythonloader.py"_s, "");
        QVERIFY2(Settings::setLibreOfficeConnector(true, &error), qPrintable(error));
        QVERIFY(Settings::libreOfficeConnector() == Settings::LibreOffice::On);
        QSettings().setValue(u"libreoffice/extension"_s, u"ancienne"_s);
        QVERIFY(Settings::libreOfficeConnector() == Settings::LibreOffice::Outdated);
        write(home + u"/donnees/panacee/programme"_s, "/ailleurs\n"); // l'extension d'une autre Panacée
        QVERIFY(Settings::libreOfficeConnector() == Settings::LibreOffice::Off);
        QVERIFY(Settings::setLibreOfficeConnector(false, &error));
        QVERIFY(Settings::libreOfficeConnector() == Settings::LibreOffice::Off);
        QVERIFY(!QFile::exists(home + u"/donnees/panacee/programme"_s));
    }
    void extensionManifest()
    {
        const QByteArray home = qgetenv("HOME");
        QTemporaryDir temporary;
        qputenv("HOME", temporary.path().toUtf8());
        const auto restore = qScopeGuard([&] { qputenv("HOME", home); });
        Settings::refreshExtensionManifest();
        QVERIFY(!QFile::exists(Settings::extensionManifestPath())); // jamais activé : on ne crée rien
        QVERIFY(QDir().mkpath(QFileInfo(Settings::extensionManifestPath()).path()));
        QFile f(Settings::extensionManifestPath());
        const QString program = QCoreApplication::applicationDirPath() + u"/panacee-connecteur"_s;
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write(QJsonDocument(QJsonObject{{u"path"_s, program}, {u"allowed_extensions"_s, QJsonArray{u"connecteur-firefox@panacee"_s}}}).toJson());
        f.close();
        Settings::refreshExtensionManifest();
        QVERIFY(f.open(QIODevice::ReadOnly));
        QVERIFY(f.readAll().contains("connecteur-thunderbird@panacee"));
    }
    void copyAndCloseKeepsNbsp()
    {
        m_w->setText(u"Oui\u00A0!"_s);
        m_w->copyAndClose();
        QCOMPARE(QApplication::clipboard()->text(), u"Oui\u00A0!"_s);
        QVERIFY(!m_w->isVisible());
    }
};

QTEST_MAIN(TestWindow)
#include "tst_window.moc"
