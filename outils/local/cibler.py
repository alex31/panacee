# SPDX-License-Identifier: GPL-3.0-or-later
"""Ajoute des fautes d'accord aux seuls lots d'entraînement UD.

On conserve les étiquettes et les dépendances de la phrase correcte pour que
l'analyseur apprenne le rattachement malgré la faute. Une variante au maximum
par phrase. On privilégie la présence d'un autre nom de nombre opposé.
"""

import math
import re
from collections import Counter, defaultdict
from pathlib import Path

from accords_ud import candidates, french_forms, locate

CORPORA = {"fr": ["gsd", "sequoia", "parisstories", "rhapsodie"], "en": ["ewt"]}


def verbs():
    by_lemma = defaultdict(set)
    with Path("unimorph_eng").open(encoding="utf-8") as source:
        for record in source:
            lemma, form, tag = record.rstrip("\n").split("\t")
            if tag == "V;PRS;3;SG" and form.isalpha() and form.islower():
                by_lemma[lemma].add(form)
    return {k: next(iter(v)) for k, v in by_lemma.items() if len(v) == 1 and k not in v}


def trigrams(text, counts):
    for word in re.findall(r"[a-z]{2,}", text.lower()):
        codes = [0] + [ord(c) - 96 for c in word] + [0]
        for x, y, z in zip(codes, codes[1:], codes[2:]):
            counts[(x * 27 + y) * 27 + z] += 1


def write_language_model(fr, en):
    # Logarithme du rapport des fréquences, lissage additif et quantification.
    n = 27 ** 3
    scale = (sum(fr.values()) + n) / (sum(en.values()) + n)
    weights = bytearray()
    for i in range(n):
        score = math.log(scale * (en[i] + 1) / (fr[i] + 1))
        weights.append(max(-96, min(96, round(score * 24))) + 128)
    Path("langues.bin").write_bytes(weights)


def augment(lang, forms):
    counts = Counter()
    kinds = Counter()
    with Path(f"{lang}-accords.conllu").open("w", encoding="utf-8") as out:
        for corpus in CORPORA[lang]:
            data = Path(f"{lang}_{corpus}-ud-train.conllu").read_text(encoding="utf-8")
            for number, sentence in enumerate(data.strip().split("\n\n")):
                match = re.search(r"^# text = (.+)$", sentence, re.M)
                if not match:
                    continue
                text = match[1]
                trigrams(text, counts)
                lines = [line.split("\t") for line in sentence.splitlines() if not line.startswith("#")]
                offsets = locate(lines, text)
                if not offsets:
                    continue
                rows = [line for line in lines if line[0].isdigit()]
                options = []
                for gap, start, word, wrong in candidates(lang, rows, offsets, forms):
                    vi = next(k for k, v in offsets.items() if v == start)
                    subject = rows[vi - gap - 2]
                    opposite = "Number=Plur" if "Number=Sing" in subject[5] else "Number=Sing"
                    attraction = any(r[3] in ("NOUN", "PROPN", "PRON") and opposite in r[5]
                                     for r in rows[vi - gap - 1:vi - 1])
                    if attraction or gap >= 2 or number % 5 == 0:
                        options.append((attraction, gap, vi, wrong))
                if not options:
                    continue
                attraction, gap, vi, wrong = max(options)
                kinds["attraction" if attraction else "éloigné" if gap >= 2 else "proche"] += 1
                rows[vi - 1][1] = wrong
                for row in lines:
                    print(*row, sep="\t", file=out)
                print(file=out)
    print(lang, dict(kinds))
    return counts


if __name__ == "__main__":
    fr = augment("fr", french_forms())
    en = augment("en", {"ordinary": verbs()})
    write_language_model(fr, en)
