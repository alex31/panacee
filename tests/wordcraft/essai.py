#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Essai de bout en bout : la fenêtre de Panacée (moteur factice) corrige un vrai WordCraft.

    tests/wordcraft/essai.py build

WordCraft tourne sur un écran invisible, avec des réglages jetables : ni l'écran, ni les documents,
ni les réglages de l'utilisateur ne sont touchés. Il faut wordcraft, kwin_wayland et dbus-run-session.
"""
import json
import os
import shutil
import signal
import socket
import subprocess
import sys
import tempfile
import threading
import time
from pathlib import Path

HOST = Path(sys.argv[1] if len(sys.argv) > 1 else "build").resolve() / "hote-essai"
failures = 0


def check(name, condition, detail=""):
    global failures
    failures += not condition
    print(("ok     " if condition else "ÉCHEC  ") + name + ("" if condition else f" : {detail}"), flush=True)


class WordCraft:
    def __init__(self, folder):
        self.profile = folder / "wordcraft"
        self.profile.mkdir(mode=0o700)
        (self.profile / "config.toml").write_text(
            "schema_version = 1\n[integrations]\nallowAgentControl = true\nconnectAgents = true\ncontrolPort = 0\n")
        self.runtime = Path(tempfile.mkdtemp(prefix="wc-", dir=os.environ.get("XDG_RUNTIME_DIR")))
        self.env = dict(os.environ, WORDCRAFT_PROFILE_DIR=str(self.profile), XDG_RUNTIME_DIR=str(self.runtime),
                        XDG_CONFIG_HOME=str(folder / "config"), XDG_CACHE_HOME=str(folder / "cache"),
                        XDG_DATA_HOME=str(folder / "donnees"), XDG_CURRENT_DESKTOP="essai")
        for name in ("DISPLAY", "WAYLAND_DISPLAY", "DBUS_SESSION_BUS_ADDRESS"):
            self.env.pop(name, None)
        self.log = open(folder / "wordcraft.log", "w")
        self.process = subprocess.Popen(
            ["dbus-run-session", "--", "kwin_wayland", "--virtual", "--no-lockscreen", "--no-global-shortcuts",
             "--socket", "wc-essai", "--exit-with-session", "wordcraft"],
            env=self.env, stdout=self.log, stderr=self.log, start_new_session=True)
        place = self.profile / "agent-connection.json"
        for _ in range(200):
            if place.exists():
                break
            time.sleep(0.1)
        where = json.loads(place.read_text())
        connection = socket.create_connection(("127.0.0.1", where["port"]), 5)
        connection.settimeout(20)
        self.stream = connection.makefile("rw", encoding="utf-8", newline="\n")
        self.ask("auth", token=Path(where["tokenFile"]).read_text().strip())

    def ask(self, method, **params):
        self.stream.write(json.dumps({"id": 1, "method": method, "params": params}) + "\n")
        self.stream.flush()
        reply = json.loads(self.stream.readline())
        if not reply["ok"]:
            raise RuntimeError(f"{method} {params} : {reply['error']}")
        return reply["result"]

    def do(self, command, **params):
        return self.ask("engine.execute", command=command, params=params)

    def select(self, path, start, end=None, story="body"):
        place = {"story": story, "path": path}
        self.do("select.range", anchor=place | {"off": start}, focus=place | {"off": start if end is None else end})

    def write(self, text):
        self.do("text.insert", text=text, raw=True, paragraphs="\n" in text)

    def paragraph(self, path, story="body"):
        return self.do("document.paragraph", path=path, story=story)["paragraph"]

    def depth(self):
        return self.do("edit.undoHistory")["depth"]

    def stop(self):
        try:
            self.ask("app.quit", force=True)
        except (OSError, ValueError, RuntimeError):
            pass

    def close(self):
        self.stop()
        try:
            self.process.wait(8)
        except subprocess.TimeoutExpired:
            os.killpg(self.process.pid, signal.SIGTERM)
            self.process.wait(8)
        self.log.close()
        shutil.rmtree(self.runtime, ignore_errors=True)


def correct(word, meanwhile=None, env=None):
    """Lance Panacée sur le document ouvert ; rend le texte reçu et la fin de l'histoire."""
    panacee = subprocess.Popen([HOST, "--wordcraft"], env=dict(env or word.env, QT_QPA_PLATFORM="offscreen"),
                               stdout=subprocess.PIPE, stderr=subprocess.DEVNULL, text=True)
    guard = threading.Timer(30, panacee.kill)
    guard.start()
    first = panacee.stdout.readline()
    if meanwhile:
        meanwhile()
    end = panacee.stdout.read().strip()
    panacee.wait()
    guard.cancel()
    if not end:
        end = f"Panacée s'est arrêtée sans répondre (code {panacee.returncode})"
    return (json.loads(first), end) if first.startswith("{") else ({}, first + end)


def main(folder):
    word = WordCraft(folder)
    try:
        received, end = correct(word)
        check("sans document ouvert : message clair", "Ouvrez d'abord un document" in end, end)

        word.do("file.new")
        word.write("Les pomme verte a mangé.\nUne pomme et 🍎 été.\nLes gros chats noirs.\nFin.")
        word.select([0], 4, 9)
        word.do("format.bold")
        word.select([0], 9)
        word.do("references.footnote", text="Une pomme en note.")
        note = {"part": word.ask("document.inspect")["parts"][0]["id"]}
        word.select([1], 9)
        word.do("text.lineBreak")
        word.select([3], 4)
        word.do("insert.table", rows=1, cols=2)
        word.select([4, 0, 0, 0], 0)
        word.write("Deux pomme\nTrois pomme")
        word.do("review.trackChanges", value=True)
        word.select([2], 3, 8)
        word.write("")
        word.do("review.trackChanges", value=False)
        word.select([3], 1)
        before = [word.paragraph([i]) for i in range(4)]
        depth = word.depth()

        started = time.monotonic()
        received, end = correct(word)
        check("aller et retour", end == "fait", end)
        check(f"en moins de 5 s ({time.monotonic() - started:.1f} s)", time.monotonic() - started < 5)
        check("texte reçu", received.get("texte") == "Les pomme verte a mangé.\nUne pomme\n et 🍎 été.\nLes chats noirs.\nFin.\n"
              "Deux pomme\nTrois pomme\n\n Une pomme en note.", received)
        first = word.paragraph([0])
        check("corrigé, note en place", first["text"] == "Les pommes\ufffc verte ont mangé.", first["text"])
        bold = [run["len"] for run in first["runs"] if run.get("props", {}).get("bold")]
        check("le mot corrigé reste en gras", sum(bold[:1]) >= 6, first["runs"])
        check("saut de ligne et emoji gardés", word.paragraph([1])["text"] == "Une pommes\n et 🍎 été.", word.paragraph([1])["text"])
        check("texte supprimé en suivi gardé", word.paragraph([2]) == before[2], word.paragraph([2]))
        check("tableau", [word.paragraph([4, 0, 0, k])["text"] for k in (0, 1)] == ["Deux pommes", "Trois pommes"])
        check("note de bas de page", word.paragraph([0], note)["text"].endswith(" Une pommes en note."), word.paragraph([0], note))
        selection = word.ask("document.inspect")["selection"]["anchor"]
        check("curseur rendu", (selection["path"], selection["off"]) == ([3], 1), selection)
        word.do("edit.undoTo", count=word.depth() - depth)
        check("tout s'annule", [word.paragraph([i]) for i in range(4)] == before)

        word.select([1], 0, 9)
        received, end = correct(word)
        check("sélection seule", end == "fait" and word.paragraph([1])["text"].startswith("Une pommes")
              and word.paragraph([0]) == before[0] and received.get("longueur") == 9, (received, end))
        word.do("edit.undo")

        def elsewhere():
            word.select([3], 0)
            word.write("La vraie ")
        word.select([3], 1)
        received, end = correct(word, elsewhere)
        check("modifié ailleurs pendant la correction : corrigé quand même",
              end == "fait" and word.paragraph([0])["text"].startswith("Les pommes"), end)
        word.do("edit.undoTo", count=word.depth() - depth)

        def here():
            word.select([0], 0, 3)
            word.write("Mes")
        received, end = correct(word, here)
        check("modifié au même endroit : rien n'est écrit", "a changé entre-temps" in end and word.depth() == depth + 1
              and word.paragraph([0])["text"].startswith("Mes pomme\ufffc"), end)
        word.do("edit.undo")
        word.select([0], 1)  # l'annulation a remis la sélection

        word.do("review.restrict", mode="readOnly")
        received, end = correct(word)
        check("document protégé : refusé sans rien changer", "refusé" in end and word.paragraph([0]) == before[0], end)
        word.do("review.restrict", stop=True)

        word.do("file.new")
        word.write("\n".join(f"Ligne {i} : une pomme." for i in range(100)))
        started = time.monotonic()
        received, end = correct(word)
        check(f"100 corrections d'un coup ({time.monotonic() - started:.1f} s)",
              end == "fait" and word.paragraph([99])["text"] == "Ligne 99 : une pommes.", end)

        word.do("file.new")
        word.write("\n".join(f"Ligne {i} : une pomme." for i in range(2100)))
        received, end = correct(word)
        check("très long document : demande une sélection", "sélectionnez" in end, end)
        place = {"story": "body", "off": 0}
        word.do("select.range", anchor=place | {"path": [2050]}, focus=place | {"path": [2052]})
        received, end = correct(word)
        check("très long document : sélection corrigée", end == "fait" and word.paragraph([2051])["text"].endswith("pommes.")
              and word.paragraph([2049])["text"].endswith("pomme."), end)

        word.do("file.new")

        word.do("review.trackChanges", value=True)
        word.do("select.all")
        word.write("Une pomme.")
        word.do("review.acceptAll")
        received, end = correct(word)
        changes = [(c["kind"], c.get("text")) for c in word.do("review.changes")]
        check("suivi des modifications : la correction y figure", end == "fait" and ("insert", "s") in changes, (end, changes))

        received, end = correct(word, word.stop)
        check("WordCraft fermé pendant la correction", "a été fermé" in end, end)
        received, end = correct(word)
        check("WordCraft absent : explique la case à cocher", "Let AI agents use this window" in end, end)
    finally:
        word.close()


if __name__ == "__main__":
    with tempfile.TemporaryDirectory(prefix="panacee-wordcraft-") as name:
        main(Path(name))
    print("Tout est bon." if not failures else f"{failures} échec(s).")
    sys.exit(bool(failures))
