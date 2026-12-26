#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0-or-later
# Exerce le couple de .deb de confiance dans une racine dpkg jetable.
set -euo pipefail
export LC_ALL=C.UTF-8
projet=$(cd "$(dirname "$0")/../.." && pwd)
paquets=$(realpath "${1:?Indiquer le répertoire des deux paquets}")
version=$(dpkg-parsechangelog --file "$projet/debian/changelog" --show-field Version)
arch=$(dpkg --print-architecture)
app="$paquets/panacee_${version}_${arch}.deb"
data="$paquets/panacee-data_${version}_all.deb"

[[ $(dpkg-deb -f "$app" Package) == panacee && $(dpkg-deb -f "$app" Architecture) == "$arch" ]]
[[ $(dpkg-deb -f "$data" Package) == panacee-data && $(dpkg-deb -f "$data" Architecture) == all ]]
[[ $(dpkg-deb -f "$app" Version) == "$version" && $(dpkg-deb -f "$data" Version) == "$version" ]]
[[ $(dpkg-deb -f "$app" Depends) == *"panacee-data (= $version)"* ]]
lintian --fail-on error,warning "$app" "$data"
apt-get --simulate --no-remove install "$data" "$app"

travail=$(mktemp -d)
trap 'rm -rf -- "$travail"' EXIT
racine="$travail/racine"
base="$racine/var/lib/dpkg"
mkdir -p "$base"/{info,updates,triggers} "$travail/home" "$travail/runtime"
chmod 700 "$travail/runtime"
# Recopier l'état des dépendances de l'hôte. Le vrai registre reste intact.
cp /var/lib/dpkg/status "$base/"
find /var/lib/dpkg/info -maxdepth 1 -type f -name '*.list' -exec cp --target-directory="$base/info" {} +
dpkg_test() {
    fakeroot dpkg --root="$racine" --log="$travail/dpkg.log" --no-triggers "$@"
}
for paquet in "$app" "$data"; do
    dpkg-deb --control "$paquet" "$travail/$(basename "$paquet")"
    dpkg-deb --fsys-tarfile "$paquet" | tar -tf - | grep -v '/$' | sort > "$travail/$(basename "$paquet").liste"
done
test -z "$(comm -12 "$travail/$(basename "$app").liste" "$travail/$(basename "$data").liste")"
test ! -e "$travail/$(basename "$app")/postinst"
dpkg_test --install "$data" "$app"
for paquet in panacee panacee-data; do
    [[ $(dpkg-query --admindir="$base" -W -f='${Status}' "$paquet") == 'install ok installed' ]]
done
test ! -d "$racine/usr/lib/debug"
bin="$racine/usr/bin"
partage="$racine/usr/share"
desktop="$partage/applications/panacee.desktop"
desktop-file-validate "$desktop"
grep -Fxq 'Exec="/usr/bin/panacee" %f' "$desktop"
test -s "$partage/icons/hicolor/scalable/apps/panacee.svg"
for programme in panacee panacee-cli panacee-connecteur; do
    test -x "$bin/$programme"
    test -s "$partage/man/man1/$programme.1.gz"
done
for extension in firefox.xpi thunderbird.xpi libreoffice.oxt; do
    unzip -tqq "$partage/panacee/panacee-$extension"
done
if [[ -n ${PANACEE_FIREFOX_XPI:-} ]]; then
    cmp "$PANACEE_FIREFOX_XPI" "$partage/panacee/panacee-firefox.xpi"
    python3 -I "$projet/outils/release/verifier_xpi.py" "$partage/panacee/panacee-firefox.xpi"
fi
python3 -I "$projet/outils/release/verifier_donnees.py" "$partage/panacee"
# Écarter les réglages, clés d'API et données de toute installation personnelle.
tester() {
    env -i PATH=/usr/bin:/bin HOME="$travail/home" XDG_RUNTIME_DIR="$travail/runtime" \
        XDG_DATA_DIRS="$partage" LANG=C.UTF-8 QT_QPA_PLATFORM=offscreen "$@"
}
[[ $(tester "$bin/panacee" --version) == "panacee ${version%-*}" ]]
[[ $(tester "$bin/panacee-cli" --version) == "panacee ${version%-*}" ]]
echo "Les travaux devraient être terminé. The manager’s assistant have already left." \
    | tester "$bin/panacee-cli" check --moteur local --json - > "$travail/correction.json"
python3 -I - "$travail/correction.json" <<'PY'
import json
from pathlib import Path
import sys
doc = json.loads(Path(sys.argv[1]).read_text(encoding="utf-8"))
if (doc.get("notice") or doc["engine"] != "local" or doc["cost_usd"] != 0
        or doc["corrected"].strip() != "Les travaux devraient être terminés. The manager’s assistant has already left."):
    sys.exit(f"Contrôle bilingue incorrect — {doc}")
PY
dpkg_test --purge panacee panacee-data
test ! -e "$bin/panacee" && test ! -e "$partage/panacee/dico/dictionnaire.sqlite"
echo "Installation, correction bilingue locale et désinstallation vérifiées."
