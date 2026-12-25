"""Startseite: Ab 900 px beginnen beide Spalten auf derselben Höhe, nirgends überlappt etwas oder wird waagerecht gerollt.
Je Aussehen (A, B, C), Zustand und Breite, mit und ohne Mühle. Läuft im Simulator in einem Chrome ohne Fenster
(ohne Chrome übersprungen); LAYOUT_BILDER=<Ordner> für Bildschirmfotos."""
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


def messen(muehle):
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
            befehl = ["node", str(HIER / "layout_cdp.mjs"), f"http://127.0.0.1:{port}/", CHROME, t + "/profil"]
            if os.environ.get("LAYOUT_BILDER"):
                ziel = os.path.join(os.environ["LAYOUT_BILDER"], "mit_muehle" if muehle else "ohne_muehle")
                os.makedirs(ziel, exist_ok=True)
                befehl.append(ziel)
            env = {**os.environ, "LAYOUT_MUEHLE": "1" if muehle else ""}
            r = subprocess.run(befehl, capture_output=True, text=True, timeout=400, env=env)
        finally:
            sim.terminate()
            sim.wait(10)
    if r.returncode:
        raise AssertionError(r.stderr)
    return json.loads(r.stdout)


@unittest.skipUnless(os.path.exists(CHROME) and shutil.which("node"), "ohne Chrome oder node")
class OhneMuehle(unittest.TestCase):
    muehle = False

    @classmethod
    def setUpClass(cls):
        cls.a = messen(cls.muehle)

    def je(self, pruefen):
        """Eine Zeile je Messung, die durchfällt."""
        self.assertEqual(90, len(self.a["messungen"]))
        aus = [f'{m["aussehen"]} {m["zustand"]} {m["breite"]}: {f}' for m in self.a["messungen"] for f in pruefen(m)]
        self.assertEqual([], aus, "\n" + "\n".join(aus))

    def test_spalten_beginnen_auf_einer_hoehe(self):
        self.je(lambda m: [] if m["breite"] < 900 or m["rechts"] is None or abs(m["links"] - m["rechts"]) <= 2
                else [f'links {m["links"]:.0f}, rechts {m["rechts"]:.0f} ({m["teile"][0]})'])

    def test_nichts_ueberlappt(self):
        self.je(lambda m: m["stoss"])

    def test_netzstecker_band_ist_lesbar(self):
        baender = [m for m in self.a["messungen"] if m["zustand"] == "fehler"]
        self.assertEqual(18, len([m for m in baender if m["band"]]))
        self.je(lambda m: [f'Band {m["band"]}'] if m["band"] and m["band"]["grund"] in ("rgba(0, 0, 0, 0)", m["band"]["schrift"]) else [])

    def test_nichts_ragt_hinaus(self):
        self.je(lambda m: m["zuBreit"] + ([f'Seite {m["seite"]} px'] if m["seite"] > m["breite"] else []))
        self.assertEqual([], self.a["fehler"])


class MitMuehle(OhneMuehle):
    muehle = True


if __name__ == "__main__":
    unittest.main()
