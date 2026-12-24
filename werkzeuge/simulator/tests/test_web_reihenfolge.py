"""Reiter „Kaffee“: Die Reihenfolge von Rezepte und Logbuch lässt sich durch Halten und Ziehen ändern,
die linke Seite öffnet der Reiter. Je Gerät gespeichert. Läuft im Simulator in einem Chrome ohne Fenster mit echten
Berührungen (ohne Chrome übersprungen); REIHENFOLGE_BILDER=<Ordner> für Bildschirmfotos."""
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
class Reihenfolge(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        with tempfile.TemporaryDirectory() as t:
            shutil.copy(SIM / "daten/einstellungen.json", t)
            port = frei()
            sim = subprocess.Popen([sys.executable, "-B", str(SIM / "sim.py"), "--platine", "eigen", "--stufe", "3", "--port", str(port),
                                    "--link-port", "0", "--einstellungen", t + "/einstellungen.json"],
                                   stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
            try:
                for _ in range(150):
                    try:
                        urllib.request.urlopen(f"http://127.0.0.1:{port}/", timeout=1).close()
                        break
                    except OSError:
                        time.sleep(0.2)
                befehl = ["node", str(HIER / "reihenfolge_cdp.mjs"), f"http://127.0.0.1:{port}/", CHROME, t + "/profil"]
                if os.environ.get("REIHENFOLGE_BILDER"):
                    befehl.append(os.environ["REIHENFOLGE_BILDER"])
                r = subprocess.run(befehl, capture_output=True, text=True, timeout=200)
            finally:
                sim.terminate()
                sim.wait(10)
        if r.returncode:
            raise AssertionError(r.stderr)
        cls.a = json.loads(r.stdout)

    def erwarte(self, name, hash_, segment, gemerkt=False):
        s = self.a[name]
        self.assertEqual((hash_, segment), (s["hash"], s["segment"]), name)
        if gemerkt is not False:
            self.assertEqual(gemerkt, s["gemerkt"], name)

    def test_tippen_wechselt_und_merkt_nichts(self):
        self.erwarte("anfang", "#/rezepte", ["Rezepte", "Logbuch"], None)
        self.erwarte("getippt", "#/logbuch", ["Rezepte", "Logbuch"], None)
        self.erwarte("zurueckNachTippen", "#/rezepte", ["Rezepte", "Logbuch"], None)

    def test_wischen_ohne_halten_ordnet_nicht_um(self):
        self.assertIsNone(self.a["gewischt"]["gemerkt"])
        self.assertEqual(["Rezepte", "Logbuch"], self.a["gewischt"]["segment"])

    def test_kein_textmarkieren_und_kein_kontextmenue(self):
        self.assertEqual({"auswahl": "none", "touch": "pan-y", "menue": True, "ziehbar": False}, self.a["stil"])

    def test_halten_und_ziehen_tauscht(self):
        self.erwarte("gezogen", "#/rezepte", ["Logbuch", "Rezepte"], "logbuch")   # beim Loslassen kein Seitenwechsel

    def test_reiter_und_zurueck_oeffnen_die_linke_seite(self):
        self.erwarte("reiter", "#/logbuch", ["Logbuch", "Rezepte"])
        self.erwarte("zurueck", "#/logbuch", ["Logbuch", "Rezepte"])
        self.erwarte("direkt", "#/rezepte", ["Logbuch", "Rezepte"])
        self.erwarte("neuGeladen", "#/logbuch", ["Logbuch", "Rezepte"], "logbuch")

    def test_zeile_zuerst_zeigen(self):
        self.assertEqual([["Rezepte", "false"], ["Logbuch", "true"]], self.a["zeile"])
        self.erwarte("perZeile", "#/rezepte", ["Rezepte", "Logbuch"], "rezepte")
        self.assertEqual([], self.a["fehler"])


if __name__ == "__main__":
    unittest.main()
