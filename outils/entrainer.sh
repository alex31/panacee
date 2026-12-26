#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0-or-later
# Reconstruit et remplace les modèles du dépôt, y compris le lexique français.
# Usage : outils/entrainer.sh DOSSIER_DE_TRAVAIL [BUILD] [--hors-ligne]
set -euo pipefail
racine=$(cd "$(dirname "$0")/.." && pwd)
travail=${1:?Indiquer un dossier de travail}
build=$(realpath "${2:-$racine/build}")
mkdir -p "$travail"
cd "$travail"
# Lexique Grammalecte / Dicollecte (MPL 2.0)
if [[ ! -s lexique.txt ]]; then
    if [[ ! -s lexique.zip ]]; then
        if [[ ${3:-} == --hors-ligne ]]; then
            echo "lexique.txt ou lexique.zip est requis hors ligne" >&2
            exit 1
        fi
        curl -fsSL https://grammalecte.net/dic/lexique-grammalecte-fr-v7.7.zip -o lexique.zip.part
        mv lexique.zip.part lexique.zip
    fi
    echo 'bdccf2065e252010253171000a38de84581407896b6bc60aca7d4d69dab7e4d2  lexique.zip' | sha256sum --check --quiet -
    unzip -p lexique.zip 'lexique-*.txt' > lexique.txt.part
    mv lexique.txt.part lexique.txt
fi
cmake --build "$build" --parallel 5 --target panacee-entraineur
"$build/panacee-entraineur" lexique lexique.txt lexique-fr.bin
PANACEE_LEXIQUE_FR="$PWD/lexique-fr.bin" "$racine/outils/local/entrainer.sh" "$PWD" "$build" "${@:3}"
# Garder ensemble l'analyseur, le correcteur entraîné avec lui et les seuils.
cp lexique-fr.bin "$racine/data/moteur/lexique.bin"
cp sortie/moteur/*.bin "$racine/data/moteur/"
cp sortie/moteur/en/*.bin sortie/moteur/en/CMUdict-LICENSE "$racine/data/moteur/en/"
cp sortie/langues.bin "$racine/data/"
cp sortie/fiabilite.tsv "$racine/src/local/"
