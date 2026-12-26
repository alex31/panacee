// SPDX-License-Identifier: GPL-3.0-or-later
#include "correctionpreview.h"
#include "correctoredit.h"
#include <QMimeData>
#include <QPainter>
#include <QScrollBar>
#include <algorithm>

namespace {
constexpr int Frame = QTextFormat::UserObject + 1;
constexpr int Label = QTextFormat::UserProperty;
constexpr int Gap = 4, Padding = 6;
constexpr int Flags = Qt::AlignCenter | Qt::TextWrapAnywhere;
}

CorrectionPreview::CorrectionPreview(CorrectorEdit *source) : m_source(source)
{
    setAccessibleName(tr("Aperçu des corrections"));
    setFrameShape(QFrame::NoFrame);
    setOpenLinks(false);
    setUndoRedoEnabled(false);
    document()->setDocumentMargin(8);
    document()->documentLayout()->registerHandler(Frame, this);
    connect(this, &QTextBrowser::anchorClicked, this, [this](const QUrl &url) {
        emit reviewRequested(url.toString().toInt());
    });
}

void CorrectionPreview::setIssues(const QList<IssueList::Entry> &entries)
{
    const QString source = m_source->rawText();
    const int scroll = verticalScrollBar()->value();
    document()->setLayoutEnabled(false);
    document()->clear();
    m_frames.clear();
    QTextCursor cursor(document());
    QTextBlockFormat block;
    block.setLineHeight(120, QTextBlockFormat::ProportionalHeight);
    cursor.setBlockFormat(block);
    qsizetype pos = 0;
    for (const auto &[id, issue] : entries) {
        cursor.insertText(source.mid(pos, issue.start - pos), QTextCharFormat());
        QTextCharFormat error = CorrectorEdit::errorFormat(palette());
        error.setAnchor(true);
        error.setAnchorHref(QString::number(id));
        error.setToolTip(issue.explanation.toHtmlEscaped());
        cursor.insertText(issue.error, error);
        pos = issue.end();
        if (issue.correction == issue.error)
            continue;
        const QString label = shownText(issue.correction, familyOf(issue));
        QTextCharFormat frame;
        frame.setAnchor(true);
        frame.setAnchorHref(error.anchorHref());
        frame.setToolTip(error.toolTip());
        frame.setVerticalAlignment(QTextCharFormat::AlignMiddle);
        frame.setObjectType(Frame);
        frame.setProperty(Label, label);
        m_frames << Annotation{cursor.position(), int(issue.length)};
        // Garder le cadre et la fin du mot sur la même ligne si la largeur le permet.
        cursor.insertText(QString(QChar(0x2060)), QTextCharFormat());
        cursor.insertText(QString(QChar::ObjectReplacementCharacter), frame);
    }
    cursor.insertText(source.mid(pos), QTextCharFormat());
    document()->setLayoutEnabled(true);
    verticalScrollBar()->setValue(scroll);
}

QSizeF CorrectionPreview::intrinsicSize(QTextDocument *, int, const QTextFormat &format)
{
    QFont f = font();
    f.setWeight(QFont::DemiBold);
    const qreal width = std::max(40., viewport()->width() - 2 * document()->documentMargin() - Gap - 2 * Padding);
    const QRectF text = QFontMetricsF(f).boundingRect(QRectF(0, 0, width, 0), Flags, format.stringProperty(Label));
    return {qCeil(text.width()) + Gap + 2. * Padding, qCeil(text.height()) + 6.};
}

void CorrectionPreview::drawObject(QPainter *painter, const QRectF &rect, QTextDocument *, int, const QTextFormat &format)
{
    const bool dark = palette().color(QPalette::Base).lightness() < 128;
    const QColor green(dark ? 0x7ce4bc : 0x056649);
    QColor background = green;
    background.setAlpha(dark ? 35 : 18);
    painter->save();
    painter->setRenderHint(QPainter::Antialiasing);
    painter->setBrush(background);
    painter->setPen(green);
    painter->drawRoundedRect(rect.adjusted(Gap + .5, .5, -.5, -.5), 4, 4);
    QFont f = font();
    f.setWeight(QFont::DemiBold);
    painter->setFont(f);
    painter->drawText(rect.adjusted(Gap + Padding, 0, -Padding, 0), Flags, format.stringProperty(Label));
    painter->restore();
}

QTextCursor CorrectionPreview::sourceSelection() const
{
    // Chacun de nos cadres ajoute deux caractères d'affichage. Conserver les
    // éventuels U+2060 ou U+FFFC qui appartiennent réellement au texte.
    const QTextCursor c = textCursor();
    int start = c.selectionStart(), end = c.selectionEnd();
    for (const auto &[position, length] : m_frames) {
        if (position >= c.selectionEnd())
            break;
        start -= std::clamp(c.selectionStart() - position, 0, 2);
        end -= std::clamp(c.selectionEnd() - position, 0, 2);
        if (c.hasSelection() && c.selectionStart() >= position && c.selectionEnd() <= position + 2)
            start = end - length; // le cadre seul désigne la faute correspondante
    }
    QTextCursor result(m_source->document());
    result.setPosition(start);
    result.setPosition(end, QTextCursor::KeepAnchor);
    return result;
}

QMimeData *CorrectionPreview::createMimeDataFromSelection() const
{
    auto *data = new QMimeData;
    data->setText(CorrectorEdit::normalized(sourceSelection().selectedText()));
    return data;
}
