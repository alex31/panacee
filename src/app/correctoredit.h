// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <QPlainTextEdit>

// Éditeur de texte brut qui souligne les fautes d'un trait épais.
class CorrectorEdit : public QPlainTextEdit {
    Q_OBJECT
public:
    struct Mark {
        int start, end;
        QColor color;
        bool current;
    };
    explicit CorrectorEdit(QWidget *parent = nullptr);

    // Texte exact : toPlainText() remplacerait les espaces insécables, essentielles en français.
    QString rawText() const;
    static QString normalized(QString text);
    void setMarks(const QList<Mark> &marks);

signals:
    void clicked(int position);
    void viewMoved();

protected:
    void paintEvent(QPaintEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;
    void resizeEvent(QResizeEvent *event) override;
    void scrollContentsBy(int dx, int dy) override;
    QMimeData *createMimeDataFromSelection() const override;

private:
    QList<Mark> m_marks;
};
