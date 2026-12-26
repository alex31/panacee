# SPDX-License-Identifier: GPL-3.0-or-later
"""Estime l'utilité des suggestions de Grammalecte sur les lots UD de développement.

Chaque phrase est relue intacte puis avec une faute artificielle. On relève
les suggestions par type, par règle et par distance syntaxique. Les textes et
les propositions restent dans le dossier de fabrication.
"""

from collections import Counter
import json
from pathlib import Path
import re
import sys

from accords_ud import candidates, french_forms, locate

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import fiabilite_grammalecte as gl


def variants():
    forms = french_forms()
    for corpus in ("gsd", "sequoia"):
        data = Path(f"fr_{corpus}-ud-dev.conllu").read_text(encoding="utf-8")
        for sentence in data.strip().split("\n\n"):
            text = re.search(r"^# text = (.+)$", sentence, re.M)[1]
            if any(ord(c) > 0xffff for c in text):
                continue
            lines = [line.split("\t") for line in sentence.splitlines() if not line.startswith("#")]
            offsets = locate(lines, text)
            if not offsets:
                continue
            rows = [line for line in lines if line[0].isdigit()]
            yield text, None
            choice = max(candidates("fr", rows, offsets, forms), default=None)
            if choice:
                gap, start, good, bad = choice
                yield text[:start] + bad + text[start + len(good):], (start, good, bad)
            # Une seconde paire met à l'épreuve le groupe nominal ou le participe.
            for row in rows:
                word = row[1]
                if int(row[0]) not in offsets or len(word) < 4 or not word.islower():
                    continue
                if row[3] == 'ADJ' and row[7] == "amod" and word.endswith("es") and "Number=Plur" in row[5]:
                    wrong = word[:-1]
                elif row[3] == 'VERB' and "VerbForm=Part" in row[5] and word.endswith("ées"):
                    wrong = word[:-2]
                elif row[3] == 'VERB' and "VerbForm=Inf" in row[5] and word.endswith("er"):
                    wrong = word[:-2] + 'é'
                else:
                    continue
                start = offsets[int(row[0])]
                yield text[:start] + wrong + text[start + len(word):], (start, word, wrong)
                break


def collect():
    gl.prepare(None)
    counts = Counter()
    with Path("alertes.jsonl").open("w", encoding="utf-8") as out:
        for text, fault in variants():
            counts["fautives" if fault else "témoins"] += 1
            for alert in gl.gc.getParagraphErrors(text)[0]:
                if not alert['aSuggestions']:
                    continue
                pos = alert["nStart"]
                size = alert["nEnd"] - pos
                ok = ""
                if fault:
                    start, good, bad = fault
                    if not pos <= start < pos + size:
                        continue
                    ok = text[pos:start] + good + text[start + len(bad):pos + size]
                forms = [s.replace("’", "'") for s in alert["aSuggestions"]]
                entry = dict(texte=text, type=alert["sType"], regle=alert["sRuleId"].partition("__b")[0],
                             propositions=[[pos, size, s] for s in forms], bon=ok.replace("’", "'"))
                print(json.dumps(entry, ensure_ascii=False), file=out)
    print(dict(counts))


def thresholds():
    counts = Counter()
    hits = Counter()
    with Path("alertes.jsonl").open(encoding="utf-8") as alerts, Path("avis.jsonl").open(encoding="utf-8") as opinions:
        for record, scores in zip(alerts, opinions, strict=True):
            entry = json.loads(record)
            if entry["type"] not in {"conj", "gn", "infi", "ppas", "conf"}:
                continue
            vote = json.loads(scores)
            best = max(range(len(vote["avis"])), key=vote["avis"].__getitem__)
            gap = vote["distances"][best]
            band = "?" if gap < 0 else "0-1" if gap < 2 else "2-4" if gap < 5 else "5+"
            good = entry["bon"] == entry["propositions"][best][2]
            for rule, distance in [("*", "*"), ("*", band), (entry["regle"], band)]:
                key = (entry["type"], rule, distance)
                counts[key] += 1
                hits[key] += int(good)
    with Path("fiabilite.tsv").open("w", encoding="utf-8") as f:
        print(f"# Grammalecte {gl.gc.gce.version} · UD r2.16 · type, règle, distance, bonnes, autres, seuil", file=f)
        for key, n in sorted(counts.items()):
            # Repli sur la famille si le groupe est petit. Le seuil par défaut
            # 0,10 représente soixante observations fictives, dont six erreurs.
            if n < 15:
                continue
            bad = n - hits[key]
            threshold = min(0.65, max(0.02, (bad + 6) / (n + 60)))
            print(*key, hits[key], bad, f"{threshold:.3f}", sep="\t", file=f)


if __name__ == "__main__":
    if sys.argv[1:] == ["seuils"]:
        gl.prepare(None)
        thresholds()
    else:
        collect()
