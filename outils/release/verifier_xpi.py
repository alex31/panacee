#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Vérifie le contenu du XPI de distribution. Firefox vérifie la signature à l'installation."""

import json
from pathlib import Path
import sys
import zipfile


def verifier(fichier):
    racine = Path(__file__).resolve().parents[2] / "connecteurs"
    commun = racine / "commun"
    attendu = json.loads((racine / "firefox/manifest.json").read_text(encoding="utf-8"))
    ressources = {"fond.js", "champ.js", "panacee.svg"}
    signature = {"META-INF/mozilla.rsa", "META-INF/mozilla.sf", "META-INF/manifest.mf"}
    facultatifs = {"META-INF/cose.manifest", "META-INF/cose.sig"}
    with zipfile.ZipFile(fichier) as xpi:
        noms = set(xpi.namelist())
        if len(noms) != len(xpi.namelist()) or xpi.testzip():
            raise ValueError("archive invalide ou entrées en double")
        if not signature <= noms:
            raise ValueError("les fichiers de signature Mozilla manquent")
        if noms - facultatifs != ressources | signature | {"manifest.json"}:
            raise ValueError("contenu inattendu")
        if json.loads(xpi.read("manifest.json")) != attendu:
            raise ValueError("le manifeste diffère de la version à publier")
        for nom in ressources:
            if xpi.read(nom) != (commun / nom).read_bytes():
                raise ValueError(f"{nom} diffère de la version à publier")
    print(f"XPI Firefox {attendu['version']} conforme aux sources.")


if __name__ == "__main__":
    try:
        verifier(sys.argv[1])
    except (OSError, ValueError, zipfile.BadZipFile) as error:
        sys.exit(f"XPI Firefox inutilisable — {error}")
