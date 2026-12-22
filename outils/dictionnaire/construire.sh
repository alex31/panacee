#!/usr/bin/env bash
# Fabrique data/dico/dictionnaire.sqlite à partir des sources publiques.
# Environ 6 minutes de calcul, 700 Mo à télécharger, 1,5 Go de disque et 4 Go de mémoire.
# Usage : outils/dictionnaire/construire.sh DOSSIER_DE_TRAVAIL [DOSSIER_DE_COMPILATION]
# Le dossier de travail peut être celui d'outils/entrainer.sh : les textes déjà pris resservent.
set -euo pipefail
ici=$(cd "$(dirname "$0")" && pwd)
racine=$(cd "$ici/../.." && pwd)
travail=${1:?indiquez un dossier de travail}
outil=$(realpath "${2:-$racine/build}")/panacee-extraction
[ -x "$outil" ] || { echo "Compilez d'abord Panacée : $outil manque." >&2; exit 1; }
fils=$(( ($(nproc) + 1) / 2 ))
mkdir -p "$travail"; cd "$travail"

prendre() { [ -s "$2" ] || { curl -fsSL "$1" -o "$2.part" && mv "$2.part" "$2"; }; }

# Wiktionnaire français, mis en forme par wiktextract (CC BY-SA 4.0). Supprimez le fichier pour en reprendre une version récente.
kaikki='https://kaikki.org/frwiktionary/Fran%C3%A7ais'
prendre "$kaikki/kaikki.org-dictionary-Fran%C3%A7ais.jsonl.gz" wiktionnaire.jsonl.gz
prendre "$kaikki/index.html" wiktionnaire.html

# Textes pour les cooccurrences : Tatoeba (CC BY 2.0) et débats du Parlement européen (Europarl v10).
if [ ! -s tatoeba.txt ]; then
  prendre https://downloads.tatoeba.org/exports/per_language/fra/fra_sentences.tsv.bz2 tatoeba.bz2
  bunzip2 -c tatoeba.bz2 | cut -f3 > tatoeba.txt
fi
if [ ! -s europarl.txt ]; then
  prendre https://www.statmt.org/europarl/v10/training-monolingual/europarl-v10.fr.tsv.gz europarl.gz
  gunzip -c europarl.gz | cut -f1 > europarl.txt
fi

mkdir -p dico
grep -oE 'frwiktionary dump dated [0-9-]+' wiktionnaire.html | grep -oE '[0-9]{4}-[0-9]{2}-[0-9]{2}' | head -1 > dico/date.txt || true
# Python isolé (-I) : ces données viennent d'ailleurs.
nice python3 -I "$ici/wiktionnaire.py" wiktionnaire.jsonl.gz dico
nice "$outil" formes "$racine/data/moteur/lexique.bin" dico/lexique.tsv
nice "$outil" cooccurrences "$racine/data/moteur/lexique.bin" "$racine/data/moteur/analyseur.bin" "$fils" dico/cooccurrences.tsv \
  tatoeba.txt -dico/citations.txt =europarl.txt
nice python3 -I "$ici/construire.py" dico dico/dictionnaire.sqlite
mkdir -p "$racine/data/dico"
mv dico/dictionnaire.sqlite "$racine/data/dico/dictionnaire.sqlite"
