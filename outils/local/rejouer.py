# SPDX-License-Identifier: GPL-3.0-or-later
"""Rejoue localement des relevés JSON multilingues sur un seul corpus.

Le CLI vérifie les positions des corrections et calcule les scores. Seuls
les agrégats sont imprimés pour préserver les jeux de contrôle à l'aveugle.
"""

import argparse
from collections import Counter
import json
from pathlib import Path
import re
import subprocess
import tempfile


def replay(cli, corpus, path):
    ids = {line.partition("\t")[0] for line in corpus.read_text(encoding="utf-8").splitlines()
           if line and not line.startswith("#")}
    entries = json.loads(path.read_text(encoding="utf-8"))
    if not isinstance(entries, list):
        raise ValueError(f"{path} doit provenir de bench --out")
    rows = [r for r in entries if r["id"] in ids]
    counts = Counter(r["id"] for r in rows)
    models = {r["engine"] for r in rows}
    if set(counts) != ids or len(set(counts.values())) != 1 or len(models) != 1 or any(r["failure"] for r in rows):
        raise ValueError(f"Relevé incomplet ou hétérogène dans {path}")
    with tempfile.TemporaryDirectory() as work:
        selected = Path(work) / "selection.json"
        selected.write_text(json.dumps(rows, ensure_ascii=False), encoding="utf-8")
        result = subprocess.run([cli, "bench", "--replay", selected, corpus], capture_output=True, text=True, check=True)
    stats = []
    for field in ("Fautes présentes", "Bien corrigées", "Mal/non corrigées", "Fausses alertes"):
        match = re.search(rf"^{field}\s*:\s*(\d+)", result.stdout, re.M)
        if not match:
            raise ValueError(f"Statistique absente du relevé {path}")
        stats.append(int(match[1]))
    print(path.name, models.pop(), next(iter(counts.values())), *stats, sep="\t")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("cli", type=Path)
    parser.add_argument("corpus", type=Path)
    parser.add_argument("releves", type=Path, nargs="+")
    args = parser.parse_args()
    print("relevé\tmoteur\tpassages\tfautes\tjustes\terronees\tfausses_alertes")
    for record in args.releves:
        replay(args.cli, args.corpus, record)
