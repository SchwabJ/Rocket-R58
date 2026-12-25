"""„Kaffee je Bezug“ nimmt eine Nachkommastelle an (Komma oder Punkt) und zeigt sie (Befund des Besitzers).
Simulator in einem Chrome ohne Fenster bei 390 × 844; ohne Chrome oder node übersprungen. KOMMA_BILDER=<Ordner> legt
Bildschirmfotos ab."""
import json
import os
import pathlib
import shutil
import subprocess
import sys
import tempfile
import time
import unittest
import urllib.request

from test_web_tabs import CHROME, HIER, SIM, frei


@unittest.skipUnless(os.path.exists(CHROME) and shutil.which("node"), "ohne Chrome oder node")
class Komma(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        with tempfile.TemporaryDirectory() as t:
            e = json.loads((SIM / "daten/einstellungen.json").read_text(encoding="utf-8"))
            del e["regeln"]["shot.dosis_doppelt_g"]   # wie ab Werk: „Festlegen“
            (pathlib.Path(t) / "einstellungen.json").write_text(json.dumps(e), encoding="utf-8")
            port = frei()
            sim = subprocess.Popen([sys.executable, "-B", str(SIM / "sim.py"), "--demo", "--stufe", "3", "--an", "--port", str(port), "--link-port", "0",
                                    "--einstellungen", t + "/einstellungen.json"], stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
            try:
                for _ in range(150):
                    try:
                        urllib.request.urlopen(f"http://127.0.0.1:{port}/", timeout=1).close()
                        break
                    except OSError:
                        time.sleep(0.2)
                r = subprocess.run(["node", str(HIER / "komma_cdp.mjs"), f"http://127.0.0.1:{port}/", CHROME, t + "/profil",
                                    os.environ.get("KOMMA_BILDER", "")], capture_output=True, text=True, timeout=200)
            finally:
                sim.terminate()
                sim.wait(10)
        if r.returncode:
            raise AssertionError(r.stderr)
        cls.a = json.loads(r.stdout)

    def test_eingabe_mit_komma_und_anzeige(self):
        a = self.a
        self.assertEqual(["text", "decimal"], a["art"])
        self.assertEqual("18,3 g", a["komma"])
        self.assertEqual(18.3, a["gespeichert"])
        self.assertEqual("18,4 g", a["plus"])
        self.assertEqual("18,4", a["vorbelegt"])
        self.assertIn("Nachkommastelle", a["zuViel"])
        self.assertEqual("19,5 g", a["punkt"])

    def test_alle_regeln(self):
        self.assertEqual(["19,5", "text", "decimal"], self.a["regelFeld"])
        self.assertEqual("20,1", self.a["regelDanach"])
        self.assertEqual([], self.a["fehler"])

    def test_fokus_im_stil_der_app(self):
        # kein Browser-Rahmen am Feld, dafür sichtbar ein Rahmen innen um die Zeile
        self.assertEqual("none", self.a["fokus"]["rahmen"])
        self.assertIn("inset", self.a["fokus"]["zeile"])


if __name__ == "__main__":
    unittest.main()
