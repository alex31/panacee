#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Trie l'extraction Kaikki du Wiktionnaire français.

Usage : python3 -I wiktionnaire.py EXTRACTION.jsonl.gz DOSSIER_DE_SORTIE

Écrit articles.jsonl (une entrée par ligne, nettoyée), formes.tsv (forme, mot de
base, nature) et citations.txt (textes d'exemple, pour les cooccurrences).
"""
import collections
import gzip
import json
import os
import re
import sys

DOMAINES = {
    "geography": "Géographie", "botany": "Botanique", "medicine": "Médecine", "chemistry": "Chimie", "zoology": "Zoologie",
    "history": "Histoire", "music": "Musique", "anatomy": "Anatomie", "linguistic": "Linguistique", "ornithology": "Ornithologie",
    "nautical": "Marine", "religion": "Religion", "politics": "Politique", "law": "Droit", "computing": "Informatique",
    "military": "Militaire", "cuisine": "Cuisine", "cooking": "Cuisine", "mineralogy": "Minéralogie", "agriculture": "Agriculture",
    "biology": "Biologie", "astronomy": "Astronomie", "metrology": "Métrologie", "sports": "Sport", "biochemistry": "Biochimie",
    "mathematics": "Mathématiques", "technical": "Technique", "geology": "Géologie", "architecture": "Architecture",
    "entomology": "Entomologie", "electricity": "Électricité", "heraldry": "Héraldique", "philosophy": "Philosophie",
    "finance": "Finance", "art": "Art", "arts": "Art", "visual-arts": "Arts visuels", "performing-arts": "Arts de la scène",
    "ichthyology": "Ichtyologie", "ecology": "Écologie", "clothing": "Habillement", "psychology": "Psychologie",
    "education": "Éducation", "school": "Éducation", "construction": "Construction", "sexuality": "Sexualité", "grammar": "Grammaire",
    "fishing": "Pêche", "commerce": "Commerce", "business": "Affaires", "mycology": "Mycologie", "cartography": "Cartographie",
    "sociology": "Sociologie", "mechanical": "Mécanique", "hunting": "Chasse", "telecommunications": "Télécommunications",
    "telephony": "Téléphonie", "transport": "Transport", "Christianity": "Christianisme", "automobile": "Automobile",
    "textiles": "Textile", "geometry": "Géométrie", "literature": "Littérature", "programming": "Programmation", "surgery": "Chirurgie",
    "meteorology": "Météorologie", "mammalogy": "Mammalogie", "mythology": "Mythologie", "pharmacology": "Pharmacologie",
    "astronautics": "Astronautique", "metallurgy": "Métallurgie", "forestry": "Sylviculture", "typography": "Typographie",
    "carpentry": "Menuiserie", "games": "Jeux", "railways": "Chemin de fer", "film": "Cinéma", "Islam": "Islam",
    "aeronautics": "Aéronautique", "aviation": "Aviation", "cycling": "Cyclisme", "masonry": "Maçonnerie", "technology": "Technologie",
    "theater": "Théâtre", "numismatics": "Numismatique", "physiology": "Physiologie", "psychiatry": "Psychiatrie",
    "biogeography": "Biogéographie", "oenology": "Œnologie", "photography": "Photographie", "dance": "Danse", "Catholicism": "Catholicisme",
    "police": "Police", "equestrianism": "Équitation", "beverages": "Boissons", "Internet": "Internet", "marketing": "Marketing",
    "anthropology": "Anthropologie", "furniture": "Mobilier", "malacology": "Malacologie", "sewing": "Couture", "accounting": "Comptabilité",
    "soccer": "Football", "journalism": "Journalisme", "poetry": "Poésie", "nobility": "Noblesse", "neurology": "Neurologie",
    "science": "Sciences", "oncology": "Cancérologie", "ophthalmology": "Ophtalmologie", "pedology": "Pédologie", "archeology": "Archéologie",
    "paleontology": "Paléontologie", "logic": "Logique", "statistics": "Statistiques", "theology": "Théologie", "colorimetry": "Couleurs",
    "petrography": "Pétrographie", "petrology": "Pétrologie", "hairdressing": "Coiffure", "weaving": "Tissage", "feminism": "Féminisme",
    "hydrology": "Hydrologie", "jewelry": "Bijouterie", "ethnology": "Ethnologie", "astrology": "Astrologie", "management": "Gestion",
    "falconry": "Fauconnerie", "rugby": "Rugby", "histology": "Histologie", "martial-arts": "Arts martiaux", "circus": "Cirque",
    "editing": "Édition", "herpetology": "Herpétologie", "chess": "Échecs", "taxation": "Fiscalité", "horticulture": "Horticulture",
    "teratology": "Tératologie", "topology": "Topologie", "oceanography": "Océanographie", "media": "Médias", "dentistry": "Dentisterie",
    "climatology": "Climatologie", "fencing": "Escrime", "virology": "Virologie", "psychoanalysis": "Psychanalyse", "anarchism": "Anarchisme",
    "state": "État", "insurance": "Assurance", "occultism": "Occultisme", "television": "Télévision", "tourism": "Tourisme",
    "diplomacy": "Diplomatie", "tennis": "Tennis", "plumbing": "Plomberie", "alchemy": "Alchimie", "astrophysics": "Astrophysique",
    "embryology": "Embryologie", "thermodynamics": "Thermodynamique", "bullfighting": "Tauromachie", "algebra": "Algèbre",
    "comics": "Bande dessinée", "mountaineering": "Alpinisme", "beekeeping": "Apiculture", "microbiology": "Microbiologie",
    "Buddhism": "Bouddhisme", "baseball": "Baseball", "robotics": "Robotique", "bacteriology": "Bactériologie", "glaciology": "Glaciologie",
    "motorcycling": "Motocyclisme", "dermatology": "Dermatologie", "conchology": "Conchyliologie", "obstetrics": "Obstétrique",
    "boxing": "Boxe", "pathology": "Pathologie", "cryptography": "Cryptographie", "golf": "Golf", "phytopathology": "Phytopathologie",
    "swimming": "Natation", "parasitology": "Parasitologie", "fortification": "Fortification", "engraving": "Gravure",
    "crystallography": "Cristallographie", "arithmetic": "Arithmétique", "socialism": "Socialisme", "feudalism": "Féodalité",
    "billiards": "Billard", "vexillology": "Vexillologie", "artillery": "Artillerie", "fascism": "Fascisme", "bodybuilding": "Musculation",
    "basketball": "Basket-ball", "food": "Alimentation", "phycology": "Phycologie", "lexicography": "Lexicographie", "machining": "Usinage",
    "Sufism": "Soufisme", "volcanology": "Volcanologie", "taxonomy": "Taxinomie", "demography": "Démographie", "geomorphology": "Géomorphologie",
    "epidemiology": "Épidémiologie", "immunology": "Immunologie", "Egyptology": "Égyptologie", "poker": "Poker", "narratology": "Narratologie",
    "farriery": "Maréchalerie", "epistemology": "Épistémologie", "broadcasting": "Radiodiffusion", "geopolitics": "Géopolitique",
    "monarchy": "Monarchie", "philately": "Philatélie", "phonology": "Phonologie", "Protestantism": "Protestantisme",
    "hydrography": "Hydrographie", "diving": "Plongée", "beverages manufacturing": "Boissons", "cryptocurrencies": "Cryptomonnaies",
    "paleography": "Paléographie", "juggling": "Jonglerie", "dialectology": "Dialectologie", "calligraphy": "Calligraphie",
    "chronology": "Chronologie", "crafts": "Artisanat", "judo": "Judo", "ufology": "Ufologie", "topography": "Topographie",
    "skating": "Patinage", "arachnology": "Arachnologie", "morphology": "Morphologie", "wrestling": "Lutte", "ethics": "Éthique",
    "electromagnetism": "Électromagnétisme", "capitalism": "Capitalisme", "bridge": "Bridge", "volleyball": "Volley-ball",
    "handball": "Handball", "bryology": "Bryologie", "nanotechnology": "Nanotechnologie", "sociolinguistics": "Sociolinguistique",
    "archery": "Tir à l’arc", "lexicology": "Lexicologie", "networking": "Réseaux", "psychopathology": "Psychopathologie",
    "bowling": "Bowling", "skydiving": "Parachutisme", "ontology": "Ontologie", "cricket": "Cricket", "phenomenology": "Phénoménologie",
    "curling": "Curling", "syntax": "Syntaxe", "iconography": "Iconographie", "SMS": "Langage SMS", "GadzArts": "Argot des Gadz’Arts",
    "polytechnicien": "Argot polytechnicien", "poilu": "Argot des poilus", "thieves": "Argot des voleurs", "tools": "Outillage",
}
MARQUES = {
    "figuratively": "figuré", "familiar": "familier", "dated": "vieilli", "obsolete": "désuet", "broadly": "par extension",
    "rare": "rare", "especially": "en particulier", "specifically": "spécialement", "slang": "argot", "Anglicism": "anglicisme",
    "pejorative": "péjoratif", "colloquial": "populaire", "pronominal": "pronominal", "physical": "physique", "analogy": "par analogie",
    "Ancient": "Antiquité", "metonymically": "par métonymie", "neologism": "néologisme", "vulgar": "vulgaire",
    "ellipsis": "par ellipse", "archaic": "archaïque", "toponymic": "toponyme", "intransitive": "intransitif",
    "uncountable": "indénombrable", "ironic": "ironique", "plural": "au pluriel", "literally": "sens propre",
    "transitive": "transitif", "literary": "littéraire", "formal": "soutenu", "offensive": "injurieux", "hyperbole": "par hyperbole",
    "singular": "au singulier", "rhetoric": "rhétorique", "poetic": "poétique", "euphemism": "par euphémisme",
    "Ancient-Greek": "Antiquité grecque", "collective": "collectif", "collectively": "collectivement", "Ancient-Roman": "Antiquité romaine",
    "Judaism": "judaïsme", "Biblical": "Bible", "childish": "enfantin", "European-Union": "Union européenne", "Middle-Ages": "Moyen Âge",
    "idiomatic": "sens figé", "informal": "informel", "very-familiar": "très familier", "impersonal": "impersonnel", "Hinduism": "hindouisme",
    "polite": "poli", "countable": "dénombrable", "reflexive": "réfléchi", "reciprocal": "réciproque", "proverb": "proverbial",
    "litotes": "par litote", "auxiliary": "auxiliaire", "indirect": "transitif indirect", "diminutive": "diminutif", "generally": "en général",
    "abbreviation": "abréviation", "common": "courant", "Marxism": "marxisme", "Nazism": "nazisme",
}
GENRES = {"transitive": "transitif", "intransitive": "intransitif", "pronominal": "pronominal", "impersonal": "impersonnel",
          "invariable": "invariable", "singular-only": "au singulier uniquement", "plural-only": "au pluriel uniquement",
          "uncountable": "indénombrable", "reciprocal": "réciproque", "reflexive": "réfléchi", "indirect": "transitif indirect"}
MARQUES_BRUTES = {"orthographe rectifiée de 1990", "orthographe traditionnelle", "Marque commerciale", "Faux anglicisme",
                  "Abréviation", "Acronyme", "contraction", "défectif", "Hapax"}
LISTES = {"synonyms": "s", "antonyms": "a", "hypernyms": "h", "hyponyms": "y", "derived": "l", "related": "r", "proverbs": "p", "paronyms": "q"}

BALISE = re.compile(r"\{\{|\}\}|\[\[|\]\]|'''|<[a-z/!]|\{\{\{|&[a-z]+;|#tag|__\w+__|Modèle:|\bLua\b")
MANQUE = re.compile(r"manquante|incomplète|à préciser|à vérifier|souhaitable|Si vous la connaissez|en cliquant|Référence nécessaire", re.I)
ESPACES = re.compile(r"[ \t]+")


def propre(texte):
    """Une ligne de texte sans restes de balisage, ou vide si elle en contient."""
    texte = texte.replace("\u200e", "").replace("\u200b", "").replace("\ufeff", "").replace("''", "")
    texte = ESPACES.sub(" ", texte.replace("\n", " ")).strip()
    texte = texte.replace("^([sic])", " [sic]").replace("[]", "[…]")
    texte = re.sub(r"\s*\^\(\[?[\d, ]*\]?\)", "", texte)  # appels de note
    texte = re.sub(r"\^\(([^()]*)\)", r"\1", texte)
    texte = re.sub(r"\s*→ (?:voir|consulter) (?:illustration|cet ouvrage|cette?)\b.*$", "", texte)
    texte = re.sub(r"\s*\(?https?://[^\s)]+\)?", "", texte)
    texte = re.sub(r"(?<=[a-zé,])(?=[Dd]érivé de )", " ", texte)
    texte = re.sub(r" +,", ",", texte.lstrip("} ").replace("#fr", ""))
    texte = re.sub(r"\s*\((?:sens|note|réf(?:érence)?)? ?à préciser\)|\s*\[?(?:référence nécessaire|précision nécessaire)[^\].]*\]?", "", texte)
    return "" if BALISE.search(texte) else texte.strip()


def marques(o):
    vues = []
    for t in o.get("raw_tags", []):
        t = propre(t).strip(" ()")
        if 2 < len(t) <= 32 and t[0].isupper() and not MANQUE.search(t) and not re.search(r"prononc|voir|illustration|[:;{}|=]", t, re.I):
            vues.append(t)
    vues += [DOMAINES[t] for t in o.get("topics", []) if t in DOMAINES]
    vues += [MARQUES[t] for t in o.get("tags", []) if t in MARQUES]
    return list(dict.fromkeys(vues))[:4]


def exemples(sens):
    choix = []
    for e in sens.get("examples", []):
        texte = propre(e.get("text", ""))
        if not 12 <= len(texte) <= 420 or MANQUE.search(texte):
            continue
        source = propre(e.get("ref", ""))
        source = re.sub(r",? ?(?:page|pages|p\.) ?[\dxivlc–-]+.*$", "", source)
        source = re.sub(r"\s*(?:https?://|www\.)\S+|\s*\[en ligne\]|,? dans la bibliothèque Wikisource|\s*→ consulter.*$|, note bas de$", "", source).strip(" ,;")
        if source in ("site", "Site"):
            source = ""
        if len(source) > 110:
            source = source[:110].rsplit(" ", 1)[0].rstrip(" ,;(:") + "…"
        texte = re.sub(r"«\s*([^«»]*?)\s*»", r"“\1”", texte)  # l'exemple sera lui-même entre guillemets
        # Une phrase de longueur moyenne est la plus parlante.
        choix.append((abs(len(texte) - 90) + (30 if not source else 0), texte, source))
    choix.sort(key=lambda c: c[0])
    gardes = [c for i, c in enumerate(choix) if i == 0 or (i < 2 and len(c[1]) <= 200)]
    return [[t, s] if s else [t] for _, t, s in gardes]


def mots(liste):
    """Regroupe [{word, sense}] par sens : [[sens, [mots]]]."""
    groupes = collections.OrderedDict()
    for m in liste:
        mot = propre(m.get("word", "")).strip(" ,;.:")
        if not mot or len(mot) > 80 or not re.search(r"[^\W\d_]", mot):
            continue
        sens = propre(m.get("sense", "")).strip(" :")
        if re.fullmatch(r"\(?[\d, ]+\)?", sens):
            sens = "sens " + sens.strip("()")
        else:
            sens = re.sub(r"\s*\([\d, ]+\)$", "", sens)
        if len(sens) > 90 or MANQUE.search(sens):
            sens = ""
        g = groupes.setdefault(sens, [])
        note = [MARQUES[t] for t in m.get("tags", []) if t in MARQUES and t not in ("singular", "plural")]
        note += [t for t in m.get("raw_tags", []) if re.fullmatch(r"[A-ZÉÎ][\w’ -]{2,20}", t)]
        g.append([mot, ", ".join(note[:2])] if note else mot)
    return [[s, g] for s, g in groupes.items() if g]


def etymologie(textes):
    suite = []
    for t in textes:
        t = propre(t)
        t = re.sub(r"^\((?:Date à préciser|Siècle à préciser)\)\s*", "", t)
        if t and not MANQUE.search(t):
            suite.append(t)
    texte = " ".join(suite[:3])
    if len(texte) > 420:
        coupe = texte[:420]
        fin = max(coupe.rfind(". "), coupe.rfind(" ; "))
        texte = coupe[:fin + 1] if fin > 150 else coupe.rsplit(" ", 1)[0] + "…"
    return texte.strip(" ;")


def prononciation(entree):
    aspire = False
    ipa = ""
    for s in entree.get("sounds", []):
        i = s.get("ipa", "")
        aspire |= "h aspiré" in i or i.startswith(("\\ʔ", "\\'"))
        i = re.sub(r"\^?\(\(h aspiré\)\)|\^\(\([^)]*\)\)", "", i)
        if not ipa and re.fullmatch(r"\\[^\\\s][^\\]*\\", i):
            ipa = i.strip("\\")
    return ipa, aspire


def flexions(entree):
    """Féminin et pluriel, quand ils ne vont pas de soi."""
    mot = entree["word"]
    out = []
    for f in entree.get("forms", []):
        tags = set(f.get("tags", []))
        if f.get("source") or f["form"] == mot or not tags & {"plural", "feminine"} or "infinitive" in tags or len(f["form"]) > 60:
            continue
        if entree["pos"] == "adj" and "plural" in tags and "feminine" in tags:
            continue
        nom = "féminin" if "feminine" in tags and "plural" not in tags else "pluriel"
        if f["form"] in (mot + "s", mot + "e") or f["form"].startswith("Voir") or BALISE.search(f["form"]):
            continue
        if [nom, f["form"]] not in out:
            out.append([nom, f["form"]])
    return out[:4]


def article(r):
    nature = re.sub(r" \d+$", "", r["pos_title"])
    a = {"m": r["word"], "n": nature}
    tags = r.get("tags", [])
    genre = [g for t, g in (("masculine", "masculin"), ("feminine", "féminin")) if t in tags]
    precisions = [" et ".join(genre)] if genre else []
    precisions += [GENRES[t] for t in dict.fromkeys(tags) if t in GENRES]
    precisions += [t for t in r.get("raw_tags", []) if t in MARQUES_BRUTES]
    if precisions:
        a["g"] = ", ".join(precisions)
    ipa, aspire = prononciation(r)
    if ipa:
        a["i"] = ipa
    if aspire:
        a["b"] = 1
    f = flexions(r)
    if f:
        a["f"] = f
    e = etymologie(r.get("etymology_texts", []))
    if e:
        a["e"] = e
    sens = []
    parents = []
    for s in r["senses"]:
        gloses = [propre(g) for g in s.get("glosses", [])]
        if not gloses or not all(gloses) or MANQUE.search(gloses[-1]):
            continue
        for i, g in enumerate(gloses[:-1]):
            if parents[i:i + 1] != [g]:  # titre commun à plusieurs sous-sens
                sens.append({"v": i, "t": g} if i else {"t": g})
        parents = gloses
        d = {"t": gloses[-1]}
        if len(gloses) > 1:
            d["v"] = len(gloses) - 1
        k = marques(s)
        if k:
            d["k"] = k
        x = exemples(s)
        if x:
            d["x"] = x
        sens.append(d)
    if not sens:
        return None
    a["d"] = sens
    for cle, court in LISTES.items():
        g = mots(r.get(cle, []))
        if g:
            a[court] = g
    notes = [propre(n) for n in r.get("notes", [])]
    notes = [n for n in notes if 20 < len(n) <= 500 and not MANQUE.search(n) and ":*" not in n and not n.startswith("Ce mot est un gentilé")]
    if notes:
        a["o"] = notes[:2]
    return a


def main():
    entree, sortie = sys.argv[1:3]
    os.makedirs(sortie, exist_ok=True)
    n = gardes = 0
    chemin = lambda nom: open(os.path.join(sortie, nom), "w", encoding="utf-8")
    with gzip.open(entree, "rt", encoding="utf-8") as lignes, chemin("articles.jsonl") as articles, \
            chemin("formes.tsv") as formes, chemin("citations.txt") as citations:
        for ligne in lignes:
            r = json.loads(ligne)
            if r.get("lang_code") != "fr":
                continue
            n += 1
            for s in r["senses"]:
                for e in s.get("examples", []):
                    t = propre(e.get("text", "")).replace("[…]", "…")
                    if len(t) > 25:
                        citations.write(t + "\n")
            if "form-of" in r.get("tags", []) or all("form_of" in s for s in r["senses"]):
                bases = {f["word"] for s in r["senses"] for f in s.get("form_of", []) if f.get("word")}
                for b in sorted(bases):
                    if "\t" not in b and "\n" not in b and len(b) < 80:
                        formes.write(f"{r['word']}\t{b}\t{r['pos']}\n")
                continue
            if r["pos"] == "typographic variant":
                continue
            if r["pos_title"].startswith(("Nom de famille", "Patronyme")) and all(len(g) < 60 for s in r["senses"] for g in s.get("glosses", [])):
                continue
            a = article(r)
            if a:
                articles.write(json.dumps(a, ensure_ascii=False, separators=(",", ":")) + "\n")
                gardes += 1
    print(f"{n} entrées lues, {gardes} articles gardés", file=sys.stderr)


main()
