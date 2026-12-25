"""Ein verdeckter Tab schläft: Nach 60 s schließt die Web-App den Ereignisstrom (der ESP hat nur 3 Plätze) und fragt nichts
mehr, beim Zurückkommen verbindet sie einmal neu. Läuft im Simulator in einem Chrome ohne Fenster (ohne Chrome übersprungen)."""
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

from test_web_tabs import CHROME, HIER, SIM, WEB, frei

# setInterval ohne Ruhe im verdeckten Tab: nur diese (sie zeichnen oder schalten selbst, fragen den ESP nicht)
ERLAUBT = {"maschine.js": ["standZuletzt"], "inbetrieb.js": ["tick"], "platine_aufspielen.js": ["uhrStellen"]}


class Quelle(unittest.TestCase):
    def test_keine_abfrage_ohne_ruhe(self):
        funde = []
        for d in sorted((WEB / "seiten").glob("*.js")):
            for zeile in d.read_text(encoding="utf-8").splitlines():
                if re.search(r"\bsetInterval\(", zeile) and not any(w in zeile for w in ERLAUBT.get(d.name, [])):
                    funde.append(f"{d.name}: {zeile.strip()}")
        self.assertEqual([], funde)


def lauf(schalter, seiten):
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
            r = subprocess.run(["node", str(HIER / "schlaf_cdp.mjs"), f"http://127.0.0.1:{port}/", CHROME, t + "/profil", seiten],
                               capture_output=True, text=True, timeout=300)
        finally:
            sim.terminate()
            sim.wait(10)
    if r.returncode:
        raise AssertionError(r.stderr)
    return json.loads(r.stdout)


@unittest.skipUnless(os.path.exists(CHROME) and shutil.which("node"), "ohne Chrome oder node")
class Schlaf(unittest.TestCase):
    SCHALTER, SEITEN = ["--demo"], "maschine,technik,mqtt,wlan,system"

    @classmethod
    def setUpClass(cls):
        cls.a = lauf(cls.SCHALTER, cls.SEITEN)

    def test_kurz_verdeckt_bleibt(self):
        k = self.a["kurz"]
        self.assertEqual((1, 0), (k["offen"], k["neu"]))

    def test_lange_verdeckt_nichts(self):
        for s, m in self.a["lang"].items():
            self.assertEqual((0, 0, []), (m["offen"], m["netzOffen"], m["anfragen"]), s)

    def test_wieder_sichtbar_genau_ein_strom(self):
        for s, m in self.a["wieder"].items():
            self.assertEqual((1, 1, 1), (m["neu"], m["offen"], m["netzOffen"]), s)
            self.assertIn("/api/v1/regeln", m["anfragen"], s)

    def test_kein_band_nach_dem_aufwachen(self):
        for s, m in self.a["wieder"].items():
            self.assertEqual(0, m["blitz"], s)

    def test_seiten_fragen_nach_dem_aufwachen_wieder(self):
        for s, pfad in (("technik", "/api/v1/system"), ("mqtt", "/api/v1/mqtt")):
            if s in self.a["wieder"]:
                self.assertIn(pfad, self.a["wieder"][s]["anfragen"], s)

    def test_eingefroren_wie_am_iphone(self):
        m = self.a["eingefroren"]
        self.assertEqual((1, 1, 0), (m["neu"], m["offen"], m["blitz"]))

    def test_verpasstes_bezugsende_wird_nachgeholt(self):
        if "maschine" in self.a["wieder"]:
            self.assertIn("/api/v1/bezuege", self.a["wieder"]["maschine"]["anfragen"])

    def test_spaeter_fehler_weckt_nicht(self):
        self.assertEqual({"anfragen": [], "neu": 0, "offen": 0}, self.a["spaet"])

    def test_abgelehnter_strom_ruht_auch(self):
        self.assertIn("/api/v1/zustand", self.a["abfrage"]["anfragen"])   # wach: Abfrage wie bisher
        self.assertEqual({"anfragen": [], "neu": 0, "offen": 0}, self.a["abgelehnt"])
        self.assertEqual((1, 1), (self.a["abgelehntWieder"]["neu"], self.a["abgelehntWieder"]["offen"]))
        self.assertEqual({"neu": 1, "offen": 1}, self.a["frueh"])

    def test_pagehide_und_pageshow(self):
        self.assertEqual(0, self.a["pagehide"]["offen"])
        self.assertEqual({"offen": 1, "neu": 1}, self.a["pageshow"])

    def test_im_hintergrund_geoeffnet(self):
        h = self.a["hintergrund"]
        self.assertEqual((0, 0, []), (h["offen"], h["netzOffen"], h["anfragen"]))
        self.assertEqual((1, 1), (self.a["hintergrundWieder"]["neu"], self.a["hintergrundWieder"]["offen"]))

    def test_neuversuch_beim_start_ruht(self):
        self.assertEqual([], self.a["start"]["anfragen"])
        self.assertEqual({"offen": 1, "neu": 1}, self.a["startWieder"])

    def test_ohne_fehler(self):
        self.assertEqual([], self.a["fehler"])


class SchlafRegelrechner(Schlaf):
    """Seiten, die erst mit dem Regelrechner abfragen."""
    SCHALTER, SEITEN = ["--regel"], "regler,service,anschluesse"


if __name__ == "__main__":
    unittest.main()
