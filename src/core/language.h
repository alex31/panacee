// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <QBitArray>
#include <QStringView>

namespace Language {

struct Tally {
    int en = 0, fr = 0, words = 0;
};
Tally tally(QStringView text);
bool looksEnglish(QStringView text);
// Adresses, chemins, extraits de code, versions et émoticônes.
QBitArray nonProse(const QString &text);

} // namespace Language
