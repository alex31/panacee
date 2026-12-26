// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "checksession.h"
#include "config.h"
#include "dictionarywindow.h"
#include "issuelist.h"
#include <QMainWindow>
#include <QTextCursor>
#include <QTimer>
#include <optional>

class BusyBanner;
class Connector;
class CorrectorEdit;
class CorrectionPreview;
class QFrame;
class QLabel;
class QLineEdit;
class QListWidget;
class QPushButton;
class QStackedWidget;
class QTextBrowser;
class QToolButton;

class CorrectorWindow : public QMainWindow {
    Q_OBJECT
public:
    using ProviderFactory = std::function<std::shared_ptr<Provider>(Config::Engine engine, QString *error)>;
    explicit CorrectorWindow(ProviderFactory factory, QWidget *parent = nullptr);

    bool openFile(const QString &path);
    void setText(const QString &text);
    QString text() const;

    // Mode connecteur : le texte vient d'une autre application et y retourne.
    void attach(Connector *connector);
    void receive(const QString &text, const QString &title, int selectionStart = 0, int selectionLength = 0);

public slots:
    void run(); // avec le moteur actif, ou reformule si une directive est saisie
    void correct(Config::Engine engine); // ce moteur devient l'actif ; arrête une correction en cours

protected:
    void closeEvent(QCloseEvent *event) override;
    void changeEvent(QEvent *event) override;

private:
    friend class TestWindow;
    // Le curseur suit la faute quand le texte bouge ; il ne correspond plus à
    // `issue.error` dès que l'utilisateur a modifié le mot : la faute disparaît alors.
    struct Item {
        int id;
        QTextCursor cursor;
        Issue issue;
        bool optional = false; // typographie ou style, à la demande
        bool valid() const;
    };

    void buildActions();
    void buildUi();
    void loadText(const QString &text);
    bool save();
    bool saveAs();
    bool maybeSave();
    void copyAndClose();
    void sendBack();
    void leaveConnector(const QString &message);
    void openSettings();
    void openDictionary(const QString &word = {}); // sans mot : la sélection ou le mot sous le curseur
    void showEditMenu(const QPoint &position);

    void startCheck();
    QTextCursor activeCursor() const;
    QTextCursor selectedWords() const; // la sélection, étendue aux mots entiers
    std::shared_ptr<Provider> provider(Config::Engine engine, const QString &title);
    void startRewrite(const QString &directive);
    void stop();
    void onChunkChecked(int index, const CheckResult &result);
    // Remarques facultatives, calculées à part sur tout le texte corrigé.
    void startStyle();
    void addStyle(int offset, const QList<Issue> &issues);
    void setStyle(bool on);
    void onRewritten(const QString &rewritten);
    void onFinished(const QString &failure, double cost);
    void showProposal();
    void adoptProposal();
    void closeProposal();

    void refresh();       // retire les fautes périmées et met l'affichage à jour
    void updateMarks();
    bool editedSinceCheck() const;
    void showOverview();
    void updateControls();
    void updateStatus();
    QList<const Item *> shownItems() const;
    QList<const Item *> groupedItems(const Item *sameAs = nullptr) const;
    const Item *currentItem() const;
    void selectItem(int id);
    void step(int direction);
    // Remplace, en une seule étape d'annulation, sans étirer les fautes voisines.
    void apply(QList<std::pair<QTextCursor, QString>> edits);
    void acceptItem(int id);
    void acceptAlternative(int index);
    void acceptAll(const Item *sameAs = nullptr);
    void ignoreItem(int id);
    void learnItem(int id);
    void removeAndAdvance(int id);
    void placeBubble();
    void setZoom(int delta);

    ProviderFactory m_factory;
    CheckSession m_session;
    QList<QTextCursor> m_chunkCursors;
    QList<Item> m_items;
    int m_nextId = 1, m_currentId = 0;
    std::optional<Family> m_filter;
    bool m_checked = false; // une correction complète a eu lieu
    int m_checkRevision = 0; // du texte, au lancement de la correction
    Config::Engine m_checkedWith = Config::Engine::Local;
    Config::Engine m_active = Config::Engine::Local; // celui de Ctrl+K : le dernier utilisé
    std::shared_ptr<Provider> m_local; // gardé : son démarrage prend du temps
    double m_totalCost = 0;
    QString m_message;

    QString m_path;
    bool m_crlf = false;

    Connector *m_connector = nullptr;
    QString m_received; // texte d'origine, tel que l'autre application le connaît
    QTimer m_replyTimeout;

    QString m_original, m_proposal;
    QTextCursor m_checkScope; // partie corrigée ; sans sélection : tout le texte
    QTextCursor m_scope; // zone à reformuler

    std::unique_ptr<DictionaryWindow> m_dictionary; // créée à la première demande

    BusyBanner *m_busy;
    CorrectorEdit *m_edit;
    IssueList *m_list;
    QListWidget *m_filters;
    QLineEdit *m_directive;
    QPushButton *m_withLocal, *m_withAi, *m_done;
    QStackedWidget *m_center;
    CorrectionPreview *m_preview;
    QWidget *m_choices;
    QLabel *m_summary;
    QPushButton *m_togglePreview, *m_review, *m_acceptGroup;
    QWidget *m_proposalPage;
    QTextBrowser *m_proposalView;
    QLabel *m_proposalTitle;
    QToolButton *m_diffToggle;
    QFrame *m_bubble;
    QLabel *m_bubbleTitle, *m_bubbleText, *m_bubbleOthers;
    QPushButton *m_bubbleAccept, *m_bubbleSimilar;
    QLabel *m_counts, *m_state, *m_cost;
    QAction *m_correct, *m_accept, *m_ignore, *m_learn, *m_previous, *m_next, *m_acceptAll;
    QAction *m_style;
    quint64 m_styleRun = 0; // périme les remarques d'une correction précédente
    QAction *m_openAction, *m_saveAction, *m_undo, *m_redo;
};
