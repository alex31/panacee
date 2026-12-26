#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0-or-later
# Compile le commit courant et les données locales dans un répertoire neuf.
set -euo pipefail
export LC_ALL=C.UTF-8 TZ=UTC
racine=$(cd "$(dirname "$0")/../.." && pwd)
cd "$racine"
source /etc/os-release
if [[ $ID != ubuntu || $VERSION_ID != 26.04 ]]; then
    echo "Construire cette release dans Ubuntu 26.04 pour résoudre les dépendances de la cible." >&2
    exit 1
fi
version=$(dpkg-parsechangelog --show-field Version)
arch=$(dpkg --print-architecture)
commit=$(git rev-parse HEAD)
sortie="$racine/dist/$version"
dico="$racine/data/dico/dictionnaire.sqlite"
if [[ ! -s "$dico" ]]; then
    echo "Dictionnaire manquant. Voir docs/publication.md pour le fabriquer." >&2
    exit 1
fi
if [[ -n $(git status --porcelain) ]]; then
    echo "Le paquet doit correspondre au commit $commit. Vérifier git status avant de le construire." >&2
    exit 1
fi
export PANACEE_FIREFOX_XPI="${PANACEE_FIREFOX_XPI:-$racine/dist/signatures/panacee-firefox.xpi}"
PANACEE_FIREFOX_XPI=$(realpath -m "$PANACEE_FIREFOX_XPI")
python3 -I outils/release/verifier_xpi.py "$PANACEE_FIREFOX_XPI"
dpkg-checkbuilddeps
travail=$(mktemp -d)
trap 'rm -rf -- "$travail"' EXIT
mkdir -p "$travail/source/data/dico" "$travail/home"
git archive "$commit" | tar -xf - -C "$travail/source"
cp -- "$dico" "$travail/source/data/dico/"
(
    cd "$travail/source"
    export HOME="$travail/home"
    dpkg-buildpackage --build=binary --no-sign --jobs-try="${PANACEE_JOBS:-6}"
)
"$travail/source/tests/paquets/essai.sh" "$travail"
app="panacee_${version}_${arch}.deb"
data="panacee-data_${version}_all.deb"
mkdir -p "$sortie"
(
    cd "$travail"
    sha256sum "$data" "$app" > SHA256SUMS
    echo "$commit" > COMMIT
    cp "$app" "$data" SHA256SUMS COMMIT "$sortie/"
)
echo "Paquets de $commit disponibles dans $sortie"
