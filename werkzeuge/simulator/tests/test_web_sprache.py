"""Sprachen der App (web/sprache.js): Wörterbücher vollständig, und jede Seite in jeder Sprache bei 390 px ohne deutschen Resttext,
ohne Überstehen oder Abschneiden und ohne JS-Fehler. Läuft im Simulator in einem Chrome ohne Fenster (ohne Chrome übersprungen);
SPRACHE_BILDER=<Ordner> für Bildschirmfotos, SPRACHE_CODES=fr,sv für eine Auswahl."""
import json
import os
import pathlib
import re
import shutil
import subprocess
import sys
import tempfile
import time
import unittest
import urllib.request

from test_web_herkunft import CHROME, HIER, SIM, frei

WERKZEUG = SIM.parent / "sprache"


class Woerterbuecher(unittest.TestCase):
    def test_vollstaendig_und_aktuell(self):
        r = subprocess.run([sys.executable, "-B", str(WERKZEUG / "sprache.py"), "pruefen"], capture_output=True, text=True, timeout=120)
        self.assertIn("\n0 Befunde", "\n" + r.stdout, r.stdout + r.stderr)


def deutsche_texte(code):
    """Deutsche Texte ohne Platzhalter, die in dieser Sprache anders heißen: Stehen sie auf der Seite, fehlt die Übersetzung."""
    d = json.loads((WERKZEUG / "texte" / f"{code}.json").read_text(encoding="utf-8"))
    anders = [k for k, v in d.items() if v and v != k and not re.search(r"\{|%", k) and len(k) > 2]
    glatt = lambda s: re.sub(r"\s+", " ", s).strip()
    # „eigen“: Wörter, die in dieser Sprache selbst so heißen (französisch „Journal“ für das Logbuch), sind kein Rest
    # „Simulator“ ist außerdem der WLAN-Name, den der Simulator meldet (Daten, kein Text der App)
    return {"fehlt": [glatt(k) for k in anders], "eigen": [glatt(v) for v in d.values()] + ["Simulator"]}


@unittest.skipUnless(os.path.exists(CHROME) and shutil.which("node"), "ohne Chrome oder node")
class Seiten(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        codes = os.environ.get("SPRACHE_CODES", "en,it,fr,sv").split(",")
        with tempfile.TemporaryDirectory() as t:
            shutil.copy(SIM / "daten/einstellungen.json", t)
            pathlib.Path(t, "deutsch.json").write_text(json.dumps({c: deutsche_texte(c) for c in codes}, ensure_ascii=False), encoding="utf-8")
            port = frei()
            sim = subprocess.Popen([sys.executable, "-B", str(SIM / "sim.py"), "--platine", "eigen", "--stufe", "3", "--an", "--port", str(port),
                                    "--link-port", "0", "--einstellungen", t + "/einstellungen.json"],
                                   stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
            try:
                for _ in range(150):
                    try:
                        urllib.request.urlopen(f"http://127.0.0.1:{port}/", timeout=1).close()
                        break
                    except OSError:
                        time.sleep(0.2)
                befehl = ["node", str(HIER / "sprache_cdp.mjs"), f"http://127.0.0.1:{port}/", CHROME, t + "/profil", t + "/deutsch.json"]
                if os.environ.get("SPRACHE_BILDER"):
                    os.makedirs(os.environ["SPRACHE_BILDER"], exist_ok=True)
                    befehl.append(os.environ["SPRACHE_BILDER"])
                r = subprocess.run(befehl, capture_output=True, text=True, timeout=500)
            finally:
                sim.terminate()
                sim.wait(10)
        if r.returncode:
            raise AssertionError(r.stderr)
        cls.bericht = json.loads(r.stdout)

    def pruefen(self, was):
        for code, b in self.bericht.items():
            with self.subTest(code):
                self.assertEqual({}, b[was], f"{code}: {json.dumps(b[was], ensure_ascii=False, indent=1)}")

    def test_sprache_folgt_der_maschine(self):
        for code, b in self.bericht.items():
            self.assertEqual(code, b["lang"])
            self.assertGreater(b["seiten"], 30)

    def test_kein_deutscher_rest(self):
        self.pruefen("rest")

    def test_nichts_abgeschnitten(self):
        self.pruefen("schmal")

    def test_keine_fehler(self):
        self.pruefen("fehler")


if __name__ == "__main__":
    unittest.main()
