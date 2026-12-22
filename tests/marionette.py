# SPDX-License-Identifier: GPL-3.0-or-later
"""Pilotage de Firefox ou de Thunderbird par leur interface d'essai."""
import json, socket, time


class Marionette:
    def __init__(self, port):
        for _ in range(150):
            try:
                self.s = socket.create_connection(("127.0.0.1", port), timeout=30)
                break
            except OSError:
                time.sleep(0.2)
        else:
            raise SystemExit("L'application n'a pas démarré")
        self.f, self.n = self.s.makefile("rb"), 0
        self._lire()

    def _lire(self):
        taille = b""
        while not taille.endswith(b":"):
            c = self.f.read(1)
            if not c:
                raise SystemExit("L'application s'est arrêtée")
            taille += c
        return json.loads(self.f.read(int(taille[:-1])))

    def __call__(self, nom, **params):
        self.n += 1
        m = json.dumps([0, self.n, nom, params]).encode()
        self.s.sendall(b"%d:%s" % (len(m), m))
        _, _, err, res = self._lire()
        if err:
            raise RuntimeError(f"{nom} : {err['message']}")
        return res

    def js(self, script, *args):
        return self("WebDriver:ExecuteScript", script=script, args=list(args), sandbox=None).get("value")

    def chrome(self, script):
        self("Marionette:SetContext", value="chrome")
        try:
            return self.js(script)
        finally:
            self("Marionette:SetContext", value="content")


def attendre(condition, delai=8):
    fin = time.time() + delai
    while time.time() < fin:
        v = condition()
        if v:
            return v
        time.sleep(0.05)
    return condition()
