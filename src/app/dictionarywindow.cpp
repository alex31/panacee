// SPDX-License-Identifier: GPL-3.0-or-later
#include "dictionarywindow.h"
#include "helpdialog.h"
#include <QAbstractItemView>
#include <QCheckBox>
#include <QCloseEvent>
#include <QComboBox>
#include <QCompleter>
#include <QDate>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QLocale>
#include <QMouseEvent>
#include <QScrollBar>
#include <QSettings>
#include <QShortcut>
#include <QStringListModel>
#include <QStyle>
#include <QTabBar>
#include <QTabWidget>
#include <QTextBlock>
#include <QToolBar>
#include <QToolButton>
#include <QUrl>
#include <algorithm>

using namespace Qt::StringLiterals;
using namespace Dico;

namespace {

QString esc(const QString &s) { return s.toHtmlEscaped(); }

QString mix(const QColor &a, const QColor &b, double share)
{
    const auto m = [share](int x, int y) { return int(x * share + y * (1 - share)); };
    return QColor(m(a.red(), b.red()), m(a.green(), b.green()), m(a.blue(), b.blue())).name();
}

// Couleurs prises dans le thème, clair ou sombre.
struct Colors {
    QString muted, link, rule;
    explicit Colors(const QPalette &p)
        : muted(mix(p.color(QPalette::Text), p.color(QPalette::Base), 0.62)), link(p.color(QPalette::Link).name()),
          rule(mix(p.color(QPalette::Text), p.color(QPalette::Base), 0.18))
    {
        // Sans thème de bureau, Qt donne un bleu pur, criard ou illisible.
        if (p.color(QPalette::Link) == QColor(Qt::blue))
            link = p.color(QPalette::Base).lightness() < 128 ? u"#7ab8f5"_s : u"#1a5fb4"_s;
    }
};

QString link(const QString &word, const QString &label = {})
{
    return u"<a href=\"mot:%1\">%2</a>"_s.arg(QString::fromLatin1(QUrl::toPercentEncoding(word)), esc(label.isEmpty() ? word : label));
}

QString colored(const QString &text, const QString &color) { return u"<span style=\"color:%1\">%2</span>"_s.arg(color, text); }

QString heading(const QString &text, const Colors &c)
{
    return u"<p style=\"margin-top:16px; margin-bottom:4px\"><b>%1</b></p>"_s.arg(colored(esc(text), c.muted));
}

QString rule(const Colors &c) { return u"<hr style=\"background-color:%1\">"_s.arg(c.rule); }

QString capitalized(QString s)
{
    if (!s.isEmpty())
        s[0] = s[0].toUpper();
    return s;
}

QString message(const QString &text) { return u"<p style=\"margin:16px\">%1</p>"_s.arg(text); }

} // namespace

// --- Page cliquable ---------------------------------------------------------

WordView::WordView(QWidget *parent) : QTextBrowser(parent)
{
    setFrameShape(QFrame::NoFrame);
    setOpenLinks(false);
    setMouseTracking(true);
    document()->setDocumentMargin(14);
    connect(this, &QTextBrowser::anchorClicked, this, [this](const QUrl &url) {
        if (url.scheme() == u"mot")
            emit wordClicked(url.path(QUrl::FullyDecoded));
        else if (url.scheme() == u"action")
            emit actionClicked(url.path(QUrl::FullyDecoded));
    });
}

void WordView::setPage(const QString &html, bool keepPosition)
{
    const int position = verticalScrollBar()->value();
    setExtraSelections({});
    const Colors c(palette());
    document()->setDefaultStyleSheet(u"a { color:%1; text-decoration:none; }"_s.arg(c.link));
    setHtml(html);
    verticalScrollBar()->setValue(keepPosition ? position : 0);
}

QTextCursor WordView::wordUnder(const QPoint &position) const
{
    QTextCursor c = cursorForPosition(position);
    const QTextBlock block = c.block();
    const QString text = block.text();
    qsizetype at = c.positionInBlock();
    const auto part = [&](qsizetype i) {
        return i >= 0 && i < text.size() && (text[i].isLetter() || text[i].isMark() || ((text[i] == u'-' || text[i] == u'\'' || text[i] == u'’')
            && i > 0 && i + 1 < text.size() && text[i - 1].isLetter() && text[i + 1].isLetter()));
    };
    if (!part(at) && !part(--at))
        return {};
    qsizetype from = at, to = at + 1;
    while (part(from - 1))
        --from;
    while (part(to))
        ++to;
    c.setPosition(block.position() + int(from));
    // cursorForPosition donne toujours un mot, même loin dans la marge.
    const QRect first = cursorRect(c);
    c.setPosition(block.position() + int(to), QTextCursor::KeepAnchor);
    const QRect last = cursorRect(c);
    if (position.y() < first.top() || position.y() > last.bottom() || (first.top() == last.top() && (position.x() < first.left() - 2 || position.x() > last.right() + 2)))
        return {};
    return c;
}

void WordView::mouseMoveEvent(QMouseEvent *event)
{
    QTextBrowser::mouseMoveEvent(event);
    if (event->buttons() || !anchorAt(event->position().toPoint()).isEmpty())
        return setExtraSelections({});
    const QTextCursor c = wordUnder(event->position().toPoint());
    if (!c.hasSelection()) {
        viewport()->setCursor(Qt::IBeamCursor);
        return setExtraSelections({});
    }
    ExtraSelection s;
    s.cursor = c;
    s.format.setFontUnderline(true);
    setExtraSelections({s});
    viewport()->setCursor(Qt::PointingHandCursor);
}

void WordView::mouseReleaseEvent(QMouseEvent *event)
{
    const QPoint p = event->position().toPoint();
    const bool plain = event->button() == Qt::LeftButton && !textCursor().hasSelection() && anchorAt(p).isEmpty();
    QTextBrowser::mouseReleaseEvent(event);
    if (plain)
        if (const QTextCursor c = wordUnder(p); c.hasSelection())
            emit wordClicked(c.selectedText());
}

void WordView::leaveEvent(QEvent *event)
{
    QTextBrowser::leaveEvent(event);
    setExtraSelections({});
}

void WordView::resizeEvent(QResizeEvent *event)
{
    QTextBrowser::resizeEvent(event);
    if (event->size().width() != event->oldSize().width())
        emit resized();
}

// --- Fenêtre ----------------------------------------------------------------

DictionaryWindow::DictionaryWindow(const QString &database, QWidget *parent)
    : QMainWindow(parent), m_dictionary(database), m_conjugator(Conjugator::instance())
{
    buildUi();
    const QSettings s;
    if (!restoreGeometry(s.value(u"dictionnaires/geometrie"_s).toByteArray()))
        resize(860, 700);
    look({});
}

void DictionaryWindow::buildUi()
{
    m_search = new QLineEdit;
    m_search->setPlaceholderText(tr("Chercher un mot"));
    m_search->setClearButtonEnabled(true);
    m_suggestions = new QStringListModel(this);
    m_completer = new QCompleter(m_suggestions, this);
    m_completer->setCompletionMode(QCompleter::UnfilteredPopupCompletion);
    m_completer->setMaxVisibleItems(12);
    m_search->setCompleter(m_completer);
    connect(m_search, &QLineEdit::textEdited, this, [this](const QString &t) { m_suggestions->setStringList(m_dictionary.suggestions(t)); });
    connect(m_search, &QLineEdit::returnPressed, this, [this] { look(m_search->text()); });
    // Différé : la liste écrit encore son choix dans le champ.
    connect(m_completer, qOverload<const QString &>(&QCompleter::activated), this, &DictionaryWindow::look, Qt::QueuedConnection);

    auto *bar = addToolBar(tr("Recherche"));
    bar->setObjectName(u"recherche"_s);
    bar->setMovable(false);
    m_back = bar->addAction(QIcon::fromTheme(u"go-previous"_s, style()->standardIcon(QStyle::SP_ArrowBack)), tr("Mot précédent"), this, [this] { step(-1); });
    m_back->setShortcuts({QKeySequence(Qt::ALT | Qt::Key_Left), QKeySequence(Qt::Key_Back)});
    m_forward = bar->addAction(QIcon::fromTheme(u"go-next"_s, style()->standardIcon(QStyle::SP_ArrowForward)), tr("Mot suivant"), this, [this] { step(1); });
    m_forward->setShortcuts({QKeySequence(Qt::ALT | Qt::Key_Right), QKeySequence(Qt::Key_Forward)});
    bar->addWidget(m_search);
    auto *help = bar->addAction(QIcon::fromTheme(u"help-contents"_s, style()->standardIcon(QStyle::SP_DialogHelpButton)),
                                tr("Aide des dictionnaires"), this, [this] { HelpDialog::showFor(this, HelpDialog::Dictionary); });
    help->setShortcut(Qt::Key_F1);

    m_title = new QLabel;
    m_title->setTextFormat(Qt::PlainText);
    QFont big = font();
    big.setPointSizeF(big.pointSizeF() * 1.9);
    big.setBold(true);
    m_title->setFont(big);
    m_subtitle = new QLabel;
    m_subtitle->setTextFormat(Qt::RichText);
    m_subtitle->setWordWrap(true);
    connect(m_subtitle, &QLabel::linkActivated, this, [this](const QString &href) {
        const int i = QUrl(href).path().toInt();
        if (i >= 0 && i < m_hits.size())
            search(m_text, m_hits[i].id);
    }, Qt::QueuedConnection);

    m_tabs = new QTabWidget;
    m_tabs->setDocumentMode(true);
    const QString names[] = {tr("Définitions"), tr("Synonymes"), tr("Conjugaison"), tr("Cooccurrences")};
    for (int i = 0; i < 4; ++i) {
        m_views[i] = new WordView;
        connect(m_views[i], &WordView::wordClicked, this, &DictionaryWindow::look);
        connect(m_views[i], &WordView::actionClicked, this, [this, i](const QString &list) {
            m_expanded << list;
            view(i)->setPage(i == Definitions ? definitionsHtml() : i == Synonyms ? synonymsHtml() : collocationsHtml(), true);
        }, Qt::QueuedConnection);
        m_views[i]->installEventFilter(this);
        QWidget *page = m_views[i];
        if (i == Conjugation) {
            m_voice = new QComboBox;
            m_voice->setSizeAdjustPolicy(QComboBox::AdjustToContents);
            m_feminine = new QCheckBox(tr("Au féminin"));
            m_verbInfo = new QLabel;
            m_verbInfo->setTextFormat(Qt::PlainText);
            m_verbInfo->setWordWrap(true);
            connect(m_voice, &QComboBox::activated, this, [this] { renderConjugation(true); });
            connect(m_feminine, &QCheckBox::toggled, this, [this] { renderConjugation(true); });
            auto *options = new QHBoxLayout;
            options->setContentsMargins(14, 8, 14, 4);
            options->addWidget(m_voice);
            options->addWidget(m_feminine);
            options->addSpacing(12);
            options->addWidget(m_verbInfo, 1);
            page = new QWidget;
            auto *layout = new QVBoxLayout(page);
            layout->setContentsMargins(0, 0, 0, 0);
            layout->setSpacing(0);
            layout->addLayout(options);
            layout->addWidget(m_views[i], 1);
            // Différé : l'apparition de la barre de défilement redimensionne aussi la page.
            connect(m_views[i], &WordView::resized, this, [this] {
                if (conjugationColumns() != m_columns)
                    renderConjugation(true);
            }, Qt::QueuedConnection);
        }
        m_tabs->addTab(page, names[i]);
        m_tabs->setTabToolTip(i, tr("Alt+%1").arg(i + 1));
        auto *key = new QShortcut(QKeySequence(Qt::ALT | Qt::Key(Qt::Key_1 + i)), this);
        connect(key, &QShortcut::activated, this, [this, i] {
            if (m_tabs->isTabEnabled(i)) {
                m_tabs->setCurrentIndex(i);
                m_tab = i;
            }
        });
    }
    connect(m_tabs, &QTabWidget::tabBarClicked, this, [this](int i) {
        if (i >= 0 && m_tabs->isTabEnabled(i))
            m_tab = i;
    });

    m_credit = new QLabel;
    m_credit->setTextFormat(Qt::RichText);
    m_credit->setOpenExternalLinks(true);
    m_credit->setWordWrap(true);

    auto *head = new QVBoxLayout;
    head->setContentsMargins(14, 10, 14, 6);
    head->setSpacing(2);
    head->addWidget(m_title);
    head->addWidget(m_subtitle);
    auto *central = new QWidget;
    auto *layout = new QVBoxLayout(central);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);
    layout->addLayout(head);
    layout->addWidget(m_tabs, 1);
    auto *foot = new QHBoxLayout;
    foot->setContentsMargins(14, 4, 14, 6);
    foot->addWidget(m_credit);
    layout->addLayout(foot);
    setCentralWidget(central);

    const auto focusSearch = [this] {
        m_search->setFocus();
        m_search->selectAll();
    };
    for (const QKeySequence &k : {QKeySequence(Qt::CTRL | Qt::Key_L), QKeySequence(Qt::CTRL | Qt::Key_F)})
        connect(new QShortcut(k, this), &QShortcut::activated, this, focusSearch);
    connect(new QShortcut(Qt::Key_Escape, this), &QShortcut::activated, this, &QWidget::close);
    connect(new QShortcut(QKeySequence::Close, this), &QShortcut::activated, this, &QWidget::close);
}

QString DictionaryWindow::wordAt(const QString &text, qsizetype position)
{
    const auto part = [&](qsizetype i) {
        return i >= 0 && i < text.size() && (text[i].isLetter() || text[i].isMark() || text[i] == u'-' || text[i] == u'\'' || text[i] == u'’');
    };
    qsizetype from = position, to = position;
    while (part(from - 1))
        --from;
    while (part(to))
        ++to;
    while (from < to && !text[from].isLetter())
        ++from;
    while (to > from && !text[to - 1].isLetter() && !text[to - 1].isMark())
        --to;
    return text.mid(from, to - from);
}

// --- Recherche et historique -------------------------------------------------

void DictionaryWindow::look(const QString &text)
{
    const QString wanted = text.simplified().left(100);
    if (wanted.isEmpty()) {
        m_search->setFocus();
        if (m_place < 0)
            render();
        return;
    }
    search(wanted, 0);
}

void DictionaryWindow::search(const QString &text, qint64 id)
{
    if (!id)
        if (const QList<Hit> hits = m_dictionary.find(text); !hits.isEmpty())
            id = hits.first().id;
    if (m_place >= 0) {
        Place &now = m_history[m_place];
        now.scroll = view(m_tabs->currentIndex())->verticalScrollBar()->value();
        if (now.text == text && now.id == id)
            return display(now);
    }
    m_history.resize(m_place + 1);
    m_history.append({text, id, 0});
    ++m_place;
    display(m_history[m_place]);
}

void DictionaryWindow::step(int direction)
{
    const int to = m_place + direction;
    if (to < 0 || to >= m_history.size())
        return;
    m_history[m_place].scroll = view(m_tabs->currentIndex())->verticalScrollBar()->value();
    m_place = to;
    display(m_history[to]);
    view(m_tabs->currentIndex())->verticalScrollBar()->setValue(m_history[to].scroll);
}

void DictionaryWindow::display(const Place &place)
{
    m_text = place.text;
    m_hits = m_dictionary.find(m_text);
    m_article = place.id ? m_dictionary.article(place.id) : Article();
    m_expanded.clear();
    m_verb.clear();
    if (m_conjugator) {
        // Le verbe de la fiche, ou celui dont le texte est une forme : « marche » donne « marcher ».
        const QString word = QString(m_article.word).replace(u'’', u'\'');
        const QString base = word.startsWith(u"se ") ? word.mid(3) : word.startsWith(u"s'") ? word.mid(2) : word;
        m_verb = !word.isEmpty() && m_conjugator->knows(base) ? base : m_conjugator->infinitives(m_text).value(0);
    }
    m_search->setText(m_article.word.isEmpty() ? m_text : m_article.word);
    if (m_search->hasFocus())
        m_search->selectAll();
    render();
}

// --- Affichage ----------------------------------------------------------------

void DictionaryWindow::render()
{
    const Colors c(palette());
    m_back->setEnabled(m_place > 0);
    m_forward->setEnabled(m_place + 1 < m_history.size());
    const QString title = !m_article.word.isEmpty() ? m_article.word : !m_verb.isEmpty() ? m_verb : m_text;
    m_title->setText(title);
    m_title->setVisible(!title.isEmpty());
    setWindowTitle(title.isEmpty() ? tr("Dictionnaires – Panacée") : tr("%1 – Dictionnaires – Panacée").arg(title));

    // « chevaux : masculin pluriel », puis les autres fiches de la même forme.
    QStringList lines;
    if (!m_text.isEmpty() && m_conjugator && !title.isEmpty() && m_text.compare(title, Qt::CaseInsensitive) != 0)
        if (const QStringList d = m_conjugator->describe(m_text, title); !d.isEmpty())
            lines << u"<i>%1</i> : %2"_s.arg(esc(m_text), esc(d.join(u" ; "_s)));
    QStringList others;
    const auto written = [](const Hit &h) { return h.form.isEmpty() ? h.word : h.form; };
    const auto typed = [&](const Hit &h) { return written(h).compare(m_text, Qt::CaseInsensitive) == 0; };
    // Les mots qui diffèrent par un accent n'intéressent que si le texte cherché est lui-même mal accentué.
    const bool exact = std::any_of(m_hits.begin(), m_hits.end(), typed);
    for (int i = 0; i < m_hits.size() && others.size() < 8; ++i)
        if (m_hits[i].word != m_article.word && (!exact || typed(m_hits[i])))
            others << u"<a style=\"color:%1; text-decoration:none\" href=\"fiche:%2\">%3</a>"_s.arg(c.link).arg(i).arg(esc(m_hits[i].word));
    if (!others.isEmpty() && !m_article.word.isEmpty())
        lines << tr("Voir aussi : %1").arg(others.join(u", "_s));
    m_subtitle->setText(lines.join(u"<br>"_s));
    m_subtitle->setVisible(!lines.isEmpty());

    view(Definitions)->setPage(definitionsHtml());
    view(Synonyms)->setPage(synonymsHtml());
    view(Collocations)->setPage(collocationsHtml());
    m_voice->clear();
    if (m_conjugator && !m_verb.isEmpty())
        for (const Voice v : m_conjugator->voices(m_verb)) {
            static const QHash<Voice, QString> names = {{Voice::Active, tr("Forme active")}, {Voice::WithAvoir, tr("Avec « avoir »")},
                                                        {Voice::Pronominal, tr("Forme pronominale")}, {Voice::Passive, tr("Forme passive")}};
            m_voice->addItem(names[v], int(v));
        }
    renderConjugation();

    const bool known = !m_article.word.isEmpty();
    const bool synonyms = std::any_of(m_article.entries.begin(), m_article.entries.end(), [](const Entry &e) {
        return !e.synonyms.isEmpty() || !e.antonyms.isEmpty() || !e.hypernyms.isEmpty() || !e.hyponyms.isEmpty() || !e.related.isEmpty() || !e.paronyms.isEmpty();
    });
    m_tabs->setTabEnabled(Synonyms, known && synonyms);
    m_tabs->setTabEnabled(Conjugation, !m_verb.isEmpty());
    m_tabs->setTabEnabled(Collocations, known && !m_article.collocations.isEmpty());
    const bool onlyVerb = !known && !m_verb.isEmpty();
    m_tabs->setCurrentIndex(onlyVerb ? int(Conjugation) : m_tabs->isTabEnabled(m_tab) ? m_tab : int(Definitions));

    if (known) {
        const QDate date = QDate::fromString(m_dictionary.property(u"date"_s), Qt::ISODate);
        const QString url = u"https://fr.wiktionary.org/wiki/"_s + QString::fromLatin1(QUrl::toPercentEncoding(m_article.word));
        m_credit->setText(colored(tr("D'après le <a style=\"color:%1\" href=\"%2\">Wiktionnaire</a>%3, CC BY-SA 4.0. Cooccurrences tirées du Wiktionnaire, de Tatoeba et d'Europarl.")
                                      .arg(c.muted, url, date.isValid() ? tr(" de %1").arg(QLocale(QLocale::French).toString(date, u"MMMM yyyy"_s)) : QString()),
                                  c.muted));
    }
    m_credit->setVisible(known);
}

QString DictionaryWindow::notFoundHtml(const QString &text) const
{
    if (!m_dictionary.isOpen())
        return message(tr("%1<br><br>Les définitions, les synonymes et les cooccurrences demandent le fichier <b>dictionnaire.sqlite</b>. "
                          "Il se fabrique avec <b>outils/dictionnaire/construire.sh</b> (voir le fichier README).").arg(esc(m_dictionary.error()))
                       + (m_conjugator ? tr("<br><br>La conjugaison fonctionne sans lui : cherchez un verbe.") : QString()));
    if (text.isEmpty())
        return message(tr("Tapez un mot, même conjugué ou au pluriel, puis Entrée."));
    QStringList close;
    for (const QString &w : m_dictionary.similar(text))
        close << link(w);
    return message(tr("« %1 » n'est pas dans le dictionnaire.").arg(esc(text)) + (close.isEmpty() ? QString() : tr("<br><br>Vouliez-vous dire : %1 ?").arg(close.join(u", "_s))));
}

static QString wordList(const QList<WordGroup> &groups, const Colors &c, const QString &id, const QSet<QString> &expanded, int limit, const QString &separator)
{
    QString html;
    int shown = 0, total = 0;
    for (const WordGroup &g : groups)
        total += int(g.words.size());
    if (expanded.contains(id))
        limit = total;
    for (const WordGroup &g : groups) {
        if (shown >= limit)
            break;
        QStringList words;
        for (const Word &w : g.words) {
            if (shown++ >= limit)
                break;
            words << link(w.text) + (w.note.isEmpty() ? QString() : u' ' + colored(u"("_s + esc(w.note) + u')', c.muted));
        }
        html += u"<p style=\"margin-top:0; margin-bottom:5px; line-height:125%\">"_s;
        if (!g.sense.isEmpty())
            html += u"<i>%1</i> "_s.arg(colored(esc(capitalized(g.sense)) + u" :"_s, c.muted));
        html += words.join(separator) + u"</p>"_s;
    }
    if (total > limit)
        html += u"<p style=\"margin-top:0\"><a href=\"action:%1\">%2</a></p>"_s.arg(id, QObject::tr("Tout afficher (%1)").arg(total));
    return html;
}

QString DictionaryWindow::definitionsHtml() const
{
    if (m_article.entries.isEmpty())
        return notFoundHtml(m_verb.isEmpty() || !m_dictionary.isOpen() ? m_text : QString());
    const Colors c(palette());
    QString html;
    int number = 0;
    for (const Entry &e : m_article.entries) {
        if (number)
            html += rule(c);
        const QString id = QString::number(number++);
        html += u"<p style=\"margin-top:4px; margin-bottom:6px\"><b>%1</b>"_s.arg(esc(e.nature));
        if (!e.details.isEmpty())
            html += u' ' + esc(e.details);
        if (!e.pronunciation.isEmpty())
            html += u" &nbsp;"_s + colored(u'[' + esc(e.pronunciation) + u']' + (e.aspirated ? tr(" h aspiré") : QString()), c.muted);
        for (const auto &[name, form] : e.forms)
            html += u" &nbsp;"_s + colored(esc(name) + u" :"_s, c.muted) + u' ' + esc(form);
        html += u"</p><table cellspacing=\"0\" cellpadding=\"3\" width=\"100%\">"_s;
        int counts[4] = {};
        for (const Sense &s : e.senses) {
            const int level = std::clamp(s.level, 0, 3);
            ++counts[level];
            std::fill(counts + level + 1, counts + 4, 0);
            const QString label = level == 0 ? QString::number(counts[0]) + u'.' : level == 1 ? QString(QChar(u'a' + (counts[1] - 1) % 26)) + u')' : u"•"_s;
            html += u"<tr><td width=\"26\" align=\"right\" valign=\"top\">%1</td><td style=\"padding-left:%2px\">"_s
                        .arg(level == 0 && e.senses.size() > 1 ? colored(label, c.muted) : QString()).arg(3 + 20 * level);
            if (level > 0)
                html += colored(label, c.muted) + u' ';
            if (!s.marks.isEmpty())
                html += colored(u"<i>%1</i> &nbsp;"_s.arg(esc(s.marks.join(u", "_s))), c.muted);
            html += esc(s.text);
            for (const Example &x : s.examples)
                html += u"<br>"_s + colored(u"« <i>%1</i> »"_s.arg(esc(x.text)) + (x.source.isEmpty() ? QString() : u" <small>"_s + esc(x.source) + u"</small>"_s), c.muted);
            html += u"</td></tr>"_s;
        }
        html += u"</table>"_s;
        if (!e.derived.isEmpty())
            html += heading(tr("Expressions et dérivés"), c) + wordList(e.derived, c, u"l"_s + id, m_expanded, 40, u" · "_s);
        if (!e.proverbs.isEmpty())
            html += heading(tr("Proverbes"), c) + wordList(e.proverbs, c, u"p"_s + id, m_expanded, 20, u" · "_s);
        for (const QString &n : e.notes)
            html += heading(tr("Remarque"), c) + u"<p style=\"margin-top:0\">%1</p>"_s.arg(esc(n));
        if (!e.etymology.isEmpty())
            html += heading(tr("Étymologie"), c) + u"<p style=\"margin-top:0\">%1</p>"_s.arg(esc(e.etymology));
    }
    return html;
}

QString DictionaryWindow::synonymsHtml() const
{
    const Colors c(palette());
    QString html;
    int number = 0;
    for (const Entry &e : m_article.entries) {
        const std::pair<QString, const QList<WordGroup> *> lists[] = {
            {tr("Synonymes"), &e.synonyms}, {tr("Antonymes"), &e.antonyms}, {tr("Plus général"), &e.hypernyms}, {tr("Plus précis"), &e.hyponyms},
            {tr("Même famille ou même idée"), &e.related}, {tr("À ne pas confondre avec"), &e.paronyms}};
        QString part;
        for (const auto &[title, groups] : lists)
            if (!groups->isEmpty())
                part += heading(title, c) + wordList(*groups, c, title.left(5) + QString::number(number), m_expanded, 80, u", "_s);
        ++number;
        if (!part.isEmpty())
            html += (html.isEmpty() ? QString() : rule(c)) + u"<p style=\"margin-top:4px; margin-bottom:0\"><b>%1</b> %2</p>"_s.arg(esc(e.nature), esc(e.details)) + part;
    }
    return html;
}

QString DictionaryWindow::collocationsHtml() const
{
    const Colors c(palette());
    QString html, nature;
    int number = 0;
    for (const CollocationGroup &g : m_article.collocations) {
        const QString id = u"c"_s + QString::number(number++);
        if (g.nature != nature) {
            html += (html.isEmpty() ? QString() : rule(c)) + u"<p style=\"margin-top:4px; margin-bottom:0\"><b>%1</b></p>"_s.arg(esc(capitalized(g.nature)));
            nature = g.nature;
        }
        html += heading(capitalized(g.title), c) + u"<table cellspacing=\"0\" cellpadding=\"2\" width=\"100%\">"_s;
        const qsizetype limit = m_expanded.contains(id) ? g.items.size() : 10;
        for (const Collocation &i : g.items.first(std::min(limit, g.items.size())))
            html += u"<tr><td width=\"36%\">%1</td><td>%2</td></tr>"_s.arg(link(i.word, i.phrase.isEmpty() ? i.word : i.phrase), colored(esc(i.example), c.muted));
        html += u"</table>"_s;
        if (g.items.size() > limit)
            html += u"<p style=\"margin-top:2px\"><a href=\"action:%1\">%2</a></p>"_s.arg(id, tr("Tout afficher (%1)").arg(g.items.size()));
    }
    return html;
}

void DictionaryWindow::renderConjugation(bool keepPosition)
{
    m_columns = conjugationColumns();
    if (m_conjugator && !m_verb.isEmpty())
        view(Conjugation)->setPage(conjugationHtml(), keepPosition);
}

int DictionaryWindow::conjugationColumns() const
{
    const int column = fontMetrics().horizontalAdvance(u"qu'ils se fussent encouragés"_s) + 16;
    return view(Conjugation)->viewport()->width() - 28 >= 4 * column ? 4 : 2;
}

QString DictionaryWindow::conjugationHtml() const
{
    const Dico::Conjugation t = m_conjugator->conjugate(m_verb, Voice(m_voice->currentData().toInt()), m_feminine->isChecked());
    QStringList info = {t.group};
    if (m_verb != m_title->text())
        info.prepend(t.infinitive);
    if (t.group != u"auxiliaire")
        info << tr("auxiliaire %1").arg(t.auxiliary);
    m_verbInfo->setText(capitalized(info.join(u", "_s)) + u'.' + (t.note.isEmpty() ? QString() : u' ' + t.note));

    const Colors c(palette());
    const int columns = m_columns;
    QString html = u"<table cellspacing=\"0\" cellpadding=\"4\" width=\"100%\">"_s;
    for (const Mood &m : t.moods) {
        html += u"<tr><td colspan=\"%1\" style=\"padding-top:%2px\"><b>%3</b></td></tr>"_s.arg(columns).arg(&m == &t.moods.first() ? 0 : 14).arg(m.name);
        for (qsizetype i = 0; i < m.tenses.size(); i += columns) {
            html += u"<tr>"_s;
            for (qsizetype k = i; k < i + columns; ++k) {
                html += u"<td valign=\"top\" width=\"%1%\">"_s.arg(100 / columns);
                if (k < m.tenses.size()) {
                    const Tense &tense = m.tenses[k];
                    html += colored(tense.name, c.link);
                    for (const Cell &cell : tense.cells)
                        html += u"<br>"_s + (cell.verb.isEmpty() ? colored(u"—"_s, c.muted) : colored(esc(cell.subject), c.muted) + esc(cell.verb));
                }
                html += u"</td>"_s;
            }
            html += u"</tr>"_s;
        }
    }
    return html + u"</table>"_s;
}

// --- Événements ----------------------------------------------------------------

// Taper n'importe où dans la page lance une recherche.
bool DictionaryWindow::eventFilter(QObject *watched, QEvent *event)
{
    if (event->type() == QEvent::KeyPress) {
        auto *key = static_cast<QKeyEvent *>(event);
        if (!(key->modifiers() & ~Qt::ShiftModifier) && !key->text().isEmpty() && key->text()[0].isLetter()) {
            m_search->setFocus();
            m_search->clear();
            m_search->event(event);
            return true;
        }
    }
    return QMainWindow::eventFilter(watched, event);
}

void DictionaryWindow::closeEvent(QCloseEvent *event)
{
    QSettings().setValue(u"dictionnaires/geometrie"_s, saveGeometry());
    event->accept();
}

void DictionaryWindow::changeEvent(QEvent *event)
{
    QMainWindow::changeEvent(event);
    if (event->type() == QEvent::PaletteChange && m_credit)
        render();
}
