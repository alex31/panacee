#!/usr/bin/python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Tient lieu de panacee-connecteur : applique les remplacements écrits dans consigne.json."""
import json, os, struct, sys, time

ici = os.path.dirname(os.path.abspath(__file__))


def lire():
    taille = sys.stdin.buffer.read(4)
    return json.loads(sys.stdin.buffer.read(struct.unpack("=I", taille)[0])) if len(taille) == 4 else None


def noter(nom, contenu):
    with open(os.path.join(ici, nom + ".part"), "w") as f:
        json.dump(contenu, f)
    os.rename(os.path.join(ici, nom + ".part"), os.path.join(ici, nom))


def utf16(texte):
    return len(texte.encode("utf-16-le")) // 2


recu = lire()
recu["environnement"] = sorted(c for c in os.environ if c.startswith("PYTHON") or c == "LD_LIBRARY_PATH")
noter("recu.json", recu)
consigne = json.load(open(os.path.join(ici, "consigne.json")))
while consigne.get("attendre") and not os.path.exists(os.path.join(ici, "continuer")):
    time.sleep(0.05)
texte, liste = recu["texte"], []
for avant, apres in consigne["corrections"]:
    debut = texte.index(avant)
    if not consigne.get("brut"):  # comme Panacée : seulement les lettres qui changent
        while avant and apres and avant[0] == apres[0]:
            avant, apres, debut = avant[1:], apres[1:], debut + 1
        while avant and apres and avant[-1] == apres[-1]:
            avant, apres = avant[:-1], apres[:-1]
    liste.append({"debut": utf16(texte[:debut]), "longueur": utf16(avant), "texte": apres})
liste.sort(key=lambda m: m["debut"])
message = json.dumps({"type": "remplacer", "modifications": liste}).encode()
sys.stdout.buffer.write(struct.pack("=I", len(message)) + message)
sys.stdout.buffer.flush()
noter("reponse.json", lire())
