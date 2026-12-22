// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "issue.h"
#include <QTreeWidget>

enum class Family { Language, Meaning, Typography, Style };
Family familyOf(const Issue &issue);
QString familyName(Family family);
QColor familyColor(Family family);
// Un côté de la correction, tel qu'on le montre : en typographie, les espaces se voient.
QString shownText(const QString &side, Family family);

// Liste « fautif → corrigé », groupée par famille, lettres modifiées en couleur.
class IssueList : public QTreeWidget {
    Q_OBJECT
public:
    struct Entry { int id; Issue issue; };
    explicit IssueList(QWidget *parent = nullptr);
    void setEntries(const QList<Entry> &entries, int currentId);
    void setCurrentId(int id);

signals:
    void activatedId(int id); // clic ou clavier
    void acceptedId(int id);  // double-clic ou Entrée
};
