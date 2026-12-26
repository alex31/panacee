# SPDX-License-Identifier: GPL-3.0-or-later
"""Construit un lexique anglais provisoire à partir d’UD English EWT et d’UniMorph."""

import math
from collections import Counter
from pathlib import Path


# On réutilise les colonnes attendues par Lexicon::build. Les codes de temps
# servent ici à séparer les formes finies anglaises, les participes et la base.
POS = {
    "NOUN": "nom", "PROPN": "npr", "ADJ": "adj", "ADV": "adv", "ADP": "prep",
    "DET": "det", "PRON": "pro", "CCONJ": "cj", "SCONJ": "cj", "INTJ": "interj",
}
XPOS = {
    "VBZ": "ipre 3sg", "VBP": "ipre 1sg 2sg 1pl 2pl 3pl", "VBD": "iimp 1sg 2sg 3sg 1pl 2pl 3pl",
    "VBN": "ppas", "VBG": "ppre", "VB": "infi", "MD": "ipre 1sg 2sg 3sg 1pl 2pl 3pl",
}
BE = {
    "am": "ipre 1sg", "is": "ipre 3sg", "are": "ipre 2sg 1pl 2pl 3pl",
    "was": "iimp 1sg 3sg", "were": "iimp 2sg 1pl 2pl 3pl",
}
UNIMORPH = {
    "N;SG": "nom epi sg", "N;PL": "nom epi pl", "V;NFIN;IMP+SBJV": "verb infi ipre 1sg 2sg 1pl 2pl 3pl",
    "V;V.PTCP;PRS": "verb ppre", "V;V.PTCP;PST": "verb ppas", "V;PST": "verb iimp 1sg 2sg 3sg 1pl 2pl 3pl",
    "V;PRS;3;SG": "verb ipre 3sg", "ADJ": "adj epi inv", "ADJ;SPRL": "adj epi inv", "ADJ;CMPR": "adj epi inv",
}


def ewt():
    with Path("en_ewt-ud-train.conllu").open(encoding="utf-8") as source:
        for line in source:
            if not line.strip() or line.startswith("#"):
                continue
            idx, form, lemma, pos, xpos, morph, *_ = line.split("\t")
            if not idx.isdigit() or not form or " " in form or any(ch.isdigit() for ch in form):
                continue
            word = form.lower().replace("’", "'")
            lemma = lemma.lower().replace("’", "'")
            feat = dict(a.split("=", 1) for a in morph.split("|") if "=" in a)
            if feat.get("Typo") == "Yes" or lemma == "_":
                continue
            tag = POS.get(pos, "")
            if pos in ("VERB", "AUX"):
                tag = "verb " + BE.get(word, XPOS.get(xpos, ""))
            if pos in ("NOUN", "DET", "PROPN", "PRON", "ADJ"):
                number = {"Plur": "pl", "Sing": "sg"}.get(feat.get("Number"), "inv")
                tag += " epi " + number
            if tag:
                yield word, lemma, tag


def unimorph():
    with Path("unimorph_eng").open(encoding="utf-8") as source:
        for line in source:
            lemma, word, kind = line.rstrip("\n").split("\t")
            if not word.isascii() or not word.isalpha() or not word.islower() or not lemma.islower():
                continue
            if kind not in UNIMORPH or lemma == "be" or word in BE:
                continue
            yield word, lemma, UNIMORPH[kind]


def main():
    analyses = set()
    frequency = Counter()
    for word, lemma, tag in ewt():
        analyses.add((word, lemma, tag))
        frequency[word] += 1
    for word, lemma, tag in unimorph():
        analyses.add((word, lemma, tag))
        frequency[word] = max(frequency[word], 1)
    with Path("lexique_uni.tsv").open("w", encoding="utf-8") as out:
        for i, (word, lemma, tag) in enumerate(sorted(analyses)):
            fields = [""] * 20
            fields[0], fields[2], fields[3], fields[4] = str(i), word, lemma, tag
            fields[19] = str(min(9, int(math.log2(frequency[word])) + 2))
            print(*fields, sep="\t", file=out)


if __name__ == "__main__":
    main()
