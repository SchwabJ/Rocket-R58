"""Vorbrühen in der App: eigene Stelle im Reiter „Kaffee“, nicht mehr in „Wasser und Bezug“, und nur, wenn die Hauptplatine es
kann. Läuft im Simulator mit eigener Software auf der Originalplatine in einem Chrome ohne Fenster (ohne Chrome übersprungen).
Mit VORBRUEHEN_BILDER=<Ordner> entstehen Bildschirmfotos."""
import json
import os
import pathlib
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
CHROME = os.environ.get("CHROME", "/Applications/Google Chrome.app/Contents/MacOS/Google Chrome")


def frei():
    with socket.socket() as s:
        s.bind(("127.0.0.1", 0))
        return s.getsockname()[1]


@unittest.skipUnless(os.path.exists(CHROME) and shutil.which("node"), "ohne Chrome oder node")
class Vorbruehen(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        with tempfile.TemporaryDirectory() as t:
            shutil.copy(SIM / "daten/einstellungen.json", t)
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
                befehl = ["node", str(HIER / "vorbruehen_cdp.mjs"), f"http://127.0.0.1:{port}/", CHROME, t + "/profil"]
                if os.environ.get("VORBRUEHEN_BILDER"):
                    befehl.append(os.environ["VORBRUEHEN_BILDER"])
                r = subprocess.run(befehl, capture_output=True, text=True, timeout=200)
            finally:
                sim.terminate()
                sim.wait(10)
        if r.returncode:
            raise AssertionError(r.stderr)
        cls.a = json.loads(r.stdout.replace("\\u00a0", " ").replace("\u00a0", " "))

    def test_startseite_zeigt_vorbruehen_statt_null(self):
        v, s = self.a["shotVorbrueht"], self.a["shot"]
        self.assertEqual(v["timer"], "Vorbrühen")
        self.assertIn("Vorbrühen", v["text"])
        self.assertNotIn("Sekunden", v["text"])
        self.assertTrue(self.a["gezaehlt"])
        self.assertRegex(s["timer"], r"^\d+$")
        self.assertNotIn("Vorbrühen", s["text"])

    def test_zeile_im_reiter_kaffee(self):
        self.assertIn("Vorbrühen", self.a["kaffee"]["zeile"] or "")
        self.assertIsNone(self.a["logbuch"]["zeile"], "die Bezüge zeigen keine Einstellungen")
        self.assertIn("Aus", self.a["kaffee"]["zeile"])
        self.assertIn("2,2 s", self.a["kaffeeAn"]["zeile"])

    def test_zeiten_nur_wenn_eingeschaltet(self):
        aus, an = self.a["vorbrAus"], self.a["vorbrAn"]
        self.assertEqual(0, aus["stepper"])
        self.assertNotIn("Pumpe an", aus["text"])
        self.assertEqual(2, an["stepper"])
        for t in ("Pumpe an", "2,0 s", "Pause", "3,0 s"):
            self.assertIn(t, an["text"])
        self.assertNotIn("ms", an["text"].split())

    def test_tippen_und_halten(self):
        self.assertEqual(2200, self.a["ms"])
        self.assertIn("2,2 s", self.a["nachTipp"]["text"])
        self.assertGreater(self.a["pause"], 3300)
        self.assertNotIn("3,0 s", self.a["haltend"], "die Zahl läuft beim Halten nicht mit")

    def test_nicht_mehr_bei_wasser_und_bezug(self):
        self.assertIn("Höchstdauer eines Bezugs", self.a["wasser"]["text"])
        self.assertNotIn("Vorbrüh", self.a["wasser"]["text"])

    def test_alte_hauptplatine_zeigt_nichts_davon(self):
        self.assertIsNone(self.a["altKaffee"]["zeile"])
        self.assertNotIn("Vorbrüh", self.a["altKaffee"]["text"])
        self.assertEqual(0, self.a["altSeite"]["stepper"])
        self.assertNotIn("0 s", self.a["altSeite"]["text"])

    def test_unbekanntes_erscheint_nirgends(self):
        t = self.a["altWasser"]["text"]
        self.assertIn("Höchstdauer eines Bezugs", t)
        self.assertNotIn("Füllstandssonde", t)
        self.assertNotIn("0 bis 0", t)
        for name in ("wasser", "altWasser"):
            self.assertEqual([], self.a[name]["leereKoepfe"], name)

    def test_keine_fehler(self):
        self.assertEqual([], self.a["fehler"])


if __name__ == "__main__":
    unittest.main()
