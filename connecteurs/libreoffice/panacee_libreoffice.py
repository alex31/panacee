# SPDX-License-Identifier: GPL-3.0-or-later
"""Relie LibreOffice à Panacée : envoie le texte du document, puis y reporte les corrections.

Le texte envoyé est la suite des paragraphes, un par ligne. Chaque paragraphe est fait de
fragments d'une même mise en forme ; une correction ne touche que les fragments concernés, ce
qui garde le gras, les liens, les notes et les images. Même dialogue que les extensions de
Firefox et de Thunderbird (voir src/app/connector.h).
"""
import json
import os
import shutil
import struct
import subprocess
import sys
import threading
import traceback

import unohelper
from com.sun.star.awt import XCallback
from com.sun.star.awt.MessageBoxType import INFOBOX
from com.sun.star.document import XUndoAction
from com.sun.star.frame import XDispatch, XDispatchProvider
from com.sun.star.lang import XInitialization, XServiceInfo
from com.sun.star.uno import Exception as ErreurUno

NOM = "org.panacee.Connecteur"
CELLULES_DE_TEXTE = 4  # com.sun.star.sheet.CellFlags.STRING

ouverts = {}  # document -> programme Panacée en cours


class Refus(Exception):
    """Motif à montrer à l'utilisateur."""


# --- Lecture du document ------------------------------------------------------


def parcourir(ensemble):
    enum = ensemble.createEnumeration()
    while enum.hasMoreElements():
        yield enum.nextElement()


def propriete(objet, nom, defaut=None):
    try:
        return objet.getPropertyValue(nom)
    except (ErreurUno, AttributeError):
        return defaut


class Fragment:
    """Morceau de paragraphe d'une même mise en forme ; `fixe` s'il ne se modifie pas (date, renvoi…).

    Il commence après `prefixe`, compté depuis le début de `objet`.
    """

    def __init__(self, objet, texte, debut, fixe=False, prefixe=""):
        self.objet, self.texte, self.debut, self.fixe, self.prefixe = objet, texte, debut, fixe, prefixe
        self.fin = debut + len(texte)


class Paragraphe:
    def __init__(self, objet, zone, suite, adresse=None, rang=0):
        self.objet, self.zone = objet, zone
        self.adresse, self.rang = adresse, rang  # hors de Writer : la case ou la forme, et le rang dedans
        self.suite = suite  # suit directement le précédent dans la même zone de texte
        self.texte = "".join(f.texte for f in self.fragments())
        self.debut = 0

    @property
    def fin(self):
        return self.debut + len(self.texte)

    def fragments(self):
        """Relus à chaque fois : le document a pu changer."""
        if self.adresse is None:
            return fragments_writer(self.objet)
        # Hors de Writer, ces objets ne suivent pas les changements ; et l'énumération reste
        # périmée tant que l'on n'a pas relu le texte entier.
        self.zone.getString()
        paragraphes = list(parcourir(self.zone))
        if self.rang >= len(paragraphes):
            return []
        self.objet = paragraphes[self.rang]
        return fragments_dessin(self.objet)


def fragments_writer(paragraphe):
    resultat, debut, supprime = [], 0, 0

    def lire(ensemble):
        nonlocal debut, supprime
        for portion in parcourir(ensemble):
            sorte = portion.TextPortionType
            if sorte == "Redline":  # suivi des modifications : le texte supprimé ne compte plus
                if portion.RedlineType == "Delete" and not portion.IsCollapsed:
                    supprime += 1 if portion.IsStart else -1
            elif sorte in ("InContentMetadata", "ContentControl"):
                lire(portion)
            elif sorte in ("Text", "TextField") and supprime <= 0 and not portion.CharHidden:
                texte = portion.getString()
                if texte:
                    resultat.append(Fragment(portion, texte, debut, sorte == "TextField"))
                    debut += len(texte)

    lire(paragraphe)
    return resultat


def fragments_dessin(paragraphe):
    """Calc, Impress et Draw, dont la liste de fragments n'est pas toujours à jour."""
    texte = paragraphe.getString()
    portions = [(p.getString(), p.TextPortionType == "TextField") for p in parcourir(paragraphe)]
    if "".join(t for t, _ in portions) != texte:
        portions = [(texte, any(fixe for _, fixe in portions))]
    resultat, debut = [], 0
    for t, fixe in portions:
        if t:
            resultat.append(Fragment(paragraphe, t, debut, fixe, texte[:debut]))
            debut += len(t)
    return resultat


def trouver(document, adresse):
    """Case de Calc (feuille, colonne, ligne), ou forme (page, notes ?, rangs…, [case d'un tableau])."""
    if document.supportsService("com.sun.star.sheet.SpreadsheetDocument"):
        feuille, colonne, ligne = adresse
        return document.getSheets().getByIndex(feuille).getCellByPosition(colonne, ligne)
    page, notes, *rangs = adresse
    objet = document.getDrawPages().getByIndex(page) if hasattr(document, "getDrawPages") else document.getDrawPage()
    if notes:
        objet = objet.getNotesPage()
    for rang in rangs:
        objet = objet.Model.getCellByPosition(*rang) if isinstance(rang, tuple) else objet.getByIndex(rang)
    return objet


class Lecture:
    """Tout le texte à corriger, et de quoi en retrouver chaque caractère.

    Garder un objet de Calc ou d'Impress pendant que l'utilisateur ferme le document peut arrêter
    LibreOffice : entre deux opérations, on n'en retient que l'adresse.
    """

    def __init__(self, document=None):
        self.document = document
        self.paragraphes = []
        self.selection = None

    def ajouter(self, zone):
        """Zone de texte de Writer : corps, case, note, cadre, en-tête."""
        suite = False
        for objet in parcourir(zone):
            if objet.supportsService("com.sun.star.text.TextTable"):
                self.cellules(objet, objet.getCellNames())
                suite = False
                continue
            section = propriete(objet, "TextSection")
            if propriete(objet, "DocumentIndex") is not None or (section and propriete(section, "IsProtected")):
                suite = False  # table des matières, ou partie verrouillée
                continue
            self.paragraphes.append(Paragraphe(objet, zone, suite))
            suite = True

    def ajouter_dessin(self, adresse, zone=None):
        """Case de Calc, ou texte d'une forme."""
        zone = zone or trouver(self.document, adresse)
        for i, objet in enumerate(parcourir(zone)):
            self.paragraphes.append(Paragraphe(objet, zone, i > 0, adresse, i))

    def ouvrir(self, document):
        self.document, zones = document, {}
        for p in self.paragraphes:
            if p.adresse:
                if p.adresse not in zones:
                    zones[p.adresse] = trouver(document, p.adresse)
                p.zone = zones[p.adresse]

    def fermer(self):
        self.document = None
        for p in self.paragraphes:
            if p.adresse:
                p.zone = p.objet = None

    def cellules(self, tableau, noms):
        for nom in noms:
            cellule = tableau.getCellByName(nom)
            if cellule and not propriete(cellule, "IsProtected", False):
                self.ajouter(cellule)

    def forme(self, forme, adresse, choisies=None):
        """Lit une forme ; avec `choisies`, seulement si elle en fait partie."""
        if choisies and forme in choisies:
            choisies = None
        sorte = forme.getShapeType()
        if sorte.endswith(".GroupShape"):
            for i in range(forme.getCount()):
                self.forme(forme.getByIndex(i), (*adresse, i), choisies)
        elif choisies:
            return
        elif sorte.endswith(".TableShape"):
            for ligne in range(forme.Model.RowCount):
                for colonne in range(forme.Model.ColumnCount):
                    self.ajouter_dessin((*adresse, (colonne, ligne)))
        elif hasattr(forme, "createEnumeration") and not propriete(forme, "IsEmptyPresentationObject", False):
            self.ajouter_dessin(adresse, forme)

    def terminer(self):
        suivants = self.paragraphes[1:] + [None]
        self.paragraphes = [  # sans les cases vides
            p for p, suivant in zip(self.paragraphes, suivants) if p.texte or p.suite or (suivant and suivant.suite)
        ]
        debut = 0
        for p in self.paragraphes:
            p.debut = debut
            debut = p.fin + 1
        self.texte = "\n".join(p.texte for p in self.paragraphes)
        if not self.texte.strip():
            raise Refus("Il n'y a pas de texte à corriger.")
        return self

    def situer(self, point, corps):
        """Position dans `texte` d'un endroit du document de Writer, ou None."""
        refusee = None
        for p in self.paragraphes:
            if p.zone is refusee:
                continue
            compare = p.zone if hasattr(p.zone, "compareRegionStarts") else corps  # sauf les cadres
            try:
                if (
                    compare.compareRegionStarts(p.objet.getStart(), point) >= 0
                    and compare.compareRegionEnds(p.objet.getEnd(), point) <= 0
                ):
                    return p.debut + self.situer_dans(p, point, compare)
            except (ErreurUno, AttributeError):
                refusee = p.zone  # l'endroit est ailleurs
        return None

    def situer_dans(self, p, point, compare):
        position = 0
        for f in p.fragments():
            if compare.compareRegionStarts(f.objet.getStart(), point) < 0:
                break
            # Par dichotomie : `gotoRange` échoue parfois sur un endroit pris dans la sélection.
            curseur = p.zone.createTextCursorByRange(f.objet.getStart())
            bas, haut = 0, len(f.texte)
            while bas < haut:
                milieu = (bas + haut + 1) // 2
                curseur.collapseToStart()
                avancer(curseur, f.texte[:milieu])
                if compare.compareRegionStarts(curseur.getEnd(), point) >= 0:
                    bas = milieu
                else:
                    haut = milieu - 1
            position = f.debut + bas
        return position


def lire_writer(document):
    lecture = Lecture(document)
    controleur = document.getCurrentController()
    selection = controleur.getSelection() if controleur else None
    plages = []
    if selection and selection.supportsService("com.sun.star.text.TextTableCursor"):
        plage = selection.getRangeName()
        tableau = propriete(controleur.getViewCursor(), "TextTable")
        if ":" in plage and tableau:
            noms = tableau.getCellRangeByName(plage)
            coins = [tableau.getCellByName(c) for c in plage.split(":")]
            if noms and all(coins):
                lecture.cellules(tableau, noms_de_la_plage(plage, tableau.getCellNames()))
                return lecture.terminer()
    elif selection and selection.supportsService("com.sun.star.text.TextRanges"):
        plages = [selection.getByIndex(i) for i in range(selection.getCount())]
        plages = [p for p in plages if p.getString()]
    elif selection and selection.supportsService("com.sun.star.text.TextFrame"):
        lecture.ajouter(selection)
        return lecture.terminer()

    lecture.ajouter(document.getText())
    for notes in (document.getFootnotes(), document.getEndnotes()) if hasattr(document, "getFootnotes") else ():
        for i in range(notes.getCount()):
            lecture.ajouter(notes.getByIndex(i))
    if hasattr(document, "getTextFrames"):
        cadres = document.getTextFrames()
        for i in range(cadres.getCount()):
            lecture.ajouter(cadres.getByIndex(i))
    if hasattr(document, "getDrawPage"):
        page = document.getDrawPage()
        for i in range(page.getCount()):
            forme = page.getByIndex(i)
            if not forme.supportsService("com.sun.star.text.BaseFrame"):  # déjà lus
                lecture.forme(forme, (0, False, i))
    for zone in entetes(document):
        lecture.ajouter(zone)
    lecture.terminer()

    if plages:
        bornes = [lecture.situer(point, document.getText()) for p in plages for point in (p.getStart(), p.getEnd())]
        bornes = [b for b in bornes if b is not None]
        if not bornes or min(bornes) == max(bornes):
            raise Refus("Cette sélection ne peut pas être corrigée.")
        lecture.selection = (min(bornes), max(bornes))
    return lecture


def noms_de_la_plage(plage, noms):
    """« A1:C2 » -> cellules comprises entre ces deux coins."""

    def coin(nom):
        lettres = nom.rstrip("0123456789")
        colonne = 0
        for c in lettres:
            colonne = colonne * 52 + (ord(c) - 65 + 1 if c <= "Z" else ord(c) - 97 + 27)
        return colonne, int(nom[len(lettres):])

    (c1, l1), (c2, l2) = (coin(n) for n in plage.split(":"))
    gardes = []
    for nom in noms:
        if "." in nom:  # cellule fractionnée
            continue
        c, l = coin(nom)
        if min(c1, c2) <= c <= max(c1, c2) and min(l1, l2) <= l <= max(l1, l2):
            gardes.append(nom)
    return gardes


def entetes(document):
    try:
        styles = document.getStyleFamilies().getByName("PageStyles")
    except (ErreurUno, AttributeError):
        return
    for i in range(styles.getCount()):
        style = styles.getByIndex(i)
        if not style.isInUse():
            continue
        for partie in ("Header", "Footer"):
            if not propriete(style, partie + "IsOn", False):
                continue
            noms = [partie + "Text"]
            if not propriete(style, partie + "IsShared", True):
                noms.append(partie + "TextLeft")
            if not propriete(style, "FirstIsShared", True):
                noms.append(partie + "TextFirst")
            for nom in noms:
                zone = propriete(style, nom)
                if zone:
                    yield zone


def lire_calc(document):
    controleur = document.getCurrentController()
    feuille = controleur.getActiveSheet()
    if feuille.isProtected():
        raise Refus("Cette feuille est protégée.")
    selection = controleur.getSelection()
    adresses = []
    if selection and selection.supportsService("com.sun.star.sheet.SheetCellRanges"):
        adresses = selection.getRangeAddresses()
    elif selection and hasattr(selection, "getRangeAddress"):
        adresses = [selection.getRangeAddress()]
    plusieurs = len(adresses) > 1 or any(a.StartColumn != a.EndColumn or a.StartRow != a.EndRow for a in adresses)
    source = selection if plusieurs else feuille
    places = [c.getCellAddress() for c in parcourir(source.queryContentCells(CELLULES_DE_TEXTE).getCells())]
    lecture = Lecture(document)
    for place in sorted(places, key=lambda p: (p.Row, p.Column)):
        lecture.ajouter_dessin((place.Sheet, place.Column, place.Row))
    return lecture.terminer()


def lire_dessin(document):
    """Impress et Draw : les formes sélectionnées, sinon toutes les pages."""
    selection = document.getCurrentController().getSelection()
    choisies = [selection.getByIndex(i) for i in range(selection.getCount())] if hasattr(selection, "getCount") else []
    pages = document.getDrawPages()
    for choix in (choisies, None) if choisies else (None,):
        lecture = Lecture(document)
        for i in range(pages.getCount()):
            page = pages.getByIndex(i)
            for notes in (False, True) if hasattr(page, "getNotesPage") else (False,):
                feuille = page.getNotesPage() if notes else page
                for j in range(feuille.getCount()):
                    lecture.forme(feuille.getByIndex(j), (i, notes, j), choix)
        if any(p.texte.strip() for p in lecture.paragraphes):
            break
    return lecture.terminer()


def lire(document):
    if document is None:
        raise Refus("Ouvrez d'abord un document.")
    if hasattr(document, "isReadonly") and document.isReadonly():
        raise Refus("Ce document est en lecture seule.")
    if document.supportsService("com.sun.star.sheet.SpreadsheetDocument"):
        return lire_calc(document)
    if document.supportsService("com.sun.star.text.GenericTextDocument"):
        return lire_writer(document)
    if hasattr(document, "getDrawPages"):
        return lire_dessin(document)
    raise Refus("Ce type de document ne contient pas de texte à corriger.")


# --- Retour des corrections ---------------------------------------------------


def avancer(curseur, attendu):
    """Étend le curseur sur le texte attendu : LibreOffice compte parfois autrement (emoji, accents)."""
    reste = len(attendu)
    while reste > 0:
        pas = min(reste, 30000)
        if not curseur.goRight(pas, True):
            break
        reste -= pas
    if curseur.getString() != attendu:
        curseur.collapseToStart()
        while len(curseur.getString()) < len(attendu) and curseur.goRight(1, True):
            pass
    if curseur.getString() != attendu:
        raise Refus("Une partie du texte est introuvable dans le document.")


def plage(paragraphe, fragment, debut, fin):
    """Curseur sur fragment.texte[debut:fin]."""
    curseur = paragraphe.zone.createTextCursorByRange(fragment.objet.getStart())
    if fragment.prefixe or debut:
        avancer(curseur, fragment.prefixe + fragment.texte[:debut])
        curseur.collapseToEnd()
    if fin > debut:
        avancer(curseur, fragment.texte[debut:fin])
    return curseur


def ecrire(paragraphe, fragment, debut, fin, nouveau):
    """Remplace fragment.texte[debut:fin] en lui gardant sa mise en forme.

    LibreOffice donne au texte inséré la mise en forme de ce qui le précède. En tête de fragment, on
    insère donc après la première lettre, ôtée ensuite ; à la fin d'un lien, avant la dernière.
    """
    texte = fragment.texte
    nouveau = nouveau.replace("\n", "\r")  # un vrai paragraphe, pas un saut de ligne

    def poser(contenu, d, f, remplacant):
        etat = Fragment(fragment.objet, contenu, fragment.debut, False, fragment.prefixe)
        plage(paragraphe, etat, d, f).setString(remplacant)

    tete = debut == 0 and fragment.debut > 0
    queue = fin == len(texte) and "\r" not in nouveau and propriete(fragment.objet, "HyperLinkURL")
    if nouveau and len(texte) > 1 and (tete or queue):
        if debut == fin and tete:
            fin, nouveau = 1, nouveau + texte[0]
        elif debut == fin:
            debut, nouveau = debut - 1, texte[-1] + nouveau
        d, f = debut + bool(tete), fin - bool(queue)
        poser(texte, d, f, nouveau)
        reste = texte[:d] + nouveau + texte[f:]
        if queue:
            poser(reste, d + len(nouveau), d + len(nouveau) + 1, "")
        if tete:
            poser(reste, 0, 1, "")
        return
    poser(texte, debut, fin, nouveau)


class Modification:
    def __init__(self, debut, fin, texte):
        self.debut, self.fin, self.texte = debut, fin, texte

    def en_clair(self, texte):
        """Avec les mots entiers : « Dupond » → « Dupont »."""
        a, b = self.debut, self.fin
        while a > 0 and texte[a - 1].isalnum():
            a -= 1
        while b < len(texte) and texte[b].isalnum():
            b += 1
        return f"« {texte[a:b]} » → « {texte[a:self.debut]}{self.texte}{texte[self.fin:b]} »".replace("\n", "¶")


def modifications(texte, liste):
    """Panacée compte en unités UTF-16, Python en caractères."""
    simple = texte.isascii() or max(texte) <= "\uffff"
    octets = b"" if simple else texte.encode("utf-16-le", "surrogatepass")

    def position(p):
        return p if simple else len(octets[: 2 * p].decode("utf-16-le", "surrogatepass"))

    return [Modification(position(m["debut"]), position(m["debut"] + m["longueur"]), m["texte"]) for m in liste]


def endroit(fragments, position):
    """Fragment qui accueille un ajout : celui du mot auquel il se rattache."""
    avant = next((f for f in fragments if f.debut < position <= f.fin), None)
    apres = next((f for f in fragments if f.debut <= position < f.fin), None)
    if avant and apres and avant is not apres and not apres.fixe:
        if avant.fixe or (not avant.texte[-1].isalnum() and apres.texte[0].isalnum()):
            return apres
    return avant or apres


TITRE = "Corrections de Panacée"


class Annulation(unohelper.Base, XUndoAction):
    """Impress et Draw n'enregistrent pas ce que fait une extension : ce Ctrl+Z est donc le nôtre."""

    def __init__(self, contexte, cle, lecture, faites):
        self.Title = TITRE
        self.contexte, self.cle = contexte, cle
        self.adresses = [p.adresse for p in lecture.paragraphes if p.rang == 0]
        self.texte = self.texte_corrige = lecture.texte
        self.apres, self.avant, decalage = sorted(faites, key=lambda m: m.debut), [], 0
        for m in self.apres:
            debut, fin = m.debut + decalage, m.fin + decalage
            self.avant.append(Modification(debut, debut + len(m.texte), lecture.texte[m.debut : m.fin]))
            self.texte_corrige = self.texte_corrige[:debut] + m.texte + self.texte_corrige[fin:]
            decalage += len(m.texte) - (fin - debut)

    def passer(self, attendu, liste):
        try:
            bureau = self.contexte.ServiceManager.createInstanceWithContext("com.sun.star.frame.Desktop", self.contexte)
            document = next(d for d in parcourir(bureau.getComponents()) if getattr(d, "RuntimeUID", None) == self.cle)
            lecture = Lecture(document)
            for adresse in self.adresses:
                lecture.ajouter_dessin(adresse)
            if lecture.terminer().texte == attendu:
                reporter(lecture, liste)
        except (Refus, ErreurUno, StopIteration):
            traceback.print_exc()

    def undo(self):
        self.passer(self.texte_corrige, self.avant)

    def redo(self):
        self.passer(self.texte, self.apres)


def reporter(lecture, liste):
    """Applique les modifications, de la dernière à la première. Rend celles qui sont impossibles."""
    impossibles, touches = [], set()
    prevus = []
    for m in liste:
        concernes = [i for i, p in enumerate(lecture.paragraphes) if p.debut <= m.fin and m.debut <= p.fin]
        prevus.append((m, concernes))
        touches.update(concernes)

    fragments = {}
    for i in touches:  # rien n'est écrit si l'un des paragraphes a changé
        try:
            fragments[i] = lecture.paragraphes[i].fragments()
        except ErreurUno:
            fragments[i] = None
        if fragments[i] is None or "".join(f.texte for f in fragments[i]) != lecture.paragraphes[i].texte:
            raise Refus("Le document a changé entre-temps.")

    for m, concernes in sorted(prevus, key=lambda p: -p[0].debut):
        fixe = any(
            f.fixe and p.debut + f.debut < m.fin and m.debut < p.debut + f.fin
            for i in concernes
            for p in [lecture.paragraphes[i]]
            for f in fragments[i]
        )
        if fixe or not all(lecture.paragraphes[i].suite for i in concernes[1:]):
            impossibles.append(m)
            continue
        for i in reversed(concernes):
            p = lecture.paragraphes[i]
            debut, fin = max(0, m.debut - p.debut), min(len(p.texte), m.fin - p.debut)
            nouveau = m.texte if i == concernes[0] else ""
            if i == concernes[0] and len(concernes) > 1:  # réunit d'abord les paragraphes
                for j in concernes[:0:-1]:
                    curseur = p.zone.createTextCursorByRange(lecture.paragraphes[j - 1].objet.getEnd())
                    curseur.goRight(1, True)
                    curseur.setString("")
            vises = [f for f in fragments[i] if f.debut < fin and debut < f.fin]
            if not vises and nouveau:
                f = endroit(fragments[i], debut)
                if not f:
                    p.zone.createTextCursorByRange(p.objet.getEnd()).setString(nouveau.replace("\n", "\r"))
                elif f.fixe:  # contre un champ, jamais dedans
                    borne = f.objet.getEnd() if debut == f.fin else f.objet.getStart()
                    p.zone.createTextCursorByRange(borne).setString(nouveau.replace("\n", "\r"))
                else:
                    ecrire(p, f, debut - f.debut, debut - f.debut, nouveau)
            for f in reversed(vises):
                ecrire(p, f, max(0, debut - f.debut), min(len(f.texte), fin - f.debut), nouveau if f is vises[0] else "")
    verifier(lecture, prevus, impossibles, touches)
    return impossibles


def verifier(lecture, prevus, impossibles, touches):
    """Relit ce qui vient d'être écrit, sauf si des paragraphes ont été réunis ou ajoutés."""
    faites = [m for m, _ in prevus if m not in impossibles]
    if any("\n" in lecture.texte[m.debut : m.fin] + m.texte for m in faites):
        return
    for i in touches:
        p = lecture.paragraphes[i]
        attendu = p.texte
        for m in sorted(faites, key=lambda m: -m.debut):
            if p.debut <= m.debut and m.fin <= p.fin:
                attendu = attendu[: m.debut - p.debut] + m.texte + attendu[m.fin - p.debut :]
        if "".join(f.texte for f in p.fragments()) != attendu:
            raise Refus("LibreOffice n'a pas accepté toutes les corrections.")


# --- Dialogue avec Panacée ----------------------------------------------------


def dossier_du_programme():
    """Inscrit par Panacée quand on active le connecteur."""
    donnees = os.environ.get("XDG_DATA_HOME") or os.path.expanduser("~/.local/share")
    try:
        with open(os.path.join(donnees, "panacee", "programme"), encoding="utf-8") as fichier:
            return fichier.read().strip()
    except OSError:
        return ""


def lancer(nom, *arguments, **options):
    chemin = os.path.join(dossier_du_programme(), nom)
    if not os.access(chemin, os.X_OK) or not os.path.isabs(chemin):
        chemin = shutil.which(nom)
    if not chemin:
        raise Refus("Panacée est introuvable. Ouvrez Panacée, puis Édition > Réglages > LibreOffice > Activer.")
    # Les bibliothèques et le Python de LibreOffice ne conviennent pas à Panacée.
    environnement = {c: v for c, v in os.environ.items() if not c.startswith("PYTHON") and c != "LD_LIBRARY_PATH"}
    return subprocess.Popen([chemin, *arguments], env=environnement, start_new_session=True, **options)


class Rappel(unohelper.Base, XCallback):
    def __init__(self, action):
        self.action = action

    def notify(self, _):
        self.action()


class Echange:
    """Une fenêtre Panacée et le document qu'elle corrige."""

    def __init__(self, contexte, cadre, document, cle, lecture):
        self.contexte, self.cadre, self.document, self.cle, self.lecture = contexte, cadre, document, cle, lecture
        self.programme = lancer("panacee-connecteur", stdin=subprocess.PIPE, stdout=subprocess.PIPE)
        ouverts[cle] = self
        selection = {}
        if lecture.selection:
            debut, fin = (len(lecture.texte[:p].encode("utf-16-le", "surrogatepass")) // 2 for p in lecture.selection)
            selection = {"selection": {"debut": debut, "longueur": fin - debut}}
        message = {
            "type": "corriger",
            "application": "LibreOffice",
            "texte": lecture.texte,
            "titre": getattr(document, "Title", ""),
            **selection,
        }
        lecture.fermer()
        threading.Thread(target=self.ecouter, args=(message,), daemon=True).start()

    def envoyer(self, message):
        octets = json.dumps(message).encode()
        self.programme.stdin.write(struct.pack("=I", len(octets)) + octets)
        self.programme.stdin.flush()

    def recevoir(self):
        entete = self.programme.stdout.read(4)
        if len(entete) < 4:
            return None
        return json.loads(self.programme.stdout.read(struct.unpack("=I", entete)[0]))

    def ecouter(self, message):
        """Hors du fil principal : seul celui-ci a le droit de toucher au document."""
        try:
            self.envoyer(message)
            while (recu := self.recevoir()) is not None:
                if recu.get("type") == "remplacer":
                    principal = self.contexte.ServiceManager.createInstanceWithContext("com.sun.star.awt.AsyncCallback", self.contexte)
                    principal.addCallback(Rappel(lambda liste=recu["modifications"]: self.remplacer(liste)), None)
        except (OSError, ValueError):
            pass
        finally:
            ouverts.pop(self.cle, None)
            for flux in (self.programme.stdin, self.programme.stdout):
                try:
                    flux.close()
                except OSError:
                    pass
            self.programme.wait()

    def remplacer(self, liste):
        impossibles = []
        try:
            impossibles = self.corriger(liste)
            reponse = {"type": "fait"}
        except Refus as refus:
            reponse = {"type": "erreur", "message": str(refus)}
        except Exception:  # document fermé, zone verrouillée…
            traceback.print_exc()
            reponse = {"type": "erreur", "message": "LibreOffice n'a pas accepté les corrections."}
        try:
            self.envoyer(reponse)
        except OSError:
            pass
        if impossibles:
            detail = "\n".join(m.en_clair(self.lecture.texte) for m in impossibles[:10])
            prevenir(self.contexte, self.cadre, "Ces corrections touchent un champ automatique ou réunissent des zones "
                     "séparées ; elles sont à faire à la main :\n\n" + detail)

    def corriger(self, liste):
        document = self.document
        try:
            annulation = document.getUndoManager()
        except (ErreurUno, AttributeError):
            raise Refus("Le document a été fermé.") from None
        avant = annulation.getAllUndoActionTitles()
        document.lockControllers()
        annulation.enterUndoContext(TITRE)
        reussi = False
        try:
            try:
                self.lecture.ouvrir(document)
            except ErreurUno:
                raise Refus("Le document a changé entre-temps.") from None
            liste = modifications(self.lecture.texte, liste)
            impossibles = reporter(self.lecture, liste)
            if document.supportsService("com.sun.star.drawing.GenericDrawingDocument"):
                annulation.addUndoAction(Annulation(self.contexte, self.cle, self.lecture, [m for m in liste if m not in impossibles]))
            reussi = True
            return impossibles
        finally:
            annulation.leaveUndoContext()
            apres = annulation.getAllUndoActionTitles()
            if not reussi and apres != avant and apres[0] == TITRE:
                annulation.undo()  # tout ou rien
            document.unlockControllers()
            self.lecture.fermer()


def prevenir(contexte, cadre, message):
    print("Panacée :", message, file=sys.stderr)
    boites = contexte.ServiceManager.createInstanceWithContext("com.sun.star.awt.Toolkit", contexte)
    boites.createMessageBox(cadre.getContainerWindow() if cadre else None, INFOBOX, 1, "Panacée", message).execute()


def mot_courant(document):
    """Mot sous le curseur de Writer, ou texte sélectionné."""
    try:
        curseur = document.getCurrentController().getViewCursor()
        mot = curseur.getString()
        if not mot:
            c = curseur.getText().createTextCursorByRange(curseur)
            if c.isStartOfWord() or c.gotoStartOfWord(False):
                c.gotoEndOfWord(True)
            mot = c.getString()
    except (ErreurUno, AttributeError):
        return ""
    return mot.strip() if len(mot) <= 60 and "\n" not in mot.strip() else ""


class Connecteur(unohelper.Base, XDispatchProvider, XDispatch, XInitialization, XServiceInfo):
    def __init__(self, contexte, *_):
        self.contexte, self.cadre = contexte, None

    def initialize(self, arguments):
        self.cadre = arguments[0] if arguments else None

    def queryDispatch(self, url, cible, drapeaux):
        return self if url.Protocol == "org.panacee:" else None

    def queryDispatches(self, demandes):
        return tuple(self.queryDispatch(d.FeatureURL, d.FrameName, d.SearchFlags) for d in demandes)

    def dispatch(self, url, _):
        try:
            controleur = self.cadre.getController() if self.cadre else None
            document = controleur.getModel() if controleur else None
            if url.Path == "corriger":
                self.corriger(document)
            elif url.Path == "dictionnaires":
                mot = mot_courant(document)
                programme = lancer("panacee", "--dictionnaire", *(["--", mot] if mot else []))
                threading.Thread(target=programme.wait, daemon=True).start()
        except (Refus, OSError) as erreur:
            prevenir(self.contexte, self.cadre, str(erreur))
        except Exception:
            traceback.print_exc()
            prevenir(self.contexte, self.cadre, "Panacée n'a pas pu lire ce document.")

    def corriger(self, document):
        cle = getattr(document, "RuntimeUID", None)
        if cle in ouverts:
            raise Refus("Une fenêtre Panacée est déjà ouverte pour ce document.")
        Echange(self.contexte, self.cadre, document, cle, lire(document))

    def addStatusListener(self, _, __):
        pass

    def removeStatusListener(self, _, __):
        pass

    def getImplementationName(self):
        return NOM

    def supportsService(self, nom):
        return nom in self.getSupportedServiceNames()

    def getSupportedServiceNames(self):
        return ("com.sun.star.frame.ProtocolHandler",)


g_ImplementationHelper = unohelper.ImplementationHelper()
g_ImplementationHelper.addImplementation(Connecteur, NOM, ("com.sun.star.frame.ProtocolHandler",))
