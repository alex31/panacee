# SPDX-License-Identifier: GPL-3.0-or-later
"""Récupère uniquement les données publiques manquantes et vérifie leur version."""

import argparse
import hashlib
from pathlib import Path
import tempfile
from urllib.request import urlopen
import shutil

UD = {
    "fr_gsd": "French-GSD", "fr_sequoia": "French-Sequoia", "fr_parisstories": "French-ParisStories",
    "fr_rhapsodie": "French-Rhapsodie", "fr_pud": "French-PUD", "en_pud": "English-PUD", "en_ewt": "English-EWT",
}


def url(name):
    if name == "unimorph_eng":
        return "https://raw.githubusercontent.com/unimorph/eng/master/eng"
    treebank = UD[name.partition("-ud-")[0]]
    return f"https://raw.githubusercontent.com/UniversalDependencies/UD_{treebank}/r2.16/{name}"


def verify(path, expected):
    digest = hashlib.sha256()
    with path.open("rb") as f:
        for chunk in iter(lambda: f.read(1024 * 1024), b""):
            digest.update(chunk)
    if digest.hexdigest() != expected:
        raise ValueError(f"Version inattendue de {path}. Vérifier la révision et sources.sha256.")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("lot", choices=["entrainement", "test"])
    parser.add_argument("--hors-ligne", action="store_true")
    args = parser.parse_args()
    for line in Path(__file__).with_name("sources.sha256").read_text().splitlines():
        digest, name = line.split()
        if ("-test." in name) != (args.lot == "test"):
            continue
        path = Path(name)
        if path.exists():
            verify(path, digest)
        else:
            if args.hors_ligne:
                raise FileNotFoundError(f"Fichier absent en mode hors ligne — {name}")
            print(f"Téléchargement de {name}", flush=True)
            with tempfile.TemporaryDirectory(dir=".") as tmp:
                partial = Path(tmp) / name
                with urlopen(url(name), timeout=120) as source, partial.open("wb") as target:
                    shutil.copyfileobj(source, target)
                verify(partial, digest)
                partial.rename(path)


if __name__ == "__main__":
    main()
