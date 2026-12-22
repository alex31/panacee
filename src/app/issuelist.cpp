// SPDX-License-Identifier: GPL-3.0-or-later
#include "issuelist.h"
#include <QApplication>
#include <QHeaderView>
#include <QPainter>
#include <QSignalBlocker>
#include <QStyledItemDelegate>
#include <QTextLayout>

using namespace Qt::StringLiterals;

Family familyOf(const Issue &issue)
{
    if (issue.category == u"sens") return Family::Meaning;
    if (issue.category == u"typographie") return Family::Typography;
    if (issue.category == u"style") return Family::Style;
    return Family::Language;
}

QString familyName(Family family)
{
    switch (family) {
    case Family::Meaning: return QObject::tr("Sens");
    case Family::Typography: return QObject::tr("Typographie");
    case Family::Style: return QObject::tr("Style");
    case Family::Language: break;
    }
    return QObject::tr("Langue");
}

QColor familyColor(Family family)
{
    switch (family) {
    case Family::Meaning: return QColor(0x8e, 0x5b, 0xc4);
    case Family::Typography: return QColor(0xe0, 0x9a, 0x1a);
    case Family::Style: return QColor(0x2a, 0x82, 0xc9);
    case Family::Language: break;
    }
    return QColor(0xd9, 0x2b, 0x2b);
}

QString shownText(const QString &side, Family family)
{
    if (side.isEmpty())
        return QObject::tr("(supprimer)");
    if (family != Family::Typography)
        return side;
    QString s = side;
    return s.replace(u' ', QChar(0x2423)).replace(QChar::Nbsp, QChar(0x237D)).replace(QChar(0x202F), QChar(0x237D)); // ␣ et ⍽
}

namespace {

constexpr int IdRole = Qt::UserRole, OtherRole = Qt::UserRole + 1;

// Peint en couleur les lettres qui diffèrent de l'autre colonne.
class DiffDelegate : public QStyledItemDelegate {
public:
    using QStyledItemDelegate::QStyledItemDelegate;
    void paint(QPainter *painter, const QStyleOptionViewItem &option, const QModelIndex &index) const override
    {
        if (!index.data(IdRole).isValid())
            return QStyledItemDelegate::paint(painter, option, index);
        QStyleOptionViewItem o = option;
        initStyleOption(&o, index);
        const QString text = o.text, other = index.data(OtherRole).toString();
        o.text.clear();
        QStyle *style = o.widget ? o.widget->style() : QApplication::style();
        style->drawControl(QStyle::CE_ItemViewItem, &o, painter, o.widget);
        const QRect box = style->subElementRect(QStyle::SE_ItemViewItemText, &o, o.widget).adjusted(3, 0, -3, 0);

        qsizetype head = 0, tail = 0;
        const qsizetype shortest = std::min(text.size(), other.size());
        while (head < shortest && text[head] == other[head]) ++head;
        while (tail < shortest - head && text[text.size() - 1 - tail] == other[other.size() - 1 - tail]) ++tail;

        const bool dark = o.palette.color(QPalette::Base).lightness() < 128;
        QTextCharFormat changed;
        changed.setForeground(index.column() == 0 ? QColor(dark ? 0xff6b6b : 0xd01818)
                                                  : QColor(dark ? 0x6fd36f : 0x178017));
        if (index.column() == 1)
            changed.setFontWeight(QFont::DemiBold);
        const QString shown = o.fontMetrics.elidedText(text, Qt::ElideRight, box.width());
        QTextLayout layout(shown, o.font);
        const qsizetype length = std::min(text.size() - head - tail, shown.size() - head);
        if (length > 0)
            layout.setFormats({{int(head), int(length), changed}});
        layout.beginLayout();
        QTextLine line = layout.createLine();
        layout.endLayout();
        if (!line.isValid())
            return;
        painter->save();
        painter->setClipRect(box);
        painter->setPen(o.palette.color(o.state & QStyle::State_Selected ? QPalette::HighlightedText : QPalette::Text));
        layout.draw(painter, QPointF(box.left(), box.top() + (box.height() - line.height()) / 2));
        painter->restore();
    }
};

} // namespace

IssueList::IssueList(QWidget *parent) : QTreeWidget(parent)
{
    setColumnCount(2);
    setHeaderHidden(true);
    header()->setSectionResizeMode(QHeaderView::Stretch);
    setIndentation(14);
    setRootIsDecorated(true);
    setUniformRowHeights(true);
    setExpandsOnDoubleClick(false);
    setAnimated(false); // la liste est souvent reconstruite : l'animation masquerait des lignes
    setItemDelegate(new DiffDelegate(this));
    // Sélection pâle, pour que le rouge et le vert restent lisibles.
    QPalette p = palette();
    const QColor h = p.color(QPalette::Highlight), b = p.color(QPalette::Base);
    p.setColor(QPalette::Highlight, QColor((h.red() + 3 * b.red()) / 4, (h.green() + 3 * b.green()) / 4,
                                           (h.blue() + 3 * b.blue()) / 4));
    p.setColor(QPalette::HighlightedText, p.color(QPalette::Text));
    setPalette(p);
    connect(this, &QTreeWidget::currentItemChanged, this, [this](QTreeWidgetItem *item) {
        if (item && item->data(0, IdRole).isValid())
            emit activatedId(item->data(0, IdRole).toInt());
    });
    // Un clic sur la ligne déjà courante doit rouvrir la bulle.
    connect(this, &QTreeWidget::itemClicked, this, [this](QTreeWidgetItem *item) {
        if (item->data(0, IdRole).isValid())
            emit activatedId(item->data(0, IdRole).toInt());
    });
    connect(this, &QTreeWidget::itemActivated, this, [this](QTreeWidgetItem *item) {
        if (item->data(0, IdRole).isValid())
            emit acceptedId(item->data(0, IdRole).toInt());
    });
}

void IssueList::setEntries(const QList<Entry> &entries, int currentId)
{
    const QSignalBlocker blocker(this);
    clear();
    for (const Family family : {Family::Language, Family::Meaning, Family::Typography, Family::Style}) {
        QList<QTreeWidgetItem *> children;
        for (const Entry &e : entries) {
            if (familyOf(e.issue) != family)
                continue;
            const QString l = shownText(e.issue.error, family).simplified();
            const QString r = e.issue.correction == e.issue.error ? (family == Family::Style ? u"–"_s : u"?"_s) : shownText(e.issue.correction, family).simplified();
            auto *item = new QTreeWidgetItem({l, r});
            for (int c = 0; c < 2; ++c) {
                item->setData(c, IdRole, e.id);
                item->setData(c, OtherRole, c ? l : r);
                item->setToolTip(c, (c ? r : l).toHtmlEscaped());
            }
            children << item;
        }
        if (children.isEmpty())
            continue;
        auto *group = new QTreeWidgetItem({u"%1 (%2)"_s.arg(familyName(family)).arg(children.size())});
        group->setFlags(Qt::ItemIsEnabled);
        QFont f = font();
        f.setBold(true);
        group->setFont(0, f);
        addTopLevelItem(group);
        group->addChildren(children);
        group->setFirstColumnSpanned(true);
        group->setExpanded(true);
    }
    setCurrentId(currentId);
}

void IssueList::setCurrentId(int id)
{
    const QSignalBlocker blocker(this);
    for (int g = 0; g < topLevelItemCount(); ++g)
        for (int i = 0; i < topLevelItem(g)->childCount(); ++i)
            if (QTreeWidgetItem *item = topLevelItem(g)->child(i); item->data(0, IdRole).toInt() == id) {
                setCurrentItem(item);
                scrollToItem(item);
                return;
            }
    setCurrentItem(nullptr);
}
