// SPDX-License-Identifier: GPL-3.0-or-later
#include "correctoredit.h"
#include <QMimeData>
#include <QMouseEvent>

CorrectorEdit::CorrectorEdit(QWidget *parent) : QPlainTextEdit(parent)
{
    document()->setDocumentMargin(8);
}

QString CorrectorEdit::normalized(QString text)
{
    return text.replace(QChar::ParagraphSeparator, u'\n').replace(QChar::LineSeparator, u'\n');
}

QString CorrectorEdit::rawText() const { return normalized(document()->toRawText()); }

QTextCharFormat CorrectorEdit::errorFormat(const QPalette &palette, bool current)
{
    QTextCharFormat format;
    format.setUnderlineStyle(QTextCharFormat::WaveUnderline);
    format.setUnderlineColor(palette.color(QPalette::Base).lightness() < 128 ? QColor(0xff7777) : QColor(0xd22232));
    if (current) {
        QColor back = palette.color(QPalette::Highlight);
        back.setAlpha(70);
        format.setBackground(back);
    }
    return format;
}

void CorrectorEdit::mouseReleaseEvent(QMouseEvent *event)
{
    QPlainTextEdit::mouseReleaseEvent(event);
    if (event->button() == Qt::LeftButton && !textCursor().hasSelection())
        emit clicked(cursorForPosition(event->position().toPoint()).position());
}

void CorrectorEdit::resizeEvent(QResizeEvent *event)
{
    QPlainTextEdit::resizeEvent(event);
    emit viewMoved();
}

void CorrectorEdit::scrollContentsBy(int dx, int dy)
{
    QPlainTextEdit::scrollContentsBy(dx, dy);
    emit viewMoved();
}

QMimeData *CorrectorEdit::createMimeDataFromSelection() const
{
    auto *data = new QMimeData;
    data->setText(normalized(textCursor().selectedText()));
    return data;
}
