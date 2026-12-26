# SPDX-License-Identifier: GPL-3.0-or-later
"""Paires minimales pour isoler les effets de structure. Jamais utilisées pour entraîner."""

from pathlib import Path


def pair(out, lang, family, key, prefix, wrong, right, suffix):
    identifier = f"{lang}-{family}-{key.replace(' ', '-')}"
    print(identifier + "-f", family, f"{prefix}{{{wrong}=>{right}}}{suffix}", sep="\t", file=out)
    print(identifier + "-j", family, prefix + right + suffix, sep="\t", file=out)


def french(out, head, plural, feminine):
    sub = ("les responsables", "la directrice")[plural]
    aux = ("ont", "a")[plural]
    ending = "e" * feminine + "s" * plural
    base = f"que {sub} {aux} examiné{ending} hier"
    for kind, mid in [
        ("direct", ""),
        ("complement", (" des clients", " du client")[plural]),
        ("incise", (", selon les responsables du service,", ", selon la directrice du service,")[plural]),
        ("relative", f" que {sub} " + ("examinent", "examine")[plural]),
        ("relative_composee", " " + base),
        ("relative_coord", f" que {sub} " + ("consultent et vérifient", "consulte et vérifie")[plural] + " chaque mois"),
        ("relative_incise", f", {base},"),
        ("relative_double", f" que {sub} qui " + ("travaillent ici examinent", "travaille ici examine")[plural]),
        ("relative_completive", f" que {sub} " + ("souhaitent", "souhaite")[plural] + " que nous examinions"),
    ]:
        for sg, pl, tail in [
            ("doit", "doivent", " rester ici."), ("a", "ont", " disparu."), ("semble", "semblent", " en règle."),
            ("sera", "seront", " disponible" + "s" * plural + " demain."),
        ]:
            pair(out, "fr", "sujet_" + kind, head + "-" + sg, head + mid + " ", (pl, sg)[plural], (sg, pl)[plural], tail)
    if not ending:
        return
    for kind, subject in [
        ("direct", sub), ("complement", sub + " du service financier"), ("incise", sub + ", après la réunion,"),
        ("relative", sub + " qui " + ("travaillent", "travaille")[plural] + " ici"),
    ]:
        for pp in ("examiné", "vérifié", "reçu"):
            pair(out, "fr", "cod_" + kind, head + "-" + pp, f"{head} que {subject} {aux} ", pp, pp + ending,
                 " hier " + ("est", "sont")[plural] + " sur la table.")


def mood(out, plural):
    for job in ("responsable", "directrice", "technicienne", "comptable", "secrétaire", "juriste"):
        sub = ("la ", "les ")[plural] + job + "s" * plural
        relative = "qui " + ("a", "ont")[plural] + " signé le contrat"
        for kind, mid in [
            ("direct", ""), ("complement", " de notre service"), ("incise", ", malgré les difficultés,"),
            ("relative", " " + relative), ("relative_incise", ", " + relative + ","),
        ]:
            for ind, subj, tail in [
                ("est", "soit", " disponible demain."), ("sont", "soient", " disponibles demain."),
                ("peut", "puisse", " venir."), ("peuvent", "puissent", " venir."),
                ("a", "ait", " le temps de répondre."), ("ont", "aient", " le temps de répondre."),
            ][plural::2]:
                pair(out, "fr", "mode_" + kind, sub + "-" + subj, f"Il faut que {sub}{mid} ", ind, subj, tail)


def english(out, head, plural):
    sub = ("the managers", "the director")[plural]
    for kind, mid in [
        ("direct", ""), ("complement", (" from the customers", " from the customer")[plural]),
        ("relative", f" that {sub} reviewed yesterday"), ("relative_zero", f" {sub} reviewed yesterday"),
        ("incise", f", according to {sub},"),
        ("relative_double", f" that {sub} who " + ("work", "works")[plural] + " here reviewed"),
    ]:
        for sg, pl, tail in [
            ("is", "are", " missing."), ("has", "have", " disappeared."),
            ("needs", "need", " further review."), ("does", "do", " not mention the deadline."),
        ]:
            pair(out, "en", "sujet_" + kind, head + "-" + sg, head + mid + " ", (pl, sg)[plural], (sg, pl)[plural], tail)


if __name__ == "__main__":
    with Path("patrons_fr.tsv").open("w", encoding="utf-8") as fr, Path("patrons_en.tsv").open("w", encoding="utf-8") as en:
        for plural in (0, 1):
            for noun, feminine, name in [
                ("dossier", False, "file"), ("rapport", False, "report"), ("contrat", False, "contract"),
                ("demande", True, "request"), ("facture", True, "invoice"), ("note", True, "memo"),
            ]:
                article = "Les " if plural else "La " if feminine else "Le "
                french(fr, article + noun + "s" * plural, plural, feminine)
                english(en, "The " + name + "s" * plural, plural)
            mood(fr, plural)
