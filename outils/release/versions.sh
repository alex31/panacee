#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0-or-later
# À charger depuis la racine du dépôt. Le changement de distribution
# s'effectue uniquement dans la copie destinée à dpkg-buildpackage.
version_ubuntu=$(dpkg-parsechangelog --show-field Version)
if [[ ! $version_ubuntu =~ ^([0-9]+\.[0-9]+\.[0-9]+)-0ubuntu([0-9]+)$ ]]; then
    echo "La version de debian/changelog doit suivre le format X.Y.Z-0ubuntuN." >&2
    exit 1
fi
amont=${BASH_REMATCH[1]}
# Noms stables sur GitHub, sans caractères spéciaux dans la révision.
version_debian="$amont-${BASH_REMATCH[2]}.debian13"
arch=$(dpkg --print-architecture)
