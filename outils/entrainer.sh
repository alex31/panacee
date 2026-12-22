#!/usr/bin/env bash
# Reconstruit data/moteur à partir des sources publiques. Environ 10 minutes et 2 Go de disque.
# Usage : outils/entrainer.sh DOSSIER_DE_TRAVAIL [DOSSIER_DE_COMPILATION]
set -euo pipefail
racine=$(cd "$(dirname "$0")/.." && pwd)
travail=${1:?indiquez un dossier de travail}
outil=$(realpath "${2:-$racine/build}")/panacee-entraineur
mkdir -p "$travail"; cd "$travail"

prendre() { [ -s "$2" ] || { curl -fsSL "$1" -o "$2.part" && mv "$2.part" "$2"; }; }

# Lexique Grammalecte / Dicollecte (MPL 2.0)
prendre https://grammalecte.net/dic/lexique-grammalecte-fr-v7.7.zip lexique.zip
[ -s lexique.txt ] || unzip -p lexique.zip 'lexique-*.txt' > lexique.txt

# Phrases annotées Universal Dependencies (CC BY-SA 4.0 ; Sequoia : LGPL-LR)
for c in GSD Sequoia ParisStories Rhapsodie; do
  b=$(echo "$c" | tr '[:upper:]' '[:lower:]')
  for p in train dev; do
    prendre "https://raw.githubusercontent.com/UniversalDependencies/UD_French-$c/master/fr_$b-ud-$p.conllu" "$c-$p.conllu"
  done
done
cat ./*-dev.conllu > dev.conllu

# Phrases justes : Tatoeba (CC BY 2.0) et débats du Parlement européen (Europarl v10)
prendre https://downloads.tatoeba.org/exports/per_language/fra/fra_sentences.tsv.bz2 tatoeba.bz2
[ -s tatoeba.txt ] || bunzip2 -c tatoeba.bz2 | cut -f3 > tatoeba.txt
prendre https://www.statmt.org/europarl/v10/training-monolingual/europarl-v10.fr.tsv.gz europarl.gz
[ -s europarl.txt ] || gunzip -c europarl.gz | cut -f1 > europarl.txt

mkdir -p sortie
"$outil" lexique lexique.txt sortie/lexique.bin
"$outil" analyseur sortie/lexique.bin sortie/analyseur.bin 7 dev.conllu ./*-train.conllu
"$outil" correcteur sortie/lexique.bin sortie/analyseur.bin sortie/correcteur.brut "$(( $(nproc) / 2 ))" tatoeba.txt europarl.txt:500000
# Seuils réglés sur des phrases absentes de l'entraînement (qui prend une ligne d'Europarl sur 4)
awk 'NR % 32 == 3' europarl.txt > europarl-neuf.txt
"$outil" seuils sortie/lexique.bin sortie/analyseur.bin sortie/correcteur.brut sortie/correcteur.bin tatoeba.txt +europarl-neuf.txt
cp sortie/*.bin "$racine/data/moteur/"
