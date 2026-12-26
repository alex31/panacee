// SPDX-License-Identifier: GPL-3.0-or-later
#include "zones.h"
#include "language.h"
#include <QRegularExpression>

using namespace Qt::StringLiterals;

namespace Style {

bool looksEnglish(QStringView segment)
{
    return Language::looksEnglish(segment);
}

QString unwrapped(QString text)
{
    qsizetype lineStart = 0;
    for (qsizetype i = 0; i < text.size(); ++i) {
        if (text[i] != u'\n')
            continue;
        const qsizetype length = i - lineStart;
        lineStart = i + 1;
        if (length < 50 || i + 1 >= text.size() || !text[i + 1].isLower())
            continue;
        const QChar before = text[i - 1];
        if (before.isLetterOrNumber() || before == u',' || before == u' ')
            text[i] = u' ';
    }
    return text;
}

QBitArray protectedZones(const QString &text)
{
    QBitArray zones = Language::nonProse(text);
    const auto protect = [&](qsizetype from, qsizetype to) {
        if (to > from)
            zones.fill(true, from, to);
    };
    // Passages en anglais : citations, puis phrases entières.
    static const QRegularExpression quoted(u"\"([^\"\\n]{3,300})\"|«([^«»\\n]{3,300})»|“([^“”\\n]{3,300})”"_s);
    for (auto it = quoted.globalMatch(text); it.hasNext();) {
        const auto m = it.next();
        const int g = m.lastCapturedIndex();
        qsizetype from = m.capturedStart(g), to = m.capturedEnd(g);
        while (from < to && text[from].isSpace()) ++from;
        while (to > from && text[to - 1].isSpace()) --to;
        if (looksEnglish(QStringView(text).sliced(from, to - from)))
            protect(from, to);
    }
    for (qsizetype i = 0; i < text.size();) {
        qsizetype j = i;
        while (j < text.size() && !QStringView(u".!?…\n").contains(text[j])) ++j;
        while (j < text.size() && text[j] != u'\n' && (QStringView(u".!?…").contains(text[j]))) ++j;
        if (j == i) ++j;
        if (looksEnglish(QStringView(text).sliced(i, j - i)))
            protect(i, j);
        i = j;
    }
    return zones;
}

} // namespace Style
