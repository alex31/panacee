#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Fiabilité de chaque règle de Grammalecte, passée après notre moteur.

Entrée : lignes JSON de « panacee-entraineur abimer » (phrase juste, abîmée, corrigée par nous).
Sortie : une ligne JSON par alerte, avec son sort (bonne, autre, fausse).

    outils/fiabilite_grammalecte.py [--module DOSSIER] abimees.jsonl > alertes.jsonl
"""
import argparse, json, multiprocessing, sys

HORS = ("typo", "apos", "eepi", "esp", "tab", "nbsp", "minis", "poncfin", "num", "unit", "nf", "liga",
        "mapos", "chim", "ocr", "bs", "pleo", "neg", "redon1", "redon2", "mc", "idrule")  # comme grammalecte.cpp
gc = None


def prepare(module):
    global gc
    if module:
        sys.path.insert(0, module)
    import grammalecte
    gc = grammalecte.GrammarChecker("fr")
    gc.gce.setOptions({o: False for o in HORS})


def etat(p):
    """Texte tel que le voit Grammalecte, et mots qui y diffèrent encore de la phrase juste."""
    juste, abime = p["juste"], p["texte"]
    changes = {}  # position dans la phrase juste -> (mot juste, mot final)
    decalages = []  # (position abîmée de fin de mot, décalage cumulé)
    d = 0
    for debut, bon, faux in p["fautes"]:
        changes[debut] = [bon, faux]
        d += len(faux) - len(bon)
        decalages.append((debut + d - (len(faux) - len(bon)), len(faux) - len(bon)))
    for debut, longueur, mot in p["corrections"]:
        origine = debut - sum(x for pos, x in decalages if pos < debut)
        if origine in changes:
            changes[origine][1] = mot
        else:
            changes[origine] = [abime[debut:debut + longueur], mot]
    texte, faux, d = juste, [], 0
    for debut in sorted(changes):
        bon, final = changes[debut]
        texte = texte[:debut + d] + final + texte[debut + d + len(bon):]
        if bon != final:
            faux.append((debut + d, len(final), bon))
        d += len(final) - len(bon)
    return texte, faux


def examine(ligne):
    p = json.loads(ligne)
    if any(ord(c) > 0xFFFF for c in p["juste"]):
        return []
    texte, faux = etat(p)
    out = []
    for e in gc.getParagraphErrors(texte)[0]:
        a, b, sug = e["nStart"], e["nEnd"], [s.replace("’", "'") for s in e["aSuggestions"]]
        touche = [f for f in faux if f[0] < b and a < f[0] + f[1]]
        sort = "fausse"
        if touche:
            attendu = texte[a:b]
            for x, n, bon in reversed(touche):
                if x >= a and x + n <= b:
                    attendu = attendu[:x - a] + bon + attendu[x - a + n:]
            sort = "bonne" if attendu.replace("’", "'") in sug else "autre"
        out.append({"regle": e["sRuleId"], "ligne": e["sLineId"], "type": e["sType"], "debut": a, "longueur": b - a, "mot": texte[a:b],
                    "propose": sug, "sort": sort, "attendu": touche[0][2] if touche else "", "nette": not faux, "texte": texte})
    return out


if __name__ == "__main__":
    ap = argparse.ArgumentParser()
    ap.add_argument("--module", default="")
    ap.add_argument("--fils", type=int, default=12)
    ap.add_argument("fichier")
    o = ap.parse_args()
    with multiprocessing.Pool(o.fils, prepare, (o.module,)) as pool, open(o.fichier) as f:
        for alertes in pool.imap(examine, f, 200):
            for a in alertes:
                print(json.dumps(a, ensure_ascii=False))
