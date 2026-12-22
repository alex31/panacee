#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Fabrique data/moteur/mots.bin : les mots du Wiktionnaire absents du lexique.

Usage : build/panacee-entraineur lexique data/moteur/lexique.bin > lexique.tsv
        python3 outils/dictionnaire/mots.py data/dico/dictionnaire.sqlite lexique.tsv data/moteur/mots.bin

Le moteur local ne signale pas ces mots, sans pour autant les corriger ni les accorder.
Sont écartés : les graphies anciennes, rares ou fautives, et tout mot à une lettre d'un mot
courant, où une faute de frappe est bien plus probable.
"""
import collections
import json
import re
import sqlite3
import string
import struct
import sys
import unicodedata
import zlib

FAUTIF = re.compile(r"(variante|faute|erreur|ancienne|orthographe|graphie|déform|mauvaise|barbarisme|autre forme|synonyme de|pluriel de|"
                    r"féminin de|ancien français|coquille)", re.I)
MARQUES = {"vieilli", "désuet", "archaïque", "vieux", "rare", "très rare", "régional", "extrêmement rare", "argot", "verlan", "injurieux",
           "par plaisanterie", "langage sms", "ancien", "obsolète", "peu usité", "moyen français"}
FORME = re.compile(r"^[a-zàâäçéèêëîïôöùûüÿœæ-]{4,}$")
COURANT = 2  # indice de fréquence au-delà duquel un mot du lexique est courant


def mots_du_wiktionnaire(base):
    bons, bloc, brut = {}, None, b""
    lecture = base.cursor()
    for numero, mot, b, debut, taille in base.execute("SELECT id, mot, bloc, debut, taille FROM mots ORDER BY bloc"):
        if b != bloc:
            brut = zlib.decompress(lecture.execute("SELECT donnees FROM blocs WHERE id = ?", (b,)).fetchone()[0][4:])
            bloc = b
        if any(s.get("t") and not {k.lower() for k in s.get("k", [])} & MARQUES and not FAUTIF.search(s["t"][:60])
               for e in json.loads(brut[debut:debut + taille]).get("e", []) for s in e.get("d", [])):
            bons[numero] = mot
    formes = [f for m, f in base.execute("SELECT mot, forme FROM cles WHERE forme <> ''") if m in bons]
    # Une majuscule en tête : nom propre.
    return {w for w in [*bons.values(), *formes] if FORME.match(w)}


def cle(mot):
    plat = unicodedata.normalize("NFD", mot.replace("œ", "oe").replace("æ", "ae"))
    return "".join(c for c in plat if not unicodedata.combining(c)).replace("-", "")


def voisins(k):
    yield k
    for i in range(len(k)):
        yield k[:i] + k[i + 1:]
        if i + 1 < len(k):
            yield k[:i] + k[i + 1] + k[i] + k[i + 2:]
        for c in string.ascii_lowercase:
            yield k[:i] + c + k[i + 1:]
    for i in range(len(k) + 1):
        for c in string.ascii_lowercase:
            yield k[:i] + c + k[i:]


def main():
    chemin_base, chemin_lexique, sortie = sys.argv[1:4]
    lexique, frequence = set(), collections.defaultdict(int)
    with open(chemin_lexique, encoding="utf-8") as f:
        for ligne in f:
            mot, indice, propre = ligne.rstrip("\n").split("\t")
            lexique.add(mot)
            if propre == "0":
                frequence[cle(mot)] = max(frequence[cle(mot)], int(indice))
    base = sqlite3.connect(f"file:{chemin_base}?mode=ro", uri=True)
    courants = {k for k, n in frequence.items() if n > COURANT}
    gardes = sorted(w for w in mots_du_wiktionnaire(base) - lexique if not any(v in courants for v in voisins(cle(w))))
    texte = ("\n".join(gardes) + "\n").encode()
    with open(sortie, "wb") as f:
        f.write(struct.pack(">I", len(texte)) + zlib.compress(texte, 9))  # format de qCompress
    print(len(gardes), "mots")


if __name__ == "__main__":
    main()
