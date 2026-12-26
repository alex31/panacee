// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "issuelist.h"
#include <QTextBrowser>
#include <QTextObjectInterface>

class CorrectorEdit;

// Document d'aperçu indépendant. Chaque correction occupe une place dans la
// ligne, y compris au retour à la ligne et après un changement de zoom.
class CorrectionPreview : public QTextBrowser, public QTextObjectInterface {
    Q_OBJECT
    Q_INTERFACES(QTextObjectInterface)
public:
    explicit CorrectionPreview(CorrectorEdit *source);
    void setIssues(const QList<IssueList::Entry> &entries);
    QTextCursor sourceSelection() const;

signals:
    void reviewRequested(int id);

protected:
    QSizeF intrinsicSize(QTextDocument *, int, const QTextFormat &format) override;
    void drawObject(QPainter *painter, const QRectF &rect, QTextDocument *, int, const QTextFormat &format) override;
    QMimeData *createMimeDataFromSelection() const override;

private:
    struct Annotation { int position, errorLength; };
    QList<Annotation> m_frames;
    CorrectorEdit *m_source;
};
