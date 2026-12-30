"""Sprache des großen Displays unter Einstellungen › Region (nur im Standby; die App folgt zustand.sprache, das große Display stellt der ESP um) und die
Automatik der Mühle, die schon ohne eingerichtete Steckdose zu sehen und zu speichern ist. Läuft im Simulator in einem Chrome
ohne Fenster (ohne Chrome übersprungen)."""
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
class SpracheUndMuehle(unittest.TestCase):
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
                r = subprocess.run(["node", str(HIER / "region_muehle_cdp.mjs"), f"http://127.0.0.1:{port}/", CHROME, t + "/profil"],
                                   capture_output=True, text=True, timeout=200)
            finally:
                sim.terminate()
                sim.wait(10)
        if r.returncode:
            raise AssertionError(r.stderr)
        cls.a = json.loads(r.stdout)

    def test_ohne_fehler_auf_der_seite(self):
        self.assertEqual([], self.a["fehler"])

    def test_sprache_nur_im_standby(self):
        b = self.a["bereit"]
        self.assertEqual([True] * 5, b["gesperrt"])
        self.assertIn("nur im Standby änderbar", b["text"])
        self.assertEqual("2", b["an"])
        self.assertEqual((2, 0), (self.a["bereitGetippt"]["gespeichert"], self.a["bereitGetippt"]["roh"]))
        self.assertEqual([False] * 5, self.a["standby"]["gesperrt"])

    def test_wahl_wird_gespeichert_und_die_app_folgt(self):
        """Das große Display stellt der ESP um: Die App schreibt selbst nichts mehr dorthin."""
        g, z = self.a["gewaehlt"], self.a["zurueck"]
        self.assertEqual((1, 0, "en"), (g["gespeichert"], g["roh"], g["sprache"]))
        self.assertEqual((2, 0, "de"), (z["gespeichert"], z["roh"], z["sprache"]))

    def test_hinweis_zum_grossen_display(self):
        self.assertEqual({"wartet": "Das große Display folgt im nächsten Standby", "laeuft": "Das große Display wird umgestellt",
                          "satz_anders": "Für das große Display ist ein Display-Update nötig", "fertig": ""}, self.a["hinweise"])

    def test_muehle_ohne_steckdose(self):
        m = self.a["muehle"]
        self.assertFalse(m["eingerichtet"])
        self.assertEqual(["hand", "maschine", "aufgeheizt", "bedarf"], m["waehlbar"])
        self.assertTrue(m["ausschalten"])
        self.assertNotEqual("maschine", m["vorher"])
        self.assertEqual("maschine", m["nachher"])
        self.assertNotEqual(m["ausVorher"], m["ausNachher"])

    def test_nachlaufen_nur_beim_mahlen(self):
        """Wie lange die Mühle nach dem Abnehmen weiterläuft, steht nur bei „Nur zum Mahlen“ zur Wahl."""
        m = self.a["muehle"]
        self.assertEqual(60, m["nachlauf"])
        self.assertFalse(m["nachlaufBeiHand"])


if __name__ == "__main__":
    unittest.main()
