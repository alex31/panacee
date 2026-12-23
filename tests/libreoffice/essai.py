# SPDX-License-Identifier: GPL-3.0-or-later
"""Scénarios joués dans LibreOffice (voir essai.sh)."""
import json, os, sys, time, traceback

import uno
from com.sun.star.beans import PropertyValue

tuyau, base, construit, partie = sys.argv[1:]
faux = os.path.join(base, "faux")
contexte = uno.getComponentContext()
resoudre = contexte.ServiceManager.createInstanceWithContext("com.sun.star.bridge.UnoUrlResolver", contexte)
for _ in range(120):
    try:
        distant = resoudre.resolve(f"uno:pipe,name={tuyau};urp;StarOffice.ComponentContext")
        break
    except Exception:
        time.sleep(0.25)
service = lambda nom: distant.ServiceManager.createInstanceWithContext(nom, distant)
bureau, lanceur = service("com.sun.star.frame.Desktop"), service("com.sun.star.frame.DispatchHelper")
resultats = []


def verifier(nom, obtenu, attendu=True):
    ok = obtenu == attendu if attendu is not True else bool(obtenu)
    resultats.append(ok)
    print(("ok     " if ok else "ÉCHEC  ") + nom + ("" if ok else f"\n   obtenu  {obtenu!r}\n   attendu {attendu!r}"), flush=True)


def option(nom, valeur):
    return PropertyValue(nom, 0, valeur, 0)


def nouveau(sorte):
    return bureau.loadComponentFromURL("private:factory/" + sorte, "_blank", 0, (option("Hidden", True),))


def attendre(nom, delai=15):
    chemin = os.path.join(faux, nom)
    fin = time.time() + delai
    while time.time() < fin:
        if os.path.exists(chemin):
            return json.load(open(chemin))
        time.sleep(0.03)
    return None


def lancer(document):
    lanceur.executeDispatch(document.CurrentController.Frame, "org.panacee:corriger", "", 0, ())


def corriger(document, corrections, pendant=None, **options):
    """Rend ce que Panacée a reçu et la réponse de LibreOffice."""
    for nom in ("recu.json", "reponse.json", "continuer"):
        if os.path.exists(os.path.join(faux, nom)):
            os.remove(os.path.join(faux, nom))
    with open(os.path.join(faux, "consigne.json"), "w") as f:
        json.dump({"corrections": corrections, "attendre": pendant is not None, **options}, f)
    lancer(document)
    recu = attendre("recu.json", 5)
    if pendant and recu:
        pendant()
        open(os.path.join(faux, "continuer"), "w").close()
    reponse = attendre("reponse.json", 10) if recu else None
    time.sleep(0.2)
    return recu, reponse


def parcourir(o):
    e = o.createEnumeration()
    while e.hasMoreElements():
        yield e.nextElement()


def aspect(zone):
    """[(texte, gras, lien)…] : les fragments voisins de même aspect sont réunis."""
    lignes = []
    for p in parcourir(zone):
        ligne = []
        if p.supportsService("com.sun.star.text.TextTable"):
            continue
        for f in parcourir(p):
            texte, genre = f.getString(), (f.CharWeight > 100, bool(getattr(f, "HyperLinkURL", "")))
            if f.TextPortionType == "Footnote":
                texte = "[note]"
            if not texte:
                continue
            if ligne and ligne[-1][1:] == genre:
                ligne[-1] = (ligne[-1][0] + texte, *genre)
            else:
                ligne.append((texte, *genre))
        lignes.append(ligne)
    return lignes


def curseur(zone, debut, longueur=0):
    c = zone.createTextCursorByRange(zone.getStart())
    c.goRight(debut, False)
    c.goRight(longueur, True)
    return c


def sur(zone, mot):
    return curseur(zone, zone.getString().index(mot), len(mot))


FAIT = {"type": "fait"}
N, G, L = (False, False), (True, False), (False, True)

# --- Writer : mise en forme ---


def mise_en_forme():
    d = nouveau("swriter")
    t = d.Text
    t.setString("Les enfants a mangé la pomme rouges.\rVoir le site internets 😀 pour des\u00a0chose utile.\rIls sont parti hier.")
    sur(t, "enfants").CharWeight = 150.0
    sur(t, "ouges").CharWeight = 150.0
    sur(t, "internets").HyperLinkURL = "http://exemple.invalid/"
    note = d.createInstance("com.sun.star.text.Footnote")
    t.insertTextContent(curseur(t, len("Les enf")), note, False)
    note.setString("Une notes en bas.")
    avant = aspect(t)
    recu, reponse = corriger(d, [("enfants", "élèves"), ("a mangé", "ont mangé"), ("pomme", "pommes"), ("internets", "internet"),
                                 ("chose utile", "choses utiles"), ("parti", "partis"), ("Une notes", "Une note"), ("Voir", "voir")])
    verifier("texte reçu, sans l'appel de note", recu["texte"], "Les enfants a mangé la pomme rouges.\nVoir le site internets 😀 pour des\u00a0chose utile.\n"
             "Ils sont parti hier.\nUne notes en bas.")
    verifier("application annoncée", recu["application"], "LibreOffice")
    verifier("environnement de LibreOffice retiré", recu["environnement"], [])
    verifier("LibreOffice confirme", reponse, FAIT)
    verifier("mise en forme et note gardées", aspect(t), [
        [("Les ", *N), ("élève[note]s", *G), (" ont mangé la pommes r", *N), ("ouges", *G), (".", *N)],
        [("voir le site ", *N), ("internet", *L), (" 😀 pour des\u00a0choses utiles.", *N)],
        [("Ils sont partis hier.", *N)]])
    verifier("note toujours là", (d.Footnotes.Count, d.Footnotes[0].getString()), (1, "Une note en bas."))
    d.UndoManager.undo()
    verifier("un seul Ctrl+Z annule tout", (aspect(t), d.Footnotes[0].getString()), (avant, "Une notes en bas."))
    _, reponse = corriger(d, [("rouges", "Xrouges")])
    verifier("correction après une annulation", (reponse, "Xrouges" in t.getString()), (FAIT, True))
    _, reponse = corriger(d, [("ouges", "oses"), ("internets", "internetsss"), ("enfants", "Enfants")], brut=True)
    verifier("fin de lien et début de gras", [f for l in aspect(t) for f in l if f[1] or f[2]],
             [("Enfants[note]", *G), ("oses", *G), ("internetsss", *L)])
    d.close(True)


# --- Writer : tableaux, cadres, en-têtes, formes, champs, sélection ---


def zones():
    d = nouveau("swriter")
    t = d.Text
    t.setString("Un paragraphe avant.\rLe texte après.")
    tableau = d.createInstance("com.sun.star.text.TextTable")
    tableau.initialize(2, 2)
    t.insertTextContent(curseur(t, len("Un paragraphe avant.")), tableau, False)
    for nom, texte in zip(("A1", "B1", "A2", "B2"), ("des chat", "deux", "trois chien", "")):
        tableau.getCellByName(nom).setString(texte)
    cadre = d.createInstance("com.sun.star.text.TextFrame")
    t.insertTextContent(t.getEnd(), cadre, False)
    cadre.setString("Un cadres.")
    page = d.StyleFamilies["PageStyles"]["Standard"]
    page.HeaderIsOn = True
    page.HeaderText.setString("Une entêtes")
    forme = d.createInstance("com.sun.star.drawing.RectangleShape")
    taille = uno.createUnoStruct("com.sun.star.awt.Size"); taille.Width = taille.Height = 3000
    forme.setSize(taille)
    d.DrawPage.add(forme)
    forme.setString("Une formes")
    c = t.createTextCursorByRange(t.getEnd())
    champ = d.createInstance("com.sun.star.text.TextField.Author"); champ.IsFixed = True; champ.Content = "Jean Dupond"
    t.insertString(c, " Signé ", False); t.insertTextContent(c, champ, False); t.insertString(c, " et cachés", False)
    cherche = d.createSearchDescriptor(); cherche.SearchString = "cachés"
    d.findFirst(cherche).CharHidden = True
    recu, reponse = corriger(d, [("des chat", "des chats"), ("trois chien", "trois chiens"), ("cadres", "cadre"), ("entêtes", "entête"),
                                 ("formes", "forme"), ("Dupond", "Dupont"), ("texte", "texet"), ("Signé Jean", "Signés Jean")])
    print("   ", repr(recu and recu["texte"]))
    verifier("tableau, cadre, en-tête, forme", (tableau.getCellByName("A1").getString(), tableau.getCellByName("A2").getString(), cadre.getString(),
             page.HeaderText.getString(), forme.getString()), ("des chats", "trois chiens", "Un cadre.", "Une entête", "Une forme"))
    verifier("champ automatique intact, le reste corrigé", (reponse, champ.Content, "texet" in t.getString(), "Signés" in t.getString()), (FAIT, "Jean Dupond", True, True))
    verifier("texte caché laissé de côté", "caché" not in recu["texte"] and "cachés" in t.getString())
    d.CurrentController.select(sur(tableau.getCellByName("A2"), "chiens"))
    recu, _ = corriger(d, [])
    s = recu["selection"]
    verifier("sélection dans un tableau", recu["texte"][s["debut"] : s["debut"] + s["longueur"]], "chiens")
    cherche.SearchString = "après"
    d.CurrentController.select(d.findFirst(cherche))
    s = (recu := corriger(d, [])[0])["selection"]
    verifier("sélection dans le texte", recu["texte"][s["debut"] : s["debut"] + s["longueur"]], "après")
    d.CurrentController.select(d.findFirst(cherche).getEnd())
    verifier("simple curseur : tout le texte", "selection" not in corriger(d, [])[0])
    cherche.SearchString = "cadre"
    d.CurrentController.select(d.findFirst(cherche))
    s = (recu := corriger(d, [])[0])["selection"]
    verifier("sélection dans un cadre", recu["texte"][s["debut"] : s["debut"] + s["longueur"]], "cadre")
    d.CurrentController.select(tableau.getCellRangeByName("A1:A2"))
    verifier("cases sélectionnées seulement", corriger(d, [])[0]["texte"], "des chats\ntrois chiens")
    d.close(True)


# --- Writer : paragraphes réunis ou coupés, texte changé, suivi des modifications ---


def paragraphes():
    d = nouveau("swriter")
    t = d.Text
    t.setString("Un début\rde phrase.\rDeux idée. Trois idée.\rReste.")
    _, reponse = corriger(d, [("début\nde", "début de"), ("idée. Trois", "idées.\nTrois"), ("\nReste.", "")])
    verifier("paragraphes réunis, coupé, supprimé", (reponse, [p.getString() for p in parcourir(t)]), (FAIT, ["Un début de phrase.", "Deux idées.", "Trois idée."]))
    d.UndoManager.undo()
    verifier("annulé en une fois", t.getString().replace("\r\n", "\n"), "Un début\nde phrase.\nDeux idée. Trois idée.\nReste.")
    _, reponse = corriger(d, [("Trois idée", "Trois idées")], pendant=lambda: t.insertString(t.getStart(), "Titre\r", False))
    verifier("ailleurs dans le document, on peut écrire", (reponse, "Trois idées" in t.getString()), (FAIT, True))
    texte = lambda: t.getString()
    memoire = []
    _, reponse = corriger(d, [("phrase", "phrases"), ("Trois", "3")], pendant=lambda: (curseur(t, texte().index("Trois")).setString("!"), memoire.append(texte())))
    verifier("paragraphe modifié entre-temps : refus, rien n'est touché", (reponse["type"], texte() == memoire[0]), ("erreur", True))
    print("   ", reponse["message"])
    d.RecordChanges = True
    c = sur(t, "Reste"); c.setString("Restes")
    sur(t, "Titre").setString("")
    recu, reponse = corriger(d, [("Restes", "Reste"), ("phrase", "phrases")])
    verifier("suivi : le texte supprimé n'est pas envoyé", recu["texte"].split("\n")[-1], "Restes.")
    verifier("suivi : corrections enregistrées", (reponse, d.Redlines.createEnumeration().hasMoreElements(), "phrases" in texte()), (FAIT, True, True))
    print("   ", repr(recu["texte"]))
    verifier("suivi : résultat relu", corriger(d, [])[0]["texte"].split("\n")[-1], "Reste.")
    def encore():
        os.remove(os.path.join(faux, "recu.json"))
        lancer(d)
        verifier("une seule fenêtre par document", attendre("recu.json", 1), None)
    corriger(d, [], pendant=encore)
    _, reponse = corriger(d, [("phrase", "PHRASE")], pendant=lambda: d.close(True))
    verifier("document fermé entre-temps", reponse["type"] if reponse else None, "erreur")
    print("   ", reponse and reponse["message"])


# --- Impress ---


def impress():
    d = nouveau("simpress")
    diapo = d.DrawPages[0]
    diapo[0].setString("Des titre 😀 e\u0301t\ndeux ligne")
    g = diapo[0].createTextCursorByRange(diapo[0].getStart()); g.goRight(4, False); g.goRight(5, True); g.CharWeight = 150.0
    forme = d.createInstance("com.sun.star.drawing.TableShape"); forme.setSize(uno.createUnoStruct("com.sun.star.awt.Size", 3000, 3000)); diapo.add(forme)
    forme.Model.getCellByPosition(0, 0).setString("une cases")
    recu, reponse = corriger(d, [("Des titre", "Des titres"), ("ligne", "lignes"), ("cases", "case")])
    verifier("Impress : texte reçu", recu and recu["texte"], "Des titre 😀 e\u0301t\ndeux ligne\nune cases")
    verifier("Impress : corrigé", (reponse, diapo[0].getString(), forme.Model.getCellByPosition(0, 0).getString()), (FAIT, "Des titres 😀 e\u0301t\ndeux lignes", "une case"))
    verifier("Impress : gras gardé", aspect(diapo[0])[0][:2], [("Des ", *N), ("titres", *G)])
    d.UndoManager.undo()
    verifier("Impress : un seul Ctrl+Z", (diapo[0].getString(), forme.Model.getCellByPosition(0, 0).getString(), aspect(diapo[0])[0][:2]),
             ("Des titre 😀 e\u0301t\ndeux ligne", "une cases", [("Des ", *N), ("titre", *G)]))
    d.UndoManager.redo()
    verifier("Impress : rétabli", (diapo[0].getString(), forme.Model.getCellByPosition(0, 0).getString()), ("Des titres 😀 e\u0301t\ndeux lignes", "une case"))
    groupe = service("com.sun.star.drawing.ShapeCollection")
    for texte in ("un mots", "des autre"):
        rect = d.createInstance("com.sun.star.drawing.RectangleShape"); rect.setSize(uno.createUnoStruct("com.sun.star.awt.Size", 3000, 3000))
        diapo.add(rect); rect.setString(texte); groupe.add(rect)
    diapo.group(groupe)
    notes = [diapo.NotesPage[i] for i in range(diapo.NotesPage.Count) if diapo.NotesPage[i].ShapeType.endswith("NotesShape")]
    notes[0].setString("Mes note.")
    d.CurrentController.select(None)
    recu, reponse = corriger(d, [("un mots", "un mot"), ("autre", "autres"), ("note.", "notes.")])
    verifier("Impress : groupe et notes", (recu["texte"].split("\n")[3:], reponse, notes[0].getString()), (["un mots", "des autre", "Mes note."], FAIT, "Mes notes."))
    d.CurrentController.select(forme)
    verifier("Impress : forme sélectionnée seulement", corriger(d, [])[0]["texte"], "une case")
    _, reponse = corriger(d, [("case", "cas")], pendant=lambda: d.close(True))
    verifier("Impress : document fermé entre-temps", reponse and reponse["type"], "erreur")


# --- Calc ---


def calc():
    touche = uno.createUnoStruct("com.sun.star.awt.KeyEvent")
    touche.KeyCode, touche.Modifiers = 774, 3  # F7, Maj + Ctrl
    verifier("raccourci Ctrl+Maj+F7", service("com.sun.star.ui.GlobalAcceleratorConfiguration").getCommandByKeyEvent(touche), "org.panacee:corriger")
    d = nouveau("scalc")
    f = d.Sheets[0]
    f.getCellByPosition(1, 0).setString("des prix élevé\nligne deux")
    f.getCellByPosition(0, 2).setString("les total")
    f.getCellByPosition(0, 0).setFormula('="les "&"faute"')
    f.getCellByPosition(2, 0).setValue(12)
    recu, reponse = corriger(d, [("élevé", "élevés"), ("les total", "les totaux")])
    verifier("Calc : sans formules ni nombres", recu and recu["texte"], "des prix élevé\nligne deux\nles total")
    verifier("Calc : corrigé", (reponse, f.getCellByPosition(1, 0).getString(), f.getCellByPosition(0, 2).getString()), (FAIT, "des prix élevés\nligne deux", "les totaux"))
    if d.UndoManager.isUndoPossible():
        d.UndoManager.undo()
        verifier("Calc : un seul Ctrl+Z", (f.getCellByPosition(1, 0).getString(), f.getCellByPosition(0, 2).getString()), ("des prix élevé\nligne deux", "les total"))
    d.CurrentController.select(f.getCellRangeByName("A2:A9"))
    verifier("Calc : cases sélectionnées seulement", "ligne deux" not in corriger(d, [])[0]["texte"])
    d.close(True)


# --- La vraie fenêtre de Panacée, avec un moteur factice ---


def fenetre():
    with open(faux + "/panacee", "w") as fichier:
        fichier.write('#!/bin/sh\nprintf \'["%s","%s","%s"]\' "$@" > "$(dirname "$0")/mots.part"\nmv "$(dirname "$0")/mots.part" "$(dirname "$0")/mots.json"\n')
    os.chmod(faux + "/panacee", 0o755)
    d = nouveau("swriter")
    d.Text.setString("Une belle anticonstitutionnalité, non ?")
    d.CurrentController.ViewCursor.gotoStart(False)
    d.CurrentController.ViewCursor.goRight(14, False)
    lanceur.executeDispatch(d.CurrentController.Frame, "org.panacee:dictionnaires", "", 0, ())
    verifier("dictionnaires, sur le mot du curseur", attendre("mots.json", 5), ["--dictionnaire", "--", "anticonstitutionnalité"])
    d.close(True)
    with open(os.path.join(base, "donnees/panacee/programme"), "w") as fichier:
        fichier.write(faux + "/vrai\n")
    os.mkdir(faux + "/vrai")
    os.symlink(os.path.join(construit, "hote-essai"), faux + "/vrai/panacee-connecteur")
    d = nouveau("swriter")
    d.Text.setString("Les enfants a mangé.\n😀 Deux\u00a0pomme pour toi.")
    lancer(d)
    fin = time.time() + 15
    while "pommes" not in d.Text.getString() and time.time() < fin:
        time.sleep(0.1)
    verifier("vraie fenêtre", d.Text.getString().replace("\r\n", "\n"), "Les enfants ont mangé.\n😀 Deux\u00a0pommes pour toi.")


# --- Gros document ---


def gros():
    d = nouveau("swriter")
    d.Text.setString("\r".join("Le paragraphe numéro %d parle de choses et d'autres, sans aucune faute dedans." % i for i in range(5000)))
    debut = time.time()
    recu, reponse = corriger(d, [("numéro %d parle" % i, "numéro %d parlent" % i) for i in range(0, 5000, 10)])
    print("    5000 paragraphes, 500 corrections : %.1f s" % (time.time() - debut))
    verifier("gros document", (reponse, d.Text.getString().count("parlent")), (FAIT, 500))
    d.close(True)


try:
    globals()[partie]()
except Exception:
    traceback.print_exc()
    resultats.append(False)
print(f"{sum(resultats)} réussis sur {len(resultats)}")
try:
    bureau.terminate()
except Exception:
    pass
sys.exit(0 if all(resultats) else 1)
