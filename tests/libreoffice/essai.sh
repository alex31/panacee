#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0-or-later
# Essai de bout en bout de l'extension dans un vrai LibreOffice, avec des profils jetables.
# Les parties sont indépendantes et jouées en même temps, chacune dans son LibreOffice.
#
#   tests/libreoffice/essai.sh build [/opt/libreoffice26.8/program] [partie…]
set -euo pipefail
construit=$(realpath "$1"); ici=$(cd "$(dirname "$0")" && pwd)
programme=${2:-$(dirname "$(readlink -f "$(command -v lo || command -v soffice)")")}
parties=("${@:3}"); [ ${#parties[@]} -gt 0 ] || parties=(mise_en_forme zones paragraphes impress calc fenetre gros)
racine=$(mktemp -d "${TMPDIR:-/tmp}/panacee-lo-XXXX")
trap 'rm -rf "$racine"' EXIT

jouer() {
  local base=$racine/$1 bureau python=$programme/python code=0
  mkdir -p "$base"/{run,donnees/panacee,faux}; chmod 700 "$base/run"
  cp "$ici/connecteur_essai.py" "$base/faux/panacee-connecteur"
  printf '%s\n' "$base/faux" > "$base/donnees/panacee/programme"
  local isole=(env -u DISPLAY -u WAYLAND_DISPLAY -u SESSION_MANAGER HOME="$base" XDG_RUNTIME_DIR="$base/run" XDG_DATA_HOME="$base/donnees" XDG_CONFIG_HOME="$base/config")
  local profil="-env:UserInstallation=file://$base/profil"
  "${isole[@]}" "$programme/unopkg" add --suppress-license "$profil" "$construit/panacee-libreoffice.oxt"
  setsid "${isole[@]}" "$programme/soffice" "$profil" --headless --norestore "--accept=pipe,name=panacee-$1-$$;urp" > "$base/journal" 2>&1 &
  bureau=$!
  [ -x "$python" ] || python=python3
  "${isole[@]}" timeout 90 "$python" "$ici/essai.py" "panacee-$1-$$" "$base" "$construit" "$1" || code=$?
  [ $code = 0 ] || { tail -25 "$base/journal"; kill -0 "$bureau" 2>/dev/null || echo "LibreOffice s'est arrêté"; }
  kill -- -"$bureau" 2>/dev/null || true
  wait "$bureau" 2>/dev/null || true
  return $code
}

numeros=()
for partie in "${parties[@]}"; do
  jouer "$partie" > "$racine/$partie.txt" 2>&1 &
  numeros+=($!)
done
echecs=0
for i in "${!parties[@]}"; do
  wait "${numeros[$i]}" || echecs=$((echecs + 1))
  echo "== ${parties[$i]}"; cat "$racine/${parties[$i]}.txt"
done
[ $echecs = 0 ]
