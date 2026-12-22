#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Assemble dictionnaire.sqlite.

Usage : python3 -I construire.py DOSSIER_TRIÉ BASE.sqlite

DOSSIER_TRIÉ contient articles.jsonl et formes.tsv (wiktionnaire.py), lexique.tsv
et cooccurrences.tsv (panacee-extraction).

Les articles sont rangés par blocs compressés de 64 Kio environ : la base est trois
fois plus petite qu'avec une compression article par article.
"""
import collections
import json
import math
import os
import re
import sqlite3
import struct
import sys
import unicodedata
import zlib

FORMAT = 1  # à changer avec src/dico/dictionary.cpp
BLOC = 64 * 1024
MOT = re.compile(r"[^\W\d_]+")
MAX_PAR_RELATION = 40
NATURES = {"Nom commun": "n", "Locution nominale": "n", "Adjectif": "a", "Locution adjectivale": "a", "Verbe": "v", "Locution verbale": "v",
           "Adverbe": "d", "Locution adverbiale": "d"}


def cle(texte):
    """Même calcul que Dico::Dictionary::key."""
    out = []
    for c in unicodedata.normalize("NFD", texte.lower()):
        if unicodedata.category(c) in ("Mn", "Me"):
            continue
        out.append({"œ": "oe", "æ": "ae"}.get(c, " " if c.isspace() or c in "'’-‑‐–" else c))
    k = " ".join("".join(out).split())
    # Les affixes gardent leur trait d'union : « -eté » n'est pas « été ».
    return ("-" if texte[:1] == "-" else "") + k + ("-" if len(texte) > 1 and texte[-1] == "-" else "")


def droite(texte):
    return texte.replace("’", "'")


def main():
    dossier, base = sys.argv[1:3]
    lire = lambda nom: open(os.path.join(dossier, nom), encoding="utf-8")

    frequences = {}   # forme en minuscules -> indice de 0 à 9
    natures = collections.defaultdict(set)
    flexions = collections.defaultdict(set)  # lemme -> formes
    for ligne in lire("lexique.tsv"):
        forme, lemme, nature, indice = ligne.rstrip("\n").split("\t")
        frequences[forme] = max(frequences.get(forme, 0), int(indice))
        natures[forme].add(nature)
        if forme != droite(lemme):
            flexions[droite(lemme)].add(forme)

    def frequence(mot):
        m = droite(mot.lower())
        if m in frequences and (mot[0].islower() or natures[m] == {"-"}):
            return frequences[m]
        morceaux = m.replace("-", " ").replace("'", " ").split()
        if len(morceaux) > 1:
            return max(0, min(frequences.get(x, 0) for x in morceaux) - 4)
        return min(frequences.get(m, 0), 3)

    # Nombre d'emplois dans les citations du Wiktionnaire, toutes formes du mot réunies.
    emplois = collections.Counter()
    for ligne in lire("citations.txt"):
        emplois.update(MOT.findall(ligne))

    def usage(mot, formes):
        if " " in mot or "’" in mot or "-" in mot:
            return min(emplois[x] for x in MOT.findall(mot) or [""]) / 200
        n = emplois[mot] + sum(emplois[f] for f in formes)
        if mot[0].isupper() and emplois[mot.lower()] * 5 > emplois[mot]:
            n /= 200  # simple majuscule de début de phrase
        return n

    articles = {}
    for ligne in lire("articles.jsonl"):
        a = json.loads(ligne)
        articles.setdefault(a["m"], []).append(a)
    par_minuscule = collections.defaultdict(list)
    for mot in articles:
        par_minuscule[droite(mot.lower())].append(mot)

    def existe(mot):
        """Orthographe exacte de l'article, ou None."""
        if mot in articles:
            return mot
        courbe = mot.replace("'", "’")
        return courbe if courbe in articles else None

    # Un synonyme vaut dans les deux sens : l'article de l'autre mot le dit aussi.
    for liste in ("s", "a"):
        retours = collections.defaultdict(list)
        for mot, entrees in articles.items():
            for a in entrees:
                n = NATURES.get(a["n"])
                for _, groupe in a.get(liste, []):
                    for w in groupe:
                        w, note = w if isinstance(w, list) else (w, "")
                        if n and w in articles and w != mot:
                            retours[w, n].append(mot)
        for (mot, n), sources in retours.items():
            entrees = [a for a in articles[mot] if NATURES.get(a["n"]) == n]
            if not entrees:
                continue
            deja = {w[0] if isinstance(w, list) else w for a in entrees for _, g in a.get(liste, []) for w in g}
            nouveaux = [s for s in dict.fromkeys(sources) if s not in deja and s != mot]
            nouveaux.sort(key=lambda s: -frequence(s))
            if nouveaux:
                premiere = entrees[0]
                groupes = premiere.setdefault(liste, [])
                sans = next((g for g in groupes if not g[0]), None)
                titre = "" if not groupes else "voir aussi"
                if sans and len(groupes) == 1:
                    sans[1].extend(nouveaux[:30])
                else:
                    groupes.append([titre, nouveaux[:30]])
        for entrees in articles.values():
            for a in entrees:
                for _, g in a.get(liste, []):  # les plus courants d'abord
                    g.sort(key=lambda w: -frequence(w[0] if isinstance(w, list) else w))

    # Cooccurrences, vues de chacun des deux mots.
    paires = collections.defaultdict(list)
    lignes = [l.rstrip("\n").split("\t") for l in lire("cooccurrences.tsv")]
    objets = {(l[1], l[3]): int(l[6]) for l in lignes if l[0] == "verbe+cod"}
    for relation, un, n1, deux, n2, general, total, association, _, phrase, exemple in lignes:
        general, total = int(general), int(total)
        # « manger du pain » : le partitif passe parfois pour une préposition.
        if relation == "verbe+prep" and (un, deux) in objets:
            suite = phrase[len(un):].split() if phrase.startswith(un) else []
            if not phrase or (suite and suite[0] in ("de", "du", "des", "la", "le", "les", "un", "une")) or " d'" in phrase or " l'" in phrase:
                continue
        # Une paire propre aux débats parlementaires recule.
        rang = float(association) - 0.7 * max(0.0, math.log2((total - general + 1) / (8 * general + 1)))
        # Une paire bien attestée dans la langue générale avance un peu.
        rang += 0.3 * math.log2(1 + general)
        paires[un, n1, relation + ">"].append((rang, deux, phrase, exemple))
        paires[deux, n2, relation + ("<" if relation != "coord" else ">")].append((rang, un, phrase, exemple))
    cooccurrences = collections.defaultdict(list)
    volumes = collections.defaultdict(collections.Counter)
    ordre = ["nom+adj>", "verbe+cod<", "verbe+cod>", "verbe+sujet<", "verbe+sujet>", "verbe+adv>", "nom+nom>", "nom+nom<", "verbe+prep>",
             "verbe+prep<", "nom+adj<", "verbe+adv<", "adj+adv>", "adj+adv<", "verbe+attr>", "verbe+attr<", "coord>"]
    for (mot, nature, relation), liste in sorted(paires.items(), key=lambda p: ("nvad".index(p[0][1]), ordre.index(p[0][2]))):
        liste.sort(reverse=True)
        vus, items = set(), []
        for _, autre, phrase, exemple in liste:
            if autre not in vus and len(items) < MAX_PAR_RELATION:
                vus.add(autre)
                items.append([autre, phrase, exemple])
        cooccurrences[mot].append([nature, relation, items])
        volumes[mot][nature] += sum(rang > 0 for rang, *_ in liste)
    # La nature la mieux attestée d'abord ; celles qui ne tiennent qu'à des erreurs d'analyse disparaissent.
    for mot, groupes in cooccurrences.items():
        v = volumes[mot]
        cooccurrences[mot] = sorted((g for g in groupes if v[g[0]] * 25 >= max(v.values())), key=lambda g: -v[g[0]])

    # Écriture, dans l'ordre alphabétique : les voisins se ressemblent et se compriment mieux.
    if os.path.exists(base):
        os.remove(base)
    db = sqlite3.connect(base)
    db.executescript("""
        PRAGMA journal_mode = OFF; PRAGMA synchronous = OFF; PRAGMA page_size = 4096;
        CREATE TABLE infos(nom TEXT PRIMARY KEY, valeur TEXT) WITHOUT ROWID;
        CREATE TABLE blocs(id INTEGER PRIMARY KEY, donnees BLOB NOT NULL);
        CREATE TABLE mots(id INTEGER PRIMARY KEY, mot TEXT NOT NULL, bloc INTEGER NOT NULL, debut INTEGER NOT NULL, taille INTEGER NOT NULL);
        -- Mots (forme vide) et formes fléchies (« = » si elle s'écrit comme la clé) ; rang : 0 pour le mot le plus courant.
        CREATE TABLE cles(cle TEXT, rang INTEGER, mot INTEGER, forme TEXT, PRIMARY KEY(cle, rang, mot, forme)) WITHOUT ROWID;
    """)
    ids, rangs = {}, {}
    tampon, bloc = bytearray(), 1
    lignes_mots = []

    def vider():
        nonlocal tampon, bloc
        if tampon:
            # Format de qCompress : taille en tête, puis zlib.
            db.execute("INSERT INTO blocs VALUES(?, ?)", (bloc, struct.pack(">I", len(tampon)) + zlib.compress(bytes(tampon), 9)))
            bloc += 1
            tampon = bytearray()

    avec_cooccurrences = 0
    for i, mot in enumerate(sorted(articles, key=lambda m: (cle(m), m)), 1):
        entrees = articles[mot]
        for a in entrees:
            del a["m"]
        for a, b in zip(entrees[-2::-1], entrees[:0:-1]):  # étymologie répétée d'une entrée à la suivante
            if a.get("e") and a.get("e") == b.get("e"):
                del b["e"]
        o = {"e": entrees}
        c = cooccurrences.get(droite(mot)) or cooccurrences.get(mot)
        if c:
            o["c"] = c
            avec_cooccurrences += 1
        donnees = json.dumps(o, ensure_ascii=False, separators=(",", ":")).encode()
        if len(tampon) + len(donnees) > BLOC:
            vider()
        lignes_mots.append((i, mot, bloc, len(tampon), len(donnees)))
        tampon += donnees
        ids[mot] = i
        richesse = sum(len(a["d"]) + len(a.get("l", [])) * 2 for a in entrees) + (10 if c else 0)
        poids = 40 * math.log2(1 + usage(mot, flexions.get(droite(mot), ()))) + 10 * frequence(mot) + min(50, richesse)
        rangs[mot] = 1000 - min(1000, round(poids))
    vider()
    db.executemany("INSERT INTO mots VALUES(?, ?, ?, ?, ?)", lignes_mots)

    cles = {(cle(m), rangs[m], ids[m], "") for m in articles}

    def flexion(forme, mot):
        k = cle(forme)
        return k, rangs[mot], ids[mot], "=" if k == forme else forme

    for lemme, formes in flexions.items():
        mot = existe(lemme) or next(iter(par_minuscule.get(lemme, [])), None)
        if mot:
            cles.update(flexion(f, mot) for f in formes)
    connues = {(c[0], c[2]) for c in cles}
    for ligne in lire("formes.tsv"):
        forme, lemme, nature = ligne.rstrip("\n").split("\t")
        mot = existe(lemme)
        # Féminins et pluriels que le lexique ne connaît pas. Les verbes qu'il ignore sont trop rares.
        if mot and nature != "verb" and forme != mot and (cle(forme), ids[mot]) not in connues:
            cles.add(flexion(forme, mot))
    db.executemany("INSERT INTO cles VALUES(?, ?, ?, ?)", sorted(cles))
    infos = {"format": FORMAT, "articles": len(articles), "cooccurrences": len(lignes), "formes": len(cles),
             "sources": "Wiktionnaire (CC BY-SA 4.0) extrait par Kaikki/wiktextract ; Tatoeba (CC BY 2.0) ; Europarl v10 ; lexique Grammalecte (MPL 2.0)"}
    date = os.path.join(dossier, "date.txt")
    if os.path.exists(date):
        infos["date"] = open(date, encoding="utf-8").read().strip()
    db.executemany("INSERT INTO infos VALUES(?, ?)", [(k, str(v)) for k, v in infos.items()])
    db.commit()
    db.execute("VACUUM")
    db.close()
    print(f"{len(articles)} articles, {len(cles)} clés, {len(lignes)} cooccurrences sur {avec_cooccurrences} mots, "
          f"{os.path.getsize(base) / 1e6:.0f} Mo", file=sys.stderr)


main()
