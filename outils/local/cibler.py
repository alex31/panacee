# SPDX-License-Identifier: GPL-3.0-or-later
"""Ajoute des fautes d'accord aux seuls lots d'entraînement UD.

On conserve les étiquettes et les dépendances de la phrase correcte pour que
l'analyseur apprenne le rattachement malgré la faute. On privilégie la présence d'un autre nom de nombre opposé et on enrichit
les exemples en substituant des groupes nominaux entiers du même lot.
"""

from random import Random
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


def training_trees(lang):
    for corpus in CORPORA[lang]:
        data = Path(f"{lang}_{corpus}-ud-train.conllu").read_text(encoding="utf-8")
        for sentence in data.strip().split("\n\n"):
            lines = [line.split("\t") for line in sentence.splitlines() if not line.startswith("#")]
            if lang == "fr" and any("-" in r[0] for r in lines):
                continue  # ne pas couper « du », « aux » ou déplacer une moitié du mot
            yield [r for r in lines if r[0].isdigit()]


def nominal_groups(lang):
    """GN continus authentiques avec un nom intercalé du nombre opposé."""
    groups = defaultdict(list)
    for rows in training_trees(lang):
        children = defaultdict(list)
        for i, row in enumerate(rows):
            children[row[6]].append(i)
        for i, row in enumerate(rows):
            if row[3] not in ("NOUN", "PROPN") or not children[row[0]]:
                continue
            number = next((n for n in ("Sing", "Plur") if f"Number={n}" in row[5]), None)
            if not number or any(rows[j][7] in ("conj", "cc") for j in children[row[0]]):
                continue
            ids = [i]
            for j in ids:
                ids.extend(k for k in children[rows[j][0]] if j != i or rows[k][7] not in ("case", "punct", "cc"))
            if not 3 <= len(ids) <= 16 or max(ids) - min(ids) + 1 != len(ids):
                continue
            opposite = "Number=Plur" if number == "Sing" else "Number=Sing"
            if not any(j > i and rows[j][3] in ("NOUN", "PROPN") and opposite in rows[j][5] for j in ids):
                continue
            if any(rows[j][3] in ("X", "SYM") for j in ids):
                continue
            groups[number].append((i - min(ids), rows[min(ids):max(ids) + 1]))
    return groups


def graft(rows, sid, group):
    """Substitue un GN de même nombre à un sujet simple, en renumérotant les arcs."""
    offset, words = group
    result = []
    for i, row in enumerate(rows, 1):
        parent = int(row[6])
        if i != sid:
            item = row.copy()
            item[6] = str(parent + (len(words) - 1 if parent > sid else 0))
            result.append(item)
        else:
            for j, word in enumerate(words):
                item = word.copy()
                if j == offset:
                    item[6:8] = [str(parent + len(words) - 1), row[7]]
                else:
                    item[6] = str(int(word[6]) - int(words[0][0]) + sid)
                if j == 0 and sid == 1:
                    item[1] = item[1][:1].upper() + item[1][1:]
                result.append(item)
    for i, item in enumerate(result, 1):
        item[0], item[8] = str(i), "_"
    return result


def add_attractions(lang, forms, out):
    # Le verbe fautif ne doit pas servir d'indice pour choisir la tête du GN.
    # Alterner les deux nombres à l'écrit, sur des phrases jamais tirées du test.
    groups = nominal_groups(lang)
    randomizer = Random(378)
    total = 0
    for rows in training_trees(lang):
        offsets = {i: i for i in range(1, len(rows) + 1)}
        for gap, vi, word, wrong in candidates(lang, rows, offsets, forms):
            sid = vi - gap - 1
            sub = rows[sid - 1]
            if gap > 2 or any(row[6] == str(sid) for row in rows) or int(sub[6]) < vi:
                continue
            if sub[3] == "PRON" and sub[1].lower() not in ("he", "she", "it", "they", "il", "elle", "ils", "elles"):
                continue
            number = "Sing" if "Number=Sing" in sub[5] else "Plur"
            if not groups[number]:
                continue
            group = randomizer.choice(groups[number])
            rows[vi - 1][1] = wrong if total % 3 else word
            for row in graft(rows, sid, group):
                print(*row, sep="\t", file=out)
            print(file=out)
            total += 1
            break
    return total


def augment(lang, forms):
    counts = Counter()
    kinds = Counter()
    pairs = []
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
                if lang == "fr" and (attraction or gap >= 3):
                    start = offsets[vi]
                    end = start + len(rows[vi - 1][1])
                    if "\t" not in text:
                        pairs.append(text + "\t" + text[:start] + wrong + text[end:])
                rows[vi - 1][1] = wrong
                for row in lines:
                    print(*row, sep="\t", file=out)
                print(file=out)
        kinds["GN substitué"] = add_attractions(lang, forms, out)
    if pairs:
        Path("attractions-fr.tsv").write_text("\n".join(pairs) + "\n", encoding="utf-8")
    print(lang, dict(kinds))
    return counts


if __name__ == "__main__":
    fr = augment("fr", french_forms())
    en = augment("en", {"ordinary": verbs()})
    write_language_model(fr, en)
