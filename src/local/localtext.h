// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "textedit.h"

namespace LocalText {

// Toutes les positions sont des indices UTF-16 dans le texte d'origine.
QString unwrapped(const QString &text);
QList<TextEdit::Chunk> chunks(const QString &text, qsizetype target);

struct Passage {
    qsizetype start, length;
    bool english;
};
QList<Passage> passages(const QString &unwrapped);

} // namespace LocalText
