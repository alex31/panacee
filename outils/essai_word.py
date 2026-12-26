#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Mesure un correcteur de traitement de texte (Word...) sur le banc.

    python3 outils/essai_word.py creer bench/corpus_fr.tsv essai.docx
    (ouvrir le document, accepter les corrections, enregistrer)
    python3 outils/essai_word.py relever bench/corpus_fr.tsv essai.docx Word releve.json
    build/panacee-cli bench --replay releve.json bench/corpus_fr.tsv
"""
import difflib, json, re, sys, zipfile
import xml.etree.ElementTree as ET
from xml.sax.saxutils import escape

W = "http://schemas.openxmlformats.org/wordprocessingml/2006/main"
FAUTE = re.compile(r"\{(.+?)=>(.*?)\}")


def phrases(banc):
    for ligne in open(banc, encoding="utf-8"):
        if ligne.strip() and not ligne.startswith("#"):
            ident, _, texte = ligne.rstrip("\n").split("\t")
            yield ident, FAUTE.sub(r"\1", texte)


def creer(banc, docx, langue="fr-FR"):
    tete = '<?xml version="1.0" encoding="UTF-8" standalone="yes"?>\n'
    paragraphes = "".join(f'<w:p><w:r><w:t xml:space="preserve">{escape(t)}</w:t></w:r></w:p>' for _, t in phrases(banc))
    types = "application/vnd.openxmlformats-officedocument.wordprocessingml."
    rel = "http://schemas.openxmlformats.org/officeDocument/2006/relationships"
    rels = '<Relationships xmlns="http://schemas.openxmlformats.org/package/2006/relationships">'
    with zipfile.ZipFile(docx, "x", zipfile.ZIP_DEFLATED) as z:
        z.writestr("[Content_Types].xml", tete + '<Types xmlns="http://schemas.openxmlformats.org/package/2006/content-types">'
                   '<Default Extension="rels" ContentType="application/vnd.openxmlformats-package.relationships+xml"/>'
                   + "".join(f'<Override PartName="/word/{n}.xml" ContentType="{types}{t}+xml"/>'
                             for n, t in (("document", "document.main"), ("styles", "styles"), ("settings", "settings"))) + "</Types>")
        z.writestr("_rels/.rels", f'{tete}{rels}<Relationship Id="r1" Type="{rel}/officeDocument" Target="word/document.xml"/></Relationships>')
        z.writestr("word/_rels/document.xml.rels", f'{tete}{rels}<Relationship Id="r1" Type="{rel}/styles" Target="styles.xml"/>'
                   f'<Relationship Id="r2" Type="{rel}/settings" Target="settings.xml"/></Relationships>')
        z.writestr("word/styles.xml", f'{tete}<w:styles xmlns:w="{W}"><w:docDefaults><w:rPrDefault><w:rPr>'
                   f'<w:rFonts w:ascii="Calibri" w:hAnsi="Calibri" w:cs="Calibri"/><w:sz w:val="24"/><w:lang w:val="{langue}"/></w:rPr></w:rPrDefault>'
                   '<w:pPrDefault><w:pPr><w:spacing w:after="160"/></w:pPr></w:pPrDefault></w:docDefaults></w:styles>')
        z.writestr("word/settings.xml", f'{tete}<w:settings xmlns:w="{W}"><w:compat><w:compatSetting w:name="compatibilityMode" '
                   'w:uri="http://schemas.microsoft.com/office/word" w:val="15"/></w:compat></w:settings>')
        z.writestr("word/document.xml", f'{tete}<w:document xmlns:w="{W}"><w:body>{paragraphes}</w:body></w:document>')


def lire(docx):
    """Un texte par paragraphe, suivi des modifications compris : ce qui est supprimé (w:delText) n'est pas lu."""
    corps = ET.fromstring(zipfile.ZipFile(docx).read("word/document.xml"))
    return [t for p in corps.iter(f"{{{W}}}p") if (t := "".join(e.text or "" for e in p.iter(f"{{{W}}}t"))).strip()]


def neutre(texte):  # la typographie ne compte pas
    return texte.translate({0xA0: " ", 0x202F: " ", 0x2019: "'"})


def ecarts(avant, apres):
    mots = lambda t: re.findall(r"\w+|\s+|[^\w\s]", t)
    a, b = mots(avant), mots(apres)
    for op, i1, i2, j1, j2 in difflib.SequenceMatcher(None, [neutre(x) for x in a], [neutre(x) for x in b], False).get_opcodes():
        if op == "equal":
            continue
        if i1 == i2:  # insertion : on l'accroche au mot voisin
            if i1:
                i1, j1 = i1 - 1, j1 - 1
            else:
                i2, j2 = i2 + 1, j2 + 1
        erreur, correction = "".join(a[i1:i2]), "".join(b[j1:j2])
        yield {"start": len("".join(a[:i1])), "length": len(erreur), "error": erreur, "correction": correction}


def relever(banc, docx, nom, sortie):
    attendues, lues = list(phrases(banc)), lire(docx)
    if len(attendues) != len(lues):
        sys.exit(f"{len(lues)} paragraphes dans le document, {len(attendues)} attendus : un paragraphe a été ajouté, coupé ou supprimé.")
    for (ident, avant), apres in zip(attendues, lues):
        if difflib.SequenceMatcher(None, avant, apres, False).ratio() < 0.5:
            sys.exit(f"{ident} : le paragraphe ne correspond plus à la phrase du banc.")
    releve = [{"engine": nom, "id": i, "issues": list(ecarts(avant, apres))} for (i, avant), apres in zip(attendues, lues)]
    with open(sortie, "w", encoding="utf-8") as f:
        json.dump(releve, f, ensure_ascii=False, indent=1)
    print(f"{sum(len(r['issues']) for r in releve)} modifications relevées dans {len(releve)} phrases")


if __name__ == "__main__":
    actions = {"creer": (creer, 2), "relever": (relever, 4)}
    fonction, n = actions.get(sys.argv[1] if len(sys.argv) > 1 else "", (None, 0))
    if not fonction or len(sys.argv) != n + 2:
        sys.exit(__doc__)
    fonction(*sys.argv[2:])
