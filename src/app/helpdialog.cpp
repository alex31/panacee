// SPDX-License-Identifier: GPL-3.0-or-later
#include "helpdialog.h"
#include <QDialogButtonBox>
#include <QHBoxLayout>
#include <QLineEdit>
#include <QListWidget>
#include <QPushButton>
#include <QScreen>
#include <QShortcut>
#include <QSignalBlocker>
#include <QTextBrowser>

using namespace Qt::StringLiterals;

namespace {

struct Chapter {
    HelpDialog::Topic topic;
    QString title;
    QList<std::pair<QString, QString>> entries;
};

// Qt choisit les raccourcis standard en fonction du bureau, notamment pour Rétablir.
QString key(QKeySequence::StandardKey action)
{
    const QKeySequence sequence(action);
    if (sequence == QKeySequence(Qt::Key_Exit)) return u"Touche Quitter"_s;
    if (sequence == QKeySequence(Qt::Key_Settings)) return u"Touche Paramètres"_s;
    return sequence.toString(QKeySequence::NativeText).replace(u"Shift"_s, u"Maj"_s);
}

const QList<Chapter> &guide()
{
    static const QList<Chapter> chapters = {
        {HelpDialog::Start, u"Premiers pas"_s, {
            {u"1. Préparer le texte"_s, u"Écrivez, collez du texte ou ouvrez un fichier avec Fichier → Ouvrir. Pour vérifier seulement un passage, sélectionnez-le avant de lancer la correction."_s},
            {u"2. Corriger en local"_s, u"Cliquez sur ce bouton pour vérifier le français et l’anglais sur votre ordinateur. Panacée reconnaît la langue phrase par phrase. Grammalecte complète la correction française."_s},
            {u"3. Lire l’aperçu"_s, u"Le trait rouge ondulé signale une faute possible. Le cadre vert montre la proposition. Pour « C’est un essay pour vouar », Panacée propose « essai » et « voir ». Le texte reste intact à cette étape."_s},
            {u"4. Choisir"_s, u"Cliquez sur « Passer en revue » pour examiner les propositions une par une ou sur « Tout accepter » pour les appliquer en groupe. « Modifier le texte » permet de reprendre la saisie."_s},
            {u"5. Récupérer le texte"_s, u"Enregistrez votre fichier ou choisissez « Copier et fermer ». Si vous venez d’une autre application, cliquez sur « Remplacer dans… » pour lui rendre le texte corrigé."_s},
        }},
        {HelpDialog::Review, u"Relecture"_s, {
            {u"Examiner une faute"_s, u"Cliquez sur un mot souligné ou sur son cadre. La bulle explique la règle. « Corriger » applique la proposition et passe à la suivante. « Ignorer » conserve le texte et retire ce signalement."_s},
            {u"Choisir une variante"_s, u"Un mot souligné sans cadre n’a pas de remplacement automatique. Pour un mot inconnu, le moteur local propose d’abord les graphies qu’il juge les plus probables. Cliquez sur celle qui convient ou modifiez le texte à la main."_s},
            {u"Corriger les occurrences"_s, u"Ce bouton apparaît quand la même graphie reçoit la même correction dans la même catégorie. Il indique combien de fois la correction sera appliquée dans le groupe affiché."_s},
            {u"Filtrer"_s, u"À gauche, choisissez Langue, Sens, Typographie ou Style. « Accepter le groupe » agit uniquement sur cette famille. Cliquez sur « Tout » pour revoir les autres propositions."_s},
            {u"Style"_s, u"Activez « Typographie et style » pour les remarques facultatives en français. Pour accepter les suggestions de style en groupe, sélectionnez « Style ». Les remarques sans solution restent à examiner."_s},
            {u"Revenir en arrière"_s, u"« Vue d’ensemble » retrouve l’aperçu des propositions restantes. Ctrl+Z annule la dernière modification, même si vous avez corrigé plusieurs occurrences ensemble."_s},
        }},
        {HelpDialog::Keyboard, u"Raccourcis clavier"_s, {
            {u"Ctrl+K ou F7"_s, u"Lancer la correction avec le moteur en gras ou arrêter le traitement en cours. Si une directive est saisie, ce raccourci demande une reformulation à l’IA."_s},
            {u"Alt+↓ ou Alt+↑"_s, u"Ouvrir la relecture ou passer à la faute suivante ou précédente."_s},
            {u"Ctrl+Entrée"_s, u"Accepter la correction de la faute affichée dans la bulle."_s},
            {u"Ctrl+I"_s, u"Ignorer la faute en cours."_s},
            {u"Ctrl+Maj+Entrée"_s, u"Appliquer les corrections du groupe affiché. Le style reste à part sauf si vous l’avez sélectionné."_s},
            {u"Ctrl+D"_s, u"Ajouter le mot signalé au dictionnaire personnel."_s},
            {u"Ctrl+Maj+D"_s, u"Rechercher la sélection ou le mot sous le curseur dans les dictionnaires."_s},
            {u"Ctrl+T"_s, u"Activer ou désactiver la typographie et le style."_s},
            {u"Entrée"_s, u"Dans la liste de droite, accepter la proposition sélectionnée. Dans le champ de directive, lancer la demande."_s},
            {u"Échap"_s, u"En relecture, revenir à l’aperçu. Depuis l’aperçu, revenir au texte. Dans cette aide, fermer la fenêtre."_s},
            {key(QKeySequence::Undo), u"Annuler la dernière modification du texte."_s},
            {key(QKeySequence::Redo), u"Rétablir la modification annulée."_s},
            {key(QKeySequence::Open), u"Ouvrir un fichier texte."_s},
            {key(QKeySequence::Save), u"Enregistrer le fichier."_s},
            {key(QKeySequence::SaveAs), u"Enregistrer sous un autre nom."_s},
            {key(QKeySequence::SelectAll), u"Sélectionner tout le texte dans la zone active."_s},
            {key(QKeySequence::Copy), u"Copier la sélection. Dans l’aperçu, les cadres de correction sont exclus de la copie."_s},
            {key(QKeySequence::Cut) + u" ou "_s + key(QKeySequence::Paste), u"Couper la sélection ou coller le contenu du presse-papiers dans le texte modifiable."_s},
            {u"Ctrl+Maj+C"_s, u"Copier tout le texte puis fermer la fenêtre. Avec un connecteur, vous devrez le coller vous-même."_s},
            {key(QKeySequence::ZoomIn) + u" ou "_s + key(QKeySequence::ZoomOut), u"Agrandir ou réduire le texte."_s},
            {key(QKeySequence::Preferences), u"Ouvrir Édition → Réglages."_s},
            {key(QKeySequence::Quit), u"Fermer le correcteur avec Fichier → Quitter."_s},
            {u"F1"_s, u"Ouvrir cette aide. Utilisez Ctrl+F pour y chercher un mot ou un raccourci."_s},
        }},
        {HelpDialog::Mouse, u"Clics de souris"_s, {
            {u"Cliquer et faire glisser"_s, u"Dans le texte, sélectionnez le passage à vérifier. Panacée étend la sélection aux mots entiers pour la correction."_s},
            {u"Clic gauche sur une faute"_s, u"Cliquez sur le mot souligné ou sur la proposition encadrée pour ouvrir la bulle et voir les variantes disponibles."_s},
            {u"Clic sur une variante"_s, u"Dans la bulle, cliquer sur un autre mot proposé applique immédiatement cette variante à l’occurrence en cours."_s},
            {u"Clic dans le texte"_s, u"En relecture, cliquez en dehors des mots soulignés pour fermer la bulle et placer le curseur."_s},
            {u"Clic dans la liste de droite"_s, u"Un clic sur une ligne montre la faute dans le texte. Un double-clic accepte la correction principale si elle existe."_s},
            {u"Clic dans la liste de gauche"_s, u"Choisissez une famille pour filtrer les propositions. Cliquez sur Tout pour lever le filtre."_s},
            {u"Clic droit dans l’éditeur"_s, u"Sur un mot du texte modifiable, choisissez « Chercher… dans les dictionnaires ». Si l’aperçu est affiché, cliquez d’abord sur « Modifier le texte »."_s},
            {u"Clic dans une fiche"_s, u"Dans les dictionnaires, survolez un mot pour le souligner, puis cliquez dessus pour consulter sa fiche."_s},
        }},
        {HelpDialog::Dictionary, u"Dictionnaires"_s, {
            {u"Chercher un mot"_s, u"Depuis le correcteur, placez le curseur sur le mot et appuyez sur Ctrl+Maj+D. Dans les dictionnaires, saisissez un mot puis appuyez sur Entrée ou choisissez une suggestion."_s},
            {u"Ctrl+L ou Ctrl+F"_s, u"Revenir au champ de recherche et sélectionner son contenu. Depuis une fiche, taper une lettre commence aussi une nouvelle recherche."_s},
            {u"Alt+1"_s, u"Lire les définitions et les exemples."_s},
            {u"Alt+2"_s, u"Consulter les synonymes."_s},
            {u"Alt+3"_s, u"Afficher la conjugaison. Choisissez la voix et, si nécessaire, la forme au féminin."_s},
            {u"Alt+4"_s, u"Voir les cooccurrences, les mots que l’on emploie souvent ensemble."_s},
            {u"Alt+← ou Alt+→"_s, u"Revenir à la fiche précédente ou avancer dans l’historique. Les flèches de la barre d’outils font de même."_s},
            {u"Échap ou "_s + key(QKeySequence::Close), u"Fermer les dictionnaires."_s},
        }},
        {HelpDialog::Connectors, u"Connecteurs"_s, {
            {u"Activation"_s, u"Dans Édition → Réglages, cliquez sur Activer en face de l’application. Les raccourcis ci-dessous s’utilisent dans cette application."_s},
            {u"Firefox et Thunderbird"_s, u"Sous Ubuntu, utilisez les versions en paquets .deb. Les versions Snap sont incompatibles. Installez aussi le fichier .xpi correspondant depuis le gestionnaire de modules. Le paquet de Panacée les fournit dans /usr/share/panacee/."_s},
            {u"Firefox · Ctrl+Maj+F7"_s, u"Placez le curseur dans un champ ou sélectionnez un passage. Vous pouvez aussi cliquer sur l’icône Panacée."_s},
            {u"Thunderbird · Ctrl+Maj+F7"_s, u"Dans la fenêtre de rédaction, utilisez le raccourci ou le bouton Panacée. Les citations et la signature sont préservées."_s},
            {u"LibreOffice · Ctrl+Maj+F7"_s, u"Fermez LibreOffice avant l’activation. Dans Writer, Calc, Impress ou Draw, utilisez le menu Panacée ou le raccourci pour vérifier la sélection, le document ou la feuille active."_s},
            {u"WordCraft · Meta+K"_s, u"Dans WordCraft, ouvrez Fichier → Options → Agents et cochez « Let AI agents use this window ». Le raccourci fonctionne sous KDE. Ailleurs, choisissez « Corriger dans WordCraft » dans le menu des applications. Panacée relit le document ouvert, ou la sélection. Les notes, les images et la mise en forme sont préservées."_s},
            {u"Claws Mail · Ctrl+Maj+X"_s, u"Fermez Claws Mail avant l’activation. En rédaction, ouvrez l’éditeur externe pour relire le message. Les citations et la signature sont préservées."_s},
            {u"Renvoyer le texte"_s, u"Après relecture, cliquez sur « Remplacer dans… » pour transmettre les changements. Si le retour échoue, utilisez « Copier et fermer », puis collez le texte dans l’application d’origine."_s},
        }},
        {HelpDialog::Settings, u"Réglages et IA"_s, {
            {u"Correction locale"_s, u"Panacée démarre en local. Pour garder votre texte sur l’ordinateur, cliquez sur Corriger en local. Ce mode fonctionne sans clé d’API."_s},
            {u"Correction avec l’IA"_s, u"Ce bouton envoie le texte à OpenAI et peut entraîner une facturation. Configurez la clé d’API, le modèle et le raisonnement dans Édition → Réglages."_s},
            {u"Reformulation"_s, u"Sélectionnez un passage ou gardez tout le texte. Saisissez une directive, par exemple « Raccourcis ce message », puis cliquez sur « Reformuler avec l’IA ». Comparez les versions avec « Voir les différences » avant de choisir « Adopter » ou « Garder l’original »."_s},
            {u"Dictionnaire personnel"_s, u"Dans Édition → Réglages, ajoutez ou retirez les mots à ignorer, à raison d’un mot par ligne."_s},
            {u"Typographie et style"_s, u"Dans les réglages, choisissez les remarques à afficher et le seuil de longueur des phrases. Ctrl+T active ou désactive ces vérifications."_s},
            {u"Mettre à jour…"_s, u"Le bouton en bas à droite apparaît quand une version plus récente est disponible pour votre système. Cliquez dessus pour consulter la version et confirmer le téléchargement des deux paquets."_s},
            {u"Vérifier les mises à jour"_s, u"Panacée consulte GitHub en arrière-plan et conserve le résultat 24 heures. Dans Aide, décochez « Vérifier automatiquement les mises à jour » pour désactiver cette consultation ou choisissez « Rechercher des mises à jour… » pour vérifier immédiatement."_s},
        }},
    };
    return chapters;
}

QString searchable(QString text)
{
    text = text.toCaseFolded().normalized(QString::NormalizationForm_D);
    text.removeIf([](QChar c) { return c.isMark() || c.isSpace(); });
    return text.replace(u'’', u'\'').replace(u"shift+"_s, u"maj+"_s).replace(u"double-clic"_s, u"doubleclic"_s);
}

} // namespace

HelpDialog::HelpDialog(QWidget *owner) : QDialog(owner)
{
    setWindowTitle(tr("Aide de Panacée"));
    resize(QSize(850, 580).boundedTo(owner->screen()->availableGeometry().size() - QSize(40, 60)));
    m_topics = new QListWidget;
    m_topics->setAccessibleName(tr("Rubriques de l’aide"));
    for (const Chapter &chapter : guide()) {
        auto *item = new QListWidgetItem(chapter.title, m_topics);
        item->setSizeHint(m_topics->fontMetrics().size(Qt::TextSingleLine, chapter.title) + QSize(24, 16));
    }
    m_topics->setFixedWidth(m_topics->sizeHintForColumn(0) + 20);
    m_page = new QTextBrowser;
    m_page->setAccessibleName(tr("Contenu de l’aide"));
    m_page->setOpenLinks(false);
    m_page->document()->setDocumentMargin(16);
    m_search = new QLineEdit;
    m_search->setClearButtonEnabled(true);
    m_search->setAccessibleName(tr("Rechercher dans l’aide"));
    m_search->setPlaceholderText(tr("Rechercher dans toute l’aide…  (Ctrl+F)"));
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Close);
    buttons->button(QDialogButtonBox::Close)->setAutoDefault(false);
    auto *body = new QHBoxLayout;
    body->addWidget(m_topics);
    body->addWidget(m_page, 1);
    auto *layout = new QVBoxLayout(this);
    layout->addWidget(m_search);
    layout->addLayout(body, 1);
    layout->addWidget(buttons);

    connect(m_topics, &QListWidget::currentRowChanged, this, [this](int row) {
        if (row >= 0)
            selectTopic(guide().at(row).topic);
    });
    connect(m_search, &QLineEdit::textChanged, this, &HelpDialog::render);
    connect(new QShortcut(QKeySequence::Find, this), &QShortcut::activated, this, [this] {
        m_search->setFocus();
        m_search->selectAll();
    });
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
}

void HelpDialog::showFor(QWidget *owner, Topic topic)
{
    auto *dialog = owner->findChild<HelpDialog *>(Qt::FindDirectChildrenOnly);
    if (!dialog)
        dialog = new HelpDialog(owner);
    dialog->selectTopic(topic);
    dialog->show();
    dialog->raise();
    dialog->activateWindow();
    dialog->m_topics->setFocus();
}

void HelpDialog::selectTopic(Topic topic)
{
    m_topic = topic;
    const QSignalBlocker blocker(m_search);
    m_search->clear();
    render();
}

void HelpDialog::render()
{
    const QString query = searchable(m_search->text());
    const QSignalBlocker blocker(m_topics);
    if (!query.isEmpty())
        m_topics->setCurrentRow(-1);
    const QString background = m_page->palette().color(QPalette::AlternateBase).name();
    QString html;
    for (int row = 0; row < guide().size(); ++row) {
        const auto &chapter = guide().at(row);
        if (query.isEmpty()) {
            if (chapter.topic != m_topic)
                continue;
            m_topics->setCurrentRow(row);
        }
        const bool all = query.isEmpty() || searchable(chapter.title).contains(query);
        QString rows;
        for (const auto &[label, detail] : chapter.entries) {
            if (!all && !searchable(label).contains(query) && !searchable(detail).contains(query))
                continue;
            rows += u"<tr><td bgcolor='%1' width='29%'><b>%2</b></td><td>%3</td></tr>"_s
                        .arg(background, label.toHtmlEscaped(), detail.toHtmlEscaped());
        }
        if (!rows.isEmpty())
            html += u"<h2>%1</h2><table width='100%' cellpadding='8' cellspacing='2'>%2</table>"_s
                        .arg(chapter.title.toHtmlEscaped(), rows);
    }
    if (html.isEmpty())
        html = tr("Aucun résultat. Essayez un autre mot ou sélectionnez une rubrique.");
    m_page->setHtml(html);
    m_page->moveCursor(QTextCursor::Start);
}
