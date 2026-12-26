# SPDX-License-Identifier: GPL-3.0-or-later
"""Construit des paires (original, faute injectée) avant tout appel à un correcteur.

Les variantes viennent des annotations UD et de transformations graphiques,
sans consulter le lexique ou les propositions des correcteurs mis à l'épreuve.
Les textes restent dans le dossier de mesure.
"""

import argparse
import bz2
from collections import Counter
import gzip
import hashlib
from pathlib import Path
import re
import unicodedata

from accords_ud import locate


SOURCES = {
    "fr": ["fr_fqb-ud-test", "fr_partut-ud-train", "fr_partut-ud-dev", "fr_partut-ud-test"],
    "en": ["en_gum-ud-test"],
}
FAMILIES = ("accord_5+", "accord_0-4", "nominal", "verbal", "confusion", "frappe")
PER_FAMILY = 80
WINDOW = 8
WORDS = re.compile(r"[^\W_]+")
SVA = {
    "fr": [("est", "sont"), ("a", "ont"), ("va", "vont"), ("fait", "font"), ("peut", "peuvent"),
           ("doit", "doivent"), ("vient", "viennent"), ("dit", "disent"), ("veut", "veulent"),
           ("prend", "prennent"), ("sait", "savent"), ("voit", "voient"), ("met", "mettent")],
    "en": [("is", "are"), ("was", "were"), ("has", "have"), ("does", "do")],
}
CONFUSIONS = {
    "fr": {"et": "est", "est": "et", "à": "a", "a": "à", "on": "ont", "ont": "on", "son": "sont",
           "sont": "son", "sa": "ça", "ou": "où", "où": "ou", "mais": "mes", "ses": "c'est", "se": "ce"},
    "en": {"their": "there", "there": "their", "your": "you're", "its": "it's", "whether": "weather",
           "than": "then", "then": "than", "too": "to", "affect": "effect", "effect": "affect",
           "whose": "who's", "past": "passed", "lose": "loose", "except": "accept", "advice": "advise"},
}


def order(key):
    return hashlib.sha256(("panacee-duel-1|" + key).encode()).digest()


def words(text):
    return WORDS.findall(unicodedata.normalize("NFKC", text).casefold())


def windows(tokens):
    return zip(*(tokens[j:] for j in range(WINDOW)))


def previous(folder, lang):
    """Inclure les corpus complets, même leurs lignes effectivement écartées à l'apprentissage."""
    source = "fra" if lang == "fr" else "eng"
    with bz2.open(folder / f"tatoeba-{source}.bz2", "rt", encoding="utf-8") as f:
        for line in f:
            yield line.split("\t")[2]
    with gzip.open(folder / f"europarl-{lang}.gz", "rt", encoding="utf-8") as f:
        for line in f:
            yield line.partition("\t")[0]
    files = [line.split()[1] for line in Path(__file__).with_name("sources.sha256").read_text().splitlines()]
    names = [name for name in files if name.startswith(lang + "_") and name.endswith(".conllu")]
    for name in (folder / f"{lang}-accords.conllu", *(folder / name for name in names)):
        with name.open(encoding="utf-8") as f:
            block = []
            for line in f:
                if line.startswith("# text = "):
                    yield line[9:]
                if line.partition("\t")[0].isdigit():
                    block.append(line.split("\t")[1])
                if not line.strip() and block:
                    yield " ".join(block)
                    block.clear()
    # Les jeux de mise au point et de contrôle ne contribuent que par
    # comparaison de chaînes normalisées, sans en afficher le contenu.
    for path in (Path(__file__).resolve().parents[2] / "bench").glob(f"*_{lang}.tsv"):
        for line in path.read_text(encoding="utf-8").splitlines():
            if line and not line.startswith("#"):
                text = line.split("\t", 2)[-1]
                yield re.sub(r"{([^{}]*)=>[^{}]*}", r"\1", text)
                yield re.sub(r"{[^{}]*=>([^{}|]+)[^{}]*}", r"\1", text)


def number(row):
    return next((v for v in ("Sing", "Plur") if f"Number={v}" in row[5]), None)


def plural_en(base):
    if base.endswith("y") and len(base) >= 2 and base[-2] not in "aeiou":
        return base[:-1] + "ies"
    return base + ("es" if base.endswith(("s", "x", "z", "ch", "sh", "o")) else "s")


def wrong_verb(lang, v, num):
    w, base = v[1], v[2]
    if not w.islower() or not w.isalpha() or not base.isalpha():
        return None
    if lang == "fr" and ("Person=3" not in v[5] or number(v) != num):
        return None
    singular = num == "Sing"
    for one, many in SVA[lang]:
        if w == (one if singular else many):
            return many if singular else one
    if "Mood=Ind" not in v[5]:
        return None
    if lang == "en" and "Tense=Pres" in v[5] and base not in ("be", "have", "do") and v[3] == "VERB":
        one = plural_en(base)
        if w == (one if singular else base):
            return base if singular else one
    if lang == "fr":
        for tag, one, many in [("Imp", "ait", "aient"), ("Fut", "ra", "ront"), ("Pres", "e", "ent")]:
            source, target = (one, many) if singular else (many, one)
            if f"Tense={tag}" in v[5] and w.endswith(source) and (tag != "Pres" or base.endswith("er")):
                return w[:-len(source)] + target
    return None


def alternatives(lang, rows, offsets, key):
    children = {}
    for r in rows:
        children.setdefault(r[6], []).append(r)
    for r in rows:
        idx, w, base, tag, _, feats, head, role = r[:8]
        vid = int(idx)
        if vid not in offsets or not w.islower() or not w.isalpha() or "Typo=Yes" in feats:
            continue
        if tag in ("AUX", "VERB") and "VerbForm=Fin" in feats:
            owner = head if role.split(":")[0] in ("cop", "aux") else idx
            subjects = [d for d in children.get(owner, []) if d[7].split(":")[0] == "nsubj"]
            if len(subjects) == 1:
                sub = subjects[0]
                gap = vid - int(sub[0]) - 1
                if (gap >= 0 and sub[3] in ("NOUN", "PROPN", "PRON") and number(sub)
                        and not any(x in sub[5] for x in ("Person=1", "Person=2", "PronType=Rel"))
                        and not any(d[7] in ("conj", "cc") for d in children.get(sub[0], []))):
                    alt = wrong_verb(lang, r, number(sub))
                    if alt:
                        yield "accord_5+" if gap >= 5 else "accord_0-4", vid, alt, gap
        if tag == "NOUN" and len(w) >= 4 and number(r) and base.isalpha():
            det = [d for d in children.get(idx, []) if d[7] == "det" and int(d[0]) < vid]
            if lang == "fr" and len(det) == 1 and number(det[0]) == number(r) and not base.endswith(("al", "s", "x", "z", "eau", "eu", "au")):
                one, many = base, base + "s"
            elif lang == "en" and len(det) == 1 and det[0][1].lower() in ("a", "an", "each", "these", "those", "many", "several"):
                one, many = base, plural_en(base)
            else:
                one = many = ""
            if w == (one if number(r) == "Sing" else many):
                yield "nominal", vid, (many if w == one else one), None
        if lang == "fr" and tag == "VERB" and base.endswith("er") and "VerbForm=Part" in feats:
            if w.endswith(("é", "ée", "és", "ées")) and any(d[7].startswith("aux") for d in children.get(idx, [])):
                yield "verbal", vid, base, None
        if lang == "en" and tag == "VERB" and w == base and any(
                d[7] == "aux" and d[2] in ("do", "will", "can", "may", "might", "must", "should", "would", "could")
                for d in children.get(idx, [])):
            yield "verbal", vid, {"be": "is", "have": "has", "do": "does"}.get(w, plural_en(w)), None
        if w in CONFUSIONS[lang] and tag not in ("PROPN", "NOUN", "X") and not (lang == "fr" and w == "a" and tag not in ("AUX", "VERB")):
            yield "confusion", vid, CONFUSIONS[lang][w], None
        if tag in ("NOUN", "ADJ", "ADV", "VERB") and len(w) >= 7:
            spots = [i for i in range(1, len(w) - 2) if w[i] != w[i + 1]]
            if spots:
                j = spots[int.from_bytes(order(key + idx)[:4], "big") % len(spots)]
                yield "frappe", vid, w[:j] + w[j + 1] + w[j] + w[j + 2:], None


def pool(folder, lang, confirmation):
    proposals, seen = {}, set()
    raw = ["en_gum-ud-dev"] if confirmation and lang == "en" else SOURCES[lang]
    for source in raw:
        data = (folder / (source + ".conllu")).read_text(encoding="utf-8")
        for record in data.strip().split("\n\n"):
            text = re.search(r"^# text = (.+)$", record, re.M)[1]
            key = re.search(r"^# sent_id = (.+)$", record, re.M)[1]
            canonical = tuple(words(text))
            if (not WINDOW <= len(canonical) <= 45 or canonical in seen or text != text.strip()
                    or any(c in text for c in "{}\t") or "http" in text or "@" in text):
                continue
            seen.add(canonical)
            lines = [line.split("\t") for line in record.splitlines() if not line.startswith("#")]
            bounds = locate(lines, text)
            rows = [r for r in lines if r[0].isdigit()]
            if not bounds or any("Typo=Yes" in r[5] for r in rows):
                continue
            for family, i, bad, gap in alternatives(lang, rows, bounds, key):
                pos, good = bounds[i], rows[i - 1][1]
                if not bad or bad == good:
                    continue
                assert text[pos:pos + len(good)] == good
                marked = text[:pos] + "{" + bad + "=>" + good + "}" + text[pos + len(good):]
                proposals.setdefault(key, {}).setdefault(family, []).append((text, marked, gap))
    return proposals


def build(folder, sources, lang, confirmation):
    options = pool(folder, lang, confirmation)
    # Rejeter une phrase si une suite de huit mots apparaît dans les sources
    # antérieures, ponctuation, espaces et casse normalisés.
    candidates = set()
    for choices in options.values():
        text = next(iter(choices.values()))[0][0]
        candidates.update(windows(words(text)))
    duplicates = set()
    for text in previous(sources, lang):
        if len(text) > 2 * WINDOW:
            duplicates.update(window for window in windows(words(text)) if window in candidates)
    excluded = set()
    if confirmation:
        # Deuxième mesure sur d'autres documents anglais et sur le reste
        # du vivier français. Écarter aussi les phrases proches du premier lot.
        for line in (folder / f"{lang}-temoins.tsv").read_text(encoding="utf-8").splitlines():
            key, _, text = line.split("\t", 2)
            if key in options:
                excluded.add(key)
            duplicates.update(windows(words(text)))
        folder = folder / "confirmation"
        folder.mkdir(exist_ok=True)
    for key, choices in options.items():
        text = next(iter(choices.values()))[0][0]
        if any(window in duplicates for window in windows(words(text))):
            excluded.add(key)
    print(lang, len(options), "phrases admissibles,", len(excluded), "écartées pour recouvrement", flush=True)
    records, used = [], set(excluded)
    for family in FAMILIES:
        eligible = [key for key, choices in options.items() if family in choices and key not in used]
        for key in sorted(eligible, key=lambda k: order(family + k))[:PER_FAMILY]:
            original, marked, _ = min(options[key][family], key=lambda v: (-(v[2] or 0), order(v[1])))
            records.append((key, family, original, marked))
            used.add(key)
    assert len(records) == len(set(r[2] for r in records))
    print(lang, dict(Counter(r[1] for r in records)), flush=True)
    for version, idx in [("fautes", 3), ("temoins", 2)]:
        path = folder / f"{lang}-{version}.tsv"
        with path.open("w", encoding="utf-8") as out:
            for record in sorted(records, key=lambda r: order(r[0])):
                print(record[0], record[1], record[idx], sep="\t", file=out)
        print(hashlib.sha256(path.read_bytes()).hexdigest(), path.name, flush=True)


if __name__ == "__main__":
    cli = argparse.ArgumentParser(description=__doc__)
    cli.add_argument("sources", type=Path, help="Dossier déjà utilisé pour entraîner les modèles")
    cli.add_argument("dossier", type=Path, help="Corpus UD réservés à l'évaluation")
    cli.add_argument("--confirmation", action="store_true", help="Constituer un second échantillon disjoint du premier")
    args = cli.parse_args()
    for lang in SOURCES:
        build(args.dossier, args.sources, lang, args.confirmation)
