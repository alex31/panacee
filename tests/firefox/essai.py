#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Essai de bout en bout : vrai Firefox invisible, profil et dossier personnel jetables.

    python3 tests/firefox/essai.py build/panacee-firefox.xpi build/hote-essai [--permanent]
"""
import functools, http.server, json, os, pathlib, shutil, socket, subprocess, sys, tempfile, threading, time

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parent.parent))
from marionette import Marionette, attendre

permanent = sys.argv[-1] == "--permanent"
if permanent:
    sys.argv.pop()
xpi, hote = (os.path.abspath(a) for a in sys.argv[1:3])
ici = pathlib.Path(__file__).parent
base = tempfile.mkdtemp(prefix="panacee-firefox-")


CLIC = """
const { ExtensionParent } = ChromeUtils.importESModule("resource://gre/modules/ExtensionParent.sys.mjs");
const ext = WebExtensionPolicy.getByID("connecteur-firefox@panacee").extension;
ExtensionParent.apiManager.global.browserActionFor(ext).triggerAction(window);
"""

# Remplace le service de notifications : rien ne s'affiche, les messages sont gardés pour l'essai.
ALERTES = """
const garder = (texte) => Services.prefs.setStringPref("panacee.essai", JSON.stringify([...JSON.parse(Services.prefs.getStringPref("panacee.essai", "[]")), texte]));
const service = { QueryInterface: ChromeUtils.generateQI(["nsIAlertsService"]), showAlert(a) { garder(a.text); }, closeAlert() {} };
Components.manager.QueryInterface(Ci.nsIComponentRegistrar).registerFactory(
  Services.uuid.generateUUID(), "", "@mozilla.org/alerts-service;1", { createInstance: (iid) => service.QueryInterface(iid) });
"""
LIRE_ALERTES = 'return JSON.parse(Services.prefs.getStringPref("panacee.essai", "[]"))'

resultats = []
def verifier(nom, obtenu, attendu):
    ok = obtenu == attendu
    resultats.append(ok)
    print(("ok     " if ok else "ÉCHEC  ") + nom + ("" if ok else f"\n   obtenu  {obtenu!r}\n   attendu {attendu!r}"))


env = dict(os.environ, HOME=base, XDG_CONFIG_HOME=base + "/config", XDG_CACHE_HOME=base + "/cache", MOZ_HEADLESS="1",
           MOZ_REMOTE_ALLOW_SYSTEM_ACCESS="1")
hotes = pathlib.Path(base, ".mozilla/native-messaging-hosts")
hotes.mkdir(parents=True)
def relier(programme):
    (hotes / "panacee.json").write_text(json.dumps({"name": "panacee", "description": "essai", "path": programme, "type": "stdio",
                                                    "allowed_extensions": ["connecteur-firefox@panacee"]}, ensure_ascii=False))
relier(hote)
profil = pathlib.Path(base, "profil")
profil.mkdir()
with socket.socket() as s:
    s.bind(("127.0.0.1", 0))
    port = s.getsockname()[1]
(profil / "user.js").write_text(f'user_pref("marionette.port", {port});\nuser_pref("browser.shell.checkDefaultBrowser", false);\n'
                                'user_pref("datareporting.policy.dataSubmissionEnabled", false);\nuser_pref("app.update.enabled", false);\n')

class Muet(http.server.SimpleHTTPRequestHandler):
    def log_message(self, *a): pass
serveur = http.server.ThreadingHTTPServer(("127.0.0.1", 0), functools.partial(Muet, directory=str(ici)))
threading.Thread(target=serveur.serve_forever, daemon=True).start()
url = f"http://127.0.0.1:{serveur.server_port}/page.html"

journal = open(base + "/firefox.log", "w")
firefox = subprocess.Popen(["firefox", "--headless", "--no-remote", "--profile", str(profil), "--marionette",
                            "--remote-allow-system-access"], env=env, stdout=journal, stderr=journal)
try:
    m = Marionette(port)
    m("WebDriver:NewSession", capabilities={})
    m("Addon:Install", path=xpi, temporary=not permanent)
    if permanent:
        print("Installation permanente acceptée dans le profil temporaire.")
    m("WebDriver:Navigate", url=url)
    m.chrome(ALERTES)

    def corriger(champ, lire, change):
        m.js(f"document.getElementById('{champ}').focus()")
        m.chrome(CLIC)
        attendre(lambda: change in (m.js(lire) or ""))
        time.sleep(0.4)
        return m.js(lire)

    verifier("zone de texte", corriger("zone", "return zone.value", "pommes"),
             "Les enfants ont mangé la pommes.\nUne pommes.")
    m.js("zone.focus(); document.execCommand('undo')")
    verifier("annulation dans la zone de texte", m.js("return zone.value"), "Les enfants a mangé la pomme.\nUne pomme.")
    verifier("champ d'une ligne", corriger("ligne", "return ligne.value", "ont"), "Il ont mangé.")
    verifier("champ contrôlé par la page", corriger("react", "return react.value", "pommes"), "Une pommes.")
    verifier("éditeur riche, mise en forme et citation conservées",
             " ".join(corriger("riche", "return riche.innerHTML", "pommes").split()),
             '<div>Ils <b>ont mangé</b> une <i>belle pommes</i>.</div><div><br></div> '
             '<div>Encore&nbsp;: une po<u>mmes</u> ici</div> <blockquote type="cite">Citation : une pomme.</blockquote>')
    verifier("éditeur à modèle", corriger("controle", "return controle.innerHTML", "pommes"),
             "<p>Une pommes rouge et une pommes verte.</p>")
    # Seule la partie sélectionnée est corrigée.
    m.js("zone.value = 'Une pomme.\\nUne pomme citée.'; zone.focus(); zone.setSelectionRange(0, 10)")
    m.chrome(CLIC)
    attendre(lambda: "pommes" in m.js("return zone.value"))
    time.sleep(0.4)
    verifier("sélection dans une zone de texte", m.js("return zone.value"), "Une pommes.\nUne pomme citée.")
    m.js("""riche.innerHTML = '<div>Une pomme <b>rouge</b>.</div><div>Une pomme citée.</div>'; riche.focus();
            const p = document.createRange(); p.setStart(riche.firstChild.firstChild, 0); p.setEnd(riche.firstChild, 3);
            document.getSelection().removeAllRanges(); document.getSelection().addRange(p);""")
    m.chrome(CLIC)
    attendre(lambda: "pommes" in m.js("return riche.innerHTML"))
    time.sleep(0.4)
    verifier("sélection dans un éditeur riche", m.js("return riche.innerHTML").replace("&nbsp;", " "),
             "<div>Une pommes <b>rouge</b>.</div><div>Une pomme citée.</div>")
    m.js("cadre.focus(); cadre.contentDocument.body.focus()")
    m.chrome(CLIC)
    lire = "return cadre.contentDocument.body.innerHTML"
    attendre(lambda: "pommes" in m.js(lire))
    verifier("cadre", m.js(lire).strip(), "<p>Une pommes.</p>")
    time.sleep(0.5)

    m.js("secret.focus()")
    m.chrome(CLIC)
    time.sleep(1.5)
    verifier("mot de passe jamais lu", m.js("return secret.value"), "pomme")

    verifier("aucune fausse alerte jusqu'ici", m.chrome(LIRE_ALERTES), ["Ce type de champ ne se corrige pas."])

    # Un programme qui s'arrête aussitôt, comme celui qu'AppArmor refuse de lancer.
    relier("/usr/bin/false")
    m.js("zone.focus()")
    m.chrome(CLIC)
    attendre(lambda: len(m.chrome(LIRE_ALERTES)) > 1)
    verifier("Panacée ne démarre pas : un message le dit", [a[:24] for a in m.chrome(LIRE_ALERTES)[1:]], ["Panacée n'a pas démarré."])
    relier(hote)

    m.js("zone.value = 'Une pomme.'; zone.focus()")
    m.chrome(CLIC)
    time.sleep(0.25)
    m.js("zone.value = 'Autre pomme.'")
    time.sleep(1.5)
    verifier("champ modifié entre-temps : rien n'est écrasé", m.js("return zone.value"), "Autre pomme.")
finally:
    firefox.terminate()
    try:
        firefox.wait(10)
    except subprocess.TimeoutExpired:
        firefox.kill()
    if not resultats or not all(resultats):
        print("".join(l for l in open(base + "/firefox.log") if "panac" in l.lower() or "Panac" in l)[-3000:])
    shutil.rmtree(base, ignore_errors=True)
print(f"{sum(resultats)} réussis sur {len(resultats)}")
sys.exit(0 if resultats and all(resultats) else 1)
