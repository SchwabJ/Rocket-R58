"""Klickwege für Meross auf der Seite Mühle: anlernen, Schlüssel von Hand und Matter, gegen den Simulator in einem Chrome ohne Fenster (ohne Chrome
übersprungen). MEROSS_BILDER=<Ordner> legt Bildschirmfotos in 390 und 1460 px ab."""
import json
import os
import shutil
import subprocess
import sys
import tempfile
import time
import unittest
import urllib.request

from test_web_herkunft import CHROME, HIER, SIM, frei


@unittest.skipUnless(os.path.exists(CHROME) and shutil.which("node"), "ohne Chrome oder node")
class Meross(unittest.TestCase):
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
                r = subprocess.run(["node", str(HIER / "meross_cdp.mjs"), f"http://127.0.0.1:{port}/", CHROME, t + "/profil",
                                    os.environ.get("MEROSS_BILDER", "")], capture_output=True, text=True, timeout=400)
            finally:
                sim.terminate()
                sim.wait(10)
        if r.returncode:
            raise AssertionError(r.stderr)
        cls.roh = r.stdout
        cls.a = json.loads(r.stdout)

    def test_ohne_fehler_auf_der_seite(self):
        self.assertEqual([], self.a["fehler"])

    def test_stumme_dosen_als_treffer(self):
        self.assertEqual(2, len(self.a["treffer"]))
        self.assertIn("192.0.2.63", self.a["treffer"][1])

    def test_anlernen_ist_der_erste_weg(self):
        b = self.a["anlernBlatt"]
        for text in ("Steckdose anlernen", "gelb und grün", "Schlüssel von Hand eingeben"):
            self.assertIn(text, b)
        self.assertNotIn("Konto", b)
        for text in ("offen", "WLAN-Passwort", "Meross-App", "Homebridge", "Apple Home", "zurücksetzen"):
            self.assertIn(text, self.a["anlernInfo"])

    def test_anlernen_fehler(self):
        self.assertIn("Keine Steckdose gefunden", self.a["keineDose"])
        self.assertIn("Meross_", self.a["falscherName"])
        self.assertIn("sieht dein WLAN nicht", self.a["wlanFehlt"])
        self.assertTrue(self.a["nichtsVeraendert"])
        self.assertIn("nicht zu finden", self.a["nichtGefunden"])

    def test_anlernen_wahl_und_funkstille(self):
        self.assertIn("Meross_SW_A1B2", self.a["anlernWahl"])
        self.assertTrue(self.a["fort"])                     # der ESP antwortet in dieser Zeit nicht
        self.assertIn("höchstens noch 1:", self.a["fortBlatt"])

    def test_angelernt(self):
        f = self.a["angelernt"]
        self.assertEqual((True, True, "meross", False), (f["eingerichtet"], f["schluessel_da"], f["typ"], f["anlernen"]["vorgemerkt"]))
        self.assertIn("angelernt", self.a["anlernToast"])

    def test_von_hand(self):
        self.assertEqual("192.0.2.60", self.a["handAdresse"])
        self.assertEqual((True, "192.0.2.60"), (self.a["vonHand"]["eingerichtet"], self.a["vonHand"]["adresse"]))

    def test_matter_code(self):
        self.assertEqual({"text": "Der Kopplungscode stimmt nicht. Er hat 11 Ziffern.", "gefragt": 0}, self.a["matterPruefziffer"])
        for text in ("Kopplungsmodus aktivieren", "nicht gespeichert", "Apple Home"):
            self.assertIn(text, self.a["matterInfo"])

    def test_matter_koppeln(self):
        for text in ("Steckdose suchen", "Code prüfen", "Einrichten", "Abbrechen"):
            self.assertIn(text, self.a["matterVerlauf"])
        n = self.a["matterNichtDa"]
        self.assertIn("Keine passende Steckdose", n["text"])
        self.assertEqual(("1123-456-7898", "meross"), (n["code"], n["typ"]))   # die eingerichtete bleibt, der Code steht noch da
        self.assertIn("Speicher", self.a["matterSpeicher"])
        self.assertEqual({"text": "", "laeuft": False}, self.a["matterAbgebrochen"])
        f = self.a["matterFertig"]
        self.assertEqual((True, "matter", "", False), (f["eingerichtet"], f["typ"], f["adresse"], f["schluessel_da"]))
        self.assertIn("gekoppelt", self.a["matterToast"])
        self.assertEqual({"feld": False, "entfernen": True}, self.a["matterOffen"])
        self.assertFalse(self.a["matterWeg"])

    def test_nichts_geheimes(self):
        self.assertFalse(self.a["inAdressen"])
        self.assertNotIn("vonhand", self.roh)
        self.assertNotIn("neuerSchluessel", self.roh)


if __name__ == "__main__":
    unittest.main()
