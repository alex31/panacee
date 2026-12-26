# SPDX-License-Identifier: GPL-3.0-or-later
"""Pilote Claws Mail et Panacée par l'accessibilité (voir essai.sh)."""
import os, subprocess, sys, time

import gi
gi.require_version("Atspi", "2.0")
from gi.repository import Atspi

base = sys.argv[1]
Atspi.init()


def parcourir(noeud, profondeur=0):
    yield noeud
    if profondeur < 25:
        for i in range(min(noeud.get_child_count(), 200)):
            enfant = noeud.get_child_at_index(i)
            if enfant:
                yield from parcourir(enfant, profondeur + 1)


def chercher(application, condition, delai=12):
    fin = time.time() + delai
    while time.time() < fin:
        bureau = Atspi.get_desktop(0)
        for i in range(bureau.get_child_count()):
            a = bureau.get_child_at_index(i)
            try:
                if a and application in (a.get_name() or "").lower():
                    for n in parcourir(a):
                        if condition(n):
                            return n
            except gi.repository.GLib.Error:
                pass
        time.sleep(0.2)
    return None


def arbre():
    bureau = Atspi.get_desktop(0)
    for i in range(bureau.get_child_count()):
        a = bureau.get_child_at_index(i)
        print("  APP", a.get_name())
        for n in parcourir(a):
            if n.get_name():
                print("   ", n.get_role_name(), repr(n.get_name()[:60]))


resultats = []
def verifier(nom, ok, detail=""):
    resultats.append(bool(ok))
    print(("ok     " if ok else "ÉCHEC  ") + nom + ("" if ok else f"\n   obtenu {detail!r}"), flush=True)


def lire(n):
    return Atspi.Text.get_text(n, 0, Atspi.Text.get_character_count(n))


def bouton(nom):
    return lambda n: n.get_role_name() in ("push button", "button", "menu item") and (n.get_name() or "").startswith(nom)


claws = subprocess.Popen(["claws-mail", "--compose-from-file", base + "/message.txt"])
try:
    corps = chercher("claws", lambda n: n.get_role_name() == "text" and "Les fleurs" in (lire(n) or ""))
    if not corps:
        arbre()
    verifier("fenêtre de rédaction", corps)
    avant = lire(corps)
    editer = chercher("claws", lambda n: n.get_role_name() == "menu item" and any(m in (n.get_name() or "") for m in ("programme externe", "external editor")))
    verifier("commande « éditeur externe »", editer)
    Atspi.Action.do_action(editer, 0)

    accepter = bouton("Tout accepter (")
    tout = chercher("panac", lambda n: accepter(n)
                    and n.get_state_set().contains(Atspi.StateType.SHOWING)
                    and n.get_state_set().contains(Atspi.StateType.ENABLED))
    if not tout:
        arbre()
    verifier("l’aperçu permet de tout accepter", tout)
    verifier("la relecture est disponible", chercher("panac", bouton("Passer en revue")))
    verifier("Claws Mail garde le texte pendant la correction", lire(corps) == avant, lire(corps))
    verifier("Claws Mail bloque la saisie", not corps.get_state_set().contains(Atspi.StateType.SENSITIVE))
    Atspi.Action.do_action(tout, 0)
    time.sleep(0.5)
    retour = chercher("panac", bouton("Remplacer dans Claws Mail"))
    verifier("bouton de retour", retour)
    Atspi.Action.do_action(retour, 0)
    fin = time.time() + 6
    while lire(corps) == avant and time.time() < fin:
        time.sleep(0.2)
    time.sleep(0.5)
    apres = lire(corps)
    verifier("texte corrigé", "étaient très contents" in " ".join(apres.split()) and "fleurs étaient belles" in apres, apres)
    verifier("citation intacte", "> Les enfants était là." in apres and "Untel <u@exemple.invalid> a écrit :" in apres, apres)
    verifier("rien d'autre ne change", " ".join(apres.split()) == " ".join(avant.split()).replace("maison était", "maison étaient").replace("fleurs était", "fleurs étaient"), apres)
    verifier("Claws Mail rend la main", corps.get_state_set().contains(Atspi.StateType.SENSITIVE))

    # Panacée s'arrête brutalement : le message doit rester entier.
    Atspi.Action.do_action(editer, 0)
    # Le message déjà corrigé peut n'avoir aucune suggestion à afficher.
    retour = chercher("panac", bouton("Remplacer dans Claws Mail"))
    pid = retour.get_process_id()
    if not os.path.samefile(f"/proc/{pid}/exe", os.environ["PANACEE_ESSAI"]):
        raise RuntimeError("Le processus trouvé ne correspond pas au binaire de test.")
    os.kill(pid, 9)
    fermer = chercher("claws", lambda n: n.get_role_name() in ("push button", "button") and n.get_name() in ("Fermer", "Close", "OK", "Valider", "_Fermer"), 5)
    if fermer:
        Atspi.Action.do_action(fermer, 0)
    time.sleep(1)
    verifier("arrêt brutal de Panacée : message intact", lire(corps) == apres, lire(corps))
    verifier("arrêt brutal : Claws Mail rend la main", chercher("claws", lambda n: n == corps and n.get_state_set().contains(Atspi.StateType.SENSITIVE), 5))
finally:
    claws.terminate()
print(f"{sum(resultats)} réussis sur {len(resultats)}", flush=True)
