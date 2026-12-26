#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Essai de bout en bout : vrai Thunderbird invisible, profil et dossier personnel jetables.

    python3 tests/thunderbird/essai.py build/panacee-thunderbird.xpi build/hote-essai [programme thunderbird] [--permanent]
"""
import json, os, pathlib, shutil, socket, subprocess, sys, tempfile, time

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parent.parent))
from marionette import Marionette, attendre

permanent = sys.argv[-1] == "--permanent"
if permanent:
    sys.argv.pop()
xpi, hote = (os.path.abspath(a) for a in sys.argv[1:3])
programme = sys.argv[3] if len(sys.argv) > 3 else "thunderbird"
base = tempfile.mkdtemp(prefix="panacee-thunderbird-")
hotes = pathlib.Path(base, ".mozilla/native-messaging-hosts")
hotes.mkdir(parents=True)
(hotes / "panacee.json").write_text(json.dumps({"name": "panacee", "description": "essai", "path": hote, "type": "stdio",
                                                "allowed_extensions": ["connecteur-thunderbird@panacee"]}, ensure_ascii=False))
profil = pathlib.Path(base, "profil")
profil.mkdir()
with socket.socket() as s:
    s.bind(("127.0.0.1", 0))
    port = s.getsockname()[1]
# Un compte factice : aucun serveur n'est joint.
reglages = {
    "marionette.port": port, "app.update.enabled": False, "datareporting.policy.dataSubmissionEnabled": False,
    "mail.shell.checkDefaultClient": False, "mail.provider.suppress_dialog_on_startup": True, "mailnews.start_page.enabled": False,
    "mail.accountmanager.accounts": "account1,account2", "mail.accountmanager.defaultaccount": "account1",
    "mail.accountmanager.localfoldersserver": "server2",
    "mail.account.account1.identities": "id1", "mail.account.account1.server": "server1", "mail.account.account2.server": "server2",
    "mail.server.server1.type": "pop3", "mail.server.server1.hostname": "exemple.invalid", "mail.server.server1.userName": "moi",
    "mail.server.server1.login_at_startup": False, "mail.server.server1.check_new_mail": False,
    "mail.server.server2.type": "none", "mail.server.server2.hostname": "Local Folders", "mail.server.server2.userName": "nobody",
    "mail.identity.id1.fullName": "Essai", "mail.identity.id1.useremail": "moi@exemple.invalid", "mail.identity.id1.valid": True,
    "mail.identity.id1.htmlSigText": "Signature : une pomme", "mail.identity.id1.sig_bottom": False,
}
(profil / "user.js").write_text("".join(f"user_pref({json.dumps(k)}, {json.dumps(v)});\n" for k, v in reglages.items()))

OUVRIR = """
const { MailServices } = ChromeUtils.importESModule("resource:///modules/MailServices.sys.mjs");
const p = Cc["@mozilla.org/messengercompose/composeparams;1"].createInstance(Ci.nsIMsgComposeParams);
p.composeFields = Cc["@mozilla.org/messengercompose/composefields;1"].createInstance(Ci.nsIMsgCompFields);
p.composeFields.subject = "Sujet";
p.composeFields.body = arguments[1];
p.format = arguments[0] ? Ci.nsIMsgCompFormat.HTML : Ci.nsIMsgCompFormat.PlainText;
p.type = Ci.nsIMsgCompType.New;
p.identity = MailServices.accounts.defaultAccount.defaultIdentity;
MailServices.compose.OpenComposeWindowWithParams(null, p);
"""
FENETRE = 'const w = Services.wm.getMostRecentWindow("msgcompose"); const d = w?.document.getElementById("messageEditor")?.contentDocument; '
CLIC = FENETRE + """
const { ExtensionParent } = ChromeUtils.importESModule("resource://gre/modules/ExtensionParent.sys.mjs");
const ext = WebExtensionPolicy.getByID("connecteur-thunderbird@panacee").extension;
ExtensionParent.apiManager.global.composeActionFor(ext).triggerAction(w);
"""

resultats = []
def verifier(nom, ok, detail=""):
    resultats.append(bool(ok))
    print(("ok     " if ok else "ÉCHEC  ") + nom + ("" if ok else f"\n   obtenu  {detail!r}"))


env = dict(os.environ, HOME=base, XDG_CONFIG_HOME=base + "/config", XDG_CACHE_HOME=base + "/cache", MOZ_HEADLESS="1",
           MOZ_REMOTE_ALLOW_SYSTEM_ACCESS="1")
journal = open(base + "/thunderbird.log", "w")
thunderbird = subprocess.Popen([programme, "--headless", "--no-remote", "--profile", str(profil), "--marionette",
                                "--remote-allow-system-access"], env=env, stdout=journal, stderr=journal)
try:
    m = Marionette(port)
    m("WebDriver:NewSession", capabilities={})
    m("Addon:Install", path=xpi, temporary=not permanent)
    if permanent:
        print("Installation permanente acceptée dans le profil temporaire.")
    m("Marionette:SetContext", value="chrome")
    corps = lambda: m.js(FENETRE + "return d?.body?.innerHTML || ''")
    texte = lambda: m.js(FENETRE + "return d.body.innerText")

    def ouvrir(html, contenu, repere):
        m.js(OUVRIR, html, contenu)
        attendre(lambda: repere in corps() and m.js(FENETRE + "return Boolean(w.document.querySelector('toolbarbutton[id*=panacee]'))"))
        time.sleep(0.5)

    def fermer():
        m.js(FENETRE + "w.gContentChanged = false; w.close()")
        attendre(lambda: not m.js(FENETRE + "return Boolean(w)"))

    def corriger(change="pommes"):
        m.js(CLIC)
        attendre(lambda: change in corps())
        time.sleep(0.4)
        return corps()

    ouvrir(True, "<p>Les enfants a mangé la <b>po</b>mme.</p><blockquote type=cite>une pomme</blockquote><p>Encore une pomme</p>", "Encore")
    apres = corriger("ont mangé")
    verifier("message HTML", "ont mangé" in apres and "Encore une pommes" in apres, apres)
    verifier("mise en forme conservée", "<b>po</b>mmes" in apres, apres)
    verifier("citation intacte", ">une pomme</blockquote>" in apres, apres)
    verifier("signature intacte", "Signature : une pomme<" in apres, apres)
    for _ in range(6):
        m.js(FENETRE + "w.document.getElementById('messageEditor').contentWindow.focus(); w.goDoCommand('cmd_undo')")
    verifier("annulation", "a mangé" in texte() and "pommes" not in texte(), texte())
    fermer()

    ouvrir(False, "Les enfants a mangé la pomme.\n> une pomme citée\nFin pomme", "Fin")
    apres = corriger()
    t = texte()
    verifier("message en texte brut", "ont mangé la pommes." in t and "Fin pommes" in t, t)
    verifier("citation en texte brut intacte", "> une pomme citée" in t and "Signature : une pomme" in t.replace("\u00a0", " "), t)
    fermer()

    ouvrir(True, "<p>Une pomme.</p><p>Une pomme gardée.</p>", "gardée")
    m.js(FENETRE + "const r = d.createRange(); r.selectNodeContents(d.querySelector('p')); const s = d.getSelection(); s.removeAllRanges(); s.addRange(r)")
    apres = corriger()
    verifier("sélection seule", "Une pommes.</p>" in apres and "Une pomme gardée" in apres, apres)
    fermer()

    ouvrir(True, "<p>Une pomme.</p>", "pomme")
    m.js(CLIC)
    time.sleep(0.25)
    m.js(FENETRE + "d.querySelector('p').textContent = 'Autre pomme.'")
    time.sleep(1.5)
    verifier("message modifié entre-temps : rien n'est écrasé", "Autre pomme." in corps(), corps())
    fermer()
finally:
    thunderbird.terminate()
    try:
        thunderbird.wait(10)
    except subprocess.TimeoutExpired:
        thunderbird.kill()
    if not resultats or not all(resultats):
        print("".join(l for l in open(base + "/thunderbird.log") if "anac" in l)[-3000:])
    shutil.rmtree(base, ignore_errors=True)
print(f"{sum(resultats)} réussis sur {len(resultats)}")
sys.exit(0 if resultats and all(resultats) else 1)
