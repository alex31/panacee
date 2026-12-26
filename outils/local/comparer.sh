#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0-or-later
# Compare le contenu courant du dossier à la révision précédant le chantier.
# Usage : outils/local/comparer.sh DOSSIER_DES_CORPUS [--hors-ligne]
set -euo pipefail
export LC_ALL=C.UTF-8
outils=$(cd "$(dirname "$0")" && pwd)
racine=$(cd "$outils/../.." && pwd)
sources=${1:?Indiquer un dossier de données}
mkdir -p "$sources"
sources=$(realpath "$sources")
reference=33789e31988c77b8484ef0c3b91a3834983c7342
travail=$(mktemp -d "$sources/comparaison.XXXXXXXX")
echo "Dossier de comparaison $travail"
python3 -I -c 'import grammalecte; print("Grammalecte", grammalecte.GrammarChecker("fr").gce.version)'
mkdir "$travail/base"
git -C "$racine" archive "$reference" CMakeLists.txt src data tests connecteurs | tar -xf - -C "$travail/base"
compiler() {
    local src=$1 b=$2
    cmake -S "$src" -B "$b" -G Ninja -DCMAKE_BUILD_TYPE=Release
    cmake --build "$b" --parallel 5 --target panacee-cli panacee-entraineur
    c++ -O2 -std=c++23 -I"$src/src/core" -I"$src/src/local" "$outils/mesures.cpp" \
        -L"$b" -lpanacee_local -lpanacee_core -lpanacee_moteur \
        $(pkg-config --cflags --libs Qt6Core Qt6Concurrent Qt6Network) -o "$b/mesures"
}
compiler "$travail/base" "$travail/avant"
compiler "$racine" "$travail/apres"
cd "$sources"
python3 "$outils/sources.py" test "${@:2}"
cd "$travail"
for lot in en_ewt en_pud fr_pud fr_gsd fr_sequoia; do
    ln -s "$sources/$lot-ud-test.conllu" .
done
apres/panacee-entraineur flexions "$travail/base/data/moteur/lexique.bin" > formes.tsv
python3 "$outils/accords_ud.py"
python3 "$outils/patrons.py"
corpus=("$racine"/bench/{corpus_fr,controle_fr,corpus_en,mise_au_point_fr,complexes_fr,complexes_en,syntaxe_fr,syntaxe_en,groupes_en,decoupage}.tsv
        patrons_{fr,en}.tsv validation_{pud_fr,gsd_fr,sequoia_fr,pud_en,ewt_en}.tsv
        {pud_fr,gsd_fr,sequoia_fr,pud_en,ewt_en}.tsv)
for moteur in maison local; do
    for version in avant apres; do
        fichier="$version-$moteur.tsv"
        "$version/mesures" "$moteur" "${corpus[@]}" > "$fichier"
        echo "$version, moteur $moteur"
        grep TOTAL "$fichier"
    done
done
python3 "$outils/tableau.py" avant-maison.tsv apres-maison.tsv avant-local.tsv apres-local.tsv > comparaison.md
echo "Tableau et mesures dans $travail"
