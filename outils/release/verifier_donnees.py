#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Contrôle les ressources du moteur et la base SQLite avant mise en paquet."""

import json
from pathlib import Path
import sqlite3
import sys
import zlib


def verifier(racine):
    moteur = racine / "moteur"
    ressources = [
        "lexique.bin", "analyseur.bin", "correcteur.bin", "usage.bin", "associations.bin",
        "mots.bin", "mots_ajoutes.txt", "regles.txt", "ORIGINES.md",
        "en/lexique.bin", "en/analyseur.bin", "en/correcteur.bin", "en/mots.bin",
        "en/regles.txt", "en/CMUdict-LICENSE",
    ]
    for nom in ressources:
        fichier = moteur / nom
        if not fichier.is_file() or not fichier.stat().st_size:
            raise ValueError(f"Ressource absente ou vide — {fichier}")
        if fichier.suffix == ".bin":
            brut = fichier.read_bytes()
            if len(zlib.decompress(brut[4:])) != int.from_bytes(brut[:4], "big"):
                raise ValueError(f"Taille décompressée incorrecte — {fichier}")

    base = racine / "dico/dictionnaire.sqlite"
    if not base.is_file():
        raise ValueError(f"{base} manque. Construire le dictionnaire avec outils/dictionnaire/construire.sh.")
    db = sqlite3.connect(base.resolve().as_uri() + "?mode=ro&immutable=1", uri=True)
    try:
        if db.execute("PRAGMA quick_check").fetchall() != [("ok",)]:
            raise ValueError(f"Base SQLite endommagée — {base}")
        infos = dict(db.execute("SELECT nom, valeur FROM infos"))
        if infos.get("format") != "1":
            raise ValueError(f"Format de dictionnaire incompatible — {base}")
        articles = db.execute("SELECT count(*) FROM mots").fetchone()[0]
        if not articles or articles != int(infos["articles"]):
            raise ValueError("Nombre d’articles incohérent")
        # Lire un véritable article compressé du dictionnaire par sa forme fléchie.
        ligne = db.execute("""SELECT b.donnees, m.debut, m.taille FROM cles c
                              JOIN mots m ON c.mot=m.id JOIN blocs b ON b.id=m.bloc
                              WHERE c.cle='chevaux' AND m.mot='cheval' LIMIT 1""").fetchone()
        if not ligne:
            raise ValueError("Entrée de dictionnaire manquante pour « chevaux »")
        bloc, debut, taille = ligne
        article = json.loads(zlib.decompress(bloc[4:])[debut:debut + taille])
        if not article.get("e"):
            raise ValueError("L’article « cheval » est vide")
        print(f"Dictionnaire du {infos.get('date', '?')} vérifié, {articles} articles.")
    finally:
        db.close()


if __name__ == "__main__":
    try:
        verifier(Path(sys.argv[1]))
    except (OSError, sqlite3.Error, ValueError, KeyError, zlib.error) as error:
        sys.exit(f"Panacée — {error}")
