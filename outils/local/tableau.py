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


def show(before, after, provider=None):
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

    if provider:
        print(f"## {provider}\n")
    else:
        print("# Correction locale avant et après\n")
    print("### Corpus existants et jeux construits\n")
    table([(label, [key], "TOTAL") for key, label in [
        ("controle_fr", "Contrôle FR"), ("corpus_fr", "Corpus FR"), ("corpus_en", "Corpus EN"),
        ("mise_au_point_fr", "Mise au point FR"),
        ("complexes_fr", "Phrases complexes FR"), ("complexes_en", "Phrases complexes EN"),
        ("syntaxe_fr", "Nouveaux cas FR"), ("syntaxe_en", "Nouveaux cas EN"),
        ("groupes_en", "Groupes nominaux EN"), ("decoupage", "Découpage et mélange des langues"), ("patrons_fr", "Patrons FR"), ("patrons_en", "Patrons EN"),
    ] if (key, "TOTAL") in before])
    print("Les trois premières lignes utilisent les corpus préexistants. Les autres jeux ont servi à la mise au point. "
          "Les patrons font varier le nombre, le nom et le verbe dans des structures répétées. "
          "Ces résultats illustrent la couverture des constructions visées, sans prédire les performances sur un texte libre.\n")

    print("### Accords dans les phrases publiques modifiées\n")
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

    print("### Contrôle sur les originaux non modifiés\n")
    print("Les corpus publics peuvent contenir des erreurs. Les changements proposés sur ces originaux ne sont donc pas "
          "tous des faux positifs. Les signalements sans remplacement sont comptés à part.\n")
    print("| Jeu | Phrases | Changements | Signalements sans remplacement | Phrases avec alerte |")
    print("|---|---:|---:|---:|---:|")
    for k in FR + EN:
        a, b = before[k, "TOTAL"], after[k, "TOTAL"]
        print(f"| {NAMES[k]} | {a['phrases']} | {compare(a, b, 'autres_modifications')} | "
              f"{compare(a, b, 'sans_remplacement')} | {compare(a, b, 'temoins_signales')} |")

    print("\n### Durée par phrase en millisecondes\n")
    print("Deux appels de chauffe précèdent les mesures. Les appels sont séquentiels. Le temps écoulé inclut "
          "Grammalecte quand il intervient. Les durées dépendent de la machine et de sa charge.\n")
    print("| Jeu | Médiane avant | Médiane après | 95ᵉ percentile avant | 95ᵉ percentile après |")
    print("|---|---:|---:|---:|---:|")
    for k in ["controle_fr", "complexes_fr", "complexes_en"] + FR + EN:
        a, b = before[k, "TOTAL"], after[k, "TOTAL"]
        print(f"| {NAMES.get(k, k)} | {ms(a['mediane_us'])} | {ms(b['mediane_us'])} | {ms(a['p95_us'])} | {ms(b['p95_us'])} |")



def report(files):
    own_before, own_after, local_before, local_after = [read(path) for path in files]
    if own_before.keys() != local_before.keys() or own_after.keys() != local_after.keys():
        raise ValueError("Jeux différents selon le moteur")
    if any(row["avis"] for data in (own_before, own_after, local_before, local_after) for row in data.values()):
        raise ValueError("Un moteur a émis un avertissement, vérifier les ressources installées")
    print("# Mesures de la correction locale bilingue\n")
    print("La référence est `33789e3`. Chaque flèche relie le résultat avant les modifications à celui obtenu après. "
          "Les deux modes tournent hors ligne. Le mode `maison` utilise seulement Panacée. Le mode `local` ajoute "
          "Grammalecte 2.1.2 en français. Aucune API d’IA ni aucun avis d’Antidote ne sont utilisés ici.\n")
    print("Le taux est la part de fautes dont la première correction correspond au corrigé. Les remplacements "
          "inadéquats à l’endroit attendu et les autres modifications sont comptés séparément. Sur les corpus "
          "annotés de Panacée, ces dernières comptent comme fausses alertes.\n")
    print("| Jeu | Fautes | Maison avant → après | Local avant → après | Taux local avant → après |")
    print("|---|---:|---:|---:|---:|")
    groups = [
        ("Corpus FR", ["corpus_fr"], "TOTAL"), ("Contrôle FR", ["controle_fr"], "TOTAL"),
        ("Corpus EN", ["corpus_en"], "TOTAL"), ("Mise au point FR", ["mise_au_point_fr"], "TOTAL"),
    ]
    for language, keys in [("FR", FR), ("EN", EN)]:
        for band, label in [("5+", "accords éloignés"), ("TOTAL", "tous les accords")]:
            groups.append((f"{language} · {label}", ["validation_" + k for k in keys], band))
    for title, names, band in groups:
        a, b, c, d = (total(data, names, band) for data in (own_before, own_after, local_before, local_after))
        print(f"| {title} | {a['fautes']} | {compare(a, b, 'justes')} | {compare(c, d, 'justes')} | {pct(c)} → {pct(d)} |")
    print("\nLes accords éloignés ont au moins cinq unités syntaxiques entre le sujet et le verbe. "
          "Les [conditions du test](syntaxe-locale.md) et le [face-à-face indépendant](duel-antidote.md) "
          "précisent les limites des comparaisons.\n")
    show(own_before, own_after, "Moteur maison")
    print()
    show(local_before, local_after, "Panacée local avec Grammalecte en français")


if __name__ == "__main__":
    if len(sys.argv) == 3:
        show(read(sys.argv[1]), read(sys.argv[2]))
    else:
        report(sys.argv[1:])
