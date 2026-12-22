// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <QBitArray>
#include <QString>

// Ce qu'il ne faut pas toucher dans un texte.
namespace Style {

// Adresses, courriels, chemins, code, émoticônes, versions, passages en anglais...
QBitArray protectedZones(const QString &text);

bool looksEnglish(QStringView segment);

// Même texte, même longueur, où les retours à la ligne au milieu d'une phrase (courriels
// coupés à 72 colonnes) deviennent des espaces.
QString unwrapped(QString text);

} // namespace Style
