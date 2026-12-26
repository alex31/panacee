#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0-or-later
# Usage : outils/local/entrainer.sh DOSSIER_DE_TRAVAIL [BUILD] [--hors-ligne]
# Les sorties restent dans DOSSIER_DE_TRAVAIL/sortie. Aucun modèle installé n'est modifié.
set -euo pipefail
export LC_ALL=C.UTF-8
outils=$(cd "$(dirname "$0")" && pwd)
racine=$(cd "$outils/../.." && pwd)
travail=${1:?Indiquer un dossier de travail}
build=$(realpath "${2:-$racine/build}")
outil="$build/panacee-entraineur"
fr="$racine/data/moteur"
cmake --build "$build" --target panacee-entraineur
mkdir -p "$travail"
cd "$travail"
python3 "$outils/sources.py" entrainement "${@:3}"
mkdir -p sortie/moteur/en
"$outil" flexions "$fr/lexique.bin" > formes.tsv
python3 "$outils/cibler.py"
cp langues.bin sortie/
# L'ordre d'apparition des étiquettes françaises doit correspondre à analyseur.bin.
lots=(fr_gsd fr_parisstories fr_rhapsodie fr_sequoia)
cat "${lots[@]/%/-ud-dev.conllu}" > fr-dev.conllu
"$outil" analyseur "$fr/lexique.bin" sortie/moteur/accords.bin 7 fr-dev.conllu "${lots[@]/%/-ud-train.conllu}" fr-accords.conllu
python3 "$outils/lexique_en.py"
"$outil" lexique lexique_uni.tsv sortie/moteur/en/lexique.bin
"$outil" analyseur-en sortie/moteur/en/lexique.bin sortie/moteur/en/analyseur.bin 7 en_ewt-ud-dev.conllu en_ewt-ud-train.conllu en-accords.conllu
if python3 -I -c 'import grammalecte' 2>/dev/null; then
    python3 "$outils/fiabilite.py"
    "$outil" avis "$fr"/{lexique,analyseur,correcteur}.bin alertes.jsonl sortie/moteur/accords.bin > avis.jsonl
    python3 "$outils/fiabilite.py" seuils
    cp fiabilite.tsv sortie/
else
    echo "Grammalecte absent. Conserver la table de fiabilité fournie." >&2
fi
echo "Données reconstruites dans $PWD/sortie"
