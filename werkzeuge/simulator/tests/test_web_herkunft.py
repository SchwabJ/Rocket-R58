"""Bei eigener Software kommen alle Werte aus unserem Regler: Die Wörter aus der Zeit des Mitlesens (belegt, wahrscheinlich,
Hypothese, abgeleitet …) stehen dann nirgends. Nur beim Mithören an Rockets Software dürfen sie bleiben.
Läuft im Simulator in einem Chrome ohne Fenster (ohne Chrome übersprungen); HERKUNFT_BILDER=<Ordner> für Bildschirmfotos."""
import json
import os
import pathlib
import re
import shutil
import socket
import subprocess
import sys
import tempfile
import time
import unittest
import urllib.request

HIER = pathlib.Path(__file__).resolve().parent
SIM = HIER.parent
WURZEL = SIM.parents[1]
CHROME = os.environ.get("CHROME", "/Applications/Google Chrome.app/Contents/MacOS/Google Chrome")
# „kennlinie_belegt“ ist ein Name der API, kein Status
WORT = re.compile(r"(?<![\w])(un)?(wahrscheinlich|hypothese|belegte?[rnms]?|beleg|abgeleitete?[rnms]?)(?![\w])", re.I)


def funde(name, text):
    return [f"{name}: …{text[max(0, m.start() - 50):m.end() + 30]}…".replace("\n", " ") for m in WORT.finditer(text)]


def frei():
    with socket.socket() as s:
        s.bind(("127.0.0.1", 0))
        return s.getsockname()[1]


def lauf(*schalter):
    with tempfile.TemporaryDirectory() as t:
        shutil.copy(SIM / "daten/einstellungen.json", t)
        port = frei()
        sim = subprocess.Popen([sys.executable, "-B", str(SIM / "sim.py"), *schalter, "--stufe", "3", "--an", "--port", str(port), "--link-port", "0",
                                "--einstellungen", t + "/einstellungen.json"], stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        try:
            for _ in range(150):
                try:
                    urllib.request.urlopen(f"http://127.0.0.1:{port}/", timeout=1).close()
                    break
                except OSError:
                    time.sleep(0.2)
            befehl = ["node", str(HIER / "seiten_cdp.mjs"), f"http://127.0.0.1:{port}/", CHROME, t + "/profil"]
            if os.environ.get("HERKUNFT_BILDER") and "--platine" in schalter:
                befehl.append(os.environ["HERKUNFT_BILDER"])
            r = subprocess.run(befehl, capture_output=True, text=True, timeout=300)
        finally:
            sim.terminate()
            sim.wait(10)
    if r.returncode:
        raise AssertionError(r.stderr)
    return json.loads(r.stdout)


class Texte(unittest.TestCase):
    def test_eingebautes_handbuch(self):
        d = (WURZEL / "firmware/n/web/daten/handbuch.json").read_text(encoding="utf-8")
        self.assertEqual([], funde("handbuch.json", d))

    def test_saetze_des_esp_bei_eigener_software(self):
        for name in ("n_fehler_hilfe.c", "n_diag.c"):
            src = (WURZEL / "firmware/n/components/n_kern/src" / name).read_text(encoding="utf-8")
            self.assertEqual([], [f for s in re.findall(r'"(?:[^"\\\n]|\\.)*"', src) for f in funde(name, s)])


@unittest.skipUnless(os.path.exists(CHROME) and shutil.which("node"), "ohne Chrome oder node")
class Seiten(unittest.TestCase):
    def pruefe(self, a):
        self.assertEqual([], [f for n, t in a["seiten"].items() for f in funde(n, t)][:30])
        self.assertEqual([], a["fehler"])
        werte = a["seiten"]["technik"]
        self.assertIn("kessel.kaffee.ist", werte)
        self.assertNotIn("Quelle", werte.split("Alle Werte", 1)[1].split("Journal", 1)[0])

    def test_originalplatine_mit_eigener_software(self):
        self.pruefe(lauf("--platine", "eigen"))

    def test_ersatzplatine(self):
        self.pruefe(lauf("--regel"))


if __name__ == "__main__":
    unittest.main()
