# SPDX-License-Identifier: GPL-3.0-or-later
"""Produit un rapport agrégé, sans exposer les phrases de contrôle."""

import csv
from decimal import Decimal, ROUND_HALF_UP
from pathlib import Path
import sys


def read(name):
    result = {}
    with Path(name).open(encoding="utf-8") as f:
        for record in csv.DictReader(f, delimiter="\t"):
            key = record.pop("jeu"), record.pop("famille")
            if key in result:
                raise ValueError(f"Clé en double — {key}")
            row = {k: int(v) for k, v in record.items()}
            if row["justes"] + row["erronees"] + row["manquees"] != row["fautes"]:
                raise ValueError(f"Score incohérent — {key}")
            result[key] = row
    return result


FR = ["pud_fr", "gsd_fr", "sequoia_fr"]
EN = ["pud_en", "ewt_en"]
NAMES = {"pud_fr": "PUD FR", "gsd_fr": "GSD FR", "sequoia_fr": "Sequoia FR", "pud_en": "PUD EN", "ewt_en": "EWT EN"}


def total(data, names, family="TOTAL"):
    rows = [data[name, family] for name in names]
    return {field: sum(row[field] for row in rows) for field in rows[0] if not field.endswith("_us")}


def pct(row):
    rate = Decimal(100 * row["justes"]) / row["fautes"]
    return f"{rate.quantize(Decimal('0.1'), rounding=ROUND_HALF_UP)} %".replace(".", ",")


def ms(value):
    return f"{value / 1000:.2f}".replace(".", ",")


def compare(a, b, field):
    return f"{a[field]} → {b[field]}"


def show(before, after):
    if before.keys() != after.keys():
        raise ValueError("Jeux différents")
    for key in before:
        if any(before[key][k] != after[key][k] for k in ("phrases", "fautes", "temoins")):
            raise ValueError(f"Effectifs différents — {key}")

    def table(groups):
        print("| Jeu | Fautes | Corrigées avant | Corrigées après | Taux avant | Taux après | Mal corrigées | Autres modifications |")
        print("|---|---:|---:|---:|---:|---:|---:|---:|")
        for title, names, band in groups:
            a, b = [total(data, names, band) for data in (before, after)]
            print(f"| {title} | {a['fautes']} | {a['justes']} | {b['justes']} | {pct(a)} | {pct(b)} "
                  f"| {compare(a, b, 'erronees')} | {compare(a, b, 'autres_modifications')} |")
        print()

    print("# Correction locale avant et après\n")
    print("Référence `eb60ee7`. Les deux mesures utilisent le fournisseur local avec Grammalecte installé. "
          "Les flèches vont de la référence à la nouvelle version. Le taux indique la proportion des fautes attendues "
          "dont le remplacement est exact. Une mauvaise correction touche une faute sans la réparer. Les autres modifications "
          "sont situées hors des fautes attendues et comptent comme fausses alertes sur les jeux annotés.\n")
    print("## Corpus existants et jeux construits\n")
    table([(label, [key], "TOTAL") for key, label in [
        ("controle_fr", "Contrôle FR"), ("corpus_fr", "Corpus FR"), ("corpus_en", "Corpus EN"),
        ("complexes_fr", "Phrases complexes FR"), ("complexes_en", "Phrases complexes EN"),
        ("decoupage", "Découpage et mélange des langues"), ("patrons_fr", "Patrons FR"), ("patrons_en", "Patrons EN"),
    ]])
    print("Les trois premières lignes utilisent les corpus préexistants. Les autres jeux ont servi à la mise au point. "
          "Les patrons font varier le nombre, le nom et le verbe dans des structures répétées. "
          "Ces résultats illustrent la couverture des constructions visées, sans prédire les performances sur un texte libre.\n")

    print("## Accords dans les phrases publiques modifiées\n")
    print("Une seule faute est ajoutée dans chaque phrase retenue. La mesure porte sur le verbe admissible le plus éloigné "
          "de son sujet. En anglais, cet essai porte sur is/are, was/were, has/have et does/do. "
          "Les sélections des deux langues diffèrent. On compare chaque ligne dans le temps.\n")
    table([(NAMES[k], ["validation_" + k], "TOTAL") for k in FR + EN])
    print("### Par distance entre la tête du sujet et le verbe\n")
    print("Les unités sont les mots syntaxiques Universal Dependencies, ponctuation comprise. Les totaux sont pondérés par "
          "le nombre de cas de chaque corpus. Les textes parallèles PUD sont comptés dans leur langue respective.\n")
    table([(f"{lang} · {label}", ["validation_" + k for k in keys], band)
           for lang, keys in [("FR", FR), ("EN", EN)]
           for band, label in [("0", "adjacents"), ("1-4", "1 à 4 unités"), ("5+", "5 unités ou plus"), ("TOTAL", "ensemble")]])

    print("## Contrôle sur les originaux non modifiés\n")
    print("Les corpus publics peuvent contenir des erreurs. Les changements proposés sur ces originaux ne sont donc pas "
          "tous des faux positifs. Les signalements sans remplacement sont comptés à part.\n")
    print("| Jeu | Phrases | Changements | Signalements sans remplacement | Phrases avec alerte |")
    print("|---|---:|---:|---:|---:|")
    for k in FR + EN:
        a, b = before[k, "TOTAL"], after[k, "TOTAL"]
        print(f"| {NAMES[k]} | {a['phrases']} | {compare(a, b, 'autres_modifications')} | "
              f"{compare(a, b, 'sans_remplacement')} | {compare(a, b, 'temoins_signales')} |")

    print("\n## Durée par phrase en millisecondes\n")
    print("Deux appels de chauffe précèdent les mesures. Les appels sont séquentiels, le temps écoulé inclut Grammalecte "
          "quand il intervient. L’ancienne version écartait les passages identifiés comme anglais. "
          "Ses durées en anglais correspondent souvent à cette seule détection.\n")
    print("| Jeu | Médiane avant | Médiane après | 95ᵉ percentile avant | 95ᵉ percentile après |")
    print("|---|---:|---:|---:|---:|")
    for k in ["controle_fr", "complexes_fr", "complexes_en"] + FR + EN:
        a, b = before[k, "TOTAL"], after[k, "TOTAL"]
        print(f"| {NAMES.get(k, k)} | {ms(a['mediane_us'])} | {ms(b['mediane_us'])} | {ms(a['p95_us'])} | {ms(b['p95_us'])} |")


if __name__ == "__main__":
    show(read(sys.argv[1]), read(sys.argv[2]))
