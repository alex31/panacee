// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <QPlainTextEdit>

// Les marques sont des sélections supplémentaires, sans effet sur le texte.
class CorrectorEdit : public QPlainTextEdit {
    Q_OBJECT
public:
    explicit CorrectorEdit(QWidget *parent = nullptr);

    // Texte exact : toPlainText() remplacerait les espaces insécables, essentielles en français.
    QString rawText() const;
    static QString normalized(QString text);
    static QTextCharFormat errorFormat(const QPalette &palette, bool current = false);

signals:
    void clicked(int position);
    void viewMoved();

protected:
    void mouseReleaseEvent(QMouseEvent *event) override;
    void resizeEvent(QResizeEvent *event) override;
    void scrollContentsBy(int dx, int dy) override;
    QMimeData *createMimeDataFromSelection() const override;
};
