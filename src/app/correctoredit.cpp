// SPDX-License-Identifier: GPL-3.0-or-later
#include "correctoredit.h"
#include <QMimeData>
#include <QMouseEvent>
#include <QPainter>
#include <QTextBlock>
#include <QTextLayout>

CorrectorEdit::CorrectorEdit(QWidget *parent) : QPlainTextEdit(parent)
{
    document()->setDocumentMargin(8);
}

QString CorrectorEdit::normalized(QString text)
{
    return text.replace(QChar::ParagraphSeparator, u'\n').replace(QChar::LineSeparator, u'\n');
}

QString CorrectorEdit::rawText() const { return normalized(document()->toRawText()); }

void CorrectorEdit::setMarks(const QList<Mark> &marks)
{
    m_marks = marks;
    viewport()->update();
}

void CorrectorEdit::paintEvent(QPaintEvent *event)
{
    // Appelle `draw` pour chaque morceau de ligne visible couvert par la marque.
    const auto eachRect = [this, event](const Mark &mark, auto draw) {
        QPointF offset = contentOffset();
        for (QTextBlock b = firstVisibleBlock(); b.isValid(); b = b.next()) {
            const QRectF box = blockBoundingGeometry(b).translated(offset);
            if (box.top() > event->rect().bottom() || b.position() >= mark.end)
                break;
            const int from = std::max(mark.start - b.position(), 0);
            const int to = std::min(mark.end - b.position(), b.length() - 1);
            if (!b.isVisible() || from >= to)
                continue;
            const QTextLayout *layout = b.layout();
            for (int i = 0; i < layout->lineCount(); ++i) {
                const QTextLine line = layout->lineAt(i);
                const int l = std::max(from, line.textStart());
                const int r = std::min(to, line.textStart() + line.textLength());
                if (l >= r)
                    continue;
                const qreal x1 = line.cursorToX(l), x2 = line.cursorToX(r);
                draw(QRectF(box.left() + x1, box.top() + line.y(), x2 - x1, line.height()));
            }
        }
    };
    {
        QPainter painter(viewport());
        QColor back = palette().color(QPalette::Highlight);
        back.setAlpha(70);
        for (const Mark &m : std::as_const(m_marks))
            if (m.current)
                eachRect(m, [&](const QRectF &r) { painter.fillRect(r, back); });
    }
    QPlainTextEdit::paintEvent(event);
    QPainter painter(viewport());
    for (const Mark &m : std::as_const(m_marks))
        eachRect(m, [&](const QRectF &r) {
            painter.fillRect(QRectF(r.left(), r.bottom() - 1, r.width(), 2), m.color);
        });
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
