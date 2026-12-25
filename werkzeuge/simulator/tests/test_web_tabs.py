"""Tabwechsel unten (Befund des Besitzers am iPhone: „jedes Mal ein Neuladen“): Ein schon besuchter Tab steht sofort mit dem
letzten Stand und an seinem Bildlauf da, frische Daten kommen im Hintergrund. Teil 1 prüft den Seitenhalter ohne Browser
(node), Teil 2 misst im Simulator mit 300 ms je Anfrage in einem Chrome ohne Fenster (ohne Chrome übersprungen)."""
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
WEB = SIM.parents[1] / "firmware/n/web"
CHROME = os.environ.get("CHROME", "/Applications/Google Chrome.app/Contents/MacOS/Google Chrome")
TABS = ["maschine", "kaffee", "verlauf", "einstellungen"]

FALSCH = """
const lauf = [], offen = [];
const seite = { aufbauen(h) { lauf.push("auf " + h); return new Promise((ok, nein) => offen.push({ ok, nein })); }, abbauen() { lauf.push("ab"); } };
const H = M.halten(seite);
const gleich = () => new Promise(r => setTimeout(r));
"""


class Halter(unittest.TestCase):
    def node(self, code):
        quelle = "const M = await import(%s);\n" % json.dumps((WEB / "halter.js").as_uri()) + FALSCH + code + "console.log(JSON.stringify(lauf));"
        r = subprocess.run(["node", "--input-type=module", "-e", quelle], capture_output=True, text=True, timeout=30)
        self.assertEqual(0, r.returncode, r.stderr)
        return json.loads(r.stdout)

    def test_fertig_verlassen_und_wieder(self):
        r = self.node("H.betreten('h1'); offen[0].ok(); await gleich(); H.verlassen(); H.betreten('h2'); offen[1].ok(); await gleich();")
        self.assertEqual(["auf h1", "ab", "auf h2"], r)

    def test_verlassen_im_aufbau(self):
        # Was der Aufbau nach dem Verlassen noch anlegt (Uhren, Hörer), wird wieder abgebaut
        r = self.node("H.betreten('h1'); H.verlassen(); offen[0].ok(); await gleich();")
        self.assertEqual(["auf h1", "ab"], r)

    def test_zurueck_im_aufbau(self):
        # Kein zweiter Aufbau daneben und kein Abbau unter den Händen (offenes Blatt, Eingaben bleiben)
        r = self.node("H.betreten('h1'); H.verlassen(); if (H.huelle('h9') !== 'h1') throw new Error('Behälter'); H.betreten('h1');"
                      "offen[0].ok(); await gleich(); if (H.huelle('h9') !== 'h9') throw new Error('frei'); H.verlassen();")
        self.assertEqual(["auf h1", "ab"], r)

    def test_fehler_beim_aufbau(self):
        r = self.node("const p = H.betreten('h1'); offen[0].nein(new Error('x')); try { await p; lauf.push('falsch'); } catch { lauf.push('Fehler'); }")
        self.assertEqual(["auf h1", "ab", "Fehler"], r)   # halb Angelegtes wird abgeräumt


class Ereignisstrom(unittest.TestCase):
    """app.js › sseVerbinden mit einer Attrappe: Lehnt der ESP eine Neuverbindung ab (alle Plätze belegt), gibt der Browser endgültig auf"""
    def lauf(self, code):
        app = (WEB / "app.js").read_text(encoding="utf-8")
        ab = app.index("function sseVerbinden()")
        quelle = """
const S = { ereignisHoerer: new Set() }, log = [], uhren = [];
class EventSource { static CONNECTING = 0; static OPEN = 1; static CLOSED = 2;
  constructor() { this.readyState = 0; this.h = {}; log.push("neu"); } addEventListener(a, f) { this.h[a] = f; } close() { this.readyState = 2; } }
const window = { EventSource }, setTimeout = f => uhren.push(f);
const zustandNeu = () => {}, abfrageStarten = () => log.push("abfrage"), abfrageStoppen = () => {};
""" + app[ab:app.index("function abfrageStarten()")] + """
sseVerbinden(); S.sse.readyState = 1; S.sse.h.zustand({ data: "{}" }); log.length = 0;
""" + code + "console.log(JSON.stringify(log));"
        r = subprocess.run(["node", "--input-type=module", "-e", quelle], capture_output=True, text=True, timeout=30)
        self.assertEqual(0, r.returncode, r.stderr)
        return json.loads(r.stdout)

    def test_kurzer_abriss(self):
        self.assertEqual([], self.lauf("S.sse.readyState = 0; S.sse.onerror();"))   # der Browser verbindet selbst neu

    def test_neuverbindung_abgelehnt(self):
        self.assertEqual(["abfrage", "neu"], self.lauf("S.sse.readyState = 2; S.sse.onerror(); uhren.shift()();"))


def frei():
    with socket.socket() as s:
        s.bind(("127.0.0.1", 0))
        return s.getsockname()[1]


@unittest.skipUnless(os.path.exists(CHROME) and shutil.which("node"), "ohne Chrome oder node")
class ImBrowser(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        with tempfile.TemporaryDirectory() as t:
            shutil.copy(SIM / "daten/einstellungen.json", t)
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
                r = subprocess.run(["node", str(HIER / "tabs_cdp.mjs"), f"http://127.0.0.1:{port}/", CHROME, t + "/profil"],
                                   capture_output=True, text=True, timeout=400)
            finally:
                sim.terminate()
                sim.wait(10)
        if r.returncode:
            raise AssertionError(r.stderr)
        cls.a = json.loads(r.stdout)
        ziel = os.environ.get("TABS_MESSUNG")
        if ziel:
            pathlib.Path(ziel).write_text(r.stdout, encoding="utf-8")

    def sofort(self, m, name, soll_y=None):
        self.assertEqual(0, m["ladeBilder"], name + ": Ladeanzeige")
        # schon das erste Bild zeigt den fertigen Stand: kein Leerbild, kein Aufbauen in Schritten
        self.assertGreaterEqual(m["erstes"]["laenge"], 0.9 * m["ende"]["laenge"], name)
        self.assertGreaterEqual(m["minLaenge"], 0.9 * m["ende"]["laenge"], name)
        self.assertLessEqual(m["fertig_ms"], 100, name)
        self.assertLessEqual(m["gewartet_ms"], 100, name + ": die neue Seite kommt nicht gleich")
        if soll_y is not None:
            self.assertEqual(soll_y, m["erstes"]["y"], name + ": Bildlauf im ersten Bild")
            self.assertEqual(soll_y, m["ende"]["y"], name + ": Bildlauf bleibt")

    def test_besuchte_tabs_sofort(self):
        for t in TABS:
            self.sofort(self.a["wieder"][t], t, self.a["y"][t])

    def test_frische_daten_im_hintergrund(self):
        for t, pfad in (("maschine", "/api/v1/bezuege"), ("kaffee", "/api/v1/rezepte"), ("verlauf", "/api/v1/bezuege"),
                        ("verlauf", "/api/v1/tage"), ("einstellungen", "/api/v1/regeln")):
            self.assertIn(pfad, self.a["wieder"][t]["anfragen"], t)

    def test_zurueck_und_vor(self):
        self.sofort(self.a["zurueck"], "zurück", self.a["y"]["verlauf"])
        self.sofort(self.a["vor"], "vor", self.a["y"]["einstellungen"])

    def test_keine_dateien_und_kein_neuladen(self):
        self.assertTrue(self.a["keinNeuladen"])
        for t in TABS:
            self.assertEqual([], [p for p in self.a["wieder"][t]["anfragen"] if not p.startswith("/api/")], t)

    def test_erster_besuch_ohne_nachladen_der_seite(self):
        for t in ("kaffee", "verlauf", "einstellungen"):
            self.assertEqual([], [p for p in self.a["erst"][t]["anfragen"] if p.endswith(".js")], t)

    def test_aktiver_tab(self):
        self.assertEqual([], self.a["aktiv"]["anfragen"])
        self.assertEqual(0, self.a["aktiv"]["ende"]["y"])
        self.assertEqual("Einstellungen", self.a["unterseite"]["ende"]["h1"])
        self.assertEqual(0, self.a["unterseite"]["ladeBilder"])

    def test_blatt_bleibt_bei_schneller_rueckkehr(self):
        # Zurück auf „Maschine“, während ihr erster Aufbau noch lädt: „Soll ändern“ darf nicht wieder zugehen
        self.assertEqual([True, True], self.a["blatt"])

    def test_leiste_bleibt_stehen(self):
        self.assertTrue(self.a["linksBleiben"])
        ((von, nach),) = self.a["gleitet"]   # die Markierung gleitet, statt zu springen
        self.assertNotEqual(von.split(" scale")[0], nach)

    def test_nichts_waechst(self):
        vor, nach = dict(self.a["vor50"]), dict(self.a["nach50"])
        # Heizt die Maschine im Simulator gerade, steht eine Flamme mehr auf der Seite. Was je Wechsel liegen bliebe, wären 50
        self.assertLess(abs(nach.pop("elemente") - vor.pop("elemente")), 10)
        self.assertEqual(vor, nach)
        self.assertEqual([], self.a["fehler"])


if __name__ == "__main__":
    unittest.main()
