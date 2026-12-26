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
lexique=${PANACEE_LEXIQUE_FR:-$fr/lexique.bin}
fils=${PANACEE_FILS:-$(nproc)}
cmake --build "$build" --parallel 5 --target panacee-entraineur
mkdir -p "$travail"
cd "$travail"
python3 "$outils/sources.py" entrainement "${@:3}"
dest=sortie/moteur
mkdir -p "$dest/en"
cp cmudict.LICENSE "$dest/en/CMUdict-LICENSE"
for paire in fr:fra en:eng; do
    langue=${paire%:*}
    bunzip2 -c "tatoeba-${paire#*:}.bz2" | cut -f3 > "tatoeba-$langue.txt"
    gunzip -c "europarl-$langue.gz" | cut -f1 > "europarl-$langue.txt"
done
"$outil" flexions "$lexique" > formes.tsv
python3 "$outils/cibler.py"
cp langues.bin sortie/
if [[ -f "$racine/data/dico/dictionnaire.sqlite" ]]; then
    python3 "$outils/associations.py" "$racine/data/dico/dictionnaire.sqlite" "$dest/associations.bin"
else
    echo "Dictionnaire absent, réutilisation des associations fournies."
    cp "$fr/associations.bin" "$dest/"
fi

# Les lots de développement sont séparés de l'entraînement.
lots=(fr_gsd fr_parisstories fr_rhapsodie fr_sequoia)
cat "${lots[@]/%/-ud-dev.conllu}" > fr-dev.conllu
"$outil" analyseur "$lexique" "$dest/analyseur.bin" 10 fr-dev.conllu "${lots[@]/%/-ud-train.conllu}" fr-accords.conllu
python3 "$outils/lexique_en.py"
cp mots-en.bin "$dest/en/mots.bin"
"$outil" lexique lexique_uni.tsv "$dest/en/lexique.bin"
"$outil" analyseur-en "$dest/en/lexique.bin" "$dest/en/analyseur.bin" 10 en_ewt-ud-dev.conllu en_ewt-ud-train.conllu en-accords.conllu

# Le classifieur de chaque langue masque l'expression à prédire.
"$outil" usage "$lexique" "$dest/usage.bin" tatoeba-fr.txt europarl-fr.txt
"$outil" usage-en "$dest/en/lexique.bin" "$dest/en/correcteur.bin" tatoeba-en.txt europarl-en.txt

# Le correcteur français apprend également les flexions. Pour le second
# étalonnage, prendre des lignes absentes du sous-échantillon Europarl.
"$outil" correcteur "$lexique" "$dest/analyseur.bin" correcteur.brut "$fils" tatoeba-fr.txt europarl-fr.txt:500000 =attractions-fr.tsv
awk 'NR % 32 == 3' europarl-fr.txt > europarl-neuf.txt
"$outil" seuils "$lexique" "$dest/analyseur.bin" correcteur.brut "$dest/correcteur.bin" tatoeba-fr.txt +europarl-neuf.txt

if python3 -I -c 'import grammalecte' 2>/dev/null; then
    python3 "$outils/fiabilite.py"
    "$outil" avis "$lexique" "$dest/analyseur.bin" "$dest/correcteur.bin" alertes.jsonl > avis.jsonl
    python3 "$outils/fiabilite.py" seuils
    cp fiabilite.tsv sortie/
else
    echo "Grammalecte absent. Conservation de la table de fiabilité fournie." >&2
    cp "$racine/src/local/fiabilite.tsv" sortie/
fi
echo "Données reconstruites dans $PWD/sortie"
