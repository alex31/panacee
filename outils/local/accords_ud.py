# SPDX-License-Identifier: GPL-3.0-or-later
"""Insère une seule faute de nombre par phrase, sur le verbe le plus éloigné de son sujet."""

import re
from collections import Counter, defaultdict
from pathlib import Path


# Ces valeurs correspondent aux bits de Mode et Analysis::persons de lexicon.h.
MODES = {
    "Ind": {"Pres": 8, "Imp": 16, "Past": 32, "Fut": 64},
    "Sub": {"Pres": 256, "Imp": 512},
    "Cnd": {"Pres": 128},
}
PAIRS = [("is", "are"), ("was", "were"), ("has", "have"), ("does", "do")]


def french_forms():
    forms = defaultdict(set)
    with Path("formes.tsv").open(encoding="utf-8") as source:
        for line in source:
            text, lemma, modes, persons = line.rstrip("\n").split("\t")
            for mask in (8, 16, 32, 64, 128, 256, 512):
                for person, number in ((4, "Sing"), (32, "Plur")):
                    if int(modes) & mask and int(persons) & person:
                        forms[lemma, mask, number].add(text)
    return forms


def opposite(lang, verb, number, forms):
    word = verb[1]
    if lang == "en":
        for singular, plural in PAIRS:
            if word == singular and number == "Sing":
                return plural
            if word == plural and number == "Plur":
                return singular
        # Les bancs PUD et EWT de référence gardent les quatre paires.
        # L'entraînement inclut aussi les verbes ordinaires au présent.
        if forms.get("ordinary") and verb[4] in ("VBZ", "VBP"):
            singular = forms["ordinary"].get(verb[2])
            if singular and word == (singular if number == "Sing" else verb[2]):
                return singular if number == "Plur" else verb[2]
        return None

    feats = verb[5]
    if "Person=3" not in feats or "Number=" + number not in feats:
        return None
    mood = next((x for x in ("Cnd", "Sub", "Ind") if "Mood=" + x in feats), "")
    tense = next((x for x in ("Pres", "Imp", "Fut", "Past") if "Tense=" + x in feats), "")
    mask = MODES.get(mood, {}).get(tense)
    if not mask or word not in forms[verb[2], mask, number]:
        return None
    options = forms[verb[2], mask, "Plur" if number == "Sing" else "Sing"]
    return next(iter(options)) if len(options) == 1 and word not in options else None


def locate(lines, text):
    """Alignement exact des mots de surface. On laisse les contractions intactes."""
    pos = skip = 0
    bounds = {}
    for row in lines:
        if "." in row[0]:
            continue
        i = int(row[0].split("-")[0])
        if i <= skip:
            continue
        while pos < len(text) and text[pos].isspace():
            pos += 1
        if not text.startswith(row[1], pos):
            return {}
        if "-" in row[0]:
            skip = int(row[0].split("-")[1])
        else:
            bounds[i] = pos
        pos += len(row[1])
    return bounds if not text[pos:].strip() else {}


def candidates(lang, rows, offsets, forms):
    for verb in rows:
        if verb[3] not in ("VERB", "AUX") or "VerbForm=Fin" not in verb[5] or not verb[1].islower():
            continue
        vid = int(verb[0])
        if vid not in offsets:
            continue
        # En UD, la copule et l'auxiliaire partagent le sujet du prédicat.
        head = verb[6] if verb[7].split(":")[0] in ("cop", "aux") else verb[0]
        subjects = [x for x in rows if x[6] == head and x[7].split(":")[0] == "nsubj"]
        if len(subjects) != 1:
            continue
        sub = subjects[0]
        sid = int(sub[0])
        if sid >= vid or sid not in offsets or sub[3] not in ("NOUN", "PROPN", "PRON"):
            continue
        if any(x[6] == sub[0] and x[7] in ("conj", "cc") for x in rows):
            continue
        if any(f in sub[5] for f in ("Person=1", "Person=2", "PronType=Rel")):
            continue
        number = next((n for n in ("Sing", "Plur") if "Number=" + n in sub[5]), None)
        if number is None:
            continue
        wrong = opposite(lang, verb, number, forms)
        if wrong:
            yield vid - sid - 1, offsets[vid], verb[1], wrong


def build(lang, corpus, forms):
    stats = Counter()
    data = Path(f"{lang}_{corpus}-ud-test.conllu").read_text(encoding="utf-8")
    with (
        Path(f"{corpus}_{lang}.tsv").open("w", encoding="utf-8") as originals,
        Path(f"validation_{corpus}_{lang}.tsv").open("w", encoding="utf-8") as out,
    ):
        for i, sentence in enumerate(data.strip().split("\n\n"), 1):
            text = re.search(r"^# text = (.+)$", sentence, re.M)[1]
            if any(k in text for k in ("{", "}", "\t")):
                stats["hors format"] += 1
                continue
            print(f"{corpus}-{lang}-{i}", "original", text, sep="\t", file=originals)
            lines = [line.split("\t") for line in sentence.splitlines() if not line.startswith("#")]
            offsets = locate(lines, text)
            if not offsets:
                stats["non alignée"] += 1
                continue
            rows = [line for line in lines if line[0].isdigit()]
            choice = max(candidates(lang, rows, offsets, forms), default=None)
            if not choice:
                continue
            gap, start, word, wrong = choice
            group = "0" if gap == 0 else "1-4" if gap <= 4 else "5+"
            stats[group] += 1
            marked = text[:start] + "{" + wrong + "=>" + word + "}" + text[start + len(word):]
            print(f"accord-{lang}-{i}", group, marked, sep="\t", file=out)
    print(lang, corpus, stats)


if __name__ == "__main__":
    forms = french_forms()
    for lang, corpus in [("fr", "pud"), ("en", "pud"), ("en", "ewt"), ("fr", "gsd"), ("fr", "sequoia")]:
        build(lang, corpus, forms)
