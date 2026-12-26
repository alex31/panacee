# SPDX-License-Identifier: GPL-3.0-or-later
"""Réemploie les associations logDice et les définitions du dictionnaire livré.

On ne recopie ni les définitions ni les exemples. Seuls sont conservés des
indices sur le rôle du nom et les paires de lemmes déjà filtrées par
panacee-extraction. Le correcteur n'ouvre aucune base SQLite à l'exécution.
"""

import argparse
import json
from pathlib import Path
import re
import sqlite3
import struct
import zlib


HUMAN = re.compile(r"(?:personne|celui ou celle|celle|celui|femme|homme|enfant|individu|être humain|professionnel(?:le)?|ouvri[eè]re?|"
                   r"travailleu(?:r|se)|musicien(?:ne)?|joueu(?:r|se)|artiste|sporti(?:f|ve))\b", re.I)


def associations(database):
    con = sqlite3.connect(database.resolve().as_uri() + "?mode=ro", uri=True)
    previous = None
    for word, block, offset, length in con.execute("SELECT mot, bloc, debut, taille FROM mots ORDER BY id"):
        if not word.islower() or " " in word:
            continue
        if block != previous:
            packed, = con.execute("SELECT donnees FROM blocs WHERE id = ?", (block,)).fetchone()
            data = zlib.decompress(packed[4:])
            previous = block
        doc = json.loads(data[offset:offset + length])
        for entry in doc["e"]:
            if entry.get("n") != "Nom commun":
                continue
            senses = entry.get("d", [])
            if senses and HUMAN.match(senses[0].get("t", "")):
                yield ("personne", word)
            break
        for pos, relation, others in doc.get("c", []):
            if pos != "n":
                continue
            if relation == "nom+adj>":
                for adj, *_ in others:
                    yield ("adj", word, adj)
            elif relation == "verbe+cod<":
                for verb, *_ in others[:8]:
                    yield ("objet", word, verb)
    con.close()


if __name__ == "__main__":
    cli = argparse.ArgumentParser(description=__doc__)
    cli.add_argument("dictionnaire", type=Path)
    cli.add_argument("sortie", type=Path)
    args = cli.parse_args()
    pairs = sorted(set(associations(args.dictionnaire)))
    raw = "\n".join("\t".join(pair) for pair in pairs).encode()
    args.sortie.write_bytes(struct.pack(">I", len(raw)) + zlib.compress(raw, 9))
    print(len(pairs), "indices sémantiques")
