# SPDX-License-Identifier: GPL-3.0-or-later
"""Lexique anglais, prononciations, fréquences et emploi de l’article."""

import math
import re
import struct
import zlib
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
            if not word.isascii() or not word.isalpha() or not word.islower() or not lemma.islower() or " " in lemma:
                continue
            # Des indications de dénombrabilité ou de comparaison ont
            # glissé dans la colonne réservée aux formes fléchies.
            if (kind == "N;PL" and word in ("countable", "uncountable")) or (
                kind in ("ADJ;SPRL", "ADJ;CMPR") and word in ("comparative", "comparable")
            ):
                continue
            if kind not in UNIMORPH or lemma == "be" or word in BE:
                continue
            yield word, lemma, UNIMORPH[kind]


def pronunciations():
    # Les variantes accentuelles d'un homophone partagent le même code.
    values = {}
    with Path("cmudict.dict").open(encoding="utf-8") as source:
        for record in source:
            words = record.partition("#")[0].split()
            if len(words) < 2:
                continue
            word = words[0].partition("(")[0]
            phonemes = re.sub(r"[012]", "", " ".join(words[1:]))
            if word in values and (phonemes[0] in "AEIOU") != (values[word][0] in "AEIOU"):
                values[word] = "?"  # la prononciation initiale varie
            else:
                values.setdefault(word, phonemes)
    return values


def frequencies():
    # Les mots hors UniMorph sont utilisables comme témoins orthographiques.
    words = Counter()
    with_article, bare = Counter(), Counter()
    # Restreindre l'inférence aux attributs d'un pronom personnel.
    attribute = re.compile(r"\b(?:i am|i'm|he is|he's|she is|she's|i was|he was|she was) (a |an )?([a-z]+)(?=[.,!?;]|$)")
    token = re.compile(r"[a-z]+(?:[-'][a-z]+)*")
    for filename in ["tatoeba-en.txt", "europarl-en.txt"]:
        with Path(filename).open(encoding="utf-8") as source:
            for i, line in enumerate(source):
                if i % 20 == 0:
                    continue
                text = line.lower().replace("’", "'")
                words.update(token.findall(text))
                for article, name in attribute.findall(text):
                    (with_article if article else bare)[name] += 1
    countable = {word for word, count in with_article.items() if count >= 4 and count >= 9 * bare[word]}
    return words, countable


def main():
    analyses = set()
    frequency, countable = frequencies()
    sounds = pronunciations()
    for word, lemma, tag in ewt():
        analyses.add((word, lemma, tag))
        frequency[word] += 16
    for word, lemma, tag in unimorph():
        analyses.add((word, lemma, tag))
        frequency[word] = max(frequency[word], 1)
    # UniMorph ne liste que le singulier de certains noms. Ne créer le
    # pluriel régulier que si sa graphie est attestée dans les textes.
    nouns = {word for word, lemma, tag in analyses if tag == "nom epi sg" and word == lemma}
    plurals = {lemma for word, lemma, tag in analyses if tag == "nom epi pl"}
    for noun in nouns - plurals:
        if len(noun) < 3 or not noun.isalpha():
            continue
        if noun.endswith("y") and noun[-2] not in "aeiou":
            form = noun[:-1] + "ies"
        elif noun.endswith(("s", "x", "z", "ch", "sh")):
            form = noun + "es"
        else:
            form = noun + "s"
        if frequency[form] >= 5:
            analyses.add((form, noun, "nom epi pl"))
    # Formes du dictionnaire oral et graphies suffisamment attestées.
    extra = {word for word, count in frequency.items() if count >= 5 and len(word) > 1}
    extra.update(word for word in sounds if word.isalpha())
    extra.difference_update(w for w, _, _ in analyses)
    raw = "\n".join(sorted(extra)).encode()
    Path("mots-en.bin").write_bytes(struct.pack(">I", len(raw)) + zlib.compress(raw, 9))
    with Path("lexique_uni.tsv").open("w", encoding="utf-8") as out:
        for i, (word, lemma, tag) in enumerate(sorted(analyses)):
            fields = [""] * 20
            fields[0], fields[2], fields[3], fields[4] = str(i), word, lemma, tag
            fields[5] = sounds.get(word, "")
            if fields[5] == "?":
                fields[5] = ""
            if word in countable and tag.startswith("nom "):
                fields[18] = "countable"
            fields[19] = str(min(9, 1 + int(math.log2(frequency[word]) / 2)))
            print(*fields, sep="\t", file=out)


if __name__ == "__main__":
    main()
