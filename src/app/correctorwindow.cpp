// SPDX-License-Identifier: GPL-3.0-or-later
#include "correctorwindow.h"
#include "busybanner.h"
#include "connector.h"
#include "correctoredit.h"
#include "correctionpreview.h"
#include "helpdialog.h"
#include "settings.h"
#include "update.h"
#include <QApplication>
#include <QClipboard>
#include <QCloseEvent>
#include <QEventLoopLocker>
#include <QCompleter>
#include <QFileDialog>
#include <QFileInfo>
#include <QFrame>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QLocale>
#include <QMenu>
#include <QMenuBar>
#include <QMessageBox>
#include <QPainter>
#include <QPointer>
#include <QPushButton>
#include <QRegularExpression>
#include <QSaveFile>
#include <QSettings>
#include <QShortcut>
#include <QSplitter>
#include <QStackedWidget>
#include <QStatusBar>
#include <QStringDecoder>
#include <QStringListModel>
#include <QStyle>
#include <QSysInfo>
#include <QTextBlock>
#include <QTextBrowser>
#include <QTimer>
#include <QToolBar>
#include <QToolButton>
#include <QtConcurrentRun>
#include <algorithm>

using namespace Qt::StringLiterals;

namespace {

QIcon icon(const char *name) { return QIcon::fromTheme(QLatin1StringView(name)); }

QString html(const QString &s) { return s.toHtmlEscaped().replace(u'\n', u"<br>"_s); }

qsizetype countMatches(const QString &text, const QRegularExpression &re)
{
    qsizetype n = 0;
    for (auto it = re.globalMatch(text); it.hasNext(); it.next())
        ++n;
    return n;
}

void setBold(QPushButton *button, bool bold)
{
    QFont font = button->font();
    if (font.bold() != bold) {
        font.setBold(bold);
        button->setFont(font);
    }
}

// Largeur du plus long libellé, en gras : les voisins ne bougent pas quand le bouton change.
void reserve(QPushButton *button, const QStringList &labels)
{
    setBold(button, true);
    int width = 0;
    for (const QString &label : labels) {
        button->setText(label);
        width = std::max(width, button->sizeHint().width());
    }
    button->setMinimumWidth(width);
}

// Sous Wayland, le texte copié reste chez le programme qui l'a copié : quitter aussitôt le perdrait.
// Garde le nôtre en vie, sans fenêtre, jusqu'à ce qu'un autre texte soit copié.
class CopyKeeper : public QObject {
public:
    CopyKeeper() : QObject(qApp)
    {
        connect(QApplication::clipboard(), &QClipboard::dataChanged, this, [this] {
            if (!QApplication::clipboard()->ownsClipboard())
                deleteLater();
        });
    }

private:
    QEventLoopLocker m_alive;
};

} // namespace

bool CorrectorWindow::Item::valid() const
{
    return cursor.hasSelection() && CorrectorEdit::normalized(cursor.selectedText()) == issue.error;
}

CorrectorWindow::CorrectorWindow(ProviderFactory factory, QWidget *parent)
    : QMainWindow(parent), m_factory(std::move(factory))
{
    setAttribute(Qt::WA_DeleteOnClose, false);
    buildUi();
    buildActions();

    connect(&m_session, &CheckSession::chunkChecked, this, &CorrectorWindow::onChunkChecked);
    connect(&m_session, &CheckSession::rewritten, this, &CorrectorWindow::onRewritten);
    connect(&m_session, &CheckSession::finished, this, &CorrectorWindow::onFinished);
    connect(&m_session, &CheckSession::progress, m_busy, &BusyBanner::setProgress);
    connect(m_edit->document(), &QTextDocument::contentsChanged, this, &CorrectorWindow::refresh);
    connect(m_edit->document(), &QTextDocument::modificationChanged, this, &QWidget::setWindowModified);
    connect(m_edit, &QPlainTextEdit::selectionChanged, this, &CorrectorWindow::updateControls);
    connect(m_edit, &CorrectorEdit::viewMoved, this, &CorrectorWindow::placeBubble);
    m_edit->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(m_edit, &QWidget::customContextMenuRequested, this, &CorrectorWindow::showEditMenu);
    connect(m_edit, &CorrectorEdit::clicked, this, [this](int position) {
        for (const Item *i : shownItems())
            if (position >= i->cursor.selectionStart() && position <= i->cursor.selectionEnd())
                return selectItem(i->id);
        selectItem(0);
    });
    connect(m_list, &IssueList::activatedId, this, &CorrectorWindow::selectItem);
    connect(m_preview, &CorrectionPreview::reviewRequested, this, &CorrectorWindow::selectItem);
    // Différé : la liste est reconstruite pendant qu'elle émet le signal.
    connect(m_list, &IssueList::acceptedId, this, &CorrectorWindow::acceptItem, Qt::QueuedConnection);

    const QSettings s;
    if (!restoreGeometry(s.value(u"fenetre/geometrie"_s).toByteArray()))
        resize(980, 700);
    setZoom(0);
    loadText({});
}

void CorrectorWindow::buildUi()
{
    // Panneau de gauche : familles de fautes et compteurs.
    m_filters = new QListWidget;
    m_filters->setFrameShape(QFrame::NoFrame);
    for (int row = 0; row < 5; ++row)
        m_filters->addItem(QString());
    m_filters->setCurrentRow(0);
    connect(m_filters, &QListWidget::currentRowChanged, this, [this](int row) {
        m_filter = row > 0 ? std::optional(Family(row - 1)) : std::nullopt;
        refresh();
    });

    m_edit = new CorrectorEdit;
    m_edit->setFrameShape(QFrame::NoFrame);
    m_edit->setPlaceholderText(tr("Tapez ou collez votre texte ici, puis cliquez sur « Corriger »."));

    // Page de proposition, après une reformulation.
    m_proposalTitle = new QLabel;
    m_proposalTitle->setTextFormat(Qt::PlainText);
    m_proposalTitle->setWordWrap(true);
    m_proposalView = new QTextBrowser;
    m_proposalView->setFrameShape(QFrame::NoFrame);
    m_proposalView->setOpenLinks(false);
    m_diffToggle = new QToolButton;
    m_diffToggle->setText(tr("Voir les différences"));
    m_diffToggle->setCheckable(true);
    connect(m_diffToggle, &QToolButton::toggled, this, &CorrectorWindow::showProposal);
    auto *adopt = new QPushButton(icon("dialog-ok-apply"), tr("Adopter"));
    connect(adopt, &QPushButton::clicked, this, &CorrectorWindow::adoptProposal);
    auto *reject = new QPushButton(icon("dialog-cancel"), tr("Garder l'original"));
    connect(reject, &QPushButton::clicked, this, &CorrectorWindow::closeProposal);
    auto *proposalButtons = new QHBoxLayout;
    proposalButtons->addWidget(m_diffToggle);
    proposalButtons->addStretch();
    proposalButtons->addWidget(reject);
    proposalButtons->addWidget(adopt);
    m_proposalPage = new QWidget;
    auto *proposalLayout = new QVBoxLayout(m_proposalPage);
    proposalLayout->addWidget(m_proposalTitle);
    proposalLayout->addWidget(m_proposalView, 1);
    proposalLayout->addLayout(proposalButtons);

    m_center = new QStackedWidget;
    m_center->addWidget(m_edit);
    m_center->addWidget(m_proposalPage);
    m_preview = new CorrectionPreview(m_edit);
    m_center->addWidget(m_preview);

    m_list = new IssueList;
    m_list->setFrameShape(QFrame::NoFrame);

    auto *splitter = new QSplitter;
    splitter->addWidget(m_filters);
    splitter->addWidget(m_center);
    splitter->addWidget(m_list);
    splitter->setStretchFactor(1, 1);
    splitter->setSizes({160, 570, 250});
    splitter->setChildrenCollapsible(false);

    // Bandeau : directive facultative.
    m_directive = new QLineEdit;
    m_directive->setClearButtonEnabled(true);
    m_directive->setPlaceholderText(tr("Directive facultative : « reformule plus poliment », « style administratif »…"));
    auto *completer = new QCompleter(Settings::directives(), m_directive);
    completer->setCaseSensitivity(Qt::CaseInsensitive);
    completer->setFilterMode(Qt::MatchContains);
    m_directive->setCompleter(completer);
    connect(m_directive, &QLineEdit::textChanged, this, &CorrectorWindow::updateControls);
    connect(m_directive, &QLineEdit::returnPressed, this, [this] {
        if (!m_session.running())
            run();
    });
    // Un bouton par moteur. En gras : celui que reprend Ctrl+K, le dernier utilisé.
    m_withLocal = new QPushButton(icon("computer"), QString());
    m_withLocal->setToolTip(tr("Grammaire française et anglaise hors ligne. Gratuit, sans envoi du texte."));
    reserve(m_withLocal, {tr("Corriger en local"), tr("Arrêter")});
    connect(m_withLocal, &QPushButton::clicked, this, [this] { correct(Config::Engine::Local); });
    m_withAi = new QPushButton(icon("internet-services"), QString());
    m_withAi->setToolTip(tr("Plus complète, le texte est envoyé à OpenAI"));
    reserve(m_withAi, {tr("Corriger avec l'IA"), tr("Reformuler avec l'IA"), tr("Arrêter")});
    connect(m_withAi, &QPushButton::clicked, this, [this] { correct(Config::Engine::Ai); });
    m_done = new QPushButton(icon("edit-copy"), tr("Copier et fermer"));
    connect(m_done, &QPushButton::clicked, this, [this] { m_connector ? sendBack() : copyAndClose(); });
    auto *band = new QHBoxLayout;
    band->setContentsMargins(8, 6, 8, 6);
    band->addWidget(m_withLocal);
    band->addWidget(m_withAi);
    band->addWidget(m_directive, 1);
    band->addWidget(m_done);

    auto *central = new QWidget;
    auto *layout = new QVBoxLayout(central);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);
    m_busy = new BusyBanner;
    layout->addLayout(band);
    layout->addWidget(m_busy);
    m_choices = new QWidget;
    auto *choices = new QHBoxLayout(m_choices);
    choices->setContentsMargins(8, 2, 8, 8);
    m_summary = new QLabel;
    m_summary->setTextFormat(Qt::PlainText);
    m_togglePreview = new QPushButton;
    m_review = new QPushButton(icon("go-next"), tr("Passer en revue"));
    m_review->setToolTip(tr("Examiner les propositions une par une (Alt+↓)"));
    m_acceptGroup = new QPushButton(icon("dialog-ok-apply"), tr("Tout accepter"));
    setBold(m_acceptGroup, true);
    choices->addWidget(m_summary);
    choices->addStretch();
    choices->addWidget(m_togglePreview);
    choices->addWidget(m_review);
    choices->addWidget(m_acceptGroup);
    connect(m_togglePreview, &QPushButton::clicked, this, [this] {
        if (m_center->currentWidget() == m_preview) {
            selectItem(0);
            m_edit->setFocus();
        } else {
            showOverview();
        }
    });
    connect(m_review, &QPushButton::clicked, this, [this] {
        step(1);
        m_edit->setFocus();
    });
    connect(m_acceptGroup, &QPushButton::clicked, this, [this] { acceptAll(); });
    layout->addWidget(m_choices);
    layout->addWidget(splitter, 1);
    setCentralWidget(central);

    // Bulle d'explication, posée sur le texte sans être une fenêtre : elle ne prend pas le focus.
    m_bubble = new QFrame(m_edit->viewport());
    m_bubble->setFrameShape(QFrame::Box);
    m_bubble->setAutoFillBackground(true);
    m_bubble->setBackgroundRole(QPalette::ToolTipBase);
    m_bubble->setForegroundRole(QPalette::ToolTipText);
    m_bubble->setCursor(Qt::ArrowCursor);
    m_bubbleTitle = new QLabel;
    m_bubbleText = new QLabel;
    for (QLabel *l : {m_bubbleTitle, m_bubbleText}) {
        l->setTextFormat(Qt::RichText);
        l->setWordWrap(true);
        l->setForegroundRole(QPalette::ToolTipText);
    }
    m_bubbleOthers = new QLabel;
    m_bubbleOthers->setTextFormat(Qt::RichText);
    m_bubbleOthers->setWordWrap(true);
    m_bubbleOthers->setForegroundRole(QPalette::ToolTipText);
    // Différé : le clic reconstruit la bulle qui l'émet.
    connect(m_bubbleOthers, &QLabel::linkActivated, this,
            [this](const QString &link) { acceptAlternative(link.toInt()); }, Qt::QueuedConnection);
    m_bubbleAccept = new QPushButton(icon("dialog-ok-apply"), tr("Corriger"));
    connect(m_bubbleAccept, &QPushButton::clicked, this, [this] { acceptItem(m_currentId); });
    m_bubbleSimilar = new QPushButton;
    m_bubbleSimilar->setToolTip(tr("Appliquer la même correction aux occurrences signalées avec la même proposition."));
    connect(m_bubbleSimilar, &QPushButton::clicked, this, [this] {
        if (const Item *item = currentItem())
            acceptAll(item);
    });
    auto *ignore = new QPushButton(icon("dialog-cancel"), tr("Ignorer"));
    connect(ignore, &QPushButton::clicked, this, [this] { ignoreItem(m_currentId); });
    for (QPushButton *b : {m_bubbleAccept, m_bubbleSimilar, ignore})
        b->setFocusPolicy(Qt::TabFocus);
    auto *bubbleButtons = new QHBoxLayout;
    bubbleButtons->addWidget(m_bubbleAccept);
    bubbleButtons->addWidget(ignore);
    bubbleButtons->addStretch();
    auto *bubbleLayout = new QVBoxLayout(m_bubble);
    bubbleLayout->addWidget(m_bubbleTitle);
    bubbleLayout->addWidget(m_bubbleText);
    bubbleLayout->addWidget(m_bubbleOthers);
    bubbleLayout->addLayout(bubbleButtons);
    bubbleLayout->addWidget(m_bubbleSimilar);
    m_bubble->hide();

    m_state = new QLabel;
    m_state->setTextFormat(Qt::PlainText);
    m_counts = new QLabel;
    m_cost = new QLabel;
    m_cost->setToolTip(tr("Coût estimé depuis l'ouverture de cette fenêtre"));
    statusBar()->addWidget(m_state, 1);
    statusBar()->addPermanentWidget(m_counts);
    statusBar()->addPermanentWidget(m_cost);
}

void CorrectorWindow::buildActions()
{
    const auto add = [this](QMenu *menu, const char *iconName, const QString &label,
                            const QKeySequence &key, auto slot) {
        QAction *a = menu->addAction(icon(iconName), label);
        a->setShortcut(key);
        connect(a, &QAction::triggered, this, slot);
        return a;
    };
    QMenu *file = menuBar()->addMenu(tr("&Fichier"));
    m_openAction = add(file, "document-open", tr("&Ouvrir…"), QKeySequence::Open, [this] {
        if (!maybeSave())
            return;
        const QString path = QFileDialog::getOpenFileName(this, tr("Ouvrir un texte"), QFileInfo(m_path).path(),
                                                          tr("Textes (*.txt *.md *.tex);;Tous les fichiers (*)"));
        if (!path.isEmpty())
            openFile(path);
    });
    m_saveAction = add(file, "document-save", tr("&Enregistrer"), QKeySequence::Save, [this] { save(); });
    add(file, "document-save-as", tr("Enregistrer &sous…"), QKeySequence::SaveAs, [this] { saveAs(); });
    file->addSeparator();
    add(file, "edit-copy", tr("&Copier et fermer"), Qt::CTRL | Qt::SHIFT | Qt::Key_C, [this] { copyAndClose(); });
    add(file, "application-exit", tr("&Quitter"), QKeySequence::Quit, [this] { close(); });

    QMenu *edit = menuBar()->addMenu(tr("É&dition"));
    m_undo = add(edit, "edit-undo", tr("&Annuler"), QKeySequence::Undo, [this] { m_edit->undo(); });
    m_redo = add(edit, "edit-redo", tr("&Rétablir"), QKeySequence::Redo, [this] { m_edit->redo(); });
    edit->addSeparator();
    // Ctrl+D ajoute déjà au dictionnaire personnel.
    QAction *dictionary = add(edit, "accessories-dictionary", tr("&Dictionnaires"), Qt::CTRL | Qt::SHIFT | Qt::Key_D, [this] { openDictionary(); });
    dictionary->setToolTip(tr("Chercher dans les dictionnaires le mot sous le curseur ou la sélection (Ctrl+Maj+D)"));
    edit->addSeparator();
    add(edit, "configure", tr("Ré&glages…"), QKeySequence::Preferences, [this] { openSettings(); });

    QMenu *corrector = menuBar()->addMenu(tr("&Correcteur"));
    m_correct = add(corrector, "tools-check-spelling", tr("Corriger"), Qt::CTRL | Qt::Key_K, [this] { m_session.running() ? stop() : run(); });
    m_correct->setShortcuts({Qt::CTRL | Qt::Key_K, Qt::Key_F7});
    corrector->addSeparator();
    m_accept = add(corrector, "dialog-ok-apply", tr("&Corriger la faute"), Qt::CTRL | Qt::Key_Return,
                   [this] { acceptItem(m_currentId); });
    m_ignore = add(corrector, "dialog-cancel", tr("&Ignorer la faute"), Qt::CTRL | Qt::Key_I,
                   [this] { ignoreItem(m_currentId); });
    m_learn = add(corrector, "list-add", tr("&Ajouter au dictionnaire personnel"), Qt::CTRL | Qt::Key_D,
                  [this] { learnItem(m_currentId); });
    corrector->addSeparator();
    m_previous = add(corrector, "go-previous", tr("Faute &précédente"), Qt::ALT | Qt::Key_Up, [this] { step(-1); });
    m_next = add(corrector, "go-next", tr("Faute &suivante"), Qt::ALT | Qt::Key_Down, [this] { step(1); });
    corrector->addSeparator();
    m_acceptAll = add(corrector, "tools-check-spelling", tr("&Tout accepter"), Qt::CTRL | Qt::SHIFT | Qt::Key_Return,
                      [this] { acceptAll(); });
    auto *escape = new QShortcut(Qt::Key_Escape, m_choices);
    connect(escape, &QShortcut::activated, m_togglePreview, &QPushButton::click);

    corrector->addSeparator();
    m_style = add(corrector, "draw-text", tr("Typographie et &style"), Qt::CTRL | Qt::Key_T, [this] { setStyle(m_style->isChecked()); });
    m_style->setCheckable(true);
    m_style->setChecked(Settings::styleEnabled());
    m_style->setToolTip(tr("Signaler aussi la typographie, les répétitions, les phrases longues, les pléonasmes… (Ctrl+T)\nLe détail se choisit dans les réglages."));

    QMenu *view = menuBar()->addMenu(tr("Affic&hage"));
    QAction *smaller = add(view, "format-font-size-less", tr("Texte plus &petit"), QKeySequence::ZoomOut, [this] { setZoom(-1); });
    QAction *bigger = add(view, "format-font-size-more", tr("Texte plus &grand"), QKeySequence::ZoomIn, [this] { setZoom(1); });

    QMenu *help = menuBar()->addMenu(tr("&Aide"));
    add(help, "help-contents", tr("&Aide de Panacée"), Qt::Key_F1, [this] { HelpDialog::showFor(this); });
    add(help, "preferences-desktop-keyboard", tr("Raccourcis &clavier"), {}, [this] { HelpDialog::showFor(this, HelpDialog::Keyboard); });
    add(help, "input-mouse", tr("Clics de &souris"), {}, [this] { HelpDialog::showFor(this, HelpDialog::Mouse); });

    auto *network = new QNetworkAccessManager;
    auto *updates = new Update::Monitor(*network, QCoreApplication::applicationVersion(), Update::architecture(),
                                        Update::distribution(QSysInfo::productType(), QSysInfo::productVersion()), this);
    network->setParent(updates);
    help->addSeparator();
    const auto check = [this, updates] { updates->showDialog(this); };
    auto *manual = add(help, "system-software-update", tr("Rechercher des &mises à jour…"), {}, check);
    manual->setObjectName(u"verifierMisesAJour"_s);
    auto *automatic = help->addAction(tr("Vérifier automatiquement les mises à jour"));
    automatic->setObjectName(u"misesAJourAutomatiques"_s);
    automatic->setCheckable(true);
    automatic->setChecked(updates->automatic());
    connect(automatic, &QAction::toggled, updates, &Update::Monitor::setAutomatic);

    auto *updateButton = new QPushButton(icon("system-software-update"), tr("Mettre à jour…"));
    updateButton->setObjectName(u"miseAJour"_s);
    updateButton->hide();
    statusBar()->addPermanentWidget(updateButton);
    connect(updateButton, &QPushButton::clicked, this, check);
    connect(updates, &Update::Monitor::available, updateButton, [updateButton](const QString &version) {
        updateButton->setToolTip(QObject::tr("Panacée %1 est disponible sur GitHub.").arg(version));
        updateButton->setVisible(!version.isEmpty());
    });
    QTimer::singleShot(0, updates, &Update::Monitor::start);

    QToolBar *bar = addToolBar(tr("Correction"));
    bar->setObjectName(u"correction"_s);
    bar->setMovable(false);
    bar->setToolButtonStyle(Qt::ToolButtonIconOnly);
    bar->addActions({m_accept, m_ignore, m_learn});
    bar->addSeparator();
    bar->addActions({m_previous, m_next});
    bar->addSeparator();
    bar->addActions({m_style, dictionary});
    for (QAction *a : {m_style, dictionary})
        static_cast<QToolButton *>(bar->widgetForAction(a))->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    auto *spacer = new QWidget;
    spacer->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
    bar->addWidget(spacer);
    bar->addActions({smaller, bigger});
}

// --- Texte et fichiers -----------------------------------------------------

QString CorrectorWindow::text() const { return m_edit->rawText(); }

void CorrectorWindow::loadText(const QString &text)
{
    stop();
    closeProposal();
    m_preview->clear();
    ++m_styleRun;
    m_items.clear();
    m_currentId = 0;
    m_checked = false;
    m_message.clear();
    m_edit->setPlainText(text);
    m_edit->document()->setModified(false);
    setWindowTitle(tr("%1[*] – Correcteur – Panacée")
                       .arg(m_path.isEmpty() ? tr("Sans titre") : u"« %1 »"_s.arg(QFileInfo(m_path).fileName())));
    refresh();
}

void CorrectorWindow::setText(const QString &text)
{
    m_path.clear();
    m_crlf = false;
    loadText(text);
}

void CorrectorWindow::attach(Connector *connector)
{
    m_connector = connector;
    m_done->setIcon(icon("mail-reply-sender"));
    m_openAction->setEnabled(false);
    connect(connector, &Connector::disconnected, this, [this, connector] {
        leaveConnector(tr("%1 n'est plus connecté. Votre texte est toujours ici : copiez-le pour le récupérer.").arg(connector->application()));
    });
    connect(connector, &Connector::replaced, this, [this] {
        m_replyTimeout.stop();
        m_edit->document()->setModified(false);
        m_connector = nullptr;
        close();
    });
    connect(connector, &Connector::refused, this, [this](const QString &message) {
        leaveConnector(tr("%1 Votre texte est toujours ici : copiez-le pour le récupérer.").arg(message));
    });
    connect(connector, &Connector::progressed, this, [this] {
        if (m_replyTimeout.isActive())
            m_replyTimeout.start();
    });
    m_replyTimeout.setSingleShot(true);
    m_replyTimeout.setInterval(20'000);
    connect(&m_replyTimeout, &QTimer::timeout, connector, [this, connector] {
        leaveConnector(tr("%1 ne répond pas. Votre texte est toujours ici : copiez-le pour le récupérer.").arg(connector->application()));
    });
}

void CorrectorWindow::receive(const QString &text, const QString &title, int selectionStart, int selectionLength)
{
    setText(text);
    m_received = this->text(); // mêmes positions que l'original, sauts de ligne unifiés
    const QString application = m_connector ? m_connector->application() : QString();
    m_done->setText(tr("Remplacer dans %1").arg(application));
    setWindowTitle((title.isEmpty() ? application : title.simplified().left(80) + u" – "_s + application) + tr("[*] – Panacée"));
    const int size = int(m_received.size());
    if (selectionLength > 0 && selectionStart >= 0 && selectionStart < size) {
        QTextCursor c(m_edit->document());
        c.setPosition(selectionStart);
        c.setPosition(selectionStart + std::min(selectionLength, size - selectionStart), QTextCursor::KeepAnchor);
        m_edit->setTextCursor(c);
    }
}

void CorrectorWindow::sendBack()
{
    Issue whole;
    whole.start = 0;
    whole.length = m_received.size();
    whole.error = m_received;
    whole.correction = text();
    QList<Issue> changes = TextEdit::atomize(whole);
    std::transform(changes.begin(), changes.end(), changes.begin(), TextEdit::shrink);
    if (changes.isEmpty()) {
        m_edit->document()->setModified(false);
        close();
        return;
    }
    QString error;
    if (!m_connector->replace(changes, &error)) {
        if (m_connector)
            leaveConnector(tr("%1 Votre texte est toujours ici : copiez-le pour le récupérer.").arg(error));
        return;
    }
    m_edit->setReadOnly(true);
    m_done->setEnabled(false);
    m_replyTimeout.start(); // la fenêtre se ferme quand l'autre application confirme
}

// Retour impossible : la fenêtre redevient un éditeur ordinaire, le texte est gardé.
void CorrectorWindow::leaveConnector(const QString &message)
{
    if (!m_connector)
        return;
    const QString application = m_connector->application();
    m_connector = nullptr;
    m_replyTimeout.stop();
    m_edit->setReadOnly(m_center->currentWidget() == m_proposalPage);
    m_edit->document()->setModified(true);
    m_done->setIcon(icon("edit-copy"));
    m_done->setText(tr("Copier et fermer"));
    m_openAction->setEnabled(true);
    m_message = message;
    updateControls();
    if (isVisible()) {
        auto *box = new QMessageBox(QMessageBox::Warning, tr("Retour vers %1").arg(application), message, QMessageBox::Ok, this);
        box->setAttribute(Qt::WA_DeleteOnClose);
        box->open();
    }
}

bool CorrectorWindow::openFile(const QString &path)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        QMessageBox::warning(this, tr("Ouvrir"), path + u" : "_s + file.errorString());
        return false;
    }
    // Décodage strict : enregistrer un texte mal lu abîmerait le fichier.
    QStringDecoder decode(QStringDecoder::Utf8);
    const QString content = decode(file.readAll());
    if (decode.hasError() || content.contains(QChar::Null)) {
        QMessageBox::warning(this, tr("Ouvrir"), tr("%1 n'est pas un texte en UTF-8.").arg(path));
        return false;
    }
    m_path = QFileInfo(path).absoluteFilePath();
    m_crlf = content.contains(u"\r\n"_s);
    loadText(content);
    return true;
}

bool CorrectorWindow::save()
{
    if (m_path.isEmpty())
        return saveAs();
    QString content = text();
    if (m_crlf)
        content.replace(u'\n', u"\r\n"_s);
    QSaveFile file(m_path);
    if (!file.open(QIODevice::WriteOnly) || file.write(content.toUtf8()) < 0 || !file.commit()) {
        QMessageBox::warning(this, tr("Enregistrer"), m_path + u" : "_s + file.errorString());
        return false;
    }
    m_edit->document()->setModified(false);
    return true;
}

bool CorrectorWindow::saveAs()
{
    const QString path = QFileDialog::getSaveFileName(this, tr("Enregistrer sous"), m_path);
    if (path.isEmpty())
        return false;
    m_path = path;
    setWindowTitle(tr("%1[*] – Correcteur – Panacée").arg(u"« %1 »"_s.arg(QFileInfo(path).fileName())));
    return save();
}

bool CorrectorWindow::maybeSave()
{
    if (!m_edit->document()->isModified() || text().trimmed().isEmpty())
        return true;
    if (m_connector) {
        QMessageBox box(QMessageBox::Question, tr("Texte modifié"), tr("Remplacer le texte dans %1 ?").arg(m_connector->application()),
                        QMessageBox::NoButton, this);
        QPushButton *replace = box.addButton(tr("Remplacer"), QMessageBox::AcceptRole);
        QPushButton *discard = box.addButton(tr("Abandonner"), QMessageBox::DestructiveRole);
        box.addButton(QMessageBox::Cancel);
        box.exec();
        if (box.clickedButton() == replace && m_connector)
            sendBack();
        return box.clickedButton() == discard; // sinon la fermeture attend la confirmation
    }
    switch (QMessageBox::question(this, tr("Texte modifié"), tr("Enregistrer les modifications ?"),
                                  QMessageBox::Save | QMessageBox::Discard | QMessageBox::Cancel)) {
    case QMessageBox::Save: return save();
    case QMessageBox::Discard: return true;
    default: return false;
    }
}

void CorrectorWindow::copyAndClose()
{
    QApplication::clipboard()->setText(text());
    // Firefox nous oublie dès maintenant ; Claws Mail, lui, attend la fin du programme.
    const int limit = !m_connector || m_connector->detach() ? 600'000 : 3'000;
    m_connector = nullptr; // l'utilisateur a choisi de coller lui-même
    // Le texte est dans le presse-papiers. Un fichier modifié mérite tout de même la question.
    if (m_path.isEmpty())
        m_edit->document()->setModified(false);
    QPointer<CopyKeeper> keeper; // à créer avant la fermeture, qui décide de la fin du programme
    if (QGuiApplication::platformName().startsWith(u"wayland")) // ailleurs, Qt s'en charge
        keeper = new CopyKeeper;
    if (close() && keeper)
        QTimer::singleShot(limit, keeper, &QObject::deleteLater);
    else
        delete keeper;
}

void CorrectorWindow::closeEvent(QCloseEvent *event)
{
    if (!maybeSave()) {
        event->ignore();
        return;
    }
    m_session.cancel();
    QSettings().setValue(u"fenetre/geometrie"_s, saveGeometry());
    if (m_dictionary)
        m_dictionary->close();
    event->accept();
}

void CorrectorWindow::changeEvent(QEvent *event)
{
    QMainWindow::changeEvent(event);
    if (event->type() == QEvent::FontChange)
        placeBubble();
}

void CorrectorWindow::openSettings()
{
    SettingsDialog dialog(this);
    if (dialog.exec() != QDialog::Accepted)
        return;
    if (m_checked && m_style->isChecked())
        setStyle(true); // les choix ont pu changer
    const QStringList words = Settings::personalWords();
    m_items.removeIf([&](const Item &i) { return words.contains(i.issue.error); });
    refresh();
}

void CorrectorWindow::openDictionary(const QString &word)
{
    QString wanted = word;
    if (const QTextCursor c = activeCursor(); wanted.isEmpty()) {
        const QString selected = c.selectedText().simplified();
        wanted = !selected.isEmpty() && selected.size() <= 60 ? selected : DictionaryWindow::wordAt(c.block().text(), c.positionInBlock());
    }
    if (!m_dictionary)
        m_dictionary = std::make_unique<DictionaryWindow>();
    m_dictionary->show();
    m_dictionary->raise();
    m_dictionary->activateWindow();
    m_dictionary->look(wanted);
}

void CorrectorWindow::showEditMenu(const QPoint &position)
{
    const std::unique_ptr<QMenu> menu(m_edit->createStandardContextMenu());
    const QTextCursor c = m_edit->cursorForPosition(position);
    if (const QString word = DictionaryWindow::wordAt(c.block().text(), c.positionInBlock()); !word.isEmpty()) {
        auto *look = new QAction(icon("accessories-dictionary"), tr("Chercher « %1 » dans les dictionnaires").arg(word), menu.get());
        connect(look, &QAction::triggered, this, [this, word] { openDictionary(word); });
        menu->insertAction(menu->actions().value(0), look);
        menu->insertSeparator(menu->actions().value(1));
    }
    menu->exec(m_edit->viewport()->mapToGlobal(position));
}

// --- Correction et reformulation -------------------------------------------

void CorrectorWindow::run()
{
    if (text().trimmed().isEmpty() || m_session.running())
        return;
    closeProposal();
    const QString directive = m_directive->text().trimmed();
    directive.isEmpty() ? startCheck() : startRewrite(directive);
}

void CorrectorWindow::correct(Config::Engine engine)
{
    if (m_session.running())
        return stop();
    m_active = engine;
    if (text().trimmed().isEmpty())
        return updateControls();
    closeProposal();
    const QString directive = m_directive->text().trimmed();
    engine == Config::Engine::Ai && !directive.isEmpty() ? startRewrite(directive) : startCheck();
    updateControls();
}

std::shared_ptr<Provider> CorrectorWindow::provider(Config::Engine engine, const QString &title)
{
    if (engine == Config::Engine::Local && m_local)
        return m_local;
    QString error;
    auto created = m_factory(engine, &error);
    if (!created) {
        QMessageBox::information(this, title, error);
        openSettings();
    } else if (engine == Config::Engine::Local) {
        m_local = created;
    }
    return created;
}

QTextCursor CorrectorWindow::activeCursor() const
{
    if (m_center->currentWidget() == m_preview && m_preview->textCursor().hasSelection())
        return m_preview->sourceSelection();
    return m_edit->textCursor();
}

QTextCursor CorrectorWindow::selectedWords() const
{
    QTextCursor c = activeCursor();
    if (c.selectedText().trimmed().isEmpty())
        return QTextCursor(m_edit->document());
    const QTextDocument *d = m_edit->document();
    const auto inWord = [&](int left) { // la limite entre left et left + 1 coupe-t-elle un mot ?
        return left >= 0 && d->characterAt(left).isLetterOrNumber() && d->characterAt(left + 1).isLetterOrNumber();
    };
    int start = c.selectionStart(), end = c.selectionEnd();
    while (inWord(start - 1))
        --start;
    while (inWord(end - 1))
        ++end;
    c.setPosition(start);
    c.setPosition(end, QTextCursor::KeepAnchor);
    return c;
}

void CorrectorWindow::startCheck()
{
    auto engine = provider(m_active, tr("Correction"));
    if (!engine)
        return;
    // Un autre moteur reprend la même partie du texte ; le même repart de tout le texte.
    const bool again = m_checked && m_checkedWith != m_active && !m_checkScope.isNull();
    m_checkedWith = m_active;
    m_items.clear();
    m_currentId = 0;
    m_checked = false;
    m_message.clear();
    m_filters->setCurrentRow(0);
    m_chunkCursors.clear();
    const QTextCursor selected = selectedWords();
    if (selected.hasSelection())
        m_checkScope = selected;
    else if (!again)
        m_checkScope = QTextCursor(m_edit->document());
    // Seule la sélection est transmise, sans ce qui l'entoure.
    const bool partial = m_checkScope.hasSelection();
    const int offset = partial ? m_checkScope.selectionStart() : 0;
    m_checkRevision = m_edit->document()->revision();
    m_session.check(std::move(engine), partial ? CorrectorEdit::normalized(m_checkScope.selectedText()) : text());
    // Un curseur par morceau : on peut continuer à écrire pendant la correction.
    for (const auto &chunk : m_session.chunks()) {
        QTextCursor c(m_edit->document());
        c.setPosition(int(offset + chunk.start));
        c.setPosition(int(offset + chunk.start + chunk.text.size()), QTextCursor::KeepAnchor);
        m_chunkCursors << c;
    }
    if (m_style->isChecked())
        startStyle();
    refresh();
}

void CorrectorWindow::setStyle(bool on)
{
    Settings::setStyleEnabled(on);
    ++m_styleRun;
    m_items.removeIf([](const Item &i) { return i.optional; });
    if (on && m_checked) {
        m_checkRevision = m_edit->document()->revision();
        startStyle();
    }
    refresh();
}

void CorrectorWindow::startStyle()
{
    const bool partial = m_checkScope.hasSelection();
    const int offset = partial ? m_checkScope.selectionStart() : 0, revision = m_edit->document()->revision();
    const QString scope = partial ? CorrectorEdit::normalized(m_checkScope.selectedText()) : text();
    const quint64 run = ++m_styleRun;
    QtConcurrent::run([scope, options = Settings::styleOptions()] { return Style::check(scope, options); })
        .then(this, [=, this](const QList<Issue> &issues) {
            if (run != m_styleRun)
                return;
            if (m_edit->document()->revision() != revision)
                return startStyle(); // le texte a bougé entre-temps
            addStyle(offset, issues);
        });
}

void CorrectorWindow::addStyle(int offset, const QList<Issue> &issues)
{
    const bool first = m_checked && !m_session.running() && m_items.isEmpty() && m_center->currentWidget() == m_edit && !editedSinceCheck();
    for (const Issue &issue : issues) {
        const int start = int(offset + issue.start), end = int(offset + issue.end());
        // Une faute de langue passe avant une remarque au même endroit.
        if (std::any_of(m_items.begin(), m_items.end(), [&](const Item &i) { return i.cursor.selectionStart() < end && start < i.cursor.selectionEnd(); }))
            continue;
        QTextCursor c(m_edit->document());
        c.setPosition(start);
        c.setPosition(end, QTextCursor::KeepAnchor);
        m_items << Item{m_nextId++, c, issue, true};
    }
    std::stable_sort(m_items.begin(), m_items.end(), [](const Item &l, const Item &r) { return l.cursor.selectionStart() < r.cursor.selectionStart(); });
    if (first && !m_items.isEmpty())
        return showOverview();
    refresh();
}

void CorrectorWindow::onChunkChecked(int index, const CheckResult &result)
{
    const int start = m_chunkCursors[index].selectionStart();
    if (!result.notice.isEmpty())
        m_message = result.notice;
    const QStringList words = Settings::personalWords();
    for (const Issue &issue : result.issues) {
        if (words.contains(issue.error))
            continue;
        QTextCursor c(m_edit->document());
        const int last = m_edit->document()->characterCount() - 1;
        if (start + issue.end() > last)
            continue;
        c.setPosition(int(start + issue.start));
        c.setPosition(int(start + issue.end()), QTextCursor::KeepAnchor);
        m_items.removeIf([&](const Item &i) {
            return i.optional && i.cursor.selectionStart() < c.selectionEnd() && c.selectionStart() < i.cursor.selectionEnd();
        });
        m_items << Item{m_nextId++, c, issue}; // refresh() écarte ce que l'utilisateur a modifié
    }
    std::stable_sort(m_items.begin(), m_items.end(), [](const Item &l, const Item &r) {
        return l.cursor.selectionStart() < r.cursor.selectionStart();
    });
    refresh();
}

void CorrectorWindow::startRewrite(const QString &directive)
{
    auto engine = provider(Config::Engine::Ai, tr("Reformulation")); // le moteur local ne sait pas réécrire
    if (!engine)
        return;
    m_scope = m_edit->textCursor();
    if (!m_scope.hasSelection())
        m_scope.select(QTextCursor::Document);
    m_original = CorrectorEdit::normalized(m_scope.selectedText());
    if (m_original.trimmed().isEmpty())
        return;
    m_message.clear();
    Settings::rememberDirective(directive);
    if (auto *model = qobject_cast<QStringListModel *>(m_directive->completer()->model()))
        model->setStringList(Settings::directives());
    m_edit->setReadOnly(true); // la proposition doit porter sur le texte affiché
    selectItem(0);
    m_session.rewrite(std::move(engine), m_original, directive);
    updateControls();
}

void CorrectorWindow::onRewritten(const QString &rewritten)
{
    m_proposal = rewritten;
    m_proposalTitle->setText(tr("Directive : %1").arg(m_directive->text().trimmed()));
    m_center->setCurrentWidget(m_proposalPage);
    showProposal();
}

void CorrectorWindow::showProposal()
{
    if (!m_diffToggle->isChecked()) {
        m_proposalView->setPlainText(m_proposal);
        return;
    }
    Issue whole;
    whole.start = 0;
    whole.length = m_original.size();
    whole.error = m_original;
    whole.correction = m_proposal;
    QString out;
    qsizetype pos = 0;
    const bool dark = palette().color(QPalette::Base).lightness() < 128;
    for (const Issue &d : TextEdit::atomize(whole)) {
        out += html(m_original.mid(pos, d.start - pos));
        if (!d.error.isEmpty())
            out += u"<span style='color:%1;text-decoration:line-through'>%2</span>"_s
                       .arg(dark ? u"#ff6b6b"_s : u"#d01818"_s, html(d.error));
        if (!d.correction.isEmpty())
            out += u"<span style='color:%1;font-weight:600'>%2</span>"_s
                       .arg(dark ? u"#6fd36f"_s : u"#178017"_s, html(d.correction));
        pos = d.end();
    }
    m_proposalView->setHtml(u"<div style='white-space:pre-wrap'>"_s + out + html(m_original.mid(pos)) + u"</div>"_s);
}

void CorrectorWindow::adoptProposal()
{
    ++m_styleRun;
    m_items.clear();
    m_checked = false;
    QTextCursor scope = m_scope;
    const QString proposal = m_proposal;
    closeProposal();
    scope.insertText(proposal); // une seule étape d'annulation
    m_directive->clear();       // retour à la correction simple
    m_message = tr("Proposition adoptée. Ctrl+Z pour revenir à l'original.");
    refresh();
}

void CorrectorWindow::closeProposal()
{
    if (m_center->currentWidget() == m_preview)
        m_edit->setTextCursor(activeCursor());
    m_center->setCurrentWidget(m_edit);
    m_edit->setReadOnly(false);
    m_proposal.clear();
    m_original.clear();
    m_diffToggle->setChecked(false);
    updateControls();
}

void CorrectorWindow::stop()
{
    if (!m_session.running())
        return;
    m_session.cancel();
    ++m_styleRun;
    m_edit->setReadOnly(false);
    m_message = tr("Interrompu.");
    updateControls();
}

void CorrectorWindow::onFinished(const QString &failure, double cost)
{
    if (cost > 0)
        m_totalCost += cost;
    if (m_center->currentWidget() == m_edit)
        m_edit->setReadOnly(false);
    if (!failure.isEmpty()) {
        m_message = tr("Échec, résultat incomplet : %1").arg(failure);
    } else if (m_center->currentWidget() == m_edit) {
        m_checked = true;
        if (m_currentId == 0 && !m_items.isEmpty() && !editedSinceCheck())
            return showOverview();
    }
    refresh();
}

// --- Fautes ----------------------------------------------------------------

QList<const CorrectorWindow::Item *> CorrectorWindow::shownItems() const
{
    QList<const Item *> out;
    for (const Item &i : m_items)
        if (!m_filter || familyOf(i.issue) == *m_filter)
            out << &i;
    return out;
}

QList<const CorrectorWindow::Item *> CorrectorWindow::groupedItems(const Item *sameAs) const
{
    QList<const Item *> out;
    for (const Item *i : shownItems()) {
        const Issue &issue = i->issue;
        if (issue.correction == issue.error)
            continue;
        if (sameAs) {
            if (issue.error != sameAs->issue.error || issue.correction != sameAs->issue.correction
                || issue.category != sameAs->issue.category)
                continue;
        } else if (familyOf(issue) == Family::Style && m_filter != Family::Style) {
            continue; // Le style reste un choix explicite.
        }
        out << i;
    }
    return out;
}

const CorrectorWindow::Item *CorrectorWindow::currentItem() const
{
    for (const Item *i : shownItems())
        if (i->id == m_currentId)
            return i;
    return nullptr;
}

// L'aperçu ne se modifie pas : l'ouvrir pendant que l'utilisateur écrit perdrait sa frappe.
bool CorrectorWindow::editedSinceCheck() const { return m_edit->document()->revision() != m_checkRevision; }

void CorrectorWindow::showOverview()
{
    m_currentId = 0;
    m_center->setCurrentWidget(m_preview);
    refresh();
    // Dans un long document, rendre visible la première faute de la sélection.
    const auto items = shownItems();
    if (!items.isEmpty()) {
        QTextCursor first(m_preview->document());
        first.setPosition(items.first()->cursor.selectionStart());
        m_preview->setTextCursor(first);
        m_preview->ensureCursorVisible();
    }
    m_preview->setFocus();
}

void CorrectorWindow::updateMarks()
{
    QList<QTextEdit::ExtraSelection> marks;
    for (const Item *i : shownItems())
        marks << QTextEdit::ExtraSelection{i->cursor, CorrectorEdit::errorFormat(m_edit->palette(), i->id == m_currentId)};
    m_edit->setExtraSelections(marks);
}

void CorrectorWindow::refresh()
{
    m_items.removeIf([](const Item &i) { return !i.valid(); });
    if (!currentItem())
        m_currentId = 0;

    updateMarks();
    QList<IssueList::Entry> entries;
    for (const Item *i : shownItems()) {
        entries << IssueList::Entry{i->id, i->issue};
        entries.last().issue.start = i->cursor.selectionStart(); // position dans le document entier, après édition
    }
    if (m_center->currentWidget() == m_preview) {
        if (m_items.isEmpty())
            m_center->setCurrentWidget(m_edit);
        else
            m_preview->setIssues(entries);
    }
    m_list->setEntries(entries, m_currentId);

    int counts[4] = {};
    for (const Item &i : std::as_const(m_items))
        ++counts[int(familyOf(i.issue))];
    m_filters->item(0)->setText(tr("Tout (%1)").arg(m_items.size()));
    for (int f = 0; f < 4; ++f) {
        QPixmap dot(12, 12);
        dot.fill(Qt::transparent);
        QPainter p(&dot);
        p.setRenderHint(QPainter::Antialiasing);
        p.setBrush(familyColor(Family(f)));
        p.setPen(Qt::NoPen);
        p.drawEllipse(1, 1, 10, 10);
        p.end();
        m_filters->item(f + 1)->setIcon(dot);
        m_filters->item(f + 1)->setText(u"%1 (%2)"_s.arg(familyName(Family(f))).arg(counts[f]));
    }
    m_filters->item(4)->setHidden(!m_style->isChecked());
    placeBubble();
    updateControls();
}

void CorrectorWindow::updateControls()
{
    const bool editing = m_center->currentWidget() != m_proposalPage;
    const bool preview = m_center->currentWidget() == m_preview;
    const bool running = m_session.running();
    const bool rewriting = running && m_edit->isReadOnly();
    const Item *current = editing && !rewriting ? currentItem() : nullptr;
    m_accept->setEnabled(current && current->issue.correction != current->issue.error);
    m_ignore->setEnabled(current);
    m_learn->setEnabled(current && !current->issue.error.contains(u' '));
    const auto items = shownItems();
    const bool any = editing && !rewriting && !items.isEmpty();
    m_previous->setEnabled(any);
    m_next->setEnabled(any);
    const auto count = groupedItems().size();
    m_acceptAll->setEnabled(any && !running && count > 0 && !m_edit->isReadOnly());
    m_choices->setVisible(editing && !running && !m_items.isEmpty() && !m_edit->isReadOnly());
    m_togglePreview->setText(preview ? tr("Modifier le texte") : tr("Vue d’ensemble"));
    m_togglePreview->setToolTip(preview ? tr("Revenir au texte sans appliquer les propositions (Échap)")
                                       : tr("Revoir toutes les propositions dans le texte (Échap)"));
    m_review->setVisible(!current);
    m_review->setEnabled(any);
    m_acceptGroup->setEnabled(m_acceptAll->isEnabled());
    const bool styleAside = !m_filter && std::any_of(items.cbegin(), items.cend(), [](const Item *i) {
        return familyOf(i->issue) == Family::Style && i->issue.error != i->issue.correction;
    });
    m_acceptGroup->setText(m_filter ? tr("Accepter le groupe (%1)").arg(count)
                           : styleAside ? tr("Accepter hors style (%1)").arg(count) : tr("Tout accepter (%1)").arg(count));
    m_acceptGroup->setToolTip(m_filter ? tr("Accepter les corrections de cette famille (Ctrl+Maj+Entrée)")
                                       : tr("Accepter les corrections proposées, hors remarques de style (Ctrl+Maj+Entrée)"));
    m_summary->setText(current ? tr("Relecture · %1 sur %2").arg(items.indexOf(current) + 1).arg(items.size())
                       : preview ? (m_checkScope.hasSelection() ? tr("Aperçu de la sélection") : tr("Aperçu des corrections"))
                                 : tr("Édition du texte"));
    m_undo->setEnabled(editing && !rewriting);
    m_redo->setEnabled(editing && !rewriting);
    m_list->setEnabled(editing && !rewriting);

    const bool directive = !m_directive->text().trimmed().isEmpty();
    const bool byAi = rewriting || m_checkedWith == Config::Engine::Ai, ready = editing && !m_edit->document()->isEmpty();
    const auto show = [&](QPushButton *button, Config::Engine engine, const char *symbol, const QString &label) {
        const bool mine = running && byAi == (engine == Config::Engine::Ai);
        button->setIcon(icon(mine ? "process-stop" : symbol));
        button->setText(mine ? tr("Arrêter") : label);
        button->setEnabled(mine || (ready && !running));
        setBold(button, m_active == engine);
    };
    show(m_withLocal, Config::Engine::Local, "computer", tr("Corriger en local"));
    show(m_withAi, Config::Engine::Ai, "internet-services", directive ? tr("Reformuler avec l'IA") : tr("Corriger avec l'IA"));
    m_correct->setText(running ? tr("&Arrêter") : directive ? tr("&Reformuler avec l'IA")
                                                : m_active == Config::Engine::Ai ? tr("Corriger avec l'&IA") : tr("Corriger en &local"));
    m_correct->setEnabled(running || ready);
    m_directive->setEnabled(!running);
    m_done->setEnabled(editing && !rewriting && !m_replyTimeout.isActive());
    if (running && m_busy->isHidden()) {
        m_busy->start(rewriting ? tr("Reformulation en cours…") : tr("Correction en cours…"));
        setCursor(Qt::BusyCursor);
        m_edit->viewport()->setCursor(rewriting ? Qt::BusyCursor : Qt::IBeamCursor); // on peut écrire pendant une correction
    } else if (!running && !m_busy->isHidden()) {
        m_busy->stop();
        unsetCursor();
        m_edit->viewport()->setCursor(Qt::IBeamCursor);
    }
    updateStatus();
}

void CorrectorWindow::updateStatus()
{
    static const QRegularExpression word(u"[\\p{L}\\p{N}]+(?:[-'’][\\p{L}\\p{N}]+)*"_s);
    static const QRegularExpression sentence(u"[^.!?…\\s][^.!?…]*(?:[.!?…]+|$)"_s);
    const QString t = text();
    const QTextCursor selected = selectedWords();
    m_counts->setText(tr("%1 phrases   %2 mots   %3 caractères   %4 détections")
                          .arg(countMatches(t, sentence)).arg(countMatches(t, word))
                          .arg(t.size()).arg(m_items.size()));
    m_cost->setText(m_totalCost > 0 ? tr("%1 $").arg(QLocale().toString(m_totalCost, 'f', 4)) : QString());
    m_state->setText(m_session.running() ? QString()
                     : m_center->currentWidget() == m_proposalPage ? tr("Proposition à relire avant de l'adopter.")
                     : selected.hasSelection() && !(m_checked && selected == m_checkScope) ? tr("Seule la sélection sera corrigée.")
                     : !m_message.isEmpty() ? m_message
                     : m_checked && m_checkedWith == Config::Engine::Local
                         ? (m_checkScope.hasSelection() ? tr("Sélection corrigée en local : des fautes peuvent subsister.")
                                                        : tr("Correction locale : des fautes peuvent subsister."))
                     : m_checked && m_items.isEmpty()
                         ? (m_checkScope.hasSelection() ? tr("Aucune faute restante dans la sélection.") : tr("Aucune faute restante."))
                     : m_checked && m_checkScope.hasSelection() ? tr("Seule la sélection a été corrigée.")
                                                      : QString());
}

void CorrectorWindow::selectItem(int id)
{
    if (m_center->currentWidget() == m_preview) {
        if (!id)
            m_edit->setTextCursor(activeCursor());
        m_center->setCurrentWidget(m_edit);
    }
    m_currentId = id;
    if (const Item *item = currentItem()) {
        QTextCursor c = item->cursor;
        c.setPosition(c.selectionEnd()); // sans sélection : la suite viserait sinon ce seul mot
        m_edit->setTextCursor(c);
        m_edit->ensureCursorVisible();
    }
    updateMarks();
    m_list->setCurrentId(id);
    placeBubble();
    updateControls();
}

void CorrectorWindow::step(int direction)
{
    const auto items = shownItems();
    if (items.isEmpty())
        return;
    qsizetype index = -1;
    for (qsizetype k = 0; k < items.size(); ++k)
        if (items[k]->id == m_currentId)
            index = k;
    index = index < 0 ? (direction > 0 ? 0 : items.size() - 1)
                      : (index + direction + items.size()) % items.size();
    selectItem(items[index]->id);
}

void CorrectorWindow::removeAndAdvance(int id)
{
    const auto items = shownItems();
    int next = 0;
    for (qsizetype k = 0; k < items.size(); ++k)
        if (items[k]->id == id)
            next = k + 1 < items.size() ? items[k + 1]->id : k > 0 ? items[0]->id : 0;
    m_items.removeIf([id](const Item &i) { return i.id == id; });
    m_currentId = next;
    refresh();
    selectItem(next);
}

void CorrectorWindow::apply(QList<std::pair<QTextCursor, QString>> edits)
{
    const auto freeze = [this](bool on) {
        for (Item &i : m_items)
            i.cursor.setKeepPositionOnInsert(on);
    };
    freeze(true);
    QTextCursor block(m_edit->document());
    block.beginEditBlock();
    for (auto &[cursor, correction] : edits)
        cursor.insertText(correction);
    block.endEditBlock();
    freeze(false); // une lettre tapée au bout d'un mot doit, elle, périmer sa faute
}

void CorrectorWindow::acceptItem(int id)
{
    const auto it = std::find_if(m_items.begin(), m_items.end(), [id](const Item &i) { return i.id == id; });
    if (it == m_items.end() || m_edit->isReadOnly() || it->issue.correction == it->issue.error)
        return;
    const std::pair edit(it->cursor, it->issue.correction);
    removeAndAdvance(id);
    apply({edit});
    placeBubble();
}

void CorrectorWindow::acceptAlternative(int index)
{
    for (Item &i : m_items)
        if (i.id == m_currentId && index >= 0 && index < i.issue.alternatives.size()) {
            i.issue.correction = i.issue.alternatives[index];
            return acceptItem(i.id);
        }
}

void CorrectorWindow::acceptAll(const Item *sameAs)
{
    if (m_session.running() || m_edit->isReadOnly())
        return;
    QList<std::pair<QTextCursor, QString>> edits;
    QSet<int> ids;
    for (const Item *i : groupedItems(sameAs)) {
        edits << std::pair(i->cursor, i->issue.correction);
        ids << i->id;
    }
    if (edits.isEmpty())
        return;
    m_center->setCurrentWidget(m_edit);
    // En relecture, passer à la première faute restante après celle qu'on traitait.
    int next = 0;
    if (sameAs) {
        const auto items = shownItems();
        const auto index = items.indexOf(sameAs);
        for (qsizetype k = 1; k < items.size(); ++k) {
            const int id = items[(index + k) % items.size()]->id;
            if (!ids.contains(id)) {
                next = id;
                break;
            }
        }
    }
    m_items.removeIf([&](const Item &i) { return ids.contains(i.id); });
    m_currentId = 0;
    apply(edits);
    m_message = edits.size() == 1 ? tr("Une correction appliquée. Ctrl+Z pour revenir en arrière.")
                                  : tr("%1 corrections appliquées. Ctrl+Z pour revenir en arrière.").arg(edits.size());
    refresh();
    if (next)
        selectItem(next);
    else
        m_edit->setFocus();
}

void CorrectorWindow::ignoreItem(int id)
{
    if (id != 0)
        removeAndAdvance(id);
}

void CorrectorWindow::learnItem(int id)
{
    const auto it = std::find_if(m_items.begin(), m_items.end(), [id](const Item &i) { return i.id == id; });
    if (it == m_items.end())
        return;
    const QString word = it->issue.error;
    Settings::addPersonalWord(word);
    removeAndAdvance(id);
    m_items.removeIf([&](const Item &i) { return i.issue.error == word; });
    refresh();
}

void CorrectorWindow::placeBubble()
{
    const Item *item = currentItem();
    if (!item || m_edit->isReadOnly()) {
        m_bubble->hide();
        return;
    }
    const Issue &i = item->issue;
    const bool fixable = i.correction != i.error;
    const Family family = familyOf(i);
    // Barrer une virgule la rendrait illisible.
    m_bubbleTitle->setText(!fixable ? u"<b>%1</b>"_s.arg(html(i.error))
                                    : (family == Family::Typography ? u"%1 → <b>%2</b>"_s : u"<s>%1</s> → <b>%2</b>"_s)
                                          .arg(html(shownText(i.error, family)), html(shownText(i.correction, family))));
    m_bubbleAccept->setVisible(fixable);
    const auto similar = fixable && !m_session.running() ? groupedItems(item).size() : 0;
    m_bubbleSimilar->setVisible(similar > 1);
    if (similar > 1)
        m_bubbleSimilar->setText(tr("Corriger les %1 occurrences").arg(similar));
    QStringList others;
    for (int k = 0; k < std::min<int>(6, int(i.alternatives.size())); ++k)
        others << u"<a href='%1'>%2</a>"_s.arg(k).arg(html(i.alternatives[k]));
    m_bubbleOthers->setText(tr("Ou : %1").arg(others.join(u" · "_s)));
    m_bubbleOthers->setVisible(!others.isEmpty());
    m_bubbleText->setText(u"<i>%1</i> – %2"_s.arg(html(i.category), html(i.explanation)));

    const QRect view = m_edit->viewport()->rect();
    const int width = std::min(380, view.width() - 16);
    m_bubble->setFixedWidth(std::max(width, 120));
    m_bubble->setFixedHeight(m_bubble->layout()->hasHeightForWidth()
                                 ? m_bubble->layout()->totalHeightForWidth(m_bubble->width())
                                 : m_bubble->sizeHint().height());
    QTextCursor c = item->cursor;
    c.setPosition(item->cursor.selectionStart());
    const QRect word = m_edit->cursorRect(c);
    if (word.bottom() < 0 || word.top() > view.bottom()) {
        m_bubble->hide(); // le mot a défilé hors de la vue
        return;
    }
    int y = word.bottom() + 6;
    if (y + m_bubble->height() > view.bottom() && word.top() - 6 - m_bubble->height() >= 0)
        y = word.top() - 6 - m_bubble->height();
    y = std::clamp(y, 0, std::max(0, view.height() - m_bubble->height()));
    m_bubble->move(std::clamp(word.left(), 4, std::max(4, view.width() - m_bubble->width() - 8)), y);
    m_bubble->show();
    m_bubble->raise();
}

void CorrectorWindow::setZoom(int delta)
{
    QSettings s;
    const int zoom = std::clamp(s.value(u"fenetre/zoom"_s, 1).toInt() + delta, -4, 20);
    s.setValue(u"fenetre/zoom"_s, zoom);
    QFont f = QApplication::font();
    if (f.pointSizeF() > 0)
        f.setPointSizeF(std::max(5.0, f.pointSizeF() + zoom));
    m_edit->setFont(f);
    m_preview->setFont(f);
    m_proposalView->setFont(f);
    placeBubble();
}
